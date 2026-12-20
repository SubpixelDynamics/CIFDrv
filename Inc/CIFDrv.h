#ifndef _CIF_DRV_H_
#define _CIF_DRV_H_

/*===============================================================================
        CIFDrv.h - UCIFRenderDevice

        An URenderDevice implementation for Unreal Engine 1 that renders through
        the ATI 3D CIF API (ati3dcif.dll) on ATI 3D Rage / Rage Pro hardware.

        2.2.5 - the geometry-clipping round (CIFPROBE 2.6.1 GFX5 evidence):
        every projected polygon is clipped to its scene-frame rectangle in
        SCREEN space before it reaches CIF (the ATI3DCIF.H "Current
        Restrictions" demand software pre-clip to X -2048..+2047, Y
        -4096..+4095; CIF has no hardware clipping at all).  2.2.4 clipped
        view-space Z only, so near-camera geometry projected far outside the
        documented range and the Rage Pro setup engine rasterized undefined
        garbage - the in-game "flashing bunch of colors".  See the 2.2.5
        block in CifRender.cpp for the full trail.

        The class is written against the ORIGINAL retail UE1 headers (from
        _origSource: UnrealGoldPubSrc / ut432pubsrc, available under SDK\).  The
        Unreal 226 Gold and Unreal Tournament renderer ABIs differ slightly, so
        every difference is selected by the build-time define CIFDRV_ENGINE:

                CIFDRV_ENGINE=1   Unreal 226 Gold   (DECLARE_CLASS 3-arg, Flush() )
                CIFDRV_ENGINE=2   Unreal Tournament (DECLARE_CLASS 4-arg, Flush(UBOOL) )

        The include strategy follows Epic's own OpenGLDrv: windows.h + Engine.h
        (the Core+Engine umbrella) + UnRender.h.
===============================================================================*/

// Engine selection (also set per configuration in the project / build script).
#ifndef CIFDRV_ENGINE
#define CIFDRV_ENGINE 2
#endif

#if !defined(CIFDRV_ENGINE_UREAL226) && !defined(CIFDRV_ENGINE_UT)
        #if CIFDRV_ENGINE == 1
                #define CIFDRV_ENGINE_UREAL226 1
        #elif CIFDRV_ENGINE == 2
                #define CIFDRV_ENGINE_UT 1
        #else
                #error CIFDRV_ENGINE must be 1 (Unreal 226) or 2 (Unreal Tournament)
        #endif
#endif

// --- Windows + Unreal Engine 1 SDK (available under SDK\, see README.md) ---
#include <windows.h>
#include "Engine.h"
#include "UnRender.h"

// --- CIF driver parts ---
#include "CifApi.h"
#include "CifDDraw.h"
#include "CifTextureCache.h"

// Vertex scratch sizes (per primitive submission).
#define CIF_MAX_VERTS    3072
#define CIF_MAX_POLY     128    // max vertices accepted per complex surface poly
#define CIF_CLIP_MAX     (CIF_MAX_POLY + 8) // screen-clip output bound

// Native 16-bit depth. Knight/common/xform.cpp uses the same reciprocal
// curve. DirectDraw clears to the far value for the chosen comparison.
#define CIF_W_NEAR       1.0f
#define CIF_W_FAR        32767.0f
#define CIF_DEPTH_A      (CIF_W_FAR / (CIF_W_FAR - CIF_W_NEAR))
#define CIF_Z_SCALE      65535.0f   // native 16-bit z scale (SDK manual)
#define CIF_Z_FAR        65535.0f   // far-plane z = the 0xFFFF clear value
#define CIF_NEAR_CLIP    1.0f   // view-space near plane (matches Epic's wNear)

