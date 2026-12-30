/* fg.h - frame generation (1.1.0). Included by kcd_dlss.c, uses its log, config and motion-vector code.
 *
 * KCD1 is a D3D11 game and every frame generation library needs D3D12, so with FrameGeneration on the game gets our own IDXGISwapChain:
 *   - its back buffer is a D3D11 texture shared with a D3D12 device on the same adapter; the game draws into it as always;
 *   - Present copies it into AMD's frame generation swap chain (FidelityFX SDK, amd_fidelityfx_framegeneration_dx12.dll, MIT), which
 *     makes one extra frame between two game frames and paces both. It runs on NVIDIA, AMD and Intel.
 * The inputs are the ones DLSS already gets: depth and motion vectors at render size, plus the upscaled image before the UI is drawn
 * ("HUD-less"), so the UI is taken from the finished picture and not smeared.
 * GPU order: the D3D11 queue signals a shared fence, the D3D12 queue waits for it, works, signals, the D3D11 queue waits for that.
 * A frame without DLSS input (menu, loading screen, video) is shown as it is, nothing is generated from old data.
 * Exclusive fullscreen is replaced by a borderless window over the whole monitor (the game is told that it is fullscreen).
 * Anything that fails while the swap chain is made = the game's own swap chain is made instead, as without frame generation.
 *
 * Two libraries can sit behind the swap chain (g_fg.sl):
 *   0  AMD FidelityFX (FSR 3), every card, one extra frame (2x)
 *   1  NVIDIA DLSS Frame Generation through Streamline (fgsl.cpp), GeForce RTX 40 (2x) and RTX 50 (2x, 3x, 4x and up), when its DLLs are there
 * FrameGeneration = 2, 3, 4 ... is the multiplier (1 = 2x); a card that cannot do that many frames makes as many as it can. */
#include <stdint.h>
#include <stdbool.h>
#include <d3d11_4.h>
#include <d3d12.h>
#include <dxgi1_5.h>
#include <api/include/ffx_api.h>
#include <framegeneration/include/ffx_framegeneration.h>
#include <framegeneration/include/dx12/ffx_api_framegeneration_dx12.h>
#include "fgsl.h"

#define FG_DLL L"\\amd_fidelityfx_framegeneration_dx12.dll"
#define FG_SL_DLL L"\\sl.interposer.dll"
#define FG_SL_MODEL L"\\nvngx_dlssg.dll"
#define FG_RING 3
static const GUID FG_IID_IUnknown = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID FG_IID_DXGIObject = { 0xaec22fb8, 0x76f3, 0x4639, { 0x9b, 0xe0, 0x28, 0xeb, 0x43, 0xa6, 0x7a, 0x2e } };
static const GUID FG_IID_DXGIDeviceSubObject = { 0x3d3e0379, 0xf9de, 0x4d58, { 0xbb, 0x6c, 0x18, 0xd6, 0x29, 0x92, 0xf1, 0xa6 } };
static const GUID FG_IID_SwapChain = { 0x310d36a0, 0xd2e7, 0x4c0a, { 0xaa, 0x04, 0x6a, 0x9d, 0x23, 0xb8, 0x88, 0x6a } };
static const GUID FG_IID_DXGIResource1 = { 0x30961379, 0x4609, 0x4a41, { 0x99, 0x8e, 0x54, 0xfe, 0x56, 0x7e, 0xe0, 0xc1 } };
static const GUID FG_IID_Device11 = { 0xdb6f6ddb, 0xac77, 0x4e88, { 0x82, 0x53, 0x81, 0x9d, 0xf9, 0xbb, 0xf1, 0x40 } };
static const GUID FG_IID_Device11_5 = { 0x8ffde202, 0xa0e7, 0x45df, { 0x9e, 0x01, 0xe8, 0x37, 0x80, 0x1b, 0x5e, 0xa0 } };
static const GUID FG_IID_Context11_4 = { 0x917600da, 0xf58c, 0x4c33, { 0x98, 0xd8, 0x3e, 0x15, 0xb3, 0x90, 0xfa, 0x24 } };
static const GUID FG_IID_Fence11 = { 0xaffde9d1, 0x1df7, 0x4bb7, { 0x8a, 0x34, 0x0f, 0x46, 0x25, 0x1d, 0xab, 0x80 } };
static const GUID FG_IID_Device12 = { 0x189819f1, 0x1db6, 0x4b57, { 0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7 } };
static const GUID FG_IID_Queue12 = { 0x0ec870a6, 0x5d7e, 0x4c22, { 0x8c, 0xfc, 0x5b, 0xaa, 0xe0, 0x76, 0x16, 0xed } };
static const GUID FG_IID_Alloc12 = { 0x6102dee4, 0xaf59, 0x4b09, { 0xb9, 0x99, 0xb4, 0x4d, 0x73, 0xf0, 0x9b, 0x24 } };
static const GUID FG_IID_List12 = { 0x5b160d0f, 0xac1b, 0x4185, { 0x8b, 0xa8, 0xb3, 0xae, 0x42, 0xa5, 0xa4, 0x55 } };
static const GUID FG_IID_Fence12 = { 0x0a753dcf, 0xc4d8, 0x4b91, { 0xad, 0xf6, 0xbe, 0x5a, 0x60, 0xd9, 0x5a, 0x76 } };
static const GUID FG_IID_Factory5 = { 0x7632e1f5, 0xee65, 0x4dca, { 0x87, 0xfd, 0x84, 0xcd, 0x75, 0xf8, 0x83, 0x8d } };
static const GUID FG_IID_Factory2 = { 0x50c83a1c, 0xe072, 0x4c48, { 0x87, 0xb0, 0x36, 0x30, 0xfa, 0x36, 0xa6, 0xd0 } };
static const GUID FG_IID_SwapChain4 = { 0x3d585d5a, 0xbd4a, 0x489e, { 0xb1, 0xf4, 0x3d, 0xbc, 0xb6, 0x45, 0x2f, 0xfb } };
static const GUID FG_IID_Res12 = { 0x696442be, 0xa72e, 0x4059, { 0xbc, 0x79, 0x5b, 0x5c, 0x98, 0x04, 0x0f, 0xad } };

typedef HRESULT (WINAPI *PFN_D3D12CreateDevice_)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);
typedef HRESULT (STDMETHODCALLTYPE *PFN_CreateSwapChain_)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **);
typedef struct { ID3D11Texture2D *t11; ID3D12Resource *t12; ID3D11RenderTargetView *rtv; UINT w, h; DXGI_FORMAT f; } FgTex;   /* one texture, seen from both devices */

static struct {
    IDXGISwapChain com;                    /* what the game holds (first member: the object pointer) */
    LONG ref;
    HMODULE dll; PfnFfxCreateContext Create; PfnFfxDestroyContext Destroy; PfnFfxConfigure Configure; PfnFfxQuery Query; PfnFfxDispatch Dispatch;
    ID3D11Device *d11; ID3D11Device5 *d11_5; ID3D11DeviceContext *ctx; ID3D11DeviceContext4 *ctx4; ID3D11Fence *f11;
    ID3D12Device *d12; ID3D12CommandQueue *q; ID3D12CommandAllocator *alloc[FG_RING]; ID3D12GraphicsCommandList *list[FG_RING]; UINT64 slot_v[FG_RING];
    ID3D12Fence *f12; UINT64 v; HANDLE ev;
    IDXGISwapChain4 *sc; ID3D12Resource *buf[2]; ffxContext scctx, fgctx; UINT fg_w, fg_h; int fg_failed, tear;
    DXGI_SWAP_CHAIN_DESC desc; BOOL fs; UINT w, h; HWND wnd; LONG cover_busy; volatile int hold;   /* hold: frames without generation after a window change */
    FgTex bb, hud, dep, mv, fin; ID3D11PixelShader *dps; int dps_failed;
    int have, reset, gen, on;              /* have: this frame has DLSS input; gen: make a frame at this Present; on: what the swap chain was last told */
    UINT rw, rh; float jx, jy, nearz, farz, fov, pos[3], up[3], right[3], fwd[3];
    UINT64 id; LARGE_INTEGER t_last, freq; float ms;
    unsigned presents, made, skipped, errs; DWORD t_stat; unsigned stat_p, stat_m;
    UINT dbg; int only, dump;              /* console: fgdebug, fgonly, fgdump */
    ID3D12Device *d12p;                    /* Streamline's proxy of the device: the queue and the swap chain use it, so it stays */
    int sl, told_max; unsigned told_status;   /* DLSS Frame Generation instead of FSR 3 */
    int ten, owed, sdr, hdr; unsigned hd_n; float peak;              /* with the KCDHDR plugin: 10-bit buffers filled from fin; hdr: Windows takes HDR10 now (-1 = not asked yet) */
    FgslIn in; float pv[16], pp[16], pc[3];   /* its input, and the camera of the frame before */
} g_fg;
static HRESULT (WINAPI *g_real_cdf1)(REFIID, void **);
#define FG_LOG_ERR(what, r) do { if (g_fg.errs++ < 12) LOG(log_s("fg: " what " failed: "); log_x((ULONG_PTR)(DWORD)(r))); } while (0)

static float fg_atan(float x) { float r; __asm__("fld1; fpatan" : "=t"(r) : "0"(x)); return r; }
static float fg_len3(const float *a) { float s = a[0] * a[0] + a[1] * a[1] + a[2] * a[2], r; __asm__("fsqrt" : "=t"(r) : "0"(s)); return r; }

static int fg_file(const WCHAR *name); static int fg_sl_files(void);
static void fg_msg(uint32_t type, const wchar_t *m) { static int n; if (n++ < 40) LOG(log_s(type == 0 ? "fg: FidelityFX error: " : "fg: FidelityFX: "); log_w(m)); }

static struct FfxApiResource fg_res(ID3D12Resource *r, uint32_t fmt, UINT w, UINT h, uint32_t state)
{
    struct FfxApiResource o; memset(&o, 0, sizeof o);
    o.resource = r; o.state = state;
    o.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D; o.description.format = fmt; o.description.width = w; o.description.height = h;
    o.description.depth = 1; o.description.mipCount = 1; o.description.flags = FFX_API_RESOURCE_FLAGS_NONE; o.description.usage = FFX_API_RESOURCE_USAGE_READ_ONLY;
    return o;
}

/* CPU waits until the D3D12 queue has finished everything so far (before textures or buffers are thrown away) */
static int fg_wait_value(UINT64 v, DWORD ms)   /* 0: not finished in time. The loop also swallows the late signal of an earlier wait that ran out of time */
{
    DWORD t0 = GetTickCount(), dt;
    while (g_fg.f12 && ID3D12Fence_GetCompletedValue(g_fg.f12) < v) {
        dt = GetTickCount() - t0;
        if (dt >= ms || FAILED(ID3D12Fence_SetEventOnCompletion(g_fg.f12, v, g_fg.ev))) { FG_LOG_ERR("GPU wait", 0); return 0; }
        WaitForSingleObject(g_fg.ev, ms - dt);
    }
    return 1;
}
static void fg_idle(void)
{
    if (!g_fg.q || !g_fg.f12) return;
    if (g_fg.ctx) ID3D11DeviceContext_Flush(g_fg.ctx);
    if (SUCCEEDED(ID3D12CommandQueue_Signal(g_fg.q, g_fg.f12, ++g_fg.v))) fg_wait_value(g_fg.v, 10000);
}

/* ---- HDR: the KCDHDR plugin draws the game's picture after the tone map with 16 bits per colour and turns it into HDR10. With frame generation the swap chain
 * is ours, so it does that through the functions it exports (kcdhdr_api.h): bb is still what the game draws to, fin the finished 10-bit picture. ---- */
