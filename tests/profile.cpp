#include <assert.h>
#include <stdio.h>

static unsigned __int64 Now;
static int Reads;
static unsigned __int64 FakeClock() { ++Reads; return Now; }
#define CIF_READ_TSC FakeClock
#include "CifProfile.h"

FCifProfiler GCifProfile;

static int Fail()
{
    Now += 7;
    return -1;
}

static void Submit()
{
    FCifScope Frame(CZ_Frame);
    Now += 3;
    {
        FCifScope World(CZ_Prim,CC_Small,6);
        Now += 9;
    }
    if (CIF_TIMED(CZ_Begin, Fail()) < 0)
    {
        Now += 2;
        return;
    }
    assert(0);
}

int main()
{
    FCifProfiler& P = GCifProfile;
    for (int i=0; i<2; ++i)
    {
        P.Configure(i,!i);
        assert(!P.Frame(2));
        Submit();
        assert(!Reads);
    }
    P.Configure(1,1);
    Now = 0xfffffffeu;
    assert(!P.Frame(2));
    Submit();
    Now += 11;
    assert(!P.Frame(2));
    Submit();
    Now += 13;
    assert(P.Frame(2));
    assert(P.Gaps[CZ_Outside]==24);
    assert(P.Average(CZ_Outside)==12 && P.Average(CZ_Frame)==5);
    assert(P.Average(CZ_Prim)==9 && P.Average(CZ_Begin)==7);
    const FCifCallStats& d=P.Detail[CC_Small];
    assert(d.Calls==2 && d.Total==18 && d.Peak==9 && d.Vertices==12);
    P.TilePrimTicks=9;
    P.BufferHits=P.TileReuse=P.FlatSamples=P.DepthRanges=P.RangeFallbacks=P.KeptStates=1;
    P.EarlyFills=P.DeferredFills=P.Tested=P.Hidden=P.NoSamples=P.EmptyFog=P.DynamicP8=P.TileCount=P.TileLists=1;
    P.Clear();
    assert(!P.BufferHits && !P.TileReuse && !P.FlatSamples && !P.DepthRanges && !P.RangeFallbacks && !P.KeptStates);
    assert(!P.EarlyFills && !P.DeferredFills);
    assert(!P.Tested && !P.Hidden && !P.NoSamples && !P.TilePrimTicks && !P.EmptyFog && !P.DynamicP8 && !P.TileCount && !P.TileLists);
    assert(!d.Calls && !d.Total && !d.Peak && !d.Vertices);
    Now += 32;
    { FCifScope Actors(CZ_Actors); Now+=5; }
    Now += 10;
    assert(P.Frame(1));
    assert(P.Gaps[CZ_Outside]==10 && P.Gaps[CZ_Actors]==32);
    assert(P.Average(CZ_Outside)==42 && !P.Average(CZ_Frame));
    P.Clear();
    P.Pass=CP_Actors;
    { FCifScope List(CZ_Prim,CC_Large,12); Now+=10; }
    P.Pass=CP_Tiles;
    { FCifScope Tile(CZ_Prim,CC_Small,6); Now+=4; }
    { FCifScope Internal(CZ_End,CC_Reset); Now+=3; }
    { FCifScope Final(CZ_End); Now+=9; }
    assert(P.Passes[CP_Actors].Total==10 && P.Large[CP_Actors].Vertices==12);
    assert(P.Passes[CP_Tiles].Total==4 && !P.Large[CP_Tiles].Calls && P.Cycles[CZ_Prim]==14);
    assert(P.Detail[CC_Reset].Total==3 && P.Detail[CC_End].Total==12 && P.Cycles[CZ_End]==12);
    P.Clear();
    assert(!P.Passes[CP_Actors].Calls && !P.Large[CP_Actors].Total);
    puts("Exclusive cycle timings and CPU gating passed");
    return 0;
}
