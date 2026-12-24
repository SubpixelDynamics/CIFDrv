#ifndef CIF_PROFILE_H
#define CIF_PROFILE_H

// CIF rendering is single-threaded. A transition charges time exclusively
// to the current category, including the gaps between renderer callbacks.
enum ECifZone
{
        CZ_Outside, CZ_Frame, CZ_World, CZ_Fog, CZ_Actors, CZ_Tiles,
        CZ_Light, CZ_FogSample, CZ_Lookup, CZ_Stage, CZ_Register,
        CZ_Color, CZ_Back, CZ_Depth, CZ_Setup, CZ_State, CZ_Prim, CZ_Begin, CZ_End, CZ_Flip, CZ_Count
};

typedef unsigned __int64 FCifTicks;

#ifndef CIF_READ_TSC
static __forceinline FCifTicks CifReadTSC()
{
        FCifTicks Value;
        __asm
        {
                rdtsc
                mov dword ptr Value, eax
                mov dword ptr Value+4, edx
        }
        return Value;
}
#define CIF_READ_TSC CifReadTSC
#endif

// Subsets of the existing exclusive zones. Reuse their timestamps.
enum ECifCall { CC_Small, CC_Large, CC_Strip, CC_Bind, CC_State, CC_End, CC_Register, CC_Unbind, CC_Reset, CC_Count };
enum ECifPass { CP_Other, CP_World, CP_Actors, CP_Fog, CP_Tiles, CP_Depth, CP_Mixed, CP_Count };
struct FCifCallStats
{
        FCifTicks Total, Peak;
        unsigned Calls, Vertices;
        void Add( FCifTicks Delta, unsigned N )
        {
                Total+=Delta;
                if( Delta>Peak ) Peak=Delta;
                Calls++;
                Vertices+=N;
        }
};

struct FCifProfiler
{
        FCifTicks Last, Cycles[CZ_Count];
        FCifCallStats Detail[CC_Count], Passes[CP_Count], Large[CP_Count];
        ECifPass Pass, BatchPass;
        unsigned CleanDepth, HudDepth, Refreshes;
        ECifPass Source() const
        {
                return Current==CZ_World ? CP_World : Current==CZ_Fog ? CP_Fog :
                       Current==CZ_Actors ? CP_Actors : Current==CZ_Tiles ? CP_Tiles : CP_Other;
        }
        FCifTicks Gaps[CZ_Count];
        FCifTicks TilePrimTicks;
        unsigned BufferHits, TileReuse, FlatSamples;
        unsigned Tested, Hidden, NoSamples, DepthRanges, RangeFallbacks, KeptStates;
        unsigned TileLists, TileCount, EmptyFog, DynamicP8, EarlyFills, DeferredFills;
        unsigned NativeTiles, SkippedStates, DepthQuads, Merged, SharedPoints, ReusedBlocks, RgbBytes, DynamicBytes;
        int Enabled, Active, Frames;
        ECifZone Current;

        void Clear()
        {
                Frames = 0;
                TilePrimTicks = 0;
                BufferHits = TileReuse = FlatSamples = 0;
                Tested = Hidden = NoSamples = DepthRanges = RangeFallbacks = KeptStates = 0;
                TileLists = TileCount = EmptyFog = DynamicP8 = EarlyFills = DeferredFills = 0;
                NativeTiles = SkippedStates = DepthQuads = Merged = SharedPoints = ReusedBlocks = RgbBytes = DynamicBytes = 0;
                FCifCallStats Empty = {0};
                Pass=BatchPass=CP_Other;
                CleanDepth=HudDepth=Refreshes=0;
                for( int p=0; p<CP_Count; p++ ) Passes[p]=Large[p]=Empty;
                for( int j=0; j<CC_Count; j++ ) Detail[j] = Empty;
                for( int i=0; i<CZ_Count; i++ ) Cycles[i] = Gaps[i] = 0;
        }
        void Configure( int Requested, int HasTSC )
        {
                Enabled = Requested && HasTSC;
                Active = 0;
                Current = CZ_Outside;
                Clear();
        }
        void Switch( ECifZone Next, ECifCall Call=CC_Count, unsigned Vertices=0 )
        {
                FCifTicks Now = CIF_READ_TSC();
                if( Now >= Last )
                {
                        FCifTicks Delta = Now-Last;
                        Cycles[Current] += Delta;
                        if( Current==CZ_Outside ) Gaps[Next]+=Delta;
                        if( Call!=CC_Count )
                        {
                                Detail[Call].Add(Delta,Vertices);
                                if( Call==CC_Reset ) Detail[CC_End].Add(Delta,0);
                                if( Current==CZ_Prim )
                                {
                                        Passes[Pass].Add(Delta,Vertices);
                                        if( Call==CC_Large ) Large[Pass].Add(Delta,Vertices);
                                }
                        }
                }
                else
                        Clear();
                Current = Next;
                Last = Now;
        }
        int Frame( int Interval )
        {
                if( !Enabled ) return 0;
                if( !Active )
                {
                        Last = CIF_READ_TSC();
                        Active = 1;
                        return 0;
                }
                Switch(CZ_Outside);
                return ++Frames >= Interval;
        }
        int Average( ECifZone Zone ) const
        {
                return (int)(Cycles[Zone] / (unsigned)Frames);
        }
};

extern FCifProfiler GCifProfile;

struct FCifScope
{
        ECifZone Previous;
        ECifCall Call;
        unsigned Vertices;
        FCifScope( ECifZone Zone, ECifCall InCall=CC_Count, unsigned N=0 )
        : Call(Zone==CZ_End && InCall==CC_Count ? CC_End : InCall), Vertices(N)
        {
                Previous = GCifProfile.Active ? GCifProfile.Current : CZ_Count;
                if( Previous != CZ_Count ) GCifProfile.Switch(Zone);
        }
        ~FCifScope()
        {
                if( Previous != CZ_Count ) GCifProfile.Switch(Previous,Call,Vertices);
        }
};

// Use only as a complete call or a condition. The temporary restores
// the enclosing category at the end of the full expression.
#define CIF_TIMED(Zone,Call) (FCifScope(Zone), (Call))
#endif
