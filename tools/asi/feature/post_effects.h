/* Part of kcd_dlss.c: the game's post effects: list, switch off, wrap. */
/* ---- game post effects (FINDINGS_KCD_POSTFX.md) ----
 * CPostEffectsMgr* = *(renderer+0xef68); its std::vector<CPostEffect*> at +0xa8/+0xb0 is indexed by effect id.
 * CPostEffect: +0x09 id, vtable slot 4 Preprocess (bool), 11 GetName; CEffectParam* at the effect's own offsets,
 * CEffectParam vtable slot 7 GetParam (float), slot 8 GetParamVec4(this, float out[4]). The 8 effects below only run
 * when r_PostProcessGameFx (int at WHGame+0x3786b84) is non-zero; they are sampled at every hook call (render thread,
 * after CREPostProcess::mfDraw) and the last 16 states are printed on probe spikes. "fxoff Name" swaps the effect's
 * vptr to a private copy whose Preprocess always returns false; "fxon Name" restores it. */
#define PFX_MGR_OFF 0xef68
#define FX_VT_SLOTS 24
typedef const char *(*PFN_FxName)(void *fx);
typedef float (*PFN_ParamF)(void *p);
typedef float *(*PFN_ParamV)(void *p, float *out);
#if DBG
static const struct { const char *name; int id; int off; int thr; } g_gated[8] = {
    { "WaterRipples", 0x01, 0x28, 5 }, { "HUDSilhouettes", 0x07, 0x30, 5 }, { "VolumetricScattering", 0x0c, 0x18, 5 }, { "WaterFlow", 0x18, 0x18, 5 },
    { "ScreenBlood", 0x19, 0x18, 5 }, { "ScreenFrost", 0x1a, 0x18, 90 }, { "AlienInterference", 0x1c, 0x18, 90 }, { "GhostVision", 0x1d, 0x40, 90 } };
