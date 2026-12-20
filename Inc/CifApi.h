#ifndef _CIF_API_H_
#define _CIF_API_H_

/*===============================================================================
  CifApi.h - Self-contained ATI 3D CIF (3D C Interface) declarations.

  Derived from the ATI 3D Rage Pro SDK 4.1 header ATI3DCIF.H (rev 2.41).
  The CIF runtime (ati3dcif.dll) is NOT part of Windows 98 and is loaded
  dynamically (LoadLibrary/GetProcAddress) at run time, so this build needs
  no ATI import library and no ATI SDK headers.  Tested against
  ati3dcif.dll version 4.10.2640 (Rage Pro driver, blending/composite/
  specular capable).

  CIF facts this code relies on (from the SDK manual):
   - Vertices are submitted in homogeneous SCREEN space: x/y in pixels with
     the origin at the top-left of the viewport, z = z-buffer value,
     s/t = texture coords, w = perspective divisor.  The hardware performs an
     orthographic screen transform; the application does the perspective.
   - Final texture coordinate = s/w, t/w (interpolated perspective-correct).
   - Vertex colors r,g,b are floating point in the range 0..255.
   - Vertex alpha drives both the alpha-blender and hardware fog: with
     C3D_ERS_FOG_EN enabled the per-vertex fog blending factor is taken from
     the vertex alpha, blending toward C3D_ERS_FG_CLR.
   - The Z buffer pitch is specified in PIXELS (same as the draw pitch).
   - TEXTURE MODEL (CORRECTED by CIFPROBE 2.3 round GFX1, machine-proven on
     the target box): TextureReg accepts ANY host pointer but NEVER copies
     the data (1500 sysmem textures = zero VRAM change), and the Rage Pro
     fetches texels ONLY from local video memory.  System-memory mip
     pointers sample garbage; a DDraw vidmem texture surface registered via
     its lpSurface samples pixel-exact (probe tests 14a/14b).  Mip level
     pointers must point into local VRAM - one DirectDraw surface used as a
     sub-allocated arena is the proven heap model (the GFX2 probe measures
     whether DDraw sysmem surfaces also fetch, before anything relies on
     that).
===============================================================================*/

#pragma pack(push, 8)

#ifndef WINAPI
#define WINAPI __stdcall
#endif
#ifndef CDECL
#define CDECL __cdecl
#endif

/*------------------------------------------------------------------
  Fundamental types
------------------------------------------------------------------*/
typedef unsigned int    C3D_BOOL;       // 0 == FALSE, >0 == TRUE
typedef int             C3D_INT32;
typedef unsigned int    C3D_UINT32;
typedef unsigned short  C3D_UINT16;
typedef unsigned char   C3D_UINT8;
typedef float           C3D_FLOAT32;
typedef void*           C3D_PVOID;

#define C3D_FORCE_SIZE  0x7FFFFFFF

/*------------------------------------------------------------------
  Error codes
------------------------------------------------------------------*/
typedef enum {
        C3D_EC_OK           = 0,
        C3D_EC_GENFAIL      = 1,
        C3D_EC_MEMALLOCFAIL = 2,
        C3D_EC_BADPARAM     = 3,
        C3D_EC_UNUSED0      = 4,
        C3D_EC_BADSTATE     = 5,
        C3D_EC_NOTIMPYET    = 6,
        C3D_EC_UNUSED1      = 7,
        C3D_EC_CHIPCAPABILITY = 8,
        C3D_EC_NUM          = 9,
        C3D_EC_FORCE_U32    = C3D_FORCE_SIZE
} C3D_EC;

/*------------------------------------------------------------------
  Rect / Color / Palette entry
------------------------------------------------------------------*/
typedef struct {
        C3D_INT32 top;
        C3D_INT32 left;
        C3D_INT32 bottom;
        C3D_INT32 right;
} C3D_RECT, * C3D_PRECT;

typedef union {
        struct {
                unsigned r: 8;
                unsigned g: 8;
                unsigned b: 8;
                unsigned a: 8;
        };
        C3D_UINT32 u32All;
} C3D_COLOR, * C3D_PCOLOR;

#define C3D_LOAD_PALETTE_ENTRY     0x40
#define C3D_NO_LOAD_PALETTE_ENTRY  0x00

