#ifndef _CIF_TEXTURE_CACHE_H_
#define _CIF_TEXTURE_CACHE_H_

// Texture residency and upload queue for the Rage Pro.
// The driver retains pointers into local video memory. A live texture owns
// its arena block or per-level surfaces and, for VQ, its palette storage.
// See RENDERING.md for the upload, replacement and eviction rules.

#include "CifApi.h"

// Forward declarations from the UE1 SDK headers (included by CIFDrv.h).
struct FTextureInfo;
class  FCifDDraw;

// The cache hands this to the device before every DirectDraw Lock of the
// texture arena and before every TextureUnreg, so the device can flush its
// pending CIF primitive batch (the chip must not be mid-batch over memory we
// are about to lock, free or re-fill).
typedef void (*FCifCacheFlushFn)( void* Context );

class FCifTexture
{
public:
        QWORD        CacheID;
        C3D_HTX      hTX;
        C3D_HTXPAL   hTXPal;         // 2.3.1: VQ codebook palette (bVQ)
        BYTE*        Codebook;       // Owns the staged palette after a successful VQ registration.
        C3D_BOOL     bVQ;            // 2.3.1: registered as C3D_ETF_VQ
        C3D_BOOL     bMipMapped;
        INT          NumLevels;
        DWORD        LevelOffset[cu32MAX_TMAP_LEV]; // byte offset of each level
                                                    // inside the VRAM block
        DWORD        LevelBytes[cu32MAX_TMAP_LEV];  // tight size of each level
        DWORD        BlockOffset;                   // arena block base (bytes)
        DWORD        BlockBytes;                    // allocated size (aligned)
        C3D_BOOL     bTexPlaced;     // 2.3.10: levels live in per-level DDSCAPS_TEXTURE
                                     // surfaces (VQPlace=1); no arena block is held
        LPDIRECTDRAWSURFACE TexSurf[cu32MAX_TMAP_LEV]; // 2.3.10: per-level surfaces
        DWORD        RgbEqBytes;     // 2.3.10: RGB1555-equivalent VRAM cost (stats)
        INT          TotalBytes;                    // VRAM bytes charged to the
                                                    // cache budget (= BlockBytes)
#if CIFDRV_ENGINE == 2
        C3D_BOOL     Speculative;
        C3D_BOOL     Retired;
#endif
        DWORD        LastFrame;
        C3D_COLOR    ChromaKey;
        C3D_BOOL     bUseChroma;
        TCHAR        Name[64];       // 2.3.5: VQ key copy for diagnostics
        FCifTexture* HashNext;       // hash-bucket chain link (internal)

        FCifTexture();
        ~FCifTexture();
};

// 2.3.0: one staged (converted, not yet registered) texture request.  The
// texels live in system RAM; ProcessStaged() copies them into the arena and
// registers them outside the 3D rendering state.
struct FCifStaged
{
        QWORD        CacheID;
        C3D_BOOL     Masked;
        C3D_BOOL     bMipMapped;
        C3D_BOOL     bReplaceExisting;   // realtime-changed rebuild: the live
                                         // texture is destroyed before this one
                                         // registers (outside the 3D state)
        C3D_BOOL     bVQ;                // 2.3.1: staged from a .VQT file;
                                         // Texels then holds INDEX MAP BYTES
                                         // and Codebook the 2 KB codebook
        BYTE*        Codebook;           // 256 x 4 codebook words (UVQConv 2.2-2.5
                                         // files are 1555-packed; the driver converts
                                         // them to the 565 hardware format at load)
        C3D_BOOL     bTiled;             // 2.3.6: index maps staged ADDRESS-TILED
                                         // (Knight demo recipe); registration
                                         // then uses eTexTiling = ON
        INT          NumLevels;
        C3D_UINT32   MaxMapXSizeLg2;
        C3D_UINT32   MaxMapYSizeLg2;
        DWORD        LevelOffset[cu32MAX_TMAP_LEV]; // within Texels (== arena layout)
        DWORD        LevelBytes[cu32MAX_TMAP_LEV];
        DWORD        BlockBytes;         // aligned arena bytes needed
        DWORD        RgbEqBytes;         // 2.3.10: RGB1555-equivalent cost (stats)
        C3D_COLOR    ChromaKey;
        C3D_BOOL     bUseChroma;
        C3D_BOOL     bClampS;
        C3D_BOOL     bClampT;
        WORD*        Texels;             // contiguous converted chain (system RAM)
        INT          Attempts;           // registration attempts (drop after 8)
        TCHAR        Key[260];           // 2.3.2: VQ key ("" for the RGB1555 path)
                                         // - names the request in Unreal.log when
                                         // registration finally gives up
        FCifStaged*  Next;
        FCifStaged();
        ~FCifStaged();
};

