/*===============================================================================
        CifRender.cpp - UCIFRenderDevice : UE1 renderer on the ATI 3D CIF API.

        Implementation follows Epic's own retail renderer sources shipped in
        _origSource (OpenGLDrv.cpp / und3d.cpp of UnrealGoldPubSrc + ut432pubsrc):
        - the class surface matches UnRenDev.h exactly (per-engine via CIFDRV_ENGINE);
        - Init/SetRes/Lock/Unlock call flow mirrors D3DDrv (own DirectDraw, mode set
          before ATI3DCIF_Init, ResizeViewport(BLIT_Fullscreen) for window fixup);
        - DrawComplexSurface mirrors OpenGLDrv: FSavedPoly points are in camera space,
          texture/lightmap UVs come from Facet.MapCoords, lightmaps are sampled
          per-vertex on the CPU (CIF's composite unit cannot carry independent
          lightmap UVs together with VTCF vertices);
        - lighting uses C3D_ETL_MODULATE (texel * vertex color);
        - masked textures use CIF chroma-keying on palette entry 0;
        - PF_Translucent / PF_Modulated / PF_Highlighted map onto CIF alpha-source
          blending exactly the way OpenGLDrv maps them onto glBlendFunc;
        - PushHit/PopHit are intentionally empty (same as Epic's D3DDrv).

        Projection (UnRender.h): screen = Point * (Frame->Proj.Z / Point.Z)
        + Frame->FX15/FY15, plus the frame offset Frame->XB/YB.

        2.2.3 RENDERING-CORRECTNESS ROUND (the "flickering rainbow" fix):
        - DEPTH: the CIF SDK manual defines the vertex screen z as
              z = (k1*Z + k2)/w     (ragesdk.txt, "Texture Coordinates"),
          a 1/z-style curve, and Epic's own D3DDrv builds exactly that curve
          (und3d.cpp: wNear=1, wFar=32767, _33 = wFar/(wFar-wNear),
          dvSZ = _33 + _43*RHW with RHW = 1/View.Z).  The old build used a
          LINEAR, INVERTED mapping (near=1, far=0) with C3D_EZCMP_GEQUAL and
          cleared z to 1.0 - which under that mapping is the NEAREST depth, so
          every geometry fragment failed the z test against the clear quad.
          2.2.3 uses Epic's curve (z=0 at the near plane, -> 1 at infinity,
          FARTHER = LARGER z) with C3D_EZCMP_LEQUAL (Epic: D3DCMP_LESSEQUAL)
          and clears z to 1.0 = farthest, exactly Epic's Clear2(z=1.f).
        - TEXTURES: registered as C3D_ETF_RGB565 with COMPLETE mip chains.
          CIF requires bMipMap=TRUE to carry the full chain (maxLog2+1 levels
          down to 1x1); UE1 routinely hands drivers TRUNCATED chains (Epic's
          OpenGLDrv resamples the last mip for the missing levels - StepBits
          logic in gold/OpenGLDrv/Src/OpenGL.cpp), and the old build registered
          the partial chain as-is, so CIF sampled beyond the supplied levels =
          garbage texels = the rainbow noise.  Missing tail levels are now
          synthesized exactly the way Epic's GL driver does.  Per-texture CIF
          CI8 palettes are GONE: the SDK manual warns that every texture with
          its own palette handle reloads the hardware palette on each texture
          switch and causes visible artifacts (this driver measured 130+
          switches per menu redraw); Epic's own drivers convert P8 to RGB at
          upload (D3DDrv FTexFiller1555_P8).  Masking survives as an RGB
          chroma key on palette entry 0.
        - Flush() no longer unregisters every texture (Epic drivers treat
          Flush as a precache hint only).

        2.2.4 TEXTURE-MEMORY ROUND (the "textured tests black screen" fix,
        machine-proven by CIFPROBE 2.3 round GFX1):
        - TEXTURES LIVE IN LOCAL VIDEO MEMORY.  GFX1 proved system-memory
          texture pointers render garbage (S9 tests 3/10/11/12/13) while
          DDraw vidmem texture surfaces registered via lpSurface sample
          pixel-exact (tests 14a/14b); S12 proved ati3dcif.dll never copies
          host texture data (1500 sysmem textures = zero VRAM change).
          The texture cache now sub-allocates every mip chain from ONE
          local-VRAM DirectDraw surface and registers lpSurface-derived
          pointers, exactly the proven SDK recipe.
        - TEXTURES ARE STORED IN THE DISPLAY FORMAT (1555 or 565, detected
          from the target surface).  GFX1's 5:5:5 desktop made the old
          unconditional RGB565 cache wrong twice over.
        - UseAGPTextures is GONE: there is no working AGP texture path on
          this stack (the 32 MB GART pool is a DDraw surface pool, not a
          CIF texture pool - the GFX2 probe measures whether DDraw sysmem
          surfaces fetch correctly before the driver ever relies on it).

        2.2.5 GEOMETRY-CLIPPING ROUND (the "flashing bunch of colors" fix,
        built on the CIFPROBE 2.6.1 GFX5 log of the target box):
        - SCREEN-SPACE PRE-CLIP.  ATI3DCIF.H rev 2.41 (the 4.1 SDK header,
          the one the 4.10.1.2640 runtime was built against) states as
          "Current Restrictions" that coordinates must be PRE-CLIPPED BY
          SOFTWARE to -2048..+2047 in X and -4096..+4095 in Y.  CIF has NO
          hardware clipping whatsoever - the only framebuffer-side limits
          are the VPORT and SCISSOR rects, and the setup engine's behavior
          for vertices outside the documented range is undefined.  2.2.4
          clipped view-space Z only, so every world polygon with a vertex
          near the camera plane projected to screen coordinates up to
          +/-100000 pixels (a vertex at view z=1.5, view x=800 lands at
          x ~= +170000 at a 90-degree FOV).  In-game that means garbage
          rasterization around the camera every frame - exactly the
          "flashing bunch of colors" symptom - while every CIFPROBE test
          (all in-range geometry) renders pixel-exact.  2.2.5 clips every
          projected polygon to its scene-frame rectangle in SCREEN pixels
          (CifClipScreenRect below).  The clip is EXACT for all ten VTCF
          fields: x/y are screen coordinates, z = (k1*Z+k2)/w and s = u/w,
          t = v/w, w = 1/w are all linear in screen space (SDK manual,
          "Texture Coordinates"), and r/g/b/a interpolate linearly, so
          edge interpolation preserves perspective correctness.
        - NO CIF QUAD PRIMITIVES ANYWHERE.  GFX5 FSV1b machine-proved that
          a 4-vertex QUAD rasterizes ONLY fan triangle 0-1-2 on this stack
          (the second fan half never lands: "A textured quad must be drawn
          as a TRI pair on this stack, never a 4-vertex QUAD strip").  The
          batched path already fan-expanded quads into TRI pairs; the
          non-batch fallback did not and now does.  (TEST 5 proved 5-vertex
          TRI strips render all their triangles, so TRI strips stay.)
        - C3D_ERS_SURF_SCISSOR is set per frame (Lock base state +
          SetSceneNode override) as the hardware backstop behind the
          software clip; the SDK caps table documents the scissor as "set
          clip without setting origin", i.e. a pure pixel clip that cannot
          disturb the VPORT coordinate space the probe calibrated.
        - MASKED TEXTURES use the texel ALPHA BIT (C3D_ETEXOP_ALPHA_MASK)
          on the 555 display: the cache packs bit 15 of every visible texel
          at upload (P8: entry 0 transparent; RGBA7/RGBA8: source alpha 0
          transparent).  This also fixes masked RGBA7/RGBA8 sprites, which
          the chroma-key path could never mask.  The chroma key stays the
          565-fallback for P8.  Neither TEXOP was probe-testable (S9 TEST
          11 CI8 was sysmem-only), but the alpha bit is the SDK's own bit
          transparency mechanism and needs no color comparison.
        - ReadPixels no longer flips the image vertically (DDraw surface
          memory is top-down; the probe's own readback walks it that way).

        2.3.0 TEXTURE-LIFECYCLE ROUND (the "game renders nothing but the
        clear screen" fix - UNREAL.log evidence from the 2.2.5 run:
        regfail growing ~120 per frame with cacheK=0 for the whole
        session, surfs/polys/tiles all counted but nothing textured ever
        drawn):
        - ALL CIF texture work (arena Lock, texel upload, TextureReg,
          TextureUnreg) happens OUTSIDE the 3D rendering state.  2.2.5
          issued TextureReg between RenderBegin/RenderEnd - a sequence
          no SDK sample and no CIFPROBE round ever exercises (the SDK
          registers at init; the probe registers outside every render
          bracket; the header reserves the Render* group for the 3D
          state).  The machine's answer was total: EVERY in-frame
          registration refused -> no world surfaces, no tiles, no HUD.
        - SDK per-frame pattern restored (RPROEX1 DrawFrame / probe
          fs_run): DDBLT_COLORFILL the back buffer, Lock to learn the
          address, Unlock, RenderBegin, draw, RenderEnd, Flip.  The
          colorfill means a failed frame can never present stale
          desktop garbage; Unlock flips ONLY frames whose RenderBegin
          succeeded (bFrameDrawn).
        - Epic's upload contract honored: Info.Load() runs before any
          mip DataPtr is read (u226 OpenGL.cpp SetTexture), so the
          engine's precache calls work even for lazily loaded textures.
===============================================================================*/

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "CIFDrv.h"

// VC6 compatibility shims.
#ifndef FORCEINLINE
#define FORCEINLINE inline
#endif

static FORCEINLINE int CifRound( FLOAT F )
{
        return (F >= 0.0f) ? (int)(F + 0.5f) : (int)(F - 0.5f);
}

/*---------------------------------------------------------------------------------------
        CIF API static member definitions + dynamic loading of ati3dcif.dll.

        The CIF runtime is NOT part of Windows 98; the user installs it with the
        ATI Rage Pro driver package (target runtime 4.10.2628).
---------------------------------------------------------------------------------------*/
PFN_ATI3DCIF_Init                  FCifApi::Init                  = NULL;
PFN_ATI3DCIF_Term                  FCifApi::Term                  = NULL;
PFN_ATI3DCIF_GetInfo               FCifApi::GetInfo               = NULL;
PFN_ATI3DCIF_TextureReg            FCifApi::TextureReg            = NULL;
PFN_ATI3DCIF_TextureUnreg          FCifApi::TextureUnreg          = NULL;
PFN_ATI3DCIF_TexturePaletteCreate  FCifApi::TexturePaletteCreate  = NULL;
PFN_ATI3DCIF_TexturePaletteDestroy FCifApi::TexturePaletteDestroy = NULL;
PFN_ATI3DCIF_TexturePaletteAnimate FCifApi::TexturePaletteAnimate = NULL;
PFN_ATI3DCIF_ContextCreate         FCifApi::ContextCreate         = NULL;
PFN_ATI3DCIF_ContextDestroy        FCifApi::ContextDestroy        = NULL;
PFN_ATI3DCIF_ContextSetState       FCifApi::ContextSetState       = NULL;
PFN_ATI3DCIF_RenderBegin           FCifApi::RenderBegin           = NULL;
PFN_ATI3DCIF_RenderEnd             FCifApi::RenderEnd             = NULL;
PFN_ATI3DCIF_RenderPrimStrip       FCifApi::RenderPrimStrip       = NULL;
PFN_ATI3DCIF_RenderPrimList        FCifApi::RenderPrimList        = NULL;

// Keep application callbacks outside the CIF rendering bracket. Store all
// vertices by value. The cache pins their texture handles until RenderEnd.
struct FCifCommand { INT Kind; DWORD Value; };
struct FCifFrame
{
        FCifCommand* Commands;
        C3D_VTCF* Vertices;
        INT Count, Capacity, Used, Limit;
        DWORD ClearPixel;
        UBOOL Failed;
};
static HMODULE   GCifDll        = NULL;
static HANDLE    GCifLogFile    = NULL;
static C3D_BOOL  GCifLogEnabled = 0;

/*---------------------------------------------------------------------------------------
        Diagnostics: CIF error-code decoder.  The 2.1 build failed silently on
        five init paths (CIF load, DirectDraw, ATI3DCIF_Init, ContextCreate,
        ResizeViewport only wrote OutputDebugString / an optional CIFDrv.log),
        which is why UNREAL.log showed "3d hardware initialization failed"
        without any driver line.  Every init stage now logs to UNREAL.log.
---------------------------------------------------------------------------------------*/
static const TCHAR* CifECName( C3D_EC Ec )
{
        switch( Ec )
        {
        case C3D_EC_OK:             return TEXT("C3D_EC_OK");
        case C3D_EC_GENFAIL:        return TEXT("C3D_EC_GENFAIL");
        case C3D_EC_MEMALLOCFAIL:   return TEXT("C3D_EC_MEMALLOCFAIL");
        case C3D_EC_BADPARAM:       return TEXT("C3D_EC_BADPARAM");
        case C3D_EC_BADSTATE:       return TEXT("C3D_EC_BADSTATE");
        case C3D_EC_NOTIMPYET:      return TEXT("C3D_EC_NOTIMPYET");
        case C3D_EC_CHIPCAPABILITY: return TEXT("C3D_EC_CHIPCAPABILITY");
        }
        return TEXT("C3D_EC_(unknown)");
}

