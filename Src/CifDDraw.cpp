/*===============================================================================
        CifDDraw.cpp - DirectDraw fullscreen flip-chain for CIFDrv.

        Mode selection and surface creation follow Epic's D3DDrv (und3d.cpp):
        DirectDrawCreate is fetched from ddraw.dll at run time, so this project
        needs no DirectX import library - only ddraw.h (external in SDK\DirectX).
===============================================================================*/

#include <windows.h>
#include <ddraw.h>

/*---------------------------------------------------------------------------------------
        DirectX 5 flag fallback:  VC6's own stock ddraw.h predates DirectX 5
        (it defaults DIRECTDRAW_VERSION to 0x0300) and lacks the two flags
        below.  The external SDK\DirectX\ddraw.h (DirectX 6, first on the
        include path) defines both with exactly these values; the #ifndef
        keeps the file compilable against the old VC6 header as well.  The
        values are the runtime values of every DirectX 5+ header generation
        (cross-checked against Epic's shipped ddraw.h and Wine's).
---------------------------------------------------------------------------------------*/
#ifndef DDSCL_FPUSETUP
#define DDSCL_FPUSETUP   0x00000800l
#endif
#ifndef DDFLIP_NOVSYNC
#define DDFLIP_NOVSYNC   0x00000008l
#endif

#include "Engine.h"
#include "UnRender.h"
#include "CifApi.h"
#include "CifDDraw.h"

/*---------------------------------------------------------------------------------------
        FCifDDraw
---------------------------------------------------------------------------------------*/

/*---------------------------------------------------------------------------------------
        DirectDraw diagnostics.  The 2.1 build reported DirectDraw failures only
        through OutputDebugStringA and an optional CIFDrv.log, so UNREAL.log never
        showed why init failed.  Every stage now logs to UNREAL.log; the HRESULT
        decoder follows Epic's D3DError() pattern (D3DDrv/Src/und3d.cpp).
---------------------------------------------------------------------------------------*/
static const TCHAR* CifDDError( HRESULT h )
{
        switch( h )
        {
        // NOTE: every name in this decoder table must exist in the external
        // SDK\DirectX\ddraw.h - that header is what this file compiles
        // against, and a name the header lacks is a compile error (C2065).
        // DDERR_SURFACEBUSY / DDERR_UNSUPPORTEDMODE / DDERR_WRONGMODE are
        // the real DirectDraw codes for the situations often misremembered
        // as DDERR_BUSY / DDERR_MODENOTSUPPORTED (those names do not exist
        // in any DirectX 3-7 header).
        case DD_OK:                         return TEXT("DD_OK");
        case DDERR_ALREADYINITIALIZED:      return TEXT("DDERR_ALREADYINITIALIZED");
        case DDERR_CURRENTLYNOTAVAIL:       return TEXT("DDERR_CURRENTLYNOTAVAIL");
        case DDERR_EXCEPTION:               return TEXT("DDERR_EXCEPTION");
        case DDERR_EXCLUSIVEMODEALREADYSET: return TEXT("DDERR_EXCLUSIVEMODEALREADYSET");
        case DDERR_GENERIC:                 return TEXT("DDERR_GENERIC");
        case DDERR_HWNDALREADYSET:          return TEXT("DDERR_HWNDALREADYSET");
        case DDERR_HWNDSUBCLASSED:          return TEXT("DDERR_HWNDSUBCLASSED");
        case DDERR_INCOMPATIBLEPRIMARY:     return TEXT("DDERR_INCOMPATIBLEPRIMARY");
        case DDERR_INVALIDMODE:             return TEXT("DDERR_INVALIDMODE");
        case DDERR_INVALIDOBJECT:           return TEXT("DDERR_INVALIDOBJECT");
        case DDERR_INVALIDPARAMS:           return TEXT("DDERR_INVALIDPARAMS");
        case DDERR_NOCOOPERATIVELEVELSET:   return TEXT("DDERR_NOCOOPERATIVELEVELSET");
        case DDERR_NODIRECTDRAWSUPPORT:     return TEXT("DDERR_NODIRECTDRAWSUPPORT");
        case DDERR_NODIRECTDRAWHW:          return TEXT("DDERR_NODIRECTDRAWHW");
        case DDERR_NOEXCLUSIVEMODE:         return TEXT("DDERR_NOEXCLUSIVEMODE");
        case DDERR_NOTINITIALIZED:          return TEXT("DDERR_NOTINITIALIZED");
        case DDERR_OUTOFMEMORY:             return TEXT("DDERR_OUTOFMEMORY");
        case DDERR_OUTOFVIDEOMEMORY:        return TEXT("DDERR_OUTOFVIDEOMEMORY");
        case DDERR_SURFACEBUSY:             return TEXT("DDERR_SURFACEBUSY");
        case DDERR_SURFACELOST:             return TEXT("DDERR_SURFACELOST");
        case DDERR_SURFACENOTATTACHED:      return TEXT("DDERR_SURFACENOTATTACHED");
        case DDERR_UNSUPPORTED:             return TEXT("DDERR_UNSUPPORTED");
        case DDERR_UNSUPPORTEDMODE:         return TEXT("DDERR_UNSUPPORTEDMODE");
        case DDERR_WASSTILLDRAWING:         return TEXT("DDERR_WASSTILLDRAWING");
        case DDERR_WRONGMODE:               return TEXT("DDERR_WRONGMODE");
        }
        return TEXT("DDERR_(not in decoder table)");
}

