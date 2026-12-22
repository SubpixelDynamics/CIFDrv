"""Test the production clipping, lightmap and triangle submission functions offline."""
from pathlib import Path
from subprocess import run
d=Path('.')
r=(d/'Src/CifRender.cpp').read_text('latin1')
def take(a,b):
    return r[r.index(a):r.index(b,r.index(a))]
code='''#include <windows.h>
#include "CifProfile.h"
FCifProfiler GCifProfile;
#include "Engine.h"
#ifndef FORCEINLINE
#define FORCEINLINE inline
#endif
#define CIF_NEAR_CLIP 1.f
#define CIF_CLIP_MAX 136
struct Vec {
    float X,Y,Z,W;
    Vec operator+(const Vec& v)const{Vec p={X+v.X,Y+v.Y,Z+v.Z,W+v.W};return p;}
    Vec operator-(const Vec& v)const{Vec p={X-v.X,Y-v.Y,Z-v.Z,W-v.W};return p;}
    Vec operator*(float t)const{Vec p={X*t,Y*t,Z*t,W*t};return p;}
};
struct FTransTexture {Vec Point,Light,Fog;float U,V;};
typedef int UBOOL;
#define appRealloc(p,n,t) realloc(p,n)
'''+take('struct FCifCommand','static HMODULE   GCifDll')+'''
struct UCIFRenderDevice {
    FCifFrame* Pending;
    int Recording,StatCifErrs;
    int bFrameActive,SubmitSerial,BatchMaxTris,BatchNumTris,StatBatches,Strips;
    C3D_VTCF* BatchVerts;
    void** BatchPtrs;
    void FlushBatch(){BatchNumTris=0;}
    void CifSetState(C3D_ERSID,void*){}
    void CifRenderStrip(C3D_VSTRIP v,int n){
        C3D_VTCF* t=(C3D_VTCF*)v;
        assert(n==3 && t[0].x==0 && t[1].x==Strips+1 && t[2].x==Strips+2);
        Strips++;
    }
    void SubmitTriangles(C3D_EPRIM,INT,const C3D_VTCF*);
};
'''
code+=take('static INT CifClipPlane','static FORCEINLINE FLOAT CifZmap')
code+=take('struct FCifLight','// Working vertex')
code+=take('static INT CifClipGouraud','void UCIFRenderDevice::DrawGouraudPolygon')
code+=take('void UCIFRenderDevice::SubmitTriangles','/*----')
code+='''
int main(){
    C3D_VTCF v[6]={0};
    const C3D_VTCF* out;
    BYTE pixels[16]={10,20,30,127, 20,30,40,0, 30,40,50,99, 40,50,60,22};
    FMipmapBase mip={2,2,pixels};
    FTextureInfo f={0};f.Mips[0]=&mip; f.NumMips=1;f.USize=f.VSize=2;f.Format=TEXF_RGBA7;
    FCifLightmap map;
    assert(CifPrepareLightmap(&f,map));
    v->a=37;
    CifSampleLightmap(map,.5f,.5f,v);
    assert(v->r==90 && v->g==70 && v->b==50 && v->a==37);
    CifSampleLightmap(map,.5f,.5f,v,1);
    assert(v->a==124);
    f.UClamp=1;
    assert(CifPrepareLightmap(&f,map));
    CifSampleLightmap(map,1.f,-1.f,v);
    assert(v->r==60 && v->g==40 && v->b==20);
    f.Format=TEXF_RGBA8;
    assert(CifPrepareLightmap(&f,map));
    CifSampleLightmap(map,1.f,.5f,v,1);
    assert(v->r==40 && v->g==30 && v->b==20 && v->a==113);
    // The right column is padding. A vertical sample must use the mip pitch.
    CifSampleLightmap(map,1.f,1.f,v,1);
    assert(v->r==50 && v->g==40 && v->b==30 && v->a==99);
    BYTE flat[16];memset(flat,7,sizeof(flat));
    mip.DataPtr=flat;f.UClamp=2;assert(CifPrepareLightmap(&f,map));
    v->a=50;CifSampleLightmap(map,.5f,.5f,v);
    assert(v->r==7 && v->g==7 && v->b==7 && v->a==50);
    CifSampleLightmap(map,.5f,.5f,v,1);assert(v->a==7);
    flat[15]=11;CifSampleLightmap(map,.5f,.5f,v,1);assert(v->a==8);
    mip.DataPtr=pixels;
    FColor palette[256];palette[10]=FColor(0,0,100);palette[20]=FColor(100,0,0);
    f.Palette=palette;f.Format=TEXF_P8;f.UClamp=2;f.VClamp=1;
    assert(CifPrepareLightmap(&f,map));
    CifSampleLightmap(map,.5f,.25f,v);
    assert(v->r==100 && v->g==0 && v->b==100);
    f.Palette=NULL;
    assert(CifPrepareLightmap(&f,map));
    CifSampleLightmap(map,.5f,2.f,v);
    assert(v->r==30 && v->g==30 && v->b==30);
    f.Format=TEXF_RGB16;assert(!CifPrepareLightmap(&f,map));
    f.Format=TEXF_RGBA7;mip.USize=0;assert(!CifPrepareLightmap(&f,map));
    mip.USize=2;mip.DataPtr=NULL;assert(!CifPrepareLightmap(&f,map));
    f.Mips[0]=NULL;assert(!CifPrepareLightmap(&f,map));
    assert(!CifPrepareLightmap(NULL,map));
    FTransTexture pts[3]={0},cross[136],*in[3]={pts,pts+1,pts+2},*ring[136];
    pts[0].Point.Z=0;pts[1].Point.Z=pts[2].Point.Z=2;pts[1].U=8;
    pts[1].Fog.W=1;pts[1].Light.X=.75f;
    assert(CifClipGouraud(in,3,ring,cross)==4);
    assert(ring[0]->Point.Z==1 && ring[0]->U==4 && ring[0]->Fog.W==.5f && ring[0]->Light.X==.375f);
    pts[2].Point.Z=1;assert(CifClipGouraud(in,3,ring,cross)==3);
    pts[1].Point.Z=pts[2].Point.Z=0;assert(CifClipGouraud(in,3,ring,cross)==0);
    v[0].x=-1;v[0].y=0;v[1].x=1;v[1].y=0;v[2].x=0;v[2].y=1;v[1].s=2;
    assert(CifClipScreenRect(v,3,out,0,0,1,1)==3 && out[0].s==1);
    for(int c=0;c<6;c++){v[c].x=(float)c;v[c].y=3;v[c].a=(float)c;v[c].s=123;}
    assert(CifClipScreenRect(v,6,out,0,0,320,240)==6 && out==v);
    UCIFRenderDevice dev={0};dev.bFrameActive=1;
    for(int i=0;i<6;i++)v[i].x=(float)i;
    dev.SubmitTriangles(C3D_EPRIM_TRI,6,v);assert(dev.Strips==4);
    C3D_VTCF pool[12];void* list[12];
    dev.BatchVerts=pool;dev.BatchPtrs=list;dev.BatchMaxTris=4;
    dev.SubmitTriangles(C3D_EPRIM_TRI,6,v);
    assert(dev.BatchNumTris==4 && pool[9].x==0 && pool[10].x==4 && pool[11].x==5);
    return 0;
}
'''
Path('geometry.cpp').write_text(code)
run(['cl','/nologo','/MT','/O2','/Itests','/I'+str(d/'Inc'),'geometry.cpp'],check=True)
run([str(Path('geometry.exe').resolve())],check=True)
print('Lightmap, clipping and fan checks passed')