C3D_BOOL FCifApi::Load()
{
        if( GCifDll )
                return 1;

        // Optional side log: enabled by creating an (empty) CIFDrv.log next to
        // the game exe (opened append-mode ONLY if it already exists).
        if( !GCifLogFile )
        {
                HANDLE h = CreateFileA( "CIFDrv.log", GENERIC_WRITE, FILE_SHARE_READ,
                                NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL );
                if( h != INVALID_HANDLE_VALUE )
                {
                        SetFilePointer( h, 0, NULL, FILE_END );
                        GCifLogFile = h;
                        GCifLogEnabled = 1;
                }
        }

        debugf( NAME_Init, TEXT("CIFDrv: stage 1: LoadLibrary(ati3dcif.dll)") );
        GCifDll = LoadLibraryA( "ati3dcif.dll" );
        if( !GCifDll )
        {
                debugf( NAME_Error, TEXT("CIFDrv: LoadLibrary(ati3dcif.dll) FAILED (GetLastError=%i); searched: game dir, current dir, SYSTEM"), (INT)GetLastError() );
                // Second chance with the explicit SYSTEM directory path.
                char SysPath[MAX_PATH + 32];
                UINT n = GetSystemDirectoryA( SysPath, MAX_PATH );
                if( n && n < MAX_PATH )
                {
                        lstrcatA( SysPath, "\\ati3dcif.dll" );
                        debugf( NAME_Init, TEXT("CIFDrv: retrying explicit path %s"), appFromAnsi( SysPath ) );
                        GCifDll = LoadLibraryA( SysPath );
                }
        }
        if( !GCifDll )
        {
                debugf( NAME_Error, TEXT("CIFDrv: ati3dcif.dll NOT FOUND - the CIF runtime ships with the ATI Rage Pro driver package and is NOT part of Windows 98; check \\WINDOWS\\SYSTEM\\ATI3DCIF.DLL (target version 4.10.2628)") );
                LogError( "CIFDrv: ati3dcif.dll not found - install the ATI Rage Pro driver package (the CIF runtime is NOT part of Windows 98)" );
                return 0;
        }

        char ModPath[MAX_PATH + 8];
        ModPath[0] = 0;
        if( GetModuleFileNameA( GCifDll, ModPath, MAX_PATH ) )
                debugf( NAME_Init, TEXT("CIFDrv: ati3dcif.dll loaded from %s"), appFromAnsi( ModPath ) );

        // Resolve every CIF entry point; report the first missing one BY NAME.
        //
        // CIF export forensics - machine-verified by CIFPROBE.EXE on the Rage
        // Pro box (PE export dump of C:\WINDOWS\SYSTEM\ATI3DCIF.DLL 4.10.1.2640)
        // and cross-checked against the export table of runtime 4.12.2696:
        // ati3dcif.dll exports every entry point TWICE and NEVER under a plain
        // undecorated name:
        //   1. "_ATI3DCIF_Init@0"   - the real __stdcall implementation; the
        //      @N suffix is the argument byte count (0/4/8/12/16 here).
        //   2. "ATI3DCIF_Init_lib"  - an exported function POINTER (data) to
        //      the same implementation; it must be DEREFERENCED before use.
        // The 2.2.1 loader resolved plain names only, every GetProcAddress
        // returned NULL, and init died at stage 1 with "missing export
        // ATI3DCIF_Init - wrong CIF runtime version" although the machine runs
        // the known-good 4.10.1.2640.  The ladder below tries the plain name,
        // then the stdcall-decorated name, then the _lib pointer (dereferenced),
        // so every known CIF runtime export layout resolves.
        static const struct { const char* Base; INT ArgBytes; void** Ptr; } Exports[] =
        {
                { "ATI3DCIF_Init",                  0,  (void**)&Init                  },
                { "ATI3DCIF_Term",                  0,  (void**)&Term                  },
                { "ATI3DCIF_GetInfo",               4,  (void**)&GetInfo               },
                { "ATI3DCIF_TextureReg",            8,  (void**)&TextureReg            },
                { "ATI3DCIF_TextureUnreg",          4,  (void**)&TextureUnreg          },
                { "ATI3DCIF_TexturePaletteCreate",  12, (void**)&TexturePaletteCreate  },
                { "ATI3DCIF_TexturePaletteDestroy", 4,  (void**)&TexturePaletteDestroy },
                { "ATI3DCIF_ContextCreate",         0,  (void**)&ContextCreate         },
                { "ATI3DCIF_ContextDestroy",        4,  (void**)&ContextDestroy        },
                { "ATI3DCIF_ContextSetState",       12, (void**)&ContextSetState       },
                { "ATI3DCIF_RenderBegin",           4,  (void**)&RenderBegin           },
                { "ATI3DCIF_RenderEnd",             0,  (void**)&RenderEnd             },
                { "ATI3DCIF_RenderPrimStrip",       8,  (void**)&RenderPrimStrip       },
                { "ATI3DCIF_RenderPrimList",        8,  (void**)&RenderPrimList        },
        };
        const INT NumExports = (INT)( sizeof(Exports) / sizeof(Exports[0]) );
        INT i;
        INT NumPlain = 0, NumDecorated = 0, NumLibPtr = 0;
        char TryName[64];
        void* P = NULL;
        const char* Missing = NULL;
        for( i=0; i<NumExports; i++ )
        {
                // Form 1: plain undecorated name (absent on 4.10.x/4.12.x runtimes;
                // tried first so hypothetical clean-name builds also resolve).
                P = (void*)GetProcAddress( GCifDll, Exports[i].Base );
                if( P )
                {
                        *Exports[i].Ptr = P;
                        NumPlain++;
                        continue;
                }
                // Form 2: stdcall-decorated implementation name - the form the real
                // 4.10.1.2640 on the target machine resolves (probe-verified), and
                // the exact match for the WINAPI function typedefs in CifApi.h.
                wsprintfA( TryName, "_%s@%i", Exports[i].Base, (INT)Exports[i].ArgBytes );
                P = (void*)GetProcAddress( GCifDll, TryName );
                if( P )
                {
                        *Exports[i].Ptr = P;
                        NumDecorated++;
                        continue;
                }
                // Form 3: the _lib companion export is a POINTER to the
                // implementation - dereference it instead of calling through the
                // exported data address itself.
                wsprintfA( TryName, "%s_lib", Exports[i].Base );
                P = (void*)GetProcAddress( GCifDll, TryName );
                if( P )
                        P = *((void**)P);
                if( P )
                {
                        *Exports[i].Ptr = P;
                        NumLibPtr++;
                        continue;
                }
                if( !Missing )
                        Missing = Exports[i].Base;
        }
        if( Missing )
        {
                debugf( NAME_Error, TEXT("CIFDrv: ati3dcif.dll exposes no usable %s entry point - tried %s, _%s@<argbytes> and %s_lib (all absent); this file is not a CIF runtime"), appFromAnsi( Missing ), appFromAnsi( Missing ), appFromAnsi( Missing ), appFromAnsi( Missing ) );
                LogError( "CIFDrv: ati3dcif.dll exports missing in all three known export forms (plain / _Name@N / Name_lib)" );
                FreeLibrary( GCifDll );
                GCifDll = NULL;
                return 0;
        }
        debugf( NAME_Init, TEXT("CIFDrv: stage 1 OK - all %i CIF entry points resolved (decorated=%i, lib-ptr=%i, plain=%i)"), NumExports, (INT)NumDecorated, (INT)NumLibPtr, (INT)NumPlain );
        return 1;
}

void FCifApi::Unload()
{
        if( GCifDll )
        {
                FreeLibrary( GCifDll );
                GCifDll = NULL;
        }
}

void FCifApi::LogError( const char* Msg )
{
        OutputDebugStringA( Msg );
        OutputDebugStringA( "\r\n" );
        if( GCifLogEnabled && GCifLogFile )
        {
                DWORD Written = 0;
                WriteFile( GCifLogFile, Msg, lstrlenA(Msg), &Written, NULL );
                WriteFile( GCifLogFile, "\r\n", 2, &Written, NULL );
        }
}

/*---------------------------------------------------------------------------------------
        Class implementation.
---------------------------------------------------------------------------------------*/
IMPLEMENT_CLASS(UCIFRenderDevice);

/*---------------------------------------------------------------------------------------
        Construction / configuration defaults.  The engine loads actual values from
        [CIFDrv.CIFRenderDevice] in the game .ini (CLASS_Config).
---------------------------------------------------------------------------------------*/
UCIFRenderDevice::UCIFRenderDevice()
{
        // Point sampling by default: on a 4 MB Rage Pro, bilinear
        // magnification roughly doubles the fill cost of every textured
        // pixel.  Set UseBilinear=1 in the .ini for GL-quality filtering.
        UseBilinear        = 0;
        UseMipmaps         = 1;
        UsePrecache        = 1;
        UseVSync           = 1;
        UseDither          = 1;
        UseLightmaps       = 1;
        // Single-level linear VQ with vertex lighting and a 35% world light floor.
        NoVQ               = 0;
        VQMips             = 0;
        VQModulate         = 1;
        WorldLightFloor    = 35;
        VQTile             = 0;
        FlipZ              = 0;
        FlipY              = 0;
        // 2.2.4 (GFX1 round): texture data MUST live in local video memory -
        // system-memory texture pointers sample garbage on this stack
        // (probe S9 tests 3/10/11/12/13; S12 proved nothing is ever
        // copied).  UseAGPTextures is GONE: there is no working AGP
        // texture path to switch to.
        //
        // 2 MB local-VRAM texture arena behind the flip chain + z buffer
        // of a 4 MB board; 0 = grow until DirectDraw refuses.
        MaxTextureCacheMB  = 2;

        Viewport           = NULL;
        SizeX              = 0;
        SizeY              = 0;
        ColorBytes         = 2;
        bFullscreen        = 1;
        hRC                = NULL;
        bCifLoaded         = 0;
        bCifInited         = 0;
        bHardwareReady     = 0;
        bFrameActive       = 0;
        bFrameDrawn        = 0;
        RenderBeginFails   = 0;
        LockBackFails      = 0;
        bHasComposite      = 0;
        bHasZBuffer        = 0;
        FlashScale         = FPlane(0,0,0,0);
        FlashFog           = FPlane(0,0,0,0);
        FrameCounter       = Presented = FlipFailures = 0;
        StatSurfs          = 0;
        StatFogMaps        = 0;
        StatPolys          = 0;
        StatTiles          = 0;
        StatTexSwitches    = 0;
        StatBatches        = 0;
        LogStats           = 1;
        LogStatsInterval   = 64;
        LogSpam            = 0;
        VQPlace            = 1;
        // 2.3.13: 1 = masked textures keep the SDK texel operations
        // (ALPHA_MASK on 1555, CHROMAKEY on VQ); 0 = TEXOP_NONE - the
        // machine A/B for the never-probe-tested texop paths.
        MaskTexop          = 1;
        StatCifErrs        = 0;
        CifErrLogged       = 0;
        Pending = NULL;
        Recording = 0;
        BatchVerts         = NULL;
        BatchPtrs          = NULL;
        BatchMaxTris       = 0;
        BatchNumTris       = 0;
        SubmitSerial       = 0;
        ZClearSerial       = 0;
        SceneFogColor.u32All = 0;

        appMemzero( &Info, sizeof(Info) );
        appMemzero( &State, sizeof(State) );
        State.Valid = 0;
}

/*---------------------------------------------------------------------------------------
        Small helpers.
---------------------------------------------------------------------------------------*/

// Projected screen-space vertex components.
struct FCifProj
{
        FLOAT X, Y, Z, W;
};

// Match the Knight sample reciprocal curve with Unreal view-space depth.
static FLOAT CifDepthMin = 65536.0f;   // per-frame depth telemetry (D0019)
static FLOAT CifDepthMax = -1.0f;
static FORCEINLINE FLOAT CifDepthFromW( FLOAT W )
{
        FLOAT Z = ( CIF_DEPTH_A - CIF_DEPTH_A * W ) * CIF_Z_SCALE;
        return Clamp( Z, 0.0f, CIF_Z_FAR );
}

static FORCEINLINE FCifProj CifProjectVert( const FSceneNode* Frame, const FVector& View, UBOOL bFlipZ, UBOOL bFlipY )
{
        FCifProj P;
        FLOAT RZ = Frame->Proj.Z / View.Z;
        P.X = View.X * RZ + Frame->FX15 + Frame->XB;
        P.Y = View.Y * RZ + Frame->FY15 + Frame->YB;
        if( bFlipY )
                P.Y = 2.0f * Frame->YB + Frame->Y - P.Y;
        P.W = 1.0f / View.Z;
        P.Z = CifDepthFromW( P.W );
        if( P.Z < CifDepthMin )
                CifDepthMin = P.Z;
        if( P.Z > CifDepthMax )
                CifDepthMax = P.Z;
        if( bFlipZ )
                P.Z = CIF_Z_FAR - P.Z;
        return P;
}

/*---------------------------------------------------------------------------------------
        2.2.5 SCREEN-SPACE CLIPPING (see the round notes in the file header).

        Sutherland-Hodgman against the four edges of the current scene-frame
        rectangle.  The SDK's own header demands this pre-clip (X
        -2048..+2047, Y -4096..+4095) and CIF has no hardware clipping; the
        2.2.4 driver never did it, so near-camera world geometry - whose
        projections legitimately reach tens of thousands of pixels off-screen
        after the near-plane clip - hit the Rage Pro setup engine as undefined
        coordinates and rasterized garbage (the in-game "flashing colors").

        Why linear edge interpolation is exact here: every C3D_VTCF field the
        hardware consumes is either a screen coordinate (x,y), an already
        divided homogeneous value (z = (k1*Z+k2)/w, s = u/w, t = v/w,
        w = 1/w - all linear in screen space per the SDK manual "Texture
        Coordinates" section) or a plain Gouraud attribute (r,g,b,a).  So the
        crossing point computed below is bit-for-bit what the hardware would
        have interpolated.
---------------------------------------------------------------------------------------*/

// One clip plane pass.  (bYAxis, Plane, bKeepLE) selects the edge; "inside"
// is x >= Plane (bKeepLE=0) or x <= Plane (bKeepLE=1), same for y.  All ten
// vertex fields are interpolated along the crossing edge.
static INT CifClipPlane( const C3D_VTCF* In, INT NIn, C3D_VTCF* Out,
                         INT bYAxis, FLOAT Plane, INT bKeepLE )
{
        INT NOut = 0;
        INT i;
        for( i=0; i<NIn; i++ )
{
                const C3D_VTCF* A = &In[i];
                const C3D_VTCF* B = &In[(i+1) % NIn];
                FLOAT VA = bYAxis ? A->y : A->x;
                FLOAT VB = bYAxis ? B->y : B->x;
                FLOAT DA = bKeepLE ? (Plane - VA) : (VA - Plane); // >= 0 inside
                FLOAT DB = bKeepLE ? (Plane - VB) : (VB - Plane);
                if( DA >= 0.0f && NOut < CIF_CLIP_MAX )
                        Out[NOut++] = *A;
                if( ((DA < 0 && DB > 0) || (DA > 0 && DB < 0)) && NOut < CIF_CLIP_MAX )
{
                        FLOAT T = DA / (DA - DB);
                        C3D_VTCF* V = &Out[NOut++];
                        V->x = A->x + (B->x - A->x) * T;
                        V->y = A->y + (B->y - A->y) * T;
                        if( bYAxis ) V->y = Plane; else V->x = Plane;
                V->z = A->z + (B->z - A->z) * T;
                        V->s = A->s + (B->s - A->s) * T;
                        V->t = A->t + (B->t - A->t) * T;
                        V->w = A->w + (B->w - A->w) * T;
                        V->r = A->r + (B->r - A->r) * T;
                        V->g = A->g + (B->g - A->g) * T;
                        V->b = A->b + (B->b - A->b) * T;
                        V->a = A->a + (B->a - A->a) * T;
}
}
        return NOut;
}

// Scratch buffers for the four plane passes (must not alias In/Out).
static C3D_VTCF ClipScratchA[CIF_CLIP_MAX];
static C3D_VTCF ClipScratchB[CIF_CLIP_MAX];

// Clip the screen-space polygon In (NIn verts) to
// [XMin,XMax) x [YMin,YMax); returns the resulting vertex count in Out
// (Out must not alias In).  Returns 0 for empty results.
static INT CifClipScreenRect( const C3D_VTCF* In, INT NIn, C3D_VTCF* Out,
                              FLOAT XMin, FLOAT YMin, FLOAT XMax, FLOAT YMax )
{
        INT N;
        if( NIn <= 0 || NIn > CIF_CLIP_MAX )
                return 0;
        // Most engine-clipped rings need no new intersections.
        INT Inside=0;
        for( ; Inside<NIn; Inside++ )
        {
                const C3D_VTCF& V=In[Inside];
                if( !(V.x>=XMin && V.x<=XMax && V.y>=YMin && V.y<=YMax) ) break;
        }
        if( Inside==NIn )
        {
                memcpy(Out,In,NIn*sizeof(C3D_VTCF));
                return NIn;
        }
        N = CifClipPlane( In, NIn, ClipScratchA, 0, XMin, 0 );
        if( N < 3 ) return 0;
        N = CifClipPlane( ClipScratchA, N, ClipScratchB, 0, XMax, 1 );
        if( N < 3 ) return 0;
        N = CifClipPlane( ClipScratchB, N, ClipScratchA, 1, YMin, 0 );
        if( N < 3 ) return 0;
        N = CifClipPlane( ClipScratchA, N, Out, 1, YMax, 1 );
        if( N < 3 ) return 0;
        return N;
}

// Depth for engine "z" parameters (DrawTile / Draw2D* pass view-space Z).
// Same curve as the projected vertices, so z-buffered tiles/HUD sort
// against the world exactly like Epic's D3DDrv (RHW = 1/Z).
static FORCEINLINE FLOAT CifZmap( FLOAT ViewZ, UBOOL bFlipZ )
{
        FLOAT Z = CifDepthFromW( 1.0f / Max( ViewZ, 0.0001f ) );
        if( Z < CifDepthMin )
                CifDepthMin = Z;
        if( Z > CifDepthMax )
                CifDepthMax = Z;
        return bFlipZ ? (CIF_Z_FAR - Z) : Z;
}

static FORCEINLINE C3D_COLOR CifColor( FLOAT R, FLOAT G, FLOAT B, FLOAT A )
{
        C3D_COLOR C;
        C.r = (unsigned char) Clamp( CifRound(Clamp(R,0.f,1.f)*255.0f), 0, 255 );
        C.g = (unsigned char) Clamp( CifRound(Clamp(G,0.f,1.f)*255.0f), 0, 255 );
        C.b = (unsigned char) Clamp( CifRound(Clamp(B,0.f,1.f)*255.0f), 0, 255 );
        C.a = (unsigned char) Clamp( CifRound(Clamp(A,0.f,1.f)*255.0f), 0, 255 );
        return C;
}

// Scene clear color -> the DWORD DDBLT_COLORFILL expects for the 16-bit
// display format (565 or 555, detected at Init; the SDK samples fill raw
// format words the same way).  DDraw 16bpp layout: red in the HIGH bits.
static FORCEINLINE DWORD CifClearPixel( const FPlane& C, C3D_UINT32 Fmt )
{
        INT R = Clamp( CifRound(Clamp(C.X,0.f,1.f)*255.0f), 0, 255 );
        INT G = Clamp( CifRound(Clamp(C.Y,0.f,1.f)*255.0f), 0, 255 );
        INT B = Clamp( CifRound(Clamp(C.Z,0.f,1.f)*255.0f), 0, 255 );
        if( Fmt == C3D_EPF_RGB565 )
                return ((R >> 3) << 11) | ((G >> 2) << 5) | (B >> 3);
        return ((R >> 3) << 10) | ((G >> 3) << 5) | (B >> 3);
}

