#ifndef _CIF_DDRAW_H_
#define _CIF_DDRAW_H_

/*===============================================================================
	CifDDraw.h - minimal DirectDraw fullscreen flip-chain helper for CIFDrv.

	Follows Epic's own D3DDrv pattern (ut432pubsrc, D3DDrv/Src/und3d.cpp):
	  DirectDrawCreate resolved dynamically from ddraw.dll (no ddraw.lib!)
	  -> SetCooperativeLevel(DDSCL_FPUSETUP | DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN
	     | DDSCL_ALLOWREBOOT)
	  -> SetDisplayMode  (BEFORE ATI3DCIF_Init)
	  -> primary + 1 back buffer + VRAM z-buffer surface attached to
	     the back buffer (ATI SDK sample RPROEX1 CreateZBuffer)
	  -> per frame: lock back surface briefly to learn the address,
	     unlock, let CIF render into the VRAM address, then Flip
	     (holding the DirectDraw lock all frame serializes the chip).

	16 bpp only (RGB565 or RGB555, detected from the mode's pixel format) -
	that is what the ATI CIF runtime renders into and what a Rage Pro wants.
===============================================================================*/

#include <windows.h>
#include <ddraw.h>
#include "CifApi.h"

class FCifDDraw
{
public:
	FCifDDraw();
	~FCifDDraw();

	// Fullscreen exclusive mode at 16bpp. Must be called before ATI3DCIF_Init.
	// Returns 0 on any failure (caller then aborts SetRes).
	C3D_BOOL Init( HWND Window, DWORD Width, DWORD Height, C3D_BOOL UseBlitPresent );
	void     Exit();

	// DDBLT_COLORFILL the back buffer (DDBLT_WAIT) - the first step of
	// the SDK's own per-frame pattern (RPROEX1 DrawFrame / probe fs_run:
	// colorfill -> Lock -> Unlock -> RenderBegin -> draw -> RenderEnd ->
	// Flip).  Guarantees every buffer the flip chain can present holds
	// the clear color (a failed frame can never show stale desktop
	// garbage) and gives the Rage Pro command FIFO a proven drain point
	// between frames.  Returns 0 on failure (frame continues regardless).
	C3D_BOOL ColorFill( DWORD FillColor, C3D_BOOL Early=0 );

	// Clear depth outside RenderBegin/End. Validate first use and repair a
        // rejected or incorrect blit through a pitched 16-bit lock.
        C3D_BOOL DepthFillZ( WORD Far, C3D_BOOL Verify, DWORD DrawPitch );
        C3D_BOOL PendingRestore() { return bRestored; }

        // Lock the back surface; returns the framebuffer pointer CIF should use,
	// or NULL on failure. Pitch is returned in PIXELS (16bpp).
	void*    LockBack( DWORD& PitchPixels );
	void     UnlockBack();

	// Copy or flip the completed frame. NoVSync applies only to flips.
	C3D_BOOL Present( C3D_BOOL NoVSync );
	C3D_BOOL UsesBlit() const { return bBlitPresent; }

	// True if the back surface was lost (alt-tab etc.); restores it.
	C3D_BOOL Recover();

	// Pixel format of the back buffer: a C3D_EPIXFMT value
	// (C3D_EPF_RGB565 or C3D_EPF_RGB1555), detected at Init.
	C3D_UINT32 GetDrawPixelFormat() { return PixelFormat; }

	// ---- local-VRAM texture heap support (2.2.4) ------------------------
	// GFX1 round of CIFPROBE 2.3 proved: the Rage Pro fetches texture
	// data ONLY from local video memory (system-memory texture pointers
	// sample garbage; a DDraw vidmem surface registered via lpSurface
	// samples pixel-exact - tests 14a/14b).  The texture cache therefore
	// owns ONE offscreen local-VRAM surface ("the arena") created here.
	//
	// Allocate an offscreen surface of at least Bytes usable LINEAR bytes
	// and learn its chip-visible lpSurface with a validation Lock.
	// DDSCAPS_LOCALVIDMEM is forced: nothing may silently land in the
	// nonlocal/GART pool, whose fetch behavior is unproven on this stack.
	// Returns NULL when DirectDraw refuses (the caller ladders the size).
	LPDIRECTDRAWSURFACE CreateOffscreenVram( DWORD Bytes, void** lpSurfaceOut, DWORD* PitchBytesOut );
	void     ReleaseVramSurface( LPDIRECTDRAWSURFACE Surf );

