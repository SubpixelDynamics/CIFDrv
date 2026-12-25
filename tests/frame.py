"""Exercise the production frame bracket and world submission code on a fake 400x300 device."""
from pathlib import Path
from subprocess import run
d=Path('.')
r=(d/'Src/CifRender.cpp').read_text('latin1')
h=(d/'Inc/CIFDrv.h').read_text('latin1')
dd=(d/'Src/CifDDraw.cpp').read_text('latin1')
def cut(a,b,t=r):
    i=t.index(a)
    return t[i:t.index(b,i)]
code=r'''#include <windows.h>
#include "CifProfile.h"
FCifProfiler GCifProfile;
#include <assert.h>
#include <math.h>
#include "CifApi.h"
#ifndef FORCEINLINE
#define FORCEINLINE inline
#endif
#define guard(x)
#define unguard
#define appMemzero(p,n) memset(p,0,n)
#define Max max
#define Min min
#define Clamp(x,a,b) min(max(x,a),b)
#define DDERR_SURFACELOST E_ABORT
#define DDLOCK_SURFACEMEMORYPTR 0
#define DDLOCK_WAIT 1
#define DDBLT_DEPTHFILL 2
#define DDBLT_WAIT 4
typedef int UBOOL;
enum {NAME_Log,NAME_Error};
void debugf(int,const char*,...){}
struct DDBLTFX {DWORD dwSize,dwFillDepth;};
struct DDSURFACEDESC {DWORD dwSize;void* lpSurface;LONG lPitch;DWORD dwWidth,dwHeight;};
int active,binds,begins,ends,endfail,draws,reject,off;
#define FCifApi TestCifApi
struct FCifApi {
 static int RenderBegin(int){assert(!active && binds==3);active=1;begins++;return 0;}
 static int RenderEnd(){assert(active);active=binds=0;ends++;return endfail;}
};
struct Surface {
 WORD z[300][416];int fail,lie,locks,blits,failLock;
 HRESULT Blt(void*,void*,void*,DWORD,DDBLTFX* f){
    assert(!active);blits++;
    if(fail)return E_FAIL;
    if(!lie)for(int y=0;y<300;y++)memset(z[y],f->dwFillDepth?255:0,800);
    return S_OK;
 }
 HRESULT Lock(void*,DDSURFACEDESC* ds,DWORD,void*){
    assert(!active);if(failLock)return E_FAIL;
    ds->lpSurface=z;ds->lPitch=832;locks++;return S_OK;
 }
 HRESULT Unlock(void*){locks--;return S_OK;}
};
struct FCifDDraw {
 Surface *ZSurf;DWORD Width,Height,ZPitchPixels;void* ZPtr;
 int fills,ManualZ,lost;
 DWORD color;
 C3D_BOOL DepthFillZ(WORD,C3D_BOOL,DWORD=416);
 bool Recover(){lost=1;return false;}
 bool PendingRestore(){return lost!=0;}
 bool WasRestored(){int v=lost;lost=0;return v!=0;}
 bool ColorFill(DWORD c){assert(!active);color=c;fills++;return true;}
 void* LockBack(DWORD& p){assert(!active);p=(Width==401?408:416);return &color;}
 void UnlockBack(){}
 bool HasZSurface(){return ZPtr!=NULL;}
 void* GetZPtr(){return ZPtr;}
 DWORD GetZPitchPixels(){return ZPitchPixels;}
 int GetDrawPixelFormat(){return C3D_EPF_RGB1555;}
};
'''+cut('C3D_BOOL FCifDDraw::DepthFillZ','/*----',dd)+cut('#define CIF_W_NEAR','class UCIFRenderDevice',h)+r'''
#define CIF_MAX_VERTS 3072
#define CIF_MAX_POLY 128
#define CIF_CLIP_MAX 136
struct FVector {
 float X,Y,Z;
 FVector operator+(FVector b)const{FVector v={X+b.X,Y+b.Y,Z+b.Z};return v;}
 FVector operator-(FVector b)const{FVector v={X-b.X,Y-b.Y,Z-b.Z};return v;}
 FVector operator*(float t)const{FVector v={X*t,Y*t,Z*t};return v;}
 float operator|(FVector b)const{return X*b.X+Y*b.Y+Z*b.Z;}
};
struct FSceneNode{int X,Y,XB,YB;float FX15,FY15;FVector Proj;};
struct FTransform{FVector Point;};
struct FSavedPoly{FSavedPoly* Next;int NumPts;FTransform* Pts[4];};
struct FSurfaceFacet{struct Map{FVector Origin,XAxis,YAxis;}MapCoords; FSavedPoly* Polys;};
struct TextureObj{const char* GetName(){return "synthetic";}};
enum {TEXF_P8,TEXF_RGBA7,TEXF_RGBA8};
struct FColor {BYTE B,G,R,A;};
struct FMipmapBase {int USize,VSize;BYTE* DataPtr;};
#define appFloor floor
struct FTextureInfo{int USize,VSize;float UScale,VScale;FVector Pan;TextureObj* Texture; int Format,NumMips,UClamp,VClamp; FMipmapBase* Mips[1]; FColor *Palette,*MaxColor;};
struct FSurfaceInfo{DWORD PolyFlags;FTextureInfo *Texture,*LightMap,*FogMap,*DetailTexture;};
struct FCifTexture{C3D_HTX hTX;int bVQ,bMipMapped;};
enum {PF_Masked=1,PF_Invisible=2,PF_Modulated=4,PF_Highlighted=8,PF_Translucent=16,PF_NoSmooth=32,PF_Unlit=64,PF_Selected=128,PF_Occlude=256,GIsEditor=0};
'''+cut('struct FCifLight','// Working vertex')+r'''
#include <stdlib.h>
#define appRealloc(p,n,t) realloc(p,n)
#define appMemcpy memcpy
'''+cut('struct FCifCommand','static HMODULE   GCifDll')+r'''
struct UCIFRenderDevice {
 FCifFrame* Pending;
 FCifDDraw DDraw;
 struct Cache{
   int staged,restore;
   void SetInFrame(int){}
   int HeapReady(){return 1;}
   void OnSurfacesRestored(){restore++;}
   void ProcessStaged(){assert(!active);staged++;}
 }TexCache;
 struct Cap{int u32CIFCaps1;}Info;
 int Recording; C3D_EC QueueCommand(INT,DWORD,const C3D_VTCF*); int bFrameActive,bFrameDrawn,bHasZBuffer,FlipZ,FlipY,SizeX,SizeY,Presented,StatCifErrs,UseDither;
 int RenderBeginFails,FrameCounter,hRC,SubmitSerial,ZClearSerial,LockBackFails;
 int StatSurfs,StatPolys,StatTexSwitches,StatBatches,BatchNumTris,BatchMaxTris;
 int UseVQBilinear,UseAdaptiveLighting,UseDetailTextures,WorldGamma,StatRefined,StatDetail;float LightCurve[256];
 int SupportsFogMaps,StatFogMaps,WorldLightFloor,VQModulate,UseMipmaps,UseBilinear,UseLightmaps;
 C3D_VTCF Verts[CIF_MAX_VERTS],*BatchVerts;
 void** BatchPtrs;
 FCifTexture tex;
 FCifTexture* AcquireTexture(FTextureInfo*,int){return &tex;}
 C3D_EC CifSetState(C3D_ERSID s,void* p){
    if(s==C3D_ERS_SURF_DRAW_PTR || s==C3D_ERS_SURF_DRAW_PITCH || s==C3D_ERS_VERTEX_TYPE){assert(!active);binds++;}
    if(s==C3D_ERS_Z_MODE && *(int*)p==C3D_EZMODE_OFF)off++;
    if(reject && s==C3D_ERS_VERTEX_TYPE){StatCifErrs++;return (C3D_EC)1;}
    return C3D_EC_OK;
 }
 void CifRenderStrip(C3D_VSTRIP,int){assert(0);}
 void CifRenderList(C3D_VLIST,int);
 void DrawComplexSurface(FSceneNode*,FSurfaceInfo&,FSurfaceFacet&);
 void ClearZ(FSceneNode*);
 void ResetBatchState();
 UBOOL BeginPass(UBOOL,DWORD,UBOOL=0);
'''+cut('void     SubmitTriangles','// 2.3.11 draw-side',h)+cut('// Cached CIF render states','} State;',h)+'''} State;
};
'''+cut('struct FCifProj','static FORCEINLINE FLOAT CifZmap')+cut('struct FCifCpxVert','enum ECifCachedGroup')+cut('enum ECifCachedGroup','UBOOL UCIFRenderDevice::Init(')+cut('UBOOL UCIFRenderDevice::BeginPass','// Negative kinds')+cut('void UCIFRenderDevice::ClearZ','void UCIFRenderDevice::EndFlash')+cut('void UCIFRenderDevice::SetupFilter','/*----')+cut('static INT CifClipNearCpx','// Texture acquisition')+cut('void UCIFRenderDevice::DrawComplexSurface','/*----')+r'''
'''+cut('C3D_EC UCIFRenderDevice::QueueCommand','// Only used at a recorded depth')+r'''
void UCIFRenderDevice::CifRenderList(C3D_VLIST v,int n){
 for(int j=0;j<n;j++)assert(v[j]==BatchVerts+j);
 assert(active && n==6 && State.TMapEnable && State.TMapHandle==tex.hTX);
 assert(State.ZCmp==C3D_EZCMP_LEQUAL && State.ZMode==C3D_EZMODE_TESTON_WRITEZ);
 assert(State.BlendSrc==C3D_EASRC_ONE && State.BlendDst==C3D_EADST_ZERO);
 C3D_VTCF* p=(C3D_VTCF*)v[0];
 assert(p->x==100 && p->y==50 && p->w==1.f/4096 && p->z>65500 && p->z<65535);
 assert(p->r==255 && fabs(p->s/p->w)<.001);
 assert(p->z<=DDraw.ZSurf->z[150][200]);
 DDraw.ZSurf->z[150][200]=(WORD)p->z;
 DDraw.color=tex.bVQ?0x1234:0x3456;
 draws++;
}
int main(){
 static Surface z;
 static UCIFRenderDevice d;d.WorldGamma=100;d.UseVQBilinear=1;
 FCifDDraw& dd=d.DDraw;
 dd.ZSurf=&z;dd.Width=d.SizeX=400;dd.Height=d.SizeY=300;d.bHasZBuffer=1;
 z.z[100][400]=999;z.fail=1;
 assert(dd.DepthFillZ(65535,0) && z.z[100][399]==65535 && z.z[100][400]==999);
 z.fail=0;z.lie=1;assert(dd.DepthFillZ(0,1) && dd.ManualZ && !z.z[150][200]);
 assert(dd.DepthFillZ(65535,0) && z.z[150][200]==65535 && z.blits==2 && !z.locks);
 z.failLock=1;assert(!dd.DepthFillZ(0,1));z.failLock=0;
 z.lie=dd.ManualZ=0;
 FSceneNode frame={400,300,0,0,200,150,{0,0,200}};
 FTransform a[]={{ {-2048,-2048,4096} },{{2048,-2048,4096}},{{2048,2048,4096}},{{-2048,2048,4096}}};
 FSavedPoly poly={0,4,{a,a+1,a+2,a+3}};
 FSurfaceFacet f={0};f.Polys=&poly;f.MapCoords.XAxis.X=1;f.MapCoords.YAxis.Y=1;
 f.MapCoords.Origin=a[0].Point;
 FTextureInfo ti={256,256,16,16};FSurfaceInfo surface={0,&ti,0};
 C3D_VTCF pool[12];void* ptr[12];d.BatchVerts=pool;d.BatchPtrs=ptr;d.BatchMaxTris=4;
 d.tex.hTX=&ti;d.tex.bVQ=1;
 assert(d.BeginPass(1,0) && !d.BatchNumTris);
 d.ClearZ(&frame);assert(!ends);
 d.DrawComplexSurface(&frame,surface,f);
 d.ClearZ(&frame);
 assert(draws==1 && dd.color==0x1234 && dd.fills==1 && z.z[150][200]==65535);
 assert(begins==2 && ends==1 && d.TexCache.staged==0);
 d.tex.bVQ=0;d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 assert(draws==2 && dd.color==0x3456);
 endfail=1;d.ClearZ(&frame);assert(!d.bFrameDrawn && !d.bFrameActive && !active);
 endfail=0;dd.lost=1;assert(!d.BeginPass(1,0,1) && d.TexCache.restore==1 && dd.fills==1);
 // An early clear must not be repeated. A failed early request still needs a fill.
 assert(dd.color==0x3456);
 reject=1;assert(!d.BeginPass(1,0) && !active && dd.fills==2);reject=binds=0;
 d.Presented=4;dd.ZPitchPixels=416;
 z.z[100][400]=0;
 z.z[299][399]=42;
 assert(dd.DepthFillZ(65535,1,400) && dd.ZPitchPixels==400 && z.z[100][400]==65535 && z.z[299][399]==42);
 assert(dd.DepthFillZ(0,0,400) && dd.ZPitchPixels==400 && !z.z[100][400] && z.z[299][399]==42);
 dd.ManualZ=0;dd.ZPitchPixels=416;dd.Width=401;
 assert(d.BeginPass(1,0) && !d.bHasZBuffer && off==1);
 // Inspect the queued fan before a flush. Vertices on the near plane
 // must bypass the scratch buffer, while both crossing edges need clipping.
 {
  static UCIFRenderDevice world;world.WorldGamma=100;world.UseVQBilinear=1;
  world.BatchVerts=pool;world.BatchPtrs=ptr;world.BatchMaxTris=4;
  world.bFrameActive=1;world.tex.hTX=&ti;
  for(int q=0;q<4;q++){
   a[q].Point.X=(q==1||q==2)?.25f:-.25f;
   a[q].Point.Y=q>1?.25f:-.25f;
   a[q].Point.Z=1;
  }
  NearScratch[0].View.Z=-99;
  world.DrawComplexSurface(&frame,surface,f);
  assert(world.BatchNumTris==2 && NearScratch[0].View.Z==-99);
  assert(pool[0].w==1 && pool[0].x==150 && pool[0].y==100);
  world.BatchNumTris=0;
  for(int m=0;m<4;m++)a[m].Point.Z=m?1.5f:.5f;
  world.DrawComplexSurface(&frame,surface,f);
  assert(world.BatchNumTris==3 && NearScratch[0].View.Z==1);
  assert(pool[0].w==1 && pool[0].x==200 && pool[0].y==100);
  assert(pool[8].w==1 && pool[8].x==150 && pool[8].y==150);
  world.BatchNumTris=0;
  for(int b=0;b<4;b++)a[b].Point.Z=.5f;
  world.DrawComplexSurface(&frame,surface,f);
  assert(!world.BatchNumTris);
 }
 // Compare reciprocal reuse against direct projection at non-power-of-two depths.
 for(int k=1;k<=4096;k++){
  FVector pt={k*.37f,-k*.51f,k*1.23f};
  FCifProj p=CifProjectVert(&frame,pt,k&1,k&2);
  float rz=frame.Proj.Z/pt.Z;
  float y=pt.Y*rz+frame.FY15;
  assert(fabs(p.X-(pt.X*rz+frame.FX15))<.0001f);
  assert(fabs(p.Y-((k&2)?frame.Y-y:y))<.0001f);
  assert(fabs(p.W*pt.Z-1.f)<.000001f);
 }
 {
  static UCIFRenderDevice batch;
  batch.BatchVerts=pool;batch.BatchPtrs=ptr;batch.BatchMaxTris=4;
  C3D_VTCF src[7]={0};
  memset(ptr,0,sizeof(ptr));
  for(int j=0;j<7;j++)src[j].x=(float)j;
  FCifFrame packet={0};batch.Pending=&packet;
  packet.Limit=6;packet.Vertices=(C3D_VTCF*)malloc(6*sizeof(C3D_VTCF));
  batch.Recording=batch.bFrameActive=1;
  batch.SubmitTriangles(C3D_EPRIM_QUAD,4,src);
  batch.SubmitTriangles(C3D_EPRIM_TRI,3,src+4);
  batch.FlushBatch();
  assert(!batch.BatchNumTris && batch.StatBatches==1);
  const int order[]={0,1,2,0,2,3,4,5,6};
  assert(packet.Used==9 && packet.Count==1 && packet.Commands[0].Kind==-1 && packet.Commands[0].Value==9);
  for(int t=0;t<9;t++)assert(packet.Vertices[t].x==order[t]);
  assert(!packet.Reserve(524288));
  // A strip or tile follows a committed batch, and the next fan
  // starts after that payload even if the queue has to grow.
  assert(batch.QueueCommand(-4,4,src)==C3D_EC_OK);
  batch.SubmitTriangles(C3D_EPRIM_TRI,3,src+2);
  batch.FlushBatch();
  assert(packet.Count==3 && packet.Used==16);
  assert(!memcmp(packet.Vertices+9,src,4*sizeof(*src)));
  assert(!memcmp(packet.Vertices+13,src+2,3*sizeof(*src)));
  packet.Used=524287;
  batch.SubmitTriangles(C3D_EPRIM_TRI,3,src);
  assert(packet.Failed && !batch.BatchNumTris && batch.StatCifErrs==1);
  free(packet.Vertices);free(packet.Commands);
  batch.Recording=batch.bFrameActive=0;
 }
 return 0;
}
'''
Path('frame.cpp').write_text(code)
run(['cl','/nologo','/O2','/MT','/I'+str(d/'Inc'),'frame.cpp'],check=True)
run([str(Path('frame.exe').resolve())],check=True)
print('400x300 world submission, depth repair, pass boundaries and color preservation passed')



