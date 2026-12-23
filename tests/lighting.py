"""Exercise VQ lighting policy using the actual renderer and a synthetic Unreal lightmap."""
from pathlib import Path
from subprocess import run
frame={}
exec(Path('tests/frame.py').read_text().split("Path('frame.cpp')")[0],frame)
code=frame['code']
code=code[:code.index('void UCIFRenderDevice::CifRenderList')]+r'''
#include <stdio.h>
int expectedLit,expectedMod;
void UCIFRenderDevice::CifRenderList(C3D_VLIST v,int n){
 assert(n==6 && State.Shade==C3D_ESH_SMOOTH);
 assert(State.TMapLight==(expectedMod?C3D_ETL_MODULATE:C3D_ETL_NONE));
 for(int i=0;i<n;i++){
  C3D_VTCF* p=(C3D_VTCF*)v[i];
  if(!i)printf("VQ=%d mod=%d lightmaps=%d mode=%d floor=%d RGB=%.0f,%.0f,%.0f\n",tex.bVQ,VQModulate,UseLightmaps,State.TMapLight,WorldLightFloor,p->r,p->g,p->b);
  if(expectedLit){
   float t=WorldLightFloor/100.f;
   assert(fabs(p->r-((p->x==100?120:60)*(1-t)+255*t))<.001);
   assert(fabs(p->g-((p->y==50?40:80)*(1-t)+255*t))<.001);
   assert(fabs(p->b-(20*(1-t)+255*t))<.001);
  }else assert(p->r==255 && p->g==255 && p->b==255);
 }
 draws++;
}
'''+code[code.index('int main(){'):code.index(' d.ClearZ(&frame);')]+r'''
 BYTE bgra[]={10,20,60,0,10,20,30,0,10,40,60,0,10,40,30,0};
 FMipmapBase mip={2,2,bgra};
 FTextureInfo lm={2,2,4096,4096};
 lm.Format=TEXF_RGBA7;lm.NumMips=1;lm.Mips[0]=&mip;
 surface.LightMap=&lm;
 for(int i=0;i<18;i++){
  int k=i%6;
  d.WorldLightFloor=i<6?0:(i<12?35:100);
  surface.LightMap=&lm;
  d.tex.bVQ=k!=2;
  d.VQModulate=(k!=0 && k!=2);
  d.UseLightmaps=k!=3;
  surface.PolyFlags=k==4?PF_Unlit:0;
  if(k==5)surface.LightMap=NULL;
  expectedLit=(k==1 || k==2);
  expectedMod=k!=0;
  d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
  assert(draws==i+1);
 }
 // A missing lightmap payload must fall back to white even after a lit pass.
 d.WorldLightFloor=0;d.UseLightmaps=1;surface.LightMap=&lm;
 expectedLit=1;d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 mip.DataPtr=NULL;expectedLit=0;
 d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 assert(draws==20);
 return 0;
}
'''
# Exercise the actual constructor assignments and ini reads with missing and explicit keys.
r=frame['r']
init=r[r.index('        UseLightmaps       ='):r.index('        VQTile             =')]
reads='\n'.join(l for l in r.splitlines() if ('CifCfg' in l and any('TEXT("'+key+'")' in l for key in ('UseLightmaps','VQModulate','WorldLightFloor'))) or 'WorldLightFloor = Clamp(' in l)
code=code.replace('int main(){', r'''
typedef int BITFIELD;
int CifCfgSection;
struct Config {
 int supplied,level;
 void GetInt(int,const TCHAR*,int& x){if(supplied)x=level;}
 void GetBool(int,const TCHAR*,int& x){if(supplied)x=0;}
} config,*GConfig=&config;
'''+frame['cut']('static void CifCfgBool','UBOOL UCIFRenderDevice::SetRes')+r'''
int main(){
 const int Enabled=1;
 int UseLightmaps,NoVQ,VQMips,VQModulate,WorldLightFloor;
 for(int j=0;j<4;j++){
  config.supplied=j;config.level=j==1?0:(j==2?-1:101);
'''+init+reads+r'''
  if(!j)assert(UseLightmaps==1 && VQModulate==1 && WorldLightFloor==1);
  else assert(!UseLightmaps && !VQModulate && WorldLightFloor==(j==3?100:0));
 }
 printf("Lighting defaults, explicit zero and range checks passed.\n");
''')
Path('lighting.cpp').write_text(code)
run(['cl','/nologo','/O2','/MT','/IInc','lighting.cpp'],check=True)
run([str(Path('lighting.exe').resolve())],check=True)
