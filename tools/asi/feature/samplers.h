/* Part of kcd_dlss.c: texture sharpness: biased twins of the game's samplers. */
/* ---- sampler cache: one biased twin per game sampler, re-made when the bias changes. Draws into a native-sized render
 * target (everything after the upscale: UI, final composite) keep the original samplers (vendors: do not bias UI/post
 * samplers). The game's own state cache compares its own pointers, so the swap is invisible to it; our state restore
 * re-binds what it read back (already biased twins), which the lookup passes through unchanged. */
#define SC_MAX 512
static struct { ID3D11SamplerState *orig, *biased; float bias; } g_sc[SC_MAX];
static int g_sc_n; static CRITICAL_SECTION g_sc_cs; static int g_sc_cs_init;
static int g_post_up;            /* DLAA: 1 from the upscale to the next frame start (everything is native-sized there, so the size says nothing) */
static unsigned int g_sc_subst;  /* biased bind calls (diagnostic) */
typedef void (STDMETHODCALLTYPE *PFN_SetSamplers)(ID3D11DeviceContext *, UINT, UINT, ID3D11SamplerState *const *);
typedef void (STDMETHODCALLTYPE *PFN_OMSetRT)(ID3D11DeviceContext *, UINT, ID3D11RenderTargetView *const *, ID3D11DepthStencilView *);
typedef void (STDMETHODCALLTYPE *PFN_OMSetRTUAV)(ID3D11DeviceContext *, UINT, ID3D11RenderTargetView *const *, ID3D11DepthStencilView *, UINT, UINT, ID3D11UnorderedAccessView *const *, const UINT *);
/* 0.6.6: NVIDIA's driver gives every immediate context its own (heap) vtable, so the originals are kept per vtable: hooking device #1's
 * context did nothing for the renderer's context (fresh-install test run058). */
#define CTXH_MAX 12
static struct { void **vt; PFN_SetSamplers ss[6]; PFN_OMSetRT omrt; PFN_OMSetRTUAV omrtuav; void (STDMETHODCALLTYPE *omds)(ID3D11DeviceContext *, ID3D11DepthStencilState *, UINT);
                void (STDMETHODCALLTYPE *draw)(ID3D11DeviceContext *, UINT, UINT); void (STDMETHODCALLTYPE *drawi)(ID3D11DeviceContext *, UINT, UINT, INT); } g_ctxh[CTXH_MAX]; static int g_ctxh_n;
static void **g_vt_over, **g_vt_under; static ID3D11DeviceContext *g_reach;   /* see hook_ctx */
static struct { ID3D11DeviceContext *volatile c; void **volatile vt; } g_seen[CTXH_MAX]; static volatile LONG g_seen_n;   /* the game makes several devices: which table each context had */
static int ctxh_slot(void **vt) { int i; for (i = 0; i < g_ctxh_n; i++) if (g_ctxh[i].vt == vt) return i; return -1; }
/* which table's own functions this context needs. Another plugin (KCDHDR) may have put a table of its own on it that we have not looked at yet: then it is the one the context had before.
 * Next to ENB the first table of all was taken instead, the runtime's, and its functions crashed on ENB's object. */
static int ctxh_find(ID3D11DeviceContext *c)
{
    void **vt = *(void ***)c; int i, k; if (vt == g_vt_over) vt = g_vt_under;
    if ((i = ctxh_slot(vt)) >= 0) return i;
    for (k = 0; k < g_seen_n; k++) if (g_seen[k].c == c && (i = ctxh_slot(g_seen[k].vt)) >= 0) return i;
    return 0;
}

static ID3D11SamplerState *sc_get(ID3D11DeviceContext *ctx, ID3D11SamplerState *s, float bias)
{
    int i; D3D11_SAMPLER_DESC d; ID3D11Device *dev = NULL; ID3D11SamplerState *b = NULL; HRESULT hr;
    for (i = 0; i < g_sc_n; i++) {
        if (g_sc[i].biased == s || g_sc[i].orig == s) break;
    }
    if (i < g_sc_n) s = g_sc[i].orig;   /* a twin counts as its original: it may carry an old bias */
    if (i < g_sc_n && g_sc[i].biased && g_sc[i].bias == bias) return g_sc[i].biased;
    ID3D11SamplerState_GetDesc(s, &d);
    d.MipLODBias += bias;
    if (d.MipLODBias < -16.0f) d.MipLODBias = -16.0f;
    if (d.MipLODBias > 15.99f) d.MipLODBias = 15.99f;
    ID3D11DeviceContext_GetDevice(ctx, &dev);
    if (!dev) return s;
    hr = ID3D11Device_CreateSamplerState(dev, &d, &b);   /* the device of this context: with ReShade there is a real one and a proxy (BUG-2) */
    REL(dev);
    if (FAILED(hr) || !b) return s;
    if (i < g_sc_n) { REL(g_sc[i].biased); g_sc[i].biased = b; g_sc[i].bias = bias; return b; }
    if (g_sc_n >= SC_MAX) { REL(b); return s; }
    IUnknown_AddRef((IUnknown *)s);   /* keep the original alive so its pointer is never reused for another sampler */
    g_sc[g_sc_n].orig = s; g_sc[g_sc_n].biased = b; g_sc[g_sc_n].bias = bias; g_sc_n++;
    return b;
}
/* 1.2.0: only the pixel stage, and only while the scene itself is drawn: a depth buffer is bound and the target has the render size.
 * Until 1.1.0 every stage and every target but the native-sized ones: passes that pick a mip level on purpose (light cones, mip chains,
 * compute) read one or two levels too sharp, because the bias also counts when the shader names the level itself. */
