/* Part of kcd_dlss.c: the hooks in the game's renderer: start of a frame, stretch to the screen. */
static int size_change_due(void);
static void hook_stretch(BYTE *self, BYTE draw)
{
    g_renderer = self;
    stretch_frame(self, draw);
    if (draw && self == WH(A_RENDERER)) { late_frame(); if (!g_bf_on) copy_hold(self, size_change_due()); }   /* effects the upscaler did not take belong to no later frame; without our hook at the frame start this is the only step per frame */
    if (draw && self == WH(A_RENDERER)) info_draw(self);
}
static void stretch_frame(BYTE *self, BYTE draw)
{
    UINT rw, rh, nw, nh; int eq; static DWORD t_ne, t_eq; static int n_eq;
    g_df_state = 0;
    g_orig_stretch(self, draw);
    if (!draw) { g_sc_bias = 0; return; }
    if (self != WH(A_RENDERER)) { g_sc_bias = 0; dl_fail("stretch called on an unexpected renderer object"); return; }
    if (g_dl.disabled || g_no_upscaler || !g_ngx.core || !g_cfg.dlss || *(int *)(self + R_SUPERSAMPLE) > 1 /* the game's downsample path */ || g_cfg.mode == MODE_NATIVE) { upscale_off(self); return; }
    rw = *(UINT *)(self + R_RENDER_W); rh = *(UINT *)(self + R_RENDER_H); nw = *(UINT *)(self + R_NATIVE_W); nh = *(UINT *)(self + R_NATIVE_H);
    eq = rw == nw && rh == nh;
    if (eq != (g_cfg.mode == MODE_DLAA)) {   /* sizes and mode do not match (yet) */
        upscale_off(self);
        if (eq && g_startup_done && g_mode_ups && rw == g_mode_rw && rh == g_mode_rh && rw != g_mode_nw) {   /* the output followed the render size: a plain window */
            DWORD now = GetTickCount();
            if (!t_eq) { t_eq = now | 1; n_eq = 0; }
            else if (++n_eq > 100 && (int)(now - t_eq) > 5000) {   /* give the window its size back and say so */
                t_eq = 0; g_true_nw = g_mode_nw; g_true_nh = g_mode_nh; dl_stop("DLSS does not work in a window: choose fullscreen");
            }
        } else t_eq = 0;
        if (!eq && g_startup_done && g_mode_rw) {   /* DLAA computed for another output size than the game has: for over a second = not just the switch */
            DWORD now = GetTickCount();
            if (!t_ne) t_ne = now | 1;
            else if ((int)(now - t_ne) > 1000 && (nw != g_mode_nw || nh != g_mode_nh)) {
                t_ne = 0; g_true_nw = nw; g_true_nh = nh; LOG(log_s("dlaa: output is "); log_u(nw); log_s("x"); log_u(nh); log_s(" but the mode was computed for "); log_u(g_mode_nw); log_s("x"); log_u(g_mode_nh); log_s(": re-applying"));
                if (g_bf_on) g_reapply = 1; else mode_apply(g_cfg.mode, "resize");
            }
        }
        return;
    }
    t_ne = t_eq = 0;
    dlss_frame(self);
    if (eq) { g_post_up = 1; if (g_cfg.invfix) dm_native(self); }
    else if (g_cfg.invfix) g_df_state = 1;
}

/* 1.0.0: the per-frame work (startup settings, menu cvars, watchdogs, mode switches) runs at the start of CD3D9Renderer::RT_BeginFrame
 * (render thread, once a frame, before the game compares its resolution cvars). Until BETA 6 it ran in our OMSetRenderTargets hook,
 * which sits in the D3D11 context's vtable: with the Steam overlay of December 2026 the D3D11 runtime writes its own functions back into
 * that vtable after the last device creation, so nothing ever ran: the menu row went back to "Off" and DLSS never started (reproduced on
 * the PC 2026-12-23). The game's own vtable is not touched by overlays; the context hooks (mip bias, inventory fix) are checked from
 * here every frame and put back. Slot = 3 entries before the upscale slot. */