// Unreal lightmaps are normally BGRA7777. Filter colors, never palette
// indices or the unused padding outside UClamp/VClamp.
struct FCifLight
{
        FLOAT R, G, B, A;
};

static FORCEINLINE FCifLight CifLightTexel( const FTextureInfo* Info, const BYTE* Data, INT Index )
{
        FCifLight L;
        L.A = 0;
        if( Info->Format == TEXF_P8 )
        {
                BYTE I = Data[Index];
                const FColor* P = Info->Palette;
                L.R = P ? P[I].R : I;
                L.G = P ? P[I].G : I;
                L.B = P ? P[I].B : I;
        }
        else
        {
                const BYTE* C = Data + 4*Index;
                L.R = C[2]; L.G = C[1]; L.B = C[0]; L.A = C[3];
        }
        return L;
}

static FORCEINLINE FCifLight CifLightMix( FCifLight A, FCifLight B, FLOAT T )
{
        A.R += (B.R-A.R)*T;
        A.G += (B.G-A.G)*T;
        A.B += (B.B-A.B)*T;
        A.A += (B.A-A.A)*T;
        return A;
}

static void CifSampleLightmap( FTextureInfo* Info, FLOAT U, FLOAT V, C3D_VTCF* Out, INT Fog=0 )
{
        Out->r = Out->g = Out->b = Fog ? 0.f : 255.f;
        if( Fog ) Out->a=0.f;
        if( !Info || Info->NumMips < 1 || !Info->Mips[0] || !Info->Mips[0]->DataPtr )
                return;
        if( Info->Format != TEXF_RGBA7 && Info->Format != TEXF_P8 && Info->Format != TEXF_RGBA8 )
                return;
        FMipmapBase* Mip = Info->Mips[0];
        INT Pitch = Mip->USize, Rows = Mip->VSize;
        if( Pitch < 1 || Rows < 1 )
                return;
        INT MaxX = (Info->UClamp > 0 && Info->UClamp < Pitch ? Info->UClamp : Pitch)-1;
        INT MaxY = (Info->VClamp > 0 && Info->VClamp < Rows ? Info->VClamp : Rows)-1;
        FLOAT X = Clamp( U*Info->USize-0.5f, 0.f, (FLOAT)MaxX );
        FLOAT Y = Clamp( V*Info->VSize-0.5f, 0.f, (FLOAT)MaxY );
        INT X0 = (INT)appFloor(X), Y0 = (INT)appFloor(Y);
        INT X1 = Min(X0+1,MaxX), Y1 = Min(Y0+1,MaxY);
        const BYTE* Data = (const BYTE*)Mip->DataPtr;
        FCifLight A = CifLightMix( CifLightTexel(Info,Data,Y0*Pitch+X0),
                                    CifLightTexel(Info,Data,Y0*Pitch+X1), X-X0 );
        FCifLight B = CifLightMix( CifLightTexel(Info,Data,Y1*Pitch+X0),
                                    CifLightTexel(Info,Data,Y1*Pitch+X1), X-X0 );
        FCifLight L = CifLightMix( A, B, Y-Y0 );
        FLOAT Scale = Info->Format == TEXF_RGBA8 ? 1.f : 2.f;
        if( Fog ) Out->a=Min(255.f,L.A*Scale);
        Out->r = Min(255.f,L.R*Scale);
        Out->g = Min(255.f,L.G*Scale);
        Out->b = Min(255.f,L.B*Scale);
}

// Working vertex for complex surfaces (clipped in view space).
struct FCifCpxVert
{
        FVector View;     // view-space position
        FLOAT   U, V;     // base texture coords, surface-axis world units (pan included)
        FLOAT   LU, LV;   // lightmap coords, surface-axis world units (pan included)
};
// Scratch buffers (file-scope; the device object is not reentrant).
// 2.2.5: Clipped holds CIF_CLIP_MAX entries - the near clip can grow a
// 128-vertex ring by one vertex.
static FCifCpxVert Clipped[CIF_CLIP_MAX];
// 2.2.5: screen-clip destination for the projected VTCF rings.
static C3D_VTCF ScreenClipped[CIF_CLIP_MAX];

// Primitive submission: consecutive same-state triangles are BATCHED into
// one ATI3DCIF_RenderPrimList call (genuine ATI3DCIF.H: with C3D_EPRIM_TRI
// set, RenderPrimList consumes 3 vertices per triangle).  Rings are fanned
// into the batch (a convex ring triangulates exactly as a fan - each triangle
// once), so the rasterized result is identical to the old per-polygon strips;
// only the number of CIF driver calls collapses (per-call overhead = kernel
// transition + FIFO setup in ati3dcif.dll, the actual 14FPS bottleneck).

/*---------------------------------------------------------------------------------------
        CIF state cache.
---------------------------------------------------------------------------------------*/
// Each group becomes valid only after all its CIF calls succeed.
enum ECifCachedGroup
{
        CIF_VALID_FILTER = 1,
        CIF_VALID_BLEND = 2,
        CIF_VALID_TEXOP = 4,
        CIF_VALID_SHADE = 8,
        CIF_VALID_LIGHT = 16,
        CIF_VALID_TEXTURE = 32,
        CIF_VALID_DEPTH = 64,
        CIF_VALID_SOLID = 128
};

void UCIFRenderDevice::ResetBatchState()
{
        FlushBatch();
        State.Valid = 0;
}

void UCIFRenderDevice::SetFilter( C3D_ETEXFILTER Filter )
{
        if( (State.Valid & CIF_VALID_FILTER) && State.Filter == Filter ) return;
        FlushBatch();
        State.Filter = Filter;
        State.Valid &= ~CIF_VALID_FILTER;
        C3D_EC Result0 = CifSetState( C3D_ERS_TMAP_FILTER, &Filter );
        if( Result0 == C3D_EC_OK )
                State.Valid |= CIF_VALID_FILTER;
}

void UCIFRenderDevice::SetBlend( C3D_EASRC Src, C3D_EADST Dst )
{
        if( (State.Valid & CIF_VALID_BLEND) && State.BlendSrc == Src && State.BlendDst == Dst ) return;
        FlushBatch();
        State.BlendSrc = Src;
        State.BlendDst = Dst;
        State.Valid &= ~CIF_VALID_BLEND;
        C3D_EC Result0 = CifSetState( C3D_ERS_ALPHA_SRC, &Src );
        C3D_EC Result1 = CifSetState( C3D_ERS_ALPHA_DST, &Dst );
        if( Result0 == C3D_EC_OK && Result1 == C3D_EC_OK )
                State.Valid |= CIF_VALID_BLEND;
}

void UCIFRenderDevice::SetTexOp( C3D_ETEXOP Op )
{
        if( (State.Valid & CIF_VALID_TEXOP) && State.TexOp == Op ) return;
        FlushBatch();
        State.TexOp = Op;
        State.Valid &= ~CIF_VALID_TEXOP;
        C3D_EC Result0 = CifSetState( C3D_ERS_TMAP_TEXOP, &Op );
        if( Result0 == C3D_EC_OK )
                State.Valid |= CIF_VALID_TEXOP;
}

void UCIFRenderDevice::SetShade( C3D_ESHADE Shade )
{
        if( (State.Valid & CIF_VALID_SHADE) && State.Shade == Shade ) return;
        FlushBatch();
        State.Shade = Shade;
        State.Valid &= ~CIF_VALID_SHADE;
        C3D_EC Result0 = CifSetState( C3D_ERS_SHADE_MODE, &Shade );
        if( Result0 == C3D_EC_OK )
                State.Valid |= CIF_VALID_SHADE;
}

void UCIFRenderDevice::SetTMapLight( C3D_ETLIGHT Light )
{
        if( (State.Valid & CIF_VALID_LIGHT) && State.TMapLight == Light ) return;
        FlushBatch();
        State.TMapLight = Light;
        State.Valid &= ~CIF_VALID_LIGHT;
        C3D_EC Result0 = CifSetState( C3D_ERS_TMAP_LIGHT, &Light );
        if( Result0 == C3D_EC_OK )
                State.Valid |= CIF_VALID_LIGHT;
}

void UCIFRenderDevice::SetTMapEnable( C3D_BOOL En, C3D_HTX Handle )
{
        if( (State.Valid & CIF_VALID_TEXTURE) && State.TMapEnable == En && (!En || State.TMapHandle == Handle) ) return;
        FlushBatch();
        if( !(State.Valid & CIF_VALID_TEXTURE) || State.TMapHandle != Handle )
                StatTexSwitches++;
        C3D_BOOL ChangeEnable = !(State.Valid & CIF_VALID_TEXTURE) || State.TMapEnable != En;
        State.TMapEnable = En;
        State.TMapHandle = Handle;
        State.Valid &= ~CIF_VALID_TEXTURE;
        C3D_EC Result0 = CifSetState( C3D_ERS_TMAP_SELECT, &Handle );
        C3D_EC Result1 = ChangeEnable ? CifSetState( C3D_ERS_TMAP_EN, &En ) : C3D_EC_OK;
        if( Result0 == C3D_EC_OK && Result1 == C3D_EC_OK )
                State.Valid |= CIF_VALID_TEXTURE;
}

void UCIFRenderDevice::SetZMode( C3D_EZCMP Cmp, C3D_EZMODE Mode )
{
        // A fresh context defaults to Z_MODE_OFF. Without a bound surface
        // never issue depth writes, including the clear quad.
        if( !bHasZBuffer )
                return;
        if( FlipZ && Cmp == C3D_EZCMP_LEQUAL )
                Cmp = C3D_EZCMP_GEQUAL;
        if( (State.Valid & CIF_VALID_DEPTH) && State.ZCmp == Cmp && State.ZMode == Mode ) return;
        FlushBatch();
        State.ZCmp  = Cmp;
        State.ZMode = Mode;
        State.Valid &= ~CIF_VALID_DEPTH;
        C3D_EC Result0 = CifSetState( C3D_ERS_Z_CMP_FNC, &Cmp );
        C3D_EC Result1 = CifSetState( C3D_ERS_Z_MODE, &Mode );
        if( Result0 == C3D_EC_OK && Result1 == C3D_EC_OK )
                State.Valid |= CIF_VALID_DEPTH;
}

void UCIFRenderDevice::SetSolidColor( const C3D_COLOR& Color )
{
        if( (State.Valid & CIF_VALID_SOLID) && State.SolidColor == Color.u32All ) return;
        FlushBatch();
        State.SolidColor = Color.u32All;
        State.Valid &= ~CIF_VALID_SOLID;
        C3D_EC Result0 = CifSetState( C3D_ERS_SOLID_CLR, (C3D_PRSDATA)&Color );
        if( Result0 == C3D_EC_OK )
                State.Valid |= CIF_VALID_SOLID;
}

// UE1 PolyFlags -> CIF blend / z / texel-op states (mirrors OpenGLDrv SetBlend).
void UCIFRenderDevice::SetPolyBlend( FCifTexture* Tex, DWORD PolyFlags )
{
        // Unreal's precedence rules.
        if( !(PolyFlags & (PF_Translucent|PF_Modulated)) )
                PolyFlags |= PF_Occlude;
        else if( PolyFlags & PF_Translucent )
                PolyFlags &= ~PF_Masked;

        if( PolyFlags & PF_Translucent )
                SetBlend( C3D_EASRC_ONE, C3D_EADST_INVSRCCLR );   // glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR)
        else if( PolyFlags & PF_Modulated )
                SetBlend( C3D_EASRC_DSTCLR, C3D_EADST_SRCCLR );   // glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR)
        else if( PolyFlags & PF_Highlighted )
                SetBlend( C3D_EASRC_ONE, C3D_EADST_INVSRCALPHA ); // glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA)
        else
                SetBlend( C3D_EASRC_ONE, C3D_EADST_ZERO );        // opaque

        // Epic D3DDrv: D3DCMP_LESSEQUAL for all z-buffered drawing (und3d.cpp
        // SetBlending).  Under the w-buffer depth curve FARTHER = LARGER z, so
        // the closest fragment is the one with the SMALLEST z.
        SetZMode( C3D_EZCMP_LEQUAL, (PolyFlags & PF_Occlude) ? C3D_EZMODE_TESTON_WRITEZ : C3D_EZMODE_TESTON );
        // 2.2.5 masking: the SDK manual defines C3D_ETEXOP_ALPHA_MASK as "the
        // data in the alpha channel is used as a bit field ... least
        // significant bit 0 = texel not drawn".  On the 555 display the cache
        // packs that bit into every texel at upload (palette entry 0 for P8,
        // source alpha for RGBA7/RGBA8), which masks ALL masked textures
        // including the RGBA7/RGBA8 sprites the old chroma-key path could
        // never mask (its key was only set for P8).  On a 565 display there
        // is no alpha bit - fall back to the P8 chroma key.
        if( (PolyFlags & PF_Masked) && MaskTexop )
        {
                // 2.3.12: VQ codebook words are RGB565 (Mandrill.vqt proof)
                // and carry NO alpha bit, so ALPHA_MASK would kill texels at
                // random (bit 15 is the red MSB in 565).  Masked VQ textures
                // use the chroma key instead: UVQConv keeps transparent
                // texels in word 0x0000 (black) and the TMAP chroma key is
                // black (SDK Example 2).  RGB1555 masking is unchanged.
                // 2.3.13: MaskTexop=0 (ini) selects TEXOP_NONE here - the
                // zero-rebuild A/B for the texop paths never probe-tested
                // (the 2.2.5 header note); masked textures then draw
                // unmasked (opaque rectangles) which the machine can see.
                if( Tex && Tex->bVQ )
                        SetTexOp( C3D_ETEXOP_CHROMAKEY );
                else
                        SetTexOp( (DDraw.GetDrawPixelFormat() == C3D_EPF_RGB1555)
                                ? C3D_ETEXOP_ALPHA_MASK : C3D_ETEXOP_CHROMAKEY );
        }
        else
                SetTexOp( C3D_ETEXOP_NONE );
        SetShade( C3D_ESH_SMOOTH );
}

/*---------------------------------------------------------------------------------------
        Primitive submission.
---------------------------------------------------------------------------------------*/
void UCIFRenderDevice::SubmitTriangles( C3D_EPRIM Prim, INT NumVerts, const C3D_VTCF* Buf )
{
        if( !bFrameActive || NumVerts < 2 || !Buf )
                return;
        SubmitSerial++;

        // Triangles and quads go through the batch.  Every CIF state change
        // flushes first (see the Set* functions), so everything pending in
        // BatchVerts is state-uniform and in exact submission order.
        if( (Prim == C3D_EPRIM_TRI || Prim == C3D_EPRIM_QUAD) &&
            BatchVerts && BatchPtrs && BatchMaxTris > 0 && NumVerts-2 <= BatchMaxTris )
        {
                INT NeedTris = (Prim == C3D_EPRIM_QUAD) ? 2 : (NumVerts >= 3 ? NumVerts - 2 : 0);
                if( NeedTris <= 0 )
                        return;
                if( BatchNumTris + NeedTris > BatchMaxTris )
                        FlushBatch();
                // Fan-expand into the pointer list that ATI3DCIF_RenderPrimList
                // consumes (C3D_EPRIM_TRI: 3 vertices per triangle).
                INT i, j;
                for( i=0; i<NeedTris; i++ )
                {
                        INT Idx[3];
                        if( Prim == C3D_EPRIM_QUAD )
                        {
                                static const INT QuadIdx[6] = { 0,1,2, 0,2,3 };
                                Idx[0] = QuadIdx[i*3+0];
                                Idx[1] = QuadIdx[i*3+1];
                                Idx[2] = QuadIdx[i*3+2];
                        }
                        else
                        {
                                Idx[0] = 0;
                                Idx[1] = i + 1;
                                Idx[2] = i + 2;
                        }
                        for( j=0; j<3; j++ )
                        {
                                C3D_VTCF* V = &BatchVerts[(BatchNumTris + i)*3 + j];
                                *V = Buf[Idx[j]];
                                BatchPtrs[(BatchNumTris + i)*3 + j] = (void*) V;
                        }
                }
                BatchNumTris += NeedTris;
                return;
        }

        // The input is a fan. Preserve that topology even if the batch
        // allocation failed. A single strip would connect different vertices.
        FlushBatch();
        if( Prim == C3D_EPRIM_TRI || Prim == C3D_EPRIM_QUAD )
        {
                C3D_EPRIM Tri = C3D_EPRIM_TRI;
                C3D_VTCF QV[3];
                QV[0] = Buf[0];
                CifSetState( C3D_ERS_PRIM_TYPE, &Tri );
                for( INT t=1; t+1<NumVerts; t++ )
                {
                        QV[1] = Buf[t];
                        QV[2] = Buf[t+1];
                        CifRenderStrip( (C3D_VSTRIP) QV, 3 );
                        StatBatches++;
                }
                return;
        }
        CifSetState( C3D_ERS_PRIM_TYPE, &Prim );
        CifRenderStrip( (C3D_VSTRIP) Buf, (C3D_UINT32) NumVerts );
        StatBatches++;
}