#include "kcdhdr_api.h"
#define FG_FMT (g_fg.ten ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM)
#define FG_FFX_FMT (g_fg.ten ? FFX_API_SURFACE_FORMAT_R10G10B10A2_UNORM : FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM)
static struct { PFN_KCDHDR_Attach Attach; PFN_KCDHDR_State State; PFN_KCDHDR_Convert Convert; PFN_KCDHDR_FrameEnd FrameEnd; } g_hd;
static int g_fg_broken;                    /* the swap chain could not be made: KCDHDR may make its own */
static int fg_hd_find(void)
{
    HMODULE m = GetModuleHandleW(L"KCDHDR.asi"); if (!m) return 0;
    g_hd.Attach = (PFN_KCDHDR_Attach)(void *)GetProcAddress(m, "KCDHDR_Attach"); g_hd.State = (PFN_KCDHDR_State)(void *)GetProcAddress(m, "KCDHDR_State");
    g_hd.Convert = (PFN_KCDHDR_Convert)(void *)GetProcAddress(m, "KCDHDR_Convert"); g_hd.FrameEnd = (PFN_KCDHDR_FrameEnd)(void *)GetProcAddress(m, "KCDHDR_FrameEnd");
    return g_hd.Attach && g_hd.State && g_hd.Convert && g_hd.FrameEnd;
}
__declspec(dllexport) int KCDDLSS_OwnsSwapChain(void) { return g_cfg.fg && !g_fg_broken && (!g_mac || g_mac_fg) && (fg_file(FG_DLL) || fg_sl_files()); }
static void fade_free(void);
static void fg_tex_free(FgTex *t) { fade_free(); REL(t->rtv); REL(t->t12); REL(t->t11); t->w = t->h = 0; }
static int fg_tex(FgTex *t, UINT w, UINT h, DXGI_FORMAT f)
{
    D3D11_TEXTURE2D_DESC d; IDXGIResource1 *r1 = NULL; HANDLE sh = NULL; HRESULT hr;
    if (t->t11 && t->t12 && t->w == w && t->h == h && t->f == f) return 1;
    if (t->t11) { fg_idle(); fg_tex_free(t); }
    memset(&d, 0, sizeof d);
    d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = f; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    d.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    hr = ID3D11Device_CreateTexture2D(g_fg.d11, &d, NULL, &t->t11);
    if (SUCCEEDED(hr)) hr = ID3D11Texture2D_QueryInterface(t->t11, &FG_IID_DXGIResource1, (void **)&r1);
    if (SUCCEEDED(hr)) hr = IDXGIResource1_CreateSharedHandle(r1, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL, &sh);
    if (SUCCEEDED(hr)) hr = ID3D12Device_OpenSharedHandle(g_fg.d12, sh, &FG_IID_Res12, (void **)&t->t12);
    if (SUCCEEDED(hr)) hr = ID3D11Device_CreateRenderTargetView(g_fg.d11, (ID3D11Resource *)t->t11, NULL, &t->rtv);
    if (sh) CloseHandle(sh);
    REL(r1);
    if (FAILED(hr)) { FG_LOG_ERR("shared texture", hr); fg_tex_free(t); return 0; }
    t->w = w; t->h = h; t->f = f;
    return 1;
}

static int fg_file(const WCHAR *name)
{
    WCHAR p[MAX_PATH + 80]; DWORD a;
    p[0] = 0; wcat(p, MAX_PATH + 80, g_dir); wcat(p, MAX_PATH + 80, name); a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
static int fg_sl_files(void) { return g_cfg.fgtype != 1 && (!g_wine || g_cfg.fgtype == 2) && fg_file(FG_SL_DLL) && fg_file(FG_SL_MODEL); }   /* on Linux only when asked for: not tested there */
static int fg_available(void) { return g_mac && !g_mac_fg ? 0 : fg_file(FG_DLL) || (g_rtx >= 4000 && fg_sl_files()); }   /* a library is there: the menu shows the Frame Generation row */
static int fg_multi(void)   /* 3x and 4x are possible: the menu shows them. Asked before Streamline runs too, so the card's name counts until it has answered */
{
    if (g_fg_menu) return 1;
    if (!fg_sl_files()) return 0;
    return fgsl_max() ? fgsl_max() >= 2 : g_rtx >= 5000;
}
static void fg_sl_log(int type, const char *m)   /* Streamline's messages: warnings and errors, in the debug build all */
{
    static int n; char b[300]; int i = 0, k;
    if ((type == 0 && !DBG) || n > (DBG ? 400 : 60)) return;
    n++;
    for (k = 0; k < 5 && m[0] == '['; k++) { const char *q = m; while (*q && *q != ']') q++; if (!*q) break; m = q + 1; }   /* without time, module, level, thread, clock */
    while (m[i] && m[i] != '\r' && m[i] != '\n' && i < 299) { b[i] = m[i]; i++; }
    b[i] = 0; if (i) LOG(log_s(type == 2 ? "fg: Streamline error: " : type == 1 ? "fg: Streamline warning: " : "fg: Streamline: "); log_s(b));
}
static int fg_load(void)
{
    WCHAR p[MAX_PATH + 80]; struct ffxConfigureDescGlobalDebug1 dbg;
    if (g_fg.dll) return 1;
    p[0] = 0; wcat(p, MAX_PATH + 80, g_dir); wcat(p, MAX_PATH + 80, FG_DLL);
    g_fg.dll = LoadLibraryW(p);
    if (!g_fg.dll) { LOGC(log_s("fg: amd_fidelityfx_framegeneration_dx12.dll cannot be loaded (error "); log_u(GetLastError()); log_s("): no frame generation; copy it next to KCDDLSS.asi")); return 0; }
    g_fg.Create = (PfnFfxCreateContext)(void *)GetProcAddress(g_fg.dll, "ffxCreateContext"); g_fg.Destroy = (PfnFfxDestroyContext)(void *)GetProcAddress(g_fg.dll, "ffxDestroyContext");
    g_fg.Configure = (PfnFfxConfigure)(void *)GetProcAddress(g_fg.dll, "ffxConfigure"); g_fg.Query = (PfnFfxQuery)(void *)GetProcAddress(g_fg.dll, "ffxQuery");
    g_fg.Dispatch = (PfnFfxDispatch)(void *)GetProcAddress(g_fg.dll, "ffxDispatch");
    if (!g_fg.Create || !g_fg.Destroy || !g_fg.Configure || !g_fg.Query || !g_fg.Dispatch) { LOG(log_s("fg: the frame generation DLL lacks an export")); FreeLibrary(g_fg.dll); g_fg.dll = NULL; return 0; }
    memset(&dbg, 0, sizeof dbg); dbg.header.type = FFX_API_CONFIGURE_DESC_TYPE_GLOBALDEBUG1; dbg.fpMessage = fg_msg; dbg.debugLevel = DBG ? FFX_API_CONFIGURE_GLOBALDEBUG_LEVEL_VERBOSE : FFX_API_CONFIGURE_GLOBALDEBUG_LEVEL_ERRORS;
    g_fg.Configure(NULL, &dbg.header);
    return 1;
}

/* the version list of a FidelityFX effect -> log; returns the id of the newest 3.x (the analytical model: every GPU), 0 = none */
static uint64_t fg_versions(uint64_t type, const char *label)
{
    struct ffxQueryDescGetVersions q; uint64_t n = 0, ids[8], pick = 0; const char *names[8]; unsigned i;
    memset(&q, 0, sizeof q); q.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS; q.createDescType = type; q.device = g_fg.d12; q.outputCount = &n;
    if (g_fg.Query(NULL, &q.header) != FFX_API_RETURN_OK || !n) return 0;
    if (n > 8) n = 8;
    memset(names, 0, sizeof names); q.versionIds = ids; q.versionNames = names;
    if (g_fg.Query(NULL, &q.header) != FFX_API_RETURN_OK) return 0;
    LOG(log_s("fg: "); log_s(label); log_s(" versions:"); for (i = 0; i < n; i++) { log_s(" "); log_s(names[i] ? names[i] : "?"); });
    for (i = 0; i < n && !pick; i++) if (names[i] && names[i][0] == '3') pick = ids[i];
    return pick;
}

static void fg_bufs_free(void) { REL(g_fg.buf[0]); REL(g_fg.buf[1]); }
static int fg_bufs(void)
{
    if (g_fg.owed) return 0;   /* the wrong format: see fg_hd_sdr */
    HRESULT hr = IDXGISwapChain4_GetBuffer(g_fg.sc, 0, &FG_IID_Res12, (void **)&g_fg.buf[0]);
    if (SUCCEEDED(hr)) hr = IDXGISwapChain4_GetBuffer(g_fg.sc, 1, &FG_IID_Res12, (void **)&g_fg.buf[1]);
    if (FAILED(hr)) { FG_LOG_ERR("GetBuffer", hr); fg_bufs_free(); return 0; }
    return 1;
}

/* ---- the picture part: called by dlss_frame() after a successful evaluate, D3D state is saved around it ---- */
static const char FG_HLSL[] = "Texture2D<float> t : register(t0);\nfloat ps(float4 p : SV_Position) : SV_Target { return t.Load(int3(p.xy, 0)); }\n";
/* Next to ENB there are two devices here: ENB's own, which the game made its swap chain with (g_fg.d11, g_fg.ctx), and the real one the upscaler works on. ENB puts every
 * vertex and pixel shader made with its device into a wrapper that only its own context takes off again: the wrong pair crashed the driver as soon as frames were
 * generated. So everything drawn here uses the upscaler's device and context. */
static ID3D11Device *g_fg_gdev; static ID3D11DeviceContext *g_fg_gctx;   /* set by fg_frame, used until the Present of the same frame */
static int fg_depth_shader(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
    HMODULE dc = GetModuleHandleW(L"d3dcompiler_47.dll"); PFN_D3DCompile compile; ID3D10Blob *code = NULL, *err = NULL; HRESULT hr;
    g_fg_gctx = ctx;
    if (g_fg_gdev != dev) {
        g_fg_gdev = dev; REL(g_fg.dps); g_fg.dps_failed = 0;
#if DBG
        LOG(log_s("fg: game device "); log_x((ULONG_PTR)dev); log_s(" "); log_mod(**(ULONG_PTR **)dev); log_s(", context "); log_x((ULONG_PTR)ctx); log_s(" "); log_mod(**(ULONG_PTR **)ctx);
            log_s("; own device "); log_x((ULONG_PTR)g_fg.d11); log_s(" "); log_mod(**(ULONG_PTR **)g_fg.d11); log_s(", context "); log_x((ULONG_PTR)g_fg.ctx); log_s(" "); log_mod(**(ULONG_PTR **)g_fg.ctx));
#endif
    }
    if (g_fg.dps) return 1;
    if (g_fg.dps_failed || !g_mv.vs) return 0;
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    hr = compile ? compile(FG_HLSL, sizeof FG_HLSL - 1, "kcd_dlss_fg", NULL, NULL, "ps", "ps_5_0", 1 << 15, 0, &code, &err) : E_FAIL;
    if (SUCCEEDED(hr) && code) hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_fg.dps);
    REL(code); REL(err);
    if (FAILED(hr)) { g_fg.dps = NULL; g_fg.dps_failed = 1; FG_LOG_ERR("depth shader", hr); return 0; }
    return 1;
}
static void fg_camera(void)   /* this frame's camera (get_view_proj has just stored it): row-vector view matrix, columns = camera axes */
{
    const float *V = g_prev_view, *P = g_prev_proj; float a = P[11] - P[10], s = P[11] < 0 ? -1.0f : 1.0f; int k;
    g_fg.nearz = a != 0 ? P[14] / a : 0.1f; g_fg.farz = P[10] != 0 ? -P[14] / P[10] : 8000.0f;   /* view depth where the inverted depth is 1 and 0 */
    if (g_fg.nearz < 0) g_fg.nearz = -g_fg.nearz;
    if (g_fg.farz < 0) g_fg.farz = -g_fg.farz;
    if (!(g_fg.nearz > 0.0001f && g_fg.nearz < 100.0f)) g_fg.nearz = 0.1f;
    if (!(g_fg.farz > g_fg.nearz && g_fg.farz < 1.0e7f)) g_fg.farz = 8000.0f;
    g_fg.fov = P[5] != 0 ? 2.0f * fg_atan(1.0f / (P[5] < 0 ? -P[5] : P[5])) : 1.0f;
    for (k = 0; k < 3; k++) { g_fg.pos[k] = g_prev_cam[k]; g_fg.right[k] = V[k * 4]; g_fg.up[k] = V[k * 4 + 1]; g_fg.fwd[k] = s * V[k * 4 + 2]; }
    { float *v3[3]; int i; v3[0] = g_fg.right; v3[1] = g_fg.up; v3[2] = g_fg.fwd; for (i = 0; i < 3; i++) { float l = fg_len3(v3[i]); if (l > 0.0001f) for (k = 0; k < 3; k++) v3[i][k] /= l; } }
}
static void fg_sl_input(void)   /* the same camera for Streamline: clip -> previous clip from the camera's own movement, so kilometres from the origin cost no precision */
{
    const float *V = g_prev_view, *P = g_prev_proj; float rel[16], back[16], ip[16], ipp[16], t[16], d[3]; int i, j, k; FgslIn *in = &g_fg.in;
    memset(rel, 0, sizeof rel); memset(back, 0, sizeof back); rel[15] = back[15] = 1;
    for (i = 0; i < 3; i++) d[i] = g_prev_cam[i] - g_fg.pc[i];
    for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) { float a = 0; for (k = 0; k < 3; k++) a += V[k * 4 + i] * g_fg.pv[k * 4 + j]; rel[i * 4 + j] = a; back[j * 4 + i] = a; }
    for (j = 0; j < 3; j++) { float a = 0, b = 0; for (k = 0; k < 3; k++) { a += d[k] * g_fg.pv[k * 4 + j]; b -= d[k] * V[k * 4 + j]; } rel[12 + j] = a; back[12 + j] = b; }
    memcpy(in->proj, P, 64);
    if (!m4_inverse(ip, P) || !m4_inverse(ipp, g_fg.pp)) { g_fg.reset = 1; memset(ip, 0, 64); ip[0] = ip[5] = ip[10] = ip[15] = 1; memcpy(ipp, ip, 64); }
    memcpy(in->inv_proj, ip, 64);
    m4_mul(t, ip, rel); m4_mul(in->to_prev, t, g_fg.pp);
    m4_mul(t, ipp, back); m4_mul(in->from_prev, t, P);
    memcpy(g_fg.pv, V, 64); memcpy(g_fg.pp, P, 64); memcpy(g_fg.pc, g_prev_cam, 12);
    for (k = 0; k < 3; k++) { in->pos[k] = g_fg.pos[k]; in->up[k] = g_fg.up[k]; in->right[k] = g_fg.right[k]; in->fwd[k] = g_fg.fwd[k]; }
    in->nearz = g_fg.nearz; in->farz = g_fg.farz; in->fov = g_fg.fov; in->aspect = P[0] != 0 ? P[5] / P[0] : 1.0f; if (in->aspect < 0) in->aspect = -in->aspect;
}
static void fg_frame(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *shown, ID3D11ShaderResourceView *depth, UINT rw, UINT rh, UINT nw, UINT nh)
{
    D3D11_VIEWPORT vp; ID3D11RenderTargetView *rt[1]; ID3D11ShaderResourceView *sr[1]; D3D11_TEXTURE2D_DESC od;
    if (!g_fg.sc || !g_cfg.fg || g_fg.fg_failed) return;
    if (nw != g_fg.w || nh != g_fg.h || !g_dl.out || !g_dl.mv) return;
    if (!tex_desc((ID3D11Resource *)g_dl.out, &od) || !fg_depth_shader(dev, ctx)) return;
    if (!fg_tex(&g_fg.hud, nw, nh, g_fg.ten ? DXGI_FORMAT_R10G10B10A2_UNORM : od.Format) || !fg_tex(&g_fg.dep, rw, rh, DXGI_FORMAT_R32_FLOAT) || !fg_tex(&g_fg.mv, rw, rh, DXGI_FORMAT_R16G16_FLOAT)) { g_fg.fg_failed = 1; return; }
    if (g_fg.ten) { if (!g_hd.Convert((ID3D11Texture2D *)shown, g_fg.hud.rtv, 0)) return; }
    else ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_fg.hud.t11, shown);   /* what the game's back buffer gets, sharpened or not: the UI is found as the difference */
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_fg.mv.t11, (ID3D11Resource *)g_dl.mv);
    vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)rw; vp.Height = (float)rh; vp.MinDepth = 0; vp.MaxDepth = 1;
    rt[0] = g_fg.dep.rtv; sr[0] = depth;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, NULL);
    ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_mv.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_fg.dps, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, sr);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    sr[0] = NULL; ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, sr);
    rt[0] = NULL; ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    fg_camera();
    if (g_fg.sl) fg_sl_input();
    g_fg.rw = rw; g_fg.rh = rh; g_fg.jx = g_jt_sx * g_dl.jx; g_fg.jy = g_jt_sy * g_dl.jy;
    if (g_dl.reset) g_fg.reset = 1;
    g_fg.have = 1;
}

