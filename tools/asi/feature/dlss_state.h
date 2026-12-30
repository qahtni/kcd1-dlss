/* Part of kcd_dlss.c: offsets in the renderer object and the state of the upscaler. */
/* A_CONSOLE: IConsole* (gEnv->pConsole copy); GetCVar = vtable slot 23, ICVar::GetIVal = slot 2 */
#define R_DOWNSCALE_X 0x6764
#define R_DOWNSCALE_Y 0x6768
#define R_JITTER_X 0xf20
#define R_JITTER_Y 0xf24
#define R_RENDER_W 0xea90
#define R_RENDER_H 0xea94
#define R_NATIVE_W 0xeaa4
#define R_NATIVE_H 0xeaa8
#define R_SUPERSAMPLE 0xeab4
#define R_CUT 0xd594         /* u8, frames left of a camera cut: the game counts it down once a frame */
#define R_SWAPCHAIN 0x28f40   /* IDXGISwapChain *, the renderer's Present (vtable +0xa98) calls slot 8 on it */
static int g_autoexp = 1;                       /* debug: autoexp 0|1 */
#if DBG
static int g_cut_jt, g_mb_hid;                  /* jtcut N = jtest N at the next camera cut; how often the game's blur was taken over (camtrace) */
#endif
#define DLSS_FLAGS ((1 << 1) | (1 << 3) | (g_autoexp ? 1 << 6 : 0))   /* MVLowRes | DepthInverted | AutoExposure; IsHDR off */

typedef void (*PFN_Stretch)(BYTE *renderer, BYTE draw);
static PFN_Stretch g_orig_stretch;
static BYTE *g_wh_base;

static struct {
    ID3D11Device *dev;
    NGX_Handle *feature; NGX_Parameter *params;
    ID3D11Texture2D *out, *mv, *col, *shp; ID3D11ShaderResourceView *outsrv; ID3D11RenderTargetView *shprtv;   /* shp: the sharpened output */
    ID3D11Texture2D *fin; ID3D11RenderTargetView *finrtv; int hdr;   /* HDR: the colour DLSS reads, squeezed into 0..1 */
    ID3D11ShaderResourceView *colsrv;   /* col: DLAA's copy of the back buffer (the back buffer itself cannot be read) */
    UINT rw, rh, nw, nh; DXGI_FORMAT out_fmt;
    int quality, phases, phase, reset, hold;
    int disabled;             /* DLSS failed while running: native size until the player picks a mode again */
    int shp_failed;
    int efail, rebuilt;       /* EvaluateFeature errors in a row; the feature was already made again because of them */
    const char *why;          /* the reason, for the log and the player */
    unsigned int frames, errs;
    float jx, jy;             /* pixel jitter in effect for the frame being rendered now */
    float pjx, pjy;           /* 0.8.2: the jitter of the frame before (object velocity carries the difference, see g_vj) */
} g_dl;