class FCifTextureCache
{
public:
        FCifTextureCache();
        ~FCifTextureCache();

        // Called by the device on startup/shutdown (SetRes path).  InDDraw
        // must stay alive for the cache's lifetime; InDisplayPixelFormat is
        // the target's C3D_EPIXFMT (C3D_EPF_RGB565 or C3D_EPF_RGB1555).
        C3D_BOOL Init( INT InMaxCacheMB, INT InUseMipmaps, INT InNoVQ, INT InVQMips,
                       INT InVQTile,
                       FCifDDraw* InDDraw, C3D_UINT32 InDisplayPixelFormat,
                       FCifCacheFlushFn InFlushFn, void* InFlushContext );
        void     Exit();

        // Frame counter for LRU accounting.
#if CIFDRV_ENGINE == 2
        void     Precache( FTextureInfo* Info, C3D_BOOL Masked );
        void     ReportPrecache();
#endif
        void     SetFrame( DWORD Frame ) { CurrentFrame = Frame; }

        // 2.3.0: the device brackets the 3D rendering state.  While InFrame
        // the cache NEVER locks the arena and never calls TextureReg/Unreg -
        // misses stage instead (see the 2.3.0 block above).
        void     SetInFrame( C3D_BOOL B ) { InFrame = B; }

        // Register every staged texture.  MUST be called OUTSIDE the 3D
        // rendering state (the device calls it in Lock() before RenderBegin
        // and in Unlock() after RenderEnd).  No-op while InFrame.
        void     ProcessStaged();

        // Number of requests waiting in the staging queue (stats).
        INT      GetStagedCount() { return StagedCount; }

        // DirectDraw surfaces were lost and restored (alt-tab, mode change):
        // the arena contents and every registered pointer are gone.  Drop all
        // registrations and re-learn the arena address; textures re-register
        // lazily on the next draw that uses them.
        void     OnSurfacesRestored();

        // Look up (and register on first use) an engine texture.
        // Masked selects chroma-key registration.
        // Returns NULL on failure (texture will be skipped by the caller).
        // NOTE: in-frame draw paths go through the device's AcquireTexture()
        // first, which flushes pending CIF work BEFORE a realtime-changed
        // texture is destroyed here (TextureUnreg frees texture memory the
        // hardware may still be sampling).
        FCifTexture* GetTexture( FTextureInfo* Info, C3D_BOOL Masked );

        // O(1) lookup without registering (used by AcquireTexture to detect
        // realtime-changed textures before the frame draws them).
        FCifTexture* FindTexture( QWORD CacheID );

        // Completely remove one entry: array slot, hash chain, CIF
        // registration, arena block, object.  Public: the device calls it
        // after flushing its CIF state.
        void     DestroyTexture( FCifTexture* Tex );

        // Drop everything.
        void     UnregisterAll();


