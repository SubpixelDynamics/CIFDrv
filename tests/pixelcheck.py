"""From the CIFDrv repository root: python tests/pixelcheck.py path/to/System
Run in a spare extraction with an x86 VC6 shell, Python 3, numpy and Pillow.
No game files are changed. Output is local reference imagery, not a GPU capture."""
from pathlib import Path
import sys,subprocess,struct,tempfile,shutil
import numpy as np
from PIL import Image
root=Path(sys.argv[1]).resolve()
files=sorted(root.glob('*.VQT'))
assert files
cache=Path('tests/cache.cpp').read_text().split('int main()')[0].replace('../Src/', 'Src/')
cache+=r'''
int main(int argc,char** argv){
    FCifDDraw dd;
    FCifTextureCache c;
    UTexture obj;
    for(int i=1;i<argc;i++){
        FILE *file=fopen(argv[i],"rb");assert(file);
        DWORD header[5];assert(fread(header,4,5,file)==5);fclose(file);
        int h=header[1],w=header[2];
        FTextureInfo f={0};f.USize=w;f.VSize=h;f.Texture=&obj;f.CacheID=i;
        assert(CopyFileA(argv[i],"Synthetic.VQT",TRUE));
        for(int placement=0;placement<=1;placement++){
            assert(c.Init(2,1,0,0,0,&dd,C3D_EPF_RGB1555,NULL,NULL));
            c.SetVQPlace(placement);
            c.SetInFrame(1);assert(!c.GetTexture(&f,0));
            c.SetInFrame(0);c.ProcessStaged();
            FCifTexture *t=c.GetTexture(&f,0);
            if(!t || !t->bVQ){fprintf(stderr,"Rejected %s\n",argv[i]);return 2;}
            assert(c.GetVQRegOK()==1 && t->Codebook && t->hTX && t->NumLevels==1);
            assert(t->LevelBytes[0]==w*h/4);
            assert(fwrite(t->Codebook,1,2048,stdout)==2048);
            assert(fwrite(t->hTX,1,w*h/4,stdout)==(size_t)(w*h/4));
            c.Exit();assert(!alive && !regs && !pals);
        }
        assert(DeleteFileA("Synthetic.VQT"));
    }
    return 0;
}'''
cache=cache.replace('int main(int argc,char** argv){','#include <io.h>\n#include <fcntl.h>\nint main(int argc,char** argv){\n_setmode(_fileno(stdout),_O_BINARY);')
frame={}
exec(Path('tests/frame.py').read_text().split("Path('frame.cpp')")[0],frame)
geo=frame['code']
geo=geo[:geo.index(' C3D_VTCF* p=(C3D_VTCF*)v[0];')]+r'''
 assert(State.TMapLight==C3D_ETL_NONE && State.Filter==C3D_ETFILT_MIN2BY2_MAG2BY2);
 FILE *out=fopen("triangle.bin","wb");assert(out);
 for(int i=0;i<n;i++)assert(fwrite(v[i],sizeof(C3D_VTCF),1,out)==1);
 fclose(out);
}
int main(){
 static Surface z;
 static UCIFRenderDevice d;
 FCifDDraw& dd=d.DDraw;
 dd.ZSurf=&z;dd.Width=d.SizeX=400;dd.Height=d.SizeY=300;d.bHasZBuffer=1;
 FSceneNode frame={400,300,0,0,200,150,{0,0,200}};
 FTransform a[]={{ {-2048,-2048,4096} },{{2048,-2048,4096}},{{2048,2048,4096}},{{-2048,2048,4096}}};
 FSavedPoly poly={0,4,{a,a+1,a+2,a+3}};
 FSurfaceFacet f={0};f.Polys=&poly;f.MapCoords.XAxis.X=1;f.MapCoords.YAxis.Y=1;
 f.MapCoords.Origin=a[0].Point;
 FTextureInfo ti={128,128,32,32};FSurfaceInfo surface={0,&ti,0};
 C3D_VTCF pool[12];void* ptr[12];d.BatchVerts=pool;d.BatchPtrs=ptr;d.BatchMaxTris=4;
 d.tex.hTX=&ti;d.tex.bVQ=1;
 assert(d.BeginPass(1,0));
 d.DrawComplexSurface(&frame,surface,f);d.FlushBatch();
 return 0;
}'''
geo='#include <stdio.h>\n'+geo
def compile_test(name,src,tmp):
    (tmp/(name+'.cpp')).write_text(src)
    subprocess.run(['cl','/nologo','/MT','/O2','/I'+str(Path.cwd()),'/I'+str(Path('tests').resolve()),'/I'+str(Path('Inc').resolve()),name+'.cpp'],cwd=tmp,check=True)
    return str(tmp/(name+'.exe'))