/* ---- the D3D12 part ---- */
static void fg_barrier(ID3D12GraphicsCommandList *l, ID3D12Resource *r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b)
{
    D3D12_RESOURCE_BARRIER x; memset(&x, 0, sizeof x);
    x.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; x.Transition.pResource = r; x.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES; x.Transition.StateBefore = a; x.Transition.StateAfter = b;
    ID3D12GraphicsCommandList_ResourceBarrier(l, 1, &x);
}
#ifdef KCDDLSS_DEBUG
/* fgdump: the generated picture and the finished frame after it -> KCDDLSS_fg_gen.ppm / KCDDLSS_fg_real.ppm (read back two Presents later) */
static struct { ID3D12Resource *rb[2]; int wait; UINT pitch, w, h; } g_fgd;
static void fg_dump_copy(ID3D12GraphicsCommandList *l, ID3D12Resource *src, D3D12_RESOURCE_STATES st, int i)
{
    D3D12_TEXTURE_COPY_LOCATION s, d; D3D12_HEAP_PROPERTIES hp; D3D12_RESOURCE_DESC rd;
    g_fgd.w = g_fg.w; g_fgd.h = g_fg.h; g_fgd.pitch = (g_fg.w * 4 + 255) & ~255u;
    memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_READBACK;
    memset(&rd, 0, sizeof rd); rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = (UINT64)g_fgd.pitch * g_fgd.h; rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1; rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    REL(g_fgd.rb[i]);
    if (FAILED(ID3D12Device_CreateCommittedResource(g_fg.d12, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &FG_IID_Res12, (void **)&g_fgd.rb[i]))) { g_fgd.rb[i] = NULL; return; }
    memset(&s, 0, sizeof s); memset(&d, 0, sizeof d);
    s.pResource = src; s.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    d.pResource = g_fgd.rb[i]; d.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; d.PlacedFootprint.Footprint.Format = FG_FMT; d.PlacedFootprint.Footprint.Width = g_fg.w; d.PlacedFootprint.Footprint.Height = g_fg.h; d.PlacedFootprint.Footprint.Depth = 1; d.PlacedFootprint.Footprint.RowPitch = g_fgd.pitch;
    if (st != D3D12_RESOURCE_STATE_COPY_SOURCE) fg_barrier(l, src, st, D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12GraphicsCommandList_CopyTextureRegion(l, &d, 0, 0, 0, &s, NULL);
    if (st != D3D12_RESOURCE_STATE_COPY_SOURCE) fg_barrier(l, src, D3D12_RESOURCE_STATE_COPY_SOURCE, st);
}
static void fg_dump_write(void)
{
    static const WCHAR *const nm[2] = { L"\\KCDDLSS_fg_gen.ppm", L"\\KCDDLSS_fg_real.ppm" }; int i; UINT x, y;
    for (i = 0; i < 2; i++) {
        BYTE *p = NULL; WCHAR path[MAX_PATH + 40]; HANDLE h; DWORD w; char hd[40]; int n = 0; static BYTE row[8192 * 3]; char num[12]; const char *t;
        if (!g_fgd.rb[i] || FAILED(ID3D12Resource_Map(g_fgd.rb[i], 0, NULL, (void **)&p)) || !p) continue;
        path[0] = 0; wcat(path, MAX_PATH + 40, g_dir); wcat(path, MAX_PATH + 40, nm[i]);
        h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE && g_fgd.w <= 8192) {
            hd[n++] = 'P'; hd[n++] = '6'; hd[n++] = '\n'; utoa_w(num, g_fgd.w); for (t = num; *t; t++) hd[n++] = *t; hd[n++] = ' '; utoa_w(num, g_fgd.h); for (t = num; *t; t++) hd[n++] = *t; hd[n++] = '\n'; for (t = "255\n"; *t; t++) hd[n++] = *t;
            WriteFile(h, hd, (DWORD)n, &w, NULL);
            for (y = 0; y < g_fgd.h; y++) { const BYTE *s = p + (SIZE_T)y * g_fgd.pitch; for (x = 0; x < g_fgd.w; x++) { DWORD v = ((const DWORD *)s)[x]; int k, b = g_fg.ten ? 10 : 8; for (k = 0; k < 3; k++) row[x * 3 + (UINT)k] = (BYTE)(v >> (b * k + b - 8)); } WriteFile(h, row, g_fgd.w * 3, &w, NULL); }
            CloseHandle(h);
        }
        ID3D12Resource_Unmap(g_fgd.rb[i], 0, NULL); REL(g_fgd.rb[i]);
    }
    LOG(log_s("fg: dump written: KCDDLSS_fg_gen.ppm (generated), KCDDLSS_fg_real.ppm (the frame after it)"));
}
#endif
static ffxReturnCode_t fg_generate_cb(ffxDispatchDescFrameGeneration *p, void *user)   /* called by the swap chain inside Present */
{
    ffxReturnCode_t r; (void)user;
    if (!g_fg.gen || !g_fg.fgctx) { p->numGeneratedFrames = 0; return FFX_API_RETURN_ERROR; }   /* nothing to generate from: only the real frame is shown */
    if (g_fg.gen == 2) p->reset = true;
    if (g_fg.ten) {   /* the swap chain knows the colour space, but the brightness only from the display: KCDHDR's peak may be another one */
        static int said = -1; int pq = g_fg.hdr > 0;
        if (said != pq) { said = pq; LOG(log_s("fg: transfer function "); log_u(p->backbufferTransferFunction); log_s(", up to "); log_u((unsigned)p->minMaxLuminance[1]); log_s(" nits; KCDHDR: "); log_s(pq ? "HDR10, up to " : "SDR, up to "); log_u((unsigned)g_fg.peak)); }
        p->backbufferTransferFunction = pq ? FFX_API_BACKBUFFER_TRANSFER_FUNCTION_PQ : FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
        if (pq && g_fg.peak > 0) { p->minMaxLuminance[0] = 0; p->minMaxLuminance[1] = g_fg.peak; }
    }
    r = g_fg.Dispatch(&g_fg.fgctx, &p->header);
    if (r != FFX_API_RETURN_OK) { p->numGeneratedFrames = 0; FG_LOG_ERR("generation dispatch", r); return r; }
    g_fg.made++;
#ifdef KCDDLSS_DEBUG
    if (g_fg.dump == 1) {
        g_fg.dump = 2; g_fgd.wait = 3;
        fg_dump_copy((ID3D12GraphicsCommandList *)p->commandList, (ID3D12Resource *)p->outputs[0].resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, 0);
        fg_dump_copy((ID3D12GraphicsCommandList *)p->commandList, g_fg.ten ? g_fg.fin.t12 : g_fg.bb.t12, D3D12_RESOURCE_STATE_COMMON, 1);
    }
#endif
    return r;
}
static void fg_ctx_free(void) { if (g_fg.fgctx) { g_fg.Destroy(&g_fg.fgctx, NULL); g_fg.fgctx = NULL; } }
static int fg_ctx(void)
{
    struct ffxCreateContextDescFrameGeneration c; struct ffxCreateBackendDX12Desc be; struct ffxOverrideVersion ov; ffxReturnCode_t r; uint64_t v3;
    if (g_fg.fgctx && g_fg.fg_w == g_fg.w && g_fg.fg_h == g_fg.h) return 1;
    if (g_fg.fgctx) { fg_idle(); fg_ctx_free(); }
    v3 = fg_versions(FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, "frame generation");
    memset(&c, 0, sizeof c); memset(&be, 0, sizeof be); memset(&ov, 0, sizeof ov);
    c.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION; c.header.pNext = &be.header;
    c.flags = FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED | (g_fg.ten && g_fg.hdr > 0 ? FFX_FRAMEGENERATION_ENABLE_HIGH_DYNAMIC_RANGE : 0) | (DBG ? FFX_FRAMEGENERATION_ENABLE_DEBUG_CHECKING : 0);
    c.displaySize.width = g_fg.w; c.displaySize.height = g_fg.h; c.maxRenderSize = c.displaySize; c.backBufferFormat = FG_FFX_FMT;
    be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12; be.device = g_fg.d12;
    if (v3 && !g_cfg.fgml) { ov.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION; ov.versionId = v3; be.header.pNext = &ov.header; }
    r = g_fg.Create(&g_fg.fgctx, &c.header, NULL);
    if (r != FFX_API_RETURN_OK || !g_fg.fgctx) { g_fg.fgctx = NULL; g_fg.fg_failed = 1; FG_LOG_ERR("frame generation context", r); LOGC(log_s("fg: frame generation is off (see KCDDLSS.log)")); return 0; }
    g_fg.fg_w = g_fg.w; g_fg.fg_h = g_fg.h; g_fg.reset = 1;
    LOGC(log_s("fg: frame generation ready at "); log_u(g_fg.w); log_s("x"); log_u(g_fg.h); log_s(v3 && !g_cfg.fgml ? " (FSR 3)" : " (library default)"));
    return 1;
}
static void fg_configure(int on, UINT64 id)
{
    struct ffxConfigureDescFrameGeneration c; ffxReturnCode_t r;
    if (!g_fg.fgctx) return;
    memset(&c, 0, sizeof c);
    c.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION; c.swapChain = g_fg.sc; c.frameGenerationCallback = fg_generate_cb;
    c.frameGenerationEnabled = on != 0; c.allowAsyncWorkloads = false; c.onlyPresentGenerated = g_fg.only != 0; c.flags = g_fg.dbg; c.frameID = id;
    c.generationRect.width = (int32_t)g_fg.w; c.generationRect.height = (int32_t)g_fg.h;
    if (on && g_fg.hud.t12) c.HUDLessColor = fg_res(g_fg.hud.t12, FG_FFX_FMT, g_fg.hud.w, g_fg.hud.h, FFX_API_RESOURCE_STATE_COMMON);
    r = g_fg.Configure(&g_fg.fgctx, &c.header);
    if (r != FFX_API_RETURN_OK) FG_LOG_ERR("configure", r);
    if (g_fg.on != on) { g_fg.on = on; LOG(log_s("fg: generation "); log_s(on ? "on" : "off")); }
}
/* AMD's swap chain shows both frames of a pair after half the average of the last 10 frame times, less a safety margin of 0.1 ms, and the game waits for that. After a
 * hitch of 40 to 100 ms per frame (saving the game) the average holds the game at the slow pace and only shrinks by the margin: 25 fps for 17 seconds, with the graphics
 * card half idle (measured 2026-12-26; above 100 ms the library starts afresh). So while frames take longer than the best of the last 10 to 20 seconds, the margin is
 * wider, up to 6 % of the frame time: back at full speed in about a second. In steady play it stays at the library's 0.1 ms. */
