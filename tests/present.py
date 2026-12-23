"""Exercise the actual Unlock and DirectDraw Present paths with fake surfaces."""
from pathlib import Path
from subprocess import run
r=Path('Src/CifRender.cpp').read_text('latin1')
dd=Path('Src/CifDDraw.cpp').read_text('latin1')
fill=dd[dd.index('C3D_BOOL FCifDDraw::ColorFill('):dd.index('C3D_BOOL FCifDDraw::DepthFillZ(')]
present=dd[dd.index('C3D_BOOL FCifDDraw::Present('):dd.index('C3D_BOOL FCifDDraw::Recover()')]
assert 'SetOptionDefaults( 1 );' in r
assert 'UseBlitPresent     = Enabled;' in r
assert r.index('CifCfgBool( TEXT("UseBlitPresent")') < r.index('if( !InitHardware( NewX, NewY ) )')
i=r.index('void UCIFRenderDevice::Unlock( UBOOL Blit )')
code='''#include <assert.h>
#include "CifProfile.h"
FCifProfiler GCifProfile;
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
typedef unsigned long DWORD;
typedef int HRESULT;
enum {DD_OK=0, DDERR_SURFACELOST=-1, DDERR_UNSUPPORTED=-2, DDERR_NOBLTHW=-3,
      DDBLT_WAIT=1, DDFLIP_WAIT=2, DDFLIP_NOVSYNC=4};
#define SUCCEEDED(x) ((x)>=0)
#define FAILED(x) ((x)<0)
#include <string.h>
#define appMemzero(p,n) memset(p,0,n)
enum { DDBLT_COLORFILL=8, DDGFS_ISFLIPDONE=2 };
struct DDBLTFX {DWORD dwSize,dwFillColor;};
struct Surface {
    int status,checks,clears;
    HRESULT GetFlipStatus(DWORD mode){assert(mode==DDGFS_ISFLIPDONE); checks++; return status;}
    int flips,blits,flags,flipResult,blitResult;
    Surface* source;
    HRESULT Flip(void* target,int f){
        assert(!target); flags=f; flips++; return flipResult;
    }
    HRESULT Blt(void* dst,Surface* src,void* rect,int f,void* fx){
        if(f&DDBLT_COLORFILL){
            DDBLTFX* fill=(DDBLTFX*)fx;
            assert(!src && !dst && !rect && fill->dwSize==sizeof(*fill) && fill->dwFillColor==123);
            clears++; flags=f; return blitResult;
        }
        assert(!dst && !rect && !fx && f==DDBLT_WAIT);
        source=src; blits++; return blitResult;
    }
};
struct FCifDDraw {
    Surface *Primary,*Back;
    int bBlitPresent,recoveries;
    int UsesBlit() const {return bBlitPresent;}
    void Recover(){recoveries++;}
    C3D_BOOL Present(C3D_BOOL);
    C3D_BOOL ColorFill(DWORD,C3D_BOOL=0);
};
'''+fill+present+'''
struct UCIFRenderDevice {
    int StatCifErrs,bFrameActive,bFrameDrawn,bHardwareReady,UseVSync,Presented,FlipFailures,FrameCounter;
    struct Cache {int uploads; void SetInFrame(int){} void ProcessStaged(){uploads++;}} TexCache;
    FCifDDraw DDraw;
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
    Surface front={0},back={0};
    d.DDraw.Primary=&front; d.DDraw.Back=&back;
    front.status=-4;
    assert(!d.DDraw.ColorFill(123,1) && !back.clears);
    assert(d.DDraw.ColorFill(123) && back.flags==(DDBLT_COLORFILL|DDBLT_WAIT));
    front.status=DD_OK;
    back.blitResult=-4;
    assert(!d.DDraw.ColorFill(123,1) && back.flags==DDBLT_COLORFILL);
    back.blitResult=DD_OK;
    assert(d.DDraw.ColorFill(123,1) && back.clears==3 && front.checks==3);
    d.DDraw.bBlitPresent=1;
    front.status=-4;
    assert(d.DDraw.ColorFill(123,1) && front.checks==3);
    back.blitResult=DDERR_SURFACELOST;
    assert(!d.DDraw.ColorFill(123,1) && !d.DDraw.recoveries);
    assert(!d.DDraw.ColorFill(123) && d.DDraw.recoveries==1 && back.clears==7);
    back.blitResult=front.status=d.DDraw.recoveries=d.DDraw.bBlitPresent=0;
    failEnd=1;d.frame(1);
    assert(d.StatCifErrs==1 && !front.flips && !d.TexCache.uploads && !logs);
    failEnd=0;d.frame(0);assert(!front.flips && !logs);
    front.flipResult=-4;d.frame(1);assert(d.FlipFailures==1 && errors==1 && !logs && !d.Presented);
    front.flipResult=0;d.UseVSync=1;d.frame(1);d.frame(1);
    assert(d.Presented==2 && logs==1 && front.flips==3 && !d.bFrameDrawn);
    assert(front.flags==DDFLIP_WAIT && !front.blits);
    d.DDraw.bBlitPresent=1;
    d.frame(0);assert(!front.blits);
    d.frame(1);assert(front.blits==1 && front.source==&back && d.Presented==3 && front.flips==3);
    front.blitResult=DDERR_SURFACELOST;
    d.frame(1);assert(d.DDraw.recoveries==1 && front.flips==3 && d.Presented==3);
    assert(d.DDraw.UsesBlit() && d.FlipFailures==2);
    front.blitResult=DDERR_UNSUPPORTED;
    d.UseVSync=0;d.frame(1);
    assert(!d.DDraw.UsesBlit() && front.flips==4 && front.blits==3 && d.Presented==4);
    assert(front.flags==(DDFLIP_WAIT|DDFLIP_NOVSYNC));
    d.frame(1);assert(front.blits==3 && front.flips==5 && d.Presented==5);
    d.DDraw.bBlitPresent=1;front.blitResult=DDERR_NOBLTHW;front.flipResult=DDERR_SURFACELOST;
    d.frame(1);assert(d.DDraw.recoveries==2 && d.Presented==5 && d.FlipFailures==3);
    return 0;
}
'''
Path('present.cpp').write_text(code)
run(['cl','/nologo','/MT','/O2','/IInc','present.cpp'],check=True)
run([str(Path('present.exe').resolve())],check=True)
print('RenderEnd, flip flags, blit presentation, fallback and surface loss passed')