#define BF_SLOT_BACK 3   /* RT_BeginFrame = vtable index 340, the upscale function 343 */
static const BYTE BEGINFRAME_SIG[] = { 0x48,0x8b,0xc4, 0x48,0x89,0x58,0x08, 0x48,0x89,0x68,0x10, 0x48,0x89,0x70,0x18, 0x48,0x89,0x78,0x20, 0x41,0x54, 0x41,0x56, 0x41,0x57, 0x48,0x83,0xec,0x50 };
typedef void (*PFN_BeginFrame)(BYTE *self);
static PFN_BeginFrame g_orig_beginframe;
static int size_change_due(void)   /* the game compares these in RT_BeginFrame and rebuilds its targets when one differs */
{
    static const char *const nm[6] = { "r_Width", "r_Height", "r_NativeWidth", "r_NativeHeight", "r_Fullscreen", "r_FullscreenNativeRes" };
    static void *cv[6]; static int last[6], n; int i, ch = 0;
    if (!n) { for (i = 0; i < 6; i++) { cv[i] = cvar_find(nm[i]); last[i] = cvar_int(cv[i]); } n = 1; return 0; }
    for (i = 0; i < 6; i++) { int v = cvar_int(cv[i]); if (v != last[i]) { last[i] = v; ch = 1; } }
    return ch;
}
/* 1.2.1 (BUG-15): a mode switch in the pause menu made the picture white until the game went on. New targets start with an empty exposure
 * texture, and the game moves the exposure by 1 - exp(-dt * speed), which is 0 while it is paused. While R_CUT is above 0 it takes the
 * new exposure at once (WHGame 0x18029b9ee), as after a camera cut. */
#define EXPOSURE_FRAMES 8
static void exposure_snap(BYTE *r, int due)
{
    static UINT w, h; static int left; UINT nw = *(UINT *)(r + R_RENDER_W), nh = *(UINT *)(r + R_RENDER_H);
    if (due || nw != w || nh != h) { w = nw; h = nh; left = EXPOSURE_FRAMES; }
    if (left && r[R_CUT] <= 8) { left--; if (r[R_CUT] < 2) r[R_CUT] = 2; }   /* 2: still above 0 after the count-down; over 8 = not the counter we know */
}
/* BUG-29 (all versions up to 2.0.5): NVIDIA's driver gave the graphics device up at Native -> Performance (0x887a0005, DLSS "cannot be created"). For
 * see-through objects the game copies only the part of the picture they cover (WHGame 0x1806a86f8, r_RefractionPartialResolves). The main
 * thread works that rectangle out a frame ahead, for the old size; the render thread limits its right and bottom edge to the new size, not the
 * left and top one: "copy 1728,752 to 960,540". Any smaller picture does it, also one chosen in the game's own menu, when such an
 * object is far enough right or down. So: no such copies in the first frames after a change of the size. */
