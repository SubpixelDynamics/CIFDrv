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
#define FLOAT float
#define CIF_Z_FAR 65535.f
int seq,draws,ends,prim,quad,reject;
DWORD states[C3D_ERS_NUM];
#define FCifApi MockApi
struct MockApi {static C3D_EC RenderEnd(){assert(seq==2);seq=3;ends++;return C3D_EC_OK;}};
'''+s[s.index('struct FCifCommand'):s.index('static HMODULE   GCifDll')]+r'''
struct UCIFRenderDevice {
 FCifFrame *Pending;
 INT Recording,bFrameActive,bFrameDrawn,StatCifErrs,FrameCounter,LockBackFails,bHasZBuffer;
 enum { BatchMaxTris=4 };
 void* BatchPtrs[12];
 C3D_EC QueueCommand(INT,DWORD,const C3D_VTCF*);
 void SubmitFrame();
 int SizeX,SizeY,FlipZ,UseDepthQuad,UseQuadLists,StatBatches;
 UBOOL TryDepthQuad();
 UBOOL BeginPass(UBOOL first,DWORD color,UBOOL ready=0){
  assert(!Recording);
  if(first){assert(seq==0 && color==55);seq=1;}
  else {assert(seq==3 && color==0);seq=4;}
  return bFrameActive=bFrameDrawn=1;
 }
 C3D_EC CifSetState(C3D_ERSID op,void* val){
  if(quad==2){states[op]=*(DWORD*)val;return reject==1 && states[op]==C3D_EPRIM_QUAD?C3D_EC_GENFAIL:C3D_EC_OK;}
  if(quad){states[op]=*(DWORD*)val;return reject==1?C3D_EC_GENFAIL:C3D_EC_OK;}
  if(op==C3D_ERS_PRIM_TYPE){assert(*(DWORD*)val==C3D_EPRIM_TRI);prim++;return C3D_EC_OK;}
  assert(op==C3D_ERS_TMAP_SELECT);
  if(seq==1) assert(*(DWORD*)val==987);
  else assert(seq==2 && draws==4097 && *(DWORD*)val==988);
  return C3D_EC_OK;
 }
 C3D_EC CifRenderList(C3D_VLIST p,DWORD n){
  if(quad==2){
   if(states[C3D_ERS_PRIM_TYPE]==C3D_EPRIM_QUAD){
    assert(n==8);if(reject==2)return C3D_EC_GENFAIL;
   }else{
    assert(n==12 && p[0]==p[3] && p[2]==p[4] && p[6]==p[9]);
   }
   draws++;
   return C3D_EC_OK;
  }
  if(quad){
   assert(n==6 && states[C3D_ERS_ALPHA_SRC]==C3D_EASRC_ZERO && states[C3D_ERS_ALPHA_DST]==C3D_EADST_ONE);
   assert(states[C3D_ERS_Z_MODE]==C3D_EZMODE_TESTON_WRITEZ && states[C3D_ERS_Z_CMP_FNC]==C3D_EZCMP_ALWAYS);
   assert(((C3D_VTCF*)p[2])->x==640 && ((C3D_VTCF*)p[2])->y==480);
   for(int k=0;k<6;k++)assert(((C3D_VTCF*)p[k])->z==(FlipZ?0.f:CIF_Z_FAR));
   return reject==2?C3D_EC_GENFAIL:C3D_EC_OK;
  }
  assert((seq==1 || seq==2) && n==(draws<4096 ? 12u : 3u));
  for(DWORD j=0;j<n;j+=3){
   assert(((C3D_VTCF*)p[j])->x==draws && ((C3D_VTCF*)p[j+2])->w==1);
   draws++;
  }
  seq=2;return C3D_EC_OK;
 }
 void CifRenderStrip(C3D_VSTRIP p,DWORD n){
  if(quad==1){
   if(seq==1){seq=2;return;}
   assert(seq==(reject?4:2));seq=5;return;
  }
  assert(seq==4 && n==2 && ((C3D_VTCF*)p)->x==777);seq=5;}
};
'''+s[s.index('C3D_EC UCIFRenderDevice::QueueCommand'):s.index('void UCIFRenderDevice::Lock(')]+r'''
int main(){
 FCifFrame f={0};UCIFRenderDevice d={0};d.Pending=&f;f.ClearPixel=55;
 d.Recording=d.bHasZBuffer=1;
 C3D_VTCF v[3]={0};v[2].w=1;
 d.QueueCommand(C3D_ERS_TMAP_SELECT,123,NULL);
 d.QueueCommand(C3D_ERS_TMAP_SELECT,987,NULL);
 assert(f.Count==1);
 for(int i=0;i<4096;i++){d.QueueCommand(C3D_ERS_PRIM_TYPE,C3D_EPRIM_TRI,NULL);v[0].x=(float)i;assert(d.QueueCommand(-1,3,v)==C3D_EC_OK);}
 // A texture selection must separate these two otherwise mergeable lists.
 v[0].x=4096; d.QueueCommand(-1,3,v);
 d.QueueCommand(C3D_ERS_TMAP_SELECT,988,NULL);
 d.QueueCommand(C3D_ERS_PRIM_TYPE,C3D_EPRIM_TRI,NULL);
 v[0].x=4097; d.QueueCommand(-1,3,v);
 d.QueueCommand(-3,0,NULL);d.QueueCommand(C3D_ERS_PRIM_TYPE,C3D_EPRIM_TRI,NULL);
 v[0].x=777;d.QueueCommand(-2,2,v);v[0].x=0;
 // No consumer after this reset. Neither start another pass nor apply its states.
 d.QueueCommand(-3,0,NULL);
 d.QueueCommand(C3D_ERS_TMAP_SELECT,123,NULL);
 GCifProfile.Configure(1,1);GCifProfile.Frame(1);
 assert(!seq);d.SubmitFrame();
 assert(GCifProfile.Merged==3072);
 assert(seq==5 && prim==2 && draws==4098 && ends==1 && !d.StatCifErrs && d.bFrameDrawn);
 assert(d.QueueCommand(-1,524289,v)==C3D_EC_MEMALLOCFAIL);
 d.SubmitFrame();assert(!d.bFrameDrawn && !d.bFrameActive);
 quad=1;d.SizeX=640;d.SizeY=480;
 assert(d.TryDepthQuad());d.FlipZ=1;assert(d.TryDepthQuad());
 reject=1;assert(!d.TryDepthQuad());reject=2;assert(!d.TryDepthQuad());
 assert(GCifProfile.DepthQuads==2);
 // A failed depth state or draw must take the ordinary pass boundary.
 d.UseDepthQuad=1;
 for(reject=0;reject<3;reject++){
  seq=ends=f.Failed=f.Used=f.Count=0;
  d.QueueCommand(-2,2,v);d.QueueCommand(-3,0,NULL);d.QueueCommand(-2,2,v);
  d.SubmitFrame();
  assert(seq==5 && ends==(reject?1:0) && d.bFrameDrawn);
 }
 assert(GCifProfile.DepthQuads==3);
 quad=2;d.UseQuadLists=1;
 C3D_VTCF tile[4]={0};
 for(reject=0;reject<3;reject++){
  seq=draws=f.Failed=f.Used=f.Count=0;
  d.QueueCommand(-4,4,tile);d.QueueCommand(-4,4,tile);
  assert(f.Count==1 && f.Used==8);
  d.SubmitFrame();assert(draws==1);
 }
 assert(GCifProfile.NativeTiles==2 && d.StatBatches==3);
 reject=0;d.UseQuadLists=0;seq=draws=f.Used=f.Count=0;
 for(int k=0;k<4;k++)d.QueueCommand(-4,4,tile);
 assert(f.Count==2);
 d.SubmitFrame();
 assert(draws==2 && states[C3D_ERS_PRIM_TYPE]==C3D_EPRIM_TRI);
 assert(GCifProfile.TileLists==5 && GCifProfile.TileCount==10);
 assert(d.QueueCommand(-4,3,tile)==C3D_EC_MEMALLOCFAIL);
 free(f.Commands);free(f.Vertices);
 return 0;
}
'''
code=code.replace('UBOOL','int')
Path('queue.cpp').write_text(code)
subprocess.run(['cl','/nologo','/O2','/MT','/I'+str(d/'Inc'),'queue.cpp'],check=True)
subprocess.run([str(Path('queue.exe').resolve())],check=True)
print('4096 batches merged into 1024 calls, texture barrier and 4098 primitive selections reduced to 2 across two passes, owned vertices, depth barrier, strip, allocation bounds passed')