/*---------------------------------------------------------------------------------------
        Batch flush: ONE ATI3DCIF_RenderPrimList call for everything queued
        since the last CIF state change.
---------------------------------------------------------------------------------------*/
void UCIFRenderDevice::FlushBatch()
{
        if( BatchNumTris <= 0 || !bFrameActive || !BatchVerts || !BatchPtrs )
        {
                BatchNumTris = 0;
                return;
        }
        C3D_EPRIM Prim = C3D_EPRIM_TRI;
        CifSetState( C3D_ERS_PRIM_TYPE, &Prim );
        CifRenderList( BatchPtrs, (C3D_UINT32)( BatchNumTris * 3 ) );
        StatBatches++;
        BatchNumTris = 0;
}

/*---------------------------------------------------------------------------------------
        Init / SetRes / Exit / Flush.
---------------------------------------------------------------------------------------*/
UBOOL UCIFRenderDevice::Init( UViewport* InViewport, INT NewX, INT NewY, INT NewColorBytes, UBOOL Fullscreen )
{
        guard(UCIFRenderDevice::Init);
        Viewport = InViewport;

        // Build banner: the log line proving WHICH build is on the machine.
        // (Stale-build incident: a previous zip still refused 32-bit requests
        // with "only 16-bit color supported (request: 4 bytes)", so the engine
        // silently bound SoftDrv and the game ran at software speed.)
        debugf( NAME_Init, TEXT("CIFDrv 2.3.21 (UVQConv VQ textures): Init request %ix%i, %i bytes/px, fullscreen=%i"), NewX, NewY, NewColorBytes, (INT)Fullscreen );
        debugf( NAME_Init, TEXT("CIFDrv: viewport=0x%08X hwnd=0x%08X (any nonzero fullscreen flag means fullscreen)"),
                (INT)InViewport, InViewport ? (INT)InViewport->GetWindow() : 0 );

        // Epic's D3DDrv pattern (und3d.cpp): Init with a NULL viewport is a
        // capability probe (diagnostics) and must not touch the display.
        if( !InViewport )
        {
                UBOOL bProbe = FCifApi::Load() ? 1 : 0;
                debugf( NAME_Init, TEXT("CIFDrv: test-only probe (NULL viewport): CIF runtime %s"), bProbe ? TEXT("present") : TEXT("MISSING") );
                return bProbe;
        }

        // Device capability flags (UnRenDev.h BITFIELDs, engine-visible).
        SpanBased            = 0;
        FullscreenOnly       = 1;
        SupportsFogMaps      = 1;
        SupportsDistanceFog  = 0;
        VolumetricLighting   = 1;
        ShinySurfaces        = 0;
        Coronas              = 1;
        HighDetailActors     = 1;
        SupportsTC           = 0;
        PrecacheOnFlip       = 0;
        SupportsLazyTextures = 0;
        PrefersDeferredLoad  = UsePrecache;
#if defined(CIFDRV_ENGINE_UT)
        DetailTextures       = 0;   // UT-only member: the vertex-lit path cannot
                                    // afford a second textured pass on a Rage Pro.
#endif

        // No strings are needed here. Keep the Win98 import table ANSI.
        Modes.Empty();
        for( INT i=0; ; i++ )
        {
                DEVMODEA Tmp;
                appMemzero(&Tmp,sizeof(Tmp));
                Tmp.dmSize = sizeof(Tmp);
                if( !EnumDisplaySettingsA(NULL,i,&Tmp) )
                        break;
                Modes.AddUniqueItem( FPlane(Tmp.dmPelsWidth,Tmp.dmPelsHeight,Tmp.dmBitsPerPel,Tmp.dmDisplayFrequency) );
        }
        return SetRes( NewX, NewY, NewColorBytes, Fullscreen );
        unguard;
}

C3D_BOOL UCIFRenderDevice::InitHardware( INT NewX, INT NewY )
{
        guard(UCIFRenderDevice::InitHardware);

        // 1) Resolve ati3dcif.dll.
        if( !bCifLoaded )
        {
                if( !FCifApi::Load() )
                {
                        debugf( NAME_Error, TEXT("CIFDrv: InitHardware FAILED at stage 1 (CIF runtime missing or invalid - see the CIFDrv lines above)") );
                        return 0;
                }
                bCifLoaded = 1;
        }

        // 2) DirectDraw exclusive fullscreen + display mode set.
        //    (Must happen BEFORE ATI3DCIF_Init - ATI SDK requirement, and the
        //     sequence Epic's D3DDrv uses for its own mode changes.)
        debugf( NAME_Init, TEXT("CIFDrv: stage 2: DirectDraw exclusive fullscreen %ix%i (mode set MUST precede ATI3DCIF_Init per the ATI SDK)"), NewX, NewY );
        if( !DDraw.Init( (HWND)Viewport->GetWindow(), NewX, NewY ) )
        {
                debugf( NAME_Error, TEXT("CIFDrv: InitHardware FAILED at stage 2 (DirectDraw - see the 'CIFDrv DDraw FAILED' line above)") );
                return 0;
        }

        // 3) CIF module init + capability query.
        if( !bCifInited )
        {
                debugf( NAME_Init, TEXT("CIFDrv: stage 3: ATI3DCIF_Init (display is now exclusive 16bpp as the SDK requires)") );
                C3D_EC Ec = FCifApi::Init();
                if( Ec != C3D_EC_OK )
                {
                        debugf( NAME_Error, TEXT("CIFDrv: InitHardware FAILED at stage 3: ATI3DCIF_Init returned %i = %s (typical cause: the installed ati3dcif.dll does not match the installed ATI display driver)"), (INT)Ec, CifECName(Ec) );
                        DDraw.Exit();
                        return 0;
                }
                bCifInited = 1;
                appMemzero( &Info, sizeof(Info) );
                Info.u32Size = sizeof(Info);
                if( FCifApi::GetInfo( &Info ) != C3D_EC_OK )
                {
                        debugf( NAME_Init, TEXT("CIFDrv: ATI3DCIF_GetInfo failed - capability flags unavailable") );
                        appMemzero( &Info, sizeof(Info) );
                }
                bHasComposite = (Info.u32CIFCaps2 & C3D_CAPS2_TEXTURE_COMPOSITE) ? 1 : 0;
                bHasZBuffer   = (Info.u32CIFCaps1 & C3D_CAPS1_Z_BUFFER) ? 1 : 0;
                debugf( NAME_Init, TEXT("CIFDrv: CIF runtime ready, RAM %iK, composite=%i zbuffer=%i"),
                        (INT)(Info.u32TotalRAM/1024), (INT)bHasComposite, (INT)bHasZBuffer );
                debugf( NAME_Init, TEXT("CIFDrv: caps1=0x%08X caps2=0x%08X ASIC=%04X rev=%i ci8=%i"),
                        (INT)Info.u32CIFCaps1, (INT)Info.u32CIFCaps2, (INT)Info.u32ASICID,
                        (INT)Info.u32ASICRevision, (INT)((Info.u32CIFCaps1 & C3D_CAPS1_CI8_TMAP)!=0) );
        }

        // 4) Rendering context + system-memory z buffer.
        debugf( NAME_Init, TEXT("CIFDrv: stage 4: ATI3DCIF_ContextCreate") );
        if( !hRC )
        {
                hRC = FCifApi::ContextCreate();
                if( !hRC )
                {
                        debugf( NAME_Error, TEXT("CIFDrv: InitHardware FAILED at stage 4: ContextCreate returned NULL") );
                        DDraw.Exit();
                        return 0;
                }
        }
        // The z buffer must live in VIDEO MEMORY for the Rage Pro to
        // hardware-address it; it is created as a DirectDraw surface
        // attached to the flip chain in FCifDDraw::Init (ATI SDK sample
        // RPROEX1 pattern).  No host-memory fallback: a system-memory Z
        // pointer drops ati3dcif.dll into its software emulation path.
        if( bHasZBuffer && !DDraw.HasZSurface() )
        {
                debugf( NAME_Init, TEXT("CIFDrv: no VRAM z surface - depth buffer disabled") );
                bHasZBuffer = 0;
        }

        // Batch buffers (see SubmitTriangles): consecutive same-state
        // primitives merge into ONE ATI3DCIF_RenderPrimList call.
        if( !BatchVerts )
        {
                BatchMaxTris = 2048;
                BatchVerts   = (C3D_VTCF*) appMalloc( BatchMaxTris*3*sizeof(C3D_VTCF), TEXT("CIFDrv_BatchVerts") );
                BatchPtrs    = (void**)    appMalloc( BatchMaxTris*3*sizeof(void*),    TEXT("CIFDrv_BatchPtrs") );
                BatchNumTris = 0;
                if( !BatchVerts || !BatchPtrs )
                {
                        if( BatchVerts ){ appFree( BatchVerts ); BatchVerts = NULL; }
                        if( BatchPtrs ){ appFree( BatchPtrs ); BatchPtrs = NULL; }
                        BatchMaxTris = 0;  // SubmitTriangles falls back to direct strips
                        debugf( NAME_Init, TEXT("CIFDrv: batch buffers unavailable - falling back to direct strip submission") );
                }
        }

        bHardwareReady = 1;
        debugf( NAME_Init, TEXT("CIFDrv: InitHardware OK - context=0x%08X zbuffer=%i"), (INT)hRC, (INT)bHasZBuffer );
        return 1;
        unguard;
}

void UCIFRenderDevice::ExitHardware()
{
        guard(UCIFRenderDevice::ExitHardware);
        if( Recording ) bFrameActive=0;
        Recording=0;
        BatchNumTris=0;
        if( Pending )
        {
                if( Pending->Vertices ) appFree(Pending->Vertices);
                if( Pending->Commands ) appFree(Pending->Commands);
                appFree(Pending);
                Pending=NULL;
        }
        if( bFrameActive )
        {
                FCifApi::RenderEnd();
                bFrameActive = 0;
        }
        if( hRC )
        {
                FCifApi::ContextDestroy( hRC );
                hRC = NULL;
        }
        bHardwareReady = 0;
        if( BatchVerts ){ appFree( BatchVerts ); BatchVerts = NULL; }
        if( BatchPtrs ){ appFree( BatchPtrs ); BatchPtrs = NULL; }
        BatchMaxTris = 0;
        BatchNumTris = 0;
        DDraw.Exit();
        if( bCifInited )
        {
                FCifApi::Term();
                bCifInited = 0;
        }
        ResetBatchState();
        unguard;
}

/*---------------------------------------------------------------------------------------
        2.3.11 DIRECT INI READS.  The UT432 StaticConstructor/CPF_Config pattern
        (the und3d.cpp recipe this class copied) never delivered a value on
        Unreal 226: BOTH 2.3.10 machine logs print VQPlace=0 with VQPlace=1 in
        Unreal.ini, and Epic's own 226 OpenGLDrv registers no config properties
        at all (the pattern is UT432-only).  These read [CIFDrv.CIFRenderDevice]
        straight through the engine's own GConfig (Core.dll) exactly the way
        Epic's 226 UnEngineWin.h reads [FirstRun]: Filename=NULL = Unreal.ini;
        an absent key keeps the constructor default.  The members are BITFIELD
        (unsigned long) and GetBool wants UBOOL& (signed int), so every bool
        read goes through a local.
---------------------------------------------------------------------------------------*/
static const TCHAR* CifCfgSection = TEXT("CIFDrv.CIFRenderDevice");

static void CifCfgBool( const TCHAR* Key, BITFIELD& M )
{
        UBOOL B = (UBOOL) M;
        GConfig->GetBool( CifCfgSection, Key, B );
        M = B ? 1 : 0;
}

static void CifCfgInt( const TCHAR* Key, INT& M )
{
        INT I = M;
        GConfig->GetInt( CifCfgSection, Key, I );
        M = I;
}