static ID3D11SamplerState *sc_pick(ID3D11DeviceContext *ctx, ID3D11SamplerState *s)   /* inside g_sc_cs */
{
    int i;
    if (!s) return NULL;
    if (g_sc_on && g_sc_bias != 0) return sc_get(ctx, s, g_sc_bias);
    for (i = 0; i < g_sc_n; i++) if (g_sc[i].biased == s) return g_sc[i].orig;
    return s;
}
static void sc_set(int stage, ID3D11DeviceContext *ctx, UINT start, UINT n, ID3D11SamplerState *const *pp)
{
    ID3D11SamplerState *sub[16]; UINT i; int h = ctxh_find(ctx);
    if (!n && g_reach == ctx) { g_reach = NULL; return; }
    if (g_sc_raw || !pp || n == 0 || n > 16 || (stage != 0 && !SC_WIDE)) { g_ctxh[h].ss[stage](ctx, start, n, pp); return; }
    EnterCriticalSection(&g_sc_cs);
    for (i = 0; i < n; i++) sub[i] = sc_pick(ctx, pp[i]);
    LeaveCriticalSection(&g_sc_cs);
    if (g_sc_on && g_sc_bias != 0) g_sc_subst++;
    g_ctxh[h].ss[stage](ctx, start, n, sub);
}
static void STDMETHODCALLTYPE my_PSSetSamplers(ID3D11DeviceContext *c, UINT s, UINT n, ID3D11SamplerState *const *p) { sc_set(0, c, s, n, p); }
static void STDMETHODCALLTYPE my_VSSetSamplers(ID3D11DeviceContext *c, UINT s, UINT n, ID3D11SamplerState *const *p) { sc_set(1, c, s, n, p); }
static void STDMETHODCALLTYPE my_GSSetSamplers(ID3D11DeviceContext *c, UINT s, UINT n, ID3D11SamplerState *const *p) { sc_set(2, c, s, n, p); }
static void STDMETHODCALLTYPE my_HSSetSamplers(ID3D11DeviceContext *c, UINT s, UINT n, ID3D11SamplerState *const *p) { sc_set(3, c, s, n, p); }
static void STDMETHODCALLTYPE my_DSSetSamplers(ID3D11DeviceContext *c, UINT s, UINT n, ID3D11SamplerState *const *p) { sc_set(4, c, s, n, p); }
static void STDMETHODCALLTYPE my_CSSetSamplers(ID3D11DeviceContext *c, UINT s, UINT n, ID3D11SamplerState *const *p) { sc_set(5, c, s, n, p); }
static void rt_track(ID3D11DeviceContext *c, ID3D11RenderTargetView *const *rtvs, UINT n, ID3D11DepthStencilView *ds)
{
    ID3D11Resource *res = NULL; D3D11_TEXTURE2D_DESC d; BYTE *r = g_wh_base ? WH(A_RENDERER) : NULL; int on = 0, wide = 1, color = rtvs && n && rtvs[0];
    if (g_sc_raw) return;
    if (r && (color || ds)) {
        if (color) ID3D11RenderTargetView_GetResource(rtvs[0], &res); else ID3D11DepthStencilView_GetResource(ds, &res);
        if (res && tex_desc(res, &d)) {
            on = ds && d.Width == *(UINT *)(r + R_RENDER_W) && d.Height == *(UINT *)(r + R_RENDER_H)
                 && !(d.Width == *(UINT *)(r + R_NATIVE_W) && d.Height == *(UINT *)(r + R_NATIVE_H) && !(g_cfg.mode == MODE_DLAA && g_bf_on && !g_post_up));   /* DLAA: the size is the same before and after the upscale */
            if (SC_WIDE) wide = !(color && d.Width == *(UINT *)(r + R_NATIVE_W) && d.Height == *(UINT *)(r + R_NATIVE_H) && !(g_cfg.mode == MODE_DLAA && g_bf_on && !g_post_up));
        }
        REL(res);
    }
    if (SC_WIDE) on = wide;
    if (on == g_sc_on) return;
    g_sc_on = on;
    if (g_sc_bias != 0 || g_sc_n) {   /* the game does not bind a sampler again that is bound already: exchange them here */
        ID3D11SamplerState *cur[16] = { 0 }; int i;
        ID3D11DeviceContext_PSGetSamplers(c, 0, 16, cur); sc_set(0, c, 0, 16, cur); for (i = 0; i < 16; i++) REL(cur[i]);
    }
}