typedef union {
        struct {
                unsigned r: 8;
                unsigned g: 8;
                unsigned b: 8;
                unsigned flags: 8;
        };
        C3D_UINT32 u32All;
} C3D_PALETTENTRY, * C3D_PPALETTENTRY;

/*------------------------------------------------------------------
  Vertex formats (only C3D_EV_VTCF is supported by the hardware)
------------------------------------------------------------------*/
typedef enum {
        C3D_EV_VTCF     = 3,
        C3D_EV_TLVERTEX = 4,
        C3D_EV_NUM      = 5,
        C3D_EV_FORCE_U32 = C3D_FORCE_SIZE
} C3D_EVERTEX, * C3D_PEVERTEX;

typedef struct {
        C3D_FLOAT32 x, y, z;      // screen space position, z = z-buffer value
        C3D_FLOAT32 s, t, w;      // texcoords (final = s/w, t/w), w = perspective
        C3D_FLOAT32 r, g, b, a;   // vertex color 0..255, a = alpha / fog factor
} C3D_VTCF, * C3D_PVTCF;

/*------------------------------------------------------------------
  Primitive / shading / blending enums
------------------------------------------------------------------*/
typedef enum {
        C3D_EPRIM_LINE  = 0,
        C3D_EPRIM_TRI   = 1,
        C3D_EPRIM_QUAD  = 2,
        C3D_EPRIM_RECT  = 3,
        C3D_EPRIM_POINT = 4,
        C3D_EPRIM_NUM   = 5,
        C3D_EPRIM_FORCE_U32 = C3D_FORCE_SIZE
} C3D_EPRIM, * C3D_PEPRIM;

typedef enum {
        C3D_ESH_NONE  = 0,
        C3D_ESH_SOLID = 1,
        C3D_ESH_FLAT  = 2,
        C3D_ESH_SMOOTH= 3,
        C3D_ESH_NUM   = 4,
        C3D_ESH_FORCE_U32 = C3D_FORCE_SIZE
} C3D_ESHADE, * C3D_PESHADE;

typedef enum {
        C3D_EASRC_ZERO        = 0,
        C3D_EASRC_ONE         = 1,
        C3D_EASRC_DSTCLR      = 2,
        C3D_EASRC_INVDSTCLR   = 3,
        C3D_EASRC_SRCALPHA    = 4,
        C3D_EASRC_INVSRCALPHA = 5,
        C3D_EASRC_DSTALPHA    = 6,
        C3D_EASRC_INVDSTALPHA = 7,
        C3D_EASRC_NUM         = 8,
        C3D_EASRC_FORCE_U32   = C3D_FORCE_SIZE
} C3D_EASRC, * C3D_PEASRC;

typedef enum {
        C3D_EADST_ZERO          = 0,
        C3D_EADST_ONE           = 1,
        C3D_EADST_SRCCLR        = 2,
        C3D_EADST_INVSRCCLR     = 3,
        C3D_EADST_SRCALPHA      = 4,
        C3D_EADST_INVSRCALPHA   = 5,
        C3D_EADST_DSTALPHA      = 6,
        C3D_EADST_INVDSTALPHA   = 7,
        C3D_EADST_NUM           = 8,
        C3D_EADST_FORCE_U32     = C3D_FORCE_SIZE
} C3D_EADST, * C3D_PEADST;

/*------------------------------------------------------------------
  Texture management
------------------------------------------------------------------*/
typedef void*  C3D_HTX;        // handle to a texture
typedef C3D_HTX*  C3D_PHTX;
typedef void*  C3D_HTXPAL;     // handle to a texture palette
typedef C3D_HTXPAL* C3D_PHTXPAL;

// Primitive set pointers.
typedef void*  C3D_VSTRIP;     // pointer to contiguous vertex array
typedef void** C3D_VLIST;      // array of pointers to vertices
typedef void** C3D_PVARRAY;

typedef enum {
        C3D_ECI_TMAP_TRUE_COLOR = 0,   // no palette
        C3D_ECI_TMAP_4BIT_HI    = 1,
        C3D_ECI_TMAP_4BIT_LOW   = 2,
        C3D_ECI_TMAP_8BIT       = 3,   // 256 entry palette
        C3D_ECI_TMAP_VQ         = 4,   // 256 entry codebook
        C3D_ECI_TMAP_NUM        = 5,
        C3D_ECI_TMAP_FORCE_U32  = C3D_FORCE_SIZE
} C3D_ECI_TMAP_TYPE;

