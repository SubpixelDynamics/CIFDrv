// Texture registration, local video memory allocation and VQT decoding.
// See RENDERING.md for driver constraints and the VQ on-disk format.
#include <windows.h>

// VC6 predates this Platform SDK constant.
#ifndef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES ((DWORD)0xFFFFFFFF)
#endif
#include <stdlib.h>
#include <string.h>
#include "Engine.h"
#include "UnRender.h"
#include "CifApi.h"
#include "CifProfile.h"
#include "CifDDraw.h"
#include "CifTextureCache.h"

/*---------------------------------------------------------------------------------------
        Allocator constants.
---------------------------------------------------------------------------------------*/

#define CIF_VRAM_ALIGN      32u          // every block 32-byte aligned
#define CIF_VRAM_NONE       0xFFFFFFFFu  // Alloc() failure marker
#define CIF_ARENA_MIN_BYTES (256u*1024u) // smallest arena worth having

static DWORD CifAlignUp( DWORD V )
{
        return (V + (CIF_VRAM_ALIGN - 1)) & ~(CIF_VRAM_ALIGN - 1);
}

// Narrow a TCHAR name to ANSI bytes.  UE1 object names and the Win9x file
// system are ASCII; any non-ASCII character maps to '_' (the probe then
// simply misses - same outcome as a missing file).
static void CifKeyToAnsi( char* Dst, INT DstSize, const TCHAR* Src )
{
        INT i;
        for( i = 0; i + 1 < DstSize && Src[i]; i++ )
        {
                unsigned C = (unsigned) Src[i];
                Dst[i] = (C < 0x80u) ? (char) C : (char) '_';
        }
        Dst[i] = 0;
}

// Widen an ANSI path back to TCHAR (log lines only).
static void CifAnsiToKey( TCHAR* Dst, INT DstSize, const char* Src )
{
        INT i;
        for( i = 0; i + 1 < DstSize && Src[i]; i++ )
                Dst[i] = (TCHAR) ((unsigned char) Src[i]);
        Dst[i] = 0;
}

/*---------------------------------------------------------------------------------------
        FCifTexture
---------------------------------------------------------------------------------------*/

FCifTexture::FCifTexture()
{
        CacheID   = 0;
        hTX       = NULL;
        hTXPal    = NULL;
        bVQ       = 0;
        bMipMapped= 0;
        NumLevels = 0;
        appMemzero( LevelOffset, sizeof(LevelOffset) );
        appMemzero( LevelBytes, sizeof(LevelBytes) );
        BlockOffset = 0;
        BlockBytes  = 0;
        TotalBytes  = 0;
#if CIFDRV_ENGINE == 2
        Speculative = Retired = 0;
#endif
        LastFrame   = 0;
        ChromaKey.u32All = 0;
        bUseChroma  = 0;
        Name[0]     = 0;
        HashNext = NULL;
        bTexPlaced  = 0;
        RgbEqBytes  = 0;
        appMemzero( TexSurf, sizeof(TexSurf) );
        Codebook = NULL;
}

FCifTexture::~FCifTexture()
{
        // The cache destroys the CIF palette before releasing this storage.
        if( Codebook ) appFree( Codebook );
}

/*---------------------------------------------------------------------------------------
        FCifTextureCache
---------------------------------------------------------------------------------------*/

FCifTextureCache::FCifTextureCache()
{
#if CIFDRV_ENGINE == 2
        appMemzero( &Warm, sizeof(Warm) );
#endif
        SpareTexels = NULL;
        SpareBytes = 0;
        appMemzero(ExtraTexels,sizeof(ExtraTexels));
        appMemzero(ExtraBytes,sizeof(ExtraBytes));
        LastFound = NULL;
        PaletteValid=0;
        StagedHead = StagedTail = NULL;
        StagedCount = StagedBytes = InFrame = 0;
        VQSubdir = VQTile = VQPlace = LogSpam = 0;
        TotalRgbEqBytes = Evictions = VQRegOK = RegOK = 0;
        Textures         = NULL;
        NumTextures      = 0;
        MaxTextures      = 0;
        TotalBytes       = 0;
        MaxCacheMB       = 0;
        UseMipmaps       = 1;
        NoVQ             = 0;
        VQMips           = 0;
        CurrentFrame     = 0;
        RegisterFailures = 0;
        VQCount          = 0;
        VQLookups        = 0;
        VQKeyFails       = 0;
        VQNoFile         = 0;
        VQLoadFails      = 0;
        VQRealtimeSkips  = 0;
        appMemzero( VQMissHead, sizeof(VQMissHead) );
        VQMissNum = VQMissNext = 0;
        HashBuckets      = NULL;
        HashSize         = 0;
        DDraw            = NULL;
        DisplayFormat    = C3D_EPF_RGB1555;
        TexFormat        = C3D_ETF_RGB1555;
        FlushFn          = NULL;
        FlushContext     = NULL;
        Arena            = NULL;
        ArenaBytes       = 0;
        Ranges           = NULL;
        NumRanges        = 0;
        MaxRanges        = 0;
}

FCifTextureCache::~FCifTextureCache()
{
        Exit();
}

C3D_BOOL FCifTextureCache::Init( INT InMaxCacheMB, INT InUseMipmaps, INT InNoVQ, INT InVQMips,
                                 INT InVQTile,
                                 FCifDDraw* InDDraw, C3D_UINT32 InDisplayPixelFormat,
                                 FCifCacheFlushFn InFlushFn, void* InFlushContext )
{
        guard(FCifTextureCache::Init);
        Exit();

#if CIFDRV_ENGINE == 2
        appMemzero( &Warm, sizeof(Warm) );
#endif
        DDraw          = InDDraw;
        FlushFn        = InFlushFn;
        FlushContext   = InFlushContext;
        DisplayFormat  = (InDisplayPixelFormat == C3D_EPF_RGB565) ? C3D_EPF_RGB565
                                                                  : C3D_EPF_RGB1555;
        TexFormat      = (DisplayFormat == C3D_EPF_RGB565) ? C3D_ETF_RGB565
                                                           : C3D_ETF_RGB1555;
        MaxCacheMB     = Clamp( InMaxCacheMB, 0, 1024 );
        UseMipmaps     = InUseMipmaps;
        NoVQ           = InNoVQ;
        VQMips         = InVQMips;
        VQTile         = InVQTile;
        RegisterFailures = 0;
        VQCount          = 0;
        VQLookups        = 0;
        VQKeyFails       = 0;
        VQNoFile         = 0;
        VQLoadFails      = 0;
        VQRealtimeSkips  = 0;
        appMemzero( VQMissHead, sizeof(VQMissHead) );
        VQMissNum = VQMissNext = Evictions = VQRegOK = RegOK = TotalRgbEqBytes = 0;
        MaxTextures    = 2048;
        Textures = (FCifTexture**) appMalloc( MaxTextures * sizeof(FCifTexture*), TEXT("CIFDrv_TextureCache") );
        appMemzero( Textures, MaxTextures * sizeof(FCifTexture*) );
        NumTextures = 0;
        // O(1) CacheID lookup.  GetTexture runs for every surface and tile of
        // every frame; a linear scan would cost ~NumTextures compares per call.
        HashSize = 1024;
        HashBuckets = (FCifTexture**) appMalloc( HashSize * sizeof(FCifTexture*), TEXT("CIFDrv_TextureHash") );
        appMemzero( HashBuckets, HashSize * sizeof(FCifTexture*) );
        MaxRanges = MaxTextures + 4;
        Ranges = (FCifRange*) appMalloc( MaxRanges * sizeof(FCifRange), TEXT("CIFDrv_TextureRanges") );
        NumRanges = 0;
        // 2.3.0 staging queue.
        StagedHead  = NULL;
        StagedTail  = NULL;
        StagedCount = 0;
        StagedBytes = 0;
        InFrame     = 0;

        // The texture arena.  Budget ladder: start at the configured size and
        // halve while DirectDraw refuses (a 4 MB board in exclusive fullscreen
        // has roughly 2.2 MB left behind the flip chain + z buffer).  A zero
        // limit starts at 2 MB without a soft eviction budget. The floor is
        // 256 KB so a nearly-full card still gets a small cache.
        DWORD Try = 2u * 1024u * 1024u;
        if( MaxCacheMB > 0 )
                Try = (DWORD) MaxCacheMB * 1024u * 1024u;
        while( Try >= CIF_ARENA_MIN_BYTES && !CreateArena( Try ) )
                Try /= 2;
        if( !Arena )
                CreateArena( CIF_ARENA_MIN_BYTES );

        if( Arena )
        {
                debugf( NAME_Init, TEXT("CIFDrv texture cache: local-VRAM arena ready - %iK for display-format texels (ETF %s)"),
                        (INT)(ArenaBytes / 1024),
                        TexFormat == C3D_ETF_RGB565 ? TEXT("RGB565") : TEXT("RGB1555") );
        }
        else
        {
                debugf( NAME_Error, TEXT("CIFDrv texture cache: DirectDraw refused every arena size down to %iK - cannot start the renderer"),
                        (INT)(CIF_ARENA_MIN_BYTES / 1024) );
        }

        // Keep large collections out of the engine's package search directory.
        // Probe once at startup so legacy installs pay no extra cost per miss.
        VQSubdir=0;
        // 2.3.3: one-time .VQT census.  Proves in THIS log that the ANSI file
        // probes see the UVQConv output on THIS machine (2.3.2's Unicode W
        // calls failed silently on Win9x and every lookup logged "no .VQT
        // file" while the files were sitting in the System directory).
        {
                char  ExeA[MAX_PATH + 8];
                char  PatA[MAX_PATH + 16];
                DWORD N = GetModuleFileNameA( NULL, ExeA, MAX_PATH );
                if( N > 0 && N < MAX_PATH )
                {
                        INT i;
                        for( i = (INT) N - 1; i >= 0; i-- )
                                if( ExeA[i] == '\\' || ExeA[i] == '/' )
                                        break;
                        if( i >= 0 )
                        {
                                TCHAR DirT[MAX_PATH + 8];
                                ExeA[i] = 0;
                                lstrcpyA( PatA, ExeA );
                                lstrcatA( PatA, "\\VQ\\*.VQT" );
                                WIN32_FIND_DATAA FD;
                                HANDLE H = FindFirstFileA( PatA, &FD );
                                if( H != INVALID_HANDLE_VALUE )
                                {
                                        VQSubdir=1;
                                        lstrcatA( ExeA, "\\VQ" );
                                }
                                else
                                {
                                        lstrcpyA( PatA, ExeA );
                                        lstrcatA( PatA, "\\*.VQT" );
                                        H=FindFirstFileA( PatA, &FD );
                                }
                                CifAnsiToKey( DirT, MAX_PATH + 8, ExeA );
                                if( H != INVALID_HANDLE_VALUE )
                                {
                                        INT Count = 0;
                                        do
                                        {
                                                if( !(FD.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) )
                                                        Count++;
                                        }
                                        while( FindNextFileA( H, &FD ) );
                                        FindClose( H );
                                        debugf( NAME_Init, TEXT("CIFDrv VQ: search directory = %s - %i .VQT file(s) visible (ANSI Win32 probe)"), DirT, Count );
                                }
                                else
                                {
                                        debugf( NAME_Init, TEXT("CIFDrv VQ: WARNING - no .VQT file visible in '%s' (run UVQConv with the game root folder)"), DirT );
                                }
                        }
                }
        }
        // 2.3.7: VC6 string safety - literals stay under the ~190-byte
        // bound (the 2.3.6 one-piece form hit C2026 on the user's VC6).
        if( VQTile )
        {
                debugf( NAME_Init, TEXT("CIFDrv VQ: index maps will be registered ADDRESS-TILED, eTexTiling=ON") );
                debugf( NAME_Init, TEXT("CIFDrv VQ: the Knight demo recipe (the 2.3.6 default; untiled drew black)") );
        }
        else
        {
                debugf( NAME_Init, TEXT("CIFDrv VQ: index maps will be registered LINEAR, eTexTiling=DEFAULT") );
                debugf( NAME_Init, TEXT("CIFDrv VQ: the 2.3.5 recipe (VQTile=0); VQTile=1 selects the demo recipe") );
        }
        return Arena ? 1 : 0;
        unguard;
}

void FCifTextureCache::Exit()
{
        guard(FCifTextureCache::Exit);
#if CIFDRV_ENGINE == 2
        ReportPrecache();
#endif
        // 2.3.0: drop any staged (not yet registered) requests first.
        while( StagedHead )
                StageFree( StagedHead );
        PaletteValid=0;
        for( INT slot=0;slot<3;slot++ )
        {
                if( ExtraTexels[slot] ) appFree(ExtraTexels[slot]);
                ExtraTexels[slot]=NULL;
                ExtraBytes[slot]=0;
        }
        if( SpareTexels ) appFree(SpareTexels);
        SpareTexels = NULL;
        SpareBytes = 0;
        FlushPending();
        UnregisterAll();
        if( Arena )
        {
                if( DDraw )
                        DDraw->ReleaseVramSurface( Arena );
                Arena = NULL;
        }
        ArenaBytes = 0;
        NumRanges = 0;
        if( Ranges )
        {
                appFree( Ranges );
                Ranges = NULL;
        }
        MaxRanges = 0;
        FlushFn = NULL;
        FlushContext = NULL;
        if( Textures )
        {
                appFree( Textures );
                Textures = NULL;
        }
        if( HashBuckets )
        {
                appFree( HashBuckets );
                HashBuckets = NULL;
        }
        HashSize = 0;
        MaxTextures = 0;
        unguard;
}

void FCifTextureCache::FlushPending()
{
        if( FlushFn )
                FlushFn( FlushContext );
}

