/* Part of kcd_dlss.c: Performance, Balanced, Quality ...: render size and mode switches. */
/* ---- 0.6.0 DLSS modes: the render resolution follows the NVIDIA factor of the mode (NGX optimal settings when the core is up, else
 * the documented factors 1.5/1.72/2.0/3.0), applied through r_Width/r_Height; the game resizes its targets, the stretch hook sees the
 * new render size and re-creates the DLSS feature with the mode's quality value. Native = the game renders at native size (no stretch). */
/* before the game is told to render smaller: does NGX really offer DLSS on the renderer's device? A GeForce GTX has the driver
 * library but no DLSS, and nvngx_dlss.dll may be missing. Until 1.1.0 this was found out after the resize. */
static void upscaler_probe(void)
{
    ID3D11Device *dev = NULL; WCHAR desc[64]; UINT vendor;
    if (!g_tick_ctx) return;
    ID3D11DeviceContext_GetDevice(g_tick_ctx, &dev);
    if (!dev) return;
    vendor = device_vendor(dev, desc, 64);
    if (vendor && vendor != 0x1414 && (g_ngx.dev != dev || !g_ngx.inited)) {
        ngx_init(dev);
        if (!g_ngx.available) { g_no_upscaler = g_ngx_dead = 1; g_dl.why = ngx_why(); LOGC(log_s("dlss: not available: "); log_s(g_dl.why); log_s(". The game stays at its native resolution")); }
    }
    ID3D11Device_Release(dev);
}
static UINT mfx_size(UINT r, UINT n) { return r * 3 < n ? (n + 2) / 3 : r; }   /* Mac: MetalFX scales by 3.0 at most, 2560 / 853 is over it */
static void aa_follow(int off);
static BOOL CALLBACK own_wnd_cb(HWND h, LPARAM lp) { DWORD pid = 0; GetWindowThreadProcessId(h, &pid); if (pid == GetCurrentProcessId() && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) { *(HWND *)lp = h; return FALSE; } return TRUE; }
/* the desktop size of the monitor the game's window is on. 0: not known, or (sure = 1) several monitors and no window yet */
static int desk_size(int *w, int *h, int sure);
/* A plain window: the game takes r_Width x r_Height as its size, so a render size there made the window shrink (until 1.1.0 DLSS never ran in one).
 * With r_NativeWidth x r_NativeHeight set the window keeps that size and the picture is scaled up to it, as in fullscreen. */
