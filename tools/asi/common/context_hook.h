/* Part of kcd_dlss.c: the hooks in the function table of the D3D11 context. */
/* ENB gives the game a context of its own whose device is the real one (ReShade's has a device of its own). What the game binds there is ENB's, not the runtime's:
 * a shader of the real device on it, or state read from it and set on the real one, hangs the graphics card. So our functions only pass such a call on; it comes by
 * again on the real context, and everything of ours happens there. Returns the real context, or c itself. */
static void hook_ctx(ID3D11DeviceContext *ctx);
static void log_mod(ULONG_PTR a);
static struct { ID3D11DeviceContext *volatile c, *volatile real; void **volatile vt; } g_real_ctx[4];   /* g_real_ctx_n is emptied with every new device (create_device.h): a new context can have an old one's address */
/* one thread at a time puts hooks in (the same one may come in again): two at once could take our own function for the original */
static volatile LONG g_hook_owner; static int g_hook_depth;
static void hook_lock(void)
{
    LONG me = (LONG)GetCurrentThreadId();
    if (g_hook_owner != me) while (InterlockedCompareExchange(&g_hook_owner, me, 0)) Sleep(0);
    g_hook_depth++;
}
static void hook_unlock(void) { if (!--g_hook_depth) InterlockedExchange(&g_hook_owner, 0); }
static ID3D11DeviceContext *ctx_real(ID3D11DeviceContext *c)
{
    ID3D11Device *dev = NULL; ID3D11DeviceContext *k = NULL; LONG i, n = g_real_ctx_n; void **vt = *(void ***)c;
    if (g_mac) return c;
    for (i = 0; i < 4 && i < n; i++) if (g_real_ctx[i].c == c && g_real_ctx[i].vt == vt) { k = g_real_ctx[i].real; if (g_real_ctx[i].c == c && g_real_ctx[i].vt == vt) return k; k = NULL; }   /* read twice: another thread may be writing this one */
    if (ID3D11DeviceContext_GetType(c) != D3D11_DEVICE_CONTEXT_IMMEDIATE) return c;
    ID3D11DeviceContext_GetDevice(c, &dev); if (!dev) return c;
    ID3D11Device_GetImmediateContext(dev, &k); ID3D11Device_Release(dev); if (!k) return c;
    ID3D11DeviceContext_Release(k);   /* its device holds it */
    if (*(void ***)k == vt) k = c;    /* the same class: only another interface of it */
    hook_lock();
    n = g_real_ctx_n; i = n & 3; g_real_ctx[i].c = NULL; g_real_ctx[i].real = k; g_real_ctx[i].vt = vt; g_real_ctx[i].c = c; g_real_ctx_n = n < 4 ? n + 1 : 4 + ((n + 1) & 3);
    hook_unlock();
    if (k != c) {
        static int said; if (said++ < 3) LOG(log_s("context of another mod around the real one ("); log_mod((ULONG_PTR)vt[33]); log_s("): our work is done on the real one"));
        hook_ctx(k);
    }
    return k;
}
/* BUG-9: find the game's depth fill after the stretch by its state, run dm_fix once it has been drawn */
static void STDMETHODCALLTYPE my_OMSetDS(ID3D11DeviceContext *c, ID3D11DepthStencilState *ds, UINT ref)
{
    if (ctx_real(c) != c) { g_ctxh[ctxh_find(c)].omds(c, ds, ref); return; }
    if (g_df_state && ID3D11DeviceContext_GetType(c) != D3D11_DEVICE_CONTEXT_IMMEDIATE) { g_ctxh[ctxh_find(c)].omds(c, ds, ref); return; }
    if (g_df_state == 2) { g_df_state = 0; dm_fix(c); }
    g_ctxh[ctxh_find(c)].omds(c, ds, ref);
    if (g_df_state == 1 && ds) { D3D11_DEPTH_STENCIL_DESC fd; ID3D11DepthStencilState_GetDesc(ds, &fd);
        if (fd.DepthEnable && fd.DepthFunc == D3D11_COMPARISON_ALWAYS && fd.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ALL && !fd.StencilEnable) g_df_state = 2; }
}
#if DBG
/* viewtrace N: for N render target changes of the immediate context: number since the upscale, size and format of the target, and whether the camera in A_POST_VIEW is already another one */
static void vt_watch(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt)
{
    D3D11_TEXTURE2D_DESC d; ID3D11Resource *r = NULL; const float *V; int i, same;
    if (g_vtr <= 0 || ID3D11DeviceContext_GetType(c) != D3D11_DEVICE_CONTEXT_IMMEDIATE) return;
    g_vtr--; g_vtr_n++; memset(&d, 0, sizeof d); V = (const float *)WH(A_POST_VIEW);
    for (same = 1, i = 0; i < 16; i++) if (V[i] != g_prev_view[i]) same = 0;
    if (n && rt && rt[0]) { ID3D11RenderTargetView_GetResource(rt[0], &r); if (r) { D3D11_RESOURCE_DIMENSION rd; ID3D11Resource_GetType(r, &rd); if (rd == D3D11_RESOURCE_DIMENSION_TEXTURE2D) ID3D11Texture2D_GetDesc((ID3D11Texture2D *)r, &d); ID3D11Resource_Release(r); } }   /* r is only printed below */
    LOG(log_s("vt f "); log_u(g_dl.frames); log_s(" n "); log_i(g_vtr_n); log_s(" rts "); log_u(n); log_s(" "); log_u(d.Width); log_s("x"); log_u(d.Height); log_s(" fmt "); log_u(d.Format);
        log_s(same ? " view old" : " view NEW");
        { ID3D11ShaderResourceView *sr[3] = { 0 }; ID3D11Resource *q; log_s(" rt "); log_u((unsigned int)((UINT_PTR)r >> 4 & 0xffffff)); log_s(" drawn from");
          ID3D11DeviceContext_PSGetShaderResources(c, 0, 3, sr); for (i = 0; i < 3; i++) { q = NULL; if (sr[i]) { ID3D11ShaderResourceView_GetResource(sr[i], &q); REL(sr[i]); } log_s(" "); log_u((unsigned int)((UINT_PTR)q >> 4 & 0xffffff)); REL(q); } });
}
#endif
/* ReShade gives the game a context of its own that calls the real one. Both have our functions then, and every call comes by twice: ours, ReShade's, ours, the
 * runtime's. What follows the order of the game's steps (motion blur, screen effects) may count it only once. Every thread has a mark of its own
 * (one for all let a second thread that draws clear the mark of the render thread, which then counted a call twice). */