void FCifTextureCache::OnSurfacesRestored()
{
        guard(FCifTextureCache::OnSurfacesRestored);
        // DirectDraw lost the surfaces (alt-tab, mode change): the arena's
        // content AND every registered texture pointer are gone.  Drop the
        // registrations; the engine's system-resident texture bits are the
        // canonical copy, so everything re-uploads lazily on next use.
        FlushPending();
        UnregisterAll();
        if( !Arena && ArenaBytes )
        {
                // A previous restore failed while DirectDraw was unavailable.
                CreateArena( ArenaBytes );
                return;
        }
        if( Arena )
        {
                DWORD Pitch = 0;
                void* Ptr   = NULL;
                if( DDraw && DDraw->LockSurface( Arena, &Ptr, &Pitch ) )
                {
                        DDraw->UnlockSurface( Arena );
                        ResetRanges( ArenaBytes );
                        debugf( NAME_Log, TEXT("CIFDrv texture cache: surfaces restored - arena re-armed at 0x%08X, all textures will re-upload on demand"),
                                (INT)Ptr );
                }
                else
                {
                        if( DDraw )
                                DDraw->ReleaseVramSurface( Arena );
                        Arena = NULL;
                        NumRanges = 0;
                        debugf( NAME_Error, TEXT("CIFDrv texture cache: arena restore failed, retrying on next frame") );
                }
        }
        unguard;
}

/*---------------------------------------------------------------------------------------
        Arena creation + free-range allocator.
---------------------------------------------------------------------------------------*/

// One local-video-memory surface of TryBytes usable linear bytes.  Width is
// 1024 16bpp pixels (2048-byte rows); DirectDraw may pad the pitch, which
// only makes the underlying allocation LARGER - our blocks use the first
// TryBytes bytes from lpSurface, which stay contiguous.
C3D_BOOL FCifTextureCache::CreateArena( DWORD TryBytes )
{
        if( !DDraw || Arena )
                return 0;
        DWORD Pitch = 0;
        void* Ptr   = NULL;
        LPDIRECTDRAWSURFACE Surf = DDraw->CreateOffscreenVram( TryBytes, &Ptr, &Pitch );
        if( !Surf )
                return 0;
        Arena      = Surf;
        ArenaBytes = TryBytes;
        ResetRanges( TryBytes );
        debugf( NAME_Init, TEXT("CIFDrv texture cache: arena surface created (%iK at 0x%08X, DirectDraw pitch %lu)"),
                (INT)(TryBytes / 1024), (INT)Ptr, (unsigned long)Pitch );
        return 1;
}

DWORD FCifTextureCache::Alloc( DWORD Bytes )
{
        if( !Arena || Bytes == 0 )
                return CIF_VRAM_NONE;
        Bytes = CifAlignUp( Bytes );
        INT i;
        for( i=0; i<NumRanges; i++ )
        {
                if( Ranges[i].Bytes >= Bytes )
                {
                        DWORD Off = Ranges[i].Offset;
                        if( Ranges[i].Bytes == Bytes )
                                RangeRemove( i );
                        else
                        {
                                Ranges[i].Offset += Bytes;
                                Ranges[i].Bytes  -= Bytes;
                        }
                        return Off;
                }
        }
        return CIF_VRAM_NONE;
}

void FCifTextureCache::Release( DWORD Offset, DWORD Bytes )
{
        if( !Arena || Bytes == 0 )
                return;
        Bytes = CifAlignUp( Bytes );
        RangeInsert( Offset, Bytes );
}

void FCifTextureCache::ResetRanges( DWORD Bytes )
{
        NumRanges = 1;
        Ranges[0].Offset = 0;
        Ranges[0].Bytes  = Bytes;
}

void FCifTextureCache::RangeRemove( INT Index )
{
        INT i;
        for( i=Index; i<NumRanges-1; i++ )
                Ranges[i] = Ranges[i+1];
        NumRanges--;
}

void FCifTextureCache::RangeInsert( DWORD Offset, DWORD Bytes )
{
        // Sorted insert, then coalesce both neighbors.  The range count is
        // bounded by one live texture per range plus one, so a linear scan
        // is plenty.
        INT i = 0;
        while( i < NumRanges && Ranges[i].Offset < Offset )
                i++;
        if( NumRanges >= MaxRanges )
                return;   // cannot happen: MaxRanges = MaxTextures + 4
        INT j;
        for( j=NumRanges; j>i; j-- )
                Ranges[j] = Ranges[j-1];
        Ranges[i].Offset = Offset;
        Ranges[i].Bytes  = Bytes;
        NumRanges++;
        if( i + 1 < NumRanges
        &&  Ranges[i].Offset + Ranges[i].Bytes == Ranges[i+1].Offset )
        {
                Ranges[i].Bytes += Ranges[i+1].Bytes;
                RangeRemove( i + 1 );
        }
        if( i > 0
        &&  Ranges[i-1].Offset + Ranges[i-1].Bytes == Ranges[i].Offset )
        {
                Ranges[i-1].Bytes += Ranges[i].Bytes;
                RangeRemove( i );
        }
}

C3D_BOOL FCifTextureCache::CanFit( DWORD Bytes )
{
        if( !Arena )
                return 0;
        Bytes = CifAlignUp( Bytes );
        INT i;
        for( i=0; i<NumRanges; i++ )
                if( Ranges[i].Bytes >= Bytes )
                        return 1;
        return 0;
}

/*---------------------------------------------------------------------------------------
        Hash lookup (2.2.3 machinery, unchanged).
---------------------------------------------------------------------------------------*/

static inline INT CifHashOf( QWORD CacheID, INT HashSize )
{
        DWORD Lo = (DWORD) CacheID;
        DWORD Hi = (DWORD)( CacheID >> 32 );
        DWORD H  = (Lo ^ Hi) * 2654435761u;
        H ^= (H >> 16);
        return (INT)( H & (HashSize - 1) );
}

void FCifTextureCache::InsertHash( FCifTexture* Tex )
{
        if( !HashBuckets || !Tex )
                return;
        INT B = CifHashOf( Tex->CacheID, HashSize );
        Tex->HashNext = HashBuckets[B];
        HashBuckets[B] = Tex;
        LastFound = Tex;
}

void FCifTextureCache::UnlinkHash( FCifTexture* Tex )
{
        if( !HashBuckets || !Tex )
                return;
        if( LastFound==Tex ) LastFound=NULL;
        FCifTexture** Link = &HashBuckets[ CifHashOf( Tex->CacheID, HashSize ) ];
        while( *Link && *Link != Tex )
                Link = &(*Link)->HashNext;
        if( *Link )
                *Link = Tex->HashNext;
        Tex->HashNext = NULL;
}

FCifTexture* FCifTextureCache::Find( QWORD CacheID )
{
        if( !HashBuckets )
                return NULL;
        if( LastFound && LastFound->CacheID==CacheID ) return LastFound;
        for( FCifTexture* T = HashBuckets[ CifHashOf( CacheID, HashSize ) ]; T; T = T->HashNext )
                if( T->CacheID == CacheID )
                {
                        LastFound=T;
                        return T;
                }
        return NULL;
}

FCifTexture* FCifTextureCache::FindTexture( QWORD CacheID )
{
        return Find( CacheID );
}

// Completely remove one entry: array slot, hash chain, CIF registration,
// arena block, object.
#if CIFDRV_ENGINE == 2
// During eviction a failed release must not expose storage for reuse.
// Keep the entry charged but invisible until cache teardown retries it.
C3D_BOOL FCifTextureCache::ReleaseHandles( FCifTexture* Tex )
{
        C3D_EC Result = C3D_EC_OK;
        if( Tex->hTX )
        {
                Result = FCifApi::TextureUnreg( Tex->hTX );
                if( Result == C3D_EC_OK ) Tex->hTX = NULL;
        }
        if( Result == C3D_EC_OK && Tex->hTXPal )
        {
                Result = FCifApi::TexturePaletteDestroy( Tex->hTXPal );
                if( Result == C3D_EC_OK ) Tex->hTXPal = NULL;
        }
        if( Result == C3D_EC_OK ) return 1;
        if( ++Warm.ReleaseErrors <= 8 )
                debugf( NAME_Error, TEXT("CIFDrv UT: %s failed ec=%i cache=%i bytes=%i"),
                        Tex->hTX ? TEXT("TextureUnreg") : TEXT("TexturePaletteDestroy"),
                        (INT)Result, (INT)Tex->CacheID, Tex->TotalBytes );
        return 0;
}

#endif
void FCifTextureCache::DestroyTexture( FCifTexture* Tex )
{
        if( !Tex )
                return;
#if CIFDRV_ENGINE == 2
        if( !ReleaseHandles( Tex ) )
        {
                UnlinkHash( Tex );
                Tex->Retired = 1;
                return;
        }
#endif
        INT i;
        for( i=0; i<NumTextures; i++ )
        {
                if( Textures[i] == Tex )
                {
                        Textures[i] = Textures[NumTextures-1];
                        Textures[NumTextures-1] = NULL;
                        NumTextures--;
                        break;
                }
        }
        UnregisterTexture( Tex );
        delete Tex;
}

void FCifTextureCache::UnregisterTexture( FCifTexture* Tex )
{
        if( !Tex )
                return;
        UnlinkHash( Tex );
#if CIFDRV_ENGINE == 2
        if( Tex->hTX || Tex->hTXPal ) ReleaseHandles( Tex );
#else
        if( Tex->hTX )
        {
                FCifApi::TextureUnreg( Tex->hTX );
                Tex->hTX = NULL;
        }
        if( Tex->hTXPal )
        {
                // Rproex4 UnloadVQTexture: palette destroyed after the
                // texture is unregistered.
                FCifApi::TexturePaletteDestroy( Tex->hTXPal );
                Tex->hTXPal = NULL;
        }
#endif
        if( Tex->bVQ )
        {
                if( VQCount > 0 )
                        VQCount--;
                Tex->bVQ = 0;
        }
        if( Tex->BlockBytes )
        {
                Release( Tex->BlockOffset, Tex->BlockBytes );
                Tex->BlockOffset = 0;
                Tex->BlockBytes  = 0;
        }
        TotalBytes -= Tex->TotalBytes;
        if( TotalBytes < 0 )
                TotalBytes = 0;
        Tex->TotalBytes = 0;
        Tex->NumLevels  = 0;
        if( Tex->bTexPlaced )
        {
                // 2.3.10: placed mode - the level surfaces ARE the storage.
                INT P;
                for( P=0; P<cu32MAX_TMAP_LEV; P++ )
                {
                        if( Tex->TexSurf[P] )
                        {
                                Tex->TexSurf[P]->Release();
                                Tex->TexSurf[P] = NULL;
                        }
                }
                Tex->bTexPlaced = 0;
        }
        TotalRgbEqBytes -= (INT) Tex->RgbEqBytes;
        if( TotalRgbEqBytes < 0 )
                TotalRgbEqBytes = 0;
        Tex->RgbEqBytes = 0;
}

void FCifTextureCache::UnregisterAll()
{
        LastFound=NULL;
        INT i;
        for( i=0; i<NumTextures; i++ )
        {
                UnregisterTexture( Textures[i] );
                delete Textures[i];
                Textures[i] = NULL;
        }
        NumTextures = 0;
        TotalBytes  = 0;
        if( HashBuckets )
                appMemzero( HashBuckets, HashSize * sizeof(FCifTexture*) );
        // NOTE: FreeRanges is NOT rebuilt here on purpose - the arena blocks
        // were returned through Release() above, so the free list is already
        // exact.  OnSurfacesRestored() is the caller that resets it.
}

/*---------------------------------------------------------------------------------------
        LRU eviction.  EvictOld keeps the 2.2.3 budget rule; EvictOne is the
        allocation-failure path that also engages with MaxCacheMB=0 (the INI
        "unlimited" setting).  Textures drawn THIS frame are never evicted:
        the chip may still be rasterizing primitives that sample them.
---------------------------------------------------------------------------------------*/

void FCifTextureCache::EvictOld( INT BytesNeeded )
{
        if( MaxCacheMB <= 0 )
                return;
        INT Budget = MaxCacheMB * 1024 * 1024;
        while( TotalBytes + BytesNeeded > Budget )
        {
                if( !EvictOne() )
                        break;
        }
}

C3D_BOOL FCifTextureCache::EvictOne( C3D_BOOL ArenaOnly )
{
        INT Oldest      = -1;
        DWORD OldestFrame = CurrentFrame + 1;
        INT i;
        for( i=0; i<NumTextures; i++ )
        {
#if CIFDRV_ENGINE == 2
                if( Textures[i]->Retired ) continue;
                if( Textures[i]->Speculative && (!ArenaOnly || Textures[i]->BlockBytes) )
                {
                        Oldest = i;
                        break;
                }
#endif
                if( (!ArenaOnly || Textures[i]->BlockBytes) && Textures[i]->TotalBytes > 0
                &&  Textures[i]->LastFrame != CurrentFrame
                &&  Textures[i]->LastFrame < OldestFrame )
                {
                        OldestFrame = Textures[i]->LastFrame;
                        Oldest = i;
                }
        }
        if( Oldest < 0 )
                return 0;
        // 2.3.5: an eviction that kills a VQ texture is no longer silent -
        // the 2.3.4 collapse to vq=0 needs a named cause in Unreal.log.
        if( Textures[Oldest]->bVQ )
        {
                static INT VQEvictLogged = 0;
                if( LogSpam && VQEvictLogged++ < 8 )
                        debugf( NAME_Log, TEXT("CIFDrv: VQ texture '%s' (cache %i) evicted to make room (cache %iK of %iK in use)"),
                                Textures[Oldest]->Name[0] ? Textures[Oldest]->Name : TEXT("<unnamed>"),
                                (INT) Textures[Oldest]->CacheID,
                                (INT)( TotalBytes / 1024 ), (INT)( ArenaBytes / 1024 ) );
        }
#if CIFDRV_ENGINE == 2
        INT Before = NumTextures;
#endif
        DestroyTexture( Textures[Oldest] );
#if CIFDRV_ENGINE == 2
        if( NumTextures == Before ) return 0;
#endif
        Evictions++;
        return 1;
}

/*---------------------------------------------------------------------------------------
        Texel conversion into the DISPLAY pixel format.
---------------------------------------------------------------------------------------*/

static inline BYTE CifLog2Of( INT V )
{
        INT Bits = 0;
        while( (1 << Bits) < V && Bits < 15 )
                Bits++;
        return (BYTE) Bits;
}

