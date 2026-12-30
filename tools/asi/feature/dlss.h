/* Part of kcd_dlss.c: the DLSS feature: making it, dropping it, textures, presets, failures. */
static float halton(unsigned int i, unsigned int b) { float f = 1.0f, r = 0.0f; while (i) { f /= (float)b; r += f * (float)(i % b); i /= b; } return r; }

static void dl_fail(const char *what)   /* log the first few problems only */
{
    if (g_dl.errs++ < 6) LOG(log_s("dlss: "); log_s(what); log_s(g_dl.errs == 6 ? " (further errors not logged)" : ""));
}

/* DLSS cannot go on: the game must not stay at the small render size with its own blurry stretch, so the next frame start
 * applies the mode again, which now means the native size (mode_apply). A new pick in the menu tries DLSS again. */
static int g_up_in;   /* inside dlss_frame */
static int g_bf_on, g_bf_in, g_reapply, g_dl_stale;   /* 1.0.0: RT_BeginFrame hook state (hook_beginframe); g_bf_on = the per-frame work runs there, not in OMSetRenderTargets */
static void dl_stop(const char *why)
{
    if (g_dl.disabled) return;
    g_dl.disabled = 1; g_dl.why = why; g_dl.efail = 0;
    LOGC(log_s("dlss: switched off: "); log_s(why); log_s(". Back to the game's native resolution; pick a mode in the menu to try again"));
    g_reapply = 1;
}

static int tex_desc(ID3D11Resource *res, D3D11_TEXTURE2D_DESC *d)
{
    ID3D11Texture2D *t = NULL;
    memset(d, 0, sizeof *d);
    if (!res || FAILED(ID3D11Resource_QueryInterface(res, &IID_Tex2D_local, (void **)&t)) || !t) return 0;
    ID3D11Texture2D_GetDesc(t, d); ID3D11Texture2D_Release(t);
    return 1;
}

static DXGI_FORMAT uav_format(DXGI_FORMAT f)   /* UAVs cannot be sRGB or typeless; the copy back is bit-exact anyway */
{
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return f;
    }
}

static ID3D11ShaderResourceView *depth_view(void)   /* the game's hardware-depth SRV global; validated before use */
{
    ID3D11ShaderResourceView **pp = (ID3D11ShaderResourceView **)WH(A_DEPTH_SRV), *v, *q = NULL;
    if (!pp || !readable((BYTE *)pp, 8)) return NULL;
    v = *pp;
    if (!v || !readable((BYTE *)v, 8) || !readable(*(BYTE **)v, 8 * 4)) return NULL;
    if (FAILED(ID3D11ShaderResourceView_QueryInterface(v, &IID_SRV_local, (void **)&q))) return NULL;
    return q;
}

/* the game's object-velocity buffer ($VelocityObjects, written by moving/skinned objects within r_MotionBlurMaxViewDist;
 * x == 0 means "no object velocity", else prevUV - uv encoded sign*sqrt, *0.5 + 127/255 (Common.cfi EncodeMotionVector)) */
