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
        FCifScope World(CZ_World);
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
    assert(P.Average(CZ_Outside)==12 && P.Average(CZ_Frame)==5);
    assert(P.Average(CZ_World)==9 && P.Average(CZ_Begin)==7);
    P.Clear();
    Now += 42;
    assert(P.Frame(1));
    assert(P.Average(CZ_Outside)==42 && !P.Average(CZ_Frame));
    puts("Exclusive cycle timings and CPU gating passed");
    return 0;
}