static DWORD g_inner_tls = TLS_OUT_OF_INDEXES;   /* made with the first hook, before one of these functions can run */
static void inner_init(void)
{
    DWORD i; if (g_inner_tls != TLS_OUT_OF_INDEXES || (i = TlsAlloc()) == TLS_OUT_OF_INDEXES) return;
    if (InterlockedCompareExchange((volatile LONG *)&g_inner_tls, (LONG)i, (LONG)TLS_OUT_OF_INDEXES) != (LONG)TLS_OUT_OF_INDEXES) TlsFree(i);   /* two devices at once */
}
static int is_inner(void) { return g_inner_tls != TLS_OUT_OF_INDEXES && TlsGetValue(g_inner_tls) != NULL; }
static void inner_set(int in) { if (g_inner_tls != TLS_OUT_OF_INDEXES) TlsSetValue(g_inner_tls, in ? (void *)1 : NULL); }
static void STDMETHODCALLTYPE my_OMSetRT(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt, ID3D11DepthStencilView *ds)
{
    static ID3D11RenderTargetView *const none[1]; int hide = 0, in = is_inner(); ID3D11DeviceContext *real = ctx_real(c);
    if (real != c) { g_tick_ctx = real; frame_tick(); g_ctxh[ctxh_find(c)].omrt(c, n, rt, ds); return; }
#if DBG
    vt_watch(c, n, rt);
#endif
    if (!in) { dof_watch(c, n, rt); hide = mb_watch(c, n, rt, ds); }
    rt_track(c, rt, n, ds); g_tick_ctx = c; frame_tick();
    if (!in) inner_set(1);
    g_ctxh[ctxh_find(c)].omrt(c, hide ? 1 : n, hide ? none : rt, ds);
    if (!in) inner_set(0);
}
static void STDMETHODCALLTYPE my_OMSetRTUAV(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt, ID3D11DepthStencilView *ds, UINT us, UINT nu, ID3D11UnorderedAccessView *const *uav, const UINT *ic)
{ if (n != D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL && ctx_real(c) == c) { mb_watch(c, 0, NULL, NULL); rt_track(c, rt, n, ds); } g_ctxh[ctxh_find(c)].omrtuav(c, n, rt, ds, us, nu, uav, ic); }
/* Overlays: see g_ov in fg.h. The engine's own function for a picture on the screen (IRenderer::Draw2dImage) draws one quad, 24 bytes per corner: position,
 * colour, texture. The interface is drawn by Scaleform with 4 to 20 bytes. Seen in the game with uitrace, 2026-12-27. */
