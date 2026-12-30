/* Part of kcd_dlss.c: work done once a frame: watchdogs, command file, start settings. */
/* 0.8.1 (BUG-3): can an upscaler run? Decided on the device the renderer draws with, not on the adapters the game only enumerates. */
static void upscaler_decide(void)
{
    ID3D11Device *dev = NULL; WCHAR desc[64]; UINT vendor; int no;
    if (!g_tick_ctx) return;
    ID3D11DeviceContext_GetDevice(g_tick_ctx, &dev);
    if (!dev) return;
    vendor = device_vendor(dev, desc, 64);
    ID3D11Device_Release(dev);
    if (!vendor || vendor == 0x1414) return;
    no = !g_orig_stretch || !g_ngx.core || (vendor != 0x10de && !core_any_gpu());
    LOG(log_s("dlss: the renderer draws on vendor "); log_x(vendor); log_s(" \""); log_w(desc); log_s("\": upscaler "); log_s(no ? "not available" : "available");
        if (no != g_no_upscaler) log_s(g_no_upscaler ? " (another adapter without one was only enumerated)" : " (changed)"));
    g_no_upscaler = no;
    if (no) g_dl.why = g_mac ? "turn on DLSS in the CrossOver bottle's advanced settings (graphics: DXMT or D3DMetal)" : !g_ngx.core ? "no DLSS on this PC: GeForce RTX and a current driver, or the OptiScaler download" : "this graphics card needs the OptiScaler download of the mod";
    if (no) LOGC(log_s("dlss: "); log_s(!g_ngx.core ? "no NGX core found" : "not an NVIDIA adapter and no OptiScaler / drop-in core");
                 log_s(": upscaling off, the render size stays native ("); log_s(g_mac ? "Mac: turn on DLSS in the advanced settings of the CrossOver bottle, graphics backend DXMT or D3DMetal)" : "AMD / Intel: see OPTISCALER.txt)"));
}
static void cvars_exec_once(void)
{
    if (g_startup_done) return;
    if (!console_ptr()) return;   /* retry next frame */
    upscaler_decide(); dlssmode_register(); cvars_resync();
    prereq_apply("init");
    LOG(log_s("exec(init): renderer AA mode copy "); log_i(WH(A_AA_MODE) ? *(int *)WH(A_AA_MODE) : -1); log_s(" (0 = the game's SMAA/TAA is off, DLSS does the AA)"));
    g_startup_done = 1;
    fx_set("WaterRipples", 2, "init");   /* the blue flash in water; up to 1.1.0 the default of the ini's Exec line, so a player's own line switched it off */
    if (g_cfg.exec[0]) exec_commands(g_cfg.exec, "ini");
    mode_apply(g_cfg.mode, "ini");
    g_flip_time = GetTickCount();
}
static void watchdog(void)
{
    static DWORD last_fix; static int fixes, streak; DWORD now = GetTickCount(); void *cv; int bad = 0;
    if (!g_startup_done || now - last_fix < (streak >= 5 ? 60000u : 3000u)) return;   /* no (int): GetTickCount is over 2^31 on a PC that has been up for 25 days, and last_fix starts at 0. 0.7.1: no fix limit (every menu Apply puts the values back), logs thinned */
    if (g_cfg.prereq) {
        cv = cvar_find("r_AntialiasingMode"); if (cv && cvar_int(cv) != 0 && !g_aa_free) bad = 1;
        cv = cvar_find("r_FullscreenNativeRes"); if (cv && cvar_int(cv) != 1) bad = 1;
    }
    if (g_cfg.gifull && (!gi_check() || !gi_cone_ok())) bad = 1;
    if (!bad) { streak = 0; return; }
    if (now - last_fix < 5000 || streak >= 5) { if (++streak == 5) LOG(log_s("watchdog: five times in a row and the values do not stay: trying once a minute from now on")); } else streak = 0;
    last_fix = now; fixes++;
    if (fixes <= 8 || (fixes % 20) == 0) LOG(log_s("watchdog: the game changed a prerequisite cvar (settings menu / profile re-applied): re-forcing (fix "); log_i(fixes); log_s(")"));
    g_exec_quiet = fixes > 8; prereq_apply("watchdog"); g_exec_quiet = 0;
}
/* 0.7.1 fast watchdog: every 64th render-target bind, no delay. The settings menu's Apply puts the profile's values back
 * (r_FullscreenNativeRes 0) and takes r_Width/r_Height, which hold OUR render size, as the resolution, so the renderer would switch
 * the output to 1280x720 at the next frame start (run 064: 4K DLSS feature, "Resolution: 1280x720, Native: 1280x720",
 * DXGI_ERROR_DEVICE_REMOVED). Answer within the same frame. A r_Width that is neither our render size nor the known output size is
 * a real resolution change: adopt it as the new output size. Not for Auto (the game owns the resolution) or Native (no stretch). */
