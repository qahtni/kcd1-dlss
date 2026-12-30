/* Part of kcd_dlss.c: NVIDIA's NGX library: loading it, its parameter object, the DLSS capability check. */
/* ---- NGX ABI (plain C view of nvsdk_ngx.h / nvsdk_ngx_params.h) ---- */
typedef struct NGX_Parameter NGX_Parameter;      /* opaque C++ object; first qword = vtable */
typedef struct NGX_Handle NGX_Handle;
typedef unsigned int NGX_Result;
#define NGX_OK 1u

typedef struct { const WCHAR *const *Path; unsigned int Length; } NGX_PathListInfo;
typedef void (*NGX_AppLogCallback)(const char *message, int level, int component);
typedef struct { NGX_AppLogCallback LoggingCallback; int MinimumLoggingLevel; unsigned char DisableOtherLoggingSinks; } NGX_LoggingInfo;
typedef struct { NGX_PathListInfo PathListInfo; void *InternalData; NGX_LoggingInfo LoggingInfo; } NGX_FeatureCommonInfo;

typedef NGX_Result (*PFN_D3D11_Init_ProjectID)(const char *id, int engine, const char *ver, const WCHAR *appData,
                                               ID3D11Device *dev, unsigned int sdkVer, const NGX_FeatureCommonInfo *info);
typedef NGX_Result (*PFN_D3D11_Init_Ext)(unsigned long long appId, const WCHAR *appData, ID3D11Device *dev,
                                         unsigned int sdkVer, const NGX_FeatureCommonInfo *info);
typedef NGX_Result (*PFN_D3D11_Shutdown1)(ID3D11Device *dev);
typedef NGX_Result (*PFN_D3D11_Params)(NGX_Parameter **out);
typedef NGX_Result (*PFN_D3D11_DestroyParameters)(NGX_Parameter *p);
typedef NGX_Result (*PFN_D3D11_CreateFeature)(ID3D11DeviceContext *ctx, int feature, NGX_Parameter *p, NGX_Handle **out);
typedef NGX_Result (*PFN_D3D11_ReleaseFeature)(NGX_Handle *h);
typedef NGX_Result (*PFN_D3D11_EvaluateFeature)(ID3D11DeviceContext *ctx, const NGX_Handle *h, const NGX_Parameter *p, void *cb);
typedef NGX_Result (*PFN_OptimalSettingsCallback)(NGX_Parameter *p);

/* vtable of NVSDK_NGX_Parameter, MSVC layout (overload groups reversed) */
enum {
    VT_SET_VOIDP = 0, VT_SET_D3D12 = 1, VT_SET_D3D11 = 2, VT_SET_INT = 3, VT_SET_UINT = 4, VT_SET_DOUBLE = 5, VT_SET_FLOAT = 6, VT_SET_ULL = 7,
    VT_GET_VOIDP = 8, VT_GET_D3D12 = 9, VT_GET_D3D11 = 10, VT_GET_INT = 11, VT_GET_UINT = 12, VT_GET_DOUBLE = 13, VT_GET_FLOAT = 14, VT_GET_ULL = 15,
    VT_RESET = 16
};
typedef void (*VT_SetU)(NGX_Parameter *, const char *, unsigned int);
typedef void (*VT_SetI)(NGX_Parameter *, const char *, int);
typedef void (*VT_SetF)(NGX_Parameter *, const char *, float);
typedef void (*VT_SetP)(NGX_Parameter *, const char *, void *);
typedef NGX_Result (*VT_GetU)(NGX_Parameter *, const char *, unsigned int *);
typedef NGX_Result (*VT_GetI)(NGX_Parameter *, const char *, int *);
typedef NGX_Result (*VT_GetF)(NGX_Parameter *, const char *, float *);
typedef NGX_Result (*VT_GetP)(NGX_Parameter *, const char *, void **);
#define VT(p, i) ((void **)*(void **)(p))[i]
static void p_set_u(NGX_Parameter *p, const char *n, unsigned int v) { ((VT_SetU)VT(p, VT_SET_UINT))(p, n, v); }
static void p_set_i(NGX_Parameter *p, const char *n, int v) { ((VT_SetI)VT(p, VT_SET_INT))(p, n, v); }
static void p_set_f(NGX_Parameter *p, const char *n, float v) { ((VT_SetF)VT(p, VT_SET_FLOAT))(p, n, v); }
static void p_set_res(NGX_Parameter *p, const char *n, ID3D11Resource *v) { ((VT_SetP)VT(p, g_mac ? VT_SET_D3D11 : VT_SET_VOIDP))(p, n, v); }   /* the same as NVIDIA's SetD3d11Resource helper on a Mac */
static NGX_Result p_get_u(NGX_Parameter *p, const char *n, unsigned int *v) { return ((VT_GetU)VT(p, VT_GET_UINT))(p, n, v); }
static NGX_Result p_get_i(NGX_Parameter *p, const char *n, int *v) { return ((VT_GetI)VT(p, VT_GET_INT))(p, n, v); }
static NGX_Result p_get_f(NGX_Parameter *p, const char *n, float *v) { return ((VT_GetF)VT(p, VT_GET_FLOAT))(p, n, v); }
static NGX_Result p_get_p(NGX_Parameter *p, const char *n, void **v) { return ((VT_GetP)VT(p, VT_GET_VOIDP))(p, n, v); }