static void CifDDFail( const TCHAR* Stage, HRESULT h )
{
        debugf( NAME_Error, TEXT("CIFDrv DDraw FAILED: %s (hr=0x%08X = %s)"), Stage, (INT)h, CifDDError(h) );
}

FCifDDraw::FCifDDraw()
:       DD( NULL )
,       Primary( NULL )
,       Back( NULL )
,       Window( NULL )
,       DdrawModule( NULL )
,       Width( 0 )
,       Height( 0 )
,       bModeSet( 0 )
,       PixelFormat( C3D_EPF_RGB565 )
,       ZSurf( NULL )
,       ZPtr( NULL )
,       ZPitchPixels( 0 )
,       bBlitPresent( 0 )
,       bRestored( 0 )
{}

FCifDDraw::~FCifDDraw()
{
        Exit();
}

typedef HRESULT (WINAPI *PFN_DirectDrawCreate)( GUID FAR*, LPDIRECTDRAW FAR*, IUnknown FAR* );

C3D_BOOL FCifDDraw::Init( HWND InWindow, DWORD InWidth, DWORD InHeight, C3D_BOOL UseBlitPresent )
{
        guard(FCifDDraw::Init);
        Exit();

        Window = InWindow;
        ManualZ = 0;
        bBlitPresent = UseBlitPresent;
        Width  = InWidth;
        Height = InHeight;
        if( !Window || !Width || !Height )
        {
        	debugf( NAME_Error, TEXT("CIFDrv DDraw: Init refused - window=0x%08X size=%ix%i (nothing to attach to)"), (INT)Window, (INT)Width, (INT)Height );
        	return 0;
        }

        // Resolve DirectDrawCreate from ddraw.dll (Epic D3DDrv pattern).
        HMODULE DdrawDll = LoadLibraryA( "ddraw.dll" );
        if( !DdrawDll )
        {
        	debugf( NAME_Error, TEXT("CIFDrv DDraw FAILED: LoadLibrary(ddraw.dll) (GetLastError=%i)"), (INT)GetLastError() );
        	return 0;
        }
        PFN_DirectDrawCreate CreateFunc = (PFN_DirectDrawCreate)GetProcAddress( DdrawDll, "DirectDrawCreate" );
        if( !CreateFunc )
        {
        	debugf( NAME_Error, TEXT("CIFDrv DDraw FAILED: GetProcAddress(DirectDrawCreate) missing") );
        	FreeLibrary( DdrawDll );
        	return 0;
        }

        HRESULT h;
        if( FAILED( h = CreateFunc( NULL, &DD, NULL ) ) )
        {
        	CifDDFail( TEXT("DirectDrawCreate"), h );
        	FreeLibrary( DdrawDll );
        	DD = NULL;
        	return 0;
        }
        // Keep ddraw.dll loaded for the lifetime of this object (released in Exit).
        DdrawModule = DdrawDll;

        // Cooperative level.  DDSCL_FPUSETUP is deliberately NOT used: it is a
        // Direct3D-only flag that mutates the process-wide FPU control word, and
        // ATI's own CIF SDK sample (RPROEX1) sets exactly DDSCL_EXCLUSIVE |
        // DDSCL_FULLSCREEN.  DDSCL_ALLOWREBOOT (Epic und3d.cpp) keeps Ctrl-Alt-Del
        // alive in exclusive mode; a driver that rejects the trio gets one retry
        // with the bare ATI pair, and both attempts are logged.
        DWORD CoopFlags = DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_ALLOWREBOOT;
        if( FAILED( h = DD->SetCooperativeLevel( Window, CoopFlags ) ) )
        {
        	CifDDFail( TEXT("SetCooperativeLevel(EXCLUSIVE|FULLSCREEN|ALLOWREBOOT)"), h );
        	CoopFlags = DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN;
        	if( FAILED( h = DD->SetCooperativeLevel( Window, CoopFlags ) ) )
        	{
        		CifDDFail( TEXT("SetCooperativeLevel(EXCLUSIVE|FULLSCREEN) retry"), h );
        		DD->Release();
        		DD = NULL;
        		return 0;
        	}
        }
        debugf( NAME_Init, TEXT("CIFDrv DDraw: cooperative level OK (flags=0x%08X)"), (INT)CoopFlags );

        // Set the display mode BEFORE ATI3DCIF_Init (ATI SDK requirement: CIF
        // reads the display parameters from the driver during Init).
        // IDirectDraw::SetDisplayMode takes exactly (Width, Height, BitsPerPel).
        if( FAILED( h = DD->SetDisplayMode( Width, Height, 16 ) ) )
        {
        	CifDDFail( TEXT("SetDisplayMode(W,H,16)"), h );
        	DD->SetCooperativeLevel( Window, DDSCL_NORMAL );
        	DD->Release();
        	DD = NULL;
        	return 0;
        }
        bModeSet = 1;
        debugf( NAME_Init, TEXT("CIFDrv DDraw: display mode %ix%ix16 set"), (INT)Width, (INT)Height );

        // Primary surface with one back buffer (double-buffered flip chain).
        DDSURFACEDESC Desc;
        appMemzero( &Desc, sizeof(Desc) );
        Desc.dwSize         = sizeof(Desc);
        Desc.dwFlags        = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
        Desc.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_VIDEOMEMORY;
        Desc.dwBackBufferCount = 1;
        if( FAILED( h = DD->CreateSurface( &Desc, &Primary, NULL ) ) )
        {
        	CifDDFail( TEXT("CreateSurface(primary flip chain)"), h );
        	DD->Release();
        	DD = NULL;
        	bModeSet = 0;
        	return 0;
        }

        // Attach the back buffer.
        DDSCAPS Caps;
        Caps.dwCaps = DDSCAPS_BACKBUFFER;
        if( FAILED( h = Primary->GetAttachedSurface( &Caps, &Back ) ) )
        {
        	CifDDFail( TEXT("GetAttachedSurface(back)"), h );
        	Primary->Release(); Primary = NULL;
        	DD->Release(); DD = NULL;
        	bModeSet = 0;
        	return 0;
        }

        // Detect the back buffer pixel format (565 vs 555) for CIF.
        DDSURFACEDESC Fmt;
        appMemzero( &Fmt, sizeof(Fmt) );
        Fmt.dwSize = sizeof(Fmt);
        if( FAILED(Back->GetSurfaceDesc(&Fmt)) || Fmt.dwWidth!=Width || Fmt.dwHeight!=Height
            || !(Fmt.ddpfPixelFormat.dwFlags & DDPF_RGB) || Fmt.ddpfPixelFormat.dwRGBBitCount!=16
            || Fmt.ddpfPixelFormat.dwBBitMask!=0x001f
            || !((Fmt.ddpfPixelFormat.dwRBitMask==0xf800 && Fmt.ddpfPixelFormat.dwGBitMask==0x07e0)
              || (Fmt.ddpfPixelFormat.dwRBitMask==0x7c00 && Fmt.ddpfPixelFormat.dwGBitMask==0x03e0)) )
        {
                debugf(NAME_Error,TEXT("CIFDrv: incompatible back buffer %ix%i %i bpp for %ix%i"),
                    (INT)Fmt.dwWidth,(INT)Fmt.dwHeight,(INT)Fmt.ddpfPixelFormat.dwRGBBitCount,(INT)Width,(INT)Height);
                Exit();
                return 0;
        }
        PixelFormat = Fmt.ddpfPixelFormat.dwRBitMask==0xf800 ? C3D_EPF_RGB565 : C3D_EPF_RGB1555;

        // Z buffer: a 16-bit VIDEO-MEMORY DirectDraw surface ATTACHED TO THE
        // BACK BUFFER - exactly the construction of the ATI SDK sample
        // (RPROEX1 CreateZBuffer: DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY,
        // AddAttachedSurface, lock once to learn the address).  The Rage
        // Pro's Z unit only addresses local video memory; a host-memory Z
        // pointer makes ati3dcif.dll fall back to its software path (which
        // runs at software-renderer speed).  Because the surface is part of
        // the flip chain, its address stays valid across flips; Recover()
        // re-learns the address after a surface loss.
        DDSURFACEDESC ZDesc;
        appMemzero( &ZDesc, sizeof(ZDesc) );
        ZDesc.dwSize            = sizeof(ZDesc);
        ZDesc.dwFlags           = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_ZBUFFERBITDEPTH;
        ZDesc.dwWidth           = Width;
        ZDesc.dwHeight          = Height;
        ZDesc.ddsCaps.dwCaps    = DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY;
        ZDesc.dwZBufferBitDepth = 16;
        if( SUCCEEDED( DD->CreateSurface( &ZDesc, &ZSurf, NULL ) )
        &&  SUCCEEDED( Back->AddAttachedSurface( ZSurf ) ) )
        {
        	DDSURFACEDESC ZLock;
        	appMemzero( &ZLock, sizeof(ZLock) );
        	ZLock.dwSize = sizeof(ZLock);
        	if( SUCCEEDED( ZSurf->Lock( NULL, &ZLock, DDLOCK_SURFACEMEMORYPTR | DDLOCK_WAIT, NULL ) ) )
        	{
        		ZPtr         = ZLock.lpSurface;
        		ZPitchPixels = (DWORD)( ZLock.lPitch / 2 ); // 16-bit z: bytes -> pixels
        		ZSurf->Unlock( NULL );
        		debugf( NAME_Init, TEXT("CIFDrv DDraw: VRAM z-buffer surface attached to the flip chain") );
        	}
        	else
        	{
        		Back->DeleteAttachedSurface( 0, ZSurf );
        		ZSurf->Release();
        		ZSurf = NULL;
        	}
        }
        if( !ZPtr )
        {
        	if( ZSurf )
        	{
        		ZSurf->Release();
        		ZSurf = NULL;
        	}
        	debugf( NAME_Init, TEXT("CIFDrv DDraw: VRAM z-buffer unavailable - depth buffer disabled (rendering continues)") );
        }

        // Validate surfaces once so the first frame is not garbage.
        DWORD TmpPitch = 0;
        if( LockBack( TmpPitch ) )
        	UnlockBack();
        else
        	debugf( NAME_Error, TEXT("CIFDrv DDraw FAILED: back-buffer validation Lock failed (surfaces will be re-validated per frame)") );
        debugf( NAME_Init, TEXT("CIFDrv DDraw: DirectDraw ready - primary=0x%08X back=0x%08X z=0x%08X fmt=%s"),
        	(INT)Primary, (INT)Back, (INT)ZSurf, PixelFormat==C3D_EPF_RGB565 ? TEXT("RGB565") : TEXT("RGB1555") );
        return 1;
        unguard;
}