static void watchdog_fast(void)
{
    static void *cv_fs, *cv_w, *cv_h, *cv_nw, *cv_nh; static int looked, win_n, logged; static DWORD win_t0, hold_until;
    DWORD now = GetTickCount(); UINT w, h, ow, oh; int fs, kind; char cmd[80], num[12]; int i = 0, j;
    if (!g_startup_done || g_cfg.mode < 0 || !g_mode_ups || !g_mode_rw) return;
    if (!looked) { looked = 1; cv_fs = cvar_find("r_FullscreenNativeRes"); cv_w = cvar_find("r_Width"); cv_h = cvar_find("r_Height"); cv_nw = cvar_find("r_NativeWidth"); cv_nh = cvar_find("r_NativeHeight"); }
    if (!cv_w || !cv_h) return;
    if (hold_until && (int)(hold_until - now) > 0) return;
    w = (UINT)cvar_int(cv_w); h = (UINT)cvar_int(cv_h); fs = cv_fs ? cvar_int(cv_fs) : 1;
    ow = cv_nw ? (UINT)cvar_int(cv_nw) : 0; oh = cv_nh ? (UINT)cvar_int(cv_nh) : 0;
    if (w == g_mode_rw && h == g_mode_rh) {
        if (g_cfg.prereq && fs != 1) kind = 1;                                                  /* r_FullscreenNativeRes put back */
        else if (g_true_nw && (ow || g_win_w) && (ow != g_true_nw || oh != g_true_nh)) kind = 2;              /* output size followed r_Width */
        else return;
    } else if (g_true_nw && ow >= w && oh >= h && ow == g_true_nw && oh == g_true_nh && !(ow == g_win_w && oh == g_win_h && (w != ow || h != oh))) {
        kind = 4;                                                                                 /* 0.8.2: a "1280x720 > 1080p" entry: the output (r_NativeWidth) is unchanged */
    } else if (g_true_nw && (w != g_true_nw || h != g_true_nh) && w >= 640 && h >= 480 && w <= 16384 && h <= 16384) {
        kind = 3; if ((int)w != g_own_w || (int)h != g_own_h) g_own_w = g_own_h = g_own_sure = 0;   /* the settings page writes the old size again at every Confirm */
        g_true_nw = w; g_true_nh = h;                                                   /* a real resolution change */
        if (ow >= w && oh >= h && ow <= 16384 && oh <= 16384 && !(ow == g_win_w && oh == g_win_h)) { g_true_nw = ow; g_true_nh = oh; }   /* 0.8.2: the entry carries its own output size */
    } else kind = 4;                                                                             /* r_Width = output size again */
    if (now - win_t0 > 10000) { win_t0 = now; win_n = 0; }
    if (++win_n > 20) { hold_until = now + 10000; LOG(log_s("watchdog: 20 fixes in 10 s, something fights back: pausing for 10 s")); return; }
    if (logged < 10 || (win_n % 10) == 0) {
        logged++;
        LOG(log_s("watchdog: "); log_s(kind == 1 ? "the game put r_FullscreenNativeRes back" : kind == 2 ? "the output size followed our render size" : kind == 3 ? "the game changed the resolution: new output size" : "r_Width changed to the output size");
            log_s(" (r_Width "); log_u(w); log_s("x"); log_u(h); log_s(", r_NativeWidth "); log_u(ow); log_s("x"); log_u(oh); log_s(", native-res "); log_i(fs); log_s("): re-forcing now"));
    }
    if (g_cfg.prereq && fs != 1) prereq_apply("watchdog");
    if (g_true_nw && cv_nw && cv_nh && ((ow && oh) || g_win_w) && (ow != g_true_nw || oh != g_true_nh)) {   /* the game keeps r_NativeWidth at 0 (run 065): leave 0 alone, except in a window, where it is ours */
        for (j = 0; "r_NativeWidth "[j]; j++) cmd[i++] = "r_NativeWidth "[j];
        utoa_w(num, g_true_nw); for (j = 0; num[j]; j++) cmd[i++] = num[j];
        for (j = 0; "; r_NativeHeight "[j]; j++) cmd[i++] = "; r_NativeHeight "[j];
        utoa_w(num, g_true_nh); for (j = 0; num[j]; j++) cmd[i++] = num[j];
        cmd[i] = 0;
        exec_commands(cmd, "watchdog");
    }
    if (kind >= 3) mode_apply(g_cfg.mode, "watchdog");
}
/* 0.8.2 debug build: resolution probe. One "res:" line whenever any of these changes (checked at most every 100 ms from the frame
 * tick, and forced around the profile Load/Save hooks): r_Width x r_Height, r_NativeWidth x r_NativeHeight, r_Fullscreen,
 * r_FullscreenNativeRes, the renderer's native-size fields, the game window's client size and the display mode. t = ms since the first call. */