static UINT g_win_w, g_win_h;   /* what we have set there, 0 = nothing */
static int in_window(void)
{
    static void *fs, *bl; static int n; if (!n) { fs = cvar_find("r_Fullscreen"); bl = cvar_find("r_FullscreenWindow"); n = fs != NULL; }
    return fs && !cvar_int(fs) && !(bl && cvar_int(bl));
}
static int desk_size(int *w, int *h, int sure)
{
    HWND wnd = NULL; MONITORINFOEXW mi; DEVMODEW dm; const WCHAR *dev = NULL;
    memset(&mi, 0, sizeof mi); mi.cbSize = sizeof mi; memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm;
    if (GetSystemMetrics(SM_CMONITORS) > 1) {
        EnumWindows(own_wnd_cb, (LPARAM)&wnd);
        if (wnd && GetMonitorInfoW(MonitorFromWindow(wnd, MONITOR_DEFAULTTOPRIMARY), (MONITORINFO *)(void *)&mi)) dev = mi.szDevice;
        else if (sure) return 0;
    }
    if (!EnumDisplaySettingsW(dev, ENUM_REGISTRY_SETTINGS, &dm) || dm.dmPelsWidth < 640 || dm.dmPelsHeight < 480) return 0;
    *w = (int)dm.dmPelsWidth; *h = (int)dm.dmPelsHeight; return 1;
}
static int g_mode_ups;           /* the plugin set the render size for DLSS or DLAA (1), or the size is the player's own (0) */
static int g_own_w, g_own_h;     /* the player's own resolution: what my_SetLoad replaced with the desktop size, */
static int g_own_sure;            /* or (1) what the game really ran with before DLSS was switched on */
/* Mode = Auto, the setting of a new install: DLSS Performance looks fine at 4K and poor at 1080p, so the output size decides */
static int auto_pick(int w, int h) { double px = (double)w * h; return px > 20e6 ? 3 : px > 7e6 ? 0 : 2; }   /* 8K Ultra Performance, 4K Performance, below Quality */
static int auto_mode(void)
{
    int w = (int)g_true_nw, h = (int)g_true_nh; void *fs = cvar_find("r_Fullscreen"), *cw = cvar_find("r_Width"), *ch = cvar_find("r_Height");
    if (!w && !(fs && cvar_int(fs) && desk_size(&w, &h, 0))) { w = cw ? cvar_int(cw) : 0; h = ch ? cvar_int(ch) : 0; }
    return auto_pick(w, h);
}
/* BUG-29 when something else has RT_BeginFrame: stop the partial copies before the game sees the new size; hook_stretch lets them go again */
static void mode_hold(void) { if (!g_bf_on && g_orig_stretch && g_wh_base && WH(A_RENDERER)) copy_hold(WH(A_RENDERER), 1); }
static void mode_apply(int mode, const char *src)
{
    int ups, keep = 0, dw = 0, dh = 0;
    UINT nw = 0, nh = 0, rw = 0, rh = 0; char cmd[160], num[12]; const char *how = "factor table"; int i = 0, j;
    static const float factor[MODE_LAST + 1] = { 2.0f, 1.72f, 1.5f, 3.0f, 1.0f / 0.83f, 1.0f, 1.0f };   /* UltraQuality (0.7.4, user): 83 % render scale, DLSS AA with the least upscaling */
    if (mode < -1 || mode > MODE_LAST) { LOG(log_s("exec("); log_s(src); log_s("): mode: use Native, DLAA, UltraQuality, Quality, Balanced, Performance, UltraPerformance or Auto")); return; }
    if (mode == -1) { mode = auto_mode(); LOGC(log_s("mode Auto: "); log_s(MODE_NAMES[mode]); log_s(" for this screen (choose another in Settings > Graphics > Advanced)")); }
    g_cfg.mode = mode;
    if (mode != MODE_NATIVE && g_cfg.dlss && !g_no_upscaler && !g_dl.disabled) upscaler_probe();
    if (mode != MODE_NATIVE && !g_mode_ups && g_startup_done && g_true_nw && in_window()) {   /* nobody followed the window while DLSS was off: its size is r_Width now */
        void *cw = cvar_find("r_Width"), *ch = cvar_find("r_Height"); int w = cw ? cvar_int(cw) : 0, h = ch ? cvar_int(ch) : 0;
        if (w >= 640 && h >= 480) { g_true_nw = (UINT)w; g_true_nh = (UINT)h; }
    }
    if (g_true_nw >= 640 && g_true_nh >= 480) { nw = g_true_nw; nh = g_true_nh; }
    else {   /* 0.7.5: before the first upscaled frame the renderer's native fields still hold the pre-flip output = the profile's res_x/res_y,
              * which the game saves as OUR render size at exit (run073: 3840x2160 -> 1920x1080): a player whose stretch never worked would get a
              * smaller "native" every session. In fullscreen with r_FullscreenNativeRes the output is the desktop mode: read it from the
              * registry (ENUM_REGISTRY_SETTINGS = the desktop, not a temporary exclusive mode). */
        void *cvf = cvar_find("r_Fullscreen"), *cvn = cvar_find("r_FullscreenNativeRes");
        if (cvf && cvar_int(cvf) && cvn && cvar_int(cvn) && desk_size(&dw, &dh, 0)) { nw = (UINT)dw; nh = (UINT)dh; how = "factor table, desktop size"; }
        else if (g_wh_base && WH(A_RENDERER)) { BYTE *r = WH(A_RENDERER); nw = *(UINT *)(r + R_NATIVE_W); nh = *(UINT *)(r + R_NATIVE_H); }
    }
    if (nw < 640 || nh < 480 || nw > 16384 || nh > 16384) { nw = (UINT)GetSystemMetrics(SM_CXSCREEN); nh = (UINT)GetSystemMetrics(SM_CYSCREEN); }
    ups = mode != MODE_NATIVE && !g_dl.disabled && !g_no_upscaler;
    if (ups && !g_mode_ups && g_startup_done) {
        void *cw = cvar_find("r_Width"), *ch = cvar_find("r_Height"); int w = cw ? cvar_int(cw) : 0, h = ch ? cvar_int(ch) : 0;
        if (w >= 320 && h >= 200 && !g_own_w && ((UINT)w != nw || (UINT)h != nh)) { g_own_w = w; g_own_h = h; g_own_sure = 1; }
    }
    if (!ups && g_own_w && (g_own_sure || g_no_upscaler || (g_dl.disabled && !g_dl_good))) { rw = (UINT)g_own_w; rh = (UINT)g_own_h; g_own_w = g_own_h = g_own_sure = 0; how = "the player's own resolution"; }
    else if (!ups && !g_mode_ups) {   /* up to 1.1.1 this wrote the desktop size at every start: a player without DLSS who had picked a lower resolution lost it */
        void *cw = cvar_find("r_Width"), *ch = cvar_find("r_Height");
        rw = cw ? (UINT)cvar_int(cw) : 0; rh = ch ? (UINT)cvar_int(ch) : 0; keep = 1; how = "nothing to upscale: the player's resolution stays";
    }
    else if (mode == MODE_NATIVE || mode == MODE_DLAA) { rw = nw; rh = nh; how = mode == MODE_DLAA ? "DLSS at the output size" : "native"; }
    else if (g_dl.disabled || g_no_upscaler) { rw = nw; rh = nh; how = "no upscaler running: native"; }
    else {
        if (mode != 4 && g_ngx.inited && g_ngx.available) { ngx_log_optimal(nw, nh, mode, MODE_NAMES[mode], &rw, &rh); if (rw && rh) how = "NGX optimal settings"; }   /* UltraQuality: NGX has no size for it, the table's 0.83 is the point */
        if (!rw || !rh) { rw = (UINT)((float)nw / factor[mode] + 0.5f); rh = (UINT)((float)nh / factor[mode] + 0.5f); }
        if (g_mac) { rw = mfx_size(rw, nw); rh = mfx_size(rh, nh); }
    }
    if (g_dl.feature && (mode == MODE_NATIVE || g_dl.quality != mode_quality(mode))) dl_drop_feature();   /* same render size, other quality value: re-create */
    {
        UINT ow = 0, oh = 0; if (ups && in_window()) { ow = nw; oh = nh; }
        void *cn = cvar_find("r_NativeWidth"), *cm = cvar_find("r_NativeHeight");
        if (ow != g_win_w || oh != g_win_h || (ow && cn && cm && ((UINT)cvar_int(cn) != ow || (UINT)cvar_int(cm) != oh))) {   /* or the game took it away */
            for (j = 0; "r_NativeWidth "[j]; j++) cmd[i++] = "r_NativeWidth "[j];
            utoa_w(num, ow); for (j = 0; num[j]; j++) cmd[i++] = num[j];
            for (j = 0; "; r_NativeHeight "[j]; j++) cmd[i++] = "; r_NativeHeight "[j];
            utoa_w(num, oh); for (j = 0; num[j]; j++) cmd[i++] = num[j];
            cmd[i++] = ';'; cmd[i++] = ' ';
            if (keep) { cmd[i] = 0; mode_hold(); exec_commands(cmd, src); }
            g_win_w = ow; g_win_h = oh;
        }
    }
    for (j = 0; "r_Width "[j]; j++) cmd[i++] = "r_Width "[j];
    utoa_w(num, rw); for (j = 0; num[j]; j++) cmd[i++] = num[j];
    for (j = 0; "; r_Height "[j]; j++) cmd[i++] = "; r_Height "[j];
    utoa_w(num, rh); for (j = 0; num[j]; j++) cmd[i++] = num[j];
    cmd[i] = 0;
    g_mode_rw = rw; g_mode_rh = rh; g_mode_nw = nw; g_mode_nh = nh; g_mode_ups = ups;
    aa_follow(mode == MODE_NATIVE || g_no_upscaler || g_dl.disabled || !g_cfg.dlss);
    LOGC(log_s("exec("); log_s(src); log_s("): mode "); log_s(MODE_NAMES[mode]); log_s(": native "); log_u(nw); log_s("x"); log_u(nh); log_s(" -> render "); log_u(rw); log_s("x"); log_u(rh); log_s(" ("); log_s(how); log_s(")"));
    if (!keep) { mode_hold(); exec_commands(cmd, src); }
    if (!streq(src, "menu") || g_no_upscaler || g_dl.disabled) dlssmode_sync(mode);
}
