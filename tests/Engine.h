#include <assert.h>
#include <stdio.h>
#include <math.h>
#include "CifApi.h"
#define guard(x)
#define unguard
enum { NAME_Init, NAME_Log, NAME_Error };
static void debugf(int,const char*,...) {}
#define appMalloc(n,t) malloc(n)
#define appFree free
#define appMemcpy memcpy
#define appMemzero(p,n) memset(p,0,n)
#define appStrlen strlen
#define appStrcat strcat
#define appStricmp _stricmp
#define appFloor floor
#define Max max
#define Min min
#define Clamp(x,l,h) min(max(x,l),h)
static int GIsMMX;
typedef float FLOAT;
typedef unsigned __int64 QWORD;
enum { TEXF_P8, TEXF_RGBA7, TEXF_RGB16, TEXF_RGBA8 };
struct FColor { BYTE R,G,B,A; FColor(BYTE r=0,BYTE g=0,BYTE b=0,BYTE a=0):R(r),G(g),B(b),A(a){} };
struct UObject {
    UObject* Outer;
    const char* Name;
    UObject* GetOuter(){return Outer;}
    UObject* GetClass(){return this;}
    const char* GetName(){return Name ? Name : "Synthetic";}
};
typedef UObject UTexture;
struct FMipmapBase { INT USize,VSize; void* DataPtr; };
struct FTextureInfo {
    int bParametric,bRealtime,bRealtimeChanged,Format,NumMips,UClamp,VClamp,USize,VSize;
    QWORD CacheID;
    UTexture* Texture;
    FMipmapBase* Mips[12];
    FColor *Palette,*MaxColor;
    void Load(){}
};
static int alive,failLock;
struct FakeSurface {
    bool locked;
    void* data;
    FakeSurface(DWORD size):locked(false),data(malloc(size)){alive++;}
    void Release(){assert(!locked);free(data);alive--;delete this;}
};
typedef FakeSurface* LPDIRECTDRAWSURFACE;
struct FCifDDraw {
    FakeSurface* CreateOffscreenVram(DWORD n,void** p,DWORD* pitch){
        FakeSurface* a=new FakeSurface(n); *p=a->data; *pitch=1024;return a;
    }
    bool LockSurface(FakeSurface* a,void** p,DWORD* pitch){
        if(failLock)return false; assert(!a->locked);a->locked=true;*p=a->data;*pitch=1024;return true;
    }
    FakeSurface* CreateTextureVram(DWORD w,DWORD h,void** p){
        FakeSurface* a=new FakeSurface(w*h);DWORD pitch;LockSurface(a,p,&pitch);return a;
    }
    void UnlockSurface(FakeSurface* a){assert(a->locked);a->locked=false;}
    void ReleaseVramSurface(FakeSurface* a){a->Release();}
};
