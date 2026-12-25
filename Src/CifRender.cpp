// Unreal Gold 226 and UT432 render device for the ATI 3D CIF API.
// See RENDERING.md for frame submission and texture lifetime constraints.

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "CIFDrv.h"
#include "CifVisibility.h"

// VC6 compatibility shims.
#ifndef FORCEINLINE
#define FORCEINLINE inline
#endif

FCifProfiler GCifProfile;

static void CifReportCycles( DWORD Frame )
{
        FCifProfiler& P = GCifProfile;
        debugf( NAME_Log, TEXT("CIFDrv cycles: through=%i frames=%i outside=%i frame=%i world=%i fog=%i actors=%i tiles=%i light=%i fogsample=%i lookup=%i stage=%i register=%i color=%i back=%i depth=%i setup=%i state=%i prim=%i begin=%i end=%i flip=%i"),
                (INT)Frame, P.Frames, P.Average(CZ_Outside), P.Average(CZ_Frame),
                P.Average(CZ_World), P.Average(CZ_Fog), P.Average(CZ_Actors), P.Average(CZ_Tiles),
                P.Average(CZ_Light), P.Average(CZ_FogSample), P.Average(CZ_Lookup),
                P.Average(CZ_Stage), P.Average(CZ_Register), P.Average(CZ_Color), P.Average(CZ_Back),
                P.Average(CZ_Depth), P.Average(CZ_Setup),
                P.Average(CZ_State), P.Average(CZ_Prim), P.Average(CZ_Begin),
                P.Average(CZ_End), P.Average(CZ_Flip) );
        static const TCHAR* Names[CC_Count] = { TEXT("small"), TEXT("large"), TEXT("strip"), TEXT("bind"), TEXT("state"), TEXT("end"), TEXT("register"), TEXT("unbind"), TEXT("reset") };
        for( INT i=0; i<CC_Count; i++ )
        {
                const FCifCallStats& D=P.Detail[i];
                if( D.Calls )
                        debugf( NAME_Log, TEXT("CIFDrv submit: through=%i kind=%s calls=%u verts=%u ticksPerFrame=%u peak=%u"),
                                (INT)Frame,Names[i],D.Calls,D.Vertices,(unsigned)(D.Total/P.Frames),(unsigned)D.Peak );
        }
        static const TCHAR* PassNames[CP_Count] = { TEXT("other"), TEXT("world"), TEXT("actors"), TEXT("fog"), TEXT("tiles"), TEXT("depth"), TEXT("mixed") };
        for( INT p=0; p<CP_Count; p++ )
        {
                const FCifCallStats& A=P.Passes[p];
                const FCifCallStats& L=P.Large[p];
                if( A.Calls )
                        debugf(NAME_Log,TEXT("CIFDrv pass: through=%i source=%s calls=%u verts=%u ticksPerFrame=%u largeCalls=%u largeVerts=%u largeTicksPerFrame=%u peak=%u"),
                                (INT)Frame,PassNames[p],A.Calls,A.Vertices,(unsigned)(A.Total/P.Frames),L.Calls,L.Vertices,(unsigned)(L.Total/P.Frames),(unsigned)A.Peak);
        }
        if( P.Refreshes ) debugf(NAME_Log,TEXT("CIFDrv RGB cache entries refreshed=%u"),P.Refreshes);
        if( P.HudDepth ) debugf(NAME_Log,TEXT("CIFDrv final HUD depth resets skipped=%u"),P.HudDepth);
        if( P.CleanDepth ) debugf(NAME_Log,TEXT("CIFDrv read-only depth resets skipped=%u"),P.CleanDepth);
        debugf( NAME_Log, TEXT("CIFDrv batches: through=%i merged=%u rgbBytes=%u dynamicBytes=%u reusedBlocks=%u sharedPoints=%u skippedStates=%u depthQuads=%u nativeTiles=%u"), (INT)Frame,P.Merged,P.RgbBytes,P.DynamicBytes,P.ReusedBlocks,P.SharedPoints,P.SkippedStates,P.DepthQuads,P.NativeTiles );
        debugf( NAME_Log, TEXT("CIFDrv workload: through=%i tileLists=%u tiles=%u tilePrimTicksPerFrame=%u emptyFog=%u dynamicP8Bytes=%u earlyFills=%u deferredFills=%u"),
                (INT)Frame,P.TileLists,P.TileCount,(unsigned)(P.TilePrimTicks/P.Frames),P.EmptyFog,P.DynamicP8,P.EarlyFills,P.DeferredFills );
        debugf( NAME_Log, TEXT("CIFDrv gaps: through=%i lock=%u world=%u actors=%u tiles=%u other=%u"),
                (INT)Frame,(unsigned)(P.Gaps[CZ_Outside]/P.Frames),(unsigned)(P.Gaps[CZ_World]/P.Frames),
                (unsigned)(P.Gaps[CZ_Actors]/P.Frames),(unsigned)(P.Gaps[CZ_Tiles]/P.Frames),
                (unsigned)((P.Cycles[CZ_Outside]-P.Gaps[CZ_Outside]-P.Gaps[CZ_World]-P.Gaps[CZ_Actors]-P.Gaps[CZ_Tiles])/P.Frames) );
        debugf(NAME_Log,TEXT("CIFDrv reuse: through=%i buffers=%u tiles=%u flatSamples=%u"),
                (INT)Frame,P.BufferHits,P.TileReuse,P.FlatSamples);
        if( P.DepthRanges || P.RangeFallbacks )
                debugf(NAME_Log,TEXT("CIFDrv depth ranges: through=%i joined=%u fallback=%u keptStates=%u"),
                        (INT)Frame,P.DepthRanges,P.RangeFallbacks,P.KeptStates);
        if( P.Tested )
                debugf(NAME_Log,TEXT("CIFDrv visibility: through=%i tested=%u hidden=%u noSamples=%u"),
                        (INT)Frame,P.Tested,P.Hidden,P.NoSamples);
        P.Clear();
}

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
// State IDs and the four negative packet kinds fit in a signed short.
// Preserve the original eight-byte command even with profiling enabled.
struct FCifCommand { short Kind; unsigned short Source; DWORD Value; };
struct FCifFrame
{
        FCifCommand* Commands;
        C3D_VTCF* Vertices;
        INT Count, Capacity, Used, Limit;
        DWORD ClearPixel;
        UBOOL Failed, ColorReady;
        DWORD TileFlags;
        FLOAT TileUScale, TileVScale, TileUMult, TileVMult;
        INT TileWidth, TileHeight;