        INT      GetPlacedBytes()
        {
                INT Bytes = 0;
                for( INT i=0; i<NumTextures; i++ )
                        if( Textures[i]->bTexPlaced )
                                Bytes += Textures[i]->TotalBytes;
                return Bytes;
        }
        INT      GetTotalBytes()       { return TotalBytes; }  // VRAM in use
        INT      GetArenaBytes()       { return (INT) ArenaBytes; }
        INT      GetTextureCount()     { return Textures ? NumTextures : 0; }
        INT      GetRegisterFailures() { return RegisterFailures; }
        // 2.3.10: outcome counters for the frame stats line - regok names
        // the registration verdict, rgbK the RGB1555-equivalent VRAM cost
        // of everything live (cacheK vs rgbK IS the savings answer).
        INT      GetVQRegOK()          { return VQRegOK; }
        INT      GetEvictions()        { return Evictions; }
        INT      GetRegOK()            { return RegOK; }
        INT      GetRgbEqBytes()       { return TotalRgbEqBytes; }
        // 2.3.10 setters - deliberately NOT Init parameters (re-churning
        // the Init declaration/call/definition triple is what produced
        // the C2511 of 2.3.8); the device calls these in SetRes after Init.
        void     SetVQPlace( INT B )   { VQPlace = B; }
        void     SetLogSpam( INT B )   { LogSpam = B; }
        INT      GetVQCount()          { return VQCount; }     // 2.3.1: live VQ textures
        // 2.3.2: VQ lookup diagnostics.  The frame stats line carries these
        // so a run with (vq=0) names its own failure point in Unreal.log.
        INT      GetVQLookups()        { return VQLookups; }   // StageTextureVQ calls
        INT      GetVQNoFile()         { return VQNoFile; }    // key built, no .VQT on disk
        INT      GetVQLoadFails()      { return VQLoadFails; } // .VQT found but rejected
        INT      GetVQKeyFails()       { return VQKeyFails; }  // key not buildable
        INT      GetVQRealtimeSkips()  { return VQRealtimeSkips; }
        C3D_BOOL HeapReady()           { return Arena != NULL; }

private:
        // --- VRAM arena (one local-video-memory DirectDraw surface) ---
        struct FCifRange
        {
                DWORD Offset;
                DWORD Bytes;
        };
        C3D_BOOL CreateArena( DWORD TryBytes );
        DWORD    Alloc( DWORD Bytes );       // first fit; 0xFFFFFFFF = full
        void     Release( DWORD Offset, DWORD Bytes );
#if CIFDRV_ENGINE == 2
        struct FPrecacheStats
        {
                INT Requests, Resident, Skipped, Missing, Full, Uploaded, Failed, Reported, ReleaseErrors;
                INT Probes, Limited;
                C3D_BOOL Paused;
        } Warm;
        C3D_BOOL ReleaseHandles( FCifTexture* Tex );
#endif
        C3D_BOOL CanFit( DWORD Bytes );
        void     ResetRanges( DWORD Bytes );  // arena = one free range
        void     RangeInsert( DWORD Offset, DWORD Bytes );
        void     RangeRemove( INT Index );

        FCifTexture* Find( QWORD CacheID );  // O(1) hash-bucket lookup
        // 2.3.0 texture lifecycle (replaces the direct mid-frame
        // RegisterTexture): StageTexture converts an engine texture into
        // display-format texels in system RAM (CPU only - safe mid-frame);
        // RegisterStaged copies staged texels into the arena and issues
        // TextureReg (legal ONLY outside the 3D rendering state).
        C3D_BOOL     StageTexture( FCifStaged* S, FTextureInfo* Info, C3D_BOOL Masked );
        C3D_BOOL     RegisterStaged( FCifStaged* S, FCifTexture* Replace=NULL );
        FCifStaged*  FindStaged( QWORD CacheID );   // queued-request lookup
        void         QueueStaged( FCifStaged* S );
        void         StageFree( FCifStaged* S );
        void         UnregisterTexture( FCifTexture* Tex );
        void         EvictOld( INT BytesNeeded );   // budget-driven (2.2.3 rule)
        C3D_BOOL     EvictOne( C3D_BOOL ArenaOnly = 0 );                    // alloc-failure path
        void         InsertHash( FCifTexture* Tex );
        void         UnlinkHash( FCifTexture* Tex );
        void         FlushPending();

