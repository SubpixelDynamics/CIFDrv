"""Run the actual DirectDraw recovery method against fake surfaces."""
from pathlib import Path
from subprocess import run
r=Path('Src/CifDDraw.cpp').read_text('latin1')
code='''#include <windows.h>
#include <assert.h>
#include <string.h>
typedef unsigned C3D_BOOL;
#define appMemzero(p,n) memset(p,0,n)
#define DDERR_SURFACELOST E_FAIL
#define DDLOCK_SURFACEMEMORYPTR 0
#define DDLOCK_WAIT 1
struct DDSURFACEDESC {DWORD dwSize;void* lpSurface;LONG lPitch;};
struct Surface {
    int lost,failRestore,failLock,failUnlock,restores;
    HRESULT IsLost(){return lost?DDERR_SURFACELOST:S_OK;}
    HRESULT Restore(){restores++;if(failRestore)return E_FAIL;lost=0;return S_OK;}
    HRESULT Lock(void*,DDSURFACEDESC* d,DWORD,void*){
        if(failLock || lost)return E_FAIL;
        d->lpSurface=this;d->lPitch=1280;return S_OK;
    }
    HRESULT Unlock(void*){return failUnlock?E_FAIL:S_OK;}
};
struct FCifDDraw {
    Surface *Primary,*Back,*ZSurf;
    void* ZPtr;
    DWORD ZPitchPixels,bRestored;
    C3D_BOOL Recover();
};
'''
code+=r[r.index('C3D_BOOL FCifDDraw::Recover()'):r.index('HRESULT WINAPI FCifDDraw::EnumModesCallback')]
code+='''
int main(){
    Surface p={0},b={0},z={0};
    FCifDDraw d={&p,&b,&z,&p,320,0};
    z.lost=z.failRestore=1;
    assert(!d.Recover() && !d.ZPtr && !d.ZPitchPixels && d.bRestored);
    z.failRestore=0;z.failLock=1;
    assert(!d.Recover() && !d.ZPtr);
    z.failLock=0;z.failUnlock=1;
    assert(!d.Recover() && !d.ZPtr);
    z.failUnlock=0;
    assert(d.Recover() && d.ZPtr==&z && d.ZPitchPixels==640 && !b.restores);
    p.failRestore=1;
    assert(!d.Recover() && !d.ZPtr);
    p.failRestore=0;d.ZSurf=NULL;
    assert(d.Recover() && !d.ZPtr);
    return 0;
}
'''
Path('restore.cpp').write_text(code)
run(['cl','/nologo','/MT','restore.cpp'],check=True)
run([str(Path('restore.exe').resolve())],check=True)
print('Surface recovery checks passed')
