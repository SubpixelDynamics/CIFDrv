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
#include "CifVisibility.h"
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
 int UseDepthRanges,UseVisibilityCulling,SizeX,SizeY,FlipZ,UseDepthQuad,UseQuadLists,StatBatches;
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
  if(quad==5){
   assert(n==3 && ((C3D_VTCF*)p[0])->z==(draws ? 64000.f-1024.f : 65000.f));
   assert(states[C3D_ERS_TMAP_SELECT]==(draws ? 2u : 1u));
   draws++;return C3D_EC_OK;
  }
  if(quad==4){
   assert(n==6 && ((C3D_VTCF*)p[0])->z==100 && ((C3D_VTCF*)p[3])->z==120);
   draws++;
   return C3D_EC_OK;
  }
  if(quad==3){
   assert(n==3 && ((C3D_VTCF*)p[0])->z==(draws ? 120 : 100));
   draws++;seq=2;
   return C3D_EC_OK;
  }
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
 // A fully hidden list must consume its packet and draw no vertices.
 // The same triangle must survive after a depth reset.
 quad=3;d.StatCifErrs=0;seq=ends=draws=reject=f.Failed=f.Used=f.Count=0;
 d.UseVisibilityCulling=1;d.UseDepthQuad=d.FlipZ=0;
 C3D_VTCF tris[6]={0};
 tris[1].x=tris[2].y=256;
 tris[3].x=tris[3].y=tris[4].y=tris[5].x=20;
 tris[4].x=tris[5].y=36;
 for(int t=0;t<6;t++) tris[t].z=t<3?100.f:120.f;
 for(int pass=0;pass<2;pass++){
  d.QueueCommand(C3D_ERS_Z_MODE,C3D_EZMODE_TESTON_WRITEZ,NULL);
  d.QueueCommand(C3D_ERS_Z_CMP_FNC,C3D_EZCMP_LEQUAL,NULL);
  d.QueueCommand(C3D_ERS_TMAP_EN,1,NULL);
  d.QueueCommand(C3D_ERS_TMAP_TEXOP,C3D_ETEXOP_NONE,NULL);
  d.QueueCommand(C3D_ERS_ALPHA_SRC,C3D_EASRC_ONE,NULL);
  d.QueueCommand(C3D_ERS_ALPHA_DST,C3D_EADST_ZERO,NULL);
  d.QueueCommand(C3D_ERS_PRIM_TYPE,C3D_EPRIM_TRI,NULL);
  if(!pass){
   d.QueueCommand(-1,3,tris);
   d.QueueCommand(C3D_ERS_TMAP_SELECT,3,NULL);
  }
  d.QueueCommand(-1,3,tris+3);
  if(!pass)d.QueueCommand(-3,0,NULL);
 }
 d.SubmitFrame();
 assert(draws==2 && ends==1 && GCifProfile.Hidden==1 && GCifProfile.Tested==3);
 // Replay the first pass with both triangles in one list. Each
 // unsupported mode must send the entire original list to CIF.
 quad=4;f.Used=f.Count=0;
 d.QueueCommand(C3D_ERS_Z_MODE,C3D_EZMODE_TESTON_WRITEZ,NULL);
 d.QueueCommand(C3D_ERS_Z_CMP_FNC,C3D_EZCMP_LEQUAL,NULL);
 d.QueueCommand(C3D_ERS_TMAP_EN,1,NULL);
 d.QueueCommand(C3D_ERS_TMAP_TEXOP,C3D_ETEXOP_NONE,NULL);
 d.QueueCommand(C3D_ERS_ALPHA_SRC,C3D_EASRC_ONE,NULL);
 d.QueueCommand(C3D_ERS_ALPHA_DST,C3D_EADST_ZERO,NULL);
 d.QueueCommand(C3D_ERS_PRIM_TYPE,C3D_EPRIM_TRI,NULL);
 d.QueueCommand(-1,6,tris);
 for(int mode=0;mode<5;mode++){
  seq=draws=0;
  d.UseVisibilityCulling=mode!=0;
  d.FlipZ=mode==1;
  d.UseDepthQuad=mode==2;
  d.bHasZBuffer=mode!=3;
  d.StatCifErrs=mode==4;
  d.SubmitFrame();
  assert(draws==1 && GCifProfile.Tested==3);
 }
 FCifVisibility vis;
 vis.Start();
 assert(!vis.Opaque());
 void* list[6];
 assert(vis.Filter(tris,6,list)==3 && vis.Hidden==1);
 vis.State(C3D_ERS_Z_MODE,C3D_EZMODE_TESTON_WRITEZ);
 vis.State(C3D_ERS_Z_CMP_FNC,C3D_EZCMP_LEQUAL);
 vis.State(C3D_ERS_ALPHA_SRC,C3D_EASRC_ONE);
 vis.State(C3D_ERS_ALPHA_DST,C3D_EADST_ZERO);
 vis.State(C3D_ERS_TMAP_EN,1);
 vis.State(C3D_ERS_TMAP_TEXOP,C3D_ETEXOP_NONE);
 assert(vis.Opaque());
 vis.State(C3D_ERS_TMAP_TEXOP,C3D_ETEXOP_CHROMAKEY);assert(!vis.Opaque());
 vis.State(C3D_ERS_TMAP_TEXOP,C3D_ETEXOP_NONE);
 vis.State(C3D_ERS_ALPHA_DST,C3D_EADST_ONE);assert(!vis.Opaque());
 vis.State(C3D_ERS_ALPHA_DST,C3D_EADST_ZERO);
 vis.State(C3D_ERS_Z_MODE,C3D_EZMODE_TESTON);assert(!vis.Opaque());
 vis.Reset();assert(!vis.Opaque() && !vis.Count);
 C3D_VTCF swap=tris[1];tris[1]=tris[2];tris[2]=swap;
 assert(vis.Filter(tris,6,list)==3);
 tris[4].z=108;assert(vis.Filter(tris+3,3,list)==3);
 tris[4].z=120;tris[4].x=245;assert(vis.Filter(tris+3,3,list)==3);
 tris[4].x=36;tris[3].y=2;assert(vis.Filter(tris+3,3,list)==3);
 vis.Reset();
 tris[3].y=tris[4].y=tris[5].y=10.5f;
 tris[5].y+=0.01f;
 assert(vis.Filter(tris+3,3,list)==3);
 tris[3].y=tris[4].y=10.1f;tris[5].y=9.9f;
 assert(vis.Filter(tris+3,3,list)==0 && vis.Empty==1);
 assert(!vis.Between(2.1875f,2,2));
 // A rejected middle triangle must not change the surviving pointers.
 C3D_VTCF batch[9]={0};
 memcpy(batch,tris,6*sizeof(*tris));
 memcpy(batch+6,tris,3*sizeof(*tris));
 void* compact[9];
 vis.Start();
 assert(vis.Filter(batch,9,compact)==6);
 assert(compact[0]==batch && compact[2]==batch+2 && compact[3]==batch+6 && compact[5]==batch+8);
 // A safe depth translation must not call RenderEnd or discard a
 // changed texture handle when redundant state is compacted.
 quad=5;seq=draws=ends=f.Used=f.Count=d.StatCifErrs=d.UseVisibilityCulling=0;
 d.UseDepthRanges=d.bHasZBuffer=1;
 for(int scene=0;scene<2;scene++){
  for(int a=0;a<3;a++)v[a].z=scene?64000.f:65000.f;
  d.QueueCommand(C3D_ERS_Z_CMP_FNC,C3D_EZCMP_LEQUAL,NULL);
  d.QueueCommand(C3D_ERS_TMAP_SELECT,scene+1,NULL);
  d.QueueCommand(C3D_ERS_PRIM_TYPE,C3D_EPRIM_TRI,NULL);
  d.QueueCommand(-1,3,v);
  if(!scene)d.QueueCommand(-3,0,NULL);
 }
 d.SubmitFrame();
 assert(draws==2 && !ends && GCifProfile.DepthRanges==1 && GCifProfile.KeptStates==1);
 // A late near-plane vertex must undo the entire translated prefix.
 f.Used=f.Count=0;
 d.QueueCommand(-1,3,v);
 d.QueueCommand(-3,0,NULL);
 d.QueueCommand(C3D_ERS_Z_CMP_FNC,C3D_EZCMP_LEQUAL,NULL);
 d.QueueCommand(-1,3,v);
 memset(tile,0,sizeof(tile));
 d.QueueCommand(-4,4,tile);
 d.QueueCommand(-1,3,v);
 C3D_VTCF* z=f.Vertices;
 for(int b=0;b<3;b++) z[b].z=64640.f;
 z[3].z=2048.f;z[4].z=33000.25f;z[5].z=65535.f;z[12].z=1.f;
 C3D_VTCF original[13];memcpy(original,z,sizeof(original));
 assert(!CifSeparateDepth(f,1,3) && !memcmp(original,z,sizeof(original)));
 z[12].z=65535.f;
 f.Commands[2].Value=C3D_EZCMP_EQUAL;
 assert(!CifSeparateDepth(f,1,3) && z[3].z==2048.f);
 f.Commands[2].Value=C3D_EZCMP_LEQUAL;
 z[0].z=64639.f;assert(!CifSeparateDepth(f,1,3));z[0].z=64640.f;
 assert(CifSeparateDepth(f,1,3));
 assert(z[3].z==1024.f && z[4].z==31976.25f && z[5].z==64511.f && z[12].z==64511.f);
 assert(!z[6].z && !z[9].z);
 // A test-only draw cannot dirty the freshly cleared depth buffer.
 quad=3;seq=draws=ends=reject=0;f.Used=f.Count=0;
 d.UseDepthRanges=d.UseVisibilityCulling=d.UseDepthQuad=d.StatCifErrs=0;
 GCifProfile.Active=1;
 d.QueueCommand(C3D_ERS_Z_MODE,C3D_EZMODE_TESTON,NULL);
 GCifProfile.BatchPass=CP_World;
 d.QueueCommand(-1,3,tris);
 d.QueueCommand(-3,0,NULL);
 d.QueueCommand(C3D_ERS_Z_MODE,C3D_EZMODE_TESTON_WRITEZ,NULL);
 GCifProfile.BatchPass=CP_Actors;
 d.QueueCommand(-1,3,tris+3);
 assert(f.Commands[1].Source==CP_World && f.Commands[4].Source==CP_Actors);
 d.SubmitFrame();
 assert(draws==2 && ends==0 && GCifProfile.CleanDepth && GCifProfile.Pass==CP_Actors);
 f.Commands[0].Value=C3D_EZMODE_TESTON_WRITEZ;
 seq=draws=ends=0;
 d.SubmitFrame();
 assert(draws==2 && ends==1);
 assert(sizeof(FCifCommand)==8);
 f.Used=f.Count=0;
 d.QueueCommand(-3,0,NULL);
 d.QueueCommand(C3D_ERS_Z_CMP_FNC,C3D_EZCMP_LEQUAL,NULL);
 memset(tile,0,sizeof(tile));d.QueueCommand(-4,4,tile);
 assert(CifNearTilesOnly(f,0,0));
 f.Vertices[3].z=1.f;assert(!CifNearTilesOnly(f,0,0));
 f.Vertices[3].z=0;f.Commands[1].Value=C3D_EZCMP_EQUAL;assert(!CifNearTilesOnly(f,0,0));
 f.Commands[1].Value=C3D_EZCMP_LEQUAL;d.QueueCommand(-1,3,tris);
 assert(!CifNearTilesOnly(f,0,0));
 free(f.Commands);free(f.Vertices);
 return 0;
}
'''
code=code.replace('UBOOL','int')
Path('queue.cpp').write_text(code)
subprocess.run(['cl','/nologo','/O2','/MT','/I'+str(d/'Inc'),'queue.cpp'],check=True)
subprocess.run([str(Path('queue.exe').resolve())],check=True)
print('4096 batches merged into 1024 calls, texture barrier and 4098 primitive selections reduced to 2 across two passes, owned vertices, depth barrier, strip, allocation bounds passed')
print('Joined depth, retained states, zero-depth HUD and exact rollback passed')
print('Opaque visibility, depth reset, sample guard, list order and bypass modes passed')
