/* ---- Screen effects after the upscaler (BUG-27). The game draws its effects for the whole screen (drunk: sharpening, blur, trails; hit on the head: trails;
 * water on the screen, frost, poison, witch ...) on the small picture, after its own anti-aliasing and before the upscale. An upscaler expects the bare scene
 * there: sharpening exaggerates the jitter of every edge, trails and water on the screen do not move with the scene, and all of it is then kept and moved along by
 * its history: smeared copies behind everything that moves (reported with DLAA when drunk). So the upscaler gets the scene without them, and the game's own
 * draws are repeated on its finished, full-size picture.
 * How: Render of these effects goes through late_render. While it runs, a draw into the scene is not carried out but kept with everything that belongs to it
 * (late_draw). Draws into other targets (a small blurred copy of the scene) run as always and are kept too. late_pass repeats them all in their order: the
 * texture with the copy of the scene is exchanged for the full-size picture, the other targets for our own, larger by the same factor (sharpening = the picture
 * minus its blurred copy: both have to be the same picture). What the game may write to again before that is copied. The trails read the picture of the frame before:
 * that is one of our own, half as wide and high as the output (the game's is half its screen, that makes the trails soft).
 * Only while the upscaler gives a picture in every frame (run). An effect whose draw is not understood stays where the game draws it (bad). */