#define COPY_HOLD 4
static void copy_hold(BYTE *r, int due)   /* render thread: before the frame start when a size cvar changed, and after every one */
{
    static UINT w, h; static int left, val, last; static void *cv; UINT nw = *(UINT *)(r + R_RENDER_W), nh = *(UINT *)(r + R_RENDER_H);
    if (due || nw != w || nh != h) {
        w = nw; h = nh; if (!cv) cv = cvar_find("r_RefractionPartialResolves");
        if (!left) val = cvar_int(cv);
        if (val) { left = COPY_HOLD; cvar_put(cv, &last, 0); }
    } else if (left && !--left && !cvar_int(cv)) cvar_put(cv, &last, val);   /* another value by now: somebody else's */
}
static void hook_beginframe(BYTE *self)
{
    int due = 0;
    static ID3D11DeviceContext *ctx_keep; ID3D11ShaderResourceView *dsrv;
    if (self == WH(A_RENDERER)) {
        g_bf_in = 1; g_post_up = 0; g_renderer = self; late_frame();
        { static unsigned n; if (!(n++ & 63) && !(++g_rc_ep & 0xfffff)) g_rc_ep++; }
        dsrv = depth_view();
        if (dsrv) {
            ID3D11Device *dev = NULL; ID3D11DeviceContext *ctx = NULL;
            ID3D11ShaderResourceView_GetDevice(dsrv, &dev);
            if (dev) { ID3D11Device_GetImmediateContext(dev, &ctx); ID3D11Device_Release(dev); }
            if (ctx) {
                hook_ctx(ctx);
                if (ctx_keep != ctx) { if (ctx_keep) ID3D11DeviceContext_Release(ctx_keep); ctx_keep = ctx; ID3D11DeviceContext_AddRef(ctx); }
                g_tick_ctx = ctx; ID3D11DeviceContext_Release(ctx);
            }
            REL(dsrv);
        }
        if (g_reapply) { g_reapply = 0; mode_apply(g_cfg.mode, "resize"); }
        frame_tick(); info_tick();
        due = size_change_due(); if (due && g_dl.feature) g_dl_stale = 1;   /* always ask: it compares with the last call */
        if (due) copy_hold(self, 1);
        if (g_dl_stale && ctx_keep && g_dl.dev) {   /* free the feature before the game's own code below resizes the targets */
            ID3D11Device *dev = NULL; ID3D11DeviceContext_GetDevice(ctx_keep, &dev);
            if (dev) { if (dev == g_dl.dev) dl_retire(dev, ctx_keep); ID3D11Device_Release(dev); }
        }
        g_bf_in = 0;
    }
#ifdef KCDDLSS_DEBUG
    { static ID3D11Device *d; if (!d && g_tick_ctx) ID3D11DeviceContext_GetDevice(g_tick_ctx, &d);
      dev_check(d, "frame start, before the game's RT_BeginFrame"); g_orig_beginframe(self); dev_check(d, "after the game's RT_BeginFrame (resize)"); }
#else
    g_orig_beginframe(self);
#endif
    if (self == WH(A_RENDERER)) { exposure_snap(self, due); copy_hold(self, 0); }
}
static void beginframe_install(BYTE **slot)
{
    BYTE *fn;
    if (!readable((BYTE *)slot, 8)) return;
    fn = *slot;
    if (fn == (BYTE *)(void *)hook_beginframe) return;
    if (!readable(fn, sizeof BEGINFRAME_SIG) || !same(fn, BEGINFRAME_SIG, sizeof BEGINFRAME_SIG)) { LOG(log_s("frame: RT_BeginFrame not recognised: the per-frame work stays in the OMSetRenderTargets hook")); return; }
    if (!table_open(slot, 8)) { LOG(log_s("frame: cannot write the renderer vtable: the per-frame work stays in the OMSetRenderTargets hook")); return; }
    g_orig_beginframe = (PFN_BeginFrame)(void *)fn;
    *slot = (BYTE *)(void *)hook_beginframe;
    g_bf_on = 1;
    LOG(log_s("frame: RT_BeginFrame hooked: startup, menu and mode switches run at the frame start"));
}

/* $VelocityObjects is created as eTF 0x0b R8G8S (8-bit, sqrt-encoded): 1-2 px error on a 1 px motion = useless for DLSS
 * (aliasing on moving objects, user 2026-11-08). Change the eTF immediate to 0x0e R16G16F at both creation sites
 * (left/mono 0x182020671 and the stereo right eye 0x1820206bc); the game's encode/decode math is unchanged, just lossless. */
static void velocity_fmt_patch(BYTE *base)
{
    static const BYTE ctx_l[23] = { 0x44,0x8b,0x05,0xa4,0x52,0x4b,0x01, 0x48,0x8d,0x05,0x6d,0xf0,0x76,0x01, 0x8b,0x15,0x93,0x52,0x4b,0x01, 0x41,0xb1,0x0b };
    static const BYTE ctx_m[23] = { 1,1,1,0,0,0,0, 1,1,1,0,0,0,0, 1,1,0,0,0,0, 1,1,1 };   /* the three rip disp32s differ between store builds */
    static const BYTE ctx_r[8]  = { 0x41,0xb1,0x0b, 0x44,0x89,0x74,0x24,0x38 };
    static const unsigned char need[] = { A_VELFMT_L, A_VELFMT_R };
    BYTE *l = WH(A_VELFMT_L), *r = WH(A_VELFMT_R); int n = 0;
    (void)base;
    if (!addr_all(need, sizeof need)) { LOGC(log_s("velocity: unsupported game version, 8-bit velocity kept (unresolved: "); log_missing(need, sizeof need); log_s(")")); return; }
    if (!readable(l - 20, 23) || !readable(r, 8)) { LOGC(log_s("velocity: patch site unreadable: 8-bit velocity kept")); return; }
    if (l[2] == ETF_R16G16F && r[2] == ETF_R16G16F) { LOG(log_s("velocity: format already patched")); return; }
    if (!same_m(l - 20, ctx_l, ctx_m, 23) || !same(r, ctx_r, 8)) { LOGC(log_s("velocity: creation-site bytes differ: 8-bit velocity kept")); return; }
    if (table_open(l + 2, 1)) { l[2] = ETF_R16G16F; n++; }
    if (table_open(r + 2, 1)) { r[2] = ETF_R16G16F; n++; }
    FlushInstructionCache(GetCurrentProcess(), l, 1); FlushInstructionCache(GetCurrentProcess(), r, 1);
    LOG(log_s("velocity: $VelocityObjects format eTF 0x0b R8G8S -> 0x0e R16G16F at "); log_i(n); log_s(" creation site(s)"));
}