UBOOL UCIFRenderDevice::SetRes( INT NewX, INT NewY, INT NewColorBytes, UBOOL Fullscreen )
{
        guard(UCIFRenderDevice::SetRes);

        debugf( NAME_Init, TEXT("CIFDrv: SetRes %ix%i, %i bytes/px, fullscreen=%i"), NewX, NewY, NewColorBytes, (INT)Fullscreen );

        // CIF is a fullscreen-exclusive 16bpp API on the Rage Pro.
        if( !Fullscreen )
        {
                debugf( NAME_Error, TEXT("CIFDrv: SetRes FAILED: fullscreen flag is 0 (windowed) - ATI CIF on the Rage Pro is exclusive-fullscreen only") );
                return 0;
        }
        // Epic's own D3DDrv NEVER refuses a color-depth request: it takes
        // NewColorBytes by value (UnRenDev.h), finds the closest display mode
        // and informs the engine through Viewport->ResizeViewport().  CIF
        // renders 16bpp only, so NEGOTIATE any request down to 16-bit and
        // continue.  Refusing here (the old behavior) failed Init whenever
        // the game was configured for 32-bit color ([Display] ColorDepth=32,
        // a shipped default); the engine then logged "3d hardware
        // initialization failed", bound SoftDrv, and the game ran at software
        // speed with "cifcaps" unrecognized - CIFDrv was never the active
        // renderer at all.
        if( NewColorBytes != 2 )
        {
                debugf( NAME_Init, TEXT("CIFDrv: game requested %i-byte color; ATI CIF renders 16-bit - negotiating down and continuing"), NewColorBytes );
                NewColorBytes = 2;
        }
        if( NewX < 320 || NewY < 200 )
        {
                debugf( NAME_Init, TEXT("CIFDrv: resolution too small (%ix%i)"), NewX, NewY );
                return 0;
        }

        // Resizing during a queued frame would free its texture handles and vertices.
        if( Recording || bFrameActive )
        {
                debugf(NAME_Error,TEXT("CIFDrv: refused resolution change during frame %i"),FrameCounter);
                return 0;
        }
        // Tear down any previous hardware state, then bring it up in the new mode.
        // Drop every texture and the VRAM arena while DirectDraw is still
        // alive (TexCache.Init would be too late: ExitHardware below
        // releases the DirectDraw object first).
        TexCache.Exit();
        ExitHardware();
        if( !InitHardware( NewX, NewY ) )
        {
                ExitHardware();
                debugf( NAME_Error, TEXT("CIFDrv: SetRes failed during hardware initialization") );
                return 0;
        }

        // CIFDrv already owns the exclusive DirectDraw flip chain.
        // Allow comparison with the original WinDrv flags on the target.
        BITFIELD LegacyViewport = 0;
        CifCfgBool( TEXT("LegacyViewport"), LegacyViewport );
        DWORD Flags = BLIT_Fullscreen;
        if( LegacyViewport )
                Flags |= BLIT_OpenGL;
        UBOOL bResized = Viewport->ResizeViewport( Flags, NewX, NewY, 2 );
        debugf( NAME_Init, TEXT("CIFDrv: stage 5: ResizeViewport(flags=0x%X, %i, %i, 2) returned %i"), (INT)Flags, NewX, NewY, (INT)bResized );
        Presented = FlipFailures = 0;
        if( !bResized )
        {
                debugf( NAME_Error, TEXT("CIFDrv: SetRes FAILED at ResizeViewport - returning 0") );
                ExitHardware();
                return 0;
        }

        SizeX     = NewX;
        SizeY     = NewY;
        ColorBytes= 2;
        bFullscreen = 1;

        // 2.3.11: read every switch DIRECTLY from the ini (see the
        // CifCfgBool/CifCfgInt comment above for why the LoadConfig path
        // is dead code on Unreal 226).  Two lines below prove the reads.
        CifCfgBool( TEXT("UseBilinear"),      UseBilinear );
        CifCfgBool( TEXT("UseMipmaps"),       UseMipmaps );
        CifCfgBool( TEXT("UsePrecache"),      UsePrecache );
#if CIFDRV_ENGINE == 2
        PrefersDeferredLoad = UsePrecache;
        if( !UsePrecache ) PrecacheOnFlip = 0;
        debugf( NAME_Init, TEXT("CIFDrv UT precache v1: UsePrecache=%i, VQ only, no speculative retries"), (INT)UsePrecache );
#endif
        CifCfgBool( TEXT("UseVSync"),         UseVSync );
        CifCfgBool( TEXT("UseDither"),        UseDither );
        BITFIELD FogEnabled = 1;
        CifCfgBool( TEXT("VolumetricLighting"), FogEnabled );
        SupportsFogMaps = VolumetricLighting = FogEnabled ? 1 : 0;
        debugf(NAME_Init,TEXT("CIFDrv: world fog maps=%i"),(INT)SupportsFogMaps);
        CifCfgBool( TEXT("UseLightmaps"),     UseLightmaps );
        CifCfgBool( TEXT("NoVQ"),             NoVQ );
        CifCfgBool( TEXT("VQMips"),           VQMips );
        CifCfgBool( TEXT("VQTile"),           VQTile );
        CifCfgBool( TEXT("VQModulate"),       VQModulate );
        CifCfgBool( TEXT("FlipZ"),            FlipZ );
        CifCfgBool( TEXT("FlipY"),            FlipY );
        CifCfgBool( TEXT("LogStats"),         LogStats );
        CifCfgBool( TEXT("LogSpam"),          LogSpam );
        CifCfgBool( TEXT("VQPlace"),          VQPlace );
        CifCfgBool( TEXT("MaskTexop"),        MaskTexop );
        CifCfgInt ( TEXT("WorldLightFloor"), WorldLightFloor );
        WorldLightFloor = Clamp( WorldLightFloor, 0, 100 );
        debugf( NAME_Init, TEXT("CIFDrv lighting: UseLightmaps=%i WorldLightFloor=%i VQModulate=%i"), (INT)UseLightmaps, WorldLightFloor, (INT)VQModulate );
        CifCfgInt ( TEXT("MaxTextureCacheMB"), MaxTextureCacheMB );
        CifCfgInt ( TEXT("LogStatsInterval"),  LogStatsInterval );
        debugf( NAME_Init, TEXT("CIFDrv cfg [CIFDrv.CIFRenderDevice]: NoVQ=%i VQMips=%i VQTile=%i VQMod=%i VQPlace=%i"),
                (INT)NoVQ, (INT)VQMips, (INT)VQTile, (INT)VQModulate, (INT)VQPlace );
        debugf( NAME_Init, TEXT("CIFDrv cfg: LogStats=%i Interval=%i LogSpam=%i MaskTexop=%i MaxTexMB=%i Bilinear=%i Mipmaps=%i Dither=%i"),
                (INT)LogStats, (INT)LogStatsInterval, (INT)LogSpam, (INT)MaskTexop, (INT)MaxTextureCacheMB, (INT)UseBilinear, (INT)UseMipmaps, (INT)UseDither );

        // Register textures with fresh mip settings.
        // 2.2.4: hand the cache the DDraw object (arena surfaces), the
        // display pixel format (texels are converted into it) and the
        // batch-flush hook (no CIF work may be pending over a Lock).
        // 2.3.4: Unreal.log names the VQ experiment that is about to run.
        debugf( NAME_Init, TEXT("CIFDrv VQ mode: %s"),
                NoVQ ? TEXT("OFF (NoVQ=1 - every texture takes the machine-proven RGB1555 path)") :
                ( VQMips ? TEXT("mip-chained registration (VQMips=1 - the 2.3.3 experiment)") :
                           TEXT("SINGLE-LEVEL") ) );
        // 2.3.7: VC6 string safety.  The 2.3.6 one-piece banner literal
        // overflowed the VC6 string-token buffer (C2026 "String too big"
        // here plus a 100+ error cascade), so every debugf literal now
        // stays under the ~190-byte bound the whole 2.3.5 codebase meets.
        if( VQTile )
        {
                debugf( NAME_Init, TEXT("CIFDrv VQ index maps: ADDRESS-TILED, eTexTiling=ON (VQTile=1 - the Knight demo recipe)") );
                debugf( NAME_Init, TEXT("CIFDrv: VQTile=1 was set; the default is the Rproex4 linear recipe") );
        }
        else
        {
                debugf( NAME_Init, TEXT("CIFDrv VQ index maps: LINEAR, eTexTiling=DEFAULT (VQTile=0 - the Rproex4 recipe)") );
                debugf( NAME_Init, TEXT("CIFDrv: the SDK's own Mandrill.vqt is linear and single-level") );
        }
        const C3D_BOOL PlaceHere = VQPlace;
        debugf(NAME_Init,TEXT("CIFDrv VQ placement: requested=%i effective=%i mode=%ix%i (0=shared VRAM arena, 1=texture surfaces)"),
                (INT)VQPlace,(INT)PlaceHere,NewX,NewY);
        if( !TexCache.Init( MaxTextureCacheMB, UseMipmaps, NoVQ, VQMips, VQTile, &DDraw, DDraw.GetDrawPixelFormat(),
                       &UCIFRenderDevice::CifCacheFlushCb, this ) )
        {
                TexCache.Exit();
                ExitHardware();
                return 0;
        }
        TexCache.SetVQPlace( PlaceHere );
        TexCache.SetLogSpam( LogSpam );
        debugf( NAME_Init, TEXT("CIFDrv: SetRes SUCCESS - returning 1, the hardware path is active") );
        debugf( NAME_Init, TEXT("CIFDrv: 2.3.21 camera-space facets, native 16-bit depth, staged uploads") );
        return 1;
        unguard;
}

void UCIFRenderDevice::Exit()
{
        guard(UCIFRenderDevice::Exit);
        TexCache.Exit();
        ExitHardware();
        unguard;
}

void UCIFRenderDevice::ShutdownAfterError()
{
        guard(UCIFRenderDevice::ShutdownAfterError);
        debugf( NAME_Exit, TEXT("UCIFRenderDevice::ShutdownAfterError") );
        TexCache.Exit();
        ExitHardware();
        unguard;
}

#if defined(CIFDRV_ENGINE_UT)
void UCIFRenderDevice::Flush( UBOOL AllowPrecache )
#else
void UCIFRenderDevice::Flush()
#endif
{
        guard(UCIFRenderDevice::Flush);
        FlushBatch();
        // 2.2.3: textures STAY REGISTERED across Flush calls, exactly like
        // Epic's own drivers (UT432 OpenGLDrv::Flush only sets PrecacheOnFlip;
        // D3DDrv likewise).  UnregisterAll() here tore down every precached
        // texture whenever the engine flushed and forced a full re-upload,
        // on top of corrupting the cache accounting.
#if defined(CIFDRV_ENGINE_UT)
        if( AllowPrecache && UsePrecache && !GIsEditor )
                PrecacheOnFlip = 1;
#endif
        unguard;
}

/*---------------------------------------------------------------------------------------
        Exec (console).
---------------------------------------------------------------------------------------*/
static QSORT_RETURN CDECL CifCompareRes( const FPlane* A, const FPlane* B )
{
        return (A->X-B->X)!=0.0 ? (QSORT_RETURN)(A->X-B->X) : (QSORT_RETURN)(A->Y-B->Y);
}

UBOOL UCIFRenderDevice::Exec( const TCHAR* Cmd, FOutputDevice& Ar )
{
        guard(UCIFRenderDevice::Exec);
#if defined(CIFDRV_ENGINE_UT)
        if( URenderDevice::Exec( Cmd, Ar ) )
                return 1;
#endif
        if( ParseCommand( &Cmd, TEXT("GetRes") ) )
        {
                TArray<FPlane> Relevant;
                INT i;
                for( i=0; i<Modes.Num(); i++ )
                        if( Modes(i).Z == 16
                        &&  (Modes(i).X!=320 || Modes(i).Y!=200)
                        &&  (Modes(i).X!=640 || Modes(i).Y!=400) )
                                Relevant.AddUniqueItem( FPlane(Modes(i).X, Modes(i).Y, 0, 0) );
                if( !Relevant.Num() )
                        Relevant.AddItem( FPlane(640, 480, 0, 0) );
                appQsort( &Relevant(0), Relevant.Num(), sizeof(FPlane), (QSORT_COMPARE)CifCompareRes );
                FString Str;
                for( i=0; i<Relevant.Num(); i++ )
                        Str += FString::Printf( TEXT("%ix%i "), (INT)Relevant(i).X, (INT)Relevant(i).Y );
                Ar.Log( *Str.LeftChop(1) );
                return 1;
        }
        if( ParseCommand( &Cmd, TEXT("CIFCAPS") ) )
        {
                Ar.Log( FString::Printf(
                        TEXT("CIFDrv: zbuffer=%i composite=%i ci8=%i textures=%i (vq=%i) cacheK=%i caps1=0x%08X caps2=0x%08X asic=%04X rev=%i"),
                        (INT)bHasZBuffer, (INT)bHasComposite,
                        (INT)((Info.u32CIFCaps1 & C3D_CAPS1_CI8_TMAP)!=0),
                        TexCache.GetTextureCount(), TexCache.GetVQCount(), TexCache.GetTotalBytes()/1024,
                        (INT)Info.u32CIFCaps1, (INT)Info.u32CIFCaps2,
                        (INT)Info.u32ASICID, (INT)Info.u32ASICRevision ) );
                return 1;
        }
        if( ParseCommand( &Cmd, TEXT("CIFSTATS") ) )
        {
                Ar.Log( FString::Printf(
                        TEXT("CIFDrv: frame=%i surfs=%i polys=%i tiles=%i texswitch=%i batchflush=%i cacheK=%i (vq=%i) staged=%i regfail=%i vqlook=%i vqnofile=%i vqkey=%i vqload=%i vqrt=%i ciferr=%i presented=%i flipfail=%i evict=%i vqregok=%i"),
                        (INT)FrameCounter, StatSurfs, StatPolys, StatTiles, StatTexSwitches, StatBatches,
                        TexCache.GetTotalBytes()/1024, TexCache.GetVQCount(), TexCache.GetStagedCount(), TexCache.GetRegisterFailures(),
                        TexCache.GetVQLookups(), TexCache.GetVQNoFile(),
                        TexCache.GetVQKeyFails(), TexCache.GetVQLoadFails(),
                        TexCache.GetVQRealtimeSkips(), (INT) StatCifErrs, (INT)Presented, (INT)FlipFailures, TexCache.GetEvictions(), TexCache.GetVQRegOK() ) );
                return 1;
        }
        return 0;
        unguard;
}

/*---------------------------------------------------------------------------------------
        Frame bracket: Lock / BeginPass / Unlock / ClearZ / EndFlash.
---------------------------------------------------------------------------------------*/
// Outside the CIF render bracket, clear DirectDraw surfaces and bind their
// actual addresses and pitches, as in Knight/VQ/normalmode.cpp. On a
// mid-frame depth reset, preserve all color and resident texture handles.
UBOOL UCIFRenderDevice::BeginPass( UBOOL First, DWORD ClearPixel )
{
        bFrameActive = bFrameDrawn = 0;
        if( First && !DDraw.ColorFill(ClearPixel) )
                return 0;
        DWORD Pitch=0;
        void* pBack=DDraw.LockBack(Pitch);
        if( !pBack ) return 0;
        DDraw.UnlockBack();
        if( bHasZBuffer && !DDraw.DepthFillZ(FlipZ ? 0 : 0xffff,
                Presented < 2 || DDraw.PendingRestore() || (First && !(Presented % 256)),Pitch) )
                return 0;
        // Recovery can occur during either fill or the lock. Do not use
        // registrations or depth contents from before the loss.
        if( DDraw.WasRestored() || !TexCache.HeapReady() )
        {
                TexCache.SetInFrame(0);
                TexCache.OnSurfacesRestored();
                return 0;
        }
        if( Pitch < (DWORD)SizeX || Pitch > 32768 ) return 0;
        if( bHasZBuffer && (!DDraw.HasZSurface() || !DDraw.GetZPtr() || Pitch!=DDraw.GetZPitchPixels()
                || ((DWORD)DDraw.GetZPtr() & 7)) )
        {
                // The ATI SDK requires a matching pitch and aligned Z base.
                debugf(NAME_Error,TEXT("CIFDrv: disabling mismatched Z target: draw pitch=%i Z pitch=%i Z address=0x%08X"),
                        (INT)Pitch,(INT)DDraw.GetZPitchPixels(),(INT)DDraw.GetZPtr());
                C3D_EZMODE Off=C3D_EZMODE_OFF;
                if( CifSetState(C3D_ERS_Z_MODE,&Off)!=C3D_EC_OK ) return 0;
                bHasZBuffer=0;
        }
        INT BindErrors = StatCifErrs;
        C3D_PVOID SurfPtr = pBack;
        INT       SPitch  = (INT) Pitch;
        C3D_EPIXFMT Epf  = (C3D_EPIXFMT) DDraw.GetDrawPixelFormat();
        CifSetState( C3D_ERS_SURF_DRAW_PTR,   &SurfPtr );
        CifSetState( C3D_ERS_SURF_DRAW_PITCH, &SPitch );
        CifSetState( C3D_ERS_SURF_DRAW_PF,    &Epf );
        if( bHasZBuffer )
        {
                C3D_PVOID ZPtr  = DDraw.GetZPtr();
                INT       ZPitch= (INT) DDraw.GetZPitchPixels();
                CifSetState( C3D_ERS_SURF_Z_PTR,   &ZPtr );
                CifSetState( C3D_ERS_SURF_Z_PITCH, &ZPitch );
        }
        C3D_EVERTEX Evt = C3D_EV_VTCF;
        CifSetState( C3D_ERS_VERTEX_TYPE, &Evt );
        if( StatCifErrs != BindErrors ) return 0;
        C3D_RECT VPort;
        VPort.top = 0; VPort.left = 0; VPort.bottom = SizeY; VPort.right = SizeX;
        CifSetState( C3D_ERS_SURF_VPORT, &VPort );
        // 2.2.5: hardware backstop behind the software screen clip - the
        // scissor is the SDK's "set clip without setting origin" pixel clip.
        C3D_RECT Scissor;
        Scissor.top = 0; Scissor.left = 0; Scissor.bottom = SizeY; Scissor.right = SizeX;
        if( Info.u32CIFCaps1 & C3D_CAPS1_SCISSOR )

                CifSetState( C3D_ERS_SURF_SCISSOR, &Scissor );
        C3D_BOOL Dith = UseDither ? 1 : 0;
        if( Info.u32CIFCaps1 & C3D_CAPS1_DITHER_EN )

                CifSetState( C3D_ERS_DITHER_EN, &Dith );
        C3D_ETPERSPCOR Persp = C3D_ETPC_THREE; // SDK-recommended perspective quality
        CifSetState( C3D_ERS_TMAP_PERSP_COR, &Persp );

        if( FCifApi::RenderBegin(hRC)!=C3D_EC_OK )
        {
                if( (RenderBeginFails++ % 256)==0 )
                        debugf(NAME_Error,TEXT("CIFDrv: RenderBegin failed at frame %i"),(INT)FrameCounter);
                return 0;
        }
        bFrameActive = bFrameDrawn = 1;
        TexCache.SetInFrame(1);
        ResetBatchState();
        ZClearSerial = SubmitSerial;
        return 1;
}

// Negative kinds are a list, a strip or a depth-only pass boundary.
// Limits keep the byte calculations bounded on 32-bit Windows.
C3D_EC UCIFRenderDevice::QueueCommand( INT Kind, DWORD Value, const C3D_VTCF* V )
{
        FCifFrame& F=*Pending;
        if( F.Failed ) return C3D_EC_MEMALLOCFAIL;
        if( F.Count==F.Capacity )
        {
                INT Cap=F.Capacity ? 2*F.Capacity : 512;
                if( Cap>262144 ) goto failed;
                FCifCommand* P=(FCifCommand*)appRealloc(F.Commands,Cap*sizeof(FCifCommand),TEXT("CIFCommands"));
                if( !P ) goto failed;
                F.Commands=P; F.Capacity=Cap;
        }
        if( V )
        {
                if( Value>(DWORD)(524288-F.Used) ) goto failed;
                INT Need=F.Used+(INT)Value;
                if( Need>F.Limit )
                {
                        INT Cap=F.Limit ? F.Limit : 8192;
                        while( Cap<Need ) Cap*=2;
                        C3D_VTCF* P=(C3D_VTCF*)appRealloc(F.Vertices,Cap*sizeof(C3D_VTCF),TEXT("CIFVertices"));
                        if( !P ) goto failed;
                        F.Vertices=P; F.Limit=Cap;
                }
                appMemcpy(F.Vertices+F.Used,V,Value*sizeof(C3D_VTCF));
                F.Used=Need;
        }
        F.Commands[F.Count].Kind=Kind;
        F.Commands[F.Count++].Value=Value;
        return C3D_EC_OK;
failed:
        F.Failed=1;
        StatCifErrs++;
        debugf(NAME_Error,TEXT("CIFDrv: command buffer full, dropping incomplete frame"));
        return C3D_EC_MEMALLOCFAIL;
}