#ifdef KCDDLSS_DEBUG
static void res_probe(const char *tag, int force)
{
    static int last[12], have; static DWORD t0, tl; int v[12], i, ch = 0; DWORD now = GetTickCount(); void *c; HWND w = NULL; RECT rc; DEVMODEW dm;
    if (!t0) t0 = now;
    if (!force && now - tl < 100) return;
    tl = now;
    for (i = 0; i < 12; i++) v[i] = -1;
    if (console_ptr()) {
        if ((c = cvar_find("r_Width"))) v[0] = cvar_int(c);
        if ((c = cvar_find("r_Height"))) v[1] = cvar_int(c);
        if ((c = cvar_find("r_NativeWidth"))) v[2] = cvar_int(c);
        if ((c = cvar_find("r_NativeHeight"))) v[3] = cvar_int(c);
        if ((c = cvar_find("r_Fullscreen"))) v[4] = cvar_int(c);
        if ((c = cvar_find("r_FullscreenNativeRes"))) v[5] = cvar_int(c);
    }
    if (g_wh_base && WH(A_RENDERER)) { BYTE *r = WH(A_RENDERER); v[6] = (int)*(UINT *)(r + R_NATIVE_W); v[7] = (int)*(UINT *)(r + R_NATIVE_H); }
    EnumWindows(own_wnd_cb, (LPARAM)&w);
    if (w && GetClientRect(w, &rc)) { v[8] = (int)(rc.right - rc.left); v[9] = (int)(rc.bottom - rc.top); }
    memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm;
    if (EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm)) { v[10] = (int)dm.dmPelsWidth; v[11] = (int)dm.dmPelsHeight; }
    for (i = 0; i < 12; i++) if (v[i] != last[i]) ch = 1;
    if (!force && have && !ch) return;
    for (i = 0; i < 12; i++) last[i] = v[i];
    have = 1;
    LOG(log_s("res: t "); log_u(now - t0); log_s(" ms ["); log_s(tag); log_s("] r_Width "); log_i(v[0]); log_s("x"); log_i(v[1]); log_s(", r_Native "); log_i(v[2]); log_s("x"); log_i(v[3]);
        log_s(", fullscreen "); log_i(v[4]); log_s(", native-res "); log_i(v[5]); log_s(", renderer native "); log_i(v[6]); log_s("x"); log_i(v[7]);
        log_s(", window "); log_i(v[8]); log_s("x"); log_i(v[9]); log_s(", display mode "); log_i(v[10]); log_s("x"); log_i(v[11]));
}
#else
#define res_probe(tag, force) ((void)0)
#endif
/* live console: Bin\Win64\KCDDLSS.cmd is polled every 30 frames; its lines are executed and the file deleted */
static void cmdfile_poll(void)
{
    static WCHAR path[MAX_PATH + 40]; HANDLE h; char buf[4096]; DWORD n = 0;
    if (!path[0]) { wcat(path, MAX_PATH + 40, g_dir); wcat(path, MAX_PATH + 40, L"\\KCDDLSS.cmd"); }
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return;
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;   /* still being written: next poll */
    if (!ReadFile(h, buf, sizeof buf - 1, &n, NULL)) n = 0;
    CloseHandle(h);
    if (!DeleteFileW(path) && (!SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL) || !DeleteFileW(path))) {   /* write-protected; one that stays would run again at every poll */
        static int said; if (!said) { said = 1; LOG(log_s("exec(cmd): cannot delete KCDDLSS.cmd, not executed")); } return;
    }
    buf[n] = 0;
    exec_commands(buf, "cmd");
}
/* 0.6.5 frame tick: called from the OMSetRenderTargets hook (render thread, hundreds of times a frame, so every 64th call and at
 * most twice a second). Startup settings 6 s after the first bind if the stretch path has not run them (native boot: no stretch,
 * no dlss_frame), then the command file and the watchdog. */