void FCifDDraw::Exit()
{
        bRestored = 0;
        // Detach and release the VRAM z-buffer surface (see Init).
        if( ZSurf && Back )
                Back->DeleteAttachedSurface( 0, ZSurf );
        if( ZSurf )
        {
                ZSurf->Release();
                ZSurf = NULL;
        }
        ZPtr = NULL;
        ZPitchPixels = 0;
        if( Back )
        {
                Back->Release();
                Back = NULL;
        }
        if( Primary )
        {
                Primary->Release();
                Primary = NULL;
        }
        if( DD )
        {
                if( bModeSet )
                {
                        // Going back to DDSCL_NORMAL makes DirectDraw restore the desktop
                        // display mode by itself (same cleanup as Epic's und3d.cpp).
                        DD->SetCooperativeLevel( Window, DDSCL_NORMAL );
                        bModeSet = 0;
                }
                DD->Release();
                DD = NULL;
        }
        Window  = NULL;
        Width   = 0;
        Height  = 0;
        if( DdrawModule )
        {
                FreeLibrary( DdrawModule );
                DdrawModule = NULL;
        }
}

void* FCifDDraw::LockBack( DWORD& PitchPixels )
{
        PitchPixels = 0;
        if( !Back )
                return NULL;
        if( ZSurf && !ZPtr && !Recover() )
                return NULL;
        DDSURFACEDESC Desc;
        appMemzero( &Desc, sizeof(Desc) );
        Desc.dwSize = sizeof(Desc);
        HRESULT h = Back->Lock( NULL, &Desc, DDLOCK_SURFACEMEMORYPTR | DDLOCK_WAIT, NULL );
        if( h == DDERR_SURFACELOST )
        {
                // Lost surface (alt-tab, mode change): try to restore once.
                if( Recover() )
                {
                        Desc.dwSize = sizeof(Desc);
                        h = Back->Lock( NULL, &Desc, DDLOCK_SURFACEMEMORYPTR | DDLOCK_WAIT, NULL );
                }
        }
        if( FAILED( h ) )
                return NULL;
        if( !Desc.lpSurface || Desc.lPitch<=0 || (Desc.lPitch&1)
            || (DWORD)Desc.lPitch<2*Width || Desc.lPitch>65536
            || (Desc.dwHeight && Desc.dwHeight<Height) || (Desc.dwWidth && Desc.dwWidth<Width) )
        {
                Back->Unlock(NULL);
                debugf(NAME_Error,TEXT("CIFDrv: invalid back lock %ix%i stride=%i for %ix%i"),
                        (INT)Desc.dwWidth,(INT)Desc.dwHeight,(INT)Desc.lPitch,(INT)Width,(INT)Height);
                return NULL;
        }
        PitchPixels = Desc.lPitch / 2; // 16bpp: bytes -> pixels
        return Desc.lpSurface;
}

