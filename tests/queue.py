"""Verify frame packet lifetimes and ordering with the production queue functions."""
from pathlib import Path
import subprocess
d=Path('.')
s=(d/'Src/CifRender.cpp').read_text('latin1')
code=r'''
#include <windows.h>
#include "CifProfile.h"
FCifProfiler GCifProfile;
#include <stdlib.h>
#include <assert.h>
#include "CifApi.h"
#define appRealloc(p,n,t) realloc(p,n)
#define appMemcpy memcpy
#define debugf ignore
enum {NAME_Error};
void ignore(int,const char*,...){}
int seq,draws,ends,prim;
#define FCifApi MockApi
struct MockApi {static C3D_EC RenderEnd(){assert(seq==2);seq=3;ends++;return C3D_EC_OK;}};
'''+s[s.index('struct FCifCommand'):s.index('static HMODULE   GCifDll')]+r'''
struct UCIFRenderDevice {
 FCifFrame *Pending;
 INT Recording,bFrameActive,bFrameDrawn,StatCifErrs,FrameCounter,LockBackFails,bHasZBuffer;
 void* BatchPtrs[12];
 C3D_EC QueueCommand(INT,DWORD,const C3D_VTCF*);
 void SubmitFrame();
 UBOOL BeginPass(UBOOL first,DWORD color){
  assert(!Recording);
  if(first){assert(seq==0 && color==55);seq=1;}
  else {assert(seq==3 && color==0);seq=4;}
  return bFrameActive=bFrameDrawn=1;
 }
 C3D_EC CifSetState(C3D_ERSID op,void* val){
  if(op==C3D_ERS_PRIM_TYPE){assert(*(DWORD*)val==C3D_EPRIM_TRI);prim++;return C3D_EC_OK;}
  assert(seq==1 && op==C3D_ERS_TMAP_SELECT && *(DWORD*)val==987);return C3D_EC_OK;
 }
 void CifRenderList(C3D_VLIST p,DWORD n){
  assert((seq==1 || seq==2) && n==3);
  assert(((C3D_VTCF*)p[0])->x==draws && ((C3D_VTCF*)p[2])->w==1);
  draws++;seq=2;
 }
 void CifRenderStrip(C3D_VSTRIP p,DWORD n){assert(seq==4 && n==2 && ((C3D_VTCF*)p)->x==777);seq=5;}
};
'''+s[s.index('C3D_EC UCIFRenderDevice::QueueCommand'):s.index('void UCIFRenderDevice::Lock(')]+r'''
int main(){
 FCifFrame f={0};UCIFRenderDevice d={0};d.Pending=&f;f.ClearPixel=55;
 d.Recording=d.bHasZBuffer=1;
 C3D_VTCF v[3]={0};v[2].w=1;
 d.QueueCommand(C3D_ERS_TMAP_SELECT,987,NULL);
 for(int i=0;i<4096;i++){d.QueueCommand(C3D_ERS_PRIM_TYPE,C3D_EPRIM_TRI,NULL);v[0].x=(float)i;assert(d.QueueCommand(-1,3,v)==C3D_EC_OK);}
 d.QueueCommand(-3,0,NULL);d.QueueCommand(C3D_ERS_PRIM_TYPE,C3D_EPRIM_TRI,NULL);
 v[0].x=777;d.QueueCommand(-2,2,v);v[0].x=0;
 assert(!seq);d.SubmitFrame();
 assert(seq==5 && prim==2 && draws==4096 && ends==1 && !d.StatCifErrs && d.bFrameDrawn);
 assert(d.QueueCommand(-1,524289,v)==C3D_EC_MEMALLOCFAIL);
 d.SubmitFrame();assert(!d.bFrameDrawn && !d.bFrameActive);
 free(f.Commands);free(f.Vertices);
 return 0;
}
'''
code=code.replace('UBOOL','int')
Path('queue.cpp').write_text(code)
subprocess.run(['cl','/nologo','/O2','/MT','/I'+str(d/'Inc'),'queue.cpp'],check=True)
subprocess.run([str(Path('queue.exe').resolve())],check=True)
print('4096 batches, 4097 primitive selections reduced to 2 across two passes, owned vertices, depth barrier, strip, allocation bounds passed')