#if DBG
static void ov_trace(ID3D11DeviceContext *c, int indexed, UINT n, UINT start)   /* console: uitrace N */
{
    ID3D11RenderTargetView *rt = NULL; ID3D11Resource *r = NULL; ID3D11Buffer *vb = NULL, *st = NULL; ID3D11BlendState *bs = NULL; ID3D11ShaderResourceView *sv = NULL; ID3D11PixelShader *ps = NULL; ID3D11Device *dev = NULL;
    UINT stride = 0, off = 0, nv = 1, sm, i; D3D11_VIEWPORT vp; D3D11_PRIMITIVE_TOPOLOGY tp; float bf[4]; D3D11_BLEND_DESC bd; D3D11_TEXTURE2D_DESC td; D3D11_BUFFER_DESC b; D3D11_MAPPED_SUBRESOURCE m; D3D11_BOX box;
    ID3D11DeviceContext_OMGetRenderTargets(c, 1, &rt, NULL); if (rt) ID3D11RenderTargetView_GetResource(rt, &r);
    ID3D11DeviceContext_IAGetVertexBuffers(c, 0, 1, &vb, &stride, &off); ID3D11DeviceContext_IAGetPrimitiveTopology(c, &tp); memset(&vp, 0, sizeof vp); ID3D11DeviceContext_RSGetViewports(c, &nv, &vp);
    ID3D11DeviceContext_OMGetBlendState(c, &bs, bf, &sm); ID3D11DeviceContext_PSGetShaderResources(c, 0, 1, &sv); ID3D11DeviceContext_PSGetShader(c, &ps, NULL, NULL);
    EnterCriticalSection(&g_log_cs); log_s("ui: "); log_s(indexed ? "indexed " : "draw "); log_u(n); log_s(" topology "); log_i((int)tp); log_s(" stride "); log_u(stride); log_s(r == g_ov.to ? " screen " : " other "); log_u((UINT)vp.Width); log_s("x"); log_u((UINT)vp.Height); log_s(" ps "); log_x((ULONG_PTR)ps);
    if (bs) { ID3D11BlendState_GetDesc(bs, &bd); log_s(bd.RenderTarget[0].BlendEnable ? " blend " : " solid "); log_i(bd.RenderTarget[0].SrcBlend); log_s(","); log_i(bd.RenderTarget[0].DestBlend); log_s(","); log_i(bd.RenderTarget[0].BlendOp); log_s(" mask "); log_i(bd.RenderTarget[0].RenderTargetWriteMask); }
    if (sv) { ID3D11Resource *tr = NULL; ID3D11ShaderResourceView_GetResource(sv, &tr); if (tex_desc(tr, &td)) { log_s(" texture "); log_u(td.Width); log_s("x"); log_u(td.Height); log_s(" fmt "); log_u(td.Format); } REL(tr); }
    if (vb && !indexed && stride >= 12 && n <= 6) {
        ID3D11Buffer_GetDesc(vb, &b); ID3D11DeviceContext_GetDevice(c, &dev); b.ByteWidth = stride * n; b.Usage = D3D11_USAGE_STAGING; b.BindFlags = 0; b.MiscFlags = 0; b.StructureByteStride = 0; b.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (SUCCEEDED(ID3D11Device_CreateBuffer(dev, &b, NULL, &st))) {
            box.left = off + start * stride; box.right = box.left + stride * n; box.top = box.front = 0; box.bottom = box.back = 1;
            ID3D11DeviceContext_CopySubresourceRegion(c, (ID3D11Resource *)st, 0, 0, 0, 0, (ID3D11Resource *)vb, 0, &box);
            if (SUCCEEDED(ID3D11DeviceContext_Map(c, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &m))) {
                for (i = 0; i < n; i++) { const float *f = (const float *)((const BYTE *)m.pData + i * stride); log_s(" ("); log_i((int)f[0]); log_s(","); log_i((int)f[1]); if (stride == 24) { log_s(" c "); log_x(((const DWORD *)f)[3]); } log_s(")"); }
                ID3D11DeviceContext_Unmap(c, (ID3D11Resource *)st, 0); } } }
    log_end(); LeaveCriticalSection(&g_log_cs);
    REL(rt); REL(r); REL(vb); REL(st); REL(bs); REL(sv); REL(ps); REL(dev);
}
#endif
static void ov_draw(ID3D11DeviceContext *c, int indexed, UINT n, UINT start)   /* the game has just drawn this */
{
    ID3D11RenderTargetView *rt = NULL; ID3D11Resource *r = NULL; ID3D11Buffer *vb = NULL; UINT stride = 0, off = 0, nv = 1; D3D11_VIEWPORT vp; int here;
#if DBG
    if (g_ov.trace > 0) ov_trace(c, indexed, n, start);
#else
    (void)indexed; (void)start;
#endif
    if (!g_ov.watch) return;
    ID3D11DeviceContext_OMGetRenderTargets(c, 1, &rt, NULL); if (rt) ID3D11RenderTargetView_GetResource(rt, &r);
    here = r == g_ov.to; REL(rt); REL(r); if (!here) return;   /* a picture of its own the interface makes first */
    memset(&vp, 0, sizeof vp); ID3D11DeviceContext_RSGetViewports(c, &nv, &vp);
    ID3D11DeviceContext_IAGetVertexBuffers(c, 0, 1, &vb, &stride, &off); REL(vb);
    if ((n == 4 || n == 6) && stride == 24 && nv && vp.Width >= (float)g_fg.hud.w && vp.Height >= (float)g_fg.hud.h) ov_take(c);
    else { g_ov.watch = 0; if (g_ov.trace <= 0) g_ov.c = NULL; }   /* the interface begins: nothing after it belongs to the scene */
}
static void STDMETHODCALLTYPE my_Draw(ID3D11DeviceContext *c, UINT n, UINT start)
{
    int in = is_inner();
    if (ctx_real(c) != c) { g_ctxh[ctxh_find(c)].draw(c, n, start); return; }
    if (!in) { if (late_here() && late_draw(c, 0, n, start)) return; inner_set(1); }
    g_ctxh[ctxh_find(c)].draw(c, n, start); if (!in) inner_set(0);
    if (g_ov.c == c) ov_draw(c, 0, n, start);   /* asks for its own context, the real one */
}
static void STDMETHODCALLTYPE my_DrawIndexed(ID3D11DeviceContext *c, UINT n, UINT start, INT base)
{
    int in = is_inner();
    if (ctx_real(c) != c) { g_ctxh[ctxh_find(c)].drawi(c, n, start, base); return; }
    if (!in) { if (late_here() && late_draw(c, 1, n, start)) return; inner_set(1); }
    g_ctxh[ctxh_find(c)].drawi(c, n, start, base); if (!in) inner_set(0);
    if (g_ov.c == c) ov_draw(c, 1, n, start);
}
static const WCHAR *mod_name(ULONG_PTR addr, ULONG_PTR *base, WCHAR *buf, int n);
static void log_mod(ULONG_PTR a) { ULONG_PTR base; WCHAR nm[MAX_PATH]; const WCHAR *bn = mod_name(a, &base, nm, MAX_PATH); if (bn) { log_w(bn); log_s("+"); log_x(a - base); } else log_x(a); }
static HMODULE mod_of(void *fn) { HMODULE m = NULL; return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)fn, &m) ? m : NULL; }
/* Mac: when the context's vtable cannot be written, the object gets a copy of it that can. Two words in front go along (C++ type
 * information) and more entries than D3D11 has, in case the class has functions of its own behind them. */