        FCifTexture** Textures;
        INT           NumTextures;
        INT           MaxTextures;
        INT           TotalBytes;
        INT           TotalRgbEqBytes; // 2.3.10: RGB-equivalent bytes, live textures
        INT           MaxCacheMB;      // 0 = unlimited (DDraw refusals evict)
        INT           UseMipmaps;
        INT           NoVQ;            // 2.3.4: 1 = the VQ path is OFF (experiment)
        INT           VQMips;          // 2.3.4: 1 = mip-chained VQ (experiment);
                                       // 0 = SINGLE-LEVEL VQ (SDK recipe)
        INT           VQSubdir;        // System\VQ contains converted textures.
        INT           VQTile;          // 2.3.6: 1 = stage VQ index maps ADDRESS-TILED
                                       // and register eTexTiling=ON (the Knight demo
                                       // shipped default, TexAddrTiling=TRUE);
                                       // 0 = the 2.3.5 linear recipe (DEFAULT)
        INT           VQPlace;         // 2.3.10: 1 = VQ index maps register from
                                       // per-level DDSCAPS_TEXTURE surfaces (the
                                       // Rproex4/Knight placement - the one SDK
                                       // recipe difference never tested before);
                                       // 0 = the OFFSCREENPLAIN arena (default)
        INT           LogSpam;         // 2.3.10: 1 = per-texture NAME_Log lines
                                       // return (default 0; the stats line and
                                       // the throttled NAME_Error lines stay)
        DWORD         CurrentFrame;
        INT           RegisterFailures;
        INT           Evictions, VQRegOK;
        INT           RegOK;           // 2.3.10: successful TextureReg calls
        INT           VQCount;         // 2.3.1: live VQ registrations
        INT           VQLookups;       // 2.3.2: StageTextureVQ invocations
        INT           VQKeyFails;      // 2.3.2: outer-chain key not buildable
        INT           VQNoFile;        // 2.3.2: key built, .VQT file absent
        INT           VQLoadFails;     // 2.3.2: .VQT present but rejected
        INT           VQRealtimeSkips; // 2.3.2: engine-generated textures
        FCifTexture** HashBuckets;   // CacheID -> texture lookup (O(1))
        INT           HashSize;

        // 2.3.1 VQ negative cache: keys whose .VQT file is known missing
        // (avoids a filesystem probe per draw for every uncovered texture).
        // 2.3.2: 64 entries thrashed during precache (hundreds of distinct
        // keys miss once each) - 512 covers a full-game miss set.
        enum { MAX_VQ_MISS = 512 };
        TCHAR         VQMiss[MAX_VQ_MISS][260];
        // One-based slot links so zero is an empty chain.
        WORD          VQMissHead[MAX_VQ_MISS];
        WORD          VQMissLink[MAX_VQ_MISS];
        INT           VQMissNum;
        INT           VQMissNext;

        // 2.3.1 VQ staging: build the "package.texture" key from the
        // engine texture object (GetOuter walk), load + validate
        // <key>.VQT, and fill the staged request (CPU only - safe
        // mid-frame).
        C3D_BOOL     StageTextureVQ( FCifStaged* S, FTextureInfo* Info, C3D_BOOL Masked );
        INT          VQMissBucket( const TCHAR* Key ) const;
        C3D_BOOL     FindVQMiss( const TCHAR* Key, INT Bucket ) const;
        void         RememberVQMiss( const TCHAR* Key );
        C3D_BOOL     IsVQMiss( const TCHAR* Key );

        FCifDDraw*         DDraw;        // owner of the DirectDraw object
        // 2.3.0 staging queue (system RAM; drained outside the 3D state).
        // Only CPU staging memory is reusable after the upload completes.
        WORD*               SpareTexels;
        DWORD               SpareBytes;
        WORD*               ExtraTexels[3];
        DWORD               ExtraBytes[3];
        BYTE                PaletteBytes[256*sizeof(FColor)];
        WORD                PackedPalette[256];
        C3D_COLOR           PaletteKey;
        DWORD               PaletteScale;
        C3D_BOOL            PaletteValid;
        FCifTexture*        LastFound;
        FCifStaged*        StagedHead;
        FCifStaged*        StagedTail;
        INT                StagedCount;
        DWORD              StagedBytes;
        C3D_BOOL           InFrame;
        C3D_UINT32         DisplayFormat;// C3D_ETF_* matching the target
        C3D_ETEXFMT        TexFormat;    // C3D_ETF_RGB1555 or C3D_ETF_RGB565
        FCifCacheFlushFn   FlushFn;      // device "flush pending batch" hook
        void*              FlushContext;

        LPDIRECTDRAWSURFACE Arena;     // the texture heap surface
        DWORD               ArenaBytes;// usable linear bytes from ArenaPtr
        // Free-range list: sorted by offset, coalesced neighbors.  A plain
        // dynamic array - the allocator must not depend on engine template
        // semantics, and a fragmented arena never exceeds one range per
        // live texture plus one.
        FCifRange*          Ranges;
        INT                 NumRanges;
        INT                 MaxRanges;
};

#endif // _CIF_TEXTURE_CACHE_H_