typedef enum {
        C3D_ETL_NONE        = 0,       //  TEXout = Tclr
        C3D_ETL_MODULATE    = 1,       //  TEXout = Tclr * CInt
        C3D_ETL_ALPHA_DECAL = 2,       //  TEXout = (Tclr*Talp)+(CInt*(1-Talp))
        C3D_ETL_NUM         = 3,
        C3D_ETL_FORCE_U32   = C3D_FORCE_SIZE
} C3D_ETLIGHT, * C3D_PETLIGHT;

typedef enum {
        C3D_ETPC_NONE  = 0,
        C3D_ETPC_ONE   = 1,
        C3D_ETPC_TWO   = 2,
        C3D_ETPC_THREE = 3,            // recommended default
        C3D_ETPC_FOUR  = 4,
        C3D_ETPC_FIVE  = 5,
        C3D_ETPC_SIX   = 6,
        C3D_ETPC_SEVEN = 7,
        C3D_ETPC_EIGHT = 8,
        C3D_ETPC_NINE  = 9,
        C3D_ETPC_NUM   = 10,
        C3D_ETPC_FORCE_U32 = C3D_FORCE_SIZE
} C3D_ETPERSPCOR, * C3D_PETPERSPCOR;

typedef enum {
        C3D_ETFILT_MINPNT_MAGPNT   = 0, // point min / point mag
        C3D_ETFILT_MINPNT_MAG2BY2  = 1, // point min / bilinear mag
        C3D_ETFILT_MIN2BY2_MAG2BY2 = 2, // bilinear min / bilinear mag
        C3D_ETFILT_MIPLIN_MAGPNT   = 3, // mip point min / point mag
        C3D_ETFILT_MIPLIN_MAG2BY2  = 4, // mip point min / bilinear mag
        C3D_ETFILT_MIPTRI_MAG2BY2  = 5, // not supported on Rage Pro
        C3D_ETFILT_MIN2BY2_MAGPNT  = 6,
        C3D_ETFILT_NUM             = 7,
        C3D_ETFILT_FORCE_U32       = C3D_FORCE_SIZE
} C3D_ETEXFILTER, * C3D_PETEXFILTER;

typedef enum {
        C3D_ETEXOP_NONE      = 0,
        C3D_ETEXOP_CHROMAKEY = 1,      // texels == chroma color are not drawn
        C3D_ETEXOP_ALPHA     = 2,
        C3D_ETEXOP_ALPHA_MASK= 3,
        C3D_ETEXOP_NUM       = 4,
        C3D_ETEXOP_FORCE_U32 = C3D_FORCE_SIZE
} C3D_ETEXOP, * C3D_PETEXOP;

typedef enum {
        C3D_EPF_RGB1555 = 3,           // 1b Alpha, 5b R, 5b G, 5b B (16)
        C3D_EPF_RGB565  = 4,           // 0b Alpha, 5b R, 6b G, 5b B (16)
        C3D_EPF_RGB8888 = 6,           // 8b A, 8b R, 8b G, 8b B (32)
        C3D_EPF_RGB332  = 7,
        C3D_EPF_Y8      = 8,
        C3D_EPF_YUV422  = 11,
        C3D_EPF_FORCE_U32   = C3D_FORCE_SIZE
} C3D_EPIXFMT, * C3D_PEPIXFMT;

typedef enum {
        C3D_ETF_CI4    = 1,
        C3D_ETF_CI8    = 2,            // 8bpp pseudocolor (UE1 palettized path!)
        C3D_ETF_RGB1555= 3,
        C3D_ETF_RGB565 = 4,
        C3D_ETF_RGB8888= 6,
        C3D_ETF_RGB332 = 7,
        C3D_ETF_Y8     = 8,
        C3D_ETF_YUV422 = 11,
        C3D_ETF_RGB4444= 15,
        C3D_ETF_VQ     = 20,
        C3D_ETF_FORCE_U32  = C3D_FORCE_SIZE
} C3D_ETEXFMT, * C3D_PETEXFMT;

