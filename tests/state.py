"""Compile the production state setters against a counting fake CIF context."""
from pathlib import Path
from subprocess import run
d=Path('.')
h=(d/'Inc/CIFDrv.h').read_text('latin1')
r=(d/'Src/CifRender.cpp').read_text('latin1')
code='''#include <windows.h>
#include <assert.h>
#include "CifApi.h"
struct UCIFRenderDevice {
    int StatTexSwitches,FlipZ,calls,flushes,fail,bHasZBuffer;
    void FlushBatch(){flushes++;}
    void ResetBatchState();
    C3D_EC CifSetState(C3D_ERSID,void*){calls++;return (C3D_EC)fail;}
'''
code+=h[h.index('void     SetFilter'):h.index('// 2.3.11 draw-side')]
code+=h[h.index('// Cached CIF render states'):h.index('} State;')+8]+'\n};\n'
code+=r[r.index('enum ECifCachedGroup'):r.index('void UCIFRenderDevice::SetPolyBlend')]
code+='''
int main(){
    UCIFRenderDevice d={0};
    d.ResetBatchState();
    d.SetShade(C3D_ESH_SOLID);
    d.SetShade(C3D_ESH_SOLID);
    assert(d.calls==1 && d.flushes==2);
    d.fail=1;
    d.SetBlend(C3D_EASRC_ONE,C3D_EADST_ZERO);
    d.fail=0;
    d.SetBlend(C3D_EASRC_ONE,C3D_EADST_ZERO);
    d.SetBlend(C3D_EASRC_ONE,C3D_EADST_ZERO);
    assert(d.calls==5);
    d.ResetBatchState();
    d.SetShade(C3D_ESH_SOLID);
    assert(d.calls==6);
    d.SetZMode(C3D_EZCMP_LEQUAL,C3D_EZMODE_TESTON_WRITEZ);
    assert(d.calls==6);
    d.bHasZBuffer=1;
    d.FlipZ=1;
    d.SetZMode(C3D_EZCMP_LEQUAL,C3D_EZMODE_TESTON);
    assert(d.State.ZCmp==C3D_EZCMP_GEQUAL);
    int before=d.calls;
    d.SetZMode(C3D_EZCMP_LEQUAL,C3D_EZMODE_TESTON_WRITEZ);
    assert(d.calls==before+1);
    d.SetBlend(C3D_EASRC_ONE,C3D_EADST_ZERO);
    d.SetBlend(C3D_EASRC_ONE,C3D_EADST_ONE);
    assert(d.calls==before+4);
    int count=d.calls;
    d.SetTMapEnable(1,(C3D_HTX)1);
    d.SetTMapEnable(1,(C3D_HTX)2);
    d.SetTMapEnable(1,(C3D_HTX)2);
    assert(d.calls==count+3);
    d.SetTMapEnable(0,NULL);assert(d.calls==count+4);
    assert(d.State.TMapHandle==(C3D_HTX)2 && !d.State.TMapEnable);
    d.SetTMapEnable(1,(C3D_HTX)2);assert(d.calls==count+5);
    d.SetTMapEnable(0,NULL);
    d.SetTMapEnable(1,(C3D_HTX)3);assert(d.calls==count+8);
    d.fail=1;d.SetTMapEnable(0,NULL);d.fail=0;
    d.SetTMapEnable(1,(C3D_HTX)3);assert(d.calls==count+11);
    return 0;
}
'''
Path('state.cpp').write_text(code)
run(['cl','/nologo','/MT','/I'+str(d/'Inc'),'state.cpp'],check=True)
run([str(Path('state.exe').resolve())],check=True)
print('Render state checks passed')