#define VTC_N 512
#define VTC_MIN 115   /* functions of ID3D11DeviceContext */
static struct { void **of; void *mem[VTC_N + 2]; } g_vtc[2]; static int g_vtc_n;
static void **vt_copy(void **vt)
{
    int i;
    for (i = 0; i < g_vtc_n; i++) if (g_vtc[i].of == vt) return g_vtc[i].mem + 2;
    if (g_vtc_n >= 2) return NULL;
    for (i = 0; i < VTC_N + 2 && readable((const BYTE *)(vt - 2 + i), 8); i++) g_vtc[g_vtc_n].mem[i] = vt[i - 2];
    if (i < VTC_MIN + 2) return NULL;
    g_vtc[g_vtc_n].of = vt;
    return g_vtc[g_vtc_n++].mem + 2;
}
static int vt_replace(ID3D11DeviceContext *ctx, void **own)
{
    int bad;
    InterlockedIncrement(&g_probing); bad = IsBadWritePtr(ctx, 8); InterlockedDecrement(&g_probing);
    if (!bad) *(void ***)ctx = own;
    return !bad;
}
#define CTXH_N 11
static void hook_vt(ID3D11DeviceContext *ctx, void **vt)
{
    /* the entries we take: 6 x SetSamplers, OMSetRenderTargets, OMSetRenderTargetsAndUnorderedAccessViews, OMSetDepthStencilState, Draw, DrawIndexed */
    static const int idx[CTXH_N] = { 10, 26, 32, 61, 65, 70, 33, 34, 36, 13, 12 };
    void *const mine[CTXH_N] = { (void *)my_PSSetSamplers, (void *)my_VSSetSamplers, (void *)my_GSSetSamplers, (void *)my_HSSetSamplers, (void *)my_DSSetSamplers, (void *)my_CSSetSamplers,
                                 (void *)my_OMSetRT, (void *)my_OMSetRTUAV, (void *)my_OMSetDS, (void *)my_Draw, (void *)my_DrawIndexed };
    static int rehooks[CTXH_MAX], limited[CTXH_MAX], logs[CTXH_MAX], foreign[CTXH_MAX]; static DWORD win_t0[CTXH_MAX];
    void **save[CTXH_N]; int i, slot, rehook, lost = 0;
    for (slot = 0; slot < g_ctxh_n; slot++) if (g_ctxh[slot].vt == vt) break;
    if (slot >= CTXH_MAX) return;
    rehook = slot < g_ctxh_n;
    if (g_mac && !rehook && !readable((const BYTE *)&vt[10], 61 * sizeof(void *))) return;
    inner_init();
    for (i = 0; i < 6; i++) save[i] = (void **)&g_ctxh[slot].ss[i];
    save[6] = (void **)&g_ctxh[slot].omrt; save[7] = (void **)&g_ctxh[slot].omrtuav; save[8] = (void **)&g_ctxh[slot].omds; save[9] = (void **)&g_ctxh[slot].draw; save[10] = (void **)&g_ctxh[slot].drawi;
    /* An entry that is not ours any more: the D3D11 runtime put its own function back (0.7.1/0.7.5: now and then after creation, every frame
     * behind ReShade's proxy; 1.0.0: again and again with the Steam overlay of December 2026) -> take it again. A function of ANOTHER
     * module is a hook some program put on top of ours: leave it, it calls us; saving it as "original" would make an endless loop. */
    for (i = 0; i < CTXH_N; i++) {
        void *cur = vt[idx[i]];
        if (cur == mine[i]) continue;
        if (rehook && cur != *save[i] && mod_of(cur) != mod_of(*save[i])) {
            if (!foreign[slot]) { foreign[slot] = 1; LOG(log_s("sampler cache: context vtable "); log_x((ULONG_PTR)vt); log_s(" entry "); log_i(idx[i]); log_s(" is hooked by "); log_mod((ULONG_PTR)cur); log_s(" on top of us: left alone")); }
            continue;
        }
        lost |= 1 << i;
    }
    if (!lost) return;
    if (rehook) {
        if (++logs[slot] <= 3) LOG(log_s("sampler cache: context vtable "); log_x((ULONG_PTR)vt); log_s(" lost our hooks: OMSetRenderTargets now "); log_mod((ULONG_PTR)vt[33]); log_s(", PSSetSamplers "); log_mod((ULONG_PTR)vt[10]); log_s(" (re-hook "); log_i(logs[slot]); log_s(")"));
        else if (logs[slot] == 100 || logs[slot] == 10000) LOG(log_s("sampler cache: context vtable "); log_x((ULONG_PTR)vt); log_s(" re-hooked "); log_i(logs[slot]); log_s(" times so far"));
        if (!g_bf_in && !g_up_in) {   /* outside the frame start and the upscale: at most 10 times per 10 s per vtable */
            DWORD now = GetTickCount();
            if (now - win_t0[slot] > 10000) { win_t0[slot] = now; rehooks[slot] = 0; }
            if (++rehooks[slot] > 10) { if (!limited[slot]) { limited[slot] = 1; LOG(log_s("sampler cache: context vtable "); log_x((ULONG_PTR)vt); log_s(" is rewritten all the time: re-hooked once a frame")); } return; }
        }
    }
    if (!g_sc_cs_init) { InitializeCriticalSection(&g_sc_cs); g_sc_cs_init = 1; }
    if (!table_open(&vt[10], 61 * sizeof(void *))) {
        void **own; int k; static int said;
        if (!g_mac || rehook) { if (!said) { said = 1; LOG(log_s("cannot write the context vtable: no mip bias")); } return; }
        own = vt_copy(vt);
        if (!own) { if (!said++) LOG(log_s("mac: context vtable "); log_x((ULONG_PTR)vt); log_s(" can neither be written nor copied: no mip bias, no inventory fix")); return; }
        for (k = 0; k < g_ctxh_n; k++) if (g_ctxh[k].vt == own) break;
        if (k == g_ctxh_n) {   /* k == slot: a free one */
            for (i = 0; i < CTXH_N; i++) { *save[i] = vt[idx[i]]; own[idx[i]] = mine[i]; }
            g_ctxh[k].vt = own; g_ctxh_n++;
        }
        if (!vt_replace(ctx, own)) { if (!said++) LOG(log_s("mac: the context object cannot be written: no mip bias, no inventory fix")); return; }
        if (!said++) LOG(log_s("mac: context vtable "); log_x((ULONG_PTR)vt); log_s(" cannot be written: the context uses a copy with our functions"));
        return;
    }
    g_ctxh[slot].vt = vt;
    for (i = 0; i < CTXH_N; i++) if (lost & (1 << i)) *save[i] = vt[idx[i]];
    if (slot == g_ctxh_n) g_ctxh_n++;
    for (i = 0; i < CTXH_N; i++) if (lost & (1 << i)) vt[idx[i]] = mine[i];
    if (!rehook) LOG(log_s("sampler cache: context vtable "); log_x((ULONG_PTR)vt); log_s(" hooked (#"); log_i(slot + 1); log_s(", 6 SetSamplers stages + OMSetRenderTargets): mip bias applied at bind time"));
}