static struct { float h[10], best[2], margin; unsigned n; DWORD t; int off, hitch, hitch_ms, log_s; } g_pace;
static void fg_pace(void)   /* once per frame that gets a generated one */
{
    float a = 0, b, m = 0.1f; int i; DWORD now = GetTickCount(); static int said;
    struct ffxConfigureDescFrameGenerationSwapChainKeyValueDX12 k; FfxApiSwapchainFramePacingTuning t;
    if (g_fg.ms > 100.0f) { g_pace.n = 0; return; }
    g_pace.h[g_pace.n++ % 10] = g_fg.ms; if (g_pace.n < 10) return;
    for (i = 0; i < 10; i++) a += g_pace.h[i] * 0.1f;
    if (g_pace.n == 10 && !(g_pace.best[0] > 0)) { g_pace.best[0] = g_pace.best[1] = a; g_pace.t = now; }
    if (now - g_pace.t > 10000) { g_pace.best[1] = g_pace.best[0]; g_pace.best[0] = a; g_pace.t = now; } else if (a < g_pace.best[0]) g_pace.best[0] = a;
    b = g_pace.best[0] < g_pace.best[1] ? g_pace.best[0] : g_pace.best[1];
    if (a > b * 1.05f && !g_pace.off) { m = (a - b) * 0.25f; if (m > a * 0.06f) m = a * 0.06f; if (m < 0.1f) m = 0.1f; }
    if (m > g_pace.margin - 0.1f && m < g_pace.margin + 0.1f && (m > 0.1f || !(g_pace.margin > 0.1f))) return;
    memset(&t, 0, sizeof t); t.safetyMarginInMs = m; t.varianceFactor = 0.1f;
    memset(&k, 0, sizeof k); k.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_KEYVALUE_DX12; k.key = FFX_API_CONFIGURE_FG_SWAPCHAIN_KEY_FRAMEPACINGTUNING; k.ptr = &t;
    if (g_fg.Configure(&g_fg.scctx, &k.header) != FFX_API_RETURN_OK) { FG_LOG_ERR("frame pacing", 0); g_pace.off = 1; return; }
    if (m > 1.0f && g_pace.margin <= 0.1f && said < 3) { said++; LOG(log_s("fg: slower than a moment ago ("); log_u((unsigned)(a * 10)); log_s(" instead of "); log_u((unsigned)(b * 10)); log_s(" tenths of a ms): the frame pacing lets the game catch up")); }
    g_pace.margin = m;
}
static void fg_prepare(ID3D12GraphicsCommandList *l)
{
    struct ffxDispatchDescFrameGenerationPrepareV2 p; ffxReturnCode_t r; int k;
    memset(&p, 0, sizeof p);
    p.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2; p.frameID = g_fg.id; p.flags = g_fg.dbg; p.commandList = l;
    p.renderSize.width = g_fg.rw; p.renderSize.height = g_fg.rh; p.jitterOffset.x = g_fg.jx; p.jitterOffset.y = g_fg.jy; p.motionVectorScale.x = 1.0f; p.motionVectorScale.y = 1.0f;
    p.frameTimeDelta = g_fg.ms; p.reset = g_fg.reset != 0; p.cameraNear = g_fg.nearz; p.cameraFar = g_fg.farz; p.cameraFovAngleVertical = g_fg.fov; p.viewSpaceToMetersFactor = 1.0f;
    p.depth = fg_res(g_fg.dep.t12, FFX_API_SURFACE_FORMAT_R32_FLOAT, g_fg.rw, g_fg.rh, FFX_API_RESOURCE_STATE_COMMON);
    p.motionVectors = fg_res(g_fg.mv.t12, FFX_API_SURFACE_FORMAT_R16G16_FLOAT, g_fg.rw, g_fg.rh, FFX_API_RESOURCE_STATE_COMMON);
    for (k = 0; k < 3; k++) { p.cameraPosition[k] = g_fg.pos[k]; p.cameraUp[k] = g_fg.up[k]; p.cameraRight[k] = g_fg.right[k]; p.cameraForward[k] = g_fg.fwd[k]; }
    r = g_fg.Dispatch(&g_fg.fgctx, &p.header);
    if (r != FFX_API_RETURN_OK) { FG_LOG_ERR("prepare", r); g_fg.gen = 0; }
}

/* ---- the window in "fullscreen": a borderless window over the monitor. On its own thread: the window belongs to the game's main thread,
 * which may be waiting for the render thread that calls us. ---- */
