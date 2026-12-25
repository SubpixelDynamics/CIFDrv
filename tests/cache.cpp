#define private public
#include "../Src/CifTextureCache.cpp"
#undef private
FCifProfiler GCifProfile;
static bool failPal,failReg,failUnreg,failDestroy;
static int pals,regs;
static C3D_EC WINAPI palette(C3D_ECI_TMAP_TYPE,void* p,C3D_PHTXPAL h){
    if(failPal) return (C3D_EC)1;
    pals++;*h=p;return C3D_EC_OK;
}
static C3D_EC WINAPI reg(C3D_PTMAP t,C3D_PHTX h){
    if(failReg) return (C3D_EC)1;
    regs++;*h=t->apvLevels[0];return C3D_EC_OK;
}
static C3D_EC WINAPI unreg(C3D_HTX){if(failUnreg)return (C3D_EC)1;regs--;return C3D_EC_OK;}
static C3D_EC WINAPI destroy(C3D_HTXPAL){if(failDestroy)return (C3D_EC)1;pals--;return C3D_EC_OK;}
PFN_ATI3DCIF_TextureReg FCifApi::TextureReg=reg;
PFN_ATI3DCIF_TextureUnreg FCifApi::TextureUnreg=unreg;
PFN_ATI3DCIF_TexturePaletteCreate FCifApi::TexturePaletteCreate=palette;
PFN_ATI3DCIF_TexturePaletteDestroy FCifApi::TexturePaletteDestroy=destroy;
void FCifApi::LogError(const char*){}
static void checkRGB16(){
    static WORD src[65536],dst[65536];
    FMipmapBase mip={256,256,src};
    for(int n=0;n<65536;n++)src[n]=(WORD)n;
    for(int mode=0;mode<4;mode++){
        C3D_ETEXFMT fmt=(mode&1)?C3D_ETF_RGB1555:C3D_ETF_RGB565;
        int masked=mode&2;
        CifConvertMipDisplay(&mip,NULL,TEXF_RGB16,fmt,dst,masked);
        for(int i=0;i<65536;i++){
            int r=i>>11,g=(i>>5)&63,b=i&31;
            WORD ref=CifPackDisplay((r<<3)|(r>>2),(g<<2)|(g>>4),(b<<3)|(b>>2),fmt);
            if(masked && fmt==C3D_ETF_RGB1555)ref|=0x8000;
            assert(dst[i]==ref);
        }
    }
}
#if defined(_MSC_VER) && defined(_M_IX86)
static void checkMMX(){
    if(!IsProcessorFeaturePresent(PF_MMX_INSTRUCTIONS_AVAILABLE)){
        puts("MMX unavailable, scalar checks only");
        return;
    }
    GIsMMX=1;
    checkRGB16();
    // Compare all source bytes, including unusual RGBA7 high bits and zero
    // alpha. Vary the alignment, threshold and every possible scalar tail.
    static DWORD pixels[4096+4];
    static WORD expected[4096+8],actual[4096+8];
    const INT formats[]={TEXF_RGBA7,TEXF_RGBA8,TEXF_RGB16,TEXF_P8};
    const INT sizes[]={1,3,4,15,16,17,18,19,63,256,4096};
    WORD palette[256];
    for(int p=0;p<256;p++)palette[p]=(WORD)(p*193);
    DWORD seed=123;
    for(int j=0;j<4100;j++){
        seed=seed*1664525u+1013904223u;
        pixels[j]=(j%4)?seed:(seed&0xffffff);
    }
    for(int f=0;f<4;f++)
    for(int mode=0;mode<4;mode++)
    for(int offset=0;offset<4;offset++)
    for(int k=0;k<sizeof(sizes)/sizeof(sizes[0]);k++){
        FMipmapBase mip={sizes[k],1,pixels+offset};
        C3D_ETEXFMT fmt=(mode&1)?C3D_ETF_RGB1555:C3D_ETF_RGB565;
        memset(expected,0x5a,sizeof(expected));
        memset(actual,0x5a,sizeof(actual));
        GIsMMX=0;
        CifConvertMipDisplay(&mip,palette,formats[f],fmt,expected+offset+1,mode&2);
        GIsMMX=1;
        CifConvertMipDisplay(&mip,palette,formats[f],fmt,actual+offset+1,mode&2);
        assert(!memcmp(actual,expected,sizeof(actual)));
        // An omitted EMMS leaves the x87 stack full.
        int result;
        __asm {
            fld1
            fistp result
        }
        assert(result==1);
    }
    GIsMMX=0;
    puts("MMX/scalar conversion, bounds and x87 checks passed");
}
#endif