static ID3D11ShaderResourceView *velocity_view(UINT *vw, UINT *vh)
{
    BYTE **slot = (BYTE **)WH(A_VELOCITY_TEX), *t, *devtex; ID3D11ShaderResourceView *v, *q = NULL; int eye;
    static int logged, warned;
    if (!slot) return NULL;
    if (WH(A_STEREO_EYE) && readable(WH(A_STEREO_EYE), 4)) { eye = *(int *)WH(A_STEREO_EYE); if (eye == 1) slot++; }   /* unresolved: mono */
    if (!readable((BYTE *)slot, 8)) return NULL;
    t = *slot;
    if (!t || !readable(t, 0xd0)) return NULL;
    if (t[0x4e] != 0x0b && t[0x4e] != ETF_R16G16F) { if (!warned) { warned = 1; LOG(log_s("velocity: $VelocityObjects eTF is "); log_x(t[0x4e]); log_s(", expected 0xb/0xe: object motion vectors off")); } return NULL; }
    *vw = *(USHORT *)(t + CT_WIDTH); *vh = *(USHORT *)(t + CT_WIDTH + 2);
    v = *(ID3D11ShaderResourceView **)(t + CT_SRV);
    if (!v || !readable((BYTE *)v, 8) || !readable(*(BYTE **)v, 8 * 4)) return NULL;
    if (FAILED(ID3D11ShaderResourceView_QueryInterface(v, &IID_SRV_local, (void **)&q)) || !q) return NULL;
    if (!logged) {
        ID3D11Resource *res = NULL; D3D11_TEXTURE2D_DESC d; devtex = *(BYTE **)(t + CT_DEVTEX);
        logged = 1;
        ID3D11ShaderResourceView_GetResource(q, &res);
        LOG(log_s("velocity: $VelocityObjects "); log_u(*vw); log_s("x"); log_u(*vh); log_s(" eTF "); log_x(t[0x4e]); log_s(", srv "); log_x((ULONG_PTR)v); log_s(", resource "); log_x((ULONG_PTR)res);
            log_s(devtex && readable(devtex, 8) && *(ID3D11Resource **)devtex == res ? " (matches CTexture+0x30)" : " (CTexture+0x30 differs!)"));
        if (tex_desc(res, &d)) LOG(log_s("velocity: DXGI format "); log_u(d.Format); log_s(" "); log_u(d.Width); log_s("x"); log_u(d.Height); log_s(" bind "); log_x(d.BindFlags));
        REL(res);
    }
    return q;
}

static void dm_native_free(void);
static void mb_free(void);
static ID3D11Resource *mb_pass(ID3D11Device *dev, ID3D11DeviceContext *c, ID3D11Resource *shown, int hdr);
static ID3D11Resource *late_pass(ID3D11Device *dev, ID3D11DeviceContext *c, ID3D11Resource *shown, ID3D11Resource *scene); static void late_free(void); static void late_again(void); static void copy_hold(BYTE *r, int due);
static void dl_release_feature(void)
{
    dm_native_free(); mb_free(); late_free(); late_again();
    if (g_dl.feature) { g_ngx.ReleaseFeature(g_dl.feature); g_dl.feature = NULL; }
    REL(g_dl.shp); REL(g_dl.shprtv); REL(g_dl.outsrv); g_dl.shp_failed = 0; REL(g_dl.finrtv); REL(g_dl.fin);
    REL(g_dl.out); REL(g_dl.mv); REL(g_dl.colsrv); REL(g_dl.col);
}

/* render preset hints (one per PerfQuality value, index = NGX PerfQuality: Perf, Balanced, Quality, UltraPerf, UltraQuality, DLAA) */
static const char *PRESET_PARAMS[6] = { "DLSS.Hint.Render.Preset.Performance", "DLSS.Hint.Render.Preset.Balanced", "DLSS.Hint.Render.Preset.Quality",
                                        "DLSS.Hint.Render.Preset.UltraPerformance", "DLSS.Hint.Render.Preset.UltraQuality", "DLSS.Hint.Render.Preset.DLAA" };
/* GeForce RTX 20 and 30 have no FP8 units: models M and L cost them so much that Performance can end up slower than no DLSS at all
 * (press tests of DLSS 4.5, January 2026). NVIDIA made M and L for RTX 40 and newer. The older cards get K in every mode. */