static inline BYTE CifScaleChannel( INT Value, INT Max )
{
        // Normalize palette channels by the texture's MaxColor (OpenGLDrv style).
        // Exact floor for byte inputs. Full-range palettes need no division.
        if( Max <= 0 || Max == 255 ) return (BYTE)Value;
        return Value >= Max ? 255 : (BYTE)((Value*255)/Max);
}

// 8-bit channel values -> one texel word in the DISPLAY format.  GFX1 proof:
// the 1555-encoded VRAM checker sampled pixel-exact through a C3D_ETF_RGB1555
// tmap on the 5:5:5 target, so "display packing + matching ETF" is the recipe.
static inline WORD CifPackDisplay( INT R, INT G, INT B, C3D_ETEXFMT Fmt )
{
        if( Fmt == C3D_ETF_RGB565 )
                return (WORD)( ((R >> 3) << 11) | ((G >> 2) << 5) | (B >> 3) );
        return (WORD)( ((R >> 3) << 10) | ((G >> 3) << 5) | (B >> 3) );
}

#if defined(_MSC_VER) && defined(_M_IX86)
// Original MMX only. Both loops take a positive multiple of four texels.
// Keep the entire MMX region inside one asm block and restore x87 on exit.
static void CifMMX565To1555( const BYTE* Src, WORD* Dst, INT Count, INT Masked )
{
        const QWORD Blue = 0x001f001f001f001fui64;
        const QWORD RedGreen = 0x7fe07fe07fe07fe0ui64;
        const QWORD Alpha = Masked ? 0x8000800080008000ui64 : 0;
        __asm
        {
                mov esi, Src
                mov edi, Dst
                mov ecx, Count
                movq mm5, Blue
                movq mm6, RedGreen
                movq mm7, Alpha
        convert565:
                movq mm0, [esi]
                movq mm1, mm0
                psrlw mm0, 1
                pand mm1, mm5
                pand mm0, mm6
                por mm1, mm7
                por mm0, mm1
                movq [edi], mm0
                add esi, 8
                add edi, 8
                sub ecx, 4
                jnz convert565
                emms
        }
}

static void CifMMXBGRA( const BYTE* Src, WORD* Dst, INT Count, INT Seven,
                        INT Is565, INT Masked )
{
        // After separating BG and RA, each channel occupies half a word.
        // RGBA7 expansion's replicated low bits are discarded by display packing.
        // Keep the extra high bit too, matching scalar packing for bytes > 127.
        const QWORD BShift = Seven ? 2 : 3;
        const QWORD GShift = (Is565 ? 5 : 6) - Seven;
        const QWORD RShift = (Is565 ? 8 : 7) + Seven;
        const QWORD Blue = Seven ? 0x003f003f003f003fui64 : 0x001f001f001f001fui64;
        const QWORD Green = (Seven && Is565) ? 0x0fe00fe00fe00fe0ui64 :
                            (Seven || Is565) ? 0x07e007e007e007e0ui64 : 0x03e003e003e003e0ui64;
        const QWORD Red = Is565 ? 0xf800f800f800f800ui64 :
                          Seven ? 0xfc00fc00fc00fc00ui64 : 0x7c007c007c007c00ui64;
        const QWORD Alpha = Masked ? 0x8000800080008000ui64 : 0;
        __asm
        {
                mov esi, Src
                mov edi, Dst
                mov ecx, Count
                movq mm4, Blue
                movq mm5, Green
                movq mm6, Red
                movq mm7, Alpha
        convertBGRA:
                movq mm0, [esi]
                movq mm1, [esi+8]
                // Sign-extend each word before PACKSSDW so no bits saturate.
                movq mm2, mm0
                movq mm3, mm1
                pslld mm0, 16
                pslld mm1, 16
                psrad mm2, 16
                psrad mm3, 16
                psrad mm0, 16
                psrad mm1, 16
                packssdw mm2, mm3
                packssdw mm0, mm1
                movq mm1, mm0
                movq mm3, mm2
                psrlw mm0, BShift
                psrlw mm1, GShift
                psllw mm2, RShift
                psrlw mm3, 8
                pand mm0, mm4
                pand mm1, mm5
                pand mm2, mm6
                por mm0, mm1
                pxor mm1, mm1
                pcmpeqw mm3, mm1
                pandn mm3, mm7
                por mm0, mm2
                por mm0, mm3
                movq [edi], mm0
                add esi, 16
                add edi, 8
                sub ecx, 4
                jnz convertBGRA
                emms
        }
}
#endif

// One engine mip -> tightly packed display-format texels written directly
// into the arena at Dst.  Pal16 carries the P8 conversion (already packed).
// bAlphaMask (2.2.5): this texture is drawn masked and the target has an
// alpha bit (RGB1555) - texel bit 15 then selects "drawn / not drawn"
// (C3D_ETEXOP_ALPHA_MASK): set for visible texels, clear for transparent
// ones.  P8 arrives via Pal16 which already carries the bits; RGBA7/RGBA8
// derive the bit from the source alpha (0 = transparent); RGB16 has no
// alpha information so every texel is marked visible.
static void CifConvertMipDisplay( FMipmapBase* Mip, const WORD* Pal16, INT Fmt,
                                  C3D_ETEXFMT OutFmt, WORD* Dst, C3D_BOOL bAlphaMask )
{
        INT N = Mip->USize * Mip->VSize;
        const BYTE* Data = (const BYTE*) Mip->DataPtr;
        INT i = 0;
#if defined(_MSC_VER) && defined(_M_IX86)
        // Unreal detects MMX at startup. Leave tiny mips and the final
        // 0-3 texels to the scalar path. P8 and plain copies stay unchanged.
        if( N >= 16 && GIsMMX )
        {
                const INT Masked = bAlphaMask && OutFmt == C3D_ETF_RGB1555;
                if( Fmt == TEXF_RGBA7 || Fmt == TEXF_RGBA8 )
                {
                        i = N & ~3;
                        CifMMXBGRA( Data, Dst, i, Fmt == TEXF_RGBA7,
                                    OutFmt == C3D_ETF_RGB565, Masked );
                }
                else if( Fmt == TEXF_RGB16 && OutFmt == C3D_ETF_RGB1555 )
                {
                        i = N & ~3;
                        CifMMX565To1555( Data, Dst, i, Masked );
                }
                if( i == N ) return;
        }
#endif
        if( Fmt == TEXF_P8 )
        {
                // Direct palette lookup; the palette carries the conversion
                // (and, for masked 1555 textures, the alpha bits).
                // VC6 emits one branch per group. Keep the tail for tiny mips.
                for( ; i+3<N; i+=4 )
                {
                        Dst[i]   = Pal16[Data[i]];
                        Dst[i+1] = Pal16[Data[i+1]];
                        Dst[i+2] = Pal16[Data[i+2]];
                        Dst[i+3] = Pal16[Data[i+3]];
                }
                for( ; i<N; i++ )
                        Dst[i] = Pal16[ Data[i] ];
        }
        else if( Fmt == TEXF_RGBA7 )
        {
                // BGRA7777 source (Epic OpenGLDrv parity: B/G/R channel swap);
                // 7-bit channels expand to 8 bits before the display packing.
                for( ; i<N; i++ )
                {
                        const BYTE* P = Data + i*4;
                        INT R = (P[2]<<1) | (P[2]>>6);
                        INT G = (P[1]<<1) | (P[1]>>6);
                        INT B = (P[0]<<1) | (P[0]>>6);
                        WORD T = CifPackDisplay( R, G, B, OutFmt );
                        if( bAlphaMask && OutFmt == C3D_ETF_RGB1555 && P[3] )
                                T |= 0x8000;
                        Dst[i] = T;
                }
        }
        else if( Fmt == TEXF_RGBA8 )
        {
                // BGRA8888 source -> display format.  2.2.5: source alpha 0
                // marks a transparent texel through the 1555 alpha bit.
                for( ; i<N; i++ )
                {
                        const BYTE* P = Data + i*4;
                        WORD T = CifPackDisplay( P[2], P[1], P[0], OutFmt );
                        if( bAlphaMask && OutFmt == C3D_ETF_RGB1555 && P[3] )
                                T |= 0x8000;
                        Dst[i] = T;
                }
        }
        else if( OutFmt == C3D_ETF_RGB565 )
        {
                // TEXF_RGB16 already has the destination layout.
                appMemcpy( Dst, Data, N*sizeof(WORD) );
        }
        else
        {
                // Drop the low green bit of 565. Masked RGB16 is fully opaque.
                const WORD Alpha = (bAlphaMask && OutFmt == C3D_ETF_RGB1555) ? 0x8000 : 0;
                for( ; i<N; i++ )
                {
                        WORD P = ((const WORD*) Data)[i];
                        Dst[i] = (WORD)( Alpha | ((P & 0xffc0) >> 1) | (P & 31) );
                }
        }
}

// Only fill missing engine levels. Filter the preceding system-memory
// level so a distant surface retains its average colour. Duplicate the
// last row/column for 1D tails and preserve at least half mask coverage.
static void CifSynthMipDisplay( const WORD* Src, INT SU, INT SV, WORD* Dst,
                                C3D_ETEXFMT Fmt, INT Masked, WORD Key )
{
        const INT Is565 = Fmt==C3D_ETF_RGB565;
        const INT Shift = Is565 ? 11 : 10;
        const INT Green = Is565 ? 63 : 31;
        // All four packed channels fit in two independent sums. The gaps
        // between R/B and A/G absorb the carries. Recover A/G by subtraction.
        const DWORD RB = Is565 ? 0xf81f : 0x7c1f;
        const DWORD GA = Is565 ? 0x07e0 : 0x83e0;
        const DWORD RoundRB = Is565 ? 0x1002 : 0x0802;
        const DWORD RoundGA = Is565 ? 0x0040 : 0x10040;
        const INT DX = SU>1 ? 1 : 0;
        // The destination is floor(size/2), clamped to one texel.
        const INT EndX = SU-DX;
        const INT EndY = SV-(SV>1 ? 1 : 0);
        for( INT y=0; y<EndY; y+=2 )
        {
                const WORD* A = Src+y*SU;
                const WORD* B = SV>1 ? A+SU : A;
                if( !Masked && DX )
                {
                        for( INT u=0; u<EndX; u+=2 )
                        {
                                DWORD P=A[u], Q=A[u+1], S=B[u], T=B[u+1];
                                DWORD SumRB=(P&RB)+(Q&RB)+(S&RB)+(T&RB);
                                DWORD SumGA=P+Q+S+T-SumRB;
                                *Dst++=(WORD)((((SumRB+RoundRB)>>2)&RB) |
                                              (((SumGA+RoundGA)>>2)&GA));
                        }
                        continue;
                }
                for( INT x=0; x<EndX; x+=2 )
                {
                        WORD T[4] = { A[x],A[x+DX],B[x],B[x+DX] };
                        INT R=0,G=0,Blue=0,Count=0,Coverage=0;
                        for( INT k=0; k<4; ++k )
                        {
                                WORD P=T[k];
                                if( Is565 ? P!=Key : (P&0x8000)!=0 ) ++Coverage;
                                else if( Masked ) continue;
                                R+=(P>>Shift)&31; G+=(P>>5)&Green; Blue+=P&31;
                                ++Count;
                        }
                        if( Masked && Coverage<2 )
                        {
                                *Dst++ = Is565 ? Key : 0;
                                continue;
                        }
                        INT Round=Count/2;
                        WORD Value;
                        if( Count==4 )
                                Value=(WORD)((((R+2)>>2)<<Shift) | (((G+2)>>2)<<5) | ((Blue+2)>>2));
                        else
                                Value=(WORD)((((R+Round)/Count)<<Shift) |
                                        (((G+Round)/Count)<<5) | ((Blue+Round)/Count));
                        if( !Is565 && Coverage>=2 ) Value|=0x8000;
                        if( Is565 && Masked && Value==Key ) Value^=1;
                        *Dst++=Value;
                }
        }
}

/*---------------------------------------------------------------------------------------
        2.3.1 VQ support: pre-converted .VQT textures (UVQConv output),
        loaded on cache miss, staged CPU-only (safe mid-frame), and
        registered OUTSIDE the 3D state exactly like every other texture
        - with the SDK's own VQ recipe:

        TexturePaletteCreate(C3D_ECI_TMAP_VQ, cb, &hpal)  - codebook first
          (Rproex4 LoadVQTexture; manual Example 1), one codebook shared
          by all mip levels (manual ch. 4).
        TMAP: eTexFormat = C3D_ETF_VQ; u32MaxMapX/YSizeLg2 = LOG2 OF THE
          TEXEL dims ("CIF needs to know the size in post-palette
          texels" - Knight Ati3dCIFx.cpp; Example 2: 64x64 -> 6,6;
          probe: 256x256 -> 8,8); apvLevels[i] = index map pointers, one
          BYTE per 2x2 texel block, (texelW/2) x (texelH/2) bytes per
          level (Rproex4 "the index length is going to be 1/2 the width
          and 1/2 the height"); tail slots repeat the smallest
          referenced map (Rproex4 TMAP fill); clrTexChromaKey = black
          (Example 2); teardown TextureUnreg then TexturePaletteDestroy
          (Rproex4 UnloadVQTexture).

        The 1tqv format uses RGB565 with black as the masked color key.
---------------------------------------------------------------------------------------*/

// Build the "<Package>.<Outer...>.<Texture>" key from the engine texture
// object - the exact GetOuter() walk UVQConv mirrors when it names the
// output files.  Returns 0 when the object chain is unusable.
static C3D_BOOL CifBuildVQKey( UTexture* Tex, TCHAR* Out, INT OutSize )
{
        if( !Tex )
                return 0;
        UObject* Chain[16];
        INT      Depth = 0;
        UObject* O     = Tex;
        while( O && Depth < 16 )
        {
                Chain[Depth++] = O;
                O = O->GetOuter();
        }
        if( O || Depth < 1 )        // chain did not reach the package root
                return 0;
        Out[0] = 0;
        for( INT i = Depth - 1; i >= 0; i-- )
        {
                const TCHAR* N = Chain[i]->GetName();
                if( !N || !N[0] )
                        return 0;
                INT Len = appStrlen( Out );
                INT NL  = appStrlen( N );
                if( Len + NL + 2 >= OutSize )
                        return 0;
                if( Len )
                {
                        Out[Len]     = '.';
                        Out[Len + 1] = 0;
                }
                appStrcat( Out, N );
        }
        return Out[0] != 0;
}

