/* Part of kcd_dlss.c: game settings DLSS depends on, and the pin on the anti-aliasing. */
/* 0.6.5: what DLSS needs from the game, forced by the plugin (user 2026-11-08: "force it live with the plugin init"), so a stock
 * install works without user.cfg edits: scene at r_Width x r_Height stretched to the native back buffer, the game's TAA off (DLSS
 * replaces it; its jitter patch applies in AA mode 0), per-object motion vectors in the velocity buffer, 100 m object-MV range.
 * GIFullRes: SVOGI cone tracing at the render size instead of half of it (e_svoTI_ResScaleBase, help text "2=half res"); at
 * DLSS Performance half res would be a quarter of native, upscaled twice. The game's profile (attributes.xml) re-applies its
 * own r_AntialiasingMode / resolution after a settings-menu change: the watchdog below re-forces within ~3 s. */
static void *cvar_find(const char *name) { void *console = console_ptr(); return console ? ((PFN_GetCVar)VT(console, 23))(console, name) : NULL; }
/* 0.7.5 (BUG-1): a LIVE r_AntialiasingMode change while the game is still starting up (profile value 2/3 -> our 0 at the 6 s tick) left
 * the native-res stretch drawing nothing for seconds: black screen (run072: still nothing 2.5 s after the minimize/restore kick, then it
 * recovered by itself; the same switch at the main menu is harmless; runs whose profile already had 0 never failed) = the PostAA.cfx
 * permutation is recompiled asynchronously and the UpscaleImage draw is skipped until it is ready. So the AA mode is forced to 0 as soon
 * as the cvar exists (device creation, before the first frame) and PINNED: the int-cvar class's Set(int) (ICVar slot 7, where Set(float),
 * Set(const char*) and ForceSet all end up, FINDINGS_KCD_ICVAR.md) is hooked and every value for this one cvar becomes 0. */
typedef void (*PFN_SetInt)(void *cv, int v); typedef void (*PFN_SetFloat)(void *cv, float v); typedef void (*PFN_SetStr)(void *cv, const char *v);
static void *g_cv_aa; static void **g_aa_vt; static PFN_SetInt g_aa_orig_set; static PFN_SetFloat g_aa_orig_setf; static PFN_SetStr g_aa_orig_sets, g_aa_orig_force; static int g_aa_pin_logs;
/* All four entry points are pinned (run073): the profile's Set(const char*) reaches Set(int) by a DIRECT call, the cvar's OnChange callback
 * (0x181fbe3dc) then calls Set(int) through the vtable (our hook -> 0) but afterwards stores its own stale value into the renderer's
 * effective AA copy (0x18358fcc4) -> the cvar read 0 while the renderer ran SMAA 1TX. With the string/float/force entries pinned too the
 * value 2 never exists. */
/* With the upscaling off the game keeps its own anti-aliasing (until 1.1.0 it stayed off there too: a jagged picture, and the game's
 * Antialiasing setting did nothing). g_aa_want = what the profile or the settings page asked for last; g_aa_free = the game has it. */
static int g_aa_want = -1, g_aa_free, g_aa_self;   /* g_aa_self: the set comes from the plugin, not from the player */
static int aa_pinned(void *cv, int v, const char *how)
{
    if (cv != g_cv_aa || !g_cfg.prereq) return 0;
    if (!g_aa_self && (v != 0 || g_aa_free)) g_aa_want = v;   /* while pinned, a 0 is only our own value coming back (settings page, a profile saved by 1.1.1 or older) */
    if (v == 0 || g_aa_free) return 0;
    if (g_aa_pin_logs++ < 5) LOG(log_s("pin: r_AntialiasingMode "); log_i(v); log_s(" requested via "); log_s(how); log_s(" (profile load / settings menu): kept at 0, DLSS replaces the AA"));
    return 1;
}
static int str_to_int(const char *v) { int n = 0, neg = 0; if (!v) return 0; while (*v == ' ') v++; if (*v == '-') { neg = 1; v++; } while (*v >= '0' && *v <= '9') n = n * 10 + (*v++ - '0'); return neg ? -n : n; }
static void my_cvar_set_int(void *cv, int v) { if (aa_pinned(cv, v, "Set(int)")) v = 0; g_aa_orig_set(cv, v); }
static void my_cvar_set_float(void *cv, float v) { if (aa_pinned(cv, (int)v, "Set(float)")) { g_aa_orig_set(cv, 0); return; } g_aa_orig_setf(cv, v); }
static void my_cvar_set_str(void *cv, const char *v) { if (aa_pinned(cv, str_to_int(v), "Set(string)")) { g_aa_orig_set(cv, 0); return; } g_aa_orig_sets(cv, v); }
static void my_cvar_force(void *cv, const char *v) { if (aa_pinned(cv, str_to_int(v), "ForceSet")) { g_aa_orig_force(cv, "0"); return; } g_aa_orig_force(cv, v); }
static void aa_set(int v) { char num[12]; utoa_w(num, (unsigned)v); g_aa_self = 1; ((PFN_ForceSet)VT(g_cv_aa, 10))(g_cv_aa, num); g_aa_self = 0; }
/* off = 1: nothing upscales or does DLAA now. Only at the start of a frame: in the middle of one the game's post AA has a render target
 * on its stack that it takes down only while the mode is not 0 (BUG-1). */
