"""Check the fully-visible polygon fast path against the original four-plane clip."""
from pathlib import Path
import subprocess
d=Path(".")
s=(d/'Src/CifRender.cpp').read_text('latin1')
clip=s[s.index('static INT CifClipPlane'):s.index('static FORCEINLINE FLOAT CifZmap')]
# Keep the old modulo wrap and run all four passes for the reference.
ref=clip[:clip.index('// Alternate between')].replace('CifClipPlane','ReferencePlane')
ref=ref.replace('i+1 == NIn ? 0 : i+1','(i+1) % NIn')
code=r'''
#include <windows.h>
#include <stdio.h>
#include <assert.h>
#include "CifApi.h"
#define CIF_CLIP_MAX 136
'''+clip+ref+r'''
static C3D_VTCF input[2048][4],expected[136];
static int ReferenceClip(const C3D_VTCF* in,int n,const C3D_VTCF*& out,
                         float left,float top,float right,float bottom){
 out=expected;
 n=ReferencePlane(in,n,ClipScratchA,0,left,0);
 if(n<3)return 0;
 n=ReferencePlane(ClipScratchA,n,ClipScratchB,0,right,1);
 if(n<3)return 0;
 n=ReferencePlane(ClipScratchB,n,ClipScratchA,1,top,0);
 if(n<3)return 0;
 n=ReferencePlane(ClipScratchA,n,expected,1,bottom,1);
 return n<3?0:n;
}
static volatile double sum;
typedef INT (*clipfn)(const C3D_VTCF*,INT,const C3D_VTCF*&,FLOAT,FLOAT,FLOAT,FLOAT);
static double measure(clipfn fn){
 LARGE_INTEGER t,end,hz;QueryPerformanceFrequency(&hz);QueryPerformanceCounter(&t);
 for(int k=0;k<500;k++)for(int i=0;i<2048;i++){
  const C3D_VTCF* out;
  int n=fn(input[i],4,out,0,0,400,300);
  sum+=out[n-1].x;
 }
 QueryPerformanceCounter(&end);
 return 1000.0*(end.QuadPart-t.QuadPart)/hz.QuadPart;
}
int main(){
 for(int i=0;i<2048;i++){
  for(int j=0;j<4;j++){
   C3D_VTCF& v=input[i][j];
   v.x=(float)(i%361+((j==1||j==2)?39:0));v.y=(float)(i%271+(j>1?29:0));
   v.s=(float)i;v.t=(float)j;v.w=1;v.g=(float)(i&255);v.a=255;
  }
  for(int edge=0;edge<2;edge++){
   const C3D_VTCF *out,*ref;
   int a=ReferenceClip(input[i],4,ref,edge*30.f,edge*20.f,400-edge*100.f,300-edge*40.f);
   int b=CifClipScreenRect(input[i],4,out,edge*30.f,edge*20.f,400-edge*100.f,300-edge*40.f);
   assert(a==b && !memcmp(ref,out,a*sizeof(C3D_VTCF)));
   if(!edge)assert(out==input[i]);
  }
 }
 printf("4096 clipping comparisons matched. Host timings for 1024000 fully visible quads in ms (not game FPS)\n");
 for(int k=0;k<3;k++){
  double a=measure(ReferenceClip),b=measure(CifClipScreenRect);
  printf("Four planes %.2f, fast path %.2f\n",a,b);
 }
 return 0;
}
'''
Path("clipcost.cpp").write_text(code)
subprocess.run(['cl','/nologo','/O2','/MT','/I'+str(d/'Inc'),'clipcost.cpp'],check=True)
subprocess.run([str(Path('clipcost.exe').resolve())],check=True)