void UCIFRenderDevice::SubmitFrame()
{
        Recording=0;
        bFrameActive=bFrameDrawn=0;
        FCifFrame& F=*Pending;
        
        if( F.Failed || !BeginPass(1,F.ClearPixel) )
        {
                if( (LockBackFails++ % 128)==0 )
                        debugf(NAME_Error,TEXT("CIFDrv: frame setup failed at %i"),(INT)FrameCounter);
                return;
        }
        INT Offset=0;
        DWORD LastPrim=0xffffffffUL;
        for( INT i=0;i<F.Count;i++ )
        {
                FCifCommand& Op=F.Commands[i];
                DWORD N=Op.Value;
                if( Op.Kind>=0 )
                {
                        if( Op.Kind==C3D_ERS_PRIM_TYPE )
                        {
                                if( N!=LastPrim && CifSetState(C3D_ERS_PRIM_TYPE,&N)==C3D_EC_OK ) LastPrim=Op.Value;
                                continue;
                        }
                        if( bHasZBuffer || (Op.Kind!=C3D_ERS_Z_MODE && Op.Kind!=C3D_ERS_Z_CMP_FNC) )
                                CifSetState((C3D_ERSID)Op.Kind,&N);
                }
                else if( Op.Kind==-3 )
                {
                        if( !bHasZBuffer ) continue;
                        bFrameActive=bFrameDrawn=0;
                        if( FCifApi::RenderEnd()!=C3D_EC_OK ){ StatCifErrs++; return; }
                        LastPrim=0xffffffffUL;
                        if( !BeginPass(0,0) ) return;
                }
                else
                {
                        C3D_VTCF* V=F.Vertices+Offset;
                        if( Op.Kind==-1 )
                        {
                                for( DWORD j=0;j<N;j++ ) BatchPtrs[j]=V+j;
                                CifRenderList(BatchPtrs,N);
                        }
                        else CifRenderStrip((C3D_VSTRIP)V,N);
                        Offset+=(INT)N;
                }
        }
}
void UCIFRenderDevice::Lock( FPlane InFlashScale, FPlane InFlashFog, FPlane ScreenClear, DWORD RenderLockFlags, BYTE* HitData, INT* HitSize )
{
        guard(UCIFRenderDevice::Lock);
        FlashScale = InFlashScale;
        FlashFog   = InFlashFog;
        if( HitData && HitSize )
                *HitSize = 0;
        FrameCounter++;

        // Periodic per-frame stats line into Unreal.log (LogStats=1 default,
        // LogStatsInterval frames apart) - the on-machine window into what
        // the CIF pipeline is actually doing.  Counters report the PREVIOUS
        // frame and are reset for the new one below.
        INT StatInterval = LogStatsInterval > 0 ? LogStatsInterval : 256;
        if( LogStats && FrameCounter > 1 && (FrameCounter % StatInterval) == 0 )
                debugf( NAME_Log, TEXT("CIFDrv frame %i: surfs=%i polys=%i tiles=%i texswitch=%i batchflush=%i cacheK=%i (vq=%i) staged=%i regfail=%i regok=%i rgbK=%i arenaK=%i placedK=%i vqlook=%i vqnofile=%i vqkey=%i vqload=%i vqrt=%i ciferr=%i presented=%i flipfail=%i evict=%i vqregok=%i"),
                        (INT)FrameCounter, StatSurfs, StatPolys, StatTiles, StatTexSwitches, StatBatches,
                        TexCache.GetTotalBytes()/1024, TexCache.GetVQCount(), TexCache.GetStagedCount(), TexCache.GetRegisterFailures(),
                        TexCache.GetRegOK(), TexCache.GetRgbEqBytes()/1024,
                        TexCache.GetArenaBytes()/1024, TexCache.GetPlacedBytes()/1024,
                        TexCache.GetVQLookups(), TexCache.GetVQNoFile(),
                        TexCache.GetVQKeyFails(), TexCache.GetVQLoadFails(),
                        TexCache.GetVQRealtimeSkips(), (INT) StatCifErrs, (INT)Presented, (INT)FlipFailures, TexCache.GetEvictions(), TexCache.GetVQRegOK() );
        if( LogStats && FrameCounter > 1 && (FrameCounter % StatInterval) == 0 && CifDepthMax >= 0.0f )
                debugf( NAME_Log, TEXT("CIFDrv depth: zmin=%.0f zmax=%.0f (native 16-bit z)"), CifDepthMin, CifDepthMax );
        if( StatFogMaps && LogStats && FrameCounter%StatInterval==0 )
                debugf(NAME_Log,TEXT("CIFDrv fog maps drawn=%i"),StatFogMaps);
        StatFogMaps = 0;
        StatSurfs = 0;
        StatPolys = 0;
        StatTiles = 0;
        StatTexSwitches = 0;
        StatBatches = 0;
        StatCifErrs = 0;
        CifDepthMin = 65536.0f;
        CifDepthMax = -1.0f;

        if( !bHardwareReady || !Viewport || Viewport->SizeX!=SizeX || Viewport->SizeY!=SizeY )
        {
                if( bHardwareReady && FrameCounter<5 ) debugf(NAME_Error,TEXT("CIFDrv: viewport and display mode disagree, skipping frame"));
                bFrameDrawn=0;
                return;
        }
#if CIFDRV_ENGINE == 2
        TexCache.ReportPrecache();
#endif
        TexCache.SetFrame( FrameCounter );

        if( !Pending )
        {
                Pending=(FCifFrame*)appMalloc(sizeof(FCifFrame),TEXT("CIFFrame"));
                if( !Pending ) return;
                appMemzero(Pending,sizeof(FCifFrame));
        }
        BatchNumTris=0;
        Pending->Count=Pending->Used=Pending->Failed=0;
        Pending->ClearPixel=CifClearPixel(ScreenClear,DDraw.GetDrawPixelFormat());
        TexCache.SetInFrame(0);
        TexCache.ProcessStaged();
        TexCache.SetInFrame(1);
        State.Valid=0;
        ZClearSerial=SubmitSerial;
        Recording=bFrameActive=1;
        bFrameDrawn=0;
        unguard;
}

// Optional readback of completed frames before presentation. The normal
// rendering path has no readback or disk I/O unless -CIFCAPTURE is set.
void UCIFRenderDevice::SaveCapture()
{
        if( FrameCounter!=12 && FrameCounter!=55 && FrameCounter!=116 && FrameCounter!=192 && FrameCounter!=350 ) return;
        if( !ParseParam(appCmdLine(),TEXT("CIFCAPTURE")) ) return;
        if( SizeX<=0 || SizeY<=0 || SizeX>2048 || SizeY>2048 ) return;
        DWORD Bytes=SizeX*SizeY*2, Pitch=0;
        WORD* Image=(WORD*)appMalloc(Bytes,TEXT("CIFCapture"));
        if( !Image ) return;
        WORD* Bits=(WORD*)DDraw.LockBack(Pitch);
        if( Bits )
        {
                if( Pitch>=(DWORD)SizeX && Pitch<=32768 )
                {
                        for(INT Y=0;Y<SizeY;Y++)
                                appMemcpy(Image+Y*SizeX,Bits+Y*Pitch,SizeX*2);
                }
                DDraw.UnlockBack();
                if( Pitch>=(DWORD)SizeX && Pitch<=32768 )
                {
                        char Name[32];
                        sprintf(Name,"CIF%03u.RAW",(unsigned)FrameCounter);
                        HANDLE File=CreateFileA(Name,GENERIC_WRITE,FILE_SHARE_READ,NULL,CREATE_ALWAYS,FILE_FLAG_WRITE_THROUGH,NULL);
                        DWORD Count=0;
                        if( File!=INVALID_HANDLE_VALUE )
                        {
                                WriteFile(File,Image,Bytes,&Count,NULL);
                                CloseHandle(File);
                        }
                        debugf(NAME_Log,TEXT("CIFDrv capture frame=%i bytes=%i format=%i pitch=%i ZPitch=%i Z=%i"),
                                (INT)FrameCounter,(INT)Count,(INT)DDraw.GetDrawPixelFormat(),(INT)Pitch,
                                (INT)DDraw.GetZPitchPixels(),(INT)bHasZBuffer);
                }
        }
        appFree(Image);
}

void UCIFRenderDevice::Unlock( UBOOL Blit )
{
        guard(UCIFRenderDevice::Unlock);
        // The back buffer is not locked anymore (see Lock) - submit whatever
        // is still batched, then end the frame and flip directly.
        FlushBatch();
        if( Recording ) SubmitFrame();
        if( bFrameActive )
        {
                // RenderBegin restores context state. Detach the last texture
                // before the cache can replace or evict it between frames.
                C3D_BOOL Off=0;
                C3D_HTX Empty=NULL;
                CifSetState(C3D_ERS_TMAP_EN,&Off);
                CifSetState(C3D_ERS_TMAP_SELECT,&Empty);
                if( FCifApi::RenderEnd() != C3D_EC_OK )
                {
                        StatCifErrs++;
                        bFrameDrawn = 0;
                }
                bFrameActive = 0;
        }
        if( Blit && bFrameDrawn ) SaveCapture();
        // 2.3.0: the 3D rendering state ended with RenderEnd - textures that
        // were staged (not registered) during this frame register NOW,
        // before the flip, so the next frame can draw them (first use shows
        // one frame late, invisible in play).
        TexCache.SetInFrame( 0 );
        if( bFrameDrawn )
                TexCache.ProcessStaged();
        // 2.3.0: present ONLY frames that were actually rendered.  A frame
        // whose Lock/RenderBegin failed leaves the previous frame on screen
        // instead of flipping a never-drawn buffer (the desktop-garbage
        // flash of the earlier builds); the colorfill in Lock() already made
        // every buffer safe to present.
        if( Blit && bHardwareReady && bFrameDrawn )
        {
                if( DDraw.Flip( UseVSync ? 0 : 1 ) )
                {
                        if( ++Presented == 1 )
                                debugf( NAME_Log, TEXT("CIFDrv 2.3.21: first CIF RenderEnd and DirectDraw Flip succeeded (frame %i)"), (INT)FrameCounter );
                }
                else if( ++FlipFailures <= 4 )
                        debugf( NAME_Error, TEXT("CIFDrv: DirectDraw Flip failed (frame %i)"), (INT)FrameCounter );
        }
        // A failed flip can occur while the game is still in the background.
        // Consume the loss flag only after a successful LockBack next frame.
        bFrameDrawn = 0;
        unguard;
}

void UCIFRenderDevice::ClearZ( FSceneNode* Frame )
{
        guard(UCIFRenderDevice::ClearZ);
        if( !bFrameActive || !bHasZBuffer )
                return;
        if( SubmitSerial == ZClearSerial )
                return;
        FlushBatch();
        if( Recording )
        {
                QueueCommand(-3,0,NULL);
                State.Valid=0;
                ZClearSerial=SubmitSerial;
                return;
        }
        bFrameActive = bFrameDrawn = 0;
        if( FCifApi::RenderEnd() != C3D_EC_OK )
        {
                StatCifErrs++;
                return;
        }
        // No blending or color writes on the depth-only path.
        if( !BeginPass(0,0) && (LockBackFails++ % 128)==0 )
                debugf(NAME_Error,TEXT("CIFDrv: depth reset failed, skipping frame %i"),(INT)FrameCounter);
        unguard;
}

void UCIFRenderDevice::EndFlash()
{
        guard(UCIFRenderDevice::EndFlash);
        if( !bFrameActive )
                return;
        if( FlashScale==FPlane(.5,.5,.5,0) && FlashFog==FPlane(0,0,0,0) )
                return;
        SetTMapEnable( 0, NULL );
        SetShade( C3D_ESH_SMOOTH );
        SetTMapLight( C3D_ETL_NONE );
        SetBlend( C3D_EASRC_ONE, C3D_EADST_INVSRCALPHA );
        SetZMode( C3D_EZCMP_ALWAYS, C3D_EZMODE_TESTON );
        FLOAT Alpha = 1.0f - Min( FlashScale.X*2.f, 1.f );
        C3D_COLOR C = CifColor( FlashFog.X, FlashFog.Y, FlashFog.Z, Alpha );
        C3D_VTCF Q[4];
        appMemzero( Q, sizeof(Q) );
        Q[0].x=0;               Q[0].y=0;               Q[0].z=0; Q[0].w=1;
        Q[1].x=(C3D_FLOAT32)SizeX; Q[1].y=0;               Q[1].z=0; Q[1].w=1;
        Q[2].x=(C3D_FLOAT32)SizeX; Q[2].y=(C3D_FLOAT32)SizeY; Q[2].z=0; Q[2].w=1;
        Q[3].x=0;               Q[3].y=(C3D_FLOAT32)SizeY; Q[3].z=0; Q[3].w=1;
        for( INT i=0; i<4; i++ )
        {
                Q[i].r = (C3D_FLOAT32)C.r;
                Q[i].g = (C3D_FLOAT32)C.g;
                Q[i].b = (C3D_FLOAT32)C.b;
                Q[i].a = (C3D_FLOAT32)C.a;
        }
        SubmitTriangles( C3D_EPRIM_QUAD, 4, Q );
        unguard;
}

/*---------------------------------------------------------------------------------------
        Texture binding helper.
---------------------------------------------------------------------------------------*/
void UCIFRenderDevice::SetupFilter( FCifTexture* Tex, DWORD PolyFlags )
{
        if( !Tex )
        {
                SetTMapEnable( 0, NULL );
                return;
        }
        SetTMapEnable( 1, Tex->hTX );
        C3D_ETEXFILTER F;
        // 2.3.4: VQ textures get the SDK sample's exact filter choice
        // (RProEx4.cpp: "Select the filtering mode used for VQ texture" ->
        // C3D_ETFILT_MIN2BY2_MAG2BY2).  The mip-filter branch below is never
        // reached for VQ in the default build because VQ registers
        // single-level (bMipMap=FALSE) unless the VQMips experiment is on.
        if( Tex->bVQ )
                F = ( PolyFlags & PF_NoSmooth ) ? C3D_ETFILT_MINPNT_MAGPNT
                                                : C3D_ETFILT_MIN2BY2_MAG2BY2;
        else if( PolyFlags & PF_NoSmooth )
                F = C3D_ETFILT_MINPNT_MAGPNT;
        else if( Tex->bMipMapped && UseMipmaps )
                F = UseBilinear ? C3D_ETFILT_MIPLIN_MAG2BY2 : C3D_ETFILT_MIPLIN_MAGPNT;
        else
                F = UseBilinear ? C3D_ETFILT_MIN2BY2_MAG2BY2 : C3D_ETFILT_MINPNT_MAGPNT;
        SetFilter( F );
}

/*---------------------------------------------------------------------------------------
        DrawComplexSurface: world geometry with texture (+ CPU-sampled lightmap).
---------------------------------------------------------------------------------------*/

/*---------------------------------------------------------------------------------------
        Texture-cache hook: flush the pending CIF primitive batch (see CIFDrv.h).
---------------------------------------------------------------------------------------*/
void UCIFRenderDevice::CifCacheFlushCb( void* Ctx )
{
        ((UCIFRenderDevice*) Ctx)->FlushBatch();
}

static INT CifClipNearCpx( const FCifCpxVert* In, INT NIn, FCifCpxVert* Out )
{
        INT NOut = 0;
        if( NIn <= 0 )
                return 0;
        for( INT i=0; i<NIn; i++ )
        {
                const FCifCpxVert& A = In[i];
                const FCifCpxVert& B = In[(i+1) % NIn];
                FLOAT dA = A.View.Z - CIF_NEAR_CLIP;
                FLOAT dB = B.View.Z - CIF_NEAR_CLIP;
                if( dA >= 0.0f && NOut < CIF_CLIP_MAX )
                        Out[NOut++] = A;
                if( ((dA < 0 && dB > 0) || (dA > 0 && dB < 0)) && NOut < CIF_CLIP_MAX )
                {
                        FLOAT T = dA / (dA - dB);
                        FCifCpxVert* V = &Out[NOut++];
                        V->View = A.View + (B.View - A.View) * T;
                        V->View.Z = CIF_NEAR_CLIP;
                        V->U    = A.U    + (B.U    - A.U   ) * T;
                        V->V    = A.V    + (B.V    - A.V   ) * T;
                        V->LU   = A.LU   + (B.LU   - A.LU  ) * T;
                        V->LV   = A.LV   + (B.LV   - A.LV  ) * T;
                }
        }
        return NOut;
}