static void dlss_install(BYTE *base)
{
    static const BYTE zero_ctx[16] = { 0x0f,0x85,0x8c,0xcb,0x86,0x00,0xb0,0x01, 0x49,0x83,0xa7,0x20,0x0f,0x00,0x00,0x00 };
    static const BYTE zero_m[16] = { 1,1,0,0,0,0,1,1, 1,1,1,1,1,1,1,1 };   /* jne rel32: the rel32 differs between store builds */
    /* and qword [r15+0xf20], 0 -> and ..., -1, which leaves the jitter as it is. One byte: the instruction lies over the end of a cache line, and the render thread may be in it */
    static const BYTE keep8[8] = { 0x49,0x83,0xa7,0x20,0x0f,0x00,0x00,0xff };
    static const unsigned char need[] = { A_RENDERER, A_VT_UPSCALE, A_FN_UPSCALE, A_DEPTH_SRV, A_JITTER_ZERO, A_POST_VIEW, A_POST_PROJ };   /* the per-frame DLSS path */
    BYTE *z = WH(A_JITTER_ZERO), **slot = (BYTE **)WH(A_VT_UPSCALE), *fn = WH(A_FN_UPSCALE);
    g_wh_base = base;
    if (g_cfg.velpatch) velocity_fmt_patch(base); else LOG(log_s("velocity: format patch disabled by KCDDLSS.ini (8-bit velocity kept)"));
    if (g_cfg.objectmv && !WH(A_VELOCITY_TEX)) LOG(log_s("velocity: unsupported game version, object motion vectors off (unresolved: VELOCITY_TEX)"));
    if (!addr_all(need, sizeof need)) { LOGC(log_s("dlss: unsupported game version, upscale hook not installed (unresolved: "); log_missing(need, sizeof need); log_s(")")); return; }
    if (!readable(z - 8, 16) || !readable((BYTE *)slot, 8)) { LOGC(log_s("dlss: patch sites unreadable: upscale hook not installed")); return; }
    if (!g_cfg.jitter) LOG(log_s("dlss: jitter patch disabled by KCDDLSS.ini (game keeps zero jitter)"));
    else if (same(z, keep8, 8)) LOG(log_s("dlss: jitter zeroing already patched"));
    else if (!same_m(z - 8, zero_ctx, zero_m, 16)) { LOGC(log_s("dlss: jitter generator bytes differ: unsupported game version, upscale hook not installed")); return; }
    else if (!table_open(z, 8)) { LOGC(log_s("dlss: cannot write the jitter generator: upscale hook not installed")); return; }
    else { *(volatile BYTE *)(z + 7) = keep8[7]; FlushInstructionCache(GetCurrentProcess(), z, 8); LOG(log_s("dlss: jitter zeroing switched off at WHGame.dll+"); log_x((ULONG_PTR)(z - base))); }
    if (*slot != fn) { LOG(log_s("dlss: vtable entry +0xab8 is "); log_x((ULONG_PTR)*slot); log_s(", expected WHGame.dll+"); log_x((ULONG_PTR)(fn - base)); log_s(": upscale hook not installed")); return; }
    if (!table_open(slot, 8)) { LOGC(log_s("dlss: cannot write the renderer vtable: upscale hook not installed")); return; }
    g_orig_stretch = (PFN_Stretch)(void *)*slot;
    *slot = (BYTE *)(void *)hook_stretch;
    LOG(log_s("dlss: upscale hook installed (renderer vtable +0xab8), waiting for the first upscaled frame"));
    beginframe_install(slot - BF_SLOT_BACK);
}