static int g_core_from_game_dir;   /* NGX core came from the game folder (OptiScaler drop-in or a copied core) */
static int core_any_gpu(void) { return g_core_from_game_dir || g_mac; }   /* this core does not need an NVIDIA adapter (Mac: the core belongs to the Metal layer) */
static ID3D11DeviceContext *g_tick_ctx;   /* 0.8.1: the context the renderer draws with (last OMSetRenderTargets caller) */
static int g_nv_seen;       /* 0.8.1: an NVIDIA device was created while an NGX core is loaded */
static int g_ngx_dead;      /* NGX itself said no on the renderer's device: final for this start */
static int g_no_upscaler;   /* 0.7.4: set at device creation when no NGX core / no NVIDIA + no drop-in: modes keep the native size */
static struct {
    HMODULE core;
    PFN_D3D11_Init_ProjectID InitProjectID;
    PFN_D3D11_Init_Ext InitExt;
    PFN_D3D11_Shutdown1 Shutdown1;
    PFN_D3D11_Params GetCapabilityParameters, AllocateParameters;
    PFN_D3D11_DestroyParameters DestroyParameters;
    PFN_D3D11_CreateFeature CreateFeature;
    PFN_D3D11_ReleaseFeature ReleaseFeature;
    PFN_D3D11_EvaluateFeature EvaluateFeature;
    ID3D11Device *dev;
    int inited;
    int available;
    int useless;           /* a core without the exports we call was found: not loaded again */
    NGX_Parameter *caps;   /* capability parameters (never destroyed): carry DLSSOptimalSettingsCallback */
} g_ngx;

static void ngx_log_cb(const char *message, int level, int component)
{
    (void)component;
    DLOG(log_s("NGX["); log_i(level); log_s("]: "); log_s(message ? message : ""));   /* NGX chatter: debug build only */
}

