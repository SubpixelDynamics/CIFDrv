"""Exercise VQ lighting policy using the actual renderer and a synthetic Unreal lightmap."""
from pathlib import Path
from subprocess import run
frame={}
exec(Path('tests/frame.py').read_text().split("Path('frame.cpp')")[0],frame)
code=frame['code']
code=code[:code.index('void UCIFRenderDevice::CifRenderList')]+r'''
#include <stdio.h>
int expectedLit,expectedMod;
int checking,additive;
float red,green,blue;
void UCIFRenderDevice::CifRenderList(C3D_VLIST v,int n){
 assert(n==6 && State.Shade==C3D_ESH_SMOOTH);
 assert(State.TMapLight==(expectedMod?C3D_ETL_MODULATE:C3D_ETL_NONE));
 for(int i=0;i<n;i++){
  C3D_VTCF* p=(C3D_VTCF*)v[i];
  if(checking){
   assert(State.BlendSrc==C3D_EASRC_ONE);
   assert(State.BlendDst==(additive ? C3D_EADST_ONE : C3D_EADST_ZERO));
   assert(fabs(p->r-red)<.002 && fabs(p->g-green)<.002 && fabs(p->b-blue)<.002);
   assert(p->r<=255 && p->g<=255 && p->b<=255);
   continue;
  }
  if(!i)printf("VQ=%d mod=%d lightmaps=%d mode=%d floor=%d RGB=%.0f,%.0f,%.0f\n",tex.bVQ,VQModulate,UseLightmaps,State.TMapLight,WorldLightFloor,p->r,p->g,p->b);
  if(expectedLit){
   float t=WorldLightFloor/100.f;
   assert(fabs(p->r-((p->x==100?120:60)*(1-t)+255*t))<.001);
   assert(fabs(p->g-((p->y==50?40:80)*(1-t)+255*t))<.001);
   assert(fabs(p->b-(20*(1-t)+255*t))<.001);
  }else assert(p->r==255 && p->g==255 && p->b==255);
 }
 if(checking)additive=1;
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
 // MaxColor is applied to VQ and ordinary P8. A bright polygon needs
 // two equal contributions, followed by an opaque draw with no stale blend.
 FColor scale;
 scale.R=197;scale.G=123;scale.B=82;scale.A=255;
 ti.MaxColor=&scale;ti.Format=TEXF_P8;
 mip.DataPtr=bgra;checking=1;
 for(int path=0;path<2;path++){
  d.tex.bVQ=path;d.VQModulate=1;expectedMod=1;
  surface.PolyFlags=path?PF_Masked:0;
  memset(bgra,120,sizeof(bgra));
  int before=draws;
  additive=0;red=240.f*197/255;green=240.f*123/255;blue=240.f*82/255;
  d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
  assert(draws==before+2 && d.State.BlendDst==C3D_EADST_ZERO);
  memset(bgra,40,sizeof(bgra));
  additive=0;red=160.f*197/255;green=160.f*123/255;blue=160.f*82/255;
  d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
  assert(draws==before+3);
  surface.PolyFlags=PF_Unlit;
  additive=0;red=197;green=123;blue=82;
  d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
  assert(draws==before+4);
  surface.PolyFlags=0;
  lm.Format=TEXF_RGBA8;additive=0;
  red=40.f*197/255;green=40.f*123/255;blue=40.f*82/255;
  d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
  assert(draws==before+5);
  lm.Format=TEXF_RGBA7;
 }
 // The archived flyby uses a 35 percent floor. Apply it before channel scaling.
 d.WorldLightFloor=35;additive=0;
 float lit=(80.f*.65f+255.f*.35f)*2.f/255.f;
 red=197*lit;green=123*lit;blue=82*lit;
 d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 assert(draws==31);
 d.WorldLightFloor=100;additive=0;red=197;green=123;blue=82;
 d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 assert(draws==33);d.WorldLightFloor=0;
 d.VQModulate=0;expectedMod=0;additive=0;red=green=blue=255;
 d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 assert(draws==34);
 return 0;
}
'''
# Exercise the actual constructor assignments and ini reads with missing and explicit keys.
r=frame['r']
keys=('UseLightmaps','VQModulate','WorldLightFloor','UseMipmaps','UseBlitPresent',
      'VQPlace','VQTile','VQMips','UseBilinear','ShinySurfaces','VolumetricLighting')
defaults=r[r.index('void UCIFRenderDevice::SetOptionDefaults'):r.index('        StatCifErrs ')]
init='\n'.join(l for l in defaults.splitlines() if l.strip().split(' ',1)[0] in keys)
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
 int UseLightmaps,VQMips,VQModulate,WorldLightFloor,UseMipmaps,UseBlitPresent;
 int VQPlace,VQTile,UseBilinear,ShinySurfaces,VolumetricLighting;
 for(int j=0;j<4;j++){
  config.supplied=j;config.level=j==1?0:(j==2?-1:101);
'''+init+reads+r'''
  if(!j){
   assert(UseLightmaps==1 && VQModulate==1 && WorldLightFloor==35);
   assert(UseMipmaps && !UseBlitPresent && VQPlace && !VQTile && !VQMips);
   assert(!UseBilinear && ShinySurfaces && VolumetricLighting);
  }
  else assert(!UseLightmaps && !VQModulate && WorldLightFloor==(j==3?100:0));
 }
 printf("Lighting defaults, explicit zero and range checks passed.\n");
''')
Path('lighting.cpp').write_text(code)
run(['cl','/nologo','/O2','/MT','/IInc','lighting.cpp'],check=True)
run([str(Path('lighting.exe').resolve())],check=True)
