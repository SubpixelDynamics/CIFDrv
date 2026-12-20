"""Check the fully-visible polygon fast path against the original four-plane clip."""
from pathlib import Path
import subprocess
d=Path(".")
s=(d/'Src/CifRender.cpp').read_text('latin1')
clip=s[s.index('static INT CifClipPlane'):s.index('static FORCEINLINE FLOAT CifZmap')]
ref=clip[clip.index('static INT CifClipScreenRect'):].replace('CifClipScreenRect','ReferenceClip')
ref=ref[:ref.index('// Most engine-clipped')]+ref[ref.index('N = CifClipPlane'):]
code=r'''
#include <windows.h>
#include <stdio.h>
#include <assert.h>
#include "CifApi.h"
#define CIF_CLIP_MAX 136
'''+clip+ref+r'''
static C3D_VTCF input[2048][4],out[136],expected[136];
static volatile double sum;
typedef INT (*clipfn)(const C3D_VTCF*,INT,C3D_VTCF*,FLOAT,FLOAT,FLOAT,FLOAT);
static double measure(clipfn fn){
 LARGE_INTEGER t,end,hz;QueryPerformanceFrequency(&hz);QueryPerformanceCounter(&t);
 for(int k=0;k<500;k++)for(int i=0;i<2048;i++){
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
   int a=ReferenceClip(input[i],4,expected,edge*30.f,edge*20.f,400-edge*100.f,300-edge*40.f);
   int b=CifClipScreenRect(input[i],4,out,edge*30.f,edge*20.f,400-edge*100.f,300-edge*40.f);
   assert(a==b && !memcmp(expected,out,a*sizeof(C3D_VTCF)));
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