// 2.3.3 THE WIN9X FILE RULE: Unreal 226 builds UNICODE (TCHAR = wchar_t,
// "Init: Character set: Unicode" in Unreal.log), but the Win9x kernel only
// implements the ANSI file APIs.  GetModuleFileNameW / CreateFileW fail
// there with ERROR_CALL_NOT_IMPLEMENTED, and the 2.3.2 VQ lookup - the ONLY
// part of the driver using W variants - therefore logged "no .VQT file" for
// EVERY texture while UVQConv.log proved all of those files were written
// (UNREAL.log 12/15/26: vqnofile=32, staged=0, vq=0, no validator lines -
// CifLoadVQT was never even reached).  The rest of the driver already
// follows the ANSI rule (LoadLibraryA / CreateFileA / GetModuleFileNameA in
// CifRender.cpp - machine-proven working on the target box), and Epic's own
// 226 Core ships FFileManagerAnsi.h for exactly this reason.  The VQ file
// access is now ANSI end to end: narrow key, GetModuleFileNameA, probe with
// GetFileAttributesA, open with CreateFileA.


// Locate "<key>.VQT" - 2.3.3: build the candidate paths in ANSI and probe
// them with GetFileAttributesA (Win9x-safe).  Search order: the engine
// executable's VQ subdirectory, its own directory and finally the
// current working directory.  AnsiPathOut receives the CreateFileA
// input; PathForLog receives the same path as TCHAR for log lines.  Returns
// 0 when no candidate exists (caller negative-caches the key).
static C3D_BOOL CifFindVQT( const TCHAR* Key, char* AnsiPathOut, INT AnsiPathOutSize,
                            TCHAR* PathForLog, INT PathForLogSize, INT Subdir )
{
        char  ExeA[MAX_PATH + 8];
        char  DirA[MAX_PATH + 8];
        char  KeyA[300];
        char  PathA[1024];
        INT   Found = 0;
        DWORD Attr;

        CifKeyToAnsi( KeyA, 300, Key );
        PathA[0] = 0;

        // Prefer an installed VQ folder and allow individual legacy files.
        ExeA[0] = 0;
        DWORD N = GetModuleFileNameA( NULL, ExeA, MAX_PATH );
        if( N > 0 && N < MAX_PATH )
        {
                INT i;
                for( i = (INT) N - 1; i >= 0; i-- )
                        if( ExeA[i] == '\\' || ExeA[i] == '/' )
                                break;
                if( i >= 0 )
                {
                        ExeA[i] = 0;
                        for( INT Folder=Subdir ? 1 : 0; Folder>=0 && !Found; --Folder )
                        {
                                lstrcpyA( PathA, ExeA );
                                lstrcatA( PathA, Folder ? "\\VQ\\" : "\\" );
                                lstrcatA( PathA, KeyA );
                                lstrcatA( PathA, ".VQT" );
                                Attr = GetFileAttributesA( PathA );
                                Found = Attr != INVALID_FILE_ATTRIBUTES && !(Attr & FILE_ATTRIBUTE_DIRECTORY);
                        }
                }
        }

        // Retain the working-directory fallback for launchers.
        if( !Found && GetCurrentDirectoryA( MAX_PATH, DirA ) > 0 )
        {
                lstrcpyA( PathA, DirA );
                lstrcatA( PathA, "\\" );
                lstrcatA( PathA, KeyA );
                lstrcatA( PathA, ".VQT" );
                Attr = GetFileAttributesA( PathA );
                if( Attr != INVALID_FILE_ATTRIBUTES
                &&  !(Attr & FILE_ATTRIBUTE_DIRECTORY) )
                        Found = 1;
        }

        if( !Found )
                return 0;

        // Bounded copy of the ANSI path for CreateFileA.
        {
                INT i;
                for( i = 0; i + 1 < AnsiPathOutSize && PathA[i]; i++ )
                        AnsiPathOut[i] = PathA[i];
                AnsiPathOut[i] = 0;
        }
        if( PathForLog && PathForLogSize > 0 )
                CifAnsiToKey( PathForLog, PathForLogSize, PathA );
        return 1;
}

// Load + validate a .VQT file (Rproex4 vqlib.h container, as written by
// UVQConv).  Filename is ANSI (2.3.3 Win9x file rule - CreateFileA).
// Everything is validated before anything is registered.
// 2.3.12: VQ codebook texel words are RGB565, NOT the display format.
// Proof: the SDK's own Mandrill.vqt (the file Rproex4.exe draws on this
// machine) decodes pixel-perfect under 565 packing and color-scrambled under
// 1555; UVQConv 2.2-2.5 packed 1555 words (the "the VQ texel word IS the
// texel" inference in README-VQ.txt was never validated against a visible
// VQ draw).  Convert the 256 entries in place: red and blue keep their 5
// bits, green gains a 6th bit by replication, the 1555 alpha bit (bit 15)
// is dropped - 565 words carry no alpha, so masked VQ textures key on black
// (UVQConv's transparent word 0x0000 survives the conversion unchanged).
static void CifCodebook1555To565( BYTE* CB )
{
        WORD* W = (WORD*) CB;
        INT i;
        for( i = 0; i < 1024; i++ )
        {
                WORD r  = (WORD)( (W[i] >> 10) & 31 );
                WORD g  = (WORD)( (W[i] >> 5) & 31 );
                WORD b  = (WORD)( W[i] & 31 );
                WORD g6 = (WORD)( (g << 1) | (g >> 4) );
                W[i]    = (WORD)( (r << 11) | (g6 << 5) | b );
        }
}

static void CifTileMap8( BYTE* Dst, const BYTE* Src, DWORD LinW, DWORD LinH );

static C3D_BOOL CifLoadVQT( const char* Filename, BYTE* CodebookOut,
                            INT* NumLevels, INT* TexelW, INT* TexelH,
                            DWORD* LevelOffsets, DWORD* LevelBytes,
                            BYTE** DataOut, DWORD* DataBytes,
                            INT* Reason, INT KeepMips, INT WantW = 0, INT WantH = 0,
                            C3D_BOOL* HasMask = NULL, C3D_BOOL* Tiled = NULL )
{
        *Reason = 0;
        HANDLE H = CreateFileA( Filename, GENERIC_READ, FILE_SHARE_READ, NULL,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL );
        if( H == INVALID_HANDLE_VALUE )
        {
                *Reason = 6;        // CreateFile refused
                return 0;
        }
        DWORD Size = GetFileSize( H, NULL );
        DWORD Read = 0;
        if( Size == INVALID_FILE_SIZE || Size < 20u + 2048u
        ||  Size > 4u * 1024u * 1024u )
        {
                CloseHandle( H );
                *Reason = 7;        // file size out of the container range
                return 0;
        }
        BYTE* Buf = (BYTE*) appMalloc( Size, TEXT("CIFDrv_VQT") );
        if( !Buf || !ReadFile( H, Buf, Size, &Read, NULL )
        ||  (INT) Read != (INT) Size )
        {
                if( Buf )
                        appFree( Buf );
                CloseHandle( H );
                *Reason = 8;        // short read / out of memory
                return 0;
        }
        CloseHandle( H );

        C3D_BOOL OK = 0;
        BYTE*    Data = NULL;
        DWORD    W = *(DWORD*)( Buf + 8 );        // dwWidth  (texel)
        DWORD    Hh = *(DWORD*)( Buf + 4 );       // dwHeight (texel)
        DWORD    Packed = *(DWORD*)( Buf + 12 );
        DWORD    MipMask = Packed & 0xFFF;
        DWORD    Bits = (Packed >> 12) & 0xF;
        INT      Levels = 0, L;
        DWORD    Need = 0, Off = 20u + 2048u, Run = 0, Aligned = 0;
        do
        {
                // "0tqv" tag (vqlib.h VQ_VERSION_STRING), 8-bit index
                // bytes ("the index array is a BYTE"), power-of-two texel
                // dims within the proven chain (texel 8x8 minimum,
                // index-4x4 map floor; 1024 cap fits cu32MAX_TMAP_LEV).
                INT Convert1555 = 0;
                if( Buf[0] == '0' && Buf[1] == 't' && Buf[2] == 'q' && Buf[3] == 'v' )
                        Convert1555 = 1;    // UVQConv 2.2-2.5 words are 1555-packed
                else if( Buf[0] == '1' && Buf[1] == 't' && Buf[2] == 'q' && Buf[3] == 'v' )
                        Convert1555 = 0;    // UVQConv 2.6 words are 565-native
                else
                {
                        *Reason = 1;    // container tag
                        break;
                }
                if( Bits != 8 || !W || !Hh || W > 1024 || Hh > 1024
                ||  (W & (W - 1)) || (Hh & (Hh - 1)) || W < 8 || Hh < 8 )
                {
                        *Reason = 2;    // bit size / texel dims
                        break;
                }
                for( DWORD M = MipMask; M; M >>= 1 )
                        Levels += (INT)( M & 1 );
                // mask must be contiguous from bit0 (base map present)
                // and the chain must fit the TMAP level array
                if( Levels < 1 || Levels > (INT) cu32MAX_TMAP_LEV
                ||  MipMask != (DWORD)( (1u << Levels) - 1u ) )
                {
                        *Reason = 3;    // mip mask not contiguous from bit 0
                        break;
                }
                appMemcpy( CodebookOut, Buf + 20, 2048 );
                if( Convert1555 )
                        CifCodebook1555To565( CodebookOut );
                for( L = 0; L < Levels; L++ )
                {
                        LevelBytes[L] = ((W >> L) / 2) * ((Hh >> L) / 2);
                        Need += LevelBytes[L];
                }
                if( (W >> (Levels-1)) < 2 || (Hh >> (Levels-1)) < 2 )
                {
                        *Reason = 3;
                        break;
                }
                if( Off + Need != Size )    // exact file layout
                {
                        *Reason = 4;    // header+codebook+index maps != size
                        break;
                }
                // One contiguous system-RAM block with 32-byte-aligned
                // per-level starts - the same per-level layout rule the
                // RGB1555 staging uses, so registration is one memcpy.
                // Validate the entire file first, then select the actual UE mip.
                // Level zero in a VQT is always the full-resolution texture.
                if( WantW > 0 && WantH > 0 )
                {
                        INT First = 0;
                        while( First < Levels && (W != (DWORD)WantW || Hh != (DWORD)WantH) )
                        {
                                Off += LevelBytes[First++];
                                W >>= 1;
                                Hh >>= 1;
                        }
                        if( First == Levels )
                        {
                                // Report the validated source chain without accepting a wrong mip.
                                *TexelW = (INT)(W << First);
                                *TexelH = (INT)(Hh << First);
                                *NumLevels = Levels;
                                *Reason = 9; // stale sidecar or missing requested mip
                                break;
                        }
                        Levels -= First;
                        if( First )
                                for( L=0; L<Levels; L++ )
                                        LevelBytes[L] = LevelBytes[L+First];
                }
                if( HasMask )
                        *HasMask = (Packed >> 16) & 1;
                if( !KeepMips )
                        Levels = 1;
                for( L = 0; L < Levels; L++ )
                        Aligned += CifAlignUp( LevelBytes[L] );
                Data = (BYTE*) appMalloc( Aligned ? Aligned : 1, TEXT("CIFDrv_VQTexels") );
                if( !Data )
                {
                        *Reason = 5;    // index-map allocation
                        break;
                }
                // One layout flag covers every registered mip. Write directly
                // from the validated file into the final staging allocation.
                if( Tiled )
                        *Tiled = (W >> (Levels-1)) >= 16 && (Hh >> (Levels-1)) >= 16;
                appMemzero( Data, Aligned );
                for( L = 0; L < Levels; L++ )
                {
                        LevelOffsets[L] = Run;
                        if( Tiled && *Tiled )
                                CifTileMap8( Data + Run, Buf + Off, W >> (L+1), Hh >> (L+1) );
                        else
                                appMemcpy( Data + Run, Buf + Off, LevelBytes[L] );
                        Run += CifAlignUp( LevelBytes[L] );
                        Off += LevelBytes[L];
                }
                OK = 1;
        }
        while( 0 );
        appFree( Buf );
        if( !OK )
        {
                if( Data )
                        appFree( Data );
                return 0;
        }
        *NumLevels = Levels;
        *TexelW    = (INT) W;
        *TexelH    = (INT) Hh;
        *DataOut   = Data;
        *DataBytes = Aligned;
        return 1;
}

/*---------------------------------------------------------------------------------------
        2.3.6 VQ ADDRESS TILING - the "VQ world draws black" fix.

        EVIDENCE CHAIN: the only VQ-drawing code ATI ever shipped inside a real
        program is the Knight demo (SDK samples\Knight).  Its default is
          GetProfileString("AtiDemo", "TexAddrTiling", "TRUE", ...)
        -> TRUE: every texture - VQ index maps included - is SOFTWARE-TILED with
        the interleave below (Knight Ati3dTile.cpp, the C3D_ETF_VQ / 8-bit branch,
        grey-code condition Log2W>6 && Log2H>5) and registered with
        TMAP.eTexTiling = C3D_ETEXTILE_ON (Knight Ati3dCIFx.cpp line 723).
        The Rproex4 sample is the only UNTILED VQ precedent (ZeroMemory'd TMAP,
        eTexTile = 0), and on THIS machine untiled VQ drew the proven-registered
        black world of 2.3.3b/2.3.4/2.3.5 while every RGB1555 draw was visible.
        CIFPROBE never RENDERED a VQ texture (README-FIRST fact 4), so untiled VQ
        draw visibility has never been machine-proven anywhere on this stack.
        2.3.6 therefore defaults the VQ path to the shipped demo recipe: tiled
        index maps + eTexTiling=ON.  VQTile=0 restores the 2.3.5 linear recipe
        for A/B.  The RGB1555 path is untouched (pixel-proven untiled).
---------------------------------------------------------------------------------------*/