void FCifDDraw::UnlockBack()
{
        if( Back )
                Back->Unlock( NULL );
}

// DDBLT_COLORFILL the back buffer - RPROEX1 DrawFrame step 1 (the probe's
// fs_run does the same every frame on the target machine).  A lost surface
// is restored once and the fill retried; any other failure is reported and
// the frame continues (the CIF clear quad still paints color afterwards).
C3D_BOOL FCifDDraw::ColorFill( DWORD FillColor, C3D_BOOL Early )
{
        if( !Back )
                return 0;
        DDBLTFX Fx;
        appMemzero( &Fx, sizeof(Fx) );
        Fx.dwSize      = sizeof(Fx);
        Fx.dwFillColor = FillColor;
        // A pending flip may own this buffer until retrace. Let the CPU
        // record the frame instead of waiting here. BeginPass will retry
        // with DDBLT_WAIT and handle any surface loss before drawing.
        if( Early && !bBlitPresent && (!Primary || Primary->GetFlipStatus(DDGFS_ISFLIPDONE)!=DD_OK) )
                return 0;
        DWORD Flags = Early ? DDBLT_COLORFILL : DDBLT_COLORFILL | DDBLT_WAIT;
        HRESULT h = Back->Blt( NULL, NULL, NULL, Flags, &Fx );
        if( Early ) return h==DD_OK;
        if( FAILED( h ) && h == DDERR_SURFACELOST )
        {
                Recover();
                h = Back->Blt( NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &Fx );
        }
        return SUCCEEDED( h ) ? 1 : 0;
}

