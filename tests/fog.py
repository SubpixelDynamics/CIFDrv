"""Verify production world lighting, fog, transparency and depth state with synthetic surfaces."""
from pathlib import Path
from subprocess import run
frame={}
exec(Path('tests/frame.py').read_text().split("Path('frame.cpp')")[0],frame)
s=frame['code']
s=s[:s.index('void UCIFRenderDevice::CifRenderList')]+r'''
void UCIFRenderDevice::CifRenderList(C3D_VLIST v,int n){
 assert(active && n==6);
 C3D_VTCF* p=(C3D_VTCF*)v[0];
 if(draws==1||draws==3){
  assert(!State.TMapEnable && State.ZMode==C3D_EZMODE_TESTON);
  assert(State.ZCmp==(draws==3?C3D_EZCMP_EQUAL:C3D_EZCMP_LEQUAL));
  assert(State.BlendSrc==C3D_EASRC_ONE && State.BlendDst==C3D_EADST_INVSRCALPHA);
  assert(p->r==120 && p->g==40 && p->b==20 && p->a==128);
 }else{
  assert(State.TMapEnable);
  if(draws==4 || draws==5){
   assert(fabs(p->r-64)<.01 && fabs(p->g-128)<.01 && fabs(p->b-32)<.01);
   assert(State.ZMode==C3D_EZMODE_TESTON);
   assert(State.BlendSrc==(draws==4?C3D_EASRC_ONE:C3D_EASRC_DSTCLR));
   assert(State.BlendDst==(draws==4?C3D_EADST_INVSRCCLR:C3D_EADST_SRCCLR));
  }else assert(p->r==255 && p->g==255 && p->b==255);
 }
 draws++;
}
'''+s[s.index('int main(){'):s.index(' d.ClearZ(&frame);')]+r'''
 BYTE bgra[]={10,20,60,64};
 FMipmapBase mip={1,1,bgra};
 FTextureInfo fog={1,1,1,1};
 fog.Format=TEXF_RGBA7;fog.NumMips=1;fog.Mips[0]=&mip;
 surface.FogMap=&fog;
 d.SupportsFogMaps=d.VQModulate=d.MaskTexop=1;d.WorldLightFloor=35;
 FColor maxColor={32,128,64,255};ti.MaxColor=&maxColor;
 for(int i=0;i<6;i++){
  if(i==2)d.SupportsFogMaps=0;
  if(i==3)d.tex.bVQ=0;
  if(i==4){d.SupportsFogMaps=1;mip.DataPtr=NULL;}
  surface.PolyFlags=i==1?PF_Masked:i==2?PF_Translucent:i==3?PF_Modulated:0;
  d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 }
 assert(d.StatFogMaps==2 && draws==8);
 return 0;
}
'''
Path('fog.cpp').write_text(s)
run(['cl','/nologo','/O2','/MT','/IInc','fog.cpp'],check=True)
run([str(Path('fog.exe').resolve())],check=True)
print('Fog colour, opacity, selection, masked depth, palette correction and blending passed.')