#define CIF_TILE_LOG_MAX   10
#define CIF_TILE_LIN_MAX   (1 << CIF_TILE_LOG_MAX)
#define CIF_TILE_BIT10     0x400
static DWORD    GCifTileS8[CIF_TILE_LIN_MAX];
static DWORD    GCifTileT8[CIF_TILE_LIN_MAX];
static DWORD    GCifTileT8Mask[11];
static C3D_BOOL GCifTileTablesReady = 0;

// Verbatim Ati3dTile.cpp bit tables (8-bit texel branch - the branch C3D_ETF_VQ
// takes: dwAddrShift=2, dwTexelsPerDword=4, S8/T8 interleave with the documented
// "deliberate stutter steps").
static const DWORD GCifTileS8Bits[11] =
{
    0x00001, 0x00002, 0x00008, 0x00040, 0x00100, 0x00400,
    0x01000, 0x04000, 0x10000, 0x40000, 0x00000
};
static const DWORD GCifTileT8Bits[10] =
{
    0x00004, 0x00010, 0x00020, 0x00080, 0x00200, 0x00800,
    0x02000, 0x08000, 0x20000, 0x80000
};
static const DWORD GCifTileS8Mask[11] =
{
    0xFFF, 0xFFC, 0xFF8, 0xFF8, 0xFF0, 0xFE0, 0xFC0, 0xF80, 0xF00, 0xE00, 0xC00
};

static void CifTileTablesInit()
{
    INT i, j;
    DWORD BitSel;
    for( i=0; i<CIF_TILE_LIN_MAX; i++ )
    {
        GCifTileS8[i] = 0;
        GCifTileT8[i] = 0;
        BitSel = 1;
        for( j=0; j<CIF_TILE_LOG_MAX; j++ )
        {
            if( i & BitSel )
            {
                GCifTileS8[i] |= GCifTileS8Bits[j];
                GCifTileT8[i] |= GCifTileT8Bits[j];
            }
            BitSel <<= 1;
        }
    }
    for( i=0; i<11; i++ )
        GCifTileT8Mask[i] = ~(GCifTileS8Bits[i] - 1);
    GCifTileTablesReady = 1;
}

static DWORD CifTileLog2( DWORD V )
{
    DWORD R = 0;
    do { R++; V >>= 1; } while( V > 1 );
    return R;
}

// Ati3dTexture::Tile, C3D_ETF_VQ (8-bit) branch, verbatim semantics: a LINEAR
// BYTE index map in, the TILED BYTE index map out.  Dst and Src must not alias;
// both are exactly LinW*LinH bytes (VQ index maps are pow2 x pow2).
static void CifTileMap8( BYTE* Dst, const BYTE* Src, DWORD LinW, DWORD LinH )
{
    if( !GCifTileTablesReady ) CifTileTablesInit();
    DWORD LogW       = CifTileLog2( LinW );
    DWORD LogH       = CifTileLog2( LinH );
    DWORD LogSide    = (LogW < LogH) ? LogW : LogH;
    DWORD LinSide    = 1 << LogSide;
    DWORD LinWFull   = 1 << LogW;
    DWORD LinHFull   = 1 << LogH;
    DWORD TotalTexels= LinWFull * LinHFull;
    DWORD SBitMask   = LinWFull - 1;
    DWORD XBitMask   = LinSide - 1;
    DWORD HighEndShift = (LogW >= LogH) ? LogSide : 0;
    DWORD HighEndMask  = (LogW >= LogH) ? (GCifTileS8Mask[LogSide] & SBitMask)
                                        : GCifTileT8Mask[LogSide];
    DWORD bGreyCode   = ((LogW > 6) && (LogH > 5)) ? 1 : 0;
    DWORD TotalBytes  = TotalTexels;             // 8-bit texels
    const DWORD* SrcD = (const DWORD*) Src;
    DWORD*       DstD = (DWORD*) Dst;
    DWORD i;
    for( i=0; i<TotalTexels; i+=4 )              // dwTexelsPerDword = 4
    {
        DWORD Addr = GCifTileS8[(i & SBitMask) & XBitMask]
                   | GCifTileT8[(i >> LogW) & XBitMask];
        Addr |= (i & HighEndMask) << HighEndShift;
        Addr >>= 2;                              // dwAddrShift = 2 (DWORD units)
        if( bGreyCode )
        {
            // xor bit 10 into bit 9 - grey code of bits 11 and 12 (Ati3dTile.cpp).
            DWORD K = (Addr & CIF_TILE_BIT10) >> 1;
            Addr ^= K;
        }
        if( Addr < TotalBytes / 4 )
            DstD[Addr] = SrcD[i >> 2];
    }
}

// 2.3.2: bounded TCHAR copy for the staged-request key.
static void UVQ_SafeCopyKey( TCHAR* Dst, INT DstSize, const TCHAR* Src )
{
        INT i;
        for( i = 0; i + 1 < DstSize && Src[i]; i++ )
                Dst[i] = Src[i];
        Dst[i] = 0;
}

// The ring owns the keys. Buckets only narrow the case-insensitive search.
INT FCifTextureCache::VQMissBucket( const TCHAR* Key ) const
{
        DWORD Hash = 0;
        while( *Key )
        {
                DWORD C = (WORD)*Key++;
                if( C >= 'a' && C <= 'z' ) C -= 'a'-'A';
                if( C >= 128 ) C = 128; // Leave extended case folding to appStricmp.
                Hash = Hash * 33 + C;
        }
        return (Hash ^ (Hash >> 16)) & (MAX_VQ_MISS-1);
}

C3D_BOOL FCifTextureCache::FindVQMiss( const TCHAR* Key, INT Bucket ) const
{
        for( INT Slot=VQMissHead[Bucket]; Slot; Slot=VQMissLink[Slot-1] )
                if( appStricmp(VQMiss[Slot-1], Key) == 0 )
                        return 1;
        return 0;
}

C3D_BOOL FCifTextureCache::IsVQMiss( const TCHAR* Key )
{
        return VQMissNum && FindVQMiss(Key, VQMissBucket(Key));
}

void FCifTextureCache::RememberVQMiss( const TCHAR* Key )
{
        // Never index a prefix under the hash of a longer key.
        if( appStrlen(Key) >= 260 ) return;
        INT Bucket = VQMissBucket(Key);
        if( FindVQMiss(Key, Bucket) )
                return;

        INT Index = VQMissNext;
        if( VQMissNum == MAX_VQ_MISS )
        {
                // Unlink the oldest entry before reusing its slot, even if
                // the new key happens to land in the same bucket.
                WORD* Link = &VQMissHead[VQMissBucket(VQMiss[Index])];
                while( *Link && *Link != Index+1 )
                        Link = &VQMissLink[*Link-1];
                if( *Link ) *Link = VQMissLink[Index];
        }
        else
                VQMissNum++;
        UVQ_SafeCopyKey( VQMiss[Index], 260, Key );
        VQMissLink[Index] = VQMissHead[Bucket];
        VQMissHead[Bucket] = (WORD)(Index+1);
        VQMissNext = (Index+1) % MAX_VQ_MISS;
}

// Try to stage the engine texture from its UVQConv .VQT file.  CPU-only
// (no DDraw lock, no CIF call) - safe inside the 3D rendering state.
// Returns 0 when the file is missing/invalid (caller falls back to the
// proven RGB1555 conversion).
C3D_BOOL FCifTextureCache::StageTextureVQ( FCifStaged* S, FTextureInfo* Info, C3D_BOOL Masked )
{
        guard(FCifTextureCache::StageTextureVQ);
        FCifScope Timer(CZ_Stage);
        VQLookups++;
        // 2.3.4: the NoVQ experiment switch - when set, every texture goes
        // through the machine-proven RGB1555 path below.  This is the
        // decisive black-world test: if the world renders with NoVQ=1 the
        // VQ sampling path is the problem; if it stays black, the problem
        // is elsewhere (mip chains / lightmaps / geometry) and the
        // UseMipmaps=0 / UseLightmaps=0 ini switches isolate those.
        if( NoVQ )
                return 0;
        // 2.3.12: the codebook is RGB565 regardless of the display format
        // (Mandrill.vqt proof) and the index maps carry no format at all, so
        // the old 1555-desktop-only gate is gone: "0tqv" .VQTs are converted
        // at load (CifCodebook1555To565), "1tqv" .VQTs are 565-native.
        // Engine-generated textures keep their live engine bits (the
        // converter skips bParametric/bRealtime textures too).
        if( Info->bParametric || Info->bRealtime || Info->bRealtimeChanged )
        {
                VQRealtimeSkips++;
                static INT RtLogged = 0;
                if( LogSpam && RtLogged++ < 4 && Info->Texture )
                        debugf( NAME_Log, TEXT("CIFDrv VQ: engine-generated texture '%s' keeps its live bits (no .VQT lookup)"), Info->Texture->GetName() );
                return 0;
        }
        UTexture* Tex = Info->Texture;
        if( !Tex )
                return 0;
        // Ignore existing sidecars as well as new conversion exclusions.
        // A font page belongs to a Font object even in Engine.u.
        UObject* Owner = Tex->GetOuter();
        if( Owner && appStricmp(Owner->GetClass()->GetName(),TEXT("Font"))==0 )
                return 0;
        TCHAR Key[260];
        if( !CifBuildVQKey( Tex, Key, 260 ) )
        {
                VQKeyFails++;
                static INT KeyLogged = 0;
                if( LogSpam && KeyLogged++ < 8 )
                        debugf( NAME_Log, TEXT("CIFDrv VQ: key build failed for texture object '%s' (outer chain does not reach a package root - map-embedded texture?)"), Tex->GetName() );
                return 0;
        }
        UVQ_SafeCopyKey( S->Key, 260, Key );
        if( IsVQMiss( Key ) )
                return 0;
        TCHAR Path[600];          // TCHAR form - log lines only
        char  AnsiPath[1024];     // 2.3.3: ANSI form - the CreateFileA input
        if( !CifFindVQT( Key, AnsiPath, 1024, Path, 600, VQSubdir ) )
        {
                VQNoFile++;
                static INT NoFileLogged = 0;
                if( LogSpam && NoFileLogged++ < 16 )
                        debugf( NAME_Log, TEXT("CIFDrv VQ: no .VQT file for '%s' (ANSI probe of the exe directory and the current directory; run UVQConv on the game root folder)"), Key );
                RememberVQMiss( Key );
                return 0;
        }
        S->Codebook = (BYTE*) appMalloc( 2048, TEXT("CIFDrv_VQCodebook") );
        if( !S->Codebook )
                return 0;
        INT   NumLevels = 0, TW = 0, TH = 0;
        BYTE* Data = NULL;
        DWORD DataBytes = 0;
        INT   LoadReason = 0;
        C3D_BOOL HasMask = 0;
        S->bTiled = 0;
        FMipmapBase* Base = Info->NumMips > 0 ? Info->Mips[0] : NULL;
        INT WantW = Base ? Base->USize : Info->USize;
        INT WantH = Base ? Base->VSize : Info->VSize;
        if( !CifLoadVQT( AnsiPath, S->Codebook, &NumLevels, &TW, &TH,
                         S->LevelOffset, S->LevelBytes, &Data, &DataBytes, &LoadReason, VQMips, WantW, WantH, &HasMask,
                         VQTile ? &S->bTiled : NULL ) )
        {
                VQLoadFails++;
                static INT LoadLogged = 0;
                if( LoadLogged++ < 8 )
                {
                    if( LoadReason == 9 )
                        debugf( NAME_Log, TEXT("CIFDrv VQ: '%s' mip mismatch (reason 9): requested=%ix%i file=%ix%i levels=%i"), Path, WantW, WantH, TW, TH, NumLevels );
                    else
                        debugf( NAME_Error, TEXT("CIFDrv VQ: '%s' rejected by the container validator (reason %i)"), Path, (INT) LoadReason );
                }
                appFree( S->Codebook );
                S->Codebook = NULL;
                if( LoadReason <= 4 )
                        RememberVQMiss( Key );
                return 0;
        }
        if( Masked && !HasMask )
        {
                // The unmasked encoder may merge palette index zero with opaque
                // colors. Rebuild from UE data before enabling a color key.
                appFree( Data );
                appFree( S->Codebook );
                S->Codebook = NULL;
                return 0;
        }
        S->Texels          = (WORD*) Data;    // byte buffer: the index maps
        S->CacheID         = Info->CacheID;
        S->bVQ             = 1;
        S->Masked          = HasMask;
        // 2.3.4 VQ REGISTRATION MODE.  Default (VQMips=0): SINGLE-LEVEL -
        // the only VQ usage ATI ever shipped.  Evidence: the Rproex4
        // sample's own Mandrill.vqt carries bfMipMask=1 (single level) and
        // RProEx4 registers it bMipMap=FALSE; all three Knight demo .vqt
        // files are single-level too; every CIFPROBE VQ test on THIS card
        // (S8 TEXTEST, S12 ceiling: 400 registrations) registered mip=0.
        // A mip-chained VQ registration is exercised by NO sample, NO .vqt
        // file and NO probe on record - and 2.3.3 registered chains.  The
        // single-level path retains only the selected mip in system memory.
        if( VQMips )
        {
                S->bMipMapped      = (NumLevels > 1) ? 1 : 0;
                S->NumLevels       = NumLevels;
                S->BlockBytes      = DataBytes;
        }
        else
        {
                S->bMipMapped      = 0;
                S->NumLevels       = 1;
                S->BlockBytes      = CifAlignUp( S->LevelBytes[0] );
        }
        S->MaxMapXSizeLg2  = (C3D_UINT32) CifLog2Of( TW );   // TEXEL dims
        S->MaxMapYSizeLg2  = (C3D_UINT32) CifLog2Of( TH );
        // 2.3.10: the VRAM this texture would cost as RGB1555 texels -
        // the savings number the frame stats line reports (rgbK).  Index
        // maps are 1 byte per 2x2 texel block; RGB1555 is 2 bytes/texel.
        {
                INT EL = VQMips ? NumLevels : 1;
                INT E;
                INT EQ = 0;
                for( E=0; E<EL; E++ )
                {
                        INT EW = Max( 1, TW >> E );
                        INT EH = Max( 1, TH >> E );
                        EQ += EW * EH * (INT) sizeof(WORD);
                }
                S->RgbEqBytes = (DWORD) EQ;
        }
        S->ChromaKey.u32All = 0;              // black - SDK Example 2
        S->bUseChroma      = HasMask;
        S->bClampS         = (Info->UClamp > 0 && Info->UClamp < Info->USize) ? 1 : 0;
        S->bClampT         = (Info->VClamp > 0 && Info->VClamp < Info->VSize) ? 1 : 0;
        static INT VQLogged = 0;
        if( LogSpam && VQLogged++ < 8 )
                debugf( NAME_Log, TEXT("CIFDrv: VQ texture '%s' staged (%i levels, %iK index data, arena block %iK, %s%s)"),
                        Key, NumLevels, (INT)( DataBytes / 1024 ), (INT)( S->BlockBytes / 1024 ),
                        VQMips ? TEXT("mip-chained") : TEXT("single-level SDK recipe"),
                        S->bTiled ? TEXT(" + ADDRESS-TILED (Knight demo recipe)") : TEXT(" + linear (2.3.5 recipe)") );
        return 1;
        unguard;
}