	// 2.3.10 VQ placement mode: create one 8bpp DDSCAPS_TEXTURE |
	// DDSCAPS_VIDEOMEMORY surface of Width x Height pixels - the
	// exact Rproex4 vqlib.cpp:150-163 recipe (DDSD_CAPS|HEIGHT|WIDTH|
	// PIXELFORMAT, DDPF_RGB 8bpp, CreateSurface, then a validation
	// Lock to learn the chip-visible lpSurface the TMAP
	// registers).  Returns NULL when DirectDraw refuses; the caller
	// falls back to the arena placement and logs the verdict.
	// Success returns a locked surface. Caller must UnlockSurface after upload.
	LPDIRECTDRAWSURFACE CreateTextureVram( DWORD Width, DWORD Height, void** lpSurfaceOut );

	// Lock/unlock one of our own surfaces (DDLOCK_WAIT).  A failed lock
	// is retried once after Restore.  The returned lpSurface is the
	// address the hardware sees - the texture cache registers exactly it.
	C3D_BOOL LockSurface( LPDIRECTDRAWSURFACE Surf, void** lpSurfaceOut, DWORD* PitchBytesOut );
	void     UnlockSurface( LPDIRECTDRAWSURFACE Surf );

	// TRUE once, until the next WasRestored() call, if a surface was lost
	// and restored since the previous call (alt-tab, mode change).  The
	// texture cache invalidates every VRAM registration on restore.
	C3D_BOOL WasRestored() { C3D_BOOL R = bRestored; bRestored = 0; return R; }

	// VRAM z buffer: a 16-bit DirectDraw surface (DDSCAPS_ZBUFFER |
	// DDSCAPS_VIDEOMEMORY) attached to the back buffer, per the ATI SDK
	// sample RPROEX1.  The address is learned once at Init and refreshed
	// by Recover() after a surface loss.  NULL when VRAM ran out.
	void*    GetZPtr()         { return ZPtr; }
	DWORD    GetZPitchPixels() { return ZPitchPixels; }
	C3D_BOOL HasZSurface()     { return ZPtr != NULL; }

	DWORD    GetWidth()  { return Width;  }
	DWORD    GetHeight() { return Height; }

	// Enumerate 16bpp display modes (for Exec "GetRes").
	// Results are appended to Modes as FPlane(X, Y, BitsPerPel, Refresh).
	void     EnumModes( TArray<FPlane>& Modes );

private:
	static HRESULT WINAPI EnumModesCallback( LPDDSURFACEDESC Desc, LPVOID Context );

	LPDIRECTDRAW        DD;
	LPDIRECTDRAWSURFACE Primary;
	LPDIRECTDRAWSURFACE Back;
	HWND                Window;
	HMODULE             DdrawModule;
	C3D_BOOL            ManualZ;
        DWORD               Width;
	DWORD               Height;
	C3D_BOOL            bModeSet;
	C3D_UINT32          PixelFormat;   // C3D_EPF_RGB565 or C3D_EPF_RGB1555
	LPDIRECTDRAWSURFACE ZSurf;         // VRAM z-buffer surface (attached to Back)
	void*               ZPtr;          // z surface address (learned at Init)
	DWORD               ZPitchPixels;  // z pitch in pixels (16-bit z)
	C3D_BOOL            bBlitPresent;
	C3D_BOOL            bRestored;     // set by Recover(); consumed by WasRestored()
};

#endif // _CIF_DDRAW_H_