/*/----------------------------------------------------------------------------------------
        Depth is a 16-bit surface. Never draw a second clear over the blit.
---------------------------------------------------------------------------------------*/
C3D_BOOL FCifDDraw::DepthFillZ( WORD Far, C3D_BOOL Verify, DWORD DrawPitch )
{
        if( !ZSurf || !Width || !Height )
                return 0;
        DDBLTFX Fx;
        appMemzero( &Fx, sizeof(Fx) );
        Fx.dwSize = sizeof(Fx);
        Fx.dwFillDepth = Far;
        // DirectDraw can pad the depth allocation to 416 pixels for a
        // 400-pixel framebuffer. CIF consumes a linear address and needs
        // the drawing pitch. Never leave padding uncleared in that layout.
        C3D_BOOL Packed = DrawPitch == Width && ZPitchPixels > DrawPitch;
        HRESULT h = (ManualZ || Packed) ? E_FAIL : ZSurf->Blt( NULL, NULL, NULL, DDBLT_DEPTHFILL | DDBLT_WAIT, &Fx );
        if( h == DDERR_SURFACELOST )
        {
                if( !Recover() ) return 0;
                Verify = 1;
                h = ZSurf->Blt( NULL, NULL, NULL, DDBLT_DEPTHFILL | DDBLT_WAIT, &Fx );
        }
        if( SUCCEEDED(h) && !Verify && ZPtr && DrawPitch==ZPitchPixels ) return 1;
        DDSURFACEDESC Z;
        appMemzero( &Z, sizeof(Z) );
        Z.dwSize = sizeof(Z);
        if( FAILED(ZSurf->Lock(NULL,&Z,DDLOCK_SURFACEMEMORYPTR | DDLOCK_WAIT,NULL)) )
                return 0;
        WORD* Base = (WORD*)Z.lpSurface;
        DWORD Pitch = Z.lPitch > 0 ? (DWORD)Z.lPitch / 2 : 0;
        C3D_BOOL Valid = Base && !(Z.lPitch & 1) && Pitch >= Width && Pitch <= 32768
                && (!Z.dwHeight || Z.dwHeight>=Height) && (!Z.dwWidth || Z.dwWidth>=Width);
        // Recheck the real allocation after every restore. Only use the
        // tighter view when all its rows fit in the locked VRAM extent.
        if( Valid && DrawPitch==Width && Pitch>DrawPitch && !(DrawPitch & 7) )
        {
                Pitch=DrawPitch;
                ManualZ=1;
                h=E_FAIL;
        }
        C3D_BOOL Repair = 0;
        if( Valid )
        {
                volatile WORD* Check = Base;
                Repair = FAILED(h) || Check[0]!=Far || Check[Pitch*(Height/2)+Width/2]!=Far
                        || Check[Pitch*(Height-1)+Width-1]!=Far;
                if( Repair )
                {
                        if( SUCCEEDED(h) ) ManualZ=1;
                        for( DWORD Row=0; Row<Height; Row++ )
                                memset(Base+Row*Pitch, Far ? 255 : 0, Width*sizeof(WORD));
                        Valid = Check[0]==Far && Check[Pitch*(Height/2)+Width/2]==Far
                                && Check[Pitch*(Height-1)+Width-1]==Far;
                }
        }
        if( FAILED(ZSurf->Unlock(NULL)) || !Valid )
        {
                ZPtr=NULL;
                ZPitchPixels=0;
                return 0;
        }
        ZPtr=Base;
        ZPitchPixels=Pitch;
        static INT Reports=0;
        if( (Repair || Verify) && Reports<6 )
        {
                Reports++;
                debugf(NAME_Log,TEXT("CIFDrv depth clear: far=%i pitch=%i blit=0x%08X repaired=%i"),(INT)Far,(INT)Pitch,(INT)h,(INT)Repair);
        }
        return 1;
}