/* window <-> fullscreen in the running game: another output size */
static void window_follow(void)
{
    static int last = -1; int v = in_window();
    if (last >= 0 && v != last) {
        LOG(log_s("display: now "); log_s(v ? "a window" : "fullscreen"));
        if (g_mode_ups || g_win_w) {
            void *cw = cvar_find("r_Width"), *ch = cvar_find("r_Height"); UINT w = cw ? (UINT)cvar_int(cw) : 0, h = ch ? (UINT)cvar_int(ch) : 0;
            if (!v) g_true_nw = g_true_nh = 0;        /* fullscreen: the desktop size */
            else if ((w != g_mode_rw || h != g_mode_rh) && w >= 640 && h >= 480) { g_true_nw = w; g_true_nh = h; }   /* the size picked with it */
            mode_apply(g_cfg.mode, "window");
        }
    }
    last = v;
}
static void frame_tick(void)
{
    static unsigned calls; static DWORD t0, last; DWORD now;
    if (g_bf_on != g_bf_in) return;                       /* 1.0.0: the frame-start hook does this work */
    if (!g_bf_in && (++calls & 63) != 0) return;
    now = GetTickCount();
    if (!t0) { t0 = now; return; }
    res_probe("tick", 0);
    if (!g_bf_on && g_reapply) { g_reapply = 0; mode_apply(g_cfg.mode, "resize"); }   /* else hook_beginframe does it */
    if (g_wh_base && g_startup_done) window_follow();
    if (g_wh_base) watchdog_fast();
    if (now - last < 500) return;   /* unsigned, see watchdog() */
    last = now;
    ini_owed(now);
    if (!g_wh_base) return;
    if (!g_aa_vt) aa_pin_install("tick");
    if (!g_startup_done && (int)(now - t0) >= (g_tick_ctx ? 6000 : 20000)) cvars_exec_once();   /* the context names the adapter the renderer draws on */
    if (g_startup_done && g_flipped && !g_kicked && g_dl.errs >= 3 && g_dl.frames == 0 && (int)(now - g_flip_time) > 1500 && (int)(now - g_flip_time) < 15000)   /* only for the switch at the start, not when DLSS is turned on later */ {
        g_wnd = NULL; EnumWindows(find_wnd_cb, (LPARAM)GetCurrentProcessId());
        if (g_wnd) {
            HANDLE th; g_kicked = 1; g_kick_time = now;
            PostMessageW(g_wnd, WM_SYSCOMMAND, SC_MINIMIZE, 0);
            LOG(log_s("display: stretch failing after the native-res switch: minimize/restore kick (swap chain reset)"));
            th = CreateThread(NULL, 0, kick_thread, NULL, 0, NULL);
            if (th) CloseHandle(th); else { Sleep(400); PostMessageW(g_wnd, WM_SYSCOMMAND, SC_RESTORE, 0); g_kicked = 2; }
        } else { g_kicked = 2; LOG(log_s("display: stretch failing after the native-res switch, but no window found for the kick")); }
    }
    if (g_startup_done) {
        if (g_fx_pending && fx_scan()) { g_fx_pending = 0; LOG(log_s("exec(init): post effects ready now")); fx_set("WaterRipples", 2, "init"); if (g_cfg.exec[0]) exec_commands(g_cfg.exec, "ini"); }
        cmdfile_poll(); watchdog(); dlssmode_register(); dlssmode_poll(); dlsspreset_poll(); sharp_poll(); info_poll(); gi_poll(); fg_poll();
    }
}
#if DBG
/* one-shot dump of cvars relevant to the one-frame blue tint (CHANGES row 29) */
static void cvars_dump_once(void)
{
    static int done; void *console; int i;
    static const char *names[] = { "r_ShadersAsyncCompiling", "r_ShadersAsyncActivation", "r_ColorGrading", "r_HDRRendering", "r_MotionBlur",
                                   "r_Sharpening", "r_SunShafts", "r_Flares", "r_PostProcessEffects", "r_ShadersPrecache" };
    if (done || !g_wh_base || !WH(A_CONSOLE)) return;
    console = *(void **)WH(A_CONSOLE);
    if (!console || !readable((BYTE *)console, 8) || !readable(*(BYTE **)console, 8 * 24)) return;
    done = 1;
    LOG(log_s("cvars:");
        for (i = 0; i < (int)(sizeof names / sizeof names[0]); i++) { void *cv = ((PFN_GetCVar)VT(console, 23))(console, names[i]); log_s(" "); log_s(names[i]); log_s("="); if (cv) log_i(cvar_int(cv)); else log_s("?"); });
}
#endif
static float mip_bias_now(void)
{
    BYTE *r; UINT rw = 0, nw = 0;
    if (!g_wh_base || !WH(A_RENDERER) || !g_cfg.mipbias) return 0;
    r = WH(A_RENDERER);
    rw = *(UINT *)(r + R_RENDER_W); nw = *(UINT *)(r + R_NATIVE_W);
    if (g_cfg.mode == MODE_DLAA) return g_bf_on && rw && rw == nw ? g_cfg.mipoff : 0;   /* log2(1) + offset; needs the frame-start hook to tell scene and UI apart */
    if (!rw || !nw || rw >= nw) {                            /* renderer sizes not computed yet (or native still = render): ask the cvars */
        cvars_lookup();
        rw = (UINT)cvar_int(g_cv_width); nw = (UINT)cvar_int(g_cv_native);
        if (!nw && cvar_int(g_cv_fsnative)) nw = (UINT)GetSystemMetrics(SM_CXSCREEN);
    }
    if (!rw || !nw || rw >= nw || rw < 64 || nw > 16384) return 0;
    return log2f_approx((float)rw / (float)nw) + g_cfg.mipoff;
}