static DWORD WINAPI fg_cover_thread(LPVOID p)
{
    HWND w = (HWND)p; MONITORINFO mi; LONG_PTR st; RECT r;
    memset(&mi, 0, sizeof mi); mi.cbSize = sizeof mi;
    if (g_fg.fs && IsWindow(w) && !IsIconic(w) && GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi)) {
        st = GetWindowLongPtrW(w, GWL_STYLE);
        if (g_fg.fs && (st & (WS_CAPTION | WS_THICKFRAME))) SetWindowLongPtrW(w, GWL_STYLE, (st & ~(LONG_PTR)(WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) | WS_POPUP);
        if (g_fg.fs /* the player may have chosen windowed since */ && GetWindowRect(w, &r) && (r.left != mi.rcMonitor.left || r.top != mi.rcMonitor.top || r.right != mi.rcMonitor.right || r.bottom != mi.rcMonitor.bottom || (st & WS_CAPTION))) {
            g_fg.hold = 30;
            { int mw = mi.rcMonitor.right - mi.rcMonitor.left, mh = mi.rcMonitor.bottom - mi.rcMonitor.top, d = mh ? (int)(g_fg.w * (UINT)mh) - (int)(g_fg.h * (UINT)mw) : 0; static int said;
              if (d < 0) d = -d;
              if (g_fg.w && d > mw * mh / 50 && !said) { said = 1; LOGC(log_s("fg: the resolution "); log_u(g_fg.w); log_s("x"); log_u(g_fg.h); log_s(" has another shape than the screen and is stretched: choose the desktop resolution and let DLSS do the rest")); } }
            SetWindowPos(w, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            { static int n; if (n++ < 6) LOG(log_s("fg: fullscreen = borderless window "); log_i(mi.rcMonitor.right - mi.rcMonitor.left); log_s("x"); log_i(mi.rcMonitor.bottom - mi.rcMonitor.top); log_s(" (was "); log_i(r.right - r.left); log_s("x"); log_i(r.bottom - r.top); log_s(")")); }
        }
    }
    InterlockedExchange(&g_fg.cover_busy, 0);
    return 0;
}
static void fg_cover(void)
{
    HANDLE th;
    if (InterlockedExchange(&g_fg.cover_busy, 1)) return;
    th = CreateThread(NULL, 0, fg_cover_thread, g_fg.wnd, 0, NULL);
    if (th) CloseHandle(th); else InterlockedExchange(&g_fg.cover_busy, 0);
}

/* ---- the swap chain object the game holds ---- */
static UINT fg_sl_before(int on, UINT sync)
{
    int extra = g_cfg.fg > 1 ? g_cfg.fg - 1 : 1, max = fgsl_max(), gen = g_fg.gen != 0;
    if (max && extra > max) {
        if (g_fg.told_max != extra) { g_fg.told_max = extra; LOGC(log_s("fg: "); log_i(extra + 1); log_s("x is more than this graphics card can do: "); log_i(max + 1); log_s("x is used")); }
        extra = max;
    }
    if (gen) {
        FgslIn *in = &g_fg.in;
        in->depth = g_fg.dep.t12; in->mv = g_fg.mv.t12; in->hud = g_fg.hud.t12; in->rw = g_fg.rw; in->rh = g_fg.rh; in->jx = g_fg.jx; in->jy = g_fg.jy; in->reset = g_fg.gen == 2;
        g_fg.reset = 0;
    }
    if (g_fg.on != gen) { g_fg.on = gen; LOG(log_s("fg: generation "); if (gen) { log_i(extra + 1); log_s("x"); } else log_s("off")); }
    fgsl_before_present(gen ? &g_fg.in : NULL, extra, on, g_fg.only, g_fg.w, g_fg.h);
    return gen && sync && !fgsl_vsync() && !fgsl_status() ? 0 : sync > 1 && gen ? 1 : sync;
}
static void fg_sl_after(void)
{
    int n = fgsl_after_present(); unsigned st = fgsl_status();
    if (n > 1) g_fg.made += (unsigned)(n - 1);
    if (st != g_fg.told_status) { g_fg.told_status = st; if (st) { g_fg.errs++; LOGC(log_s("fg: DLSS frame generation reports a problem (status "); log_x(st); log_s(")")); } }
}
static HRESULT fg_lost(HRESULT hr)   /* what Present answers after a failure: AMD's always says OK, and the game would show a frozen picture for ever */
{
    static int said; HRESULT why = g_fg.d12 ? ID3D12Device_GetDeviceRemovedReason(g_fg.d12) : S_OK;
    if (SUCCEEDED(why)) return hr;
    if (!said) { said = 1; LOGC(log_s("fg: the graphics driver stopped (D3D12 device removed, reason "); log_x((ULONG_PTR)(DWORD)why); log_s("): the game is told")); }
    return DXGI_ERROR_DEVICE_REMOVED;
}
/* bb exists: KCDHDR takes part from here on, or the swap chain goes back to 8 bits */
static HRESULT fg_hd_space(void);
/* the swap chain back to 8 bits. owed: it did not work yet, its buffers still have 10; nothing is copied into them or shown until it has worked, fg_present tries again */
static void fg_hd_sdr_space(void) { if (!g_fg.ten && !g_fg.owed && g_fg.sdr && SUCCEEDED(fg_hd_space())) g_fg.sdr = 0; }   /* it was HDR: an SDR picture from here on */
static int fg_hd_sdr(void)
{
    HRESULT hr; int again = g_fg.owed != 0;
    if (again) fg_idle();
    fg_bufs_free();
    hr = IDXGISwapChain4_ResizeBuffers(g_fg.sc, 2, g_fg.w, g_fg.h, DXGI_FORMAT_R8G8B8A8_UNORM, g_fg.sl && g_fg.tear ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
    if (!again || SUCCEEDED(hr)) LOGC(log_s(again ? "fg: the swap chain is back to 8 bits" : "fg: KCDHDR cannot work with this swap chain: no HDR (result "); if (!again) { log_x((ULONG_PTR)(DWORD)hr); log_s(")"); });
    g_fg.owed = FAILED(hr);
    fg_hd_sdr_space();
    return !g_fg.owed;
}
static void fg_hd_attach(void)
{
    int was = g_fg.hdr > 0;
    if (!g_fg.ten) { fg_hd_sdr_space(); return; }   /* the game's own change of the size can come before the next try */
    g_fg.hdr = -1;
    if (fg_tex(&g_fg.fin, g_fg.w, g_fg.h, DXGI_FORMAT_R10G10B10A2_UNORM) && g_hd.Attach(g_fg.d11, g_fg.wnd, g_fg.bb.t11)) return;
    g_hd.Attach(g_fg.d11, g_fg.wnd, NULL); g_fg.ten = 0; fg_tex_free(&g_fg.fin);
    g_fg.sdr = was; fg_hd_sdr();
}
static HRESULT fg_hd_space(void)
{
    HRESULT hr = IDXGISwapChain4_SetColorSpace1(g_fg.sc, g_fg.hdr > 0 ? DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    if (g_wine) {   /* gamescope and the display want to know how bright it gets; without it they assume a value of their own */
        DXGI_HDR_METADATA_HDR10 m; memset(&m, 0, sizeof m);
        m.RedPrimary[0] = 35400; m.RedPrimary[1] = 14600; m.GreenPrimary[0] = 8500; m.GreenPrimary[1] = 39850; m.BluePrimary[0] = 6550; m.BluePrimary[1] = 2300; m.WhitePoint[0] = 15635; m.WhitePoint[1] = 16450;   /* BT.2020, D65, in 1/50000 */
        m.MaxMasteringLuminance = (UINT)g_fg.peak; m.MinMasteringLuminance = 1; m.MaxContentLightLevel = (UINT16)(g_fg.peak > 10000 ? 10000 : g_fg.peak); m.MaxFrameAverageLightLevel = (UINT16)(g_fg.peak > 10000 ? 5000 : g_fg.peak / 2);
        if (g_fg.hdr > 0) IDXGISwapChain4_SetHDRMetaData(g_fg.sc, DXGI_HDR_METADATA_TYPE_HDR10, sizeof m, &m); else IDXGISwapChain4_SetHDRMetaData(g_fg.sc, DXGI_HDR_METADATA_TYPE_NONE, 0, NULL);
    }
    return hr;
}
static void fg_hd_mode(void)   /* Windows' HDR switch, also while the game runs */
{
    KcdHdrState s; int h; HRESULT hr; memset(&s, 0, sizeof s); s.size = sizeof s;
    if (!g_hd.State(&s)) return;
    h = s.hdr != 0; g_fg.peak = s.peak;
    if (h == g_fg.hdr) {   /* DXVK 3.2 answers OK and then puts its own colour space back in Present (found by the KCDHDR project): say it again. It ignores a value it has already */
        if (g_wine && (++g_fg.hd_n <= 3 || g_fg.hd_n % 60 == 0)) fg_hd_space();
        return;
    }
    if (g_fg.fgctx) fg_configure(0, g_fg.id);
    fg_idle(); fg_ctx_free();
    g_fg.hdr = h; g_fg.hd_n = 0; g_fg.reset = 1; if (g_fg.hold < 3) g_fg.hold = 3;
    hr = fg_hd_space();
    LOGC(log_s("fg: output is now "); log_s(h ? "HDR10, up to " : "SDR in 10 bits, up to "); log_u((unsigned)s.peak); log_s(" nits (result "); log_x((ULONG_PTR)(DWORD)hr); log_s(")"));
}
/* ---- OptiScaler 0.9.5 on Linux: the game froze for good after a mode switch with frame generation on (BUG-16, read from the frozen game 2026-12-26).
 * About half a second after a feature is released, OptiScaler lets go of that feature's D3D12 queue inside its vkQueuePresentKHR hook. With our swap chain vkd3d
 * presents while it holds the lock of the Vulkan queue, and freeing a D3D12 queue waits for its thread, which needs that lock (AMD's Linux driver has one graphics
 * queue for all). So we hold a reference on every queue OptiScaler makes, and the last one goes here, on the render thread, where nobody holds the lock. */
#define OQ_MAX 32
typedef HRESULT (STDMETHODCALLTYPE *PFN_CreateQueue_)(ID3D12Device *, const D3D12_COMMAND_QUEUE_DESC *, REFIID, void **);
static struct { PFN_CreateQueue_ org; ID3D12CommandQueue *q[OQ_MAX]; int n; DWORD tid; } g_oq;   /* tid: the render thread while it is inside OptiScaler, else 0 */
static HRESULT STDMETHODCALLTYPE oq_CreateCommandQueue(ID3D12Device *d, const D3D12_COMMAND_QUEUE_DESC *qd, REFIID id, void **out)
{
    HRESULT hr = g_oq.org(d, qd, id, out); ID3D12CommandQueue *q = NULL;
    if (SUCCEEDED(hr) && out && *out && g_oq.tid == GetCurrentThreadId() && g_oq.n < OQ_MAX && SUCCEEDED(IUnknown_QueryInterface((IUnknown *)*out, &FG_IID_Queue12, (void **)&q)) && q) g_oq.q[g_oq.n++] = q;
    return hr;
}
static void oq_enter(void)   /* before a call into OptiScaler that may make a queue */
{
    void **slot;
    if (!g_wine || !g_fg.d12 || g_fg.sl || !core_any_gpu()) return;
    slot = (void **)&g_fg.d12->lpVtbl->CreateCommandQueue;
    if (*slot != (void *)oq_CreateCommandQueue) {
        if (g_oq.org || !table_open(slot, sizeof *slot)) return;
        g_oq.org = (PFN_CreateQueue_)*slot; *slot = (void *)oq_CreateCommandQueue;
        LOG(log_s("fg: OptiScaler's D3D12 queues are watched (freeze after a mode switch)"));
    }
    g_oq.tid = GetCurrentThreadId();
}
static void oq_leave(void) { g_oq.tid = 0; }
static void oq_collect(int all)   /* render thread, outside Present: free the queues only we still hold */
{
    int i, k = 0; static int said;
    for (i = 0; i < g_oq.n; i++) {
        ID3D12CommandQueue *q = g_oq.q[i]; ID3D12CommandQueue_AddRef(q);
        if (ID3D12CommandQueue_Release(q) <= 1 || all) { ID3D12CommandQueue_Release(q); if (said < 3) { said++; LOG(log_s("fg: an old queue of OptiScaler is freed")); } }
        else g_oq.q[k++] = q;
    }
    g_oq.n = k;
}
/* ---- Overlays. Blood, a dark edge when health or stamina is low, a blackout: the game draws them as pictures over the whole screen, after the upscaler and
 * before the interface. What differs from the scene counts as interface and is shown as it is in made frames too, so under an overlay the whole picture ran
 * at the game's own frame rate. So the scene for frame generation is taken again after each of them, until the interface begins. ov_draw() finds them. It has
 * to be right then: KCDHDR changes the brightness of the target just before the first draw of the interface (its UIBrightness) and converts by that state. */
static struct { ID3D11DeviceContext *c; ID3D11Resource *to; int watch, taken, said, off, trace; } g_ov;   /* c set = the draws of this context are looked at */
static void ov_arm(ID3D11DeviceContext *c, ID3D11Resource *to)   /* the finished scene has just been put on the game's target; to is only compared */
{
    g_ov.to = to; g_ov.taken = 0; g_ov.watch = g_fg.have && !g_ov.off; g_ov.c = g_ov.watch || g_ov.trace > 0 ? c : NULL;
#ifdef KCDDLSS_DEBUG
    if (g_ov.trace > 0) LOG(log_s("ui: ---- frame, input "); log_i(g_fg.have));
#endif
}
static void ov_take(ID3D11DeviceContext *c)
{
    if (g_fg.ten) { ID3D11DeviceContext *k = g_ov.c; g_ov.c = NULL; if (g_hd.Convert((ID3D11Texture2D *)g_ov.to, g_fg.hud.rtv, 0)) g_ov.taken++; g_ov.c = k;   /* its own draw is none of the game's */
        g_up_in = 1; hook_ctx(c); g_up_in = 0; }   /* as after the upscale: its passes make the runtime write its own functions back, and the next overlay needs ours */
    else { ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)g_fg.hud.t11, g_ov.to); g_ov.taken++; }
    if (g_ov.taken && !g_ov.said) { g_ov.said = 1; LOG(log_s("fg: overlay over the whole screen: goes to frame generation as part of the scene")); }
}
static void ov_end(void) { if (g_ov.trace > 0) g_ov.trace--; g_ov.c = NULL; g_ov.to = NULL; g_ov.watch = 0; }   /* at Present */

/* ---- Fades to black. The game draws the fade (start and end of a conversation, sleeping, travelling) over the finished scene, like the interface. Frame generation
 * gets the scene without interface and takes every pixel that differs from the finished picture as interface: shown as it is. But where both are black, as in the
 * bars above and below a conversation, it mixes the scenes of this frame and the last, and the last one had no bars yet, it was only hidden by the fade: strips of
 * the old scene at full brightness flash up in one made frame (recording of 2026-12-27, 4 of 6 conversations). So while a fade covers the screen, the scene it gets is
 * the finished picture. Decided on the graphics card from 24x14 places: nearly all of them darker than the scene, or everything black. The interface alone never is. */
#define FG_FADE_TEST \
"Texture2D<float4> s : register(t0); Texture2D<float4> f : register(t1);\n" \
"float m(float3 c) { return max(c.r, max(c.g, c.b)); }\n" \
"float4 ps(float4 pos : SV_Position) : SV_Target {\n" \
"  uint w, h; s.GetDimensions(w, h); float n = 0, d = 0, top = 0;\n" \
"  [loop] for (int y = 0; y < 14; y++) [loop] for (int x = 0; x < 24; x++) {\n" \
"    int3 p = int3((x + 0.5) * w / 24, (y + 0.5) * h / 14, 0); float a = m(s.Load(p).rgb), b = m(f.Load(p).rgb); top = max(top, b);\n" \
"    if (a > 0.06) { n++; if (b < a * 0.985 - 0.002) d++; } }\n" \
"  return top < 0.02 || (n >= 30 && d > n * 0.9) ? 1 : 0;\n" \
"}\n"
#define FG_FADE_COPY \
"Texture2D<float4> f : register(t1); Texture2D<float> k : register(t2);\n" \
"float4 ps(float4 pos : SV_Position) : SV_Target { if (k.Load(int3(0, 0, 0)) < 0.5) discard; return f.Load(int3(pos.xy, 0)); }\n"
static ID3D11PixelShader *dof_compile(ID3D11Device *dev, const char *src, UINT len);
static void dof_state(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt, UINT w, UINT h, ID3D11BlendState *b, ID3D11PixelShader *ps);
static struct { ID3D11Device *dev; ID3D11PixelShader *test, *copy; ID3D11Texture2D *k; ID3D11RenderTargetView *krt; ID3D11ShaderResourceView *ksr, *in[2]; ID3D11Texture2D *of[2]; int failed; } g_fade;
static int g_fade_on = 1;   /* debug console: fgfade 0 | 1 */
static void fade_free(void) { int i; for (i = 0; i < 2; i++) { REL(g_fade.in[i]); g_fade.of[i] = NULL; } }
static int fade_init(ID3D11Device *dev)
{
    static const char a[] = FG_FADE_TEST, b[] = FG_FADE_COPY; D3D11_TEXTURE2D_DESC d;
    if (g_fade.dev == dev && (g_fade.copy || g_fade.failed)) return !g_fade.failed;
    REL(g_fade.test); REL(g_fade.copy); REL(g_fade.krt); REL(g_fade.ksr); REL(g_fade.k); fade_free(); g_fade.dev = dev; g_fade.failed = 1;
    memset(&d, 0, sizeof d); d.Width = d.Height = d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_R16_FLOAT; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (sharp_init(dev) && SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &d, NULL, &g_fade.k)) && SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_fade.k, NULL, &g_fade.krt))
        && SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_fade.k, NULL, &g_fade.ksr)) && (g_fade.test = dof_compile(dev, a, sizeof a - 1)) && (g_fade.copy = dof_compile(dev, b, sizeof b - 1))) g_fade.failed = 0;
    if (g_fade.failed) LOG(log_s("fg: fades to black are not watched, the shader could not be made"));
    return !g_fade.failed;
}
static void fade_pass(ID3D11Device *dev, ID3D11DeviceContext *c, const FgTex *scene, const FgTex *done)   /* done = the finished picture; over a fade it replaces the scene */
{
    const FgTex *t[2]; ID3D11ShaderResourceView *sr[3]; static ID3D11ShaderResourceView *const none[3]; static CtxState st; int i; t[0] = scene; t[1] = done;
    if (!scene->t11 || !scene->rtv || !done->t11 || scene->w != done->w || scene->h != done->h || !fade_init(dev)) return;
    for (i = 0; i < 2; i++) if (g_fade.of[i] != t[i]->t11 || !g_fade.in[i]) { REL(g_fade.in[i]); g_fade.of[i] = NULL; if (FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t[i]->t11, NULL, &g_fade.in[i]))) { g_fade.in[i] = NULL; g_fade.failed = 1; return; } g_fade.of[i] = t[i]->t11; }
    ctx_save(c, &st);
    dof_state(c, 1, &g_fade.krt, 1, 1, NULL, g_fade.test); sr[0] = g_fade.in[0]; sr[1] = g_fade.in[1]; sr[2] = NULL; ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, sr); ID3D11DeviceContext_Draw(c, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, none);
    dof_state(c, 1, &scene->rtv, scene->w, scene->h, NULL, g_fade.copy); sr[0] = NULL; sr[2] = g_fade.ksr; ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, sr); ID3D11DeviceContext_Draw(c, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, none);
    ctx_restore(c, &st);
}
static HRESULT fg_present_(UINT sync, UINT flags);
static HRESULT fg_present(UINT sync, UINT flags)
{
    HRESULT hr;
    if (g_oq.n) oq_collect(0);
    if (flags & DXGI_PRESENT_TEST) return IDXGISwapChain4_Present(g_fg.sc, sync, flags);
    ov_end();
    if (!g_fg.bb.t12) return fg_lost(S_OK);   /* no memory for it at the last resize: nothing to show */
    if (g_fg.owed && !fg_hd_sdr()) { g_fg.have = 0; g_fg.reset = 1; return fg_lost(S_OK); }
    if (!g_fg.ten) return fg_present_(sync, flags);
    fg_hd_mode();
    if (!g_hd.Convert(g_fg.bb.t11, g_fg.fin.rtv, KCDHDR_FINAL)) {   /* what the finished picture holds is an older frame: show nothing new, make nothing from it */
        static int n; g_fg.have = 0; g_fg.reset = 1; if (n++ < 5) LOG(log_s("fg: KCDHDR did not convert this frame"));
        g_hd.FrameEnd(); return fg_lost(S_OK);
    }
    hr = fg_present_(sync, flags);
    g_hd.FrameEnd();
    return hr;
}
static HRESULT fg_present_(UINT sync, UINT flags)
{
    int s = (int)(g_fg.presents % FG_RING); UINT idx; ID3D12GraphicsCommandList *l = g_fg.list[s]; ID3D12CommandList *cl[1]; HRESULT hr; LARGE_INTEGER t; int on = g_cfg.fg != 0;
    ID3D12Resource *src = g_fg.ten ? g_fg.fin.t12 : g_fg.bb.t12;
    if (!g_fg.buf[0] && !fg_bufs()) return fg_lost(S_OK);
#ifdef KCDDLSS_DEBUG
    if (g_pace.hitch > 0) { g_pace.hitch--; Sleep((DWORD)g_pace.hitch_ms); }   /* console: fghitch, the slow frames of a save */
#endif
    if (g_fg.hold > 0) { g_fg.hold--; g_fg.have = 0; g_fg.reset = 1; }   /* the window is changing: NVIDIA wants its frame generation off then */
    QueryPerformanceCounter(&t);
    if (g_fg.t_last.QuadPart && g_fg.freq.QuadPart) g_fg.ms = (float)(t.QuadPart - g_fg.t_last.QuadPart) * 1000.0f / (float)g_fg.freq.QuadPart;
    g_fg.t_last = t; if (!(g_fg.ms > 0.5f)) g_fg.ms = 0.5f; if (g_fg.ms > 200.0f) { g_fg.ms = 200.0f; g_fg.reset = 1; }
    if (!fg_wait_value(g_fg.slot_v[s], 2000)) { g_fg.have = 0; g_fg.reset = 1; return fg_lost(S_OK); }   /* this slot's last list has not run yet: leave its memory alone, skip this frame */
    if (on && g_fg.have && !g_fg.fg_failed && g_fade_on) fade_pass(g_fg_gdev, g_fg_gctx, &g_fg.hud, g_fg.ten ? &g_fg.fin : &g_fg.bb);
    ID3D11DeviceContext4_Signal(g_fg.ctx4, g_fg.f11, ++g_fg.v); ID3D11DeviceContext_Flush(g_fg.ctx);
    ID3D12CommandQueue_Wait(g_fg.q, g_fg.f12, g_fg.v);
    idx = IDXGISwapChain4_GetCurrentBackBufferIndex(g_fg.sc) & 1;
    hr = ID3D12CommandAllocator_Reset(g_fg.alloc[s]); if (SUCCEEDED(hr)) hr = ID3D12GraphicsCommandList_Reset(l, g_fg.alloc[s], NULL);
    if (FAILED(hr)) { FG_LOG_ERR("command list reset", hr); return hr; }
    fg_barrier(l, src, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE); fg_barrier(l, g_fg.buf[idx], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
    ID3D12GraphicsCommandList_CopyResource(l, g_fg.buf[idx], src);
    fg_barrier(l, src, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON); fg_barrier(l, g_fg.buf[idx], D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT);
    g_fg.gen = 0;
    if (!on) g_fg.fg_failed = 0;            /* off and on again tries again */
    if (g_fg.sl) {                          /* Streamline makes the frames inside Present; it only gets its input here, after the list has gone */
        if (on && g_fg.have && !g_fg.fg_failed) g_fg.gen = g_fg.reset ? 2 : 1; else { if (on && g_fg.on) g_fg.skipped++; g_fg.reset = 1; }
    } else if (on && g_fg.have && !g_fg.fg_failed && fg_ctx()) {
        g_fg.id++; g_fg.gen = g_fg.reset ? 2 : 1;
        fg_configure(1, g_fg.id); fg_pace(); fg_prepare(l);
        g_fg.reset = 0;
    } else {
        if (on && g_fg.on) g_fg.skipped++;
        if (!on && g_fg.fgctx) { fg_configure(0, g_fg.id); fg_idle(); fg_ctx_free(); fg_tex_free(&g_fg.hud); fg_tex_free(&g_fg.dep); fg_tex_free(&g_fg.mv); }   /* off in the menu: its memory goes too */
        g_fg.reset = 1;                     /* the next generated frame starts afresh */
    }
#ifdef KCDDLSS_DEBUG
    if (g_camtr > 0) LOG(log_s("present "); log_u(g_fg.presents); log_s(" input "); log_i(g_fg.have); log_s(" generated "); log_i(g_fg.gen); log_s(g_fg.gen == 2 ? " (reset)" : ""));
#endif
    g_fg.have = 0;
    ID3D12GraphicsCommandList_Close(l);
    cl[0] = (ID3D12CommandList *)l; ID3D12CommandQueue_ExecuteCommandLists(g_fg.q, 1, cl);
    if (g_fg.sl) sync = fg_sl_before(on, sync);
    hr = IDXGISwapChain4_Present(g_fg.sc, sync, (flags & ~(UINT)DXGI_PRESENT_ALLOW_TEARING) | (!sync && g_fg.tear ? DXGI_PRESENT_ALLOW_TEARING : 0));   /* VSync off / VRR for the plain path; the generated path does it by itself */
    if (g_fg.sl) fg_sl_after();
    ID3D12CommandQueue_Signal(g_fg.q, g_fg.f12, ++g_fg.v); g_fg.slot_v[s] = g_fg.v;
    ID3D11DeviceContext4_Wait(g_fg.ctx4, g_fg.f11, g_fg.v);
    if (FAILED(hr)) FG_LOG_ERR("Present", hr);
    hr = fg_lost(hr);
#ifdef KCDDLSS_DEBUG
    if (g_fg.dump == 2 && --g_fgd.wait <= 0) { g_fg.dump = 0; fg_idle(); fg_dump_write(); }
#endif
    g_fg.presents++;
    if (g_fg.fs && g_fg.presents % 64 == 1) fg_cover();
    { DWORD now = GetTickCount(); if (!g_fg.t_stat) g_fg.t_stat = now;
      if (g_fg.presents == 600 || g_fg.presents == 6000 || (DBG && (int)(now - g_fg.t_stat) > (g_pace.log_s > 0 && g_pace.log_s-- ? 1000 : 10000))) {
          DWORD dt = now - g_fg.t_stat; if (!dt) dt = 1;
          LOG(log_s("fg: "); log_u(g_fg.presents); log_s(" game frames, "); log_u(g_fg.made); log_s(" generated, "); log_u(g_fg.skipped); log_s(" without DLSS input, "); log_u(g_fg.errs); log_s(" errors, sync "); log_u(sync); log_s("; since the last line "); log_u((g_fg.presents - g_fg.stat_p) * 1000 / dt); log_s(" + "); log_u((g_fg.made - g_fg.stat_m) * 1000 / dt); log_s(" fps"));
          g_fg.t_stat = now; g_fg.stat_p = g_fg.presents; g_fg.stat_m = g_fg.made; } }
    return hr;
}

static HRESULT STDMETHODCALLTYPE fsc_QueryInterface(IDXGISwapChain *t, REFIID id, void **out)
{
    if (!out) return E_POINTER;
    if (same((const BYTE *)id, (const BYTE *)&FG_IID_IUnknown, 16) || same((const BYTE *)id, (const BYTE *)&FG_IID_DXGIObject, 16) || same((const BYTE *)id, (const BYTE *)&FG_IID_DXGIDeviceSubObject, 16) || same((const BYTE *)id, (const BYTE *)&FG_IID_SwapChain, 16)) { *out = t; InterlockedIncrement(&g_fg.ref); return S_OK; }
    *out = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE fsc_AddRef(IDXGISwapChain *t) { (void)t; return (ULONG)InterlockedIncrement(&g_fg.ref); }
static void fg_teardown(void);
static ULONG STDMETHODCALLTYPE fsc_Release(IDXGISwapChain *t) { LONG n = InterlockedDecrement(&g_fg.ref); (void)t; if (n == 0) { LOG(log_s("fg: the game released the swap chain")); fg_teardown(); } return (ULONG)n; }
static HRESULT STDMETHODCALLTYPE fsc_SetPrivateData(IDXGISwapChain *t, REFGUID g, UINT n, const void *d) { (void)t; return IDXGISwapChain4_SetPrivateData(g_fg.sc, g, n, d); }
static HRESULT STDMETHODCALLTYPE fsc_SetPrivateDataInterface(IDXGISwapChain *t, REFGUID g, const IUnknown *u) { (void)t; return IDXGISwapChain4_SetPrivateDataInterface(g_fg.sc, g, u); }
static HRESULT STDMETHODCALLTYPE fsc_GetPrivateData(IDXGISwapChain *t, REFGUID g, UINT *n, void *d) { (void)t; return IDXGISwapChain4_GetPrivateData(g_fg.sc, g, n, d); }
static HRESULT STDMETHODCALLTYPE fsc_GetParent(IDXGISwapChain *t, REFIID id, void **o) { (void)t; return IDXGISwapChain4_GetParent(g_fg.sc, id, o); }
static HRESULT STDMETHODCALLTYPE fsc_GetDevice(IDXGISwapChain *t, REFIID id, void **o) { (void)t; return ID3D11Device_QueryInterface(g_fg.d11, id, o); }
static HRESULT STDMETHODCALLTYPE fsc_Present(IDXGISwapChain *t, UINT sync, UINT flags) { (void)t; return fg_present(sync, flags); }
static HRESULT STDMETHODCALLTYPE fsc_GetBuffer(IDXGISwapChain *t, UINT i, REFIID id, void **o) { (void)t; if (!o) return E_POINTER; *o = NULL; if (i || !g_fg.bb.t11) return DXGI_ERROR_INVALID_CALL; return ID3D11Texture2D_QueryInterface(g_fg.bb.t11, id, o); }
static HRESULT STDMETHODCALLTYPE fsc_SetFullscreenState(IDXGISwapChain *t, BOOL fs, IDXGIOutput *o)
{
    (void)t; (void)o;
    if (fs != g_fg.fs) { g_fg.hold = 30; LOG(log_s("fg: the game asks for "); log_s(fs ? "fullscreen" : "windowed")); }
    g_fg.fs = fs; g_fg.desc.Windowed = !fs; if (fs) fg_cover();
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fsc_GetFullscreenState(IDXGISwapChain *t, BOOL *fs, IDXGIOutput **o) { (void)t; if (fs) *fs = g_fg.fs; if (o) { *o = NULL; if (g_fg.fs) IDXGISwapChain4_GetContainingOutput(g_fg.sc, o); } return S_OK; }
static HRESULT STDMETHODCALLTYPE fsc_GetDesc(IDXGISwapChain *t, DXGI_SWAP_CHAIN_DESC *d) { (void)t; if (!d) return E_POINTER; *d = g_fg.desc; return S_OK; }
static HRESULT STDMETHODCALLTYPE fsc_ResizeBuffers(IDXGISwapChain *t, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags)
{
    HRESULT hr; DXGI_SWAP_CHAIN_DESC1 d1; (void)t;
    LOG(log_s("fg: ResizeBuffers "); log_u(w); log_s("x"); log_u(h));
    if (g_fg.fs) fg_cover();
    if (w && w == g_fg.w && h == g_fg.h && g_fg.bb.t11 && g_fg.buf[0]) return S_OK;      /* same size: nothing in it depends on the window */
    if (g_fg.sl) { fgsl_off(); g_fg.on = 0; }
    if (g_fg.fgctx) fg_configure(0, g_fg.id);
    if (g_fg.ten) g_hd.Attach(g_fg.d11, g_fg.wnd, NULL);
    fg_idle(); fg_ctx_free(); fg_bufs_free();
    hr = IDXGISwapChain4_ResizeBuffers(g_fg.sc, 2, w, h, FG_FMT, g_fg.sl && g_fg.tear ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
    if (FAILED(hr)) { FG_LOG_ERR("ResizeBuffers", hr); fg_hd_attach(); fg_bufs(); return hr; }
    if (SUCCEEDED(IDXGISwapChain4_GetDesc1(g_fg.sc, &d1)) && d1.Width) { w = d1.Width; h = d1.Height; }
    g_fg.owed = 0; g_fg.w = w; g_fg.h = h; g_fg.desc.BufferDesc.Width = w; g_fg.desc.BufferDesc.Height = h; if (n) g_fg.desc.BufferCount = n; if (f) g_fg.desc.BufferDesc.Format = f; g_fg.desc.Flags = flags;
    g_fg.reset = 1; g_fg.have = 0; g_fg.fg_failed = 0;
    if (!fg_tex(&g_fg.bb, w, h, DXGI_FORMAT_R8G8B8A8_UNORM)) return E_FAIL;
    fg_hd_attach();
    if (!fg_bufs() && !g_fg.owed) return E_FAIL;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fsc_ResizeTarget(IDXGISwapChain *t, const DXGI_MODE_DESC *m) { (void)t; g_fg.hold = 30; if (g_fg.fs) { fg_cover(); return S_OK; } return IDXGISwapChain4_ResizeTarget(g_fg.sc, m); }
static HRESULT STDMETHODCALLTYPE fsc_GetContainingOutput(IDXGISwapChain *t, IDXGIOutput **o) { (void)t; return IDXGISwapChain4_GetContainingOutput(g_fg.sc, o); }
static HRESULT STDMETHODCALLTYPE fsc_GetFrameStatistics(IDXGISwapChain *t, DXGI_FRAME_STATISTICS *s) { (void)t; return IDXGISwapChain4_GetFrameStatistics(g_fg.sc, s); }
static HRESULT STDMETHODCALLTYPE fsc_GetLastPresentCount(IDXGISwapChain *t, UINT *n) { (void)t; if (!n) return E_POINTER; *n = g_fg.presents; return S_OK; }
static IDXGISwapChainVtbl FSC_VTBL = { fsc_QueryInterface, fsc_AddRef, fsc_Release, fsc_SetPrivateData, fsc_SetPrivateDataInterface, fsc_GetPrivateData, fsc_GetParent, fsc_GetDevice,
    fsc_Present, fsc_GetBuffer, fsc_SetFullscreenState, fsc_GetFullscreenState, fsc_GetDesc, fsc_ResizeBuffers, fsc_ResizeTarget, fsc_GetContainingOutput, fsc_GetFrameStatistics, fsc_GetLastPresentCount };

static void fg_teardown(void)
{
    int i;
    if (g_fg.fgctx) fg_configure(0, g_fg.id);
    if (g_fg.sl) fgsl_off();
    if (g_fg.ten && g_fg.d11) g_hd.Attach(g_fg.d11, g_fg.wnd, NULL);
    fg_idle(); fg_ctx_free(); fg_bufs_free();
    if (g_fg.sl) fgsl_shutdown();           /* before the device goes */
    fg_tex_free(&g_fg.hud); fg_tex_free(&g_fg.dep); fg_tex_free(&g_fg.mv); fg_tex_free(&g_fg.bb); fg_tex_free(&g_fg.fin); REL(g_fg.dps); g_fg_gdev = NULL; g_fg_gctx = NULL;
    g_ov.c = NULL; g_ov.to = NULL; g_ov.watch = 0;
    REL(g_fg.sc);
    if (g_fg.scctx) { g_fg.Destroy(&g_fg.scctx, NULL); g_fg.scctx = NULL; }
    oq_collect(1);
    for (i = 0; i < FG_RING; i++) { REL(g_fg.list[i]); REL(g_fg.alloc[i]); g_fg.slot_v[i] = 0; }
    REL(g_fg.f11); REL(g_fg.f12); REL(g_fg.q); REL(g_fg.d12p); REL(g_fg.d12); REL(g_fg.ctx4); REL(g_fg.ctx); REL(g_fg.d11_5); REL(g_fg.d11);
    if (g_fg.ev) { CloseHandle(g_fg.ev); g_fg.ev = NULL; }
    g_fg.v = 0; g_fg.on = 0; g_fg.have = 0; g_fg.sl = 0; g_fg.ten = g_fg.owed = g_fg.sdr = 0;
}

static HRESULT fg_sl_chain(const DXGI_SWAP_CHAIN_DESC *d, DXGI_SWAP_CHAIN_DESC1 *d1)   /* the swap chain from Streamline's factory (our own factory: the game's stays as it is) */
{
    IDXGIFactory2 *f = NULL; IDXGISwapChain1 *s1 = NULL; HRESULT hr = g_real_cdf1 ? g_real_cdf1(&FG_IID_Factory2, (void **)&f) : E_FAIL;
    if (FAILED(hr)) return hr;
    if (!fgsl_upgrade((void **)&f)) { IDXGIFactory2_Release(f); return E_NOINTERFACE; }
    hr = IDXGIFactory2_CreateSwapChainForHwnd(f, (IUnknown *)g_fg.q, d->OutputWindow, d1, NULL, NULL, &s1);
    if (SUCCEEDED(hr)) hr = IDXGISwapChain1_QueryInterface(s1, &FG_IID_SwapChain4, (void **)&g_fg.sc);
    if (SUCCEEDED(hr)) IDXGIFactory2_MakeWindowAssociation(f, d->OutputWindow, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
    REL(s1); IDXGIFactory2_Release(f);
    return hr;
}
static HRESULT fg_create(IDXGIFactory *fac, IUnknown *dev, const DXGI_SWAP_CHAIN_DESC *d, int sl)
{
    HRESULT hr; HMODULE m; PFN_D3D12CreateDevice_ mk; IDXGIDevice *dx = NULL; IDXGIAdapter *ad = NULL; D3D12_COMMAND_QUEUE_DESC qd; HANDLE sh = NULL; int i; const char *at;
    struct ffxCreateContextDescFrameGenerationSwapChainForHwndDX12 c; struct ffxCreateContextDescFrameGenerationSwapChainVersionDX12 ver; IDXGIFactory5 *f5 = NULL; BOOL tear = FALSE; DXGI_SWAP_CHAIN_DESC1 d1; ffxReturnCode_t r;
    if (d->SampleDesc.Count > 1) { LOG(log_s("fg: multisampled swap chain: not supported")); return E_FAIL; }
    if (!sl && !fg_load()) return E_FAIL;
    at = "ID3D11Device"; hr = IUnknown_QueryInterface(dev, &FG_IID_Device11, (void **)&g_fg.d11); if (FAILED(hr)) goto fail;
    at = "ID3D11Device5 (Windows 10 1703 or newer)"; hr = ID3D11Device_QueryInterface(g_fg.d11, &FG_IID_Device11_5, (void **)&g_fg.d11_5); if (FAILED(hr)) goto fail;
    ID3D11Device_GetImmediateContext(g_fg.d11, &g_fg.ctx);
    at = "ID3D11DeviceContext4"; hr = ID3D11DeviceContext_QueryInterface(g_fg.ctx, &FG_IID_Context11_4, (void **)&g_fg.ctx4); if (FAILED(hr)) goto fail;
    at = "the adapter"; hr = ID3D11Device_QueryInterface(g_fg.d11, &IID_IDXGIDevice_local, (void **)&dx); if (SUCCEEDED(hr)) hr = IDXGIDevice_GetAdapter(dx, &ad); if (FAILED(hr)) goto fail;
    if (sl) {
        DXGI_ADAPTER_DESC a; const char *why; memset(&a, 0, sizeof a); IDXGIAdapter_GetDesc(ad, &a);
        at = "Streamline"; hr = E_FAIL; g_fg.sl = 1; why = fgsl_init(g_dir, &a.AdapterLuid, fg_sl_log);
        if (why) { LOG(log_s("fg: DLSS frame generation: "); log_s(why); log_s(" (result "); log_u(fgsl_last_error()); log_s(")")); goto fail; }
    }
    at = "d3d12.dll"; hr = E_FAIL; m = LoadLibraryW(L"d3d12.dll"); mk = m ? (PFN_D3D12CreateDevice_)(void *)GetProcAddress(m, "D3D12CreateDevice") : NULL; if (!mk) goto fail;
    at = "D3D12CreateDevice"; hr = mk((IUnknown *)ad, D3D_FEATURE_LEVEL_12_0, &FG_IID_Device12, (void **)&g_fg.d12); if (FAILED(hr)) goto fail;
    if (sl) {
        const char *why = fgsl_device(g_fg.d12);
        if (why) { at = why; hr = E_FAIL; goto fail; }
        g_fg.d12p = g_fg.d12; ID3D12Device_AddRef(g_fg.d12p);
        if (!fgsl_upgrade((void **)&g_fg.d12p)) { at = "Streamline's device"; hr = E_FAIL; goto fail; }
    }
    memset(&qd, 0, sizeof qd); qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    at = "command queue"; hr = ID3D12Device_CreateCommandQueue(sl ? g_fg.d12p : g_fg.d12, &qd, &FG_IID_Queue12, (void **)&g_fg.q); if (FAILED(hr)) goto fail;
    for (i = 0; i < FG_RING; i++) {
        at = "command list"; hr = ID3D12Device_CreateCommandAllocator(g_fg.d12, D3D12_COMMAND_LIST_TYPE_DIRECT, &FG_IID_Alloc12, (void **)&g_fg.alloc[i]); if (FAILED(hr)) goto fail;
        hr = ID3D12Device_CreateCommandList(g_fg.d12, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_fg.alloc[i], NULL, &FG_IID_List12, (void **)&g_fg.list[i]); if (FAILED(hr)) goto fail;
        ID3D12GraphicsCommandList_Close(g_fg.list[i]);
    }
    at = "shared fence"; hr = ID3D12Device_CreateFence(g_fg.d12, 0, D3D12_FENCE_FLAG_SHARED, &FG_IID_Fence12, (void **)&g_fg.f12); if (FAILED(hr)) goto fail;
    hr = ID3D12Device_CreateSharedHandle(g_fg.d12, (ID3D12DeviceChild *)g_fg.f12, NULL, GENERIC_ALL, NULL, &sh); if (FAILED(hr)) goto fail;
    hr = ID3D11Device5_OpenSharedFence(g_fg.d11_5, sh, &FG_IID_Fence11, (void **)&g_fg.f11); CloseHandle(sh); if (FAILED(hr)) goto fail;
    g_fg.ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    QueryPerformanceFrequency(&g_fg.freq);
    g_fg.wnd = d->OutputWindow; g_fg.ten = fg_hd_find() && g_hd.Attach(g_fg.d11, d->OutputWindow, NULL);   /* 1 = it is switched on */
    memset(&d1, 0, sizeof d1);
    d1.Width = d->BufferDesc.Width; d1.Height = d->BufferDesc.Height; d1.Format = FG_FMT; d1.SampleDesc.Count = 1; d1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d1.BufferCount = 2;
    d1.Scaling = DXGI_SCALING_STRETCH; d1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; d1.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    memset(&c, 0, sizeof c); c.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12;
    memset(&ver, 0, sizeof ver); ver.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_DX12; ver.version = FFX_FRAMEGENERATION_SWAPCHAIN_DX12_VERSION; c.header.pNext = &ver.header;
    if (SUCCEEDED(IDXGIFactory_QueryInterface(fac, &FG_IID_Factory5, (void **)&f5)) && f5) { if (FAILED(IDXGIFactory5_CheckFeatureSupport(f5, DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tear, sizeof tear))) tear = FALSE; IDXGIFactory5_Release(f5); }
    g_fg.tear = tear != FALSE;
    if (sl) { at = "Streamline's swap chain"; if (g_fg.tear) d1.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING; hr = fg_sl_chain(d, &d1); if (FAILED(hr)) { g_fg.sc = NULL; goto fail; } goto chain; }
    fg_versions(FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12, "swap chain");
    c.swapchain = &g_fg.sc; c.hwnd = d->OutputWindow; c.desc = &d1; c.dxgiFactory = fac; c.gameQueue = g_fg.q;
    at = "the FidelityFX swap chain"; r = g_fg.Create(&g_fg.scctx, &c.header, NULL); hr = r == FFX_API_RETURN_OK && g_fg.sc ? S_OK : (HRESULT)(0xA0000000u | r); if (FAILED(hr)) { g_fg.scctx = NULL; g_fg.sc = NULL; goto fail; }
chain:
    if (SUCCEEDED(IDXGISwapChain4_GetDesc1(g_fg.sc, &d1)) && d1.Width) { g_fg.w = d1.Width; g_fg.h = d1.Height; } else { g_fg.w = d->BufferDesc.Width; g_fg.h = d->BufferDesc.Height; }
    at = "the back buffer"; hr = E_FAIL; if (!fg_tex(&g_fg.bb, g_fg.w, g_fg.h, DXGI_FORMAT_R8G8B8A8_UNORM)) goto fail;
    fg_hd_attach(); if (!fg_bufs()) goto fail;
    REL(ad); REL(dx);
    g_fg.desc = *d; g_fg.wnd = d->OutputWindow; g_fg.fs = !d->Windowed; g_fg.ref = 1; g_fg.com.lpVtbl = &FSC_VTBL; g_fg.presents = g_fg.made = g_fg.skipped = 0; g_fg.reset = 1; g_fg.fg_failed = 0;
    if (g_fg.fs) fg_cover();
    return S_OK;
fail:
    LOGC(log_s("fg: "); log_s(at); log_s(" failed ("); log_x((ULONG_PTR)(DWORD)hr); log_s(sl ? "): FSR 3 frame generation is tried instead" : "): the game's own swap chain is used, no frame generation"));
    REL(ad); REL(dx); fg_teardown();
    return FAILED(hr) ? hr : E_FAIL;
}

/* Factories of up to three classes: the one of dxgi.dll and those of other mods. Each class has a function of its own here, so that the right original is
 * called, whatever table the object has by then. */
#define FAC_N 3
#define FAC_VT 64
static struct { void **of; PFN_CreateSwapChain_ real; void *vt[FAC_VT]; } g_fac[FAC_N]; static int g_fac_n;
static HRESULT fac_chain(int slot, IDXGIFactory *f, IUnknown *dev, DXGI_SWAP_CHAIN_DESC *d, IDXGISwapChain **out);
static HRESULT STDMETHODCALLTYPE fac_chain0(IDXGIFactory *f, IUnknown *dev, DXGI_SWAP_CHAIN_DESC *d, IDXGISwapChain **out) { return fac_chain(0, f, dev, d, out); }
static HRESULT STDMETHODCALLTYPE fac_chain1(IDXGIFactory *f, IUnknown *dev, DXGI_SWAP_CHAIN_DESC *d, IDXGISwapChain **out) { return fac_chain(1, f, dev, d, out); }
static HRESULT STDMETHODCALLTYPE fac_chain2(IDXGIFactory *f, IUnknown *dev, DXGI_SWAP_CHAIN_DESC *d, IDXGISwapChain **out) { return fac_chain(2, f, dev, d, out); }
static const PFN_CreateSwapChain_ fac_mine[FAC_N] = { fac_chain0, fac_chain1, fac_chain2 };
static HRESULT fac_chain(int slot, IDXGIFactory *f, IUnknown *dev, DXGI_SWAP_CHAIN_DESC *d, IDXGISwapChain **out)
{
    static volatile LONG busy;   /* a swap chain another mod makes while ours is being built goes straight through */
    if (g_cfg.fg && dev && d && out && !g_fg.sc && !g_fg_broken && !InterlockedCompareExchange(&busy, 1, 0)) {
        if (g_fg.sc || g_fg_broken) { InterlockedExchange(&busy, 0); return g_fac[slot].real(f, dev, d, out); }   /* another thread was quicker */
        LOG(log_s("fg: the game makes its swap chain: "); log_u(d->BufferDesc.Width); log_s("x"); log_u(d->BufferDesc.Height); log_s(" format "); log_u(d->BufferDesc.Format); log_s(", "); log_u(d->BufferCount); log_s(" buffers, "); log_s(d->Windowed ? "windowed" : "fullscreen"); log_s(", flags "); log_x(d->Flags));
        WCHAR name[128]; int sl = fg_sl_files() && device_vendor((ID3D11Device *)dev, name, 128) == 0x10de && g_rtx >= 4000;
        if ((sl && SUCCEEDED(fg_create(f, dev, d, 1))) || SUCCEEDED(fg_create(f, dev, d, 0))) { InterlockedExchange(&busy, 0); *out = &g_fg.com; LOGC(log_s("fg: frame generation swap chain in place ("); log_u(g_fg.w); log_s("x"); log_u(g_fg.h); log_s(g_fg.sl ? ", DLSS Frame Generation" : ", FSR 3"); log_s(g_fg.ten ? ", 10 bits for KCDHDR)" : ")")); return S_OK; }
        if (fg_hd_find()) {   /* KCDHDR has left the swap chain to us: ask again, now it makes its own */
            PFN_CreateSwapChain_ again = (PFN_CreateSwapChain_)(*(void ***)f)[10];
            g_fg_broken = 1; InterlockedExchange(&busy, 0); if (again != fac_mine[slot]) return again(f, dev, d, out);
        }
        InterlockedExchange(&busy, 0);
    }
    return g_fac[slot].real(f, dev, d, out);
}
/* the game's factory object gets a copy of its vtable with our CreateSwapChain in it: nothing in dxgi.dll is changed */
static int fac_known(void **vt) { int i; for (i = 0; i < g_fac_n; i++) if (vt == g_fac[i].of || vt == g_fac[i].vt) return i; return -1; }
static int fac_take(void *obj)
{
    void **o = *(void ***)obj; int i = fac_known(o), k, n = 0;
    if (i < 0) {
        if (g_fac_n >= FAC_N) return 0;
        i = g_fac_n;
        for (k = 0; k < FAC_VT && readable((const BYTE *)(o + k), 8); k++) { g_fac[i].vt[k] = o[k]; n = k; }
        if (n < 11) return 0;   /* the 12 functions of IDXGIFactory; a mod's own class can have few more */
        g_fac[i].of = o; g_fac[i].real = (PFN_CreateSwapChain_)o[10]; g_fac[i].vt[10] = (void *)fac_mine[i]; g_fac_n++;
    }
    if (o != g_fac[i].vt) *(void ***)obj = g_fac[i].vt;
    return 1;
}
/* ENB gives the game a factory of its own class that calls the real one (2.0.6: until then only the first class seen was hooked, and frame generation did
 * nothing next to ENB). Asked for an interface, it hands out the real one: that gets our function, ENB then wraps our swap chain and goes on working. */
static void *fac_real(void *obj)
{
    static const GUID factory1 = { 0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 } };
    void *r = NULL;
    if (FAILED(IUnknown_QueryInterface((IUnknown *)obj, &factory1, &r)) || !r) { IUnknown_AddRef((IUnknown *)obj); return obj; }
    return r;
}
static HRESULT WINAPI my_CreateDXGIFactory1(REFIID id, void **out)
{
    static volatile LONG lock; static int said; HRESULT hr = g_real_cdf1(id, out); void **o, *in; int ok;   /* fac_real: the caller lets go of it */
    if (FAILED(hr) || !out || !*out || !g_cfg.fg) return hr;
    o = *(void ***)*out; in = fac_real(*out);
    while (InterlockedCompareExchange(&lock, 1, 0)) Sleep(0);
    ok = fac_take(in);
    InterlockedExchange(&lock, 0);
    if ((in != *out || !ok) && said < 3) { said++; LOG(log_s("fg: DXGI factory of "); log_mod((ULONG_PTR)o[10]); log_s(in != *out ? " around the real one: " : ": "); log_s(ok ? "the real one is hooked" : "not hooked, no frame generation")); }
#if DBG
    LOG(log_s("fg: factory "); log_x((ULONG_PTR)*out); log_s(" slot 10 was "); log_mod((ULONG_PTR)o[10]); log_s(" inner "); log_x((ULONG_PTR)in); log_s(" class "); log_i(fac_known(*(void ***)in)); log_s(" of "); log_i(g_fac_n));
#endif
    IUnknown_Release((IUnknown *)in);
    return hr;
}