static HMODULE ngx_load_core(void)
{
    static const WCHAR *names[] = { L"nvngx.dll", L"_nvngx.dll" };
    static const struct { const WCHAR *key, *val; } regs[] = {
        { L"System\\CurrentControlSet\\Services\\nvlddmkm\\Parameters\\NGXCore", L"NGXPath" },
        { L"System\\CurrentControlSet\\Services\\nvlddmkm\\NGXCore", L"NGXPath" },
        { L"SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore", L"FullPath" },
    };
    WCHAR path[MAX_PATH + 40]; HMODULE h; DWORD i, k, sz;
    /* 0. KCDDLSS.ini NgxDll = <file in Bin\Win64>: an alternative NGX provider, e.g. OptiScaler.dll (FSR 3.1 / FSR 4 / XeSS) */
    if (g_cfg.ngxdll[0]) {
        path[0] = 0; wcat(path, MAX_PATH + 40, g_dir); wcat(path, MAX_PATH + 40, L"\\"); wcat(path, MAX_PATH + 40, g_cfg.ngxdll);
        h = LoadLibraryW(path);
        if (h) { g_core_from_game_dir = 1; LOG(log_s("NGX provider from KCDDLSS.ini NgxDll: "); log_w(path)); return h; }
        LOG(log_s("NgxDll "); log_w(path); log_s(" did not load (error "); log_u(GetLastError()); log_s("): falling back to the normal NGX core search"));
    }
    /* 1. next to the game (an OptiScaler drop-in or a copied core wins) */
    for (i = 0; i < 2; i++) {
        path[0] = 0; wcat(path, MAX_PATH + 40, g_dir); wcat(path, MAX_PATH + 40, L"\\"); wcat(path, MAX_PATH + 40, names[i]);
        h = LoadLibraryW(path);
        if (h) { g_core_from_game_dir = 1; LOG(log_s("NGX core from the game folder: "); log_w(path)); return h; }
    }
    /* 2. the driver's NGXCore folder from the registry */
    for (k = 0; k < 3; k++) {
        sz = sizeof path - 40 * sizeof(WCHAR); path[0] = 0;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, regs[k].key, regs[k].val, RRF_RT_REG_SZ, NULL, path, &sz) != ERROR_SUCCESS || !path[0]) continue;
        for (i = 0; i < 2; i++) {
            WCHAR full[MAX_PATH + 40]; full[0] = 0;
            wcat(full, MAX_PATH + 40, path);
            if (full[wlen(full) - 1] != L'\\') wcat(full, MAX_PATH + 40, L"\\");
            wcat(full, MAX_PATH + 40, i ? names[0] : names[1]);           /* _nvngx.dll first (drivers 471.11+) */
            h = LoadLibraryW(full);
            if (h) { LOG(log_s("NGX core from the driver: "); log_w(full)); return h; }
        }
    }
    /* 3. plain search path */
    h = LoadLibraryW(L"_nvngx.dll"); if (!h) h = LoadLibraryW(L"nvngx.dll");
    if (!h && g_mac) h = LoadLibraryW(L"nvngx-on-metalfx.dll");   /* Apple's name for it in the Game Porting Toolkit */
    if (h) LOG(log_s("NGX core from the search path"));
    return h;
}

static int ngx_resolve(void)
{
    HMODULE c = g_ngx.core;
    g_ngx.InitProjectID = (PFN_D3D11_Init_ProjectID)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_Init_ProjectID");
    g_ngx.InitExt = (PFN_D3D11_Init_Ext)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_Init_Ext");
    g_ngx.Shutdown1 = (PFN_D3D11_Shutdown1)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_Shutdown1");
    g_ngx.GetCapabilityParameters = (PFN_D3D11_Params)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_GetCapabilityParameters");
    g_ngx.AllocateParameters = (PFN_D3D11_Params)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_AllocateParameters");
    g_ngx.DestroyParameters = (PFN_D3D11_DestroyParameters)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_DestroyParameters");
    g_ngx.CreateFeature = (PFN_D3D11_CreateFeature)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_CreateFeature");
    g_ngx.ReleaseFeature = (PFN_D3D11_ReleaseFeature)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_ReleaseFeature");
    g_ngx.EvaluateFeature = (PFN_D3D11_EvaluateFeature)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_EvaluateFeature");
    LOG(log_s("NGX exports: Init_ProjectID "); log_s(g_ngx.InitProjectID ? "yes" : "no");
        log_s(", Init_Ext "); log_s(g_ngx.InitExt ? "yes" : "no");
        log_s(", Shutdown1 "); log_s(g_ngx.Shutdown1 ? "yes" : "no");
        log_s(", GetCapabilityParameters "); log_s(g_ngx.GetCapabilityParameters ? "yes" : "no");
        log_s(", AllocateParameters "); log_s(g_ngx.AllocateParameters ? "yes" : "no");
        log_s(", Create/Release/Evaluate "); log_s(g_ngx.CreateFeature && g_ngx.ReleaseFeature && g_ngx.EvaluateFeature ? "yes" : "no"));
    return (g_ngx.InitProjectID || g_ngx.InitExt) && g_ngx.GetCapabilityParameters && g_ngx.AllocateParameters &&
           g_ngx.DestroyParameters && g_ngx.CreateFeature && g_ngx.ReleaseFeature && g_ngx.EvaluateFeature;
}