/* Another plugin (KCDHDR) can give the context object a table of its own whose functions call on through the table we have hooked. Hooking that one too
 * would make an endless loop: ours -> theirs -> ours -> ... So a new table on a context we know is asked first: a call that does nothing goes
 * in; when it comes out in our function, we are behind that table already and go on looking after the old one. */
static void hook_ctx_(ID3D11DeviceContext *ctx)
{
    void **vt, **under = NULL; int i, k;
    if (!ctx || !(vt = *(void ***)ctx)) return;
    for (i = 0; i < g_ctxh_n; i++) if (g_ctxh[i].vt == vt) break;
    if (i == g_ctxh_n && i && vt != g_vt_over) {
        for (k = 0; k < g_seen_n; k++) if (g_seen[k].c == ctx) under = g_seen[k].vt;
        if (under && readable((const BYTE *)&under[10], 61 * sizeof(void *))) hook_vt(ctx, under);   /* the sampler entry has to be in place for the question */
        g_reach = ctx; ID3D11DeviceContext_PSSetSamplers(ctx, 0, 0, NULL);
        if (!g_reach) { g_vt_under = under ? under : g_ctxh[g_ctxh_n - 1].vt; g_vt_over = vt; LOG(log_s("sampler cache: the context got another table "); log_x((ULONG_PTR)vt); log_s(" ("); log_mod((ULONG_PTR)vt[33]); log_s(") that leads to our functions: left alone")); }
        g_reach = NULL;
    }
    if (vt == g_vt_over) { hook_vt(ctx, g_vt_under); return; }
    hook_vt(ctx, vt);
    vt = *(void ***)ctx;   /* Mac: a copy may be in place now */
    for (k = 0; k < g_seen_n; k++) if (g_seen[k].c == ctx) break;
    if (k == CTXH_MAX) return;
    g_seen[k].vt = vt; g_seen[k].c = ctx;
    if (k == g_seen_n) g_seen_n = k + 1;   /* last: ctxh_find reads this without the lock */
}
static void hook_ctx(ID3D11DeviceContext *ctx) { hook_lock(); hook_ctx_(ctx); hook_unlock(); }