static void aa_follow(int off)
{
    int v;
    if (!g_aa_vt || g_aa_vt == (void **)1 || !g_cfg.prereq || !g_bf_in || off == g_aa_free) return;
    g_aa_free = off; v = !off ? 0 : g_aa_want > 0 ? g_aa_want : 0;
    if (cvar_int(g_cv_aa) != v) aa_set(v);
    LOG(log_s(off ? "aa: no DLSS: the game's own anti-aliasing is back, r_AntialiasingMode " : "aa: DLSS does the anti-aliasing, r_AntialiasingMode "); log_i(cvar_int(g_cv_aa)));
}
static void aa_pin_install(const char *src)
{
    void **vt; int was;
    if (g_aa_vt || !g_cfg.prereq || !g_wh_base) return;
    g_cv_aa = cvar_find("r_AntialiasingMode");
    if (!g_cv_aa) return;   /* not registered yet: retried at the next device / tick */
    vt = *(void ***)g_cv_aa;
    if (!readable((BYTE *)vt, 11 * sizeof(void *)) || !vt[7] || !vt[8] || !vt[9] || !vt[10] || !table_open(&vt[7], 4 * sizeof(void *))) {
        g_aa_vt = (void **)1; LOG(log_s("pin: r_AntialiasingMode vtable not writable: no pin (the 6 s tick forces it as before)")); return;
    }
    g_aa_orig_set = (PFN_SetInt)vt[7]; g_aa_orig_setf = (PFN_SetFloat)vt[8]; g_aa_orig_sets = (PFN_SetStr)vt[9]; g_aa_orig_force = (PFN_SetStr)vt[10];
    vt[7] = (void *)my_cvar_set_int; vt[8] = (void *)my_cvar_set_float; vt[9] = (void *)my_cvar_set_str; vt[10] = (void *)my_cvar_force;
    g_aa_vt = vt;
    was = cvar_int(g_cv_aa); g_aa_want = was; g_aa_free = !g_orig_stretch || (g_cfg.mode == MODE_NATIVE && g_bf_on);   /* without the frame-start hook it could not be switched off safely later */
    if (was != 0 && !g_aa_free) aa_set(0);
    LOG(log_s("pin("); log_s(src); log_s("): r_AntialiasingMode was "); log_i(was); log_s(", now "); log_i(cvar_int(g_cv_aa));
        log_s("; Set/ForceSet of its cvar class hooked: the value stays 0 (no live AA switch at startup or on a settings Apply); renderer AA copy "); log_i(WH(A_AA_MODE) ? *(int *)WH(A_AA_MODE) : -1));
}
#define PREREQ_CMDS "r_FullscreenNativeRes 1; r_MotionVectors 1; r_MotionBlurGBufferVelocity 1"   /* 0.6.8: MaxViewDist left at the game's 32 m (user) */
/* 0.6.8: switching r_FullscreenNativeRes 0 -> 1 live in exclusive fullscreen left the screen black until the user alt-tabbed (the
 * focus loss/regain resets the swap chain; run060). If the stretch keeps failing after that switch, the plugin does the same:
 * minimize + restore its own window once. */
static int g_flipped, g_kicked; static DWORD g_flip_time, g_kick_time; static HWND g_wnd;
/* 0.7.5 (BUG-1): the restore half of the kick runs on its own thread: the frame tick stops with the render thread if the game pauses
 * while minimized (a 1080p/RTX 3080 log ended at the kick line). 2.5 s later the window state is logged and the stretch errors are
 * re-armed, so a kick that did not help shows up in the log. */
static DWORD WINAPI kick_thread(LPVOID p)
{
    (void)p;
    Sleep(400);
    PostMessageW(g_wnd, WM_SYSCOMMAND, SC_RESTORE, 0); g_kicked = 2;
    Sleep(2500);
    g_dl.errs = 0;
    LOG(log_s("display: 2.5 s after the kick: window "); log_s(IsIconic(g_wnd) ? "still minimized" : "restored"); log_s(", ");
        log_s(GetForegroundWindow() == g_wnd ? "foreground" : "NOT foreground"); log_s(", upscaled frames "); log_u(g_dl.frames);
        log_s(", stretch errors re-armed (the next failures are logged)"));
    return 0;
}
static BOOL CALLBACK find_wnd_cb(HWND h, LPARAM lp) { DWORD pid = 0; GetWindowThreadProcessId(h, &pid); if (pid == (DWORD)lp && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) { g_wnd = h; return FALSE; } return TRUE; }