static void log_get_i(NGX_Parameter *p, const char *name)
{
    int v = -12345; NGX_Result r = p_get_i(p, name, &v);
    LOG(log_s("  "); log_s(name); log_s(" = "); if (r == NGX_OK) log_i(v); else { log_s("<not set, result "); log_x(r); log_s(">"); });
}

/* optimal render size for one output size and quality; exercises Set(uint) and Get(uint)/Get(void*) slots */
static void ngx_log_optimal(unsigned int ow, unsigned int oh, int quality, const char *qname, unsigned int *rw_out, unsigned int *rh_out)
{
    NGX_Parameter *p = NULL; PFN_OptimalSettingsCallback cb = NULL; unsigned int w = 0, h = 0, minw = 0, minh = 0, maxw = 0, maxh = 0;
    float sharp = 0; NGX_Result r; int own = 0;
    if (rw_out) *rw_out = 0;
    if (rh_out) *rh_out = 0;
    p = g_ngx.caps;   /* the optimal-settings callback is only present on the capability parameters (nvsdk_ngx_helpers.h) */
    if (!p) { if (g_ngx.AllocateParameters(&p) != NGX_OK || !p) { LOG(log_s("AllocateParameters failed")); return; } own = 1; }
    p_set_u(p, "Width", ow); p_set_u(p, "Height", oh);
    p_set_u(p, "OutWidth", ow); p_set_u(p, "OutHeight", oh);
    p_set_i(p, "PerfQualityValue", quality);
    p_set_i(p, "RTXValue", 0);
    r = p_get_p(p, "DLSSOptimalSettingsCallback", (void **)&cb);
    if (r != NGX_OK || !cb) { LOG(log_s("  no DLSSOptimalSettingsCallback (result "); log_x(r); log_s(")")); if (own) g_ngx.DestroyParameters(p); return; }
    r = cb(p);
    p_get_u(p, "OutWidth", &w); p_get_u(p, "OutHeight", &h);
    p_get_u(p, "DLSS.Get.Dynamic.Min.Render.Width", &minw); p_get_u(p, "DLSS.Get.Dynamic.Min.Render.Height", &minh);
    p_get_u(p, "DLSS.Get.Dynamic.Max.Render.Width", &maxw); p_get_u(p, "DLSS.Get.Dynamic.Max.Render.Height", &maxh);
    p_get_f(p, "Sharpness", &sharp);
    LOG(log_s("  optimal "); log_u(ow); log_s("x"); log_u(oh); log_s(" "); log_s(qname); log_s(": render "); log_u(w); log_s("x"); log_u(h);
        log_s(" (min "); log_u(minw); log_s("x"); log_u(minh); log_s(", max "); log_u(maxw); log_s("x"); log_u(maxh); log_s("), callback result "); log_x(r));
    if (r == NGX_OK && w >= 64 && h >= 64 && w <= ow && h <= oh) { if (rw_out) *rw_out = w; if (rh_out) *rh_out = h; }
    if (own) g_ngx.DestroyParameters(p);
}