/*---------------------------------------------------------------------------------------
        2.3.0 texture lifecycle: STAGE -> QUEUE -> REGISTER OUTSIDE the 3D
        rendering state (see CifTextureCache.h for the full evidence trail).
        The 2.2.5 build issued TextureReg between RenderBegin/RenderEnd -
        a sequence no SDK sample and no CIFPROBE round ever exercises - and
        the machine refused EVERY one of them (regfail ~120/frame,
        cacheK=0): no world geometry, no tiles, no HUD ever drew.
---------------------------------------------------------------------------------------*/

#define CIF_STAGE_MAX_BYTES (8u*1024u*1024u)   // staging queue cap (system RAM)

FCifStaged::FCifStaged()
{
        CacheID          = 0;
        Masked           = 0;
        bMipMapped       = 0;
        bReplaceExisting = 0;
        bVQ              = 0;
        bTiled           = 0;
        Codebook         = NULL;
        NumLevels        = 0;
        MaxMapXSizeLg2   = 0;
        MaxMapYSizeLg2   = 0;
        appMemzero( LevelOffset, sizeof(LevelOffset) );
        appMemzero( LevelBytes, sizeof(LevelBytes) );
        BlockBytes       = 0;
        RgbEqBytes       = 0;
        ChromaKey.u32All = 0;
        bUseChroma       = 0;
        bClampS          = 0;
        bClampT          = 0;
        Texels           = NULL;
        Attempts         = 0;
        Key[0]           = 0;
        Next             = NULL;
}

FCifStaged::~FCifStaged()
{
        if( Texels )
        {
                appFree( Texels );
                Texels = NULL;
        }
        if( Codebook )
        {
                appFree( Codebook );
                Codebook = NULL;
        }
}

// Convert an engine texture into display-format texels in system RAM (S).
// CPU ONLY - no DDraw lock, no CIF call: safe inside the 3D rendering state.
C3D_BOOL FCifTextureCache::StageTexture( FCifStaged* S, FTextureInfo* Info, C3D_BOOL Masked )
{
        guard(FCifTextureCache::StageTexture);
        FCifScope Timer(CZ_Stage);

        // 2.3.1: try the pre-converted VQ texture first (UVQConv output,
        // SDK ETF_VQ recipe).  CPU-only file load - safe inside the 3D
        // rendering state.  On any miss the proven RGB1555 conversion
        // below runs exactly as before.
        if( StageTextureVQ( S, Info, Masked ) )
        {
                if( StagedBytes + S->BlockBytes + 2048u <= CIF_STAGE_MAX_BYTES )
                        return 1;
                RegisterFailures++;
                return 0;
        }

        // Epic's own upload contract (u226 OpenGL.cpp SetTexture): materialize
        // the mip data BEFORE reading DataPtr - the engine's precache calls
        // arrive with lazily loaded textures whose mips are not resident yet.
        Info->Load();

        // Only the formats the engine actually delivers to render devices
        // (Epic's D3DDrv/GLDrv implement P8 and RGBA7; RGB16/RGBA8 are kept
        // as defensive paths).  TEXF_RGB8 has no engine producer and no
        // Epic-driver path - rejected so a problem would be VISIBLE in
        // "cifstats regfail" instead of guessed at.
        INT i;
        if( Info->Format != TEXF_P8 && Info->Format != TEXF_RGBA7 && Info->Format != TEXF_RGB16 && Info->Format != TEXF_RGBA8 )
        {
                RegisterFailures++;
                return 0;
        }
        if( Info->NumMips < 1 || !Info->Mips[0] || !Info->Mips[0]->DataPtr )
        {
                RegisterFailures++;
                return 0;
        }

        // Mip geometry.  CIF requires bMipMap=TRUE chains to be COMPLETE:
        // maxLog2(w0,h0)+1 levels down to 1x1 (CIF SDK "Example 8").  UE1
        // hands drivers truncated chains, so tail levels are synthesized
        // below.  With UseMipmaps=0 the base map alone is registered
        // (bMipMap=FALSE - per the SDK only apvLevels[0] is read then).
        INT MaxLg2X = (INT) CifLog2Of( Info->Mips[0]->USize );
        INT MaxLg2Y = (INT) CifLog2Of( Info->Mips[0]->VSize );
        INT MaxLg2  = Max( MaxLg2X, MaxLg2Y );
        INT RequiredLevels = MaxLg2 + 1;
        INT NumEngineMips  = Min( (INT) Info->NumMips, RequiredLevels );
        if( !UseMipmaps )
        {
                RequiredLevels = 1;
                NumEngineMips  = 1;
        }
        // apvLevels has exactly cu32MAX_TMAP_LEV slots; an oversized source
        // (beyond 1024x1024) falls back to a single-level registration
        // instead of ever overrunning the array.
        if( RequiredLevels > (INT) cu32MAX_TMAP_LEV )
        {
                RequiredLevels = 1;
                NumEngineMips  = 1;
                // Preserve the independent width and height exponents.
        }
        NumEngineMips = Min( NumEngineMips, RequiredLevels );

        // Exact level byte sizes (display format, tightly packed) and the
        // arena bytes this texture needs.  Every level START is 32-byte
        // aligned inside the block (the probe-proven chain-in-block layout,
        // GFX2 A4).
        INT LevelSize[cu32MAX_TMAP_LEV];
        DWORD NeedBytes = 0;
        for( i=0; i<RequiredLevels; i++ )
        {
                INT W = Max( 1, Info->Mips[0]->USize >> i );
                INT H = Max( 1, Info->Mips[0]->VSize >> i );
                LevelSize[i] = W * H * (INT) sizeof(WORD);
                NeedBytes += CifAlignUp( (DWORD) LevelSize[i] );
        }

        // Staging queue budget (system RAM).  A refusal is counted and the
        // texture simply retries on a later miss.
        if( StagedBytes + NeedBytes > CIF_STAGE_MAX_BYTES )
        {
                RegisterFailures++;
                return 0;
        }

        // Palette normalization table (P8 only): scale by the texture's
        // MaxColor (OpenGLDrv style), then pack into the display format -
        // identical to the proven 2.2.4 recipe.
        WORD* Pal16=PackedPalette;
        if( Info->Format == TEXF_P8 )
        {
                FColor* Src = Info->Palette;
                if( !Src )
                {
                        RegisterFailures++;
                        return 0;
                }
                FColor MaxC(255,255,255,255);
                if( Info->MaxColor ) MaxC=*Info->MaxColor;
                DWORD Scale=MaxC.R | (MaxC.G<<8) | (MaxC.B<<16);
                // Animated palettes can change in place. Compare their contents
                // and normalisation, not just the address or texture ID.
                if( !PaletteValid || PaletteScale!=Scale || memcmp(PaletteBytes,Src,sizeof(PaletteBytes)) )
                {
                        for( i=0; i<256; i++ )
                        {
                                BYTE R=CifScaleChannel(Src[i].R,MaxC.R);
                                BYTE G=CifScaleChannel(Src[i].G,MaxC.G);
                                BYTE B=CifScaleChannel(Src[i].B,MaxC.B);
                                Pal16[i]=CifPackDisplay(R,G,B,TexFormat);
                                if( i==0 )
                                {
                                        PaletteKey.r=R; PaletteKey.g=G; PaletteKey.b=B; PaletteKey.a=0;
                                }
                                else if( TexFormat==C3D_ETF_RGB1555 ) Pal16[i]|=0x8000;
                        }
                        appMemcpy(PaletteBytes,Src,sizeof(PaletteBytes));
                        PaletteScale=Scale;
                        PaletteValid=1;
                }
                S->ChromaKey=PaletteKey;
                S->bUseChroma=1;
        }
        else
        {
                S->ChromaKey.u32All = 0;
                S->bUseChroma  = 0;
        }

        // Convert every level into ONE contiguous system-RAM buffer using the
        // SAME 32-byte-aligned per-level layout the arena block will get, so
        // registration is a single memcpy of the whole block.
        if( SpareTexels && SpareBytes==NeedBytes )
        {
                S->Texels=SpareTexels;
                SpareTexels=NULL;
                SpareBytes=0;
        }
        else
        {
                for( INT slot=0;slot<3;slot++ )
                        if( ExtraBytes[slot]==NeedBytes && ExtraTexels[slot] )
                        {
                                S->Texels=ExtraTexels[slot];
                                ExtraTexels[slot]=NULL;
                                ExtraBytes[slot]=0;
                                break;
                        }
        }
        if( !S->Texels )
                S->Texels = (WORD*) appMalloc( NeedBytes, TEXT("CIFDrv_StagedTexels") );
        else if( GCifProfile.Active ) GCifProfile.BufferHits++;
        if( !S->Texels )
        {
                RegisterFailures++;
                return 0;
        }
        // Conversion writes every texel. Clear only the alignment padding.

        DWORD  RunOff  = 0;
        INT    NumDone = 0;
        for( i=0; i<RequiredLevels; i++ )
        {
                if( i > 0 )
                        RunOff = CifAlignUp( RunOff );
                INT W = Max( 1, Info->Mips[0]->USize >> i );
                INT H = Max( 1, Info->Mips[0]->VSize >> i );
                WORD* Dst = (WORD*)( (BYTE*) S->Texels + RunOff );
                S->LevelOffset[i] = RunOff;
                S->LevelBytes[i]  = (DWORD) LevelSize[i];
                if( i < NumEngineMips )
                {
                        // Engine-provided level.  A hole in the chain fails
                        // the whole texture (never hand CIF a partial chain).
                        if( !Info->Mips[i] || !Info->Mips[i]->DataPtr || Info->Mips[i]->USize != W || Info->Mips[i]->VSize != H )
                                break;
                        CifConvertMipDisplay( Info->Mips[i], Pal16, (INT) Info->Format, TexFormat, Dst,
                                (TexFormat == C3D_ETF_RGB1555) ? 1 : 0 );
                }
                else
                {
                        const INT Prev=i-1;
                        CifSynthMipDisplay( (const WORD*)((BYTE*)S->Texels+S->LevelOffset[Prev]),
                                Max(1,Info->Mips[0]->USize>>Prev), Max(1,Info->Mips[0]->VSize>>Prev),
                                Dst, TexFormat, Masked, Info->Format==TEXF_P8 ? Pal16[0] : 0 );
                }
                RunOff += (DWORD) LevelSize[i];
                DWORD Pad=CifAlignUp(RunOff)-RunOff;
                if( Pad ) appMemzero((BYTE*)S->Texels+RunOff,Pad);
                NumDone++;
        }
        if( NumDone != RequiredLevels )
        {
                // Engine chain with a hole: the staged buffer dies with S.
                RegisterFailures++;
                return 0;
        }

        S->CacheID         = Info->CacheID;
        S->Masked          = Masked;
        S->bMipMapped      = (RequiredLevels > 1) ? 1 : 0;
        S->NumLevels       = RequiredLevels;
        S->MaxMapXSizeLg2  = (C3D_UINT32) MaxLg2X;
        S->MaxMapYSizeLg2  = (C3D_UINT32) MaxLg2Y;
        S->BlockBytes      = NeedBytes;
        if( GCifProfile.Active )
        {
                GCifProfile.RgbBytes+=NeedBytes;
                if( Info->bRealtime || Info->bRealtimeChanged || Info->bParametric )
                {
                        GCifProfile.DynamicBytes+=NeedBytes;
                        if( Info->Format==TEXF_P8 ) GCifProfile.DynamicP8+=NeedBytes;
                }
        }
        S->RgbEqBytes      = NeedBytes;      // 2.3.10: RGB is its own equivalent
        S->bClampS         = (Info->UClamp > 0 && Info->UClamp < Info->USize) ? 1 : 0;
        S->bClampT         = (Info->VClamp > 0 && Info->VClamp < Info->VSize) ? 1 : 0;
        return 1;
        unguard;
}

// Queue management.
void FCifTextureCache::QueueStaged( FCifStaged* S )
{
        S->Next = NULL;
        if( StagedTail )
                StagedTail->Next = S;
        else
                StagedHead = S;
        StagedTail = S;
        StagedCount++;
        StagedBytes += S->BlockBytes + (S->bVQ ? 2048u : 0u);
}