static void checkPalette(){
    // P8 never requires MMX. Exercise every palette entry, short mip size
    // and scalar tail against an independent lookup with guard words.
    BYTE source[259];
    WORD palette[256],out[261];
    for(int j=0;j<256;j++)palette[j]=(WORD)(j*251+0x8000);
    for(int i=0;i<259;i++)source[i]=(BYTE)(i*73);
    for(int n=1;n<=259;n++){
        FMipmapBase mip={n,1,source};
        out[0]=out[n+1]=0x5aa5;
        CifConvertMipDisplay(&mip,palette,TEXF_P8,C3D_ETF_RGB1555,out+1,1);
        assert(out[0]==0x5aa5 && out[n+1]==0x5aa5);
        for(int k=0;k<n;k++)assert(out[k+1]==palette[source[k]]);
    }
}

static void checkMipFilter(){
    // Compare packed four-way averaging with independent channel sums.
    DWORD seed=37;
    for(int fmt=0;fmt<2;fmt++){
        for(int step=0;step<65536;step++){
            WORD src[4],result;
            int r=2,g=2,b=2,alpha=2,shift=fmt?11:10;
            for(int i=0;i<4;i++){
                seed=seed*1664525u+1013904223u;
                src[i]=(WORD)(seed>>16);
                r+=(src[i]>>shift)&31;g+=(src[i]>>5)&(fmt?63:31);
                b+=src[i]&31;alpha+=src[i]>>15;
            }
            CifSynthMipDisplay(src,2,2,&result,fmt?C3D_ETF_RGB565:C3D_ETF_RGB1555,0,0);
            assert(result==((r/4<<shift)|(g/4<<5)|(b/4)|(fmt?0:alpha/4<<15)));
        }
    }
    WORD a[]={0,0x7fff,0x7fff,0},b[]={0x7fff,0,0,0x7fff};
    WORD c[]={0xffff,0,0xffff,0},out[2];
    CifSynthMipDisplay(a,2,2,out,C3D_ETF_RGB1555,0,0);
    CifSynthMipDisplay(b,2,2,out+1,C3D_ETF_RGB1555,0,0);
    assert(out[0]==0x4210 && out[1]==out[0]);
    CifSynthMipDisplay(c,1,4,out,C3D_ETF_RGB565,0,0);
    assert(out[0]==0x8410 && out[1]==out[0]);
    CifSynthMipDisplay(c,4,1,out,C3D_ETF_RGB1555,1,0);
    assert(out[0]==0xffff && out[1]==0xffff);
    c[0]=0;
    CifSynthMipDisplay(c,2,2,out,C3D_ETF_RGB1555,1,0);
    assert(!out[0]);
    CifSynthMipDisplay(c,2,2,out,C3D_ETF_RGB565,1,0);
    assert(!out[0]);
    WORD key[]={0xf800,0xf800,0x001f,0x001f};
    CifSynthMipDisplay(key,2,2,out,C3D_ETF_RGB565,1,0xf800);
    assert(out[0]==0x001f);
    WORD odd[9]={0};
    out[1]=0x1234;
    CifSynthMipDisplay(odd,3,3,out,C3D_ETF_RGB1555,0,0);
    assert(out[0]==0 && out[1]==0x1234);
}
int main(){
    checkMipFilter();
    checkPalette();
    checkRGB16();
#if defined(_MSC_VER) && defined(_M_IX86)
    checkMMX();
#endif
    FCifDDraw dd;
    FCifTextureCache c;
    assert(c.Init(1,0,0,0,0,&dd,C3D_EPF_RGB565,NULL,NULL));
    c.SetVQPlace(1);
    DWORD off=c.Alloc(128);
    assert(off==0);
    FCifStaged v;
    v.bVQ=1;v.CacheID=1;v.NumLevels=1;
    v.MaxMapXSizeLg2=v.MaxMapYSizeLg2=8;
    v.BlockBytes=v.LevelBytes[0]=16384;
    v.Texels=(WORD*)calloc(1,16384);v.Codebook=(BYTE*)calloc(1,2048);
    failPal=true;assert(!c.RegisterStaged(&v));
    assert(alive==1 && c.NumRanges==1 && c.Ranges[0].Offset==128);
    failPal=false;failReg=true;assert(!c.RegisterStaged(&v));
    assert(alive==1 && !pals && c.Ranges[0].Offset==128);
    c.SetVQPlace(0);assert(!c.RegisterStaged(&v));
    assert(c.NumRanges==1 && c.Ranges[0].Offset==128);
    c.Release(off,128);
    c.SetVQPlace(1);failReg=false;
    for(int i=1;i<=64;i++){v.CacheID=i;
        if(!v.Codebook) v.Codebook=(BYTE*)calloc(1,2048);
        BYTE* original=v.Codebook;
        assert(c.RegisterStaged(&v) && !v.Codebook && c.Find(i)->Codebook==original);}
    v.Codebook=(BYTE*)calloc(1,2048);v.CacheID=65;assert(!c.RegisterStaged(&v));
    c.SetFrame(1);assert(c.RegisterStaged(&v));
    assert(c.GetTotalBytes()==1048576 && alive==65 && pals==64);
    c.Exit();assert(!alive && !regs && !pals);
    assert(c.Init(1,0,1,0,0,&dd,C3D_EPF_RGB565,NULL,NULL));
    for(int maxc=0;maxc<256;maxc++) for(int v=0;v<256;v++)
        assert(CifScaleChannel(v,maxc)==min(255,(int)floor(v*255.0/(maxc?maxc:255))));
    WORD pixels[64]={0};FMipmapBase m={8,8,pixels};
    FTextureInfo f={0}; f.Format=TEXF_RGB16; f.Mips[0]=&m; f.NumMips=1;f.CacheID=99;
    FCifStaged* big=new FCifStaged;
    big->BlockBytes=2097152;big->CacheID=98;c.QueueStaged(big);
    c.SetInFrame(1);assert(!c.GetTexture(&f,0));c.ProcessStaged();assert(!regs);
    c.SetInFrame(0);c.ProcessStaged();assert(regs==1 && big->Attempts==1);
    FCifTexture* previous=c.Find(99);
    DWORD previousOffset=previous->BlockOffset;
    // Two outstanding animated uploads can reuse different buffer sizes.
    FCifStaged* other=new FCifStaged;
    other->Texels=(WORD*)appMalloc(32,TEXT("spare test"));
    other->BlockBytes=32;
    WORD* saved=other->Texels;
    c.QueueStaged(other);c.StageFree(other);
    assert(c.ExtraTexels[0]==saved && c.ExtraBytes[0]==32);
    {
        FCifStaged sample;
        FMipmapBase smallMip={4,4,pixels};FTextureInfo smallInfo=f;
        smallInfo.Mips[0]=&smallMip;
        assert(c.StageTexture(&sample,&smallInfo,0));
        assert(sample.Texels==saved && !c.ExtraTexels[0] && !c.ExtraBytes[0]);
    }
    WORD* spare=c.SpareTexels; assert(spare && c.SpareBytes==sizeof(pixels));
    c.SetInFrame(1);f.bRealtime=f.bRealtimeChanged=1;
    assert(c.GetTexture(&f,0) && !f.bRealtimeChanged && regs==1);
    assert(!c.SpareTexels && c.FindStaged(99)->Texels==spare);
    c.SetInFrame(0);
    failUnreg=true;
    c.ProcessStaged();
    assert(c.Find(99)==previous && regs==1 && c.GetStagedCount()==2);
    failUnreg=false;
    c.ProcessStaged();
    assert(regs==1 && c.GetStagedCount()==1 && c.Find(99)==previous && c.Find(99)->BlockOffset==previousOffset);
    assert(c.GetTotalBytes()==128);
    f.bRealtimeChanged=1;c.SetInFrame(1);
    assert(c.GetTexture(&f,0));c.SetInFrame(0);
    failReg=true;c.ProcessStaged();
    assert(!regs && !c.Find(99) && !c.GetTotalBytes());
    failReg=false;c.ProcessStaged();
    assert(regs==1 && c.Find(99) && c.GetTotalBytes()==128);
    f.bRealtimeChanged=1;c.SetInFrame(1);
    assert(c.GetTexture(&f,0));c.SetInFrame(0);
    failLock=1;c.ProcessStaged();
    assert(!regs && !c.Find(99) && !c.GetTotalBytes());
    failLock=0;c.ProcessStaged();
    assert(regs==1 && c.Find(99) && c.GetTotalBytes()==128);
    c.Exit();assert(!alive && !regs && !pals);


    assert(c.Init(1,0,1,0,0,&dd,C3D_EPF_RGB1555,NULL,NULL));
    FColor pal[256]; pal[1]=FColor(255,0,0,255);
    f.Palette=pal; f.Format=TEXF_P8; f.bRealtime=f.bRealtimeChanged=0;
    ((BYTE*)pixels)[1]=1;
    FCifTexture* plain=c.GetTexture(&f,0);
    assert(plain && plain==c.GetTexture(&f,1));
    WORD* stored=(WORD*)plain->hTX;
    assert(stored[0]==0 && stored[1]==0xfc00);
    {
        FCifStaged same,changed,scaled;
        assert(c.StageTexture(&same,&f,0) && same.Texels[1]==0xfc00);
        pal[1]=FColor(0,127,0,255);
        assert(c.StageTexture(&changed,&f,0) && changed.Texels[1]==0x81e0);
        FColor peak(255,127,255,255);
        f.MaxColor=&peak;
        assert(c.StageTexture(&scaled,&f,0) && scaled.Texels[1]==0x83e0);
        f.MaxColor=NULL;
        pal[1]=FColor(255,0,0,255);
    }
    failLock=1;c.OnSurfacesRestored();
    assert(!c.HeapReady() && !regs && !alive);
    failLock=0;c.OnSurfacesRestored();
    assert(c.HeapReady() && c.GetTexture(&f,1) && regs==1);
    c.Exit();assert(!alive && !regs);
    DWORD offsets[11],sizes[11],bytes;
    BYTE book[2048],*data;
    INT count,w,h,reason;
    for(int chain=0;chain<=1;chain++){
        assert(CifLoadVQT("tests/Synthetic.Patch.VQT",book,&count,&w,&h,
                offsets,sizes,&data,&bytes,&reason,chain));
        assert(w==64 && h==64 && sizes[0]==1024 && count==(chain?4:1));
        assert(bytes==(chain?1376:1024));
        BYTE original[1376];memcpy(original,data,bytes);free(data);
        C3D_BOOL tiled=0;
        assert(CifLoadVQT("tests/Synthetic.Patch.VQT",book,&count,&w,&h,
                offsets,sizes,&data,&bytes,&reason,chain,0,0,NULL,&tiled));
        if(chain){
            // Its last mip is only 8x8. All four levels must remain linear.
            assert(!tiled && !memcmp(data,original,bytes));
        }else{
            BYTE reference[1024];
            CifTileMap8(reference,original,32,32);
            assert(tiled && !memcmp(data,reference,1024));
        }
        free(data);
    }
    const char* file="tests/Synthetic.Patch.VQT";
    // Keep the game System directory small on FAT32. Support mixed installs.
    {
        char found[1024];
        assert(CreateDirectoryA("VQ",NULL));
        assert(CopyFileA(file,"VQ\\FolderTest.VQT",TRUE));
        assert(CopyFileA(file,"FolderTest.VQT",TRUE));
        assert(c.Init(1,0,0,0,0,&dd,C3D_EPF_RGB565,NULL,NULL) && c.VQSubdir);
        assert(CifFindVQT(TEXT("FolderTest"),found,sizeof(found),NULL,0,c.VQSubdir));
        assert(strstr(found,"\\VQ\\FolderTest.VQT"));
        assert(DeleteFileA("VQ\\FolderTest.VQT") && RemoveDirectoryA("VQ"));
        assert(CifFindVQT(TEXT("FolderTest"),found,sizeof(found),NULL,0,c.VQSubdir));
        assert(!strstr(found,"\\VQ\\FolderTest.VQT"));
        assert(DeleteFileA("FolderTest.VQT"));
        c.Exit();
    }

    C3D_BOOL mask=1;
    assert(CifLoadVQT(file,book,&count,&w,&h,offsets,sizes,&data,&bytes,&reason,0,32,32,&mask));
    assert(!mask && count==1 && w==32 && h==32 && bytes==256);
    FILE* src=fopen(file,"rb"); assert(src);
    BYTE expected[256];fseek(src,2068+1024,SEEK_SET);
    assert(fread(expected,1,256,src)==256 && !memcmp(data,expected,256));fclose(src);free(data);
    C3D_BOOL selectedTiled=0;
    BYTE selectedReference[256];
    CifTileMap8(selectedReference,expected,16,16);
    assert(CifLoadVQT(file,book,&count,&w,&h,offsets,sizes,&data,&bytes,&reason,0,32,32,&mask,&selectedTiled));
    assert(selectedTiled && count==1 && w==32 && h==32 && bytes==256);
    assert(!memcmp(data,selectedReference,256));
    free(data);
    assert(!CifLoadVQT(file,book,&count,&w,&h,offsets,sizes,&data,&bytes,&reason,0,32,16,&mask) && reason==9);
    assert(c.Init(1,0,0,0,0,&dd,C3D_EPF_RGB1555,NULL,NULL));
    assert(w==64 && h==64 && count==4);
    // Force two keys into one bucket, then evict the older one.
    char collision[40];
    for(int x=0;x<10000;x++){
        sprintf(collision,"Wall%d",x);
        if(c.VQMissBucket(collision)==c.VQMissBucket("Brick"))break;
    }
    assert(c.VQMissBucket(collision)==c.VQMissBucket("Brick"));
    c.RememberVQMiss("Brick");
    c.RememberVQMiss("bRiCk");
    assert(c.VQMissNum==1 && c.IsVQMiss("BRICK") && !c.IsVQMiss(collision));
    c.RememberVQMiss(collision);
    char oversized[261];memset(oversized,'Q',260);oversized[260]=0;
    c.RememberVQMiss(oversized);assert(c.VQMissNum==2);
    for(int k=0;k<520;k++){
        if(k==511)assert(!c.IsVQMiss("Brick") && c.IsVQMiss(collision));
        char key[32];sprintf(key,"Key%d",k);c.RememberVQMiss(key);
    }
    assert(c.IsVQMiss("Key519") && c.IsVQMiss("Key8") && !c.IsVQMiss("Key7"));
    for(int round=520;round<2050;round++){
        char key[32];sprintf(key,"Key%d",round);
        c.RememberVQMiss(key);
        sprintf(key,"key%d",round-512);assert(!c.IsVQMiss(key));
        sprintf(key,"KEY%d",round-511);assert(c.IsVQMiss(key));
    }
    assert(c.VQMissNum==512);
    c.SetVQPlace(0);assert(CopyFileA(file,"Synthetic.VQT",TRUE));
    UTexture texture={0};
    UObject font={NULL,"Font"};
    texture.Outer=&font;
    assert(CopyFileA(file,"Font.Synthetic.VQT",TRUE));
    f.Texture=&texture; f.CacheID=2999;
    FCifTexture* page=c.GetTexture(&f,0);
    assert(page && !page->bVQ);
    c.DestroyTexture(page);
    assert(DeleteFileA("Font.Synthetic.VQT"));
    texture.Outer=NULL;
    f.Texture=&texture; f.CacheID=3000; f.bParametric=1;
    assert(!c.GetTexture(&f,0)->bVQ);
    f.bParametric=0; f.CacheID=3001;
    FCifTexture* live=c.GetTexture(&f,0);
    assert(live && live->bVQ && c.GetVQRegOK()==1 && !live->bUseChroma && live->BlockBytes==32);
    c.SetInFrame(1);
    assert(!c.GetTexture(&f,1) && c.GetStagedCount()==1);
    c.SetInFrame(0);c.ProcessStaged();
    FCifTexture* opaque=live;
    live=c.GetTexture(&f,1);
    assert(live && !live->bVQ && !live->Codebook && pals==1 && c.GetVQRegOK()==1);
    assert(live==c.GetTexture(&f,0) && opaque->Codebook && opaque->hTX);
    assert(!opaque->HashNext);
    c.DestroyTexture(opaque);
    assert(!pals && live==c.GetTexture(&f,1));
    f.CacheID=3003;
    opaque=c.GetTexture(&f,0);
    assert(opaque && opaque->bVQ && !c.GetTexture(&f,1));
    c.ProcessStaged();
    live=c.GetTexture(&f,1);
    assert(live && !live->bVQ && pals==1);
    c.DestroyTexture(live);
    assert(!c.Find(f.CacheID));
    c.DestroyTexture(opaque);
    assert(!pals);
    f.CacheID=3002;
    c.SetInFrame(1);assert(!c.GetTexture(&f,0));c.SetInFrame(0);
    failPal=true;
    for(int retry=0;retry<8;retry++) c.ProcessStaged();
    assert(c.IsVQMiss("Synthetic") && !c.GetStagedCount());
    failPal=false;live=c.GetTexture(&f,0);assert(live && !live->bVQ);
    c.Exit();assert(!alive && !regs && !pals);
#if CIFDRV_ENGINE == 2
    assert(c.Init(1,0,0,0,0,&dd,C3D_EPF_RGB1555,NULL,NULL));
    c.SetFrame(0);c.SetVQPlace(0);
    f.CacheID=4000;f.bRealtimeChanged=1;
    c.Precache(&f,0);assert(f.bRealtimeChanged && !regs);
    f.bRealtimeChanged=0;c.SetInFrame(1);c.Precache(&f,0);c.SetInFrame(0);
    assert(!regs && !c.GetStagedCount());
    c.Precache(&f,1);assert(!regs && c.Warm.Missing==1);
    c.Precache(&f,0);c.Precache(&f,0);
    assert(regs==1 && c.Warm.Uploaded==1 && c.Warm.Resident==1);
    assert(c.Find(4000)->Speculative && c.GetTexture(&f,0) && !c.Find(4000)->Speculative);
    f.CacheID++;c.Precache(&f,0);
    assert(c.EvictOne() && c.Find(4000) && !c.Find(4001) && !c.EvictOne());
    DWORD reserved=c.Alloc(1048576-32);
    assert(reserved==32);
    for(int request=0;request<256;request++){f.CacheID++;c.Precache(&f,0);}
    assert(c.Warm.Full==256 && regs==1 && !c.GetStagedCount() && !c.GetRegisterFailures());
    c.Release(reserved,1048576-32);
    // A long run of unsuitable textures must stop before more VQT reads.
    c.ReportPrecache();
    int probes=c.GetVQLookups();
    for(int miss=0;miss<1108;miss++)c.Precache(&f,1);
    assert(c.GetVQLookups()-probes==64 && c.Warm.Limited==1044 && regs==1);
    c.ReportPrecache();
    int savedBytes=c.TotalBytes;
    c.TotalBytes=c.GetArenaBytes()/2;
    probes=c.GetVQLookups();
    c.Precache(&f,0);
    assert(c.GetVQLookups()==probes && !c.Warm.Probes);
    c.TotalBytes-=16;
    c.Precache(&f,0);
    assert(c.Warm.Probes==1 && regs==1 && !c.Find(f.CacheID));
    c.TotalBytes=savedBytes;
    failReg=true;c.Precache(&f,0);failReg=false;
    c.Precache(&f,0);assert(c.Warm.Failed==1 && !c.GetStagedCount() && regs==1);
    c.ReportPrecache();c.Precache(&f,0);assert(regs==2);
    failUnreg=true;assert(!c.EvictOne());failUnreg=false;
    assert(!c.Find(f.CacheID) && c.GetTotalBytes()==64 && regs==2 && pals==2);
    f.CacheID++;c.Precache(&f,0);
    failDestroy=true;assert(!c.EvictOne());failDestroy=false;
    assert(c.Warm.ReleaseErrors==2 && c.GetTotalBytes()==96 && regs==2 && pals==3);
    c.Exit();assert(!alive && !regs && !pals);
    assert(c.Init(1,0,0,0,0,&dd,C3D_EPF_RGB1555,NULL,NULL));
    failDestroy=failReg=true;c.Precache(&f,0);
    assert(!regs && pals==1 && c.NumTextures==1 && c.Textures[0]->Retired);
    assert(!c.Find(f.CacheID) && !c.GetStagedCount() && c.Textures[0]->Codebook);
    assert(!c.GetTexture(&f,0) && !c.GetStagedCount() && pals==2);
    c.SetInFrame(1);assert(!c.GetTexture(&f,0) && c.GetStagedCount()==1);
    c.SetInFrame(0);c.ProcessStaged();assert(!c.GetStagedCount() && pals==3);
    failDestroy=failReg=false;assert(c.GetTexture(&f,0));
    c.Exit();assert(!alive && !regs && !pals);
    puts("UT precache checks passed");
#endif
    assert(DeleteFileA("Synthetic.VQT"));
    puts("Cache checks passed"); return 0;
}