static void ngx_init(ID3D11Device *dev)
{
    static const WCHAR *paths[1]; NGX_FeatureCommonInfo info; NGX_Parameter *caps = NULL; NGX_Result r;
    int avail = 0;
    if (g_ngx.inited) {
        LOG(log_s("NGX already initialised on device "); log_x((ULONG_PTR)g_ngx.dev); log_s(": shutting it down first"));
        if (g_ngx.Shutdown1) g_ngx.Shutdown1(g_ngx.dev);
        g_ngx.inited = 0; g_ngx.available = 0;
    }
    if (!g_ngx.core || !g_ngx.CreateFeature) { LOGC(log_s("no usable NGX core (nvngx.dll / _nvngx.dll): DLSS unavailable, nothing changed")); return; }
    paths[0] = g_dir;
    memset(&info, 0, sizeof info);
    info.PathListInfo.Path = paths; info.PathListInfo.Length = 1;
    info.LoggingInfo.LoggingCallback = ngx_log_cb; info.LoggingInfo.MinimumLoggingLevel = 1; info.LoggingInfo.DisableOtherLoggingSinks = 0;
    if (g_ngx.InitProjectID) {
        r = g_ngx.InitProjectID(NGX_PROJECT_ID, NGX_ENGINE_TYPE_CUSTOM, "0.2.0", g_dir, dev, NGX_VERSION_API, &info);
        LOG(log_s("NVSDK_NGX_D3D11_Init_ProjectID: result "); log_x(r));
    } else {
        r = g_ngx.InitExt(0x24480451ull, g_dir, dev, NGX_VERSION_API, &info);
        LOG(log_s("NVSDK_NGX_D3D11_Init_Ext: result "); log_x(r));
    }
    if (r != NGX_OK) { LOGC(log_s("NGX init failed: DLSS unavailable, nothing changed")); return; }
    g_ngx.inited = 1; g_ngx.dev = dev;

    r = g_ngx.GetCapabilityParameters(&caps);
    if (r != NGX_OK || !caps) { LOG(log_s("GetCapabilityParameters: result "); log_x(r)); return; }
    LOG(log_s("capabilities:"));
    log_get_i(caps, "SuperSampling.Available");
    log_get_i(caps, "SuperSampling.NeedsUpdatedDriver");
    log_get_i(caps, "SuperSampling.MinDriverVersionMajor");
    log_get_i(caps, "SuperSampling.MinDriverVersionMinor");
    log_get_i(caps, "SuperSampling.FeatureInitResult");
    log_get_i(caps, "Snippet.OptLevel");
    log_get_i(caps, "Snippet.IsDevBranch");
    { unsigned long long raw = 0; NGX_Result rr = ((NGX_Result (*)(NGX_Parameter *, const char *, unsigned long long *))VT(caps, VT_GET_ULL))(caps, "SuperSampling.Available", &raw);
      LOG(log_s("  slot check: Get(ull) SuperSampling.Available = "); log_x((ULONG_PTR)raw); log_s(", result "); log_x(rr)); }
    if (p_get_i(caps, "SuperSampling.Available", &avail) == NGX_OK && avail) g_ngx.available = 1;
    g_ngx.caps = caps;
}
static int file_in_dir(const WCHAR *name)   /* next to the plugin */
{
    WCHAR path[MAX_PATH + 40]; path[0] = 0; wcat(path, MAX_PATH + 40, g_dir); wcat(path, MAX_PATH + 40, L"\\"); wcat(path, MAX_PATH + 40, name);
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}
static const char *ngx_why(void)   /* why NGX has no DLSS here, in words a player can act on */
{
    int old = 0;
    if (g_mac) return "MetalFX is not available (turn on DLSS in the advanced settings of the CrossOver bottle)";
    if (g_ngx.caps && p_get_i(g_ngx.caps, "SuperSampling.NeedsUpdatedDriver", &old) == NGX_OK && old) return "the NVIDIA driver is too old for this DLSS version: update it";
    if (!core_any_gpu() && !file_in_dir(L"nvngx_dlss.dll")) return "nvngx_dlss.dll is missing in Bin\\Win64: run the installer again";
    if (!g_ngx.inited) return "NVIDIA's DLSS library did not start (result above)";
    return "this graphics card has no DLSS (GeForce RTX only). The OptiScaler download gives it FSR or XeSS";
}