// Unlink one staged request, fix the tail, delete it (frees the texels).
void FCifTextureCache::StageFree( FCifStaged* S )
{
        // Most releases remove the queue head. Do not rescan the whole
        // list to rediscover the tail for each successful upload.
        FCifStaged* Prev = NULL;
        FCifStaged* Item = StagedHead;
        while( Item && Item != S )
        {
                Prev = Item;
                Item = Item->Next;
        }
        if( Item )
        {
                if( Prev )
                        Prev->Next = S->Next;
                else
                        StagedHead = S->Next;
                if( StagedTail == S )
                        StagedTail = Prev;
                StagedCount--;
                StagedBytes -= S->BlockBytes + (S->bVQ ? 2048u : 0u);
                // Keep multiple upload sizes for scenes with animated
                // textures. The total spare capacity stays at 256 KiB.
                if( !S->bVQ && S->Texels && S->BlockBytes &&
                    S->BlockBytes<=256*1024-SpareBytes-ExtraBytes[0]-ExtraBytes[1]-ExtraBytes[2] )
                {
                        if( !SpareTexels )
                        {
                                SpareTexels=S->Texels;
                                SpareBytes=S->BlockBytes;
                                S->Texels=NULL;
                        }
                        else
                                for( INT slot=0;slot<3;slot++ )
                                        if( !ExtraTexels[slot] )
                                        {
                                                ExtraTexels[slot]=S->Texels;
                                                ExtraBytes[slot]=S->BlockBytes;
                                                S->Texels=NULL;
                                                break;
                                        }
                }
        }
        delete S;
}

// Scan for an already-queued request.  A texture whose arena
// block does not fit must NOT be re-staged every frame (that would burn
// CPU converting the same mip chain over and over); the queued copy keeps
// retrying via ProcessStaged() instead.
FCifStaged* FCifTextureCache::FindStaged( QWORD CacheID )
{
        for( FCifStaged* S = StagedHead; S; S = S->Next )
                if( S->CacheID == CacheID )
                        return S;
        return NULL;
}

// Copy staged texels into the arena and register with CIF.  LEGAL ONLY
// OUTSIDE the 3D rendering state - ProcessStaged() enforces that.
C3D_BOOL FCifTextureCache::RegisterStaged( FCifStaged* S, FCifTexture* Replace )
{
        guard(FCifTextureCache::RegisterStaged);
        FCifScope Timer(CZ_Register);
        if( !Arena || !DDraw )
        {
                RegisterFailures++;
                return 0;
        }
        if( (!S->bVQ || !VQPlace) && S->BlockBytes > ArenaBytes )
        {
                RegisterFailures++;
                return 0;
        }
        FlushPending();
        if( MaxCacheMB > 0 && S->BlockBytes > (DWORD)MaxCacheMB * 1048576u )
        {
                RegisterFailures++;
                return 0;
        }
        DWORD Off=CIF_VRAM_NONE;
        if( Replace )
        {
                // ProcessStaged has ended rendering. Do not write even a single
                // byte until the driver releases the old RGB registration.
                if( InFrame || Replace->CacheID!=S->CacheID || Replace->bVQ || S->bVQ ||
                    Replace->bTexPlaced || Replace->hTXPal || !Replace->hTX ||
                    !Replace->BlockBytes || Replace->BlockBytes!=S->BlockBytes )
                        return 0;
                if( FCifApi::TextureUnreg(Replace->hTX)!=C3D_EC_OK )
                {
                        RegisterFailures++;
                        return 0; // Leave old handle, lookup and budget intact for retry.
                }
                Replace->hTX=NULL;
                Off=Replace->BlockOffset;
                // Keep the cache slot and hash link across a same-size RGB refresh.
                // The old registration is gone. On failure destroy the entry
                // exactly once, returning its original block and budget.
                if( GCifProfile.Active ) GCifProfile.ReusedBlocks++;
        }
        else
        {
                EvictOld( (INT) S->BlockBytes );
                if( (MaxCacheMB > 0 && TotalBytes + (INT)S->BlockBytes > MaxCacheMB * 1048576)
                    || (NumTextures >= MaxTextures && !EvictOne()) )
                {
                        RegisterFailures++;
                        return 0;
                }
        }

        // 2.3.10 VQ placement mode (VQPlace=1): the level pointers come
        // from per-level 8bpp DDSCAPS_TEXTURE surfaces - the Rproex4
        // vqlib.cpp recipe, i.e. the SDK's own placement, never exercised
        // by any earlier CIFDrv revision (every 2.3.x registered VQ index
        // maps from the OFFSCREENPLAIN arena; only RGB1555 arena fetches
        // are machine-proven - probe GFX1 14a/14b).  On ANY refusal the
        // texture falls through to the arena recipe below and logs it.
        C3D_BOOL bPlaced = 0;
        LPDIRECTDRAWSURFACE PlacedSurf[cu32MAX_TMAP_LEV];
        void* PlacedPtr[cu32MAX_TMAP_LEV];
        void* Locked = NULL;
        // The shared arena needs no per-level surface bookkeeping. Skip
        // placement entirely if the last index map would be below 2x2.
        if( S->bVQ && VQPlace
        &&  S->MaxMapXSizeLg2 >= (C3D_UINT32)(S->NumLevels + 1)
        &&  S->MaxMapYSizeLg2 >= (C3D_UINT32)(S->NumLevels + 1) )
        {
                appMemzero( PlacedSurf, sizeof(PlacedSurf) );
                appMemzero( PlacedPtr, sizeof(PlacedPtr) );
                bPlaced = 1;
                INT PL = 0;
                for( PL=0; PL<S->NumLevels; PL++ )
                {
                        // Index dims of level PL - the same derivation the
                        // 2.3.6 tiler uses (texel/2 per Rproex4), verified
                        // against the staged level bytes.
                        if( S->MaxMapXSizeLg2 < (C3D_UINT32)(PL + 2)
                        ||  S->MaxMapYSizeLg2 < (C3D_UINT32)(PL + 2) )
                        {
                                bPlaced = 0;      // below the 2x2 index floor
                                break;
                        }
                        DWORD IW = 1 << (S->MaxMapXSizeLg2 - 1 - PL);
                        DWORD IH = 1 << (S->MaxMapYSizeLg2 - 1 - PL);
                        if( IW * IH != S->LevelBytes[PL] )
                        {
                                bPlaced = 0;      // geometry mismatch - arena
                                break;
                        }
                        PlacedSurf[PL] = DDraw->CreateTextureVram( IW, IH, &PlacedPtr[PL] );
                        if( !PlacedSurf[PL] )
                        {
                                bPlaced = 0;      // DirectDraw refused - arena
                                break;
                        }
                        appMemcpy( PlacedPtr[PL],
                                (BYTE*)S->Texels + S->LevelOffset[PL], S->LevelBytes[PL] );
                        DDraw->UnlockSurface( PlacedSurf[PL] );
                }
                if( !bPlaced )
                {
                        INT P2;
                        for( P2=0; P2<cu32MAX_TMAP_LEV; P2++ )
                        {
                                if( PlacedSurf[P2] )
                                {
                                        PlacedSurf[P2]->Release();
                                        PlacedSurf[P2] = NULL;
                                        PlacedPtr[P2]  = NULL;
                                }
                        }
                        static INT PlacedLogged = 0;
                        if( PlacedLogged++ < 8 )
                                debugf( NAME_Log, TEXT("CIFDrv VQ: DDSCAPS_TEXTURE placement refused for '%s' (level %i) - the arena recipe registers it instead"),
                                        S->Key[0] ? S->Key : TEXT("<no VQ key>"), (INT) PL );
                }
        }

        if( !bPlaced )
        {
        // Make room exactly like the proven recipe: budget rule first, then
        // LRU eviction until the block fits.
        if( Off==CIF_VRAM_NONE ) Off = Alloc( S->BlockBytes );
        while( Off == CIF_VRAM_NONE && S->BlockBytes <= ArenaBytes && EvictOne(1) )
                Off = Alloc( S->BlockBytes );
        if( Off == CIF_VRAM_NONE )
        {
                RegisterFailures++;
                static INT AllocLogged = 0;
                if( AllocLogged++ < 8 )
                        debugf( NAME_Error, TEXT("CIFDrv: arena exhausted for '%s' (vq=%i, block %iK, cache %iK of %iK, %i live) - registration refused, stays queued (silent in 2.3.4)"),
                                S->Key[0] ? S->Key : TEXT("<rgb1555>"), (INT) S->bVQ,
                                (INT)( S->BlockBytes / 1024 ), (INT)( TotalBytes / 1024 ),
                                (INT)( ArenaBytes / 1024 ), (INT) NumTextures );
                return 0;                    // stays queued; retried later
        }

        // ONE arena Lock for the whole upload, then TextureReg with
        // lpSurface-derived pointers - the exact probe-proven sequence
        // (GFX1 14a; GFX2 A1 arena sub-allocation; GFX2 A4 chain-in-block).
        DWORD Pitch  = 0;
        if( !DDraw->LockSurface( Arena, &Locked, &Pitch ) )
        {
                if( Replace ) DestroyTexture( Replace );
                else Release( Off, S->BlockBytes );
                RegisterFailures++;
                static INT LockLogged = 0;
                if( LockLogged++ < 4 )
                        debugf( NAME_Error, TEXT("CIFDrv: arena Lock refused at registration (cache %i) - silent in 2.3.4"),
                                (INT) S->CacheID );
                return 0;
        }
        appMemcpy( (BYTE*) Locked + Off, S->Texels, S->BlockBytes );
        DDraw->UnlockSurface( Arena );
        }

        FCifTexture* Tex = Replace ? Replace : new FCifTexture();
        Tex->CacheID    = S->CacheID;
        Tex->bMipMapped = S->bMipMapped;
        Tex->NumLevels  = S->NumLevels;
        appMemcpy( Tex->LevelOffset, S->LevelOffset, sizeof(Tex->LevelOffset) );
        appMemcpy( Tex->LevelBytes,  S->LevelBytes,  sizeof(Tex->LevelBytes) );
        Tex->ChromaKey  = S->ChromaKey;
        Tex->bUseChroma = S->bUseChroma;
        UVQ_SafeCopyKey( Tex->Name, 64, S->Key );   // 2.3.5 diagnostics

        // 2.3.1: VQ codebook palette, created OUTSIDE the 3D state
        // exactly like every texture registration (Rproex4
        // LoadVQTexture order: palette first, then TextureReg).
        if( S->bVQ )
        {
                C3D_HTXPAL Pal = NULL;
                // Keep the same address through TexturePaletteDestroy. On a
                // failed registration the staged request retains ownership.
                C3D_EC pec = FCifApi::TexturePaletteCreate( C3D_ECI_TMAP_VQ, S->Codebook, &Pal );
                if( pec != C3D_EC_OK || !Pal )
                {
                        if( S->Attempts >= 7 && S->Key[0] )
                                RememberVQMiss( S->Key );
                        static INT PalLogged = 0;
                        if( PalLogged++ < 8 )
                                debugf( NAME_Error, TEXT("CIFDrv: VQ TexturePaletteCreate refused (ec=%i)"), (INT) pec );
                        if( bPlaced )
                        {
                                INT P;
                                for( P=0; P<S->NumLevels; P++ )
                                        PlacedSurf[P]->Release();
                        }
                        else
                                Release( Off, S->BlockBytes );
                        delete Tex;
                        RegisterFailures++;
                        return 0;
                }
                Tex->hTXPal = Pal;
                Tex->bVQ    = 1;
                VQCount++;
        }

        // Register as the DISPLAY format - pointers are arena addresses
        // (lpSurface + block offset + level offset).
        C3D_TMAP Tmap;
        appMemzero( &Tmap, sizeof(Tmap) );
        Tmap.u32Size          = sizeof(Tmap);
        Tmap.bMipMap          = Tex->bMipMapped;
        Tmap.u32MaxMapXSizeLg2= S->MaxMapXSizeLg2;
        Tmap.u32MaxMapYSizeLg2= S->MaxMapYSizeLg2;
        Tmap.eTexFormat       = S->bVQ ? C3D_ETF_VQ : TexFormat;
        Tmap.clrTexChromaKey  = Tex->ChromaKey;
        Tmap.htxpalTexPalette = S->bVQ ? Tex->hTXPal : NULL;
        Tmap.bClampS          = S->bClampS;
        Tmap.bClampT          = S->bClampT;
        Tmap.bAlphaBlend      = 0;
        // 2.3.6: tiled VQ index maps register eTexTiling=ON - the Knight demo's
        // shipped default (TexAddrTiling=TRUE, Ati3dCIFx.cpp).  The linear
        // fallback (VQTile=0) and every RGB1555 texture stay DEFAULT.
        Tmap.eTexTiling       = (S->bVQ && S->bTiled) ? C3D_ETEXTILE_ON : C3D_ETEXTILE_DEFAULT;
        for( INT i=0; i<(INT) cu32MAX_TMAP_LEV; i++ )
        {
                if( i < Tex->NumLevels )
                        Tmap.apvLevels[i] = bPlaced ? (C3D_PVOID) PlacedPtr[i]
                                : (C3D_PVOID)( (BYTE*) Locked + Off + Tex->LevelOffset[i] );
                else if( S->bVQ && Tex->bMipMapped && Tex->NumLevels >= 2 )
                        // 2.3.4 mip-chained VQ: fill the tail with the
                        // SECOND-TO-LAST level, exactly what Rproex4's
                        // LoadVQTexture does ("fill the rest of the avp
                        // levels up" -> ddsd[dwLoops-2]).
                        Tmap.apvLevels[i] = bPlaced ? (C3D_PVOID) PlacedPtr[Tex->NumLevels - 2]
                                : (C3D_PVOID)( (BYTE*) Locked + Off + Tex->LevelOffset[Tex->NumLevels - 2] );
                else
                        // 2.3.4 single-level VQ (bMipMap=FALSE): tail slots
                        // stay NULL.  SDK header: "For the case of
                        // bMipMap == FALSE the array contains one valid
                        // element (the first) and the rest are ignored."
                        // Rproex4 with a single-level .vqt does the same
                        // (its ZeroMemory + mask==1 path never fills them).
                        Tmap.apvLevels[i] = NULL;
        }

        C3D_EC reg;
        {
                FCifScope RegTimer(CZ_Register,CC_Register);
                reg=FCifApi::TextureReg( &Tmap, &Tex->hTX );
        }
        if( reg != C3D_EC_OK || !Tex->hTX )
        {
                // The refusal reason goes to Unreal.log (throttled) - an
                // unseen failure mode is how 2.2.5 shipped.
                if( S->bVQ && S->Attempts >= 7 && S->Key[0] )
                        RememberVQMiss( S->Key );
                static INT RegLogged = 0;
                if( RegLogged++ < 8 )
#if CIFDRV_ENGINE == 2
                        debugf( NAME_Error, TEXT("CIFDrv UT: TextureReg refused ec=%i cache=%i vq=%i bytes=%i"), (INT)reg, (INT)S->CacheID, (INT)S->bVQ, (INT)S->BlockBytes );
#else
                        debugf( NAME_Error, TEXT("CIFDrv: TextureReg refused (ec=%i, %i registration failures total) - the texture stays queued and retries outside the frame"), (INT)reg, (INT)RegisterFailures );
#endif
                FCifApi::LogError( "CIFDrv: TextureReg failed" );
                if( Replace )
                {
                        Replace->hTX=NULL;
                        DestroyTexture( Replace );
                        return 0;
                }
#if CIFDRV_ENGINE == 2
                // Registration failed, so only the successful palette create
                // owns a handle. Keep its original backing store on refusal.
                Tex->hTX = NULL;
                if( Tex->hTXPal && !ReleaseHandles( Tex ) )
                {
                        Tex->Retired = 1;
                        Tex->Codebook = S->Codebook;
                        Textures[NumTextures++] = Tex;
                        // A queued draw must restage on its next use.
                        S->Codebook = NULL;
                        Tex = NULL;
                }
#else
                if( Tex->hTXPal )
                {
                        FCifApi::TexturePaletteDestroy( Tex->hTXPal );
                        Tex->hTXPal = NULL;
                }
#endif
#if CIFDRV_ENGINE == 2
                if( Tex && Tex->bVQ )
#else
                if( Tex->bVQ )
#endif
                {
                        if( VQCount > 0 )
                                VQCount--;
                        Tex->bVQ = 0;
                }
                if( bPlaced )
                {
                        INT P3;
                        for( P3=0; P3<cu32MAX_TMAP_LEV; P3++ )
                        {
                                if( PlacedSurf[P3] )
                                {
                                        PlacedSurf[P3]->Release();
                                        PlacedSurf[P3] = NULL;
                                }
                        }
                }
                else
                {
                        Release( Off, S->BlockBytes );
                }
                delete Tex;
                RegisterFailures++;
                return 0;
        }

        if( bPlaced )
        {
                // Placed mode: the level surfaces ARE the storage - no
                // arena block.  The budget charge stays so the LRU/budget
                // machinery sees placed VRAM too (evicting a placed
                // texture releases its surfaces via UnregisterTexture).
                INT P4;
                for( P4=0; P4<S->NumLevels; P4++ )
                        Tex->TexSurf[P4] = PlacedSurf[P4];
                Tex->bTexPlaced  = 1;
        }
        else
        {
                Tex->BlockOffset = Off;
                Tex->BlockBytes  = S->BlockBytes;
        }
        if( S->bVQ )
        {
                Tex->Codebook = S->Codebook;
                S->Codebook = NULL;
        }
        if( Replace )
        {
                TotalRgbEqBytes += (INT)S->RgbEqBytes - (INT)Tex->RgbEqBytes;
                Tex->RgbEqBytes=S->RgbEqBytes;
                Tex->LastFrame=CurrentFrame;
                RegOK++;
                if( GCifProfile.Active ) GCifProfile.Refreshes++;
                return 1;
        }
        Tex->TotalBytes  = (INT) S->BlockBytes;
        TotalBytes += (INT) S->BlockBytes;
        Tex->RgbEqBytes  = S->RgbEqBytes;
        TotalRgbEqBytes += (INT) S->RgbEqBytes;
        RegOK++;
        if( Tex->bVQ )
                VQRegOK++;
        Tex->LastFrame  = CurrentFrame;
        Textures[NumTextures++] = Tex;
        InsertHash( Tex );
        // 2.3.10: the FIRST successful registration names its placement in
        // Unreal.log unconditionally - a run of any length shows the verdict.
        static INT FirstOKLogged = 0;
        if( FirstOKLogged++ < 2 )
                debugf( NAME_Log, TEXT("CIFDrv: TextureReg OK for '%s' (vq=%i, placement=%s)"),
                        Tex->Name[0] ? Tex->Name : TEXT("<unnamed>"), (INT) Tex->bVQ,
                        Tex->bTexPlaced ? TEXT("DDSCAPS_TEXTURE (Rproex4)") : TEXT("arena") );
        return 1;
        unguard;
}

