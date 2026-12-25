/* mac_test.c: the Mac paths (g_mac) offline, on Wine for Linux. The plugin source is compiled in, as in unit_test.c.
 *   1. platform detection, the ini switches, frame generation off, MetalFX's scale limit
 *   2. D3D objects in memory Wine does not manage (a raw Linux mmap): reading them, and the context hook that needs a copy of the vtable
 *   3. NGX calls against DXMT 0.72's real NGX code (CrossOver 26; work/mac/ngxtest builds nvngx.dll) with a fake device context
 * Cannot test: Metal, MetalFX's picture, Apple's D3DMetal, Rosetta. Run: see ../test.sh. Exit code = failed checks. */
#include "../kcd_dlss.c"
static int t_fail, t_n;
static void t_out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, NULL); }
static void t_check(int ok, const char *what) { t_n++; if (!ok) { t_fail++; t_out("FAIL  mac: "); t_out(what); t_out("\n"); } }
#define T(x) t_check((x) ? 1 : 0, #x)

static __attribute__((sysv_abi, noinline)) long long sc6(long long n, long long a, long long b, long long c, long long d, long long e, long long f)
{
    long long r; register long long r10 __asm__("r10") = d, r8 __asm__("r8") = e, r9 __asm__("r9") = f;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return r;
}
#define FMAP(n) ((BYTE *)sc6(9, 0, (n), 3, 0x22, -1, 0))          /* mmap: private, anonymous, read + write */
#define FPROT(p, n, f) sc6(10, (long long)(p), (n), (f), 0, 0, 0)   /* mprotect: 0 none, 1 read, 3 read + write */

static int n_ds, n_other, n_up;
static void STDMETHODCALLTYPE f_other(void *c) { (void)c; n_other++; }
static void STDMETHODCALLTYPE f_omds(ID3D11DeviceContext *c, ID3D11DepthStencilState *s, UINT r) { (void)c; (void)s; if (r == 7) n_ds++; }

/* a fake device context for DXMT's NGX: QueryInterface gives the same object, slot 3 takes the upscale, slot 6 says "supported" */
typedef struct { UINT w, h; BOOL autoexp, reset, depthrev, mvdisp; ID3D11Resource *color, *depth, *mv, *out; float mvx, mvy, pre; ID3D11Resource *exp; float jx, jy; } UpDesc;   /* MTL_TEMPORAL_UPSCALE_D3D11_DESC */
static UpDesc g_up; static void *g_ngxctx[1]; static void *g_ngxvt[8];
static HRESULT STDMETHODCALLTYPE c_qi(void *t, REFIID id, void **o) { (void)id; *o = t; return S_OK; }
static ULONG STDMETHODCALLTYPE c_ref(void *t) { (void)t; return 1; }
static void STDMETHODCALLTYPE c_up(void *t, const UpDesc *d) { (void)t; g_up = *d; n_up++; }
static HRESULT STDMETHODCALLTYPE c_feat(void *t, int f, void *p, UINT n) { (void)t; if (f || n != 4) return E_INVALIDARG; *(BOOL *)p = TRUE; return S_OK; }

static NGX_Result eval(NGX_Parameter *p, NGX_Handle *f, ID3D11DeviceContext *c, ID3D11Resource *a, ID3D11Resource *b, ID3D11Resource *d, ID3D11Resource *e)   /* the calls of dlss_frame() */
{
    p_set_res(p, "Color", a); p_set_res(p, "Output", b); p_set_res(p, "Depth", d); p_set_res(p, "MotionVectors", e);
    p_set_f(p, "Jitter.Offset.X", -0.25f); p_set_f(p, "Jitter.Offset.Y", 0.125f); p_set_f(p, "MV.Scale.X", 1.0f); p_set_f(p, "MV.Scale.Y", 1.0f); p_set_i(p, "Reset", 1);
    p_set_f(p, "Sharpness", 0); p_set_u(p, "DLSS.Render.Subrect.Dimensions.Width", 1280); p_set_u(p, "DLSS.Render.Subrect.Dimensions.Height", 832);
    p_set_f(p, "DLSS.Exposure.Scale", 1.0f); p_set_f(p, "DLSS.Pre.Exposure", 1.0f);
    n_up = 0; memset(&g_up, 0, sizeof g_up);
    return g_ngx.EvaluateFeature(c, f, p, NULL);
}

