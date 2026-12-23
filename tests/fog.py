"""Verify production world lighting, fog, transparency and depth state with synthetic surfaces."""
from pathlib import Path
from subprocess import run
frame={}
exec(Path('tests/frame.py').read_text().split("Path('frame.cpp')")[0],frame)
s=frame['code']
s=s.replace("struct FCifProj", "static int projections;\nstruct FCifProj", 1)
s=s.replace("FCifProj P;\n        P.W", "FCifProj P; ++projections;\n        P.W", 1)
s=s[:s.index('void UCIFRenderDevice::CifRenderList')]+r'''
int rings,probe;
void UCIFRenderDevice::CifRenderList(C3D_VLIST v,int n){
 if(probe){
  if(!State.TMapEnable){
   C3D_VTCF* q=(C3D_VTCF*)v[0];
   assert((probe==2 && q->r==2 && q->a==0) || (probe==3 && q->a==2 && q->r==0));
  }
  draws++;return;
 }
 if(rings){
  assert(n==6 || n==12);
  for(int j=0;j<n;j++){
   C3D_VTCF* vertex=(C3D_VTCF*)v[j];
   if(draws>=rings){
    assert(!State.TMapEnable);
    assert(vertex->r==(vertex->x==100?40:120) && vertex->a==128);
   }else assert(State.TMapEnable);
  }
  draws+=n/6;
  return;
 }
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
 // Switching between masked formats and opaque draws must reset the texel operation.
 d.SetPolyBlend(&d.tex,PF_Masked);
 assert(d.State.TexOp==C3D_ETEXOP_CHROMAKEY);
 d.tex.bVQ=0;
 d.SetPolyBlend(&d.tex,PF_Masked);
 assert(d.State.TexOp==C3D_ETEXOP_ALPHA_MASK);
 d.SetPolyBlend(&d.tex,0);
 assert(d.State.TexOp==C3D_ETEXOP_NONE);
 d.tex.bVQ=1;
 BYTE bgra[]={10,20,60,64};
 FMipmapBase mip={1,1,bgra};
 FTextureInfo fog={1,1,1,1};
 fog.Format=TEXF_RGBA7;fog.NumMips=1;fog.Mips[0]=&mip;
 surface.FogMap=&fog;
 d.SupportsFogMaps=d.VQModulate=1;d.WorldLightFloor=35;
 FColor maxColor={32,128,64,255};ti.MaxColor=&maxColor;
 for(int i=0;i<6;i++){
  if(i==2)d.SupportsFogMaps=0;
  if(i==3)d.tex.bVQ=0;
  if(i==4){d.SupportsFogMaps=1;mip.DataPtr=NULL;}
  surface.PolyFlags=i==1?PF_Masked:i==2?PF_Translucent:i==3?PF_Modulated:0;
  d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 }
 assert(d.StatFogMaps==2 && draws==8);
 // 128 four-vertex rings fit. The last ring takes the normal fog path.
 FSavedPoly chain[129];
 for(int j=0;j<129;j++){
  chain[j]=poly;chain[j].Next=j<128?chain+j+1:NULL;
 }
 f.Polys=chain;
 BYTE pair[]={10,20,20,64,10,20,60,64};
 mip.USize=fog.USize=2;mip.DataPtr=pair;
 fog.UScale=2048;fog.Pan.X=2048;
 surface.PolyFlags=0;d.tex.bVQ=1;
 draws=projections=0;rings=129;
 d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 // Only the first four base vertices and the uncached final fog ring project.
 assert(draws==2*rings && projections==8);
 // The next facet must start with an empty point cache, even for the same addresses.
 draws=projections=0;
 d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 assert(draws==2*rings && projections==8);
 // Only transparent black is invisible. Alpha alone still darkens the scene.
 f.Polys=&poly;memset(pair,0,sizeof(pair));GCifProfile.Active=1;
 for(probe=1;probe<=3;probe++){
  pair[2]=pair[6]=probe==2;pair[3]=pair[7]=probe==3;
  draws=0;
  d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
  assert(draws==(probe==1?1:2));
  assert(d.State.TMapEnable==(probe==1));
 }
 assert(GCifProfile.EmptyFog==1);GCifProfile.Active=0;probe=0;
 // A fully rejected ring must invalidate the previous facet's saved entry.
 f.Polys=&poly;
 for(int t=0;t<4;t++)a[t].Point.Z=.5f;
 draws=projections=0;
 d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 assert(!draws && !projections);
 return 0;
}
'''
Path('fog.cpp').write_text(s)
run(['cl','/nologo','/O2','/MT','/IInc','fog.cpp'],check=True)
run([str(Path('fog.exe').resolve())],check=True)
print('Fog colour, opacity, selection, masked depth, palette correction and blending passed.')