// Register every staged texture.  The device calls this OUTSIDE the 3D
// rendering state (in Lock(), before RenderBegin; and in Unlock(), after
// RenderEnd).  No-op inside the frame.
void FCifTextureCache::ProcessStaged()
{
        guard(FCifTextureCache::ProcessStaged);
        if( InFrame )
                return;
        INT Remaining = StagedCount;
        while( StagedHead && Remaining-- > 0 )
        {
                FCifStaged* S = StagedHead;
                FCifTexture* Live = Find( S->CacheID );
                if( Live && !S->bReplaceExisting )
                {
                        // Registered meanwhile (an immediate registration won
                        // the race): the staged copy is redundant.
                        StageFree( S );
                        continue;
                }
                FCifTexture* Replace=NULL;
                if( Live && S->bReplaceExisting )
                {
                        // An ordinary realtime rebuild can discard its old registration.
                        FlushPending();
                        if( Live->bVQ && !Live->bUseChroma && S->Masked && !S->bVQ )
                        {
                                // A masked draw needs the original palette index zero.
                                // Build 2628 can fault at the next RenderBegin if we
                                // destroy the VQ registration during this transition.
                                // Retire it from lookup, but keep the palette and texels
                                // counted and owned by the LRU until eviction or flush.
                                UnlinkHash( Live );
                                debugf(NAME_Log,TEXT("CIFDrv: retaining opaque VQ while registering masked RGB for %s"),Live->Name);
                        }
                        else if( !Live->bVQ && !S->bVQ && Live->BlockBytes==S->BlockBytes )
                                Replace=Live;
                        else DestroyTexture( Live );
                }
                if( !RegisterStaged( S, Replace ) )
                {
#if CIFDRV_ENGINE == 2
                        if( S->bVQ && !S->Codebook )
                        {
                                StageFree( S );
                                continue;
                        }
#endif
                        S->Attempts++;
                        if( S->Attempts >= 8 )
                        {
                                RegisterFailures++;
                                static INT GiveUpLogged = 0;
                                if( GiveUpLogged++ < 8 )
                                        debugf( NAME_Error, TEXT("CIFDrv: texture '%s' (vq=%i) dropped after 8 registration attempts - live %iK, arena %iK, block %iK; retry on next use"),
                                                S->Key[0] ? S->Key : TEXT("<no VQ key>"), (INT) S->bVQ,
                                                (INT)( TotalBytes / 1024 ), (INT)( ArenaBytes / 1024 ),
                                                (INT)( S->BlockBytes / 1024 ) );
                                StageFree( S );   // give up on this request
                                continue;
                        }
                        // Retry once per pass and let smaller uploads through.
                        if( S != StagedTail )
                        {
                                StagedHead = S->Next;
                                StagedTail->Next = S;
                                StagedTail = S;
                                S->Next = NULL;
                        }
                        continue;
                }
                StageFree( S );
        }
        unguard;
}

#if CIFDRV_ENGINE == 2
void FCifTextureCache::ReportPrecache()
{
        if( Warm.Reported != Warm.Requests )
        {
                debugf( NAME_Log, TEXT("CIFDrv UT precache totals: requests=%i resident=%i skipped=%i noVQ=%i full=%i uploaded=%i failed=%i releaseErrors=%i liveK=%i staged=%i limited=%i"),
                        Warm.Requests, Warm.Resident, Warm.Skipped, Warm.Missing, Warm.Full,
                        Warm.Uploaded, Warm.Failed, Warm.ReleaseErrors, TotalBytes/1024, StagedCount, Warm.Limited );
                Warm.Reported = Warm.Requests;
        }
        Warm.Probes = 0;
        Warm.Paused = 0;
}

void FCifTextureCache::Precache( FTextureInfo* Info, C3D_BOOL Masked )
{
        guard(FCifTextureCache::Precache);
        ++Warm.Requests;
        if( !Info || !Info->CacheID || InFrame || !Arena || NoVQ || Info->bParametric
            || Info->bRealtime || Info->bRealtimeChanged || StagedHead || Warm.Paused )
        {
                ++Warm.Skipped;
                return;
        }
        // Never replace a live handle, refresh its age or consume a queued draw.
        if( Find( Info->CacheID ) )
        {
                ++Warm.Resident;
                return;
        }
        // A single menu can request thousands of textures before the next Lock.
        // Keep half the effective cache for demand draws and bound disk probes
        // even when every file is missing or too large for the remaining space.
        DWORD Budget = ArenaBytes;
        if( MaxCacheMB > 0 && (DWORD)MaxCacheMB * 1048576u < Budget )
                Budget = (DWORD)MaxCacheMB * 1048576u;
        Budget /= 2;
        if( NumTextures >= MaxTextures || (DWORD)TotalBytes >= Budget || !NumRanges )
        {
                ++Warm.Full;
                return;
        }
        if( Warm.Probes >= 64 )
        {
                ++Warm.Limited;
                return;
        }
        ++Warm.Probes;
        if( LogSpam || Warm.Requests == 1 || !(Warm.Requests & 63) )
                debugf( NAME_Log, TEXT("CIFDrv UT precache request=%i cache=%i format=%i size=%ix%i mask=%i liveK=%i"),
                        Warm.Requests, (INT)Info->CacheID, (INT)Info->Format, Info->USize,
                        Info->VSize, (INT)Masked, TotalBytes/1024 );
        // Only warm preconverted data. Never force UE to load a lazy mip or
        // expand it to RGB here. Draw-time misses retain the normal fallback.
        FCifStaged S;
        if( !StageTextureVQ( &S, Info, Masked ) )
        {
                ++Warm.Missing;
                return;
        }
        // Reserve room even for the arena fallback if separate placement fails.
        // This also prevents RegisterStaged from needing an eviction.
        if( S.BlockBytes > Budget - TotalBytes || !CanFit( S.BlockBytes ) )
        {
                ++Warm.Full;
                return;
        }
        if( LogSpam )
                debugf( NAME_Log, TEXT("CIFDrv UT precache registering %s bytes=%i"), S.Key, (INT)S.BlockBytes );
        if( !RegisterStaged( &S ) )
        {
                ++Warm.Failed;
                Warm.Paused = 1;
                debugf( NAME_Error, TEXT("CIFDrv UT precache paused until next frame: %s bytes=%i liveK=%i"),
                        S.Key, (INT)S.BlockBytes, TotalBytes/1024 );
                return;
        }
        FCifTexture* Tex = Find( S.CacheID );
        if( Tex ) Tex->Speculative = 1;
        ++Warm.Uploaded;
        unguard;
}

#endif
FCifTexture* FCifTextureCache::GetTexture( FTextureInfo* Info, C3D_BOOL Masked )
{
        guard(FCifTextureCache::GetTexture);
        FCifScope Timer(CZ_Lookup);
        if( !Info || Info->CacheID == 0 )
                return NULL;

        FCifTexture* Tex = Find( Info->CacheID );
#if CIFDRV_ENGINE == 2
        if( Tex ) Tex->Speculative = 0;
#endif
        C3D_BOOL NeedMask = Tex && Tex->bVQ && Masked && !Tex->bUseChroma;
        if( Tex && (Info->bRealtimeChanged || NeedMask) )
        {
                // A precache request for the masked variant must use the
                // same deferred lifetime as an in-frame mask transition.
                if( InFrame || NeedMask )
                {
                        // 2.3.0: NEVER destroy or register inside the 3D
                        // rendering state.  Stage the rebuilt data; the
                        // device's ProcessStaged() swaps it in after
                        // RenderEnd.  The old handle remains valid until RenderEnd.
                        if( Arena && !FindStaged( Info->CacheID ) )
                        {
                                FCifStaged* S = new FCifStaged();
                                if( StageTexture( S, Info, Masked ) )
                                {
                                        Info->bRealtimeChanged = 0;
                                        S->bReplaceExisting = 1;
                                        QueueStaged( S );
                                }
                                else
                                        delete S;
                        }
                        Tex->LastFrame = CurrentFrame;
                        return NeedMask ? NULL : Tex;
                }
                // Outside the frame (precache / between frames): swap now.
                FlushPending();
                DestroyTexture( Tex );
                Tex = NULL;
        }
        if( !Tex )
        {
                if( !Arena )
                {
                        RegisterFailures++;
                        return NULL;
                }
                // 2.3.0: a request for this texture may already be
                // queued (arena transiently full) - never stage a
                // duplicate copy; the queued entry retries via
                // ProcessStaged() with LRU eviction.
                if( FindStaged( Info->CacheID ) )
                        return NULL;
                FCifStaged* S = new FCifStaged();
                if( !StageTexture( S, Info, Masked ) )
                {
                        delete S;
                        return NULL;
                }
                Info->bRealtimeChanged = 0;
                if( InFrame )
                {
                        // Mid-frame miss: stage only.  The device registers
                        // this before the NEXT frame's RenderBegin (one
                        // frame of first-use latency, invisible in play).
                        QueueStaged( S );
                        return NULL;
                }
                // Outside the frame: register NOW, exactly like Epic's own
                // PrecacheTexture uploads in place (u226 OpenGL.cpp).  If
                // the arena is momentarily full the entry stays queued and
                // ProcessStaged() retries with LRU eviction.
                if( !RegisterStaged( S ) )
                {
#if CIFDRV_ENGINE == 2
                        if( S->bVQ && !S->Codebook )
                        {
                                delete S;
                                return NULL;
                        }
#endif
                        QueueStaged( S );
                        return NULL;
                }
                StageFree( S );
                Tex = Find( Info->CacheID );
                if( !Tex )
                        return NULL;
        }
        Tex->LastFrame = CurrentFrame;
        return Tex;
        unguard;
}

/*---------------------------------------------------------------------------------------
        The End.
---------------------------------------------------------------------------------------*/
