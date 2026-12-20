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

struct FCifProfiler
{
        FCifTicks Last, Cycles[CZ_Count];
        int Enabled, Active, Frames;
        ECifZone Current;

        void Clear()
        {
                Frames = 0;
                for( int i=0; i<CZ_Count; i++ ) Cycles[i] = 0;
        }
        void Configure( int Requested, int HasTSC )
        {
                Enabled = Requested && HasTSC;
                Active = 0;
                Current = CZ_Outside;
                Clear();
        }
        void Switch( ECifZone Next )
        {
                FCifTicks Now = CIF_READ_TSC();
                if( Now >= Last )
                        Cycles[Current] += Now-Last;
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
        FCifScope( ECifZone Zone )
        {
                Previous = GCifProfile.Active ? GCifProfile.Current : CZ_Count;
                if( Previous != CZ_Count ) GCifProfile.Switch(Zone);
        }
        ~FCifScope()
        {
                if( Previous != CZ_Count ) GCifProfile.Switch(Previous);
        }
};

// Use only as a complete call or a condition. The temporary restores
// the enclosing category at the end of the full expression.
#define CIF_TIMED(Zone,Call) (FCifScope(Zone), (Call))
#endif