static int rtx_old(void) { return g_rtx >= 2000 && g_rtx < 4000; }
static unsigned int preset_value(int quality)   /* NVSDK_NGX_DLSS_Hint_Render_Preset value: A = 1 ... E 5, F 6, J 10, K 11, L 12, M 13; 0 = DLL default */
{
    static const unsigned int tf[6] = { 13, 11, 11, 12, 11, 11 };   /* M, K, K, L, K, K */
    static const unsigned int cnn[6] = { 5, 5, 5, 6, 6, 6 };          /* E, E, E, F, F, F */
    if (quality < 0 || quality > 5) quality = 0;
    if (g_cfg.preset == 0) return rtx_old() ? 11 : tf[quality];
    if (g_cfg.preset == 1) return cnn[quality];
    if (g_cfg.preset == 3) return (unsigned int)g_cfg.preset_val;
    return 0;
}
static void preset_apply(NGX_Parameter *p)
{
    int i; unsigned int v = preset_value(g_dl.quality); char letter[2]; static const char *kind[4] = { "Transformer", "CNN", "Default", "letter" };
    for (i = 0; i < 6; i++) p_set_u(p, PRESET_PARAMS[i], preset_value(i));
    letter[0] = v ? (char)('A' + v - 1) : '-'; letter[1] = 0;
    LOG(log_s("dlss: render preset "); log_s(kind[g_cfg.preset & 3]); log_s(": this mode gets preset "); log_s(v ? letter : "DLL default"); log_s(" (value "); log_u(v); log_s(g_cfg.preset == 0 && rtx_old() ? "), K in every mode on RTX 20 / 30" : ")"));
}
/* 1.0.0: the crash on switching modes (CreateFeature 0xbad00002 / 0xbad0000d, "CreateTexture2DResource failed", DXGI_ERROR_DEVICE_REMOVED;
 * reproduced on the PC 2026-12-23 after 11 and 36 quick switches). NGX reads the game's colour and depth textures through driver view
 * objects the D3D11 runtime does not track. On a mode switch the game destroyed those textures while the GPU was still running the last
 * upscale, and the device was lost. So: (1) before the game resizes its targets, wait until the GPU has finished and free the feature;
 * (2) hold a reference on every NGX input for 8 frames after its last use, for changes the plugin cannot see coming (save load, alt-tab). */