struct FCifFrame;
class UCIFRenderDevice : public URenderDevice
{
#if defined(CIFDRV_ENGINE_UT)
        DECLARE_CLASS(UCIFRenderDevice,URenderDevice,CLASS_Config,CIFDrv)
#else
        DECLARE_CLASS(UCIFRenderDevice,URenderDevice,CLASS_Config)
#endif

public:
        // --- Configuration ([CIFDrv.CIFRenderDevice] in the game .ini) ---
        BITFIELD UseBilinear;         // 1 = bilinear mag (~2x fill cost); default 0
        BITFIELD UseMipmaps;          // register engine mip chains (default 1)
        BITFIELD UsePrecache;         // precache textures on Flush (default 1)
        BITFIELD UseVSync;            // vblank-synced flip (default 1)
        BITFIELD UseDither;           // CIF dithering (default 1)
        BITFIELD UseLightmaps;        // per-vertex lightmap sampling (default 1)
        // 2.3.4 VQ experiment switches - the black-world decision matrix.
        BITFIELD NoVQ;                // 1 = never use .VQT textures; every
                                      // texture goes through the machine-proven
                                      // RGB1555 path (default 0).  THE decisive
                                      // test: if the world renders with NoVQ=1,
                                      // the VQ sampling path is the problem.
        BITFIELD VQMips;              // 1 = register VQ textures with their
                                      // full mip chain (the 2.3.3 experiment);
                                      // default 0 = SINGLE-LEVEL VQ, the only
                                      // VQ usage ATI ever shipped (Rproex4
                                      // sample + Mandrill.vqt + Knight data
                                      // files are all single-level, bMipMap
                                      // FALSE)
        BITFIELD VQTile;              // 2.3.12 default 0: linear index maps with
                                      // eTexTiling=DEFAULT - the Rproex4 vqlib.cpp
                                      // shape (the SDK sample that renders
                                      // Mandrill.vqt on this machine).
                                      // 1 = the Knight demo's ADDRESS-TILED
                                      // recipe (kept as an experiment)
        BITFIELD VQModulate;          // enable vertex colour modulation for VQ
        INT      WorldLightFloor;     // percent of unlit texture retained on lit world surfaces
        BITFIELD FlipZ;               // debug: invert depth range (default 0)
        BITFIELD FlipY;               // debug: flip screen Y (default 0)
        INT      MaxTextureCacheMB;   // local-VRAM texture arena MB (default 2;
                                      // 0 = grow until DirectDraw refuses)
        BITFIELD LogStats;            // 1 = one per-frame stats line in Unreal.log
                                      // every LogStatsInterval frames (default 1)
        INT      LogStatsInterval;    // frames between stats lines (default 64)
        BITFIELD LogSpam;             // 1 = the per-texture NAME_Log request and
                                      // staging lines return (default 0 - the
                                      // frame stats line carries the counts)
        BITFIELD VQPlace;             // 2.3.12 default 1 = the Rproex4 vqlib.cpp
                                      // placement: per-level DDSCAPS_VIDEOMEMORY|
                                      // DDSCAPS_TEXTURE 8bpp surfaces.
                                      // 0 = the OFFSCREENPLAIN arena (the
                                      // 2.3.5-2.3.11 placement)
        BITFIELD MaskTexop;           // 2.3.13 default 1 = masked textures
                                      // draw with the SDK texel operations
                                      // (ALPHA_MASK on 1555, CHROMAKEY on
                                      // VQ).  0 = C3D_ETEXOP_NONE for
                                      // everything: the ZERO-REBUILD machine
                                      // A/B for the texop paths the 2.2.5
                                      // round admits were never probe-test-
                                      // able (black menu, visible unmasked
                                      // logo/cursor, points at the mask path)

        // --- Constructor (destructor is generated by DECLARE_CLASS) ---
        UCIFRenderDevice();