typedef enum {
        C3D_ETEXTILE_DEFAULT = 0,
        C3D_ETEXTILE_OFF     = 1,
        C3D_ETEXTILE_ON      = 2,
        C3D_ETEXTILE_MAX     = 3,
        C3D_ETEXTILE_FORCE_U32 = C3D_FORCE_SIZE
} C3D_ETEXTILE, * C3D_PETEXTILE;

#define cu32MAX_TMAP_LEV 11

typedef struct {
        C3D_UINT32      u32Size;
        C3D_BOOL        bMipMap;
        C3D_PVOID       apvLevels[cu32MAX_TMAP_LEV]; // host pointers to mip levels
        C3D_UINT32      u32MaxMapXSizeLg2;
        C3D_UINT32      u32MaxMapYSizeLg2;
        C3D_ETEXFMT     eTexFormat;
        C3D_COLOR       clrTexChromaKey;
        C3D_HTXPAL      htxpalTexPalette;
        C3D_BOOL        bClampS;
        C3D_BOOL        bClampT;
        C3D_BOOL        bAlphaBlend;
        C3D_ETEXTILE    eTexTiling;
} C3D_TMAP, * C3D_PTMAP;

// Rage Pro composite unit (2nd texture blend) - CAPS2_TEXTURE_COMPOSITE
typedef enum {
        C3D_ETEXCOMPFCN_BLEND    = 0,  // use C3D_ERS_COMPOSITE_FACTOR (0..15)
        C3D_ETEXCOMPFCN_MOD      = 1,
        C3D_ETEXCOMPFCN_ADD_SPEC = 2,  // not implemented in driver 4.10.2640
        C3D_ETEXCOMPFCN_MAX      = 3,
        C3D_ETEXCOMPFCN_FORCE_U32 = C3D_FORCE_SIZE
} C3D_ETEXCOMPFCN, * C3D_PETEXCOMPFCN;

/*------------------------------------------------------------------
  Z buffering
------------------------------------------------------------------*/
typedef enum {
        C3D_EZMODE_OFF           = 0,
        C3D_EZMODE_TESTON        = 1,
        C3D_EZMODE_TESTON_WRITEZ = 2,
        C3D_EZMODE_MAX           = 3,
        C3D_EZMODE_FORCE_U32     = C3D_FORCE_SIZE
} C3D_EZMODE, * C3D_PEZMODE;

typedef enum {
        C3D_EZCMP_NEVER   = 0,
        C3D_EZCMP_LESS    = 1,
        C3D_EZCMP_LEQUAL  = 2,
        C3D_EZCMP_EQUAL   = 3,
        C3D_EZCMP_GEQUAL  = 4,
        C3D_EZCMP_GREATER = 5,
        C3D_EZCMP_NOTEQUAL= 6,
        C3D_EZCMP_ALWAYS  = 7,
        C3D_EZCMP_MAX     = 8,
        C3D_EZCMP_FORCE_U32 = C3D_FORCE_SIZE
} C3D_EZCMP, * C3D_PEZCMP;

/*------------------------------------------------------------------
  Module capability flags
------------------------------------------------------------------*/
#define C3D_CAPS1_BASE            0x00000000
#define C3D_CAPS1_FOG             0x00000001
#define C3D_CAPS1_POINT           0x00000002
#define C3D_CAPS1_RECT            0x00000004
#define C3D_CAPS1_Z_BUFFER        0x00000008
#define C3D_CAPS1_CI4_TMAP        0x00000010
#define C3D_CAPS1_CI8_TMAP        0x00000020
#define C3D_CAPS1_LOAD_OBJECT     0x00000040
#define C3D_CAPS1_DITHER_EN       0x00000080
#define C3D_CAPS1_ENH_PERSP       0x00000100
#define C3D_CAPS1_SCISSOR         0x00000200
#define C3D_CAPS1_PROFILE_IF      0x01000000

#define C3D_CAPS2_TEXTURE_COMPOSITE        0x00000001  // Rage3: 2nd texture unit
#define C3D_CAPS2_TEXTURE_CLAMP            0x00000002
#define C3D_CAPS2_DESTINATION_ALPHA_BLEND  0x00000004
#define C3D_CAPS2_TEXTURE_TILING           0x00000008