/*---------------------------------------------------------------------------------------
        Local-VRAM texture heap support (2.2.4).  See CifDDraw.h.
---------------------------------------------------------------------------------------*/

LPDIRECTDRAWSURFACE FCifDDraw::CreateOffscreenVram( DWORD Bytes, void** lpSurfaceOut, DWORD* PitchBytesOut )
{
        if( lpSurfaceOut )
                *lpSurfaceOut = NULL;
        if( PitchBytesOut )
                *PitchBytesOut = 0;
        if( !DD || !Bytes )
                return NULL;

        // 1024 16bpp pixels wide = 2048-byte rows.  DirectDraw may pad the
        // pitch (larger allocation), never shrink it: the first Bytes bytes
        // from lpSurface stay contiguous either way.
        DDSURFACEDESC Desc;
        appMemzero( &Desc, sizeof(Desc) );
        Desc.dwSize         = sizeof(Desc);
        Desc.dwFlags        = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
        Desc.dwWidth        = 1024;
        Desc.dwHeight       = (Bytes + 2047) / 2048;
        Desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
        Desc.ddpfPixelFormat.dwSize       = sizeof(Desc.ddpfPixelFormat);
        Desc.ddpfPixelFormat.dwFlags      = DDPF_RGB;
        Desc.ddpfPixelFormat.dwRGBBitCount= 16;
        if( PixelFormat == C3D_EPF_RGB565 )
        {
                Desc.ddpfPixelFormat.dwRBitMask = 0xF800;
                Desc.ddpfPixelFormat.dwGBitMask = 0x07E0;
                Desc.ddpfPixelFormat.dwBBitMask = 0x001F;
        }
        else
        {
                Desc.ddpfPixelFormat.dwRBitMask = 0x7C00;
                Desc.ddpfPixelFormat.dwGBitMask = 0x03E0;
                Desc.ddpfPixelFormat.dwBBitMask = 0x001F;
        }

        LPDIRECTDRAWSURFACE Surf = NULL;
        HRESULT h = DD->CreateSurface( &Desc, &Surf, NULL );
        if( FAILED( h ) || !Surf )
        {
                debugf( NAME_Log, TEXT("CIFDrv DDraw: VRAM arena %luK refused (hr=0x%08X %s)"),
                        (unsigned long)(Bytes / 1024), (INT)h, CifDDError(h) );
                return NULL;
        }

        // Validate immediately: learn lpSurface + pitch (the address the
        // texture cache registers), then unlock.  A surface that cannot be
        // locked is useless as a texture heap.
        void*  Ptr   = NULL;
        DWORD  Pitch = 0;
        if( !LockSurface( Surf, &Ptr, &Pitch ) )
        {
                debugf( NAME_Log, TEXT("CIFDrv DDraw: VRAM arena %luK created but Lock failed - refused"),
                        (unsigned long)(Bytes / 1024) );
                Surf->Release();
                return NULL;
        }
        UnlockSurface( Surf );
        if( lpSurfaceOut )
                *lpSurfaceOut = Ptr;
        if( PitchBytesOut )
                *PitchBytesOut = Pitch;
        return Surf;
}

