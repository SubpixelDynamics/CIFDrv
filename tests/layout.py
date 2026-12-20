"""Run DirectDraw back-buffer access against 16-bit layouts and malformed locks."""
from pathlib import Path
from subprocess import run
s=Path('Src/CifDDraw.cpp').read_text('latin1')
code=r'''
#include <windows.h>
#include <assert.h>
#define DDERR_SURFACELOST E_ABORT
#define DDLOCK_SURFACEMEMORYPTR 0
#define DDLOCK_WAIT 0
#define appMemzero(p,n) memset(p,0,n)
#define debugf ignore
enum {NAME_Error};
void ignore(int,const char*,...){}
struct DDSURFACEDESC {DWORD dwSize;void* lpSurface;LONG lPitch;DWORD dwWidth,dwHeight;};
struct Fake {
 DDSURFACEDESC desc;
 int locked;
 HRESULT Lock(void*,DDSURFACEDESC* d,DWORD,void*){assert(!locked);locked=1;*d=desc;return S_OK;}
 HRESULT Unlock(void*){assert(locked);locked=0;return S_OK;}
};
struct FCifDDraw {
 Fake *Back,*ZSurf;
 void* ZPtr;
 DWORD Width,Height;
 bool Recover(){return false;}
 void* LockBack(DWORD&);
 void UnlockBack();
};
'''+s[s.index('void* FCifDDraw::LockBack'):s.index('// DDBLT_COLORFILL the back')]+r'''
int main(){
 Fake f={0};FCifDDraw d={&f,NULL,NULL,400,300};DWORD pitch=123;
 f.desc.lpSurface=&f;f.desc.lPitch=832;f.desc.dwWidth=400;f.desc.dwHeight=300;
 assert(d.LockBack(pitch)==&f && pitch==416);d.UnlockBack();
 for(int i=0;i<6;i++){
  f.desc.lPitch=i==0?-1:i==1?799:i==2?801:800;
  f.desc.dwWidth=i==3?399:400;f.desc.dwHeight=i==4?299:300;
  if(i==5)f.desc.lpSurface=NULL;
  assert(!d.LockBack(pitch) && !pitch && !f.locked);
 }
 return 0;
}
'''
Path('layout.cpp').write_text(code)
run(['cl','/nologo','/O2','/MT','layout.cpp'],check=True)
run([str(Path('layout.exe').resolve())],check=True)
print('Padded stride, undersized buffer, negative, short and odd pitch, null address and unlock checks passed')