typedef struct {
        C3D_UINT32 u32Size;
        C3D_UINT32 u32FrameBuffBase;
        C3D_UINT32 u32OffScreenHeap;
        C3D_UINT32 u32OffScreenSize;
        C3D_UINT32 u32TotalRAM;
        C3D_UINT32 u32ASICID;
        C3D_UINT32 u32ASICRevision;
        C3D_UINT32 u32CIFCaps1;
        C3D_UINT32 u32CIFCaps2;
        C3D_UINT32 u32CIFCaps3;
        C3D_UINT32 u32CIFCaps4;
        C3D_UINT32 u32CIFCaps5;
} C3D_3DCIFINFO, * PC3D_3DCIFINFO;

/*------------------------------------------------------------------
  Rendering context + state IDs
------------------------------------------------------------------*/
typedef void*  C3D_HRC;
typedef void*  C3D_PRSDATA;

typedef enum {
        C3D_ERS_FG_CLR          = 0,   // C3D_COLOR   fog color
        C3D_ERS_VERTEX_TYPE     = 1,   // C3D_EVERTEX
        C3D_ERS_PRIM_TYPE       = 2,   // C3D_EPRIM
        C3D_ERS_SOLID_CLR       = 3,   // C3D_COLOR
        C3D_ERS_SHADE_MODE      = 4,   // C3D_ESHADE
        C3D_ERS_TMAP_EN         = 5,   // C3D_BOOL
        C3D_ERS_TMAP_SELECT     = 6,   // C3D_HTX
        C3D_ERS_TMAP_LIGHT      = 7,   // C3D_ETLIGHT
        C3D_ERS_TMAP_PERSP_COR  = 8,   // C3D_ETPERSPCOR
        C3D_ERS_TMAP_FILTER     = 9,   // C3D_ETEXFILTER
        C3D_ERS_TMAP_TEXOP      = 10,  // C3D_ETEXOP
        C3D_ERS_ALPHA_SRC       = 11,  // C3D_EASRC
        C3D_ERS_ALPHA_DST       = 12,  // C3D_EADST
        C3D_ERS_SURF_DRAW_PTR   = 13,  // pointer to pointer to surface
        C3D_ERS_SURF_DRAW_PITCH = 14,  // pitch in PIXELS (multiple of 8)
        C3D_ERS_SURF_DRAW_PF    = 15,  // C3D_EPIXFMT
        C3D_ERS_SURF_VPORT      = 16,  // C3D_RECT
        C3D_ERS_FOG_EN          = 17,  // C3D_BOOL
        C3D_ERS_DITHER_EN       = 18,  // C3D_BOOL
        C3D_ERS_Z_CMP_FNC       = 19,  // C3D_EZCMP
        C3D_ERS_Z_MODE          = 20,  // C3D_EZMODE
        C3D_ERS_SURF_Z_PTR      = 21,  // pointer to pointer to z buffer
        C3D_ERS_SURF_Z_PITCH    = 22,  // pitch in PIXELS
        C3D_ERS_SURF_SCISSOR    = 23,  // C3D_RECT
        C3D_ERS_COMPOSITE_EN            = 24, // Rage3: C3D_BOOL
        C3D_ERS_COMPOSITE_SELECT        = 25, // Rage3: C3D_HTX (non mip-mapped)
        C3D_ERS_COMPOSITE_FNC           = 26, // Rage3: C3D_ETEXCOMPFCN
        C3D_ERS_COMPOSITE_FACTOR        = 27, // Rage3: C3D_UINT32 (0..15, BLEND)
        C3D_ERS_COMPOSITE_FILTER        = 28, // Rage3: C3D_ETEXFILTER
        C3D_ERS_COMPOSITE_FACTOR_ALPHA  = 29, // Rage3: C3D_BOOL
        C3D_ERS_LOD_BIAS_LEVEL          = 30, // Rage3: C3D_UINT32
        C3D_ERS_ALPHA_DST_TEST_ENABLE   = 31, // Rage3: C3D_BOOL
        C3D_ERS_ALPHA_DST_TEST_FNC      = 32, // Rage3: C3D_EACMP
        C3D_ERS_ALPHA_DST_WRITE_SELECT  = 33, // Rage3: C3D_EASEL
        C3D_ERS_ALPHA_DST_REFERENCE     = 34, // Rage3: C3D_UINT32
        C3D_ERS_SPECULAR_EN             = 35, // Rage3: C3D_BOOL
        C3D_ERS_ENHANCED_COLOR_RANGE_EN = 36, // Rage3: C3D_BOOL
        C3D_ERS_NUM             = 37,
        C3D_ERS_FORCE_U32       = C3D_FORCE_SIZE
} C3D_ERSID, * C3D_PERSID;