void FCifDDraw::ReleaseVramSurface( LPDIRECTDRAWSURFACE Surf )
{
        if( Surf )
                Surf->Release();
}

// 2.3.10: per-level VQ index-map surfaces - the Rproex4 vqlib.cpp recipe
// verbatim: DDSCAPS_VIDEOMEMORY | DDSCAPS_TEXTURE, DDPF_RGB 8bpp (the
// sample's 565 masks ride along; they are meaningless at 8bpp), one
// surface per registered level.  The caller copies the index map into
// the locked lpSurface and registers exactly that address - the same
// lock-free fetch rule the GFX1 probe proved for RGB1555 arena texels.
LPDIRECTDRAWSURFACE FCifDDraw::CreateTextureVram( DWORD Width, DWORD Height, void** lpSurfaceOut )
{
        if( lpSurfaceOut )
                *lpSurfaceOut = NULL;
        if( !DD || !Width || !Height || !lpSurfaceOut )
                return NULL;
        DDSURFACEDESC Desc;
        appMemzero( &Desc, sizeof(Desc) );
        Desc.dwSize         = sizeof(Desc);
        Desc.dwFlags        = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
        Desc.dwWidth        = Width;
        Desc.dwHeight       = Height;
        // On AGP, a video-memory texture can otherwise be nonlocal.
        Desc.ddsCaps.dwCaps = DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM | DDSCAPS_TEXTURE;
        Desc.ddpfPixelFormat.dwSize        = sizeof(Desc.ddpfPixelFormat);
        Desc.ddpfPixelFormat.dwFlags       = DDPF_RGB;
        Desc.ddpfPixelFormat.dwRGBBitCount = 8;
        // Rproex4 vqlib.cpp:159-161 - the sample sets 565 masks on its
        // 8bpp VQ surfaces; kept byte-identical.
        Desc.ddpfPixelFormat.dwRBitMask = 0xF800;
        Desc.ddpfPixelFormat.dwGBitMask = 0x07E0;
        Desc.ddpfPixelFormat.dwBBitMask = 0x001F;

        LPDIRECTDRAWSURFACE Surf = NULL;
        HRESULT h = DD->CreateSurface( &Desc, &Surf, NULL );
        if( FAILED( h ) || !Surf )
                return NULL;

        // Validate immediately (the CreateOffscreenVram rule): learn the
        // chip-visible lpSurface for the caller.  DDLOCK_SURFACEMEMORYPTR is
        // 0x00000000 in ddraw.h ("default"), so this Lock IS the
        // sample's SURFACEMEMORYPTR|WAIT lock.
        void*  Ptr   = NULL;
        DWORD  Pitch = 0;
        if( !LockSurface( Surf, &Ptr, &Pitch ) )
        {
                Surf->Release();
                return NULL;
        }
        // RegisterStaged writes the packed index map, then unlocks once.
        *lpSurfaceOut = Ptr;
        return Surf;
}

C3D_BOOL FCifDDraw::LockSurface( LPDIRECTDRAWSURFACE Surf, void** lpSurfaceOut, DWORD* PitchBytesOut )
{
        if( lpSurfaceOut )
                *lpSurfaceOut = NULL;
        if( PitchBytesOut )
                *PitchBytesOut = 0;
        if( !Surf )
                return 0;
        DDSURFACEDESC Desc;
        appMemzero( &Desc, sizeof(Desc) );
        Desc.dwSize = sizeof(Desc);
        HRESULT h = Surf->Lock( NULL, &Desc, DDLOCK_WAIT, NULL );
        if( h == DDERR_SURFACELOST )
        {
                // Only a lost surface should be restored.
                if( FAILED( Surf->Restore() ) )
                        return 0;
                appMemzero( &Desc, sizeof(Desc) );
                Desc.dwSize = sizeof(Desc);
                h = Surf->Lock( NULL, &Desc, DDLOCK_WAIT, NULL );
                if( FAILED( h ) )
                        return 0;
        }
        if( FAILED(h) )
                return 0;
        if( !Desc.lpSurface || Desc.lPitch <= 0 )
        {
                Surf->Unlock( NULL );
                return 0;
        }
        if( lpSurfaceOut )
                *lpSurfaceOut = Desc.lpSurface;
        if( PitchBytesOut )
                *PitchBytesOut = (DWORD) Desc.lPitch;
        return 1;
}