        // --- UObject interface: native config property registration ---
        // UE1 does NOT auto-export native class members.  Without this (the
        // exact pattern of Epic's own und3d.cpp StaticConstructor) the engine
        // cannot see or bind ANY [CIFDrv.CIFRenderDevice] ini setting and the
        // constructor defaults were silently always used.
        void StaticConstructor()
        {
                guard(UCIFRenderDevice::StaticConstructor);
                new(GetClass(),TEXT("UseBilinear"),       RF_Public)UBoolProperty( CPP_PROPERTY(UseBilinear       ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("UseMipmaps"),        RF_Public)UBoolProperty( CPP_PROPERTY(UseMipmaps        ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("UsePrecache"),       RF_Public)UBoolProperty( CPP_PROPERTY(UsePrecache       ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("UseVSync"),          RF_Public)UBoolProperty( CPP_PROPERTY(UseVSync          ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("UseDither"),         RF_Public)UBoolProperty( CPP_PROPERTY(UseDither         ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("UseLightmaps"),      RF_Public)UBoolProperty( CPP_PROPERTY(UseLightmaps      ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("NoVQ"),              RF_Public)UBoolProperty( CPP_PROPERTY(NoVQ              ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("VQMips"),            RF_Public)UBoolProperty( CPP_PROPERTY(VQMips            ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("VQTile"),            RF_Public)UBoolProperty( CPP_PROPERTY(VQTile            ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("VQModulate"),        RF_Public)UBoolProperty( CPP_PROPERTY(VQModulate        ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("LogStats"),          RF_Public)UBoolProperty( CPP_PROPERTY(LogStats          ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("WorldLightFloor"), RF_Public)UIntProperty ( CPP_PROPERTY(WorldLightFloor ), TEXT("Options"), CPF_Config );
        new(GetClass(),TEXT("MaxTextureCacheMB"), RF_Public)UIntProperty ( CPP_PROPERTY(MaxTextureCacheMB ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("LogStatsInterval"),  RF_Public)UIntProperty ( CPP_PROPERTY(LogStatsInterval  ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("LogSpam"),           RF_Public)UBoolProperty( CPP_PROPERTY(LogSpam           ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("VQPlace"),           RF_Public)UBoolProperty( CPP_PROPERTY(VQPlace           ), TEXT("Options"), CPF_Config );
                new(GetClass(),TEXT("MaskTexop"),         RF_Public)UBoolProperty( CPP_PROPERTY(MaskTexop         ), TEXT("Options"), CPF_Config );
                unguard;
        }

        // --- URenderDevice interface (matches the retail headers) ---
        UBOOL Init( UViewport* InViewport, INT NewX, INT NewY, INT NewColorBytes, UBOOL Fullscreen );
        UBOOL SetRes( INT NewX, INT NewY, INT NewColorBytes, UBOOL Fullscreen );
        void  Exit();
#if defined(CIFDRV_ENGINE_UT)
        void  Flush( UBOOL AllowPrecache );
#else
        void  Flush();
#endif
        UBOOL Exec( const TCHAR* Cmd, FOutputDevice& Ar );
        void  Lock( FPlane FlashScale, FPlane FlashFog, FPlane ScreenClear, DWORD RenderLockFlags, BYTE* HitData, INT* HitSize );
        void  Unlock( UBOOL Blit );
        void  DrawComplexSurface( FSceneNode* Frame, FSurfaceInfo& Surface, FSurfaceFacet& Facet );
        void  DrawGouraudPolygon( FSceneNode* Frame, FTextureInfo& Info, FTransTexture** Pts, INT NumPts, DWORD PolyFlags, FSpanBuffer* Span );
        void  DrawTile( FSceneNode* Frame, FTextureInfo& Info, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U, FLOAT V, FLOAT UL, FLOAT VL, FSpanBuffer* Span, FLOAT Z, FPlane Color, FPlane Fog, DWORD PolyFlags );
        void  Draw3DLine( FSceneNode* Frame, FPlane Color, DWORD LineFlags, FVector P1, FVector P2 );
        void  Draw2DLine( FSceneNode* Frame, FPlane Color, DWORD LineFlags, FVector P1, FVector P2 );
        void  Draw2DPoint( FSceneNode* Frame, FPlane Color, DWORD LineFlags, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, FLOAT Z );
        void  ClearZ( FSceneNode* Frame );
        void  PushHit( const BYTE* Data, INT Count );
        void  PopHit( INT Count, UBOOL bForce );
        void  GetStats( TCHAR* Result );
        void  ReadPixels( FColor* Pixels );
        void  EndFlash();
        void  PrecacheTexture( FTextureInfo& Info, DWORD PolyFlags );
        void  ShutdownAfterError();
        // NOTE (2.2.5): URenderDevice::SetSceneNode is deliberately NOT
        // overridden.  The per-draw software screen clip in CifRender.cpp
        // already confines every primitive to its scene node's rectangle
        // (DrawComplexSurface/DrawGouraudPolygon/DrawTile each clip to
        // Frame->XB..XB+X etc.), and the SURF_SCISSOR state stays pinned to
        // the full screen by Lock().  Tightening the scissor inside
        // SetSceneNode would leak a mirror/portal child rect into the
        // master frame's HUD/canvas draws whenever the engine does not
        // re-issue SetSceneNode for the master node - that ordering is not
        // observable from the public headers, so the safe choice wins.

private:
        FCifFrame* Pending;
        UBOOL Recording;
        void SubmitFrame();
        void SaveCapture();
        C3D_EC QueueCommand( INT Kind, DWORD Value, const C3D_VTCF* Vertices );
        // --- Hardware bring-up ---
        C3D_BOOL InitHardware( INT NewX, INT NewY );
        void     ExitHardware();
        UBOOL    BeginPass( UBOOL First, DWORD ClearPixel );
        void     SubmitTriangles( C3D_EPRIM Prim, INT NumVerts, const C3D_VTCF* Buf );
        void     FlushBatch();

        // --- CIF state cache ---
        void     SetPolyBlend( FCifTexture* Tex, DWORD PolyFlags ); // PolyFlags -> blend/z/texop
        void     SetupFilter( FCifTexture* Tex, DWORD PolyFlags ); // tmap enable + filter
        void     SetFilter( C3D_ETEXFILTER Filter );
        void     SetBlend( C3D_EASRC Src, C3D_EADST Dst );
        void     SetTexOp( C3D_ETEXOP Op );
        void     SetShade( C3D_ESHADE Shade );
        void     SetTMapLight( C3D_ETLIGHT Light );
        void     SetTMapEnable( C3D_BOOL En, C3D_HTX Handle );
        void     SetZMode( C3D_EZCMP Cmp, C3D_EZMODE Mode );
        void     SetSolidColor( const C3D_COLOR& Color );
        // 2.3.11 draw-side telemetry: every CIF HAL call returns a C3D_EC
        // and not one draw-path call site ever checked it.  These wrappers
        // count every non-OK ec per frame (ciferr= in the frame stats line)
        // and NAME_Error the first few with the code, so a black run always
        // states whether the hardware accepted the draws (C3D_EC_BADPARAM=3,
        // C3D_EC_BADSTATE=5, C3D_EC_CHIPCAPABILITY=8).
        C3D_EC CifSetState( C3D_ERSID S, C3D_PRSDATA D )
        {
                // In-frame render states are all 32-bit values. Surface
                // bindings and viewport rectangles are set outside recording.
                if( Recording )
                {
                        DWORD Value;
                        appMemcpy(&Value,D,sizeof(Value));
                        return QueueCommand((INT)S,Value,NULL);
                }
                C3D_EC Ec = FCifApi::ContextSetState( hRC, S, D );
                if( Ec != C3D_EC_OK )
                {
                        StatCifErrs++;
                        if( CifErrLogged < 4 )
                        {
                                CifErrLogged++;
                                debugf( NAME_Error, TEXT("CIFDrv: ContextSetState(%i) FAILED ec=%i frame=%i total=%i - the HAL rejected a draw-state call"),
                                        (INT)S, (INT)Ec, (INT)FrameCounter, (INT)StatCifErrs );
                        }
                }
                return Ec;
        }
        C3D_EC CifRenderStrip( C3D_VSTRIP V, C3D_UINT32 N )
        {
                if( Recording ) return QueueCommand(-2,N,(const C3D_VTCF*)V);
                C3D_EC Ec = FCifApi::RenderPrimStrip( V, N );
                if( Ec != C3D_EC_OK )
                {
                        StatCifErrs++;
                        if( CifErrLogged < 4 )
                        {
                                CifErrLogged++;
                                debugf( NAME_Error, TEXT("CIFDrv: RenderPrimStrip FAILED ec=%i frame=%i total=%i - the HAL rejected a primitive"),
                                        (INT)Ec, (INT)FrameCounter, (INT)StatCifErrs );
                        }
                }
                return Ec;
        }
        C3D_EC CifRenderList( C3D_VLIST V, C3D_UINT32 N )
        {
                // FlushBatch constructs a contiguous vertex array in list order.
                if( Recording ) return QueueCommand(-1,N,BatchVerts);
                C3D_EC Ec = FCifApi::RenderPrimList( V, N );
                if( Ec != C3D_EC_OK )
                {
                        StatCifErrs++;
                        if( CifErrLogged < 4 )
                        {
                                CifErrLogged++;
                                debugf( NAME_Error, TEXT("CIFDrv: RenderPrimList FAILED ec=%i frame=%i total=%i - the HAL rejected a primitive batch"),
                                        (INT)Ec, (INT)FrameCounter, (INT)StatCifErrs );
                        }
                }
                return Ec;
        }
        void     ResetBatchState();
        FCifTexture* AcquireTexture( FTextureInfo* Info, C3D_BOOL Masked );

        // Cache -> device hook: flush the pending CIF primitive batch before
        // the texture cache locks the VRAM arena or unregisters a texture
        // (the chip must not be mid-batch over memory we are about to
        // rewrite or free).
        static void CifCacheFlushCb( void* Ctx );

        // --- Members ---
        UViewport*       Viewport;
        INT              SizeX, SizeY;
        INT              ColorBytes;      // bytes (2 = 16bpp)
        UBOOL            bFullscreen;
        FCifDDraw        DDraw;
        FCifTextureCache TexCache;
        C3D_HRC          hRC;
        C3D_3DCIFINFO    Info;
        C3D_BOOL         bCifLoaded;      // ati3dcif.dll resolved
        C3D_BOOL         bCifInited;      // ATI3DCIF_Init called
        C3D_BOOL         bHardwareReady;
        C3D_BOOL         bFrameActive;    // between RenderBegin/RenderEnd
        C3D_BOOL         bFrameDrawn;     // 2.3.0: Lock+RenderBegin succeeded - the
                                          // frame may be presented (Unlock flips
                                          // ONLY drawn frames; a never-drawn buffer
                                          // must never reach the screen)
        INT              RenderBeginFails; // throttled failure logging (2.3.0)
        INT              LockBackFails;    // throttled failure logging (2.3.0)
        C3D_BOOL         bHasComposite;   // C3D_CAPS2_TEXTURE_COMPOSITE
        C3D_BOOL         bHasZBuffer;     // C3D_CAPS1_Z_BUFFER (the VRAM z
                                          // surface lives in FCifDDraw,
                                          // attached to the flip chain)

        // Display modes (X, Y, BitsPerPel, Refresh) for Exec "GetRes".
        TArray<FPlane>   Modes;

        // Flash overlay state (saved in Lock, used by EndFlash).
        FPlane           FlashScale, FlashFog;

        // Per-frame fog color (PF_RenderFog pass uses per-vertex data; this is
        // reserved for a global fog color when zone fog is reported).
        C3D_COLOR        SceneFogColor;

        // Vertex scratch (per-primitive staging; SubmitTriangles copies the
        // vertices into the batch pool below).
        C3D_VTCF         Verts[CIF_MAX_VERTS];

        // Triangle batch: consecutive same-state primitives merge into ONE
        // ATI3DCIF_RenderPrimList call.  Per-call driver overhead (kernel
        // transition + command FIFO setup inside ati3dcif.dll) is what made
        // this driver run at software-renderer speed on Win98 - not the GPU.
        C3D_VTCF*        BatchVerts;     // [BatchMaxTris*3] vertex pool
        void**           BatchPtrs;      // [BatchMaxTris*3] RenderPrimList pointers
        INT              BatchMaxTris;   // pool capacity in triangles (0 = no batch)
        INT              BatchNumTris;   // triangles pending in the batch
        DWORD            SubmitSerial;   // ++ per SubmitTriangles call
        DWORD            ZClearSerial;   // SubmitSerial snapshot after last z clear

        // Cached CIF render states (avoids redundant ContextSetState calls).
        struct
        {
                C3D_ETEXFILTER Filter;
                C3D_EASRC      BlendSrc;
                C3D_EADST      BlendDst;
                C3D_ETEXOP     TexOp;
                C3D_ESHADE     Shade;
                C3D_ETLIGHT    TMapLight;
                C3D_BOOL       TMapEnable;
                C3D_HTX        TMapHandle;
                C3D_EZCMP      ZCmp;
                C3D_EZMODE     ZMode;
                C3D_UINT32     SolidColor;
                C3D_UINT32     Valid; // bit per successfully applied state group
        } State;

        // Stats.
        DWORD    FrameCounter, Presented, FlipFailures;
        INT StatFogMaps, StatSurfs, StatPolys, StatTiles, StatTexSwitches;
        INT StatBatches;         // CIF render calls this frame (lists + strips)
        INT StatCifErrs;         // 2.3.11: CIF HAL calls with ec!=OK this frame
        INT CifErrLogged;        // 2.3.11: first-error detail lines already logged
};

#endif // _CIF_DRV_H_