void mac_entry(void)
{
    static void *heapvt[600]; int i; BYTE *f; void **fvt, **own; ID3D11DeviceContext *ctx, *ctx2; static void *obj[2], *obj2[2]; DWORD old; UINT w, h;
    InitializeCriticalSection(&g_log_cs);
    g_dir[0] = L'.'; g_dir[1] = 0;
    /* 1. platform */
    platform_detect(); T(g_wine == 1); T(g_mac == 0); T(streq(g_host_sys, "Linux")); T(g_host_rel[0] != 0);
    g_cfg.fg = 2; platform_apply(); T(g_mac == 0); T(g_cfg.fg == 2);                                 /* Linux: nothing changes */
    T(!core_any_gpu()); g_core_from_game_dir = 1; T(core_any_gpu()); g_core_from_game_dir = 0;
    f = FMAP(8192); T((ULONG_PTR)f > 0x10000 && (ULONG_PTR)f < 0x800000000000ull);
    T(!readable(f, 8));                                                                                /* and Wine's view of foreign memory stays "not readable" */
    g_mac_cfg = 1; platform_apply(); T(g_mac == 1); T(g_cfg.fg == 0); T(!fg_available()); T(core_any_gpu());
    g_mac_cfg = 0; platform_apply(); T(g_mac == 0); g_mac_cfg = 1; platform_apply(); T(g_mac == 1);
    /* MetalFX: never more than 3.0, on the screens Macs have */
    { static const UINT s[][2] = { { 2560, 1664 }, { 1710, 1112 }, { 1470, 956 }, { 1512, 982 }, { 1728, 1117 }, { 3024, 1964 }, { 3456, 2234 }, { 1920, 1080 }, { 3840, 2160 }, { 2560, 1440 } };
      for (i = 0; i < 10; i++) { w = mfx_size((UINT)((float)s[i][0] / 3.0f + 0.5f), s[i][0]); h = mfx_size((UINT)((float)s[i][1] / 3.0f + 0.5f), s[i][1]); T(w * 3 >= s[i][0] && w * 3 < s[i][0] + 3); T(h * 3 >= s[i][1] && h * 3 < s[i][1] + 3); }
      T(mfx_size(1280, 2560) == 1280); T(mfx_size(1080, 1080) == 1080); }
    /* 2. foreign memory: read-only, unmapped, ordinary */
    T(readable(f, 8192)); FPROT(f, 8192, 1); T(readable(f, 8192)); FPROT(f + 4096, 4096, 0); T(readable(f, 4096)); T(!readable(f, 4097)); T(!readable((BYTE *)0x7000000, 8));
    T(readable((BYTE *)heapvt, sizeof heapvt)); T(g_probing == 0);
    { BYTE *v = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS); T(!readable(v, 8)); VirtualFree(v, 0, MEM_RELEASE); }
    /* the context: vtable in foreign read-only memory, 300 entries and two words in front */
    f = FMAP(4096); fvt = (void **)f + 2; for (i = -2; i < 300; i++) fvt[i] = (void *)f_other;
    fvt[36] = (void *)f_omds; FPROT(f, 4096, 1);
    T(!VirtualProtect(&fvt[10], 8, PAGE_READWRITE, &old));
    obj[0] = fvt; obj2[0] = fvt; ctx = (ID3D11DeviceContext *)obj; ctx2 = (ID3D11DeviceContext *)obj2;
    hook_ctx(ctx); own = obj[0];
    T(own != fvt); T(g_ctxh_n == 1); T(own[33] == (void *)my_OMSetRT); T(own[36] == (void *)my_OMSetDS); T(own[10] == (void *)my_PSSetSamplers); T(own[-2] == (void *)f_other); T(own[-1] == (void *)f_other);
    T(own[9] == (void *)f_other); T(own[299] == (void *)f_other); T(fvt[33] == (void *)f_other);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 7); T(n_ds == 1);                          /* ours, then the original */
    ((void (STDMETHODCALLTYPE *)(void *))own[50])(ctx); T(n_other == 1);
    hook_ctx(ctx); T(obj[0] == own); T(g_ctxh_n == 1);
    obj[0] = fvt; hook_ctx(ctx); T(obj[0] == own); T(g_ctxh_n == 1);                                 /* put back by somebody: taken again */
    hook_ctx(ctx2); T(obj2[0] == own); T(g_ctxh_n == 1);
    /* too short to be a context: left alone */
    { static const int len[2] = { 60, 90 }; int k;
      for (k = 0; k < 2; k++) { f = FMAP(8192); fvt = (void **)(f + 4096) - len[k]; for (i = -2; i < len[k]; i++) fvt[i] = (void *)f_other;
          FPROT(f + 4096, 4096, 0); FPROT(f, 4096, 1); obj2[0] = fvt; hook_ctx(ctx2); T(obj2[0] == fvt); T(g_ctxh_n == 1); } }
    /* an ordinary vtable (DXMT: a Windows DLL) is still written in place */
    for (i = 0; i < 600; i++) heapvt[i] = (void *)f_other;
    obj2[0] = heapvt; hook_ctx(ctx2); T(obj2[0] == heapvt); T(heapvt[33] == (void *)my_OMSetRT); T(g_ctxh_n == 2);
    /* 3. DXMT 0.72's NGX */
    g_ngx.core = ngx_load_core();
    if (!g_ngx.core || !g_core_from_game_dir) t_out("note  mac: no nvngx.dll of DXMT here, NGX part skipped\n");
    else {
        ID3D11Resource *a = (ID3D11Resource *)0x1110, *b = (ID3D11Resource *)0x2220, *d = (ID3D11Resource *)0x3330, *e = (ID3D11Resource *)0x4440; NGX_Parameter *p = NULL; NGX_Handle *ft = NULL; NGX_Result r; ID3D11DeviceContext *nc = (ID3D11DeviceContext *)g_ngxctx;
        g_ngxvt[0] = (void *)c_qi; g_ngxvt[1] = g_ngxvt[2] = (void *)c_ref; g_ngxvt[3] = (void *)c_up; g_ngxvt[4] = g_ngxvt[5] = (void *)f_other; g_ngxvt[6] = (void *)c_feat; g_ngxctx[0] = g_ngxvt;
        T(ngx_resolve()); ngx_init((ID3D11Device *)0x5550); T(g_ngx.inited == 1); T(g_ngx.available == 1);
        ngx_log_optimal(2560, 1664, 0, "Performance", &w, &h); T(w == 1280 && h == 832);
        ngx_log_optimal(2560, 1664, 3, "UltraPerformance", &w, &h); T(w == 854 && h == 555); T(mfx_size(w, 2560) == w && mfx_size(h, 1664) == h);
        ngx_log_optimal(2560, 1664, 5, "DLAA", &w, &h); T(w == 2560 && h == 1664);
        T(g_ngx.AllocateParameters(&p) == NGX_OK && p);
        if (p) {
            preset_apply(p); p_set_u(p, "Width", 1280); p_set_u(p, "Height", 832); p_set_u(p, "OutWidth", 2560); p_set_u(p, "OutHeight", 1664);
            p_set_i(p, "PerfQualityValue", 0); p_set_i(p, "DLSS.Feature.Create.Flags", DLSS_FLAGS); p_set_u(p, "DLSS.Enable.Output.Subrects", 0);
            r = g_ngx.CreateFeature(nc, NGX_FEATURE_SUPERSAMPLING, p, &ft); T(r == NGX_OK && ft);
            if (r == NGX_OK && ft) {
                r = eval(p, ft, nc, a, b, d, e); T(r == NGX_OK); T(n_up == 1);
                T(g_up.color == a && g_up.out == b && g_up.depth == d && g_up.mv == e && !g_up.exp); T(g_up.w == 1280 && g_up.h == 832); T(g_up.jx == -0.25f && g_up.jy == 0.125f); T(g_up.mvx == 1.0f && g_up.mvy == 1.0f && g_up.pre == 1.0f);
                T(g_up.depthrev == 1); T(g_up.autoexp == 1); T(g_up.mvdisp == 0); T(g_up.reset == 1);
                /* the released 1.1.0 hands the textures over as void*: DXMT 0.72 refuses that (the reason for p_set_res) */
                g_mac = 0; g_ngx.DestroyParameters(p); g_ngx.AllocateParameters(&p); r = eval(p, ft, nc, a, b, d, e); T(r != NGX_OK); T(n_up == 0);
                t_out(r != NGX_OK && n_up == 0 ? "ok    mac: void* textures refused by DXMT 0.72, D3D11 setter accepted\n" : "note  mac: this DXMT takes void* textures too\n");
                g_mac = 1; g_ngx.ReleaseFeature(ft);
            }
        }
    }
    t_out(t_fail ? "FAIL  mac test: " : "ok    mac test: "); { char nb[12]; int k = 11, x = t_n - t_fail; nb[k] = 0; do { nb[--k] = (char)('0' + x % 10); x /= 10; } while (x); t_out(nb + k); }
    t_out(" checks passed"); if (t_fail) t_out(" (some FAILED, see above)"); t_out("\n");
    ExitProcess((UINT)t_fail);
}