def unpack(raw,w,h):
    cb=np.frombuffer(raw,dtype='<u2',count=1024).reshape(256,2,2)
    idx=np.frombuffer(raw,dtype='u1',offset=2048).reshape(h//2,w//2)
    p=cb[idx].transpose(0,2,1,3).reshape(h,w)
    return np.stack([(p>>11)*255//31,((p>>5)&63)*255//63,(p&31)*255//31],axis=2).astype('uint8')
def sample(tex,u,v):
    h,w=tex.shape[:2]
    x=u*w-.5;y=v*h-.5
    i=np.floor(x).astype(int);j=np.floor(y).astype(int)
    a=(x-i)[...,None];b=(y-j)[...,None]
    c=(tex[j%h,i%w]*(1-a)+tex[j%h,(i+1)%w]*a)*(1-b)+(tex[(j+1)%h,i%w]*(1-a)+tex[(j+1)%h,(i+1)%w]*a)*b
    return np.rint(c).astype('uint8')
def render(tex,tri,depth):
    y,x=np.mgrid[:300,:400]+.5
    buf=np.zeros((300,400,3),dtype='uint8')
    hit=np.zeros_like(x,dtype=bool)
    z=np.full_like(x,depth)
    for t in tri:
        a,b,c=t
        weights=np.linalg.solve(np.array([t[:,0],t[:,1],[1,1,1]]),np.stack([x,y,x*0+1]).reshape(3,-1)).T.reshape(300,400,3)
        q=weights@t[:,2:6]
        draw=(weights.min(axis=-1)>=-1e-9)&(q[:,:,0]<=z)
        vals=q[draw]
        buf[draw]=sample(tex,vals[:,1]/vals[:,3],vals[:,2]/vals[:,3])
        hit|=draw
        z[draw]=vals[:,0]
    return buf,hit.sum()
with tempfile.TemporaryDirectory(dir='.') as td:
    tmp=Path(td).resolve()
    exe=compile_test('upload',cache,tmp)
    subprocess.run([compile_test('draw',geo,tmp)],cwd=tmp,check=True)
    triangles=np.fromfile(tmp/'triangle.bin',dtype='<f4').reshape(2,3,10).astype(float)
    print('triangle z',triangles[:,:,2].min(),triangles[:,:,2].max())
    checked=0;skies=0
    for k in range(0,len(files),40):
        batch=files[k:k+40]
        raw=subprocess.check_output([exe,*map(str,batch)],cwd=tmp)
        pos=0
        for p in batch:
            src=p.read_bytes()
            tag,h,w=struct.unpack_from('<4sII',src)
            assert tag==b'1tqv'
            n=2048+w*h//4
            data=raw[pos:pos+n]
            assert data==raw[pos+n:pos+2*n]==src[20:20+n],p
            pos+=2*n;checked+=1
            if p.stem.lower() in ('genfluid.sky.nghsky3','genfluid.sky.ntskyt'):
                tex=unpack(data,w,h)
                assert (w,h)==(128,128)
                buf,count=render(tex,triangles,65535)
                blank,badcount=render(tex,triangles,0)
                assert count==40000 and badcount==0 and not blank.any()
                y,x=np.mgrid[:200,:200]+.5
                ref=sample(tex,x/200,y/200)
                delta=np.abs(buf[50:250,100:300].astype(int)-ref.astype(int))
                assert delta.max()<=1 and buf.any()
                print(p.stem,'covered',count,'nonblack',np.any(buf!=0,axis=2).sum(),'max channel difference',delta.max(),'zero-depth control',badcount)
                Image.fromarray(buf).save(p.stem+'-reference.png')
                skies+=1
        assert pos==len(raw)
    print('Textures verified in both upload modes',checked,'sky cases',skies)
    assert skies==2