void FCifDDraw::UnlockSurface( LPDIRECTDRAWSURFACE Surf )
{
        if( Surf )
                Surf->Unlock( NULL );
}

C3D_BOOL FCifDDraw::Present( C3D_BOOL NoVSync )
{
        if( !Primary || !Back )
                return 0;

        HRESULT h = DD_OK;
        if( bBlitPresent )
        {
                h = Primary->Blt( NULL, Back, NULL, DDBLT_WAIT, NULL );
                // Only retry unsupported copies. A lost surface needs recovery
                // and a fresh frame before it can be presented safely.
                if( h==DDERR_UNSUPPORTED || h==DDERR_NOBLTHW )
                {
                        debugf( NAME_Log, TEXT("CIFDrv: DirectDraw Blt unsupported (0x%08X), switching to Flip"), (INT)h );
                        bBlitPresent = 0;
                }
        }
        if( !bBlitPresent )
                h = Primary->Flip( NULL, DDFLIP_WAIT | (NoVSync ? DDFLIP_NOVSYNC : 0) );
        if( FAILED( h ) )
        {
                if( h == DDERR_SURFACELOST )
                        Recover();
                return 0;
        }
        return 1;
}

C3D_BOOL FCifDDraw::Recover()
{
        // Any recovery attempt after a loss means the surfaces WERE lost
        // (Recover is only called from failure paths).  Flag it once so the
        // render device invalidates the VRAM texture arena (its content and
        // addresses do not survive a loss).
        bRestored = 1;
        ZPtr = NULL;
        ZPitchPixels = 0;
        if( !Primary || !Back )
                return 0;
        // Restore the complex flip chain through its primary. The implicit
        // back buffer cannot be restored independently.
        if( FAILED( Primary->Restore() ) || FAILED( Back->IsLost() ) )
                return 0;
        if( !ZSurf )
                return 1;
        if( ZSurf->IsLost() == DDERR_SURFACELOST && FAILED( ZSurf->Restore() ) )
                return 0;

        DDSURFACEDESC ZLock;
        appMemzero( &ZLock, sizeof(ZLock) );
        ZLock.dwSize = sizeof(ZLock);
        if( FAILED( ZSurf->Lock( NULL, &ZLock, DDLOCK_SURFACEMEMORYPTR | DDLOCK_WAIT, NULL ) ) )
                return 0;
        HRESULT Result = ZSurf->Unlock( NULL );
        if( FAILED(Result) || !ZLock.lpSurface || ZLock.lPitch <= 0 )
                return 0;
        ZPtr = ZLock.lpSurface;
        ZPitchPixels = (DWORD)( ZLock.lPitch / 2 );
        return 1;
}

HRESULT WINAPI FCifDDraw::EnumModesCallback( LPDDSURFACEDESC Desc, LPVOID Context )
{
        TArray<FPlane>* Modes = (TArray<FPlane>*) Context;
        if( Desc->ddpfPixelFormat.dwRGBBitCount == 16 )
                Modes->AddUniqueItem( FPlane( Desc->dwWidth, Desc->dwHeight, Desc->ddpfPixelFormat.dwRGBBitCount, Desc->dwRefreshRate ) );
        return DDENUMRET_OK;
}

void FCifDDraw::EnumModes( TArray<FPlane>& Modes )
{
        if( !DD )
        {
                // No live DirectDraw object: create one temporarily in normal mode.
                LPDIRECTDRAW TempDD = NULL;
                HMODULE DdrawDll = LoadLibraryA( "ddraw.dll" );
                if( !DdrawDll )
                        return;
                PFN_DirectDrawCreate CreateFunc = (PFN_DirectDrawCreate)GetProcAddress( DdrawDll, "DirectDrawCreate" );
                if( CreateFunc && SUCCEEDED( CreateFunc( NULL, &TempDD, NULL ) ) )
                {
                        TempDD->SetCooperativeLevel( NULL, DDSCL_NORMAL );
                        TempDD->EnumDisplayModes( 0, NULL, &Modes, (LPDDENUMMODESCALLBACK) EnumModesCallback );
                        TempDD->Release();
                }
                FreeLibrary( DdrawDll );
        }
        else
        {
                DD->EnumDisplayModes( 0, NULL, &Modes, (LPDDENUMMODESCALLBACK) EnumModesCallback );
        }
}

/*---------------------------------------------------------------------------------------
        The End.
---------------------------------------------------------------------------------------*/