// Texture acquisition used by every draw path.  A realtime-changed texture
// (scripted water, flame, flash) is destroyed and re-registered; because
// ATI3DCIF_TextureUnreg frees the texture memory the hardware may still
// be sampling for QUEUED primitives, the pending batch is flushed and the
// CIF texture state invalidated BEFORE the old registration dies.
FCifTexture* UCIFRenderDevice::AcquireTexture( FTextureInfo* Info, C3D_BOOL Masked )
{
        guard(UCIFRenderDevice::AcquireTexture);
        // 2.3.0: the texture cache owns the whole lifecycle.  Misses stage
        // (CPU-only, mid-frame safe) and register outside the 3D rendering
        // state; realtime-changed textures are rebuilt outside the 3D state
        // as well (2.2.5 destroyed and re-registered them between
        // RenderBegin/RenderEnd - a call sequence no SDK sample or probe
        // test ever makes).
        return TexCache.GetTexture( Info, Masked );
        unguard;
}

void UCIFRenderDevice::DrawComplexSurface( FSceneNode* Frame, FSurfaceInfo& Surface, FSurfaceFacet& Facet )
{
        guard(UCIFRenderDevice::DrawComplexSurface);
        if( !bFrameActive || !Frame || !Surface.Texture || (Surface.PolyFlags & PF_Invisible) )
                return;
        StatSurfs++;
        // 2.3.2: the first world surfaces name themselves in Unreal.log - a run
        // whose world path never draws shows ZERO of these lines, which separates
        // "world not drawn" from "textures not registered".
        static INT SurfLogged = 0;
        if( SurfLogged++ < 8 )
                debugf( NAME_Log, TEXT("CIFDrv: world surface #%i: texture object '%s', polyflags=0x%08X, masked=%i"),
                        (INT) SurfLogged,
                        Surface.Texture->Texture ? Surface.Texture->Texture->GetName() : TEXT("???"),
                        (INT) Surface.PolyFlags,
                        (INT)( (Surface.PolyFlags & PF_Masked) ? 1 : 0 ) );

        FCifTexture* Tex = AcquireTexture( Surface.Texture, (Surface.PolyFlags & PF_Masked) ? 1 : 0 );
        if( !Tex )
                return;
        SetPolyBlend( Tex, Surface.PolyFlags );
        SetupFilter( Tex, Surface.PolyFlags );
        // With modulation disabled VQ ignores vertex colour, so skip its lightmap below.
        SetTMapLight( ( Tex->bVQ && !VQModulate ) ? C3D_ETL_NONE : C3D_ETL_MODULATE );

        // Mapping deltas (Epic OpenGLDrv formula).
        FLOAT UDot   = Facet.MapCoords.XAxis | Facet.MapCoords.Origin;
        FLOAT VDot   = Facet.MapCoords.YAxis | Facet.MapCoords.Origin;
        FLOAT UPan   = Surface.Texture->Pan.X;
        FLOAT VPan   = Surface.Texture->Pan.Y;
        FLOAT UMult  = 1.0f / (Surface.Texture->UScale * Surface.Texture->USize);
        FLOAT VMult  = 1.0f / (Surface.Texture->VScale * Surface.Texture->VSize);

        // Palette entries were stretched to MaxColor at upload. Undo
        // that stretch before using source colour as a blend factor.
        FColor* Norm = Surface.Texture->Format==TEXF_P8 && (!Tex->bVQ || VQModulate)
                && (Surface.PolyFlags & (PF_Translucent|PF_Modulated|PF_Highlighted))
                ? Surface.Texture->MaxColor : NULL;
        FTextureInfo* Fog = SupportsFogMaps ? Surface.FogMap : NULL;
        if( Fog && (Fog->NumMips<1 || !Fog->Mips[0] || !Fog->Mips[0]->DataPtr
                || !Fog->USize || !Fog->VSize || !Fog->UScale || !Fog->VScale
                || (Fog->Format!=TEXF_RGBA7 && Fog->Format!=TEXF_RGBA8)) )
                Fog=NULL;
        FTextureInfo* LM = (UseLightmaps && !(Surface.PolyFlags & PF_Unlit)) ? Surface.LightMap : NULL;
        if( (Tex->bVQ && !VQModulate) || (LM && (!LM->USize || !LM->VSize || !LM->UScale || !LM->VScale)) )
                LM = NULL;
        // Complete all base polygons first, then draw a premultiplied
        // fog overlay with the fog map's own scale and pan. No VRAM upload.
        for( INT Pass=0; Pass<(Fog?2:1); Pass++ )
        {
                if( Pass )
                {
                        LM=Fog;
                        SetTMapEnable(0,NULL);
                        SetTexOp(C3D_ETEXOP_NONE);
                        SetTMapLight(C3D_ETL_NONE);
                        SetBlend(C3D_EASRC_ONE,C3D_EADST_INVSRCALPHA);
                        SetZMode((Surface.PolyFlags & PF_Masked) ? C3D_EZCMP_EQUAL : C3D_EZCMP_LEQUAL,C3D_EZMODE_TESTON);
                        StatFogMaps++;
                }
                const FLOAT LightWeight = (100 - WorldLightFloor) * 0.01f;
                FLOAT LUPan=0, LVPan=0, LUMult=0, LVMult=0;
                if( LM )
                {
                        // GL lightmap path passes PanBias=-0.5 (half-texel offset).
                        LUPan  = LM->Pan.X - 0.5f * LM->UScale;
                        LVPan  = LM->Pan.Y - 0.5f * LM->VScale;
                        LUMult = 1.0f / (LM->UScale * LM->USize);
                        LVMult = 1.0f / (LM->VScale * LM->VSize);
                }

                for( FSavedPoly* Poly=Facet.Polys; Poly; Poly=Poly->Next )
                {
                        if( Poly->NumPts < 3 || Poly->NumPts > CIF_MAX_POLY )
                                continue;
                        if(!Pass) StatPolys++;

                        // Build the working vertex list from camera-space points.
                        FCifCpxVert Src[CIF_MAX_POLY+1];
                        INT i;
                        for( i=0; i<Poly->NumPts; i++ )
                        {
                                const FVector& W = Poly->Pts[i]->Point;
                                // FSavedPoly contains FTransform points already in camera space.
                                Src[i].View = W;
                                Src[i].U    = (Facet.MapCoords.XAxis | W) - UDot - UPan;
                                Src[i].V    = (Facet.MapCoords.YAxis | W) - VDot - VPan;
                                if( LM )
                                {
                                        Src[i].LU = (Facet.MapCoords.XAxis | W) - UDot - LUPan;
                                        Src[i].LV = (Facet.MapCoords.YAxis | W) - VDot - LVPan;
                                }
                                else
                                {
                                        Src[i].LU = Src[i].LV = 0;
                                }
                        }

                        // Near-clip in view space, project, build CIF vertices.
                        INT N = CifClipNearCpx( Src, Poly->NumPts, Clipped );
                        if( N < 3 )
                                continue;
                        INT NV = 0;
                        for( i=0; i<N && NV<CIF_MAX_VERTS-2; i++ )
                        {
                                FCifProj P = CifProjectVert( Frame, Clipped[i].View, FlipZ, FlipY );
                                C3D_VTCF* V = &Verts[NV++];
                                V->x = P.X;  V->y = P.Y;  V->z = P.Z;  V->w = P.W;
                                V->s = Clipped[i].U * UMult * P.W;
                                V->t = Clipped[i].V * VMult * P.W;
                                if( LM )
                                {
                                        CifSampleLightmap( LM, Clipped[i].LU * LUMult, Clipped[i].LV * LVMult, V, Pass );
                                        // Blend toward unlit white before clipping. Keep full light unchanged.
                                        if( !Pass && WorldLightFloor )
                                        {
                                                V->r = 255.f - (255.f - V->r) * LightWeight;
                                                V->g = 255.f - (255.f - V->g) * LightWeight;
                                                V->b = 255.f - (255.f - V->b) * LightWeight;
                                        }
                                }
                                else
                                        V->r = V->g = V->b = 255.f;
                                if( !Pass )
                                {
                                        if( Norm )
                                        {
                                                if(Norm->R) V->r *= Norm->R*(1.f/255.f);
                                                if(Norm->G) V->g *= Norm->G*(1.f/255.f);
                                                if(Norm->B) V->b *= Norm->B*(1.f/255.f);
                                        }
                                        V->a = (Surface.PolyFlags & PF_Translucent) ? 128.0f : 255.0f;
                                }
                        }
                        // 2.2.5: SCREEN-SPACE PRE-CLIP to the scene-frame rectangle
                        // (ATI3DCIF.H "Current Restrictions": coordinates must be
                        // pre-clipped by software; CIF has no hardware clipping and
                        // the setup engine rasterizes out-of-range coordinates as
                        // undefined garbage).  Near-camera world polygons project
                        // far outside the screen after the near clip - this is the
                        // fix for the in-game flashing-garbage symptom.  Every VTCF
                        // field is screen-space linear, so the edge interpolation is
                        // exact (see CifClipScreenRect).  The frame rect is inside
                        // the SDK's X/Y bounds at every resolution offered.
                        INT NC = CifClipScreenRect( Verts, NV, ScreenClipped,
                                        (FLOAT) Frame->XB, (FLOAT) Frame->YB,
                                        (FLOAT)( Frame->XB + Frame->X ),
                                        (FLOAT)( Frame->YB + Frame->Y ) );
                        if( NC >= 3 )
        {
                                // Convex ring -> triangle fan: each triangle exactly
                                // once, all as 3-vertex TRI entries in the batch
                                // (GFX5 FSV1b: never a QUAD, never a long strip on a
                                // QUAD's decomposition).
                                SubmitTriangles( C3D_EPRIM_TRI, NC, ScreenClipped );
        }

                        // UnrealEd selection highlight (OpenGLDrv parity).
                        if( !Pass && (Surface.PolyFlags & PF_Selected) && GIsEditor )
                        {
                                SetTMapEnable( 0, NULL );
                                SetTMapLight( C3D_ETL_NONE );
                                SetBlend( C3D_EASRC_ONE, C3D_EADST_INVSRCALPHA );
                                SetZMode( C3D_EZCMP_LEQUAL, C3D_EZMODE_TESTON );  // 2.2.3: pass on equal z like Epic's overlay passes
                                // 2.2.5: sized for the near-clip output bound (a
                                // 128-vertex ring can grow by one vertex per clip).
                                C3D_VTCF HL[CIF_CLIP_MAX];
                                for( i=0; i<N; i++ )
                                {
                                        FCifProj P = CifProjectVert( Frame, Clipped[i].View, FlipZ, FlipY );
                                        HL[i].x=P.X; HL[i].y=P.Y; HL[i].z=P.Z; HL[i].w=P.W;
                                        HL[i].s=0;   HL[i].t=0;
                                        HL[i].r=0;   HL[i].g=0;   HL[i].b=128;  HL[i].a=128;
                                }
                                INT NH = CifClipScreenRect( HL, N, ScreenClipped,
                                                (FLOAT) Frame->XB, (FLOAT) Frame->YB,
                                                (FLOAT)( Frame->XB + Frame->X ),
                                                (FLOAT)( Frame->YB + Frame->Y ) );
                                if( NH >= 3 )
                                        SubmitTriangles( C3D_EPRIM_TRI, NH, ScreenClipped );
                        }
                }
        }
        unguard;
}

/*---------------------------------------------------------------------------------------
        DrawGouraudPolygon: sprites, coronas, effects (engine-clipped FTransTexture*).
---------------------------------------------------------------------------------------*/
// Only partially visible fans need new points. Reuse the same intersections
// for texture and fog passes. The engine owns all original vertices.
static INT CifClipGouraud( FTransTexture** In, INT Count, FTransTexture** Out, FTransTexture* Cross )
{
        INT N = 0, Used = 0;
        for( INT i=0; i<Count; i++ )
        {
                FTransTexture* A = In[i];
                FTransTexture* B = In[i+1==Count ? 0 : i+1];
                FLOAT DA = A->Point.Z-CIF_NEAR_CLIP;
                FLOAT DB = B->Point.Z-CIF_NEAR_CLIP;
                if( DA >= 0 )
                {
                        if( N >= CIF_CLIP_MAX ) return 0;
                        Out[N++] = A;
                }
                if( (DA < 0 && DB > 0) || (DA > 0 && DB < 0) )
                {
                        if( N >= CIF_CLIP_MAX || Used >= CIF_CLIP_MAX ) return 0;
                        FLOAT T = DA/(DA-DB);
                        FTransTexture* P = &Cross[Used++];
                        P->Point = A->Point + (B->Point-A->Point)*T;
                        P->Point.Z = CIF_NEAR_CLIP;
                        P->U = A->U + (B->U-A->U)*T;
                        P->V = A->V + (B->V-A->V)*T;
                        P->Light = A->Light + (B->Light-A->Light)*T;
                        P->Light.W = A->Light.W + (B->Light.W-A->Light.W)*T;
                        P->Fog = A->Fog + (B->Fog-A->Fog)*T;
                        P->Fog.W = A->Fog.W + (B->Fog.W-A->Fog.W)*T;
                        Out[N++] = P;
                }
        }
        return N;
}

void UCIFRenderDevice::DrawGouraudPolygon( FSceneNode* Frame, FTextureInfo& Info, FTransTexture** Pts, INT NumPts, DWORD PolyFlags, FSpanBuffer* Span )
{
        guard(UCIFRenderDevice::DrawGouraudPolygon);
        if( !bFrameActive || (PolyFlags & PF_Invisible) || NumPts < 3 )
                return;
        if( NumPts > CIF_MAX_POLY ) return;
        for( INT Check=0; Check<NumPts; Check++ )
        {
                if( Pts[Check]->Point.Z < CIF_NEAR_CLIP )
                {
                        static FTransTexture Cross[CIF_CLIP_MAX];
                        static FTransTexture* Ring[CIF_CLIP_MAX];
                        NumPts = CifClipGouraud( Pts, NumPts, Ring, Cross );
                        if( NumPts < 3 ) return;
                        Pts = Ring;
                        break;
                }
        }
        StatPolys++;

        FCifTexture* Tex = AcquireTexture( &Info, (PolyFlags & PF_Masked) ? 1 : 0 );
        // 2.3.0: a staged (not-yet-registered) texture skips THIS frame and
        // draws the next one - a one-frame delay beats an untextured white
        // flash.  Surfaces and tiles already skip on a cache miss.
        if( !Tex )
                return;
        SetPolyBlend( Tex, PolyFlags );
        SetupFilter( Tex, PolyFlags );
        // Match the world modulation setting.
        SetTMapLight( ( Tex->bVQ && !VQModulate ) ? C3D_ETL_NONE : C3D_ETL_MODULATE );

        FLOAT UMult = 1.0f / (Info.UScale * Info.USize);
        FLOAT VMult = 1.0f / (Info.VScale * Info.VSize);

        INT i;
        INT NV = 0;
        for( i=0; i<NumPts && NV<CIF_MAX_VERTS; i++ )
        {
                FTransTexture* P = Pts[i];
                if( P->Point.Z < CIF_NEAR_CLIP )
                        continue;
                FCifProj Pr = CifProjectVert( Frame, P->Point, FlipZ, FlipY );
                C3D_VTCF* V = &Verts[NV++];
                V->x = Pr.X;  V->y = Pr.Y;  V->z = Pr.Z;  V->w = Pr.W;
                if( Tex )
                {
                        V->s = P->U * UMult * Pr.W;
                        V->t = P->V * VMult * Pr.W;
                }
                else
                {
                        V->s = 0;  V->t = 0;
                }
                V->r = Clamp( P->Light.X, 0.f, 1.f ) * 255.0f;
                V->g = Clamp( P->Light.Y, 0.f, 1.f ) * 255.0f;
                V->b = Clamp( P->Light.Z, 0.f, 1.f ) * 255.0f;
                if( PolyFlags & PF_Translucent )
                {
                        // Per-vertex translucency from the engine's light W channel.
                        FLOAT A = (P->Light.W > 0.0f) ? P->Light.W : 0.5f;
                        V->a = Clamp( A, 0.f, 1.f ) * 255.0f;
                }
                else
                {
                        V->a = 255.0f;
                }
        }
        if( NV >= 3 )
        {
                // 2.2.5: screen-space pre-clip to the scene-frame rectangle
                // (same SDK restriction as DrawComplexSurface; sprites and
                // coronas can also project past the documented coordinate
                // range when they cross the near plane).
                INT NC = CifClipScreenRect( Verts, NV, ScreenClipped,
                                (FLOAT) Frame->XB, (FLOAT) Frame->YB,
                                (FLOAT)( Frame->XB + Frame->X ),
                                (FLOAT)( Frame->YB + Frame->Y ) );
                if( NC >= 3 )
{
                        // Convex ring -> triangle fan (Epic GLDrv uses
                        // GL_TRIANGLE_FAN on the same point list).
                        SubmitTriangles( C3D_EPRIM_TRI, NC, ScreenClipped );
}
        }

        // Fog pass (OpenGLDrv parity: pure PF_RenderFog draws P->Fog per vertex).
        if( SupportsFogMaps && Tex && (PolyFlags & (PF_RenderFog|PF_Translucent|PF_Modulated))==PF_RenderFog )
        {
                // A transparent black overlay has no effect. Keep the textured
                // batch intact instead of switching state for an empty pass.
                INT Lit=0;
                for( ; Lit<NumPts; Lit++ )
                {
                        const FPlane& F=Pts[Lit]->Fog;
                        if( F.X>0 || F.Y>0 || F.Z>0 || F.W>0 ) break;
                }
                if( Lit==NumPts ) return;
                SetTMapEnable( 0, NULL );
                SetTMapLight( C3D_ETL_NONE );
                SetBlend( C3D_EASRC_ONE, C3D_EADST_INVSRCALPHA );
                SetZMode( C3D_EZCMP_LEQUAL, C3D_EZMODE_TESTON );  // 2.2.3: pass on equal z like Epic's overlay passes
                INT NF = 0;
                for( i=0; i<NumPts && NF<CIF_MAX_VERTS; i++ )
                {
                        FTransTexture* P = Pts[i];
                        if( P->Point.Z < CIF_NEAR_CLIP )
                                continue;
                        FCifProj Pr = CifProjectVert( Frame, P->Point, FlipZ, FlipY );
                        C3D_VTCF* V = &Verts[NF++];
                        V->x = Pr.X;  V->y = Pr.Y;  V->z = Pr.Z;  V->w = Pr.W;
                        V->s = 0;  V->t = 0;
                        V->r = Clamp( P->Fog.X, 0.f, 1.f ) * 255.0f;
                        V->g = Clamp( P->Fog.Y, 0.f, 1.f ) * 255.0f;
                        V->b = Clamp( P->Fog.Z, 0.f, 1.f ) * 255.0f;
                        V->a = Clamp( P->Fog.W, 0.f, 1.f ) * 255.0f;
                }
                if( NF >= 3 )
                {
                        INT NC = CifClipScreenRect( Verts, NF, ScreenClipped,
                                        (FLOAT) Frame->XB, (FLOAT) Frame->YB,
                                        (FLOAT)( Frame->XB + Frame->X ),
                                        (FLOAT)( Frame->YB + Frame->Y ) );
                        if( NC >= 3 )
                                SubmitTriangles( C3D_EPRIM_TRI, NC, ScreenClipped );
                }
        }
        unguard;
}