#define SET_CIF_COLOR(exp, red, grn, blu, alp) \
        (exp).r = (C3D_UINT8)(red); \
        (exp).g = (C3D_UINT8)(grn); \
        (exp).b = (C3D_UINT8)(blu); \
        (exp).a = (C3D_UINT8)(alp);

/*------------------------------------------------------------------
  Function pointer typedefs - resolved from ati3dcif.dll at run time.
  (Export forensics, machine-verified by CIFPROBE.EXE on the Rage Pro box:
   the runtime exports every entry point TWICE and NEVER plain - as
   "_ATI3DCIF_Init@0", the stdcall-decorated implementation, and as
   "ATI3DCIF_Init_lib", an exported function POINTER that must be
   dereferenced.  FCifApi::Load tries the plain name, then the decorated
   name, then the _lib pointer, so every known CIF runtime resolves.)
------------------------------------------------------------------*/
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_Init)(void);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_Term)(void);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_GetInfo)(PC3D_3DCIFINFO p3DCIFInfo);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_TextureReg)(C3D_PTMAP ptmapToReg, C3D_PHTX phtmap);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_TextureUnreg)(C3D_HTX htxToUnreg);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_TexturePaletteCreate)(C3D_ECI_TMAP_TYPE epalette, void* pPalette, C3D_PHTXPAL phtpalCreated);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_TexturePaletteDestroy)(C3D_HTXPAL htxpalToDestroy);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_TexturePaletteAnimate)(C3D_HTXPAL htxpalToAnimate, C3D_UINT32 u32StartIndex, C3D_UINT32 u32NumEntries, C3D_PPALETTENTRY pclrPalette);
typedef C3D_HRC  (WINAPI *PFN_ATI3DCIF_ContextCreate)(void);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_ContextDestroy)(C3D_HRC hRC);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_ContextSetState)(C3D_HRC hRC, C3D_ERSID eRStateID, C3D_PRSDATA pRStateData);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_RenderBegin)(C3D_HRC hRC);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_RenderEnd)(void);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_RenderPrimStrip)(C3D_VSTRIP vStrip, C3D_UINT32 u32NumVert);
typedef C3D_EC   (WINAPI *PFN_ATI3DCIF_RenderPrimList)(C3D_VLIST vList, C3D_UINT32 u32NumVert);

/*------------------------------------------------------------------
  FCifApi - dynamic loader for ati3dcif.dll
------------------------------------------------------------------*/
class FCifApi
{
public:
        static C3D_BOOL Load();          // LoadLibrary + resolve all pointers
        static void Unload();
        static void LogError( const char* Msg ); // OutputDebugString + optional log

        static PFN_ATI3DCIF_Init                  Init;
        static PFN_ATI3DCIF_Term                  Term;
        static PFN_ATI3DCIF_GetInfo               GetInfo;
        static PFN_ATI3DCIF_TextureReg            TextureReg;
        static PFN_ATI3DCIF_TextureUnreg          TextureUnreg;
        static PFN_ATI3DCIF_TexturePaletteCreate  TexturePaletteCreate;
        static PFN_ATI3DCIF_TexturePaletteDestroy TexturePaletteDestroy;
        static PFN_ATI3DCIF_TexturePaletteAnimate TexturePaletteAnimate;
        static PFN_ATI3DCIF_ContextCreate         ContextCreate;
        static PFN_ATI3DCIF_ContextDestroy        ContextDestroy;
        static PFN_ATI3DCIF_ContextSetState       ContextSetState;
        static PFN_ATI3DCIF_RenderBegin           RenderBegin;
        static PFN_ATI3DCIF_RenderEnd             RenderEnd;
        static PFN_ATI3DCIF_RenderPrimStrip       RenderPrimStrip;
        static PFN_ATI3DCIF_RenderPrimList        RenderPrimList;
};

#pragma pack(pop)

#endif // _CIF_API_H_