#define HOLD_MAX 12
static struct { ID3D11Resource *res; unsigned int last; } g_held[HOLD_MAX]; static unsigned int g_hold_now;
static void hold_input(ID3D11Resource *res)
{
    int i, k = -1;
    for (i = 0; i < HOLD_MAX; i++) { if (g_held[i].res == res) { g_held[i].last = g_hold_now; return; } if (!g_held[i].res && k < 0) k = i; }
    if (k < 0) { for (k = 0, i = 1; i < HOLD_MAX; i++) if ((int)(g_held[i].last - g_held[k].last) < 0) k = i; REL(g_held[k].res); }
    IUnknown_AddRef((IUnknown *)res); g_held[k].res = res; g_held[k].last = g_hold_now;
}
static void hold_age(int all) { int i; g_hold_now++; for (i = 0; i < HOLD_MAX; i++) if (g_held[i].res && (all || g_hold_now - g_held[i].last > 8)) REL(g_held[i].res); }
static void gpu_wait(ID3D11Device *dev, ID3D11DeviceContext *ctx)   /* everything submitted so far is finished; gives up after 1 s */
{
    D3D11_QUERY_DESC qd; ID3D11Query *q = NULL; BOOL b = FALSE; HRESULT hr = S_FALSE; DWORD t0 = GetTickCount();
    qd.Query = D3D11_QUERY_EVENT; qd.MiscFlags = 0;
    if (FAILED(ID3D11Device_CreateQuery(dev, &qd, &q)) || !q) return;
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)q); ID3D11DeviceContext_Flush(ctx);
    while ((hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q, &b, sizeof b, 0)) == S_FALSE && GetTickCount() - t0 < 1000) Sleep(0);
    if (hr != S_OK) LOG(log_s("dlss: waiting for the GPU before the switch: result "); log_x((ULONG_PTR)(DWORD)hr));
    ID3D11Query_Release(q);
}
/* debug build: the first place where the graphics device is found lost */
#ifdef KCDDLSS_DEBUG
static void dev_check(ID3D11Device *dev, const char *tag)
{
    static int said; HRESULT hr; ID3D11Device *d = dev;
    if (said || !d) return;
    hr = ID3D11Device_GetDeviceRemovedReason(d);
    if (hr != S_OK) { said = 1; LOG(log_s("DEVICE LOST, first seen at: "); log_s(tag); log_s(", reason "); log_x((ULONG_PTR)(DWORD)hr); log_s(", upscaled frame "); log_u(g_dl.frames)); }
}
#else
#define dev_check(d, t) ((void)0)
#endif
static void dl_drop_feature(void) { g_dl_stale = 1; }
static void oq_enter(void); static void oq_leave(void);   /* fg.h: OptiScaler's queues */
static void dl_retire(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
    g_dl_stale = 0;
    if (g_dl.feature) gpu_wait(dev, ctx);
    if (g_dl.feature) { dev_check(dev, "after the GPU wait, before ReleaseFeature"); }
    dl_release_feature(); hold_age(1); dev_check(dev, "after ReleaseFeature");
}
static int out_make(ID3D11Device *dev, UINT nw, UINT nh, DXGI_FORMAT fmt)
{
    D3D11_TEXTURE2D_DESC d; HRESULT hr; memset(&d, 0, sizeof d);
    d.Width = nw; d.Height = nh; d.MipLevels = 1; d.ArraySize = 1; d.Format = uav_format(fmt); d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    hr = ID3D11Device_CreateTexture2D(dev, &d, NULL, &g_dl.out);
    if (SUCCEEDED(hr) && g_dl.out) { g_dl.out_fmt = fmt; return 1; }
    LOG(log_s("dlss: output texture (format "); log_u(d.Format); log_s(") failed: hr "); log_x((ULONG_PTR)(DWORD)hr));
    g_dl.out = NULL; dl_release_feature(); dl_stop("no memory for the output texture"); return 0;
}
static int ensure_feature(ID3D11Device *dev, ID3D11DeviceContext *ctx, UINT rw, UINT rh, UINT nw, UINT nh, DXGI_FORMAT fmt)
{
    D3D11_TEXTURE2D_DESC d; D3D11_SUBRESOURCE_DATA init; void *zero; NGX_Result r; float ratio; HRESULT hr;
    static const char *qname[] = { "Performance", "Balanced", "Quality", "UltraPerformance", "UltraQuality", "DLAA" };
    if (!g_dl_stale && g_dl.feature && g_dl.dev == dev && g_dl.rw == rw && g_dl.rh == rh && g_dl.nw == nw && g_dl.nh == nh) {
        static int said;
        if (g_dl.out_fmt == fmt) return 1;
        /* only the format is another one: HDR went on or off, or a loading screen between two HDR pictures. DLSS itself stays */
        hold_input((ID3D11Resource *)g_dl.out); REL(g_dl.shp); REL(g_dl.shprtv); REL(g_dl.outsrv); REL(g_dl.out); g_dl.reset = 1;
        if (said < 8) { said++; LOG(log_s("dlss: the picture is now format "); log_u(fmt); log_s(fmt == DXGI_FORMAT_R16G16B16A16_FLOAT ? " (HDR)" : "")); }
        return out_make(dev, nw, nh, fmt);
    }
    if (g_dl.dev == dev) dl_retire(dev, ctx);
    else { dl_release_feature(); hold_age(1); g_dl_stale = 0; }   /* another device: the old one is not drawing any more */
    if (g_ngx.dev != dev || !g_ngx.inited) {
        WCHAR desc[64]; UINT vendor = device_vendor(dev, desc, 64);
        LOG(log_s("dlss: renderer device "); log_x((ULONG_PTR)dev); log_s(" vendor "); log_x(vendor); log_s(" \""); log_w(desc); log_s("\""));
        if (vendor != 0x10de && !core_any_gpu()) { dl_stop("not an NVIDIA card and no OptiScaler"); return 0; }
        ngx_init(dev);
    }
    if (!g_ngx.available) { dl_stop(ngx_why()); return 0; }
    if (!g_dl.params && (g_ngx.AllocateParameters(&g_dl.params) != NGX_OK || !g_dl.params)) { dl_stop("NGX gave no parameter block"); return 0; }
    ratio = (float)nw / (float)rw;
    g_dl.quality = ratio >= 2.9f ? 3 : ratio >= 1.9f ? 0 : ratio >= 1.6f ? 1 : ratio >= 1.2f ? 2 : 5;
    if (g_cfg.mode >= 0 && g_cfg.mode <= MODE_LAST) g_dl.quality = mode_quality(g_cfg.mode);
    if (g_dl.quality != 4) ngx_log_optimal(nw, nh, g_dl.quality, qname[g_dl.quality], NULL, NULL);
    preset_apply(g_dl.params);
    p_set_u(g_dl.params, "Width", rw); p_set_u(g_dl.params, "Height", rh);
    p_set_u(g_dl.params, "OutWidth", nw); p_set_u(g_dl.params, "OutHeight", nh);
    /* 0.7.4: UltraQuality (mode 4, 0.83) is created as PerfQuality Quality: DLSS 310 refuses value 4 (0xbad00010, tested 2026-11-08);
     * the DLL takes any render size, the value only picks the model/preset hint (Quality's K / E) */
    p_set_i(g_dl.params, "PerfQualityValue", g_dl.quality == 4 ? 2 : g_dl.quality);
    p_set_i(g_dl.params, "DLSS.Feature.Create.Flags", DLSS_FLAGS);
    p_set_u(g_dl.params, "DLSS.Enable.Output.Subrects", 0);
    dev_check(dev, "before CreateFeature");
    oq_enter();
    r = g_ngx.CreateFeature(ctx, NGX_FEATURE_SUPERSAMPLING, g_dl.params, &g_dl.feature);
    oq_leave();
    LOGC(log_s("dlss: CreateFeature "); log_u(rw); log_s("x"); log_u(rh); log_s(" -> "); log_u(nw); log_s("x"); log_u(nh); log_s(" "); log_s(g_dl.quality == 4 ? "UltraQuality (as Quality)" : qname[g_dl.quality]);
        log_s(", flags "); log_x(DLSS_FLAGS); log_s(": result "); log_x(r));
    if (r != NGX_OK) { HRESULT rr = ID3D11Device_GetDeviceRemovedReason(dev); if (rr != S_OK) LOG(log_s("dlss: the graphics device is lost, reason "); log_x((ULONG_PTR)(DWORD)rr)); }
    if (r != NGX_OK || !g_dl.feature) { g_dl.feature = NULL; dl_stop("DLSS could not be created (CreateFeature, result above)"); return 0; }
    if (!out_make(dev, nw, nh, fmt)) return 0;
    zero = VirtualAlloc(NULL, (SIZE_T)rw * rh * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);   /* zero-filled */
    memset(&d, 0, sizeof d);
    d.Width = rw; d.Height = rh; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_R16G16_FLOAT; d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    init.pSysMem = zero; init.SysMemPitch = rw * 4; init.SysMemSlicePitch = 0;
    hr = ID3D11Device_CreateTexture2D(dev, &d, zero ? &init : NULL, &g_dl.mv);
    if (zero) VirtualFree(zero, 0, MEM_RELEASE);
    if (FAILED(hr) || !g_dl.mv) { LOG(log_s("dlss: motion-vector texture failed: hr "); log_x((ULONG_PTR)(DWORD)hr); ); g_dl.mv = NULL; dl_release_feature(); dl_stop("no memory for the motion-vector texture"); return 0; }
    g_dl.dev = dev; g_dl.rw = rw; g_dl.rh = rh; g_dl.nw = nw; g_dl.nh = nh;
    g_dl.phases = (int)(8.0f * ((float)nw / (float)rw) * ((float)nh / (float)rh));
    if (g_dl.phases < 8) g_dl.phases = 8;
    if (g_dl.phases > 64) g_dl.phases = 64;
    g_dl.phase = 0; g_dl.reset = 1; g_dl.pjx = g_dl.pjy = 0;   /* jx, jy stay: this frame was drawn with them */
    LOG(log_s("dlss: ready, output format "); log_u(fmt); log_s(" (ours "); log_u(uav_format(fmt)); log_s("), "); log_i(g_dl.phases); log_s(" jitter phases"));
    return 1;
}