/*---------------------------------------------------------------------------------------
        DrawTile: HUD / menus / font tiles.  Engine X,Y are screen pixels relative
        to the frame origin (OpenGLDrv maps them 1:1, so does CIF).
---------------------------------------------------------------------------------------*/
void UCIFRenderDevice::DrawTile( FSceneNode* Frame, FTextureInfo& Info, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U, FLOAT V, FLOAT UL, FLOAT VL, FSpanBuffer* Span, FLOAT Z, FPlane Color, FPlane Fog, DWORD PolyFlags )
{
        guard(UCIFRenderDevice::DrawTile);
        if( !bFrameActive || (PolyFlags & PF_Invisible) || Z < CIF_NEAR_CLIP )
                return;
        if( XL <= 0.0f || YL <= 0.0f )
                return;
        StatTiles++;

        // 2.2.5: clip the tile rectangle to the current scene frame in
        // frame-relative pixels (the canvas normally pre-clips, this keeps
        // every CIF coordinate inside the SDK's documented range even when
        // it does not) and shift the source UVs with the cut edges.
        FLOAT FXMin = 0.0f, FYMin = 0.0f;
        FLOAT FXMax = (FLOAT) Frame->X, FYMax = (FLOAT) Frame->Y;
        FLOAT CX0 = Max( X, FXMin ), CX1 = Min( X + XL, FXMax );
        FLOAT CY0 = Max( Y, FYMin ), CY1 = Min( Y + YL, FYMax );
        if( CX1 <= CX0 || CY1 <= CY0 )
                return;
        FLOAT USpan = UL / XL;
        FLOAT VSpan = VL / YL;
        FLOAT CU  = U + (CX0 - X) * USpan;
        FLOAT CV  = V + (CY0 - Y) * VSpan;
        FLOAT CUL = (CX1 - CX0) * USpan;
        FLOAT CVL = (CY1 - CY0) * VSpan;

        FCifTexture* Tex = AcquireTexture( &Info, (PolyFlags & PF_Masked) ? 1 : 0 );
        if( !Tex )
                return;
        SetPolyBlend( Tex, PolyFlags );
        SetupFilter( Tex, PolyFlags );
        // Match the world modulation setting.
        SetTMapLight( ( Tex->bVQ && !VQModulate ) ? C3D_ETL_NONE : C3D_ETL_MODULATE );

        FLOAT UMult = 1.0f / (Info.UScale * Info.USize);
        FLOAT VMult = 1.0f / (Info.VScale * Info.VSize);
        FLOAT ZC = CifZmap( Z, FlipZ );
        FLOAT W  = 1.0f / Z;
        FLOAT Ox = (FLOAT) Frame->XB;
        FLOAT Oy = (FLOAT) Frame->YB;

        C3D_VTCF Q[4];
        appMemzero( Q, sizeof(Q) );
        // Screen corners: (X,Y) (X+XL,Y) (X+XL,Y+YL) (X,Y+YL); texcoords U..U+UL.
        Q[0].x = CX0    + Ox;  Q[0].y = CY0    + Oy;
        Q[1].x = CX1 + Ox;     Q[1].y = CY0    + Oy;
        Q[2].x = CX1 + Ox;     Q[2].y = CY1 + Oy;
        Q[3].x = CX0    + Ox;  Q[3].y = CY1 + Oy;
        Q[0].s = CU     * UMult * W;  Q[0].t = CV     * VMult * W;
        Q[1].s = (CU+CUL) * UMult * W; Q[1].t = CV     * VMult * W;
        Q[2].s = (CU+CUL) * UMult * W; Q[2].t = (CV+CVL) * VMult * W;
        Q[3].s = CU     * UMult * W;  Q[3].t = (CV+CVL) * VMult * W;
        for( INT i=0; i<4; i++ )
        {
                Q[i].z = ZC;  Q[i].w = W;
                Q[i].r = Clamp( Color.X, 0.f, 1.f ) * 255.0f;
                Q[i].g = Clamp( Color.Y, 0.f, 1.f ) * 255.0f;
                Q[i].b = Clamp( Color.Z, 0.f, 1.f ) * 255.0f;
                Q[i].a = 255.0f;
        }
        SubmitTriangles( C3D_EPRIM_QUAD, 4, Q );
        unguard;
}

/*---------------------------------------------------------------------------------------
        2D/3D lines and points (console, editor overlays).
---------------------------------------------------------------------------------------*/
void UCIFRenderDevice::Draw2DLine( FSceneNode* Frame, FPlane Color, DWORD LineFlags, FVector P1, FVector P2 )
{
        guard(UCIFRenderDevice::Draw2DLine);
        if( !bFrameActive )
                return;
        SetTMapEnable( 0, NULL );
        SetTMapLight( C3D_ETL_NONE );
        SetShade( C3D_ESH_SMOOTH );
        SetBlend( C3D_EASRC_ONE, C3D_EADST_INVSRCALPHA );
        SetZMode( C3D_EZCMP_ALWAYS, C3D_EZMODE_TESTON );
        C3D_VTCF L[2];
        appMemzero( L, sizeof(L) );
        // 2.2.5: clamp both endpoints into the scene-frame rect so every CIF
        // coordinate stays inside the SDK's documented range (the canvas
        // usually pre-clips; editor overlays may not).
        L[0].x = Clamp( P1.X, 0.0f, (FLOAT) Frame->X ) + Frame->XB;
        L[0].y = Clamp( P1.Y, 0.0f, (FLOAT) Frame->Y ) + Frame->YB;
        L[1].x = Clamp( P2.X, 0.0f, (FLOAT) Frame->X ) + Frame->XB;
        L[1].y = Clamp( P2.Y, 0.0f, (FLOAT) Frame->Y ) + Frame->YB;
        for( INT i=0; i<2; i++ )
        {
                // Epic parity (und3d.cpp Draw2DLine): w = 1 -> nearest depth.
                L[i].z = FlipZ ? CIF_Z_FAR : 0.0f;
                L[i].w = 1.0f;
                L[i].r = Clamp( Color.X, 0.f, 1.f ) * 255.0f;
                L[i].g = Clamp( Color.Y, 0.f, 1.f ) * 255.0f;
                L[i].b = Clamp( Color.Z, 0.f, 1.f ) * 255.0f;
                L[i].a = 255.0f;
        }
        SubmitTriangles( C3D_EPRIM_LINE, 2, L );
        unguard;
}

void UCIFRenderDevice::Draw3DLine( FSceneNode* Frame, FPlane Color, DWORD LineFlags, FVector P1, FVector P2 )
{
        guard(UCIFRenderDevice::Draw3DLine);
        P1 = P1.TransformPointBy( Frame->Coords );
        P2 = P2.TransformPointBy( Frame->Coords );
        if( Frame->Viewport->IsOrtho() )
        {
                // Ortho (editor) zoom path, OpenGLDrv parity.
                P1.X = P1.X / Frame->Zoom + Frame->FX2;
                P1.Y = P1.Y / Frame->Zoom + Frame->FY2;
                P2.X = P2.X / Frame->Zoom + Frame->FX2;
                P2.Y = P2.Y / Frame->Zoom + Frame->FY2;
                P1.Z = P2.Z = 1.0f;
                Draw2DLine( Frame, Color, LineFlags, P1, P2 );
        }
        else
        {
                if( P1.Z < CIF_NEAR_CLIP || P2.Z < CIF_NEAR_CLIP )
                        return;
                // Project both endpoints to screen pixels, then draw as a 2D line.
                FLOAT RZ1 = Frame->Proj.Z / P1.Z, RZ2 = Frame->Proj.Z / P2.Z;
                FVector S1( P1.X*RZ1 + Frame->FX15, P1.Y*RZ1 + Frame->FY15, P1.Z );
                FVector S2( P2.X*RZ2 + Frame->FX15, P2.Y*RZ2 + Frame->FY15, P2.Z );
                Draw2DLine( Frame, Color, LineFlags, S1, S2 );
        }
        unguard;
}

void UCIFRenderDevice::Draw2DPoint( FSceneNode* Frame, FPlane Color, DWORD LineFlags, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT Z )
{
        guard(UCIFRenderDevice::Draw2DPoint);
        if( !bFrameActive || Z < CIF_NEAR_CLIP )
                return;
        SetTMapEnable( 0, NULL );
        SetTMapLight( C3D_ETL_NONE );
        SetShade( C3D_ESH_SMOOTH );
        SetBlend( C3D_EASRC_ONE, C3D_EADST_INVSRCALPHA );
        SetZMode( C3D_EZCMP_ALWAYS, C3D_EZMODE_TESTON );
        // Epic parity (und3d.cpp Draw2DPoint): the engine's Z parameter is
        // ignored and the quad renders at the NEAREST depth with w = 1.
        FLOAT ZC = FlipZ ? CIF_Z_FAR : 0.0f;
        FLOAT W  = 1.0f;
        C3D_VTCF Q[4];
        appMemzero( Q, sizeof(Q) );
        // 2.2.5: clamp the point rectangle into the scene-frame rect (same
        // SDK coordinate-range rule as everywhere else).
        FLOAT PX0 = Clamp( Min( X1, X2 ), 0.0f, (FLOAT) Frame->X );
        FLOAT PX1 = Clamp( Max( X1, X2 ), 0.0f, (FLOAT) Frame->X );
        FLOAT PY0 = Clamp( Min( Y1, Y2 ), 0.0f, (FLOAT) Frame->Y );
        FLOAT PY1 = Clamp( Max( Y1, Y2 ), 0.0f, (FLOAT) Frame->Y );
        Q[0].x = PX0 + Frame->XB;  Q[0].y = PY0 + Frame->YB;
        Q[1].x = PX1 + Frame->XB;  Q[1].y = PY0 + Frame->YB;
        Q[2].x = PX1 + Frame->XB;  Q[2].y = PY1 + Frame->YB;
        Q[3].x = PX0 + Frame->XB;  Q[3].y = PY1 + Frame->YB;
        for( INT i=0; i<4; i++ )
        {
                Q[i].z = ZC;  Q[i].w = W;
                Q[i].r = Clamp( Color.X, 0.f, 1.f ) * 255.0f;
                Q[i].g = Clamp( Color.Y, 0.f, 1.f ) * 255.0f;
                Q[i].b = Clamp( Color.Z, 0.f, 1.f ) * 255.0f;
                Q[i].a = 255.0f;
        }
        SubmitTriangles( C3D_EPRIM_QUAD, 4, Q );
        unguard;
}

/*---------------------------------------------------------------------------------------
        Hit proxies: intentionally empty (Epic's own D3DDrv does the same; the
        game is unaffected, only UnrealEd picking is degraded).
---------------------------------------------------------------------------------------*/
void UCIFRenderDevice::PushHit( const BYTE* Data, INT Count )
{
        guard(UCIFRenderDevice::PushHit);
        unguard;
}

void UCIFRenderDevice::PopHit( INT Count, UBOOL bForce )
{
        guard(UCIFRenderDevice::PopHit);
        unguard;
}

/*---------------------------------------------------------------------------------------
        Stats / precache / pixels.
---------------------------------------------------------------------------------------*/
void UCIFRenderDevice::PrecacheTexture( FTextureInfo& Info, DWORD PolyFlags )
{
        guard(UCIFRenderDevice::PrecacheTexture);
#if CIFDRV_ENGINE == 2
        if( UsePrecache && bHardwareReady && !GIsEditor )
                TexCache.Precache( &Info, (PolyFlags & PF_Masked) ? 1 : 0 );
#else
        AcquireTexture( &Info, (PolyFlags & PF_Masked) ? 1 : 0 );
#endif
        unguard;
}

void UCIFRenderDevice::GetStats( TCHAR* Result )
{
        guard(UCIFRenderDevice::GetStats);
        appSprintf
        (
                Result,
                TEXT("CIFDrv stats: surfs=%i polys=%i tiles=%i texswitch=%i batch=%i cache=%iK staged=%i composite=%i fails=%i"),
                StatSurfs,
                StatPolys,
                StatTiles,
                StatTexSwitches,
                StatBatches,
                TexCache.GetTotalBytes() / 1024,
                TexCache.GetStagedCount(),
                (INT)bHasComposite,
                TexCache.GetRegisterFailures()
        );
        unguard;
}

void UCIFRenderDevice::ReadPixels( FColor* Pixels )
{
        guard(UCIFRenderDevice::ReadPixels);
        if( !bHardwareReady || !Pixels || !Viewport || Viewport->SizeX!=SizeX || Viewport->SizeY!=SizeY )
                return;
        DWORD Pitch = 0;
        BYTE* Bits = (BYTE*) DDraw.LockBack( Pitch );
        if( !Bits )
                return;
        C3D_UINT32 Fmt = DDraw.GetDrawPixelFormat();
        for( INT y=0; y<SizeY; y++ )
        {
                // DDraw surface memory is top-down (row 0 = the top scanline),
                // exactly how the CIFPROBE readback walks it - 2.2.4's
                // (SizeY-1-y) produced vertically inverted screenshots.
                WORD* Src = (WORD*)( Bits + y * Pitch * 2 );
                FColor* Dst = Pixels + y * SizeX;
                for( INT x=0; x<SizeX; x++ )
                {
                        WORD P = Src[x];
                        if( Fmt == C3D_EPF_RGB565 )
                        {
                                Dst[x].R = (BYTE)(((P >> 11) & 0x1f) * 255 / 31);
                                Dst[x].G = (BYTE)(((P >> 5)  & 0x3f) * 255 / 63);
                                Dst[x].B = (BYTE)(( P        & 0x1f) * 255 / 31);
                        }
                        else
                        {
                                Dst[x].R = (BYTE)(((P >> 10) & 0x1f) * 255 / 31);
                                Dst[x].G = (BYTE)(((P >> 5)  & 0x1f) * 255 / 31);
                                Dst[x].B = (BYTE)(( P        & 0x1f) * 255 / 31);
                        }
                        Dst[x].A = 255;
                }
        }
        DDraw.UnlockBack();
        unguard;
}

/*---------------------------------------------------------------------------------------
        The End.
---------------------------------------------------------------------------------------*/
