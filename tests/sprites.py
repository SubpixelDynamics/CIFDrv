"""Exercise real DrawTile and DrawGouraudPolygon with the frame harness."""
from pathlib import Path
from subprocess import run

frame = {}
exec(Path("tests/frame.py").read_text().split("Path('frame.cpp')")[0], frame)
code, cut = frame["code"], frame["cut"]
code = code[:code.index("void UCIFRenderDevice::CifRenderList")]
code = code.replace("struct UCIFRenderDevice {", """
struct FPlane {
    float X,Y,Z,W;
    FPlane operator+(FPlane b) const { FPlane r={X+b.X,Y+b.Y,Z+b.Z,W+b.W}; return r; }
    FPlane operator-(FPlane b) const { FPlane r={X-b.X,Y-b.Y,Z-b.Z,W-b.W}; return r; }
    FPlane operator*(float k) const { FPlane r={X*k,Y*k,Z*k,W*k}; return r; }
};
struct FTransTexture {FVector Point; FPlane Light,Fog; FLOAT U,V;};
struct FSpanBuffer {};
enum { PF_RenderFog=512 };
struct UCIFRenderDevice {
 int StatTiles;
 void DrawGouraudPolygon(FSceneNode*,FTextureInfo&,FTransTexture**,INT,DWORD,FSpanBuffer*);
 void DrawTile(FSceneNode*,FTextureInfo&,FLOAT,FLOAT,FLOAT,FLOAT,FLOAT,FLOAT,FLOAT,FLOAT,FSpanBuffer*,FLOAT,FPlane,FPlane,DWORD);
""")
code += cut("static FORCEINLINE FLOAT CifZmap", "static FORCEINLINE C3D_COLOR CifColor")
code += cut("static INT CifClipGouraud", "/*----")
code += cut("void UCIFRenderDevice::DrawTile", "/*----")
code += r"""
static int calls;
static C3D_VTCF captured[12];
void UCIFRenderDevice::CifRenderList(C3D_VLIST list,int n){
    assert(calls<2 && n==6);
    for(int i=0;i<n;i++)captured[6*calls+i]=*(C3D_VTCF*)list[i];
    calls++;
}
int main(){
    static UCIFRenderDevice d;
    C3D_VTCF buf[36]; void* ptrs[36];
    d.BatchVerts=buf;d.BatchPtrs=ptrs;d.BatchMaxTris=12;
    d.bFrameActive=d.SupportsFogMaps=1;
    FSceneNode scene={64,64,1,2,32,32,{0,0,8}};
    FTextureInfo tex={64,64,1,1};
    FPlane white={1,1,1,1};
    d.DrawTile(&scene,tex,-8,-4,16,16,0,0,16,16,NULL,2,white,white,0);
    d.DrawTile(&scene,tex,8,12,16,16,8,4,16,16,NULL,2,white,white,0);
    assert(d.BatchNumTris==4 && buf[0].x==1 && buf[0].y==2);
    assert(buf[0].s==8.f/128 && buf[0].t==4.f/128 && buf[2].s==16.f/128);
    assert(buf[6].s==8.f/128 && buf[8].s==24.f/128 && buf[8].t==20.f/128);
    assert(buf[8].w==0.5f && buf[8].r==255 && buf[8].a==255);
    d.BatchNumTris=0;
    FTransTexture p[3]={0};FTransTexture* ring[3]={p,p+1,p+2};
    p[0].Point.Z=0.5f;p[1].Point.Z=p[2].Point.Z=2;
    p[1].Point.X=1;p[2].Point.Y=1;
    for(int j=0;j<3;j++)p[j].Light=p[j].Fog=white;
    d.DrawGouraudPolygon(&scene,tex,ring,3,PF_RenderFog,NULL);
    d.FlushBatch();assert(calls==2);
    for(int i=0;i<6;i++){
        C3D_VTCF& a=captured[i];C3D_VTCF& b=captured[i+6];
        assert(a.x==b.x && a.y==b.y && a.z==b.z && a.w==b.w && b.a==255);
    }
    // The same palette scale applies to both RGB and VQ, including
    // generated near-plane vertices. Zero maxima leave a channel intact.
    FColor scale={0,60,200,255};
    FPlane tint={.5f,1.f,.25f,.75f};
    tex.MaxColor=&scale;
    for(int mode=0;mode<4;mode++){
        tex.Format=mode==3 ? TEXF_RGBA8 : TEXF_P8;
        d.tex.bVQ=mode==1 || mode==2;
        d.VQModulate=mode!=2;
        const float red=mode<2 ? 100.f : 127.5f;
        const float green=mode<2 ? 60.f : 255.f;
        for(int k=0;k<3;k++)p[k].Light=tint;
        calls=0;
        d.DrawGouraudPolygon(&scene,tex,ring,3,PF_RenderFog,NULL);
        d.FlushBatch();
        assert(calls==2);
        for(int v=0;v<6;v++){
            C3D_VTCF& base=captured[v];
            C3D_VTCF& fog=captured[v+6];
            assert(base.r==red && base.g==green && base.b==63.75f && base.a==255);
            assert(fog.r==255 && fog.g==255 && fog.b==255 && fog.a==255);
        }
        calls=0;
        d.DrawTile(&scene,tex,-2,0,8,8,0,0,8,8,NULL,1,tint,white,PF_Masked);
        d.FlushBatch();
        assert(calls==1 && captured[0].r==red && captured[0].g==green);
        assert(captured[0].b==63.75f && captured[0].a==255);
    }
    tex.Format=TEXF_P8;
    d.tex.bVQ=d.VQModulate=1;
    FCifFrame packet={0};
    d.Recording=1;d.Pending=&packet;
    GCifProfile.Active=1;
    d.DrawTile(&scene,tex,0,0,8,8,0,0,8,8,NULL,1,white,white,0);
    d.DrawTile(&scene,tex,8,0,8,8,8,0,8,8,NULL,1,white,white,0);
    assert(packet.Used==8 && GCifProfile.TileReuse==1 && packet.Vertices[4].s==.125f);
    assert(packet.Vertices[0].r==200 && packet.Vertices[4].g==60);
    tex.UScale=2;
    d.DrawTile(&scene,tex,16,0,8,8,8,0,8,8,NULL,1,white,white,0);
    assert(GCifProfile.TileReuse==1 && packet.Vertices[8].s==.0625f);
    d.DrawTile(&scene,tex,16,0,8,8,8,0,8,8,NULL,1,white,white,PF_NoSmooth);
    assert(GCifProfile.TileReuse==1);
    d.Recording=0;d.bHasZBuffer=1;d.BatchNumTris=0;calls=0;
    d.DrawGouraudPolygon(&scene,tex,ring,3,PF_RenderFog|PF_Masked,NULL);
    d.FlushBatch();
    assert(calls==2 && d.State.ZCmp==C3D_EZCMP_EQUAL);
    assert(!d.State.TMapEnable && d.State.TexOp==C3D_ETEXOP_NONE);
    for(int m=0;m<2;m++)for(int smooth=0;smooth<2;smooth++){
        d.UseMipmaps=0;d.UseVQBilinear=smooth;d.UseBilinear=!smooth;d.tex.bMipMapped=m;
        d.SetupFilter(&d.tex,0);
        assert(d.State.Filter==(m?(smooth?C3D_ETFILT_MIPLIN_MAG2BY2:C3D_ETFILT_MIPLIN_MAGPNT):
                          (smooth?C3D_ETFILT_MIN2BY2_MAG2BY2:C3D_ETFILT_MINPNT_MAGPNT)));
        d.SetupFilter(&d.tex,PF_NoSmooth);
        assert(d.State.Filter==C3D_ETFILT_MINPNT_MAGPNT);
    }
    free(packet.Vertices);free(packet.Commands);
    return 0;
}
"""
Path("sprites.cpp").write_text(code)
run(["cl","/nologo","/O2","/MT","/IInc","sprites.cpp"],check=True)
run([str(Path("sprites.exe").resolve())],check=True)
print("Clipped and unclipped tiles and near-clipped actor fog passed")