        // Used counts committed vertices. A triangle batch grows in the
        // unused tail until FlushBatch commits it. Never retain a pointer
        // into this allocation across another reservation.
        C3D_VTCF* Reserve( DWORD Count )
        {
                if( Failed || Count>(DWORD)(524288-Used) ) return NULL;
                INT Need=Used+(INT)Count;
                if( Need>Limit )
                {
                        INT Cap=Limit ? Limit : 8192;
                        while( Cap<Need ) Cap*=2;
                        C3D_VTCF* P=(C3D_VTCF*)appRealloc(Vertices,Cap*sizeof(C3D_VTCF),TEXT("CIFVertices"));
                        if( !P ) return NULL;
                        Vertices=P; Limit=Cap;
                }
                return Vertices+Used;
        }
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
        if( GCifLogFile )
        {
                CloseHandle(GCifLogFile);
                GCifLogFile=NULL;
                GCifLogEnabled=0;
        }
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
// Advanced Options reads the class defaults before a device exists.
void UCIFRenderDevice::SetOptionDefaults( BITFIELD Enabled )
{
        VolumetricLighting   = Enabled;
        ShinySurfaces        = Enabled;
        Coronas              = Enabled;
        HighDetailActors     = Enabled;
        UseBilinear        = 0;
        UseVQBilinear      = Enabled;
        UseAdaptiveLighting = 0;
        UseDetailTextures  = 0;
        WorldGamma         = 100;
        UseMipmaps         = Enabled;
        UsePrecache        = 1;
        EarlyColorClear    = 0;
        UseQuadLists       = 0;
        UseVisibilityCulling = 0;
        UseDepthRanges     = 0;
        UseDepthQuad       = 0;
        UseBlitPresent     = 0;
        UseVSync           = 1;
        UseDither          = Enabled;
        UseLightmaps       = Enabled;
        // Linear, single-level VQ with vertex lighting.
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
        // of a 4 MB board. Zero disables the soft eviction budget.
        MaxTextureCacheMB  = 2;
}

UCIFRenderDevice::UCIFRenderDevice()
{
        SetOptionDefaults( 1 );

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
        ProfileCycles      = 0;
        LogStats           = 1;
        LogStatsInterval   = 64;
        LogSpam            = 0;
        VQPlace            = 1;
#if CIFDRV_ENGINE == 2
        TracePending = 0;
        TraceRequests = 0;
#endif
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
        P.W = 1.0f / View.Z;
        FLOAT RZ = Frame->Proj.Z * P.W;
        P.X = View.X * RZ + Frame->FX15 + Frame->XB;
        P.Y = View.Y * RZ + Frame->FY15 + Frame->YB;
        if( bFlipY )
                P.Y = 2.0f * Frame->YB + Frame->Y - P.Y;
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
                const C3D_VTCF* B = &In[i+1 == NIn ? 0 : i+1];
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

// Alternate between two buffers. The caller consumes the returned ring
// before the next clip, either in its own input or in ClipScratchB.
static C3D_VTCF ClipScratchA[CIF_CLIP_MAX];
static C3D_VTCF ClipScratchB[CIF_CLIP_MAX];

static INT CifClipScreenRect( const C3D_VTCF* In, INT NIn, const C3D_VTCF*& Out,
                              FLOAT XMin, FLOAT YMin, FLOAT XMax, FLOAT YMax )
{
        INT N;
        Out = In;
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
                return NIn;
        N = CifClipPlane( In, NIn, ClipScratchA, 0, XMin, 0 );
        if( N < 3 ) return 0;
        N = CifClipPlane( ClipScratchA, N, ClipScratchB, 0, XMax, 1 );
        if( N < 3 ) return 0;
        N = CifClipPlane( ClipScratchB, N, ClipScratchA, 1, YMin, 0 );
        if( N < 3 ) return 0;
        N = CifClipPlane( ClipScratchA, N, ClipScratchB, 1, YMax, 1 );
        if( N < 3 ) return 0;
        Out = ClipScratchB;
        return N;
}

// Depth for engine "z" parameters (DrawTile / Draw2D* pass view-space Z).
// Same curve as the projected vertices, so z-buffered tiles/HUD sort
// against the world exactly like Epic's D3DDrv (RHW = 1/Z).
static FORCEINLINE FLOAT CifZmap( FLOAT W, UBOOL bFlipZ )
{
        FLOAT Z = CifDepthFromW( W );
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

// Prepare once per surface pass. No mip or palette pointers survive the draw.
struct FCifLightmap
{
        const BYTE* Data;
        const FColor* Palette;
        INT Pitch, MaxX, MaxY, Indexed;
        FLOAT Width, Height, Scale;
};

static INT CifPrepareLightmap( const FTextureInfo* Info, FCifLightmap& Map )
{
        if( !Info || Info->NumMips < 1 || !Info->Mips[0] || !Info->Mips[0]->DataPtr )
                return 0;
        if( Info->Format != TEXF_RGBA7 && Info->Format != TEXF_RGBA8 && Info->Format != TEXF_P8 )
                return 0;
        const FMipmapBase* Mip = Info->Mips[0];
        if( Mip->USize < 1 || Mip->VSize < 1 )
                return 0;
        Map.Data = (const BYTE*)Mip->DataPtr;
        Map.Pitch = Mip->USize;
        Map.MaxX = (Info->UClamp > 0 && Info->UClamp < Mip->USize ? Info->UClamp : Mip->USize)-1;
        Map.MaxY = (Info->VClamp > 0 && Info->VClamp < Mip->VSize ? Info->VClamp : Mip->VSize)-1;
        Map.Width = (FLOAT)Info->USize;
        Map.Height = (FLOAT)Info->VSize;
        Map.Indexed = Info->Format == TEXF_P8;
        Map.Palette = Map.Indexed ? Info->Palette : NULL;
        Map.Scale = Info->Format == TEXF_RGBA8 ? 1.f : 2.f;
        return 1;
}

static FORCEINLINE FLOAT CifFilterChannel( INT A, INT B, INT C, INT D, FLOAT X, FLOAT Y, FLOAT Scale )
{
        FLOAT Top = A + (B-A)*X;
        FLOAT Bottom = C + (D-C)*X;
        return Min(255.f,(Top + (Bottom-Top)*Y)*Scale);
}

static void CifSampleLightmap( const FCifLightmap& Map, FLOAT U, FLOAT V, C3D_VTCF* Out, INT Fog=0 )
{
        FCifScope Timer(Fog ? CZ_FogSample : CZ_Light);
        FLOAT X = Clamp( U*Map.Width-0.5f, 0.f, (FLOAT)Map.MaxX );
        FLOAT Y = Clamp( V*Map.Height-0.5f, 0.f, (FLOAT)Map.MaxY );
        INT X0 = (INT)appFloor(X), Y0 = (INT)appFloor(Y);
        // Exact sample or a constant 1x1 map. No interpolation or
        // neighbouring texel loads are needed for any channel.
        if( !Map.Indexed && X==X0 && Y==Y0 )
        {
                const BYTE* P = Map.Data + 4*(Y0*Map.Pitch+X0);
                Out->r=Min(255.f,P[2]*Map.Scale);
                Out->g=Min(255.f,P[1]*Map.Scale);
                Out->b=Min(255.f,P[0]*Map.Scale);
                if( Fog ) Out->a=Min(255.f,P[3]*Map.Scale);
                return;
        }
        INT X1 = Min(X0+1,Map.MaxX);
        INT Row = Y0*Map.Pitch;
        INT Next = Y0 < Map.MaxY ? Row+Map.Pitch : Row;
        FLOAT FX = X-X0, FY = Y-Y0;
        const BYTE* Data = Map.Data;
        if( !Map.Indexed )
        {
                // BGRA7777 and BGRA8888 share a layout. Only fog needs alpha.
                const BYTE* A = Data + 4*(Row+X0);
                const BYTE* B = Data + 4*(Row+X1);
                const BYTE* C = Data + 4*(Next+X0);
                const BYTE* D = Data + 4*(Next+X1);
                // A constant neighbourhood needs no bilinear arithmetic.
                // Include alpha for fog, even when every RGB byte is zero.
                DWORD PA,PB,PC,PD;
                memcpy(&PA,A,4); memcpy(&PB,B,4); memcpy(&PC,C,4); memcpy(&PD,D,4);
                if( PA==PD && PA==PB && PA==PC )
                {
                        Out->r=Min(255.f,A[2]*Map.Scale);
                        Out->g=Min(255.f,A[1]*Map.Scale);
                        Out->b=Min(255.f,A[0]*Map.Scale);
                        if( Fog ) Out->a=Min(255.f,A[3]*Map.Scale);
                        if( GCifProfile.Active ) GCifProfile.FlatSamples++;
                        return;
                }
                Out->r = CifFilterChannel(A[2],B[2],C[2],D[2],FX,FY,Map.Scale);
                Out->g = CifFilterChannel(A[1],B[1],C[1],D[1],FX,FY,Map.Scale);
                Out->b = CifFilterChannel(A[0],B[0],C[0],D[0],FX,FY,Map.Scale);
                if( Fog )
                        Out->a = CifFilterChannel(A[3],B[3],C[3],D[3],FX,FY,Map.Scale);
                return;
        }

        // Filter palette colours, never indices. A missing palette means greyscale.
        INT I = Data[Row+X0], J = Data[Row+X1], K = Data[Next+X0], L = Data[Next+X1];
        const FColor* P = Map.Palette;
        if( P )
        {
                Out->r = CifFilterChannel(P[I].R,P[J].R,P[K].R,P[L].R,FX,FY,Map.Scale);
                Out->g = CifFilterChannel(P[I].G,P[J].G,P[K].G,P[L].G,FX,FY,Map.Scale);
                Out->b = CifFilterChannel(P[I].B,P[J].B,P[K].B,P[L].B,FX,FY,Map.Scale);
        }
        else
                Out->r = Out->g = Out->b = CifFilterChannel(I,J,K,L,FX,FY,Map.Scale);
        if( Fog ) Out->a = 0.f;
}

// Working vertex for complex surfaces (clipped in view space).
struct FCifCpxVert
{
        FVector View;     // view-space position
        FLOAT   U, V;     // base texture coords, surface-axis world units (pan included)
        FLOAT   LU, LV;   // lightmap coords, surface-axis world units (pan included)
};
// Scratch buffers (file-scope; the device object is not reentrant).
// A 128-vertex ring can gain one vertex at the near plane.
static FCifCpxVert NearScratch[CIF_CLIP_MAX];

// Per-facet scratch, indexed by the same polygon walk in both passes.
// A crossing polygon needs its own interpolated fog coordinates and uses
// the regular path. Large facets can still reuse their first 512 vertices.
struct FCifFogVertex
{
        FCifProj P;
        FLOAT S, T, U, V;
};
enum { CIF_FOG_VERTS = 512 };
static FCifFogVertex FogVertices[CIF_FOG_VERTS];
static BYTE FogReusable[CIF_FOG_VERTS];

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
        C3D_BOOL Change0 = !(State.Valid & CIF_VALID_BLEND) || State.BlendSrc != Src;
        C3D_BOOL Change1 = !(State.Valid & CIF_VALID_BLEND) || State.BlendDst != Dst;
        if( !Change0 && !Change1 ) return;
        FlushBatch();
        State.BlendSrc = Src;
        State.BlendDst = Dst;
        State.Valid &= ~CIF_VALID_BLEND;
        C3D_EC Result0 = Change0 ? CifSetState( C3D_ERS_ALPHA_SRC, &Src ) : C3D_EC_OK;
        C3D_EC Result1 = Change1 ? CifSetState( C3D_ERS_ALPHA_DST, &Dst ) : C3D_EC_OK;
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
        // Fog and untextured overlays can switch sampling off while the
        // registration is pinned. Unlock still detaches it before uploads.
        if( !En && (State.Valid & CIF_VALID_TEXTURE) ) Handle=State.TMapHandle;
        C3D_BOOL ChangeHandle = !(State.Valid & CIF_VALID_TEXTURE) || State.TMapHandle != Handle;
        if( ChangeHandle ) StatTexSwitches++;
        C3D_BOOL ChangeEnable = !(State.Valid & CIF_VALID_TEXTURE) || State.TMapEnable != En;
        State.TMapEnable = En;
        State.TMapHandle = Handle;
        State.Valid &= ~CIF_VALID_TEXTURE;
        C3D_EC Result0 = ChangeHandle ? CifSetState( C3D_ERS_TMAP_SELECT, &Handle ) : C3D_EC_OK;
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
        C3D_BOOL Change0 = !(State.Valid & CIF_VALID_DEPTH) || State.ZCmp != Cmp;
        C3D_BOOL Change1 = !(State.Valid & CIF_VALID_DEPTH) || State.ZMode != Mode;
        if( !Change0 && !Change1 ) return;
        FlushBatch();
        State.ZCmp  = Cmp;
        State.ZMode = Mode;
        State.Valid &= ~CIF_VALID_DEPTH;
        C3D_EC Result0 = Change0 ? CifSetState( C3D_ERS_Z_CMP_FNC, &Cmp ) : C3D_EC_OK;
        C3D_EC Result1 = Change1 ? CifSetState( C3D_ERS_Z_MODE, &Mode ) : C3D_EC_OK;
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
        if( PolyFlags & PF_Masked )
        {
                // 2.3.12: VQ codebook words are RGB565 (Mandrill.vqt proof)
                // and carry NO alpha bit, so ALPHA_MASK would kill texels at
                // random (bit 15 is the red MSB in 565).  Masked VQ textures
                // use the chroma key instead: UVQConv keeps transparent
                // texels in word 0x0000 (black) and the TMAP chroma key is
                // black (SDK Example 2).  RGB1555 masking is unchanged.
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
        // the batch is state-uniform and in exact submission order.
        if( (Prim == C3D_EPRIM_TRI || Prim == C3D_EPRIM_QUAD) &&
            BatchVerts && BatchPtrs && BatchMaxTris > 0 && NumVerts-2 <= BatchMaxTris )
        {
                INT NeedTris = (Prim == C3D_EPRIM_QUAD) ? 2 : (NumVerts >= 3 ? NumVerts - 2 : 0);
                if( NeedTris <= 0 )
                        return;
                if( BatchNumTris + NeedTris > BatchMaxTris )
                        FlushBatch();
                // Both quads and fans start with a contiguous triangle.
                C3D_VTCF* Dest = Recording ? Pending->Reserve((BatchNumTris+NeedTris)*3) : BatchVerts;
                if( !Dest )
                {
                        if( !Pending->Failed )
                        {
                                Pending->Failed=1;
                                StatCifErrs++;
                                debugf(NAME_Error,TEXT("CIFDrv: triangle storage full, dropping incomplete frame"));
                        }
                        BatchNumTris=0;
                        return;
                }
                Dest += BatchNumTris*3;
                memcpy( Dest, Buf, 3*sizeof(C3D_VTCF) );
                for( INT i=1; i<NeedTris; i++ )
                {
                        Dest += 3;
                        Dest[0] = Buf[0];
                        memcpy( Dest+1, Buf+i+1, 2*sizeof(C3D_VTCF) );
                }
                // Keep the source of pending triangles even when a later
                // callback flushes them. Never split batches for profiling.
                if( GCifProfile.Active )
                {
                        ECifPass P=GCifProfile.Source();
                        if( !BatchNumTris ) GCifProfile.BatchPass=P;
                        else if( GCifProfile.BatchPass!=P ) GCifProfile.BatchPass=CP_Mixed;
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
        const INT Count = BatchNumTris * 3;
        if( Recording )
        {
                // State commands do not allocate vertices. Tiles, strips
                // and depth boundaries always flush the fan batch first.
                QueueCommand(-1,Count,Pending->Vertices+Pending->Used);
        }
        else
        {
                for( INT i=0; i<Count; i++ )
                        BatchPtrs[i] = BatchVerts+i;
                CifRenderList( BatchPtrs, (C3D_UINT32)Count );
        }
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
#if defined(CIFDRV_ENGINE_225)
        debugf( NAME_Init, TEXT("CIFDrv: experimental Unreal 225f renderer") );
#endif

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
        SupportsTC           = 0;
        PrecacheOnFlip       = 0;
        SupportsLazyTextures = 0;
#if !defined(CIFDRV_ENGINE_225)
        PrefersDeferredLoad  = UsePrecache;
#endif
#if defined(CIFDRV_ENGINE_UT)
        DetailTextures       = UseDetailTextures;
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
        if( !DDraw.Init( (HWND)Viewport->GetWindow(), NewX, NewY, UseBlitPresent ) )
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
        Read both menu and INI-only settings from the active game config.
        Unreal 226 does not reliably copy reflected settings into the native
        device instance. Missing keys retain the constructor defaults.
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
        CifCfgBool( TEXT("EarlyColorClear"),  EarlyColorClear );
        CifCfgBool( TEXT("UseVisibilityCulling"), UseVisibilityCulling );
        CifCfgBool( TEXT("UseQuadLists"),     UseQuadLists );
        CifCfgBool( TEXT("UseDepthRanges"),    UseDepthRanges );
        CifCfgBool( TEXT("UseDepthQuad"),     UseDepthQuad );
        CifCfgBool( TEXT("UseBlitPresent"),   UseBlitPresent );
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
        CifCfgBool( TEXT("UseVQBilinear"),    UseVQBilinear );
        CifCfgBool( TEXT("UseAdaptiveLighting"), UseAdaptiveLighting );
        CifCfgBool( TEXT("UseDetailTextures"), UseDetailTextures );
#if defined(CIFDRV_ENGINE_UT)
        DetailTextures = UseDetailTextures;
#endif
        CifCfgInt( TEXT("WorldGamma"), WorldGamma );
        WorldGamma=Clamp(WorldGamma,50,200);
        if( WorldGamma!=100 )
                for( INT j=0; j<256; ++j )
                        LightCurve[j]=(FLOAT)(255.0*pow(j/255.0,100.0/WorldGamma));
        StatRefined=StatDetail=0;
        debugf(NAME_Init,TEXT("CIFDrv quality: VQbilinear=%i adaptive=%i detail=%i gamma=%i"),
                (INT)UseVQBilinear,(INT)UseAdaptiveLighting,(INT)UseDetailTextures,WorldGamma);
        CifCfgBool( TEXT("UseMipmaps"),       UseMipmaps );
        CifCfgBool( TEXT("UsePrecache"),      UsePrecache );
#if CIFDRV_ENGINE == 2
        PrefersDeferredLoad = UsePrecache;
        if( !UsePrecache ) PrecacheOnFlip = 0;
        debugf( NAME_Init, TEXT("CIFDrv UT precache v1: UsePrecache=%i, VQ only, no speculative retries"), (INT)UsePrecache );
#endif
        CifCfgBool( TEXT("UseVSync"),         UseVSync );
        CifCfgBool( TEXT("UseDither"),        UseDither );
        BITFIELD cfgCoronas = Coronas;
        CifCfgBool( TEXT("Coronas"), cfgCoronas );
        Coronas = cfgCoronas ? 1 : 0;
        BITFIELD cfgHighDetailActors = HighDetailActors;
        CifCfgBool( TEXT("HighDetailActors"), cfgHighDetailActors );
        HighDetailActors = cfgHighDetailActors ? 1 : 0;
        BITFIELD cfgShinySurfaces = ShinySurfaces;
        CifCfgBool( TEXT("ShinySurfaces"), cfgShinySurfaces );
        ShinySurfaces = cfgShinySurfaces ? 1 : 0;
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
        CifCfgBool( TEXT("ProfileCycles"),    ProfileCycles );
        GCifProfile.Configure(ProfileCycles,GTimestamp);
        if( ProfileCycles )
                debugf( NAME_Init, TEXT("CIFDrv RDTSC profiling requested, active=%i"), GCifProfile.Enabled );
        CifCfgBool( TEXT("LogStats"),         LogStats );
        CifCfgBool( TEXT("LogSpam"),          LogSpam );
        CifCfgBool( TEXT("VQPlace"),          VQPlace );
        CifCfgInt ( TEXT("WorldLightFloor"), WorldLightFloor );
        WorldLightFloor = Clamp( WorldLightFloor, 0, 100 );
        debugf( NAME_Init, TEXT("CIFDrv lighting: UseLightmaps=%i WorldLightFloor=%i VQModulate=%i"), (INT)UseLightmaps, WorldLightFloor, (INT)VQModulate );
        CifCfgInt ( TEXT("MaxTextureCacheMB"), MaxTextureCacheMB );
        CifCfgInt ( TEXT("LogStatsInterval"),  LogStatsInterval );
        debugf( NAME_Init, TEXT("CIFDrv cfg [CIFDrv.CIFRenderDevice]: NoVQ=%i VQMips=%i VQTile=%i VQMod=%i VQPlace=%i"),
                (INT)NoVQ, (INT)VQMips, (INT)VQTile, (INT)VQModulate, (INT)VQPlace );
        debugf( NAME_Init, TEXT("CIFDrv cfg: LogStats=%i Interval=%i LogSpam=%i MaxTexMB=%i Bilinear=%i Mipmaps=%i Dither=%i"),
                (INT)LogStats, (INT)LogStatsInterval, (INT)LogSpam, (INT)MaxTextureCacheMB, (INT)UseBilinear, (INT)UseMipmaps, (INT)UseDither );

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
                debugf( NAME_Init, TEXT("CIFDrv: using the Rage Pro tiled layout where supported") );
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
        GCifProfile.Configure(0,0);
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

#if CIFDRV_ENGINE == 2
// The engine can buffer the last part of a log even during map travel.
// Only an existing CIFDrv.log opts into synchronous transition checkpoints.
void UCIFRenderDevice::TraceTransition( const char* Phase )
{
        if( !GCifLogFile ) return;
        char Line[320];
        wsprintfA(Line,"CIFDrv ms=%lu frame=%lu phase=%s requests=%lu cacheK=%i placedK=%i queued=%i regfail=%i ciferr=%i presented=%lu flipfail=%lu",
                GetTickCount(),(DWORD)FrameCounter,Phase,TraceRequests,TexCache.GetTotalBytes()/1024,
                TexCache.GetPlacedBytes()/1024,TexCache.GetStagedCount(),TexCache.GetRegisterFailures(),
                StatCifErrs,(DWORD)Presented,(DWORD)FlipFailures);
        FCifApi::LogError(Line);
        FlushFileBuffers(GCifLogFile);
}
#endif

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
        if( LogStats )
                debugf(NAME_Log,TEXT("CIFDrv UT flush: frame=%i allow=%i precache=%i cacheK=%i arenaK=%i placedK=%i queued=%i evictions=%i errors=%i"),
                        (INT)FrameCounter,(INT)AllowPrecache,(INT)UsePrecache,TexCache.GetTotalBytes()/1024,
                        TexCache.GetArenaBytes()/1024,TexCache.GetPlacedBytes()/1024,TexCache.GetStagedCount(),
                        TexCache.GetEvictions(),TexCache.GetRegisterFailures());
        TracePending=GCifLogEnabled;
        TraceRequests=0;
        if( TracePending ) TraceTransition(AllowPrecache ? "flush-precache" : "flush");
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
UBOOL UCIFRenderDevice::BeginPass( UBOOL First, DWORD ClearPixel, UBOOL ColorReady )
{
        bFrameActive = bFrameDrawn = 0;
        FCifScope Timer(CZ_Setup);
        if( First && !ColorReady && !CIF_TIMED(CZ_Color, DDraw.ColorFill(ClearPixel)) )
                return 0;
        DWORD Pitch=0;
        void* pBack=CIF_TIMED(CZ_Back, DDraw.LockBack(Pitch));
        if( !pBack ) return 0;
        CIF_TIMED(CZ_Back, DDraw.UnlockBack());
        if( bHasZBuffer && !CIF_TIMED(CZ_Depth, DDraw.DepthFillZ(FlipZ ? 0 : 0xffff,
                Presented < 2 || DDraw.PendingRestore() || (First && !(Presented % 256)),Pitch)) )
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

        if( CIF_TIMED(CZ_Begin, FCifApi::RenderBegin(hRC))!=C3D_EC_OK )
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

// Negative kinds are a list (-1), strip (-2), depth reset (-3) or tile list (-4).
// Limits keep the byte calculations bounded on 32-bit Windows.
C3D_EC UCIFRenderDevice::QueueCommand( INT Kind, DWORD Value, const C3D_VTCF* V )
{
        FCifFrame& F=*Pending;
        if( F.Failed ) return C3D_EC_MEMALLOCFAIL;
        if( Kind==-4 && (!V || Value!=4 || BatchMaxTris<2) ) goto failed;
        // Only scalar draw states enter the queue. If the same state is
        // overwritten before a draw, retain only the last write, in order.
        if( Kind>=0 )
        {
                for( INT k=F.Count-1; k>=0 && F.Commands[k].Kind>=0; k-- )
                        if( F.Commands[k].Kind==Kind )
                        {
                                for( INT j=k; j+1<F.Count; j++ ) F.Commands[j]=F.Commands[j+1];
                                F.Count--;
                                if( GCifProfile.Active ) GCifProfile.SkippedStates++;
                                break;
                        }
        }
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
                C3D_VTCF* Dest=F.Reserve(Value);
                if( !Dest ) goto failed;
                if( V!=Dest ) appMemcpy(Dest,V,Value*sizeof(C3D_VTCF));
                F.Used+=(INT)Value;
                if( Kind==-4 && F.Count && F.Commands[F.Count-1].Kind==-4 &&
                    F.Commands[F.Count-1].Value+Value <= (DWORD)(BatchMaxTris/2)*4 )
                {
                        F.Commands[F.Count-1].Value+=Value;
                        return C3D_EC_OK;
                }
        }
        if( Kind==-4 ) StatBatches++;
        F.Commands[F.Count].Kind=(short)Kind;
        if( GCifProfile.Active && V )
                F.Commands[F.Count].Source=Kind==-4 ? CP_Tiles : Kind==-1 ? GCifProfile.BatchPass : GCifProfile.Source();
        F.Commands[F.Count++].Value=Value;
        return C3D_EC_OK;
failed:
        F.Failed=1;
        StatCifErrs++;
        debugf(NAME_Error,TEXT("CIFDrv: command buffer full, dropping incomplete frame"));
        return C3D_EC_MEMALLOCFAIL;
}


// Only used at a recorded depth boundary. The recorder invalidates every
// draw state at this boundary, so the next draw restores its own settings.
UBOOL UCIFRenderDevice::TryDepthQuad()
{
        DWORD Off=0, Src=C3D_EASRC_ZERO, Dst=C3D_EADST_ONE;
        DWORD Mode=C3D_EZMODE_TESTON_WRITEZ, Cmp=C3D_EZCMP_ALWAYS;
        DWORD Prim=C3D_EPRIM_TRI, Shade=C3D_ESH_SMOOTH, Op=C3D_ETEXOP_NONE;
        if( CifSetState(C3D_ERS_TMAP_EN,&Off)!=C3D_EC_OK ||
            CifSetState(C3D_ERS_TMAP_TEXOP,&Op)!=C3D_EC_OK ||
            CifSetState(C3D_ERS_SHADE_MODE,&Shade)!=C3D_EC_OK ||
            CifSetState(C3D_ERS_ALPHA_SRC,&Src)!=C3D_EC_OK ||
            CifSetState(C3D_ERS_ALPHA_DST,&Dst)!=C3D_EC_OK ||
            CifSetState(C3D_ERS_Z_CMP_FNC,&Cmp)!=C3D_EC_OK ||
            CifSetState(C3D_ERS_Z_MODE,&Mode)!=C3D_EC_OK ||
            CifSetState(C3D_ERS_PRIM_TYPE,&Prim)!=C3D_EC_OK ) return 0;

        C3D_VTCF Q[4]={0};
        Q[1].x=Q[2].x=(FLOAT)SizeX;
        Q[2].y=Q[3].y=(FLOAT)SizeY;
        for( INT i=0;i<4;i++ )
        {
                Q[i].z=FlipZ ? 0.f : CIF_Z_FAR;
                Q[i].w=1.f;
        }
        void* P[6]={Q,Q+1,Q+2,Q,Q+2,Q+3};
        if( CifRenderList(P,6)!=C3D_EC_OK ) return 0;
        if( GCifProfile.Active ) GCifProfile.DepthQuads++;
        return 1;
}

// The first scene often draws only the distant sky. Keep that scene in
// the top of the Z buffer and translate the next scene by an integer
// bias. This preserves depth differences without rescaling or rounding.
// Translate once in the frame-owned array. Subtracting 1024 from a
// finite float in [2048,65535] is exact. Undo the translated prefix on
// any unsafe draw before the ordinary pass begins. HUD depth zero stays
// in front. Each packet is consumed once.
static UBOOL CifSeparateDepth( FCifFrame& F, INT Boundary, INT Offset )
{
        if( Offset<=0 || Offset>=F.Used ) return 0;
        for( INT i=0;i<Offset;i++ )
                if( !(F.Vertices[i].z>=64640.f && F.Vertices[i].z<=65535.f) ) return 0;
        INT End=Offset;
        DWORD Cmp=0xffffffffUL;
        for( INT j=Boundary+1;j<F.Count && End<F.Used;j++ )
        {
                const FCifCommand& Cmd=F.Commands[j];
                if( Cmd.Kind==C3D_ERS_Z_CMP_FNC ) Cmp=Cmd.Value;
                if( Cmd.Kind>=0 ) continue;
                if( Cmd.Kind==-3 ) break;
                if( (Cmd.Kind!=-1 && Cmd.Kind!=-4) || Cmd.Value>(DWORD)(F.Used-End) ) goto rollback;
                if( Cmp!=C3D_EZCMP_LEQUAL && Cmp!=C3D_EZCMP_EQUAL ) goto rollback;
                const INT Limit=End+(INT)Cmd.Value;
                // An equality test at the old clear value could succeed
                // against untouched depth, so never translate that case.
                const FLOAT MaxZ=Cmp==C3D_EZCMP_EQUAL ? 65533.f : 65535.f;
                if( Cmd.Kind==-4 )
                {
                        if( Cmd.Value%4 ) goto rollback;
                        for( ;End<Limit;End+=4 )
                        {
                                C3D_VTCF* Q=F.Vertices+End;
                                FLOAT Z=Q->z;
                                if( Q[1].z!=Z || Q[2].z!=Z || Q[3].z!=Z ) goto rollback;
                                if( Z==0.f ) continue;
                                if( !(Z>=2048.f && Z<=MaxZ) ) goto rollback;
                                Q[0].z=Q[1].z=Q[2].z=Q[3].z=Z-1024.f;
                        }
                }
                else
                {
                        for( ;End<Limit;End++ )
                        {
                                FLOAT& Z=F.Vertices[End].z;
                                if( !(Z>=2048.f && Z<=MaxZ) ) goto rollback;
                                Z-=1024.f;
                        }
                }
        }
        return End>Offset;
rollback:
        for( INT k=Offset;k<End;k++ )
                if( F.Vertices[k].z!=0.f ) F.Vertices[k].z+=1024.f;
        return 0;
}

// The recorder invalidates state at each ClearZ. With a successful join
// the same CIF pass is still active. Compact only its initial scalar writes
// against the last values in that pass. Keep the primitive selection under
// SubmitFrame's control, including its native tile fallback.
static INT CifKeepState( FCifFrame& F, INT Boundary )
{
        DWORD Seen=0, Values[32];
        for( INT i=Boundary-1;i>=0;i-- )
        {
                INT K=F.Commands[i].Kind;
                if( K==-3 ) break;
                if( K<0 || K>=32 || K==C3D_ERS_PRIM_TYPE || (Seen&(1UL<<K)) ) continue;
                Seen|=1UL<<K;
                Values[K]=F.Commands[i].Value;
        }
        INT Limit=Boundary+1;
        while( Limit<F.Count && F.Commands[Limit].Kind>=0 ) Limit++;
        INT Write=Limit;
        for( INT j=Limit-1;j>Boundary;j-- )
        {
                FCifCommand& Cmd=F.Commands[j];
                if( Cmd.Kind<32 && (Seen&(1UL<<Cmd.Kind)) && Values[Cmd.Kind]==Cmd.Value ) continue;
                --Write;
                if( Write!=j ) F.Commands[Write]=Cmd;
        }
        return Write-Boundary-1;
}

// A final HUD-only segment cannot observe the preceding depth buffer
// when all tiles are at the near plane and compare LEQUAL. No equality
// passes, unknown comparisons, other draws or further resets are allowed.
static UBOOL CifNearTilesOnly( const FCifFrame& F, INT Boundary, INT Offset )
{
        DWORD Cmp=0xffffffffUL;
        INT Start=Offset;
        for( INT i=Boundary+1; i<F.Count; i++ )
        {
                const FCifCommand& Cmd=F.Commands[i];
                if( Cmd.Kind==C3D_ERS_Z_CMP_FNC ) Cmp=Cmd.Value;
                if( Cmd.Kind>=0 ) continue;
                if( Cmd.Kind!=-4 || Cmp!=C3D_EZCMP_LEQUAL ||
                    Cmd.Value%4 || Cmd.Value>(DWORD)(F.Used-Offset) ) return 0;
                INT End=Offset+(INT)Cmd.Value;
                for( ; Offset<End; Offset++ )
                        if( F.Vertices[Offset].z!=0.f ) return 0;
        }
        return Offset>Start && Offset==F.Used;
}

void UCIFRenderDevice::SubmitFrame()
{
        Recording=0;
        bFrameActive=bFrameDrawn=0;
        FCifFrame& F=*Pending;
        
        if( F.Failed || !BeginPass(1,F.ClearPixel,F.ColorReady) )
        {
                if( (LockBackFails++ % 128)==0 )
                        debugf(NAME_Error,TEXT("CIFDrv: frame setup failed at %i"),(INT)FrameCounter);
                return;
        }
        INT Offset=0;
        DWORD LastPrim=0xffffffffUL;
        DWORD ZMode=0xffffffffUL;
        UBOOL DepthDirty=0;
        UBOOL Native=UseQuadLists;
        UBOOL TryRanges=UseDepthRanges && !FlipZ && !UseDepthQuad;
        FCifVisibility Visibility;
        UBOOL Cull=UseVisibilityCulling && bHasZBuffer && !FlipZ && !UseDepthQuad;
        if( Cull ) Visibility.Start();
        // A final ClearZ with no more vertices has no consumer. The next
        // frame clears depth before drawing, and Unlock detaches the texture.
        for( INT i=0;i<F.Count && Offset<F.Used;i++ )
        {
                FCifCommand& Op=F.Commands[i];
                DWORD N=Op.Value;
                if( Cull )
                {
                        if( StatCifErrs || !bHasZBuffer ) Cull=0;
                        else if( Op.Kind>=0 ) Visibility.State(Op.Kind,N);
                        else if( Op.Kind==-3 ) Visibility.Reset();
                }
                if( Op.Kind>=0 )
                {
                        if( Op.Kind==C3D_ERS_Z_MODE ) ZMode=N;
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
                        // Only an explicitly read-only pass can leave the initial
                        // clear intact. Unknown state or a failed bind requires a reset.
                        if( !DepthDirty && !StatCifErrs && !UseDepthQuad )
                        {
                                if( GCifProfile.Active ) GCifProfile.CleanDepth++;
                                continue;
                        }
                        if( !FlipZ && !StatCifErrs && !UseDepthQuad && CifNearTilesOnly(F,i,Offset) )
                        {
                                if( GCifProfile.Active ) GCifProfile.HudDepth++;
                                continue;
                        }
                        if( TryRanges )
                        {
                                TryRanges=0;
                                if( !StatCifErrs && CifSeparateDepth(F,i,Offset) )
                                {
                                        INT Saved=Cull ? 0 : CifKeepState(F,i);
                                        i+=Saved;
                                        if( GCifProfile.Active )
                                        {
                                                GCifProfile.DepthRanges++;
                                                GCifProfile.KeptStates+=Saved;
                                        }
                                        continue;
                                }
                                if( GCifProfile.Active ) GCifProfile.RangeFallbacks++;
                        }
                        if( GCifProfile.Active ) GCifProfile.Pass=CP_Depth;
                        if( UseDepthQuad && TryDepthQuad() )
                        {
                                LastPrim=C3D_EPRIM_TRI;
                                continue;
                        }
                        bFrameActive=bFrameDrawn=0;
                        if( (FCifScope(CZ_End,CC_Reset), FCifApi::RenderEnd())!=C3D_EC_OK ){ StatCifErrs++; return; }
                        LastPrim=0xffffffffUL;
                        if( !BeginPass(0,0) ) return;
                        DepthDirty=0;
                        ZMode=0xffffffffUL;
                }
                else
                {
                        if( ZMode!=C3D_EZMODE_TESTON && ZMode!=C3D_EZMODE_OFF ) DepthDirty=1;
                        if( GCifProfile.Active ) GCifProfile.Pass=(ECifPass)Op.Source;
                        C3D_VTCF* V=F.Vertices+Offset;
                        if( Op.Kind==-4 )
                        {
                                FCifTicks Before=GCifProfile.Active ? GCifProfile.Cycles[CZ_Prim] : 0;
                                // The triangle fallback indexes the same four corners in
                                // the same order as the original fan, without copying them.
                                DWORD Prim=C3D_EPRIM_QUAD;
                                if( Native && LastPrim!=Prim )
                                {
                                        Native=CifSetState(C3D_ERS_PRIM_TYPE,&Prim)==C3D_EC_OK;
                                        LastPrim=Native ? Prim : 0xffffffffUL;
                                }
                                if( Native )
                                {
                                        for( DWORD q=0;q<N;q++ ) BatchPtrs[q]=V+q;
                                        if( CifRenderList(BatchPtrs,N)==C3D_EC_OK )
                                        {
                                                if( GCifProfile.Active ) GCifProfile.NativeTiles+=N/4;
                                        }
                                        else Native=0;
                                }
                                if( !Native )
                                {
                                        Prim=C3D_EPRIM_TRI;
                                        if( LastPrim!=Prim && CifSetState(C3D_ERS_PRIM_TYPE,&Prim)!=C3D_EC_OK )
                                        {
                                                bFrameDrawn=0;
                                                return;
                                        }
                                        LastPrim=Prim;
                                        DWORD Count=0;
                                        for( DWORD t=0;t<N;t+=4 )
                                        {
                                                BatchPtrs[Count++]=V+t; BatchPtrs[Count++]=V+t+1;
                                                BatchPtrs[Count++]=V+t+2; BatchPtrs[Count++]=V+t;
                                                BatchPtrs[Count++]=V+t+2; BatchPtrs[Count++]=V+t+3;
                                        }
                                        CifRenderList(BatchPtrs,Count);
                                }
                                // Count only driver submission time, including any failed
                                // native attempt. Do not add another timestamp read per list.
                                if( GCifProfile.Active && GCifProfile.Cycles[CZ_Prim]>=Before )
                                {
                                        GCifProfile.TilePrimTicks+=GCifProfile.Cycles[CZ_Prim]-Before;
                                        GCifProfile.TileLists++;
                                        GCifProfile.TileCount+=N/4;
                                }
                        }
                        else if( Op.Kind==-1 )
                        {
                                // Only combine adjacent triangle lists with the same primitive
                                // selection. Any other state, strip or depth boundary stops us.
                                while( LastPrim==C3D_EPRIM_TRI && i+2<F.Count &&
                                       F.Commands[i+1].Kind==C3D_ERS_PRIM_TYPE &&
                                       F.Commands[i+1].Value==LastPrim && F.Commands[i+2].Kind==-1 &&
                                       N+F.Commands[i+2].Value <= (DWORD)BatchMaxTris*3 )
                                {
                                        if( GCifProfile.Active )
                                        {
                                                GCifProfile.Merged++;
                                                if( GCifProfile.Pass!=F.Commands[i+2].Source ) GCifProfile.Pass=CP_Mixed;
                                        }
                                        N+=F.Commands[i+2].Value;
                                        i+=2;
                                }
                                DWORD Draw=N;
                                if( Cull && LastPrim==C3D_EPRIM_TRI && Visibility.Opaque() && !(N%3) )
                                        Draw=Visibility.Filter(V,N,BatchPtrs);
                                else
                                {
                                        for( DWORD j=0;j<N;j++ ) BatchPtrs[j]=V+j;
                                }
                                if( Draw ) CifRenderList(BatchPtrs,Draw);
                        }
                        else CifRenderStrip((C3D_VSTRIP)V,N);
                        Offset+=(INT)N;
                }
        }
        if( Cull && GCifProfile.Active )
        {
                GCifProfile.Tested+=Visibility.Tested;
                GCifProfile.Hidden+=Visibility.Hidden;
                GCifProfile.NoSamples+=Visibility.Empty;
        }
}
void UCIFRenderDevice::Lock( FPlane InFlashScale, FPlane InFlashFog, FPlane ScreenClear, DWORD RenderLockFlags, BYTE* HitData, INT* HitSize )
{
        guard(UCIFRenderDevice::Lock);
        if( GCifProfile.Frame(LogStatsInterval > 0 ? LogStatsInterval : 256) )
                CifReportCycles(FrameCounter);
        FCifScope Timer(CZ_Frame);
        FlashScale = InFlashScale;
        FlashFog   = InFlashFog;
        if( HitData && HitSize )
                *HitSize = 0;
        FrameCounter++;
#if CIFDRV_ENGINE == 2
        if( TracePending ) TraceTransition("lock");
#endif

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
        if( LogStats && (UseAdaptiveLighting || UseDetailTextures) && FrameCounter%StatInterval==0 )
                debugf(NAME_Log,TEXT("CIFDrv quality totals: refined=%i detail=%i"),StatRefined,StatDetail);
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
        // Give DirectDraw the recording interval to finish the fill. If
        // the request fails, BeginPass retries after recording as usual.
        Pending->ColorReady=EarlyColorClear && CIF_TIMED(CZ_Color, DDraw.ColorFill(Pending->ClearPixel,1));
        if( EarlyColorClear && GCifProfile.Active )
        {
                if( Pending->ColorReady ) GCifProfile.EarlyFills++;
                else GCifProfile.DeferredFills++;
        }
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
        FCifScope Timer(CZ_Frame);
        // The back buffer is not locked anymore (see Lock) - submit whatever
        // is still batched, then end the frame and flip directly.
        FlushBatch();
#if CIFDRV_ENGINE == 2
        if( TracePending ) TraceTransition("submit");
#endif
        if( Recording ) SubmitFrame();
#if CIFDRV_ENGINE == 2
        if( TracePending ) TraceTransition("submitted");
#endif
        if( bFrameActive )
        {
                // RenderBegin restores context state. Detach the last texture
                // before the cache can replace or evict it between frames.
                C3D_BOOL Off=0;
                C3D_HTX Empty=NULL;
                CifSetState(C3D_ERS_TMAP_EN,&Off);
                CifSetState(C3D_ERS_TMAP_SELECT,&Empty);
                if( CIF_TIMED(CZ_End, FCifApi::RenderEnd()) != C3D_EC_OK )
                {
                        StatCifErrs++;
                        bFrameDrawn = 0;
                }
                bFrameActive = 0;
        }
#if CIFDRV_ENGINE == 2
        if( TracePending ) TraceTransition("ended");
#endif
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
                if( CIF_TIMED(CZ_Flip, DDraw.Present( UseVSync ? 0 : 1 )) )
                {
                        if( ++Presented == 1 )
                                debugf( NAME_Log, TEXT("CIFDrv 2.3.21: first CIF RenderEnd and DirectDraw %s succeeded (frame %i)"), DDraw.UsesBlit() ? TEXT("Blt") : TEXT("Flip"), (INT)FrameCounter );
                }
                else if( ++FlipFailures <= 4 )
                        debugf( NAME_Error, TEXT("CIFDrv: DirectDraw %s failed (frame %i)"), DDraw.UsesBlit() ? TEXT("Blt") : TEXT("Flip"), (INT)FrameCounter );
        }
#if CIFDRV_ENGINE == 2
        if( TracePending )
        {
                TraceTransition("unlock");
                TracePending=0;
        }
#endif
        // Presentation can fail while the game is still in the background.
        // Consume the loss flag only after a successful LockBack next frame.
        bFrameDrawn = 0;
        unguard;
}

void UCIFRenderDevice::ClearZ( FSceneNode* Frame )
{
        guard(UCIFRenderDevice::ClearZ);
        FCifScope Timer(CZ_Frame);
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
        if( (FCifScope(CZ_End,CC_Reset), FCifApi::RenderEnd()) != C3D_EC_OK )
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
        FCifScope Timer(CZ_Frame);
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
        // VQ registration and filtering are independent of ordinary mipmaps.
        const UBOOL Smooth = Tex->bVQ ? UseVQBilinear : UseBilinear;
        if( PolyFlags & PF_NoSmooth )
                F = C3D_ETFILT_MINPNT_MAGPNT;
        else if( Tex->bMipMapped && (Tex->bVQ || UseMipmaps) )
                F = Smooth ? C3D_ETFILT_MIPLIN_MAG2BY2 : C3D_ETFILT_MIPLIN_MAGPNT;
        else
                F = Smooth ? C3D_ETFILT_MIN2BY2_MAG2BY2 : C3D_ETFILT_MINPNT_MAGPNT;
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
                const FCifCpxVert& B = In[i+1 == NIn ? 0 : i+1];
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

// Both the VQ encoder and the RGB fallback normalize P8 channels.
// Restore their ranges only when the texture uses vertex modulation.
static FORCEINLINE const FColor* CifPaletteMax( const FTextureInfo& Info, const FCifTexture* Tex, UBOOL ModulateVQ )
{
        return Info.Format==TEXF_P8 && (!Tex->bVQ || ModulateVQ) ? Info.MaxColor : NULL;
}

// Gamma affects the lightmap contribution only. Preserve fractional
// samples between table entries and avoid pow() in the draw loop.
static FORCEINLINE FLOAT CifCurve( const FLOAT* Table, FLOAT X )
{
        INT I=(INT)X;
        return I>=255 ? 255.f : Table[I]+(Table[I+1]-Table[I])*(X-I);
}

static FORCEINLINE void CifWorldLight( C3D_VTCF& V, FLOAT Weight, const FLOAT* Curve )
{
        if( Weight!=1.f )
        {
                V.r=255.f-(255.f-V.r)*Weight;
                V.g=255.f-(255.f-V.g)*Weight;
                V.b=255.f-(255.f-V.b)*Weight;
        }
        if( Curve )
        {
                V.r=CifCurve(Curve,V.r);
                V.g=CifCurve(Curve,V.g);
                V.b=CifCurve(Curve,V.b);
        }
}

// A convex screen-clipped ring has an interior mean. Average projected
// attributes, then recover perspective-correct map coordinates from S/T/W.
// Leave all boundary vertices intact so neighbours need no shared splits.
static INT CifRefineLight( const C3D_VTCF* Ring, INT N, C3D_VTCF* Out,
        const FCifLightmap& Map, FLOAT USize, FLOAT VSize, FLOAT DU, FLOAT DV,
        FLOAT LUMult, FLOAT LVMult, FLOAT Weight, const FLOAT* Curve,
        FLOAT R, FLOAT G, FLOAT B )
{
        FLOAT Area=0;
        C3D_VTCF C;
        appMemzero(&C,sizeof(C));
        for( INT i=0; i<N; ++i )
        {
                const C3D_VTCF& A=Ring[i];
                const C3D_VTCF& Next=Ring[i+1<N ? i+1 : 0];
                Area+=A.x*Next.y-A.y*Next.x;
                C.x+=A.x; C.y+=A.y; C.z+=A.z; C.w+=A.w;
                C.s+=A.s; C.t+=A.t; C.r+=A.r; C.g+=A.g; C.b+=A.b;
        }
        if( fabs(Area)<2048.f || C.w<=0.f ) return 0;
        const FLOAT Inv=1.f/N;
        const FLOAT U=(C.s/C.w*USize+DU)*LUMult;
        const FLOAT V=(C.t/C.w*VSize+DV)*LVMult;
        FLOAT AvgR=C.r*Inv,AvgG=C.g*Inv,AvgB=C.b*Inv;
        CifSampleLightmap(Map,U,V,&C);
        CifWorldLight(C,Weight,Curve);
        C.r*=R; C.g*=G; C.b*=B;
        if( fabs(C.r-AvgR)<16 && fabs(C.g-AvgG)<16 && fabs(C.b-AvgB)<16 )
                return 0;
        C.x*=Inv; C.y*=Inv; C.z*=Inv; C.w*=Inv;
        C.s*=Inv; C.t*=Inv; C.a=255.f;
        // Expand in place when the ring did not need clipping.
        memmove(Out+1,Ring,N*sizeof(*Ring));
        Out[0]=C; Out[N+1]=Out[1];
        return N+2;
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
        FCifScope Timer(CZ_World);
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

        const FColor* Norm = CifPaletteMax( *Surface.Texture, Tex, VQModulate );
        const UBOOL Blended = Surface.PolyFlags & (PF_Translucent|PF_Modulated|PF_Highlighted);
        FTextureInfo* Fog = SupportsFogMaps ? Surface.FogMap : NULL;
        FTextureInfo* LM = (UseLightmaps && !(Surface.PolyFlags & PF_Unlit)
                && (!Tex->bVQ || VQModulate)) ? Surface.LightMap : NULL;
        const FLOAT* Curve = WorldGamma!=100 && !Blended ? LightCurve : NULL;
        FTextureInfo* Detail = UseDetailTextures && !Blended && bHasZBuffer &&
                !(Surface.PolyFlags & (PF_Unlit|PF_Masked|PF_Selected)) &&
                (!Tex->bVQ || VQModulate) ? Surface.DetailTexture : NULL;
        if( Detail && (!Detail->UScale || !Detail->VScale || !Detail->USize || !Detail->VSize) )
                Detail=NULL;
        FCifTexture* DetailTex=NULL;
        FCifLightmap FogMap;
        FLOAT FogUPan=0, FogVPan=0;
        if( Fog && (!Fog->USize || !Fog->VSize || !Fog->UScale || !Fog->VScale
                || !CifPrepareLightmap(Fog,FogMap) || FogMap.Indexed) )
                Fog=NULL;
        if( Fog )
        {
                FogUPan = Fog->Pan.X - 0.5f * Fog->UScale;
                FogVPan = Fog->Pan.Y - 0.5f * Fog->VScale;
        }
        // Shared engine points have identical lighting and texture coordinates
        // only within one facet. Never cache a generated near-plane intersection.
        const void* Keys[32];
        static C3D_VTCF Shared[32];
        static FLOAT SharedU[32], SharedV[32];
        const UBOOL Multi = Facet.Polys && Facet.Polys->Next;
        if( Multi ) appMemzero(Keys,sizeof(Keys));
        // Keep all base polygons ahead of the fog overlay for correct blending.
        for( INT Pass=0; Pass<(Fog?2:1); Pass++ )
        {
                FCifScope PassTimer(Pass ? CZ_Fog : CZ_World);
                INT FogOffset=0;
                UBOOL FogStarted=0;
                FCifLightmap Map;
                if( Pass )
                {
                        LM=Fog;
                        Map=FogMap;
                }
                else if( LM && (!LM->USize || !LM->VSize || !LM->UScale || !LM->VScale
                        || !CifPrepareLightmap(LM,Map)) )
                        LM=NULL;
                // Only opaque, lightmapped P8 surfaces need the second factor of
                // two. Blends use the source colour itself as a blend factor.
                const UBOOL DoubleLight = !Pass && Norm && !Blended && LM && LM->Format==TEXF_RGBA7;
                const FLOAT Unit = DoubleLight ? 2.f/255.f : 1.f/255.f;
                const FLOAT ScaleR = Norm ? (Norm->R ? Norm->R : 255)*Unit : 1.f;
                const FLOAT ScaleG = Norm ? (Norm->G ? Norm->G : 255)*Unit : 1.f;
                const FLOAT ScaleB = Norm ? (Norm->B ? Norm->B : 255)*Unit : 1.f;
                if( !Pass && WorldLightFloor==100 ) LM=NULL;
                const FLOAT LightWeight = (100 - WorldLightFloor) * 0.01f;
                FLOAT LUPan=0, LVPan=0, LUMult=0, LVMult=0;
                if( LM )
                {
                        // GL lightmap path passes PanBias=-0.5 (half-texel offset).
                        LUPan  = Pass ? FogUPan : LM->Pan.X - 0.5f * LM->UScale;
                        LVPan  = Pass ? FogVPan : LM->Pan.Y - 0.5f * LM->VScale;
                        LUMult = 1.0f / (LM->UScale * LM->USize);
                        LVMult = 1.0f / (LM->VScale * LM->VSize);
                }

                for( FSavedPoly* Poly=Facet.Polys; Poly; Poly=Poly->Next )
                {
                        if( Poly->NumPts < 3 || Poly->NumPts > CIF_MAX_POLY )
                                continue;
                        if(!Pass) StatPolys++;

                        FCifCpxVert Src[CIF_MAX_POLY];
                        const FCifCpxVert* Clipped = Src;
                        INT i, N = Poly->NumPts, NV = 0;
                        const INT Start = FogOffset;
                        FCifFogVertex* Save = NULL;
                        if( Fog && FogOffset+N <= CIF_FOG_VERTS )
                        {
                                FogOffset += N;
                                if( Pass && FogReusable[Start] )
                                {
                                        for( i=0; i<N; i++ )
                                        {
                                                const FCifFogVertex& F = FogVertices[Start+i];
                                                C3D_VTCF* V = &Verts[i];
                                                V->x = F.P.X; V->y = F.P.Y; V->z = F.P.Z; V->w = F.P.W;
                                                V->s = F.S; V->t = F.T;
                                                CifSampleLightmap( Map, F.U*LUMult, F.V*LVMult, V, 1 );
                                        }
                                        NV = N;
                                }
                                else if( !Pass )
                                {
                                        Save = FogVertices + Start;
                                        FogReusable[Start] = 0;
                                }
                        }
                        if( !NV )
                        {
                                // Only materialise the source ring for near-plane clipping.
                                for( i=0; i<N; i++ )
                                        if( !(Poly->Pts[i]->Point.Z >= CIF_NEAR_CLIP) ) break;
                                const UBOOL NeedsClip = i<N;
                                if( NeedsClip )
                                {
                                        Save = NULL;
                                        for( i=0; i<N; i++ )
                                        {
                                                const FVector& W = Poly->Pts[i]->Point;
                                                Src[i].View = W;
                                                const FLOAT U = (Facet.MapCoords.XAxis | W) - UDot;
                                                const FLOAT VCoord = (Facet.MapCoords.YAxis | W) - VDot;
                                                Src[i].U = U - UPan; Src[i].V = VCoord - VPan;
                                                Src[i].LU = LM ? U - LUPan : 0.f;
                                                Src[i].LV = LM ? VCoord - LVPan : 0.f;
                                        }
                                        N = CifClipNearCpx( Src, N, NearScratch );
                                        if( N < 3 )
                                                continue;
                                        Clipped = NearScratch;
                                }
                                const UBOOL Share = Multi && !Pass && !NeedsClip;
                                for( i=0; i<N && NV<CIF_MAX_VERTS-2; i++ )
                                {
                                        C3D_VTCF* V = &Verts[NV++];
                                        DWORD Slot=0;
                                        if( Share )
                                        {
                                                DWORD Key=(DWORD)Poly->Pts[i];
                                                Slot=((Key >> 2) + (Key >> 7)) & 31;
                                                if( Keys[Slot]==Poly->Pts[i] )
                                                {
                                                        *V=Shared[Slot];
                                                        if( Save )
                                                        {
                                                                Save[i].P.X=V->x; Save[i].P.Y=V->y;
                                                                Save[i].P.Z=V->z; Save[i].P.W=V->w;
                                                                Save[i].S=V->s; Save[i].T=V->t;
                                                                Save[i].U=SharedU[Slot]; Save[i].V=SharedV[Slot];
                                                        }
                                                        if( GCifProfile.Active ) GCifProfile.SharedPoints++;
                                                        continue;
                                                }
                                        }
                                        const FVector& W = NeedsClip ? Clipped[i].View : Poly->Pts[i]->Point;
                                        FLOAT U, T, LU=0.f, LV=0.f;
                                        if( NeedsClip )
                                        {
                                                U=Clipped[i].U; T=Clipped[i].V;
                                                LU=Clipped[i].LU; LV=Clipped[i].LV;
                                        }
                                        else
                                        {
                                                const FLOAT MapU = (Facet.MapCoords.XAxis | W) - UDot;
                                                const FLOAT MapV = (Facet.MapCoords.YAxis | W) - VDot;
                                                U=MapU-UPan; T=MapV-VPan;
                                                if( LM ){ LU=MapU-LUPan; LV=MapV-LVPan; }
                                                if( Save )
                                                {
                                                        Save[i].U=MapU-FogUPan; Save[i].V=MapV-FogVPan;
                                                }
                                        }
                                        FCifProj P = CifProjectVert( Frame, W, FlipZ, FlipY );
                                        V->x = P.X;  V->y = P.Y;  V->z = P.Z;  V->w = P.W;
                                        V->s = U * UMult * P.W;
                                        V->t = T * VMult * P.W;
                                        if( Save )
                                        {
                                                Save[i].P = P;
                                                Save[i].S = V->s;
                                                Save[i].T = V->t;
                                        }
                                        if( LM )
                                        {
                                                CifSampleLightmap( Map, LU * LUMult, LV * LVMult, V, Pass );
                                                if( !Pass && (WorldLightFloor || Curve) )
                                                        CifWorldLight(*V,LightWeight,Curve);
                                        }
                                        else
                                                V->r = V->g = V->b = 255.f;
                                        if( !Pass )
                                        {
                                                if( Norm )
                                                {
                                                        V->r *= ScaleR;
                                                        V->g *= ScaleG;
                                                        V->b *= ScaleB;
                                                }
                                                V->a = (Surface.PolyFlags & PF_Translucent) ? 128.0f : 255.0f;
                                                // An oversized ring can miss the fog buffer before a
                                                // smaller one fits. Never cache incomplete fog coordinates.
                                                if( Share && (!Fog || Save) )
                                                {
                                                        Keys[Slot]=Poly->Pts[i];
                                                        Shared[Slot]=*V;
                                                        if( Save ){ SharedU[Slot]=Save[i].U; SharedV[Slot]=Save[i].V; }
                                                }
                                        }
                                }
                                if( Save ) FogReusable[Start] = 1;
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
                        const C3D_VTCF* ScreenClipped;
                        INT NC = CifClipScreenRect( Verts, NV, ScreenClipped,
                                        (FLOAT) Frame->XB, (FLOAT) Frame->YB,
                                        (FLOAT)( Frame->XB + Frame->X ),
                                        (FLOAT)( Frame->YB + Frame->Y ) );
                        if( NC < 3 ) continue;
                        if( Pass )
                        {
                                // ONE, INVSRCALPHA with depth writes disabled is a
                                // no-op only when every visible RGBA component is zero.
                                for( i=0; i<NC; i++ )
                                {
                                        const C3D_VTCF& F=ScreenClipped[i];
                                        if( F.a!=0.f || F.r!=0.f || F.g!=0.f || F.b!=0.f ) break;
                                }
                                if( i==NC )
                                {
                                        if( GCifProfile.Active ) GCifProfile.EmptyFog++;
                                        continue;
                                }
                                if( !FogStarted )
                                {
                                        FogStarted=1;
                                        SetTMapEnable(0,NULL);
                                        SetTexOp(C3D_ETEXOP_NONE);
                                        SetTMapLight(C3D_ETL_NONE);
                                        SetBlend(C3D_EASRC_ONE,C3D_EADST_INVSRCALPHA);
                                        SetZMode((Surface.PolyFlags & PF_Masked) ? C3D_EZCMP_EQUAL : C3D_EZCMP_LEQUAL,C3D_EZMODE_TESTON);
                                        StatFogMaps++;
                                }
                        }
                        if( UseAdaptiveLighting && !Pass && LM && !Blended &&
                            !(Surface.PolyFlags & (PF_Selected|PF_Masked)) && NC+2<=CIF_CLIP_MAX )
                        {
                                INT Refined=CifRefineLight(ScreenClipped,NC,Verts,Map,
                                        1.f/UMult,1.f/VMult,UPan-LUPan,VPan-LVPan,
                                        LUMult,LVMult,LightWeight,Curve,ScaleR,ScaleG,ScaleB);
                                if( Refined )
                                {
                                        ScreenClipped=Verts; NC=Refined;
                                        StatRefined++;
                                }
                        }
                        // CIF modulation is limited to 255. Split only visible
                        // overbright polygons into two equal contributions, preserving
                        // smooth interpolation, masking and the original depth test.
                        UBOOL Repeat = 0;
                        if( DoubleLight )
                        {
                                for( i=0; i<NC; i++ )
                                {
                                        const C3D_VTCF& P = ScreenClipped[i];
                                        if( P.r>255.f || P.g>255.f || P.b>255.f )
                                        {
                                                Repeat=1;
                                                break;
                                        }
                                }
                                if( Repeat )
                                {
                                        if( ScreenClipped!=Verts )
                                                appMemcpy(Verts,ScreenClipped,NC*sizeof(*Verts));
                                        for( i=0; i<NC; i++ )
                                        {
                                                Verts[i].r *= 0.5f;
                                                Verts[i].g *= 0.5f;
                                                Verts[i].b *= 0.5f;
                                        }
                                        ScreenClipped=Verts;
                                }
                        }
                        SubmitTriangles( C3D_EPRIM_TRI, NC, ScreenClipped );
                        if( Repeat )
                        {
                                SetBlend(C3D_EASRC_ONE,C3D_EADST_ONE);
                                SubmitTriangles( C3D_EPRIM_TRI, NC, ScreenClipped );
                                SetBlend(C3D_EASRC_ONE,C3D_EADST_ZERO);
                        }

                        // The same projected fan and depth values cover the base.
                        // DSTCLR + INVSRCALPHA gives dst*(1+fade*(detail-0.5)).
                        // Fade to the identity before dropping distant polygons.
                        if( !Pass && Detail )
                        {
                                for( i=0; i<NC; ++i )
                                        if( ScreenClipped[i].w>1.f/380.f ) break;
                                if( i==NC ) continue;
                                if( !DetailTex )
                                {
                                        DetailTex=AcquireTexture(Detail,0);
                                        if( !DetailTex || (DetailTex->bVQ && !VQModulate) )
                                        {
                                                Detail=NULL;
                                                continue;
                                        }
                                }
                                const FColor* D=CifPaletteMax(*Detail,DetailTex,VQModulate);
                                const FLOAT SU=1.f/(Detail->UScale*Detail->USize);
                                const FLOAT SV=1.f/(Detail->VScale*Detail->VSize);
                                C3D_VTCF Layer[CIF_CLIP_MAX];
                                for( i=0; i<NC; ++i )
                                {
                                        const C3D_VTCF& A=ScreenClipped[i];
                                        C3D_VTCF& V=Layer[i];
                                        V=A;
                                        V.s=(A.s/UMult+(UPan-Detail->Pan.X)*A.w)*SU;
                                        V.t=(A.t/VMult+(VPan-Detail->Pan.Y)*A.w)*SV;
                                        FLOAT Fade=A.w>1.f/380.f ? Min(1.f,(380.f-1.f/A.w)/284.f) : 0.f;
                                        V.r=Fade*(D && D->R ? D->R : 255.f);
                                        V.g=Fade*(D && D->G ? D->G : 255.f);
                                        V.b=Fade*(D && D->B ? D->B : 255.f);
                                        V.a=Fade*127.5f;
                                }
                                SetupFilter(DetailTex,0);
                                SetZMode(C3D_EZCMP_EQUAL,C3D_EZMODE_TESTON);
                                SetBlend(C3D_EASRC_DSTCLR,C3D_EADST_INVSRCALPHA);
                                SubmitTriangles(C3D_EPRIM_TRI,NC,Layer);
                                StatDetail++;
                                SetPolyBlend(Tex,Surface.PolyFlags);
                                SetupFilter(Tex,Surface.PolyFlags);
                        }

                        // UnrealEd selection highlight (OpenGLDrv parity).
                        if( !Pass && (Surface.PolyFlags & PF_Selected) && GIsEditor )
                        {
                                SetTMapEnable( 0, NULL );
                                SetTMapLight( C3D_ETL_NONE );
                                SetBlend( C3D_EASRC_ONE, C3D_EADST_INVSRCALPHA );
                                SetZMode( C3D_EZCMP_LEQUAL, C3D_EZMODE_TESTON );  // 2.2.3: pass on equal z like Epic's overlay passes
                                // Reuse the already clipped screen ring. The first
                                // submission has copied the base vertices.
                                C3D_VTCF HL[CIF_CLIP_MAX];
                                for( i=0; i<NC; i++ )
                                {
                                        const C3D_VTCF& B=ScreenClipped[i];
                                        HL[i].x=B.x; HL[i].y=B.y; HL[i].z=B.z; HL[i].w=B.w;
                                        HL[i].s=0; HL[i].t=0;
                                        HL[i].r=0; HL[i].g=0; HL[i].b=128; HL[i].a=128;
                                }
                                SubmitTriangles( C3D_EPRIM_TRI, NC, HL );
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
        FCifScope Timer(CZ_Actors);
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

        const FColor* Norm = CifPaletteMax( Info, Tex, VQModulate );
        const FLOAT MaxR = Norm && Norm->R ? Norm->R : 255.f;
        const FLOAT MaxG = Norm && Norm->G ? Norm->G : 255.f;
        const FLOAT MaxB = Norm && Norm->B ? Norm->B : 255.f;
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
                V->s = P->U * UMult * Pr.W;
                V->t = P->V * VMult * Pr.W;
                V->r = Clamp( P->Light.X, 0.f, 1.f ) * MaxR;
                V->g = Clamp( P->Light.Y, 0.f, 1.f ) * MaxG;
                V->b = Clamp( P->Light.Z, 0.f, 1.f ) * MaxB;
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
                const C3D_VTCF* ScreenClipped;
                INT NC = CifClipScreenRect( Verts, NV, ScreenClipped,
                                (FLOAT) Frame->XB, (FLOAT) Frame->YB,
                                (FLOAT)( Frame->XB + Frame->X ),
                                (FLOAT)( Frame->YB + Frame->Y ) );
                if( NC < 3 ) return; // The fog pass clips the identical ring.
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
                FCifScope FogPass(CZ_Fog);
                SetTMapEnable( 0, NULL );
                SetTMapLight( C3D_ETL_NONE );
                SetBlend( C3D_EASRC_ONE, C3D_EADST_INVSRCALPHA );
                // Only the surviving masked fragments wrote depth in the base pass.
                SetTexOp( C3D_ETEXOP_NONE );
                SetZMode( (PolyFlags & PF_Masked) ? C3D_EZCMP_EQUAL : C3D_EZCMP_LEQUAL,
                          C3D_EZMODE_TESTON );
                INT NF = 0;
                for( i=0; i<NumPts && NF<CIF_MAX_VERTS; i++ )
                {
                        FTransTexture* P = Pts[i];
                        if( P->Point.Z < CIF_NEAR_CLIP )
                                continue;
                        // The base pass used the same near-clipped ring. Screen
                        // clipping writes separate scratch and leaves Verts intact.
                        C3D_VTCF* V = &Verts[NF++];
                        V->s = 0;  V->t = 0;
                        V->r = Clamp( P->Fog.X, 0.f, 1.f ) * 255.0f;
                        V->g = Clamp( P->Fog.Y, 0.f, 1.f ) * 255.0f;
                        V->b = Clamp( P->Fog.Z, 0.f, 1.f ) * 255.0f;
                        V->a = Clamp( P->Fog.W, 0.f, 1.f ) * 255.0f;
                }
                if( NF >= 3 )
                {
                        const C3D_VTCF* ScreenClipped;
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
        FCifScope Timer(CZ_Tiles);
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
        FLOAT CU=U, CV=V, CUL=UL, CVL=VL;
        if( CX0!=X || X+XL>FXMax )
        {
                FLOAT USpan=UL/XL;
                CU+=(CX0-X)*USpan;
                CUL=(CX1-CX0)*USpan;
        }
        if( CY0!=Y || Y+YL>FYMax )
        {
                FLOAT VSpan=VL/YL;
                CV+=(CY0-Y)*VSpan;
                CVL=(CY1-CY0)*VSpan;
        }

        FCifTexture* Tex = AcquireTexture( &Info, (PolyFlags & PF_Masked) ? 1 : 0 );
        if( !Tex )
                return;
        // Adjacent glyphs share a pinned texture, flags and coordinate
        // scale. Any intervening state or geometry ends the tile run.
        FLOAT UMult,VMult;
        if( Recording && !BatchNumTris && Pending->Count && !Pending->Failed &&
            Pending->Commands[Pending->Count-1].Kind==-4 &&
            State.TMapHandle==Tex->hTX && Pending->TileFlags==PolyFlags &&
            Pending->TileUScale==Info.UScale && Pending->TileVScale==Info.VScale &&
            Pending->TileWidth==Info.USize && Pending->TileHeight==Info.VSize )
        {
                UMult=Pending->TileUMult;
                VMult=Pending->TileVMult;
                if( GCifProfile.Active ) GCifProfile.TileReuse++;
        }
        else
        {
                SetPolyBlend( Tex, PolyFlags );
                SetupFilter( Tex, PolyFlags );
                SetTMapLight( ( Tex->bVQ && !VQModulate ) ? C3D_ETL_NONE : C3D_ETL_MODULATE );
                UMult=1.f/(Info.UScale*Info.USize);
                VMult=1.f/(Info.VScale*Info.VSize);
                if( Recording )
                {
                        Pending->TileFlags=PolyFlags;
                        Pending->TileUScale=Info.UScale; Pending->TileVScale=Info.VScale;
                        Pending->TileWidth=Info.USize; Pending->TileHeight=Info.VSize;
                        Pending->TileUMult=UMult; Pending->TileVMult=VMult;
                }
        }
        FLOAT W = Z==1.f ? 1.f : 1.f/Z;
        FLOAT ZC = CifZmap( W, FlipZ );
        FLOAT Ox = (FLOAT) Frame->XB;
        FLOAT Oy = (FLOAT) Frame->YB;

        C3D_VTCF Q[4];
        const FColor* Norm = CifPaletteMax( Info, Tex, VQModulate );
        const FLOAT R=Clamp(Color.X,0.f,1.f)*(Norm && Norm->R ? Norm->R : 255.f);
        const FLOAT G=Clamp(Color.Y,0.f,1.f)*(Norm && Norm->G ? Norm->G : 255.f);
        const FLOAT B=Clamp(Color.Z,0.f,1.f)*(Norm && Norm->B ? Norm->B : 255.f);
        Q[0].x=Q[3].x=CX0+Ox; Q[1].x=Q[2].x=CX1+Ox;
        Q[0].y=Q[1].y=CY0+Oy; Q[2].y=Q[3].y=CY1+Oy;
        Q[0].s=Q[3].s=CU*UMult*W; Q[1].s=Q[2].s=(CU+CUL)*UMult*W;
        Q[0].t=Q[1].t=CV*VMult*W; Q[2].t=Q[3].t=(CV+CVL)*VMult*W;
        for( INT i=0; i<4; i++ )
        {
                Q[i].z=ZC; Q[i].w=W;
                Q[i].r=R; Q[i].g=G; Q[i].b=B; Q[i].a=255.f;
        }
        if( Recording && BatchPtrs && BatchMaxTris>=2 )
        {
                FlushBatch();
                SubmitSerial++;
                QueueCommand(-4,4,Q);
        }
        else SubmitTriangles( C3D_EPRIM_QUAD, 4, Q );
        unguard;
}

/*---------------------------------------------------------------------------------------
        2D/3D lines and points (console, editor overlays).
---------------------------------------------------------------------------------------*/
void UCIFRenderDevice::Draw2DLine( FSceneNode* Frame, FPlane Color, DWORD LineFlags, FVector P1, FVector P2 )
{
        guard(UCIFRenderDevice::Draw2DLine);
        FCifScope Timer(CZ_Tiles);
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

// UT and Deus Ex store the actor's RendMap at different offsets. Inherit
// the host engine's projection code, which calls our virtual Draw2DLine.
#if !defined(CIFDRV_ENGINE_UT)
void UCIFRenderDevice::Draw3DLine( FSceneNode* Frame, FPlane Color, DWORD LineFlags, FVector P1, FVector P2 )
{
        guard(UCIFRenderDevice::Draw3DLine);
        FCifScope Timer(CZ_Tiles);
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

#endif

void UCIFRenderDevice::Draw2DPoint( FSceneNode* Frame, FPlane Color, DWORD LineFlags, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT Z )
{
        guard(UCIFRenderDevice::Draw2DPoint);
        FCifScope Timer(CZ_Tiles);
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
// 225f inherits the old level-wide Precache callback from URenderDevice.
#if !defined(CIFDRV_ENGINE_225)
void UCIFRenderDevice::PrecacheTexture( FTextureInfo& Info, DWORD PolyFlags )
{
        guard(UCIFRenderDevice::PrecacheTexture);
        FCifScope Timer(CZ_Lookup);
#if CIFDRV_ENGINE == 2
        if( GCifLogEnabled )
        {
                TracePending=1;
                ++TraceRequests;
                if( TraceRequests==1 || !(TraceRequests&1023) ) TraceTransition("precache");
        }
        if( UsePrecache && bHardwareReady && !GIsEditor )
                TexCache.Precache( &Info, (PolyFlags & PF_Masked) ? 1 : 0 );
#else
        AcquireTexture( &Info, (PolyFlags & PF_Masked) ? 1 : 0 );
#endif
        unguard;
}
#endif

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
