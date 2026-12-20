"""Exercise the actual Unlock path with deterministic RenderEnd and Flip outcomes."""
from pathlib import Path
from subprocess import run
r=Path('Src/CifRender.cpp').read_text('latin1')
i=r.index('void UCIFRenderDevice::Unlock( UBOOL Blit )')
code='''#include <assert.h>
#define guard(x)
#define unguard
#define C3D_EC_OK 0
#define TEXT(x) x
typedef int UBOOL;
typedef int INT;
enum {NAME_Log,NAME_Error};
typedef int C3D_BOOL;
typedef void* C3D_HTX;
#define NULL 0
enum {C3D_ERS_TMAP_EN=1,C3D_ERS_TMAP_SELECT};
int logs,errors,failEnd,step;
void debugf(int level,const char*,...){if(level==NAME_Log)logs++;else errors++;}
struct FCifApi {static int RenderEnd(){assert(step==2);step=0;return failEnd;}};
struct UCIFRenderDevice {
    int StatCifErrs,bFrameActive,bFrameDrawn,bHardwareReady,UseVSync,Presented,FlipFailures,FrameCounter;
    struct Cache {int uploads; void SetInFrame(int){} void ProcessStaged(){uploads++;}} TexCache;
    struct DD {int calls,fail; int Flip(int){calls++;return !fail;}} DDraw;
    int Recording; void SubmitFrame(){assert(0);} void SaveCapture(){}
    void FlushBatch(){}
    void CifSetState(int op,void* value){
        assert(op==++step);
        if(op==C3D_ERS_TMAP_EN) assert(!*(C3D_BOOL*)value);
        else assert(!*(C3D_HTX*)value);
    }
    void Unlock(UBOOL);
    void frame(int blit){bFrameActive=bFrameDrawn=bHardwareReady=1;FrameCounter++;Unlock(blit);}
};
'''+r[i:r.index('\n}',i)+2]+'''
int main(){
    UCIFRenderDevice d={0};
    failEnd=1;d.frame(1);
    assert(d.StatCifErrs==1 && !d.DDraw.calls && !d.TexCache.uploads && !logs);
    failEnd=0;d.frame(0);assert(!d.DDraw.calls && !logs);
    d.DDraw.fail=1;d.frame(1);assert(d.FlipFailures==1 && errors==1 && !logs && !d.Presented);
    d.DDraw.fail=0;d.frame(1);d.frame(1);
    assert(d.Presented==2 && logs==1 && d.DDraw.calls==3 && !d.bFrameDrawn);
    return 0;
}
'''
Path('present.cpp').write_text(code)
run(['cl','/nologo','/MT','/O2','present.cpp'],check=True)
run([str(Path('present.exe').resolve())],check=True)
print('RenderEnd, flip failure and first presentation checks passed')