#define LATE_MAX 24
#define LATE_M 12
#define LATE_SRV 16
static const char *const g_late_name[] = { "FilterSharpening", "FilterBlurring", "UberGamePostProcess", "ImageGhosting", "WaterDroplets", "WaterFlow", "ScreenBlood", "ScreenFrost", "FilterKillCamera", "AlienInterference" };   /* in the order the game draws them */
#define LATE_N ((int)(sizeof g_late_name / sizeof g_late_name[0]))
#define LATE_GHOST 3
typedef struct {
    CtxState st; UINT n, w, h; int fx, part, to; signed char own[LATE_SRV]; unsigned int pic, old;   /* pic: slots with the picture; old: slots with the picture of the frame before; part: blends, so the picture has to be below it;
                                                                         to, own: the target and what the slots read, as numbers of our own targets (g_late.m), -1 = the scene, something else */
    ID3D11Buffer *cb[2][NCB], *vb[16];                                /* our copies, kept from frame to frame */
    struct { ID3D11Texture2D *t; ID3D11ShaderResourceView *v; D3D11_TEXTURE2D_DESC d; D3D11_SHADER_RESOURCE_VIEW_DESC vd; } tx[LATE_SRV];
} LateDraw;
static struct {
    volatile int on; volatile DWORD tid; int run, n, first, mfirst, last, hooked, failed, old_ok, ix[LATE_N]; unsigned int bad, said; void *copy, *cfirst; ID3D11DeviceContext *c; void *scene; D3D11_TEXTURE2D_DESC sd;   /* c, scene: only compared or asked while the upscaler runs; copy: the texture with the copy of the scene in this frame, only compared; tid: the thread that is inside an effect, always written before on; first, mfirst, cfirst: n, mn and copy when it began */
    LateDraw *d[LATE_MAX]; ID3D11Texture2D *t[3 + LATE_M]; ID3D11RenderTargetView *rt[3 + LATE_M]; ID3D11ShaderResourceView *sr[3 + LATE_M];   /* 0, 1: the picture, by turns; 2: the frame before at half the size, for the trails; 3...: the other targets */
    struct { void *res; int fx; D3D11_TEXTURE2D_DESC d; } m[LATE_M]; int mn; D3D11_TEXTURE2D_DESC md[LATE_M];                                                   /* the game's other targets of this frame; res: only compared */
    ID3D11Device *dev; ID3D11PixelShader *ps; ID3D11SamplerState *lin;                                                         /* makes that half-size picture */
} g_late;
static void late_drop(void) { int i; for (i = 0; i < g_late.n; i++) ctx_release(&g_late.d[i]->st); g_late.n = g_late.mn = 0; g_late.copy = NULL; }
/* start of a frame, and after the game's stretch: effects that are still here were kept in a frame the upscaler skipped; the game draws them itself until it comes again */
static void late_frame(void) { g_late.copy = NULL; if (g_late.n || g_late.mn) { late_drop(); g_late.run = 0; } }
static void late_again(void) { g_late.failed = 0; }   /* another mode or size: what did not fit into the video memory may fit now */
static void late_free(void)
{
    int i, k;
    late_drop(); g_late.run = g_late.old_ok = 0; g_late.scene = NULL; g_late.c = NULL;
    for (i = 0; i < 3 + LATE_M; i++) { REL(g_late.t[i]); REL(g_late.rt[i]); REL(g_late.sr[i]); }
    REL(g_late.ps); REL(g_late.lin); g_late.dev = NULL;
    for (i = 0; i < LATE_MAX; i++) if (g_late.d[i]) {
        LateDraw *r = g_late.d[i];
        for (k = 0; k < NCB; k++) { REL(r->cb[0][k]); REL(r->cb[1][k]); }
        for (k = 0; k < 16; k++) REL(r->vb[k]);
        for (k = 0; k < LATE_SRV; k++) { REL(r->tx[k].t); REL(r->tx[k].v); }
        HeapFree(GetProcessHeap(), 0, r); g_late.d[i] = NULL;
    }
}
static int fmt_srgb(DXGI_FORMAT f) { return f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB; }
/* a buffer of ours with at least n bytes for a copy; exact = constant buffers are copied as a whole and need the same size */
static ID3D11Buffer *late_buf(ID3D11Device *dev, ID3D11Buffer **own, UINT n, UINT bind, int exact)
{
    D3D11_BUFFER_DESC d;
    if (*own) { ID3D11Buffer_GetDesc(*own, &d); if (exact ? d.ByteWidth != n : d.ByteWidth < n) REL(*own); }
    if (!*own) { memset(&d, 0, sizeof d); d.ByteWidth = n; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = bind; if (FAILED(ID3D11Device_CreateBuffer(dev, &d, NULL, own))) *own = NULL; }
    return *own;
}
static int late_cbs(ID3D11Device *dev, ID3D11DeviceContext *c, ID3D11Buffer **bound, ID3D11Buffer **own)
{
    D3D11_BUFFER_DESC d; int i;
    for (i = 0; i < NCB; i++) if (bound[i]) {
        ID3D11Buffer_GetDesc(bound[i], &d);
        if (d.Usage == D3D11_USAGE_IMMUTABLE) continue;
        if (!late_buf(dev, &own[i], d.ByteWidth, D3D11_BIND_CONSTANT_BUFFER, 1)) return 0;
        ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)own[i], (ID3D11Resource *)bound[i]);
        REL(bound[i]); bound[i] = own[i]; ID3D11Buffer_AddRef(bound[i]);
    }
    return 1;
}
/* the vertices of this draw only: the game's buffer is a ring that is written on */
static int late_vbs(ID3D11Device *dev, ID3D11DeviceContext *c, LateDraw *r, UINT n, UINT start)
{
    D3D11_BUFFER_DESC d; D3D11_BOX b; int i; CtxState *s = &r->st;
    for (i = 0; i < 16; i++) if (s->vb[i]) {
        ID3D11Buffer_GetDesc(s->vb[i], &d); s->vb_off[i] += start * s->vb_stride[i];
        if (d.Usage != D3D11_USAGE_DYNAMIC) continue;
        memset(&b, 0, sizeof b); b.left = s->vb_off[i]; b.right = b.left + (s->vb_stride[i] ? n * s->vb_stride[i] : 64); b.bottom = b.back = 1; if (b.right > d.ByteWidth) b.right = d.ByteWidth;
        if (b.left >= b.right) { REL(s->vb[i]); continue; }   /* left over from another draw */
        if (!late_buf(dev, &r->vb[i], b.right - b.left, D3D11_BIND_VERTEX_BUFFER, 0)) return 0;
        ID3D11DeviceContext_CopySubresourceRegion(c, (ID3D11Resource *)r->vb[i], 0, 0, 0, 0, (ID3D11Resource *)s->vb[i], 0, &b);
        REL(s->vb[i]); s->vb[i] = r->vb[i]; ID3D11Buffer_AddRef(s->vb[i]); s->vb_off[i] = 0;
    }
    return 1;
}
/* the textures: which are the picture, which may be written again before we draw. sd = the scene. A reason when the draw cannot be repeated */
static const char *late_srvs(ID3D11Device *dev, ID3D11DeviceContext *c, LateDraw *r, const D3D11_TEXTURE2D_DESC *sd)
{
    int i, k; D3D11_TEXTURE2D_DESC d; D3D11_SHADER_RESOURCE_VIEW_DESC vd; ID3D11ShaderResourceView **v = r->st.ps_st.srv;
    for (i = 0; i < LATE_SRV; i++) {
        ID3D11Resource *res = NULL; r->own[i] = -1;
        if (!v[i] || !view_desc((ID3D11View *)v[i], &d, &res)) { REL(res); continue; }
        memset(&vd, 0, sizeof vd); ID3D11ShaderResourceView_GetDesc(v[i], &vd);
        for (k = 0; k < g_late.mn; k++) if (g_late.m[k].res == (void *)res && g_late.m[k].fx == r->fx && k != r->to) break;
        if (k < g_late.mn) { REL(res); REL(v[i]); if (fmt_srgb(vd.Format)) return "sRGB input"; r->own[i] = (signed char)k; continue; }
        if (r->fx == LATE_GHOST ? i == 0 : d.Width == sd->Width && d.Height == sd->Height && uav_format(d.Format) == uav_format(sd->Format)) {
            void *id = res; REL(res); REL(v[i]);
            if (fmt_srgb(vd.Format)) return "sRGB input";
            if (r->fx != LATE_GHOST) { if (g_late.copy && g_late.copy != id) return "two textures as large as the scene"; g_late.copy = id; }   /* size and format alone do not tell a mask from the scene: then the game draws it */
            if (r->fx == LATE_GHOST) r->old |= 1u << i; else r->pic |= 1u << i;
            continue;
        }
        if ((d.BindFlags & D3D11_BIND_RENDER_TARGET) && d.Usage == D3D11_USAGE_DEFAULT && d.Width * 2 <= sd->Width + 2 && d.Height * 2 <= sd->Height + 2) {   /* a small copy of the scene, blurred */
            if (r->tx[i].t && (!same((const BYTE *)&r->tx[i].d, (const BYTE *)&d, sizeof d) || !same((const BYTE *)&r->tx[i].vd, (const BYTE *)&vd, sizeof vd))) { REL(r->tx[i].t); REL(r->tx[i].v); }
            if (!r->tx[i].t) {
                D3D11_TEXTURE2D_DESC od = d; od.BindFlags = D3D11_BIND_SHADER_RESOURCE | (d.BindFlags & D3D11_BIND_RENDER_TARGET); od.CPUAccessFlags = 0; od.MiscFlags = d.MiscFlags & D3D11_RESOURCE_MISC_TEXTURECUBE;
                r->tx[i].d = d; r->tx[i].vd = vd;
                if (FAILED(ID3D11Device_CreateTexture2D(dev, &od, NULL, &r->tx[i].t))) r->tx[i].t = NULL;
                else if (FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)r->tx[i].t, &vd, &r->tx[i].v))) { r->tx[i].v = NULL; REL(r->tx[i].t); }
            }
            if (!r->tx[i].t) { REL(res); return "copy of a texture failed"; }
            ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)r->tx[i].t, res);
            REL(v[i]); v[i] = r->tx[i].v; ID3D11ShaderResourceView_AddRef(v[i]);
        }
        REL(res);
    }
    if (r->to >= 0) return NULL;
    for (k = i = 0; i < LATE_SRV; i++) if (r->own[i] >= 0) k = 1;
    return r->fx == LATE_GHOST ? (r->old ? NULL : "no picture of the frame before") : r->pic || r->part || k ? NULL : "covers the picture without reading it";
}
#if DBG
static void late_trace(ID3D11DeviceContext *c, ID3D11Resource *to, int indexed, UINT n, int fx)   /* the first draws of every effect */
{
    static unsigned char seen[LATE_N]; D3D11_TEXTURE2D_DESC d; ID3D11ShaderResourceView *v[6] = { 0 }; int i;
    if (seen[fx] >= 4) return;
    seen[fx]++; memset(&d, 0, sizeof d); if (to) tex_desc(to, &d);
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 6, v);
    LOG(log_s("late: "); log_s(g_late_name[fx]); log_s(indexed ? " DrawIndexed " : " Draw "); log_u(n); log_s(" into "); log_u(d.Width); log_s("x"); log_u(d.Height); log_s(" fmt "); log_u(d.Format); log_s((void *)to == g_late.scene ? " = scene, reads" : ", reads");
        for (i = 0; i < 6; i++) if (v[i]) { memset(&d, 0, sizeof d); view_desc((ID3D11View *)v[i], &d, NULL); log_s(" "); log_i(i); log_s(":"); log_u(d.Width); log_s("x"); log_u(d.Height); log_s("/"); log_u(d.Format); log_s("/"); log_x(d.BindFlags); { ID3D11Resource *q = NULL; ID3D11ShaderResourceView_GetResource(v[i], &q); log_s("@"); log_x((ULONG_PTR)q); REL(q); } });
    for (i = 0; i < 6; i++) REL(v[i]);
}
#endif
static int late_here(void) { return g_late.on && g_late.tid == GetCurrentThreadId(); }   /* another thread that draws meanwhile is not the effect */
/* a draw while one of the effects runs. 1 = kept for later, the game must not draw it */
static int late_draw(ID3D11DeviceContext *c, int indexed, UINT n, UINT start)
{
    ID3D11RenderTargetView *rt = NULL; ID3D11Resource *to = NULL; ID3D11Device *dev = NULL; D3D11_TEXTURE2D_DESC sd; D3D11_RENDER_TARGET_VIEW_DESC vd; D3D11_BLEND_DESC bd; LateDraw *r = NULL; const char *why = NULL; int i, fx = g_late.on - 1, here, m = -1;
    ID3D11DeviceContext_OMGetRenderTargets(c, 1, &rt, NULL); if (rt) ID3D11RenderTargetView_GetResource(rt, &to);
#if DBG
    late_trace(c, to, indexed, n, fx);
#endif
    here = to && (void *)to == g_late.scene;
    if (!to || !tex_desc(to, &sd) || (!here && fx == LATE_GHOST)) { REL(to); REL(rt); return 0; }   /* the trails: the game's own picture for the next frame */
    g_late.on = 0;                                          /* nothing below comes by here again */
    if (!here) {
        for (m = 0; m < g_late.mn; m++) if (g_late.m[m].res == (void *)to && g_late.m[m].fx == fx) break;
        if (m == LATE_M) why = "too many targets"; else if (m == g_late.mn) { g_late.m[m].res = to; g_late.m[m].fx = fx; g_late.m[m].d = sd; g_late.mn++; }
        sd = g_late.sd;                                     /* the scene of the last frame; the pointer itself may be old */
    }
    REL(to);
    ID3D11RenderTargetView_GetDesc(rt, &vd); REL(rt); ID3D11DeviceContext_GetDevice(c, &dev);
    if (why) { }
    else if (indexed || n > 256) why = "not a plain draw";
    else if (fmt_srgb(vd.Format)) why = "sRGB target";
    else if (g_late.n >= LATE_MAX) why = "too many draws";
    else if (!g_late.d[g_late.n] && !(g_late.d[g_late.n] = (LateDraw *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(LateDraw)))) why = "no memory";
    if (!why) {
        r = g_late.d[g_late.n]; r->fx = fx; r->n = n; r->w = sd.Width; r->h = sd.Height; r->pic = r->old = 0; r->part = 0; r->to = m;
        ctx_save(c, &r->st);
        if (r->st.bs) { ID3D11BlendState_GetDesc(r->st.bs, &bd); r->part = bd.RenderTarget[0].BlendEnable || bd.RenderTarget[0].RenderTargetWriteMask != 15; }
        kcd_om_release(&r->st.om);          /* with DLAA this is the back buffer: a view that is still held would stop a change of the resolution */
        for (i = 0; i < 8; i++) REL(r->st.cs_uav[i]);
        why = late_srvs(dev, c, r, &sd);
        if (!why && (!late_cbs(dev, c, r->st.vs_st.cb, r->cb[0]) || !late_cbs(dev, c, r->st.ps_st.cb, r->cb[1]) || !late_vbs(dev, c, r, n, start))) why = "copy of a buffer failed";
        if (why) ctx_release(&r->st);
    }
    REL(dev); g_late.on = why ? 0 : fx + 1;
    if (why) {   /* the game draws the rest of it: what was kept of it would come out after that, in the wrong order, so it goes (one frame, once) */
        while (g_late.n > g_late.first) ctx_release(&g_late.d[--g_late.n]->st);
        g_late.mn = g_late.mfirst; g_late.copy = g_late.cfirst; g_late.bad |= 1u << fx; LOG(log_s("screen effects: "); log_s(g_late_name[fx]); log_s(" stays before the upscaler: "); log_s(why)); return 0; }
    g_late.n++; g_late.last = fx;
    return here;
}
static void late_render(void *fx)   /* in place of the effect's Render */
{
    int k, i;
    for (k = 0; k < LATE_N; k++) if (g_late.ix[k] >= 0 && g_fx[g_late.ix[k]].fx == fx) break;
    if (k == LATE_N) return;                                /* cannot be: only these got our table */
    i = g_late.ix[k];
    if (!g_bf_on && g_late.n && k <= g_late.last) { late_drop(); g_late.run = 0; }   /* no hook at the start of a frame: an effect that comes again is a new frame, and the upscaler did not run in the last one */
    g_late.on = 0; g_late.tid = GetCurrentThreadId(); g_late.first = g_late.n; g_late.mfirst = g_late.mn; g_late.cfirst = g_late.copy;
    g_late.on = g_late.run && !(g_late.bad & 1u << k) ? k + 1 : 0;
    if (g_late.on && g_late.c && !g_up_in) { g_up_in = 1; hook_ctx(g_late.c); g_up_in = 0; }   /* the runtime may have taken Draw back since the start of the frame */
    ((PFN_FxRender)g_fx[i].orig_vt[6])(fx); g_late.on = 0;
}
static void late_hook(void)
{
    int i, k, m = 0; void **vt;
    if (g_late.hooked || !fx_scan()) return;
    g_late.hooked = 1;
    for (k = 0; k < LATE_N; k++) {
        g_late.ix[k] = -1;
        for (i = 0; i < g_fx_n; i++) if (g_fx[i].fx && !g_fx[i].orig_vt && streq(g_fx[i].name, g_late_name[k])) {
            vt = *(void ***)g_fx[i].fx;
            if (!readable((BYTE *)vt, FX_VT_SLOTS * 8)) break;
            memcpy(g_fx[i].vt_copy, vt, sizeof g_fx[i].vt_copy); g_fx[i].vt_copy[6] = (void *)late_render; g_fx[i].orig_vt = vt; g_late.ix[k] = i; m++;
            *(void ***)g_fx[i].fx = g_fx[i].vt_copy; break;
        }
    }
    LOG(log_s("screen effects: "); log_i(m); log_s(" of "); log_i(LATE_N); log_s(" are drawn after the upscaler"));
}
static int late_tex(ID3D11Device *dev, int i, const D3D11_TEXTURE2D_DESC *d)
{
    D3D11_TEXTURE2D_DESC od;
    if (g_late.t[i]) { ID3D11Texture2D_GetDesc(g_late.t[i], &od); if (od.Width == d->Width && od.Height == d->Height && od.Format == d->Format) return 1; REL(g_late.t[i]); REL(g_late.rt[i]); REL(g_late.sr[i]); if (i == 2) g_late.old_ok = 0; }
    od = *d; od.MipLevels = od.ArraySize = 1; od.Usage = D3D11_USAGE_DEFAULT; od.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; od.MiscFlags = 0; od.CPUAccessFlags = 0;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &od, NULL, &g_late.t[i])) && SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_late.t[i], NULL, &g_late.rt[i])) &&
        SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_late.t[i], NULL, &g_late.sr[i]))) return 1;
    return 0;
}
static int late_targets(ID3D11Device *dev, const D3D11_TEXTURE2D_DESC *d)   /* our own for the game's other targets: as large beside the output as its own beside the scene */
{
    int i; UINT w = g_late.d[0]->w, h = g_late.d[0]->h;
    for (i = 0; i < g_late.mn; i++) {
        D3D11_TEXTURE2D_DESC *q = &g_late.md[i];
        *q = g_late.m[i].d; q->Width = (q->Width * d->Width + w / 2) / w; q->Height = (q->Height * d->Height + h / 2) / h; q->Format = uav_format(q->Format); if (!q->Width) q->Width = 1; if (!q->Height) q->Height = 1;
        if (!late_tex(dev, 3 + i, q)) return 0;
    }
    return 1;
}
static int late_half_init(ID3D11Device *dev)
{
    static const char src[] = "Texture2D<float4> t : register(t0); SamplerState l : register(s0);\nfloat4 ps(float4 p : SV_Position) : SV_Target { float2 s; t.GetDimensions(s.x, s.y); return t.SampleLevel(l, p.xy * 2 / s, 0); }\n"; D3D11_SAMPLER_DESC sd;
    if (g_late.dev == dev && g_late.ps) return 1;
    REL(g_late.ps); REL(g_late.lin); g_late.dev = dev;
    memset(&sd, 0, sizeof sd); sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxAnisotropy = 1; sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    return sharp_init(dev) && SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sd, &g_late.lin)) && (g_late.ps = dof_compile(dev, src, sizeof src - 1)) != NULL;
}
static void late_half(ID3D11DeviceContext *c, ID3D11ShaderResourceView *from, UINT w, UINT h)   /* the finished picture -> the next frame's "frame before" */
{
    dof_state(c, 1, &g_late.rt[2], w, h, NULL, g_late.ps);
    ID3D11DeviceContext_PSSetSamplers(c, 0, 1, &g_late.lin); ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &from); ID3D11DeviceContext_Draw(c, 3, 0);
}
/* the picture to show: with this frame's effects on it. Called inside the saved-state window; scene = what the upscaler read, where the game draws the effects */
static ID3D11Resource *late_pass(ID3D11Device *dev, ID3D11DeviceContext *c, ID3D11Resource *shown, ID3D11Resource *scene)
{
    static ID3D11ShaderResourceView *const none[LATE_SRV]; ID3D11RenderTargetView *nort = NULL; D3D11_TEXTURE2D_DESC d, hd; int i, cur = 0, ghost = 0; UINT k;
    g_late.run = g_cfg.latefx && g_cfg.mode != MODE_NATIVE && !g_late.failed; g_late.c = c; g_late.scene = scene && tex_desc(scene, &g_late.sd) ? scene : NULL;
    if (g_late.run) late_hook();
    if (!g_late.n) { g_late.old_ok = 0; g_late.copy = NULL; return shown; }
    for (i = 0; i < g_late.n; i++) if (g_late.d[i]->old) ghost = 1;
    i = tex_desc(shown, &d); hd = d; hd.Width = (d.Width + 1) / 2; hd.Height = (d.Height + 1) / 2;
    if (!i || !late_tex(dev, 0, &d) || !late_tex(dev, 1, &d) || (ghost && (!late_half_init(dev) || !late_tex(dev, 2, &hd))) || !late_targets(dev, &d)) { late_free(); g_late.failed = 1; LOG(log_s("screen effects: texture failed, they stay before the upscaler")); return shown; }
    if (!ghost) g_late.old_ok = 0;
    ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)g_late.t[0], shown);
    for (i = 0; i < g_late.n; i++) {
        LateDraw *r = g_late.d[i]; CtxState *s = &r->st; float sx = (float)d.Width / (float)r->w, sy = (float)d.Height / (float)r->h; int to = r->to >= 0 ? 3 + r->to : cur;
        if (r->old && !g_late.old_ok) ctx_release(s);       /* the trails begin: there is no frame before */
        else {
            if (r->to >= 0) { sx = (float)g_late.md[r->to].Width / (float)g_late.m[r->to].d.Width; sy = (float)g_late.md[r->to].Height / (float)g_late.m[r->to].d.Height; }
            else if (r->pic) { to = 1 - cur; ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)g_late.t[to], (ID3D11Resource *)g_late.t[cur]); }   /* always: the draw may leave pixels out */
            for (k = 0; k < LATE_SRV; k++) {
                if (r->pic & 1u << k) { s->ps_st.srv[k] = g_late.sr[cur]; ID3D11ShaderResourceView_AddRef(g_late.sr[cur]); }
                if (r->own[k] >= 0) { s->ps_st.srv[k] = g_late.sr[3 + r->own[k]]; ID3D11ShaderResourceView_AddRef(g_late.sr[3 + r->own[k]]); }
                if (r->old & 1u << k) { s->ps_st.srv[k] = g_late.sr[2]; ID3D11ShaderResourceView_AddRef(g_late.sr[2]); }
            }
            s->om.rtv[0] = g_late.rt[to]; ID3D11RenderTargetView_AddRef(g_late.rt[to]);
            for (k = 0; k < s->nvp; k++) { s->vp[k].TopLeftX *= sx; s->vp[k].Width *= sx; s->vp[k].TopLeftY *= sy; s->vp[k].Height *= sy; }
            for (k = 0; k < s->nsc; k++) { s->sc[k].left = (LONG)((float)s->sc[k].left * sx); s->sc[k].right = (LONG)((float)s->sc[k].right * sx + 0.999f); s->sc[k].top = (LONG)((float)s->sc[k].top * sy); s->sc[k].bottom = (LONG)((float)s->sc[k].bottom * sy + 0.999f); }
            ctx_restore(c, s); ID3D11DeviceContext_Draw(c, r->n, 0); if (r->to < 0) cur = to;
        }
        if (r->old) { ID3D11DeviceContext_OMSetRenderTargets(c, 1, &nort, NULL); ID3D11DeviceContext_PSSetShaderResources(c, 0, LATE_SRV, none); late_half(c, g_late.sr[cur], hd.Width, hd.Height); g_late.old_ok = 1; }
        if (!(g_late.said & 1u << r->fx)) { g_late.said |= 1u << r->fx; LOG(log_s("screen effects: "); log_s(g_late_name[r->fx]); log_s(" drawn after the upscaler, "); log_u(r->w); log_s("x"); log_u(r->h); log_s(" -> "); log_u(d.Width); log_s("x"); log_u(d.Height)); }
    }
    g_late.n = g_late.mn = 0; g_late.copy = NULL;
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &nort, NULL); ID3D11DeviceContext_PSSetShaderResources(c, 0, LATE_SRV, none);
    return (ID3D11Resource *)g_late.t[cur];
}