#endif
static struct { void *fx; const char *name; int id; void **orig_vt; void *vt_copy[FX_VT_SLOTS]; int off; } g_fx[40];
static int g_fx_n, g_fx_state;   /* state: 0 not scanned, 1 ok, -1 failed (never retried) */
static int g_fx_wrapped_init;   /* g_fx_wrapped is forced to -1 on the first fx_scan() */
#if DBG
static void *g_fx_gated[8];
static struct { int gamefx, amt[8], alien[4], vol[4], hud_type, hud_fill; } g_fxh[16];
#endif
static BYTE *g_renderer;
static int fx_preprocess_false(void *self) { (void)self; return 0; }
#if DBG
static float fx_param(void *fx, int off)   /* -1 when the param pointer is missing */
{
    void *p;
    if (!fx || !readable((BYTE *)fx + off, 8)) return -1.0f;
    p = *(void **)((BYTE *)fx + off);
    if (!p || !readable((BYTE *)p, 8) || !readable(*(BYTE **)p, 9 * 8)) return -1.0f;
    return ((PFN_ParamF)VT(p, 7))(p);
}
static void fx_param4(void *fx, int off, int *out)
{
    void *p; float v[4] = { 0, 0, 0, 0 }; int i;
    out[0] = out[1] = out[2] = out[3] = -1;
    if (!fx || !readable((BYTE *)fx + off, 8)) return;
    p = *(void **)((BYTE *)fx + off);
    if (!p || !readable((BYTE *)p, 8) || !readable(*(BYTE **)p, 9 * 8)) return;
    ((PFN_ParamV)VT(p, 8))(p, v);
    for (i = 0; i < 4; i++) out[i] = (int)(v[i] * 1000.0f);
}
#endif
static int fx_scan(void)
{
    BYTE *mgr, **b, **e; int i, n;
#if DBG
    int k;
#endif
    if (!g_fx_wrapped_init) { g_fx_wrapped_init = 1; g_fx_wrapped = -1; }
    if (g_fx_state) return g_fx_state > 0;
    if (!g_renderer || !readable(g_renderer + PFX_MGR_OFF, 8)) return 0;
    mgr = *(BYTE **)(g_renderer + PFX_MGR_OFF);
    if (!mgr || !readable(mgr + 0xa8, 16)) return 0;   /* not created yet: retry */
    b = *(BYTE ***)(mgr + 0xa8); e = *(BYTE ***)(mgr + 0xb0);
    n = (int)(e - b);
    if (!b || n < 8 || n > 40 || !readable((BYTE *)b, (SIZE_T)n * 8)) { g_fx_state = -1; DLOG(log_s("postfx: effect vector not recognised ("); log_i(n); log_s(" entries), post-effect tools off")); return 0; }
    for (i = 0; i < n; i++) {
        BYTE *fx = b[i]; const char *nm;
        g_fx[i].fx = fx; g_fx[i].name = "?"; g_fx[i].id = -1;
        if (!fx || !readable(fx, 16) || !readable(*(BYTE **)fx, 13 * 8)) continue;
        g_fx[i].id = fx[9];
        nm = ((PFN_FxName)VT(fx, 11))(fx);
        if (nm && readable((const BYTE *)nm, 32)) g_fx[i].name = nm;
    }
    g_fx_n = n;
#if DBG
    for (k = 0; k < 8; k++) {
        g_fx_gated[k] = NULL;
        for (i = 0; i < n; i++) if (g_fx[i].id == g_gated[k].id && streq(g_fx[i].name, g_gated[k].name)) g_fx_gated[k] = g_fx[i].fx;
    }
#endif
    g_fx_state = 1;
    DLOG(log_s("postfx: "); log_i(n); log_s(" effects:"); for (i = 0; i < n; i++) { log_s(" "); log_i(g_fx[i].id); log_s(":"); log_s(g_fx[i].name); });
    DLOG(log_s("postfx: gated effects found:"); for (k = 0; k < 8; k++) { log_s(" "); log_s(g_gated[k].name); log_s(g_fx_gated[k] ? "=ok" : "=MISSING"); }
        log_s("; r_PostProcessGameFx="); log_i(WH(A_GAMEFX) && readable(WH(A_GAMEFX), 4) ? *(int *)WH(A_GAMEFX) : -1));
    return 1;
}
#if DBG
static void fx_sample(void)
{
    unsigned int h = g_fxh_n & 15; int k;
    if (!fx_scan()) return;
    g_fxh[h].gamefx = WH(A_GAMEFX) && readable(WH(A_GAMEFX), 4) ? *(int *)WH(A_GAMEFX) : -1;
    for (k = 0; k < 8; k++) {
        float a = fx_param(g_fx_gated[k], g_gated[k].off);
        if (k == 7) { float a2 = fx_param(g_fx_gated[k], 0x48), a3 = fx_param(g_fx_gated[k], 0x50); if (a2 > a) a = a2; if (a3 > a) a = a3; }
        g_fxh[h].amt[k] = (int)(a * 1000.0f);
    }
    fx_param4(g_fx_gated[6], 0x20, g_fxh[h].alien);
    fx_param4(g_fx_gated[2], 0x30, g_fxh[h].vol);
    g_fxh[h].hud_type = (int)(fx_param(g_fx_gated[1], 0x40) * 1000.0f);
    g_fxh[h].hud_fill = (int)(fx_param(g_fx_gated[1], 0x38) * 1000.0f);
    g_fxh_n++;
}
/* one frame's state as text: gamefx value, then every gated effect whose amount is above its threshold (x1000) */
static void fx_log_state(unsigned int back)
{
    int k, any = 0; unsigned int h = (g_fxh_n - back) & 15;
    log_s(" [gamefx="); log_i(g_fxh[h].gamefx);
    for (k = 0; k < 8; k++) if (g_fxh[h].amt[k] > g_gated[k].thr) {
        any = 1; log_s(" "); log_s(g_gated[k].name); log_s("="); log_i(g_fxh[h].amt[k]);
        if (k == 6) { log_s(" clr "); log_i(g_fxh[h].alien[0]); log_s("/"); log_i(g_fxh[h].alien[1]); log_s("/"); log_i(g_fxh[h].alien[2]); }
        if (k == 2) { log_s(" clr "); log_i(g_fxh[h].vol[0]); log_s("/"); log_i(g_fxh[h].vol[1]); log_s("/"); log_i(g_fxh[h].vol[2]); }
        if (k == 1) { log_s(" type "); log_i(g_fxh[h].hud_type); log_s(" fill "); log_i(g_fxh[h].hud_fill); }
    }
    if (!any) log_s(" none");
    log_s("]");
}
#endif
/* fxwrap: keep the effect, but after its Render restore the renderer's state (FINDINGS_KCD_WATERRIPPLES.md: the ripple hit
 * pass sets state 0x4b022 = additive blend, blue-only colour write, and never restores it; FX_SetState = renderer vtable
 * +0xc98, (R, state, alpharef -1, 0); the other passes use 0x40000). One wrapped effect at a time. */
#define FX_SETSTATE_SLOT (0xc98 / 8)
#define FX_STATE_DEFAULT 0x40000
typedef void (*PFN_FxRender)(void *fx);
typedef void (*PFN_FxSetState)(void *R, int state, int alpharef, int restore);
static void fx_render_wrap(void *fx)
{
    if (g_fx_wrapped >= 0 && g_fx[g_fx_wrapped].orig_vt) ((PFN_FxRender)g_fx[g_fx_wrapped].orig_vt[6])(fx);
    if (g_renderer) ((PFN_FxSetState)VT(g_renderer, FX_SETSTATE_SLOT))(g_renderer, FX_STATE_DEFAULT, -1, 0);
    g_fx_wrap_calls++;
}
/* mode 0 = restore the original vtable, 1 = Preprocess -> false (effect off), 2 = wrap Render (state restored after it) */
static int g_fx_pending;   /* 0.6.7: an fx command came before the post effects existed: the frame tick retries the ini Exec */
static void fx_set(const char *name, int mode, const char *src)
{
    int i, k;
    if (!fx_scan()) { g_fx_pending = 1; LOG(log_s("exec("); log_s(src); log_s("): post effects not ready, fx command for "); log_s(name); log_s(" skipped")); return; }
    for (i = 0; i < g_fx_n; i++) if (g_fx[i].fx && streq(g_fx[i].name, name)) break;
    if (i == g_fx_n) { LOG(log_s("exec("); log_s(src); log_s("): unknown post effect "); log_s(name)); return; }
    if (mode) {
        void **vt = g_fx[i].orig_vt ? g_fx[i].orig_vt : *(void ***)g_fx[i].fx;
        if (mode == 2 && g_fx_wrapped >= 0 && g_fx_wrapped != i) { LOG(log_s("exec("); log_s(src); log_s("): another effect is already wrapped, fxon it first")); return; }
        if (!readable((BYTE *)vt, FX_VT_SLOTS * 8)) { LOG(log_s("exec("); log_s(src); log_s("): vtable of "); log_s(name); log_s(" not readable")); return; }
        if (mode == 2 && (!g_renderer || !readable(*(BYTE **)g_renderer + FX_SETSTATE_SLOT * 8, 8))) { LOG(log_s("exec("); log_s(src); log_s("): renderer vtable not readable")); return; }
        for (k = 0; k < FX_VT_SLOTS; k++) g_fx[i].vt_copy[k] = vt[k];
        if (mode == 1) g_fx[i].vt_copy[4] = (void *)fx_preprocess_false;
        else { g_fx_wrapped = i; g_fx[i].vt_copy[6] = (void *)fx_render_wrap; }
        g_fx[i].orig_vt = vt;
        *(void ***)g_fx[i].fx = g_fx[i].vt_copy;
        LOG(log_s("exec("); log_s(src); log_s("): post effect "); log_s(name); log_s(mode == 1 ? " OFF (Preprocess -> false)" : " WRAPPED (Render, then FX_SetState 0x40000)"));
    } else {
        if (!g_fx[i].orig_vt) { LOG(log_s("exec("); log_s(src); log_s("): "); log_s(name); log_s(" was not off/wrapped")); return; }
        *(void ***)g_fx[i].fx = g_fx[i].orig_vt; g_fx[i].orig_vt = NULL;
        if (g_fx_wrapped == i) g_fx_wrapped = -1;
        LOG(log_s("exec("); log_s(src); log_s("): post effect "); log_s(name); log_s(" ON (vtable restored), wrapped Render calls so far "); log_u(g_fx_wrap_calls));
    }
}
