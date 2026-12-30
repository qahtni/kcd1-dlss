/* Part of kcd_dlss.c: size of the global illumination (GIFullRes). */
/* GI (SVOGI) buffer size = render size / (e_svoTI_ResScaleBase + e_svoTI_LowSpecMode / GPU count), no zero guard in the game
 * (WHGame+0x62539c). Game presets: LowSpecMode 6 / 4 / 4 / 2 / 1 (Low..Ultra) with ResScaleBase 2 = 1/8 .. 1/3: at a DLSS render
 * size that is a few hundred pixels across and shows as blocks in shaded areas. LowSpecMode above 0 also sets the shader flag
 * %_RT_SAMPLE0: cone-trace rays stop after 8 octree steps instead of 64 (CommonSVO.cfi); 0 with a full-size buffer halved the
 * frame rate on the user's PC (2026-11-15). GIFullRes on (user's choice 2026-11-15): LowSpecMode 3 + ResScaleBase 0 = 1/3 on
 * every preset, short rays kept, plus the two cone values below. A game value of LowSpecMode 0 (long rays, no preset has it) is kept: then 0 + ResScaleBase 3.
 * The game's own values are remembered (g_gi_slm/g_gi_srb) so r_DLSSGI 0 / gifull 0 can put them back. */
static int g_gi_slm = -1, g_gi_srb = -1;
/* 2.0.5: KCDVoxelGI.asi (the game's full voxel lighting, e_svoTI_IntegrationMode 1 or 2; the game itself runs 0) has its own values for the same
 * four cvars. While it runs, nothing here writes or remembers them. Asked at every call: it loads after this plugin and has an on/off key; when
 * it goes off it puts back what it found. "Off" of GIFullRes in that time is owed (g_gi_owed) and done when it stops. */
static int g_gi_owed;
static int gi_paused(void)
{
    static int last; void *cv; int p = 0;
    if (GetModuleHandleW(L"KCDVoxelGI.asi") && (cv = cvar_find("e_svoTI_IntegrationMode")) != NULL) p = cvar_int(cv) > 0;
    if (p != last) { last = p; LOG(log_s(p ? "gi: KCDVoxelGI runs, GIFullRes leaves its four settings alone" : "gi: KCDVoxelGI is off, GIFullRes has its settings back")); }
    return p;
}
/* also part of "on" (user 2026-11-15, the values from his user.cfg): e_svoTI_ConeMaxLength 16, e_svoTI_DiffuseConeWidth 32.
 * Float cvars; the game's own values are kept x1000 (-1 = never seen, then "off" leaves that cvar alone). */
#define GI_CONE_N 2
static const char *const GI_CONE_NAME[GI_CONE_N] = { "e_svoTI_ConeMaxLength", "e_svoTI_DiffuseConeWidth" };
static const int GI_CONE_WANT[GI_CONE_N] = { 16000, 32000 };
static int g_gi_cone[GI_CONE_N] = { -1, -1 };
typedef float (*PFN_GiGetF)(void *cv);
static int gi_cone_ok(void)   /* 1 = both hold the plugin's values; other values are the game's: remember them */
{
    int i, ok = 1;
    if (gi_paused()) return 1;
    for (i = 0; i < GI_CONE_N; i++) {
        void *cv = cvar_find(GI_CONE_NAME[i]); int m;
        if (!cv) continue;
        m = (int)(((PFN_GiGetF)VT(cv, 4))(cv) * 1000.0f + 0.5f);
        if (m != GI_CONE_WANT[i]) { ok = 0; if (m >= 0) g_gi_cone[i] = m; }
    }
    return ok;
}
static void gi_cone_set(int i, int milli, const char *src)   /* "name I.FFF" */
{
    char buf[64]; int k = 0, j, n = milli / 1000, f = milli % 1000; char d[12]; int dn = 0;
    for (j = 0; GI_CONE_NAME[i][j]; j++) buf[k++] = GI_CONE_NAME[i][j];
    buf[k++] = ' ';
    do { d[dn++] = (char)('0' + n % 10); n /= 10; } while (n && dn < 10);
    while (dn) buf[k++] = d[--dn];
    buf[k++] = '.'; buf[k++] = (char)('0' + f / 100); buf[k++] = (char)('0' + f / 10 % 10); buf[k++] = (char)('0' + f % 10); buf[k] = 0;
    exec_commands(buf, src);
}
static int gi_want_lsm(void) { return g_gi_slm == 0 ? 0 : 3; }
static int gi_want_rsb(void) { return g_gi_slm == 0 ? 3 : 0; }
static int gi_check(void)   /* 1 = both cvars hold the plugin's values; values that are not ours are the game's: remember them */
{
    void *lm = cvar_find("e_svoTI_LowSpecMode"), *rb = cvar_find("e_svoTI_ResScaleBase"); int a, b, wl, wr;
    if (!lm || !rb || gi_paused()) return 1;
    a = cvar_int(lm); b = cvar_int(rb);
    if (g_gi_slm < 0) { g_gi_slm = a; g_gi_srb = b; }
    else { wl = gi_want_lsm(); wr = gi_want_rsb(); if (a != wl) g_gi_slm = a; if (b != wr) g_gi_srb = b; }
    return a == gi_want_lsm() && b == gi_want_rsb();
}
static void gi_cmd2(const char *n1, int v1, const char *n2, int v2, const char *src)   /* "n1 v1; n2 v2", values 0..9 */
{
    char buf[96]; int i = 0, k;
    for (k = 0; n1[k]; k++) { buf[i++] = n1[k]; }
    buf[i++] = ' '; buf[i++] = (char)('0' + v1); buf[i++] = ';'; buf[i++] = ' ';
    for (k = 0; n2[k]; k++) { buf[i++] = n2[k]; }
    buf[i++] = ' '; buf[i++] = (char)('0' + v2); buf[i] = 0;
    exec_commands(buf, src);
}
/* the non-zero value goes first, so the sum is never 0 between the two sets */
static void gi_apply(const char *src)
{
    int i, size_ok = gi_check();
    if (!gi_cone_ok()) for (i = 0; i < GI_CONE_N; i++) gi_cone_set(i, GI_CONE_WANT[i], src);
    if (size_ok) return;
    if (gi_want_lsm()) gi_cmd2("e_svoTI_LowSpecMode", gi_want_lsm(), "e_svoTI_ResScaleBase", gi_want_rsb(), src);
    else gi_cmd2("e_svoTI_ResScaleBase", gi_want_rsb(), "e_svoTI_LowSpecMode", gi_want_lsm(), src);
}
static void gi_restore(const char *src)
{
    int i;
    if (gi_paused()) { g_gi_owed = 1; return; }
    for (i = 0; i < GI_CONE_N; i++) if (g_gi_cone[i] >= 0) gi_cone_set(i, g_gi_cone[i], src);
    if (g_gi_slm < 0 || g_gi_slm > 9 || g_gi_srb < 0 || g_gi_srb > 9 || g_gi_slm + g_gi_srb == 0) return;
    if (g_gi_srb) gi_cmd2("e_svoTI_ResScaleBase", g_gi_srb, "e_svoTI_LowSpecMode", g_gi_slm, src);
    else gi_cmd2("e_svoTI_LowSpecMode", g_gi_slm, "e_svoTI_ResScaleBase", g_gi_srb, src);
}
static void prereq_apply(const char *src)
{
    char buf[256]; int i; void *cv;
    if (g_cfg.prereq && !g_startup_done) { cv = cvar_find("r_FullscreenNativeRes"); if (cv && cvar_int(cv) == 0) g_flipped = 1; }
    if (g_cfg.prereq) { for (i = 0; PREREQ_CMDS[i] && i < 255; i++) buf[i] = PREREQ_CMDS[i]; buf[i] = 0; exec_commands(buf, src); }
    if (g_cfg.prereq && !g_aa_free) { cv = cvar_find("r_AntialiasingMode"); if (cv && cvar_int(cv) != 0) { g_aa_self = 1; ((PFN_ForceSet)VT(cv, 10))(cv, "0"); g_aa_self = 0; LOG(log_s("exec("); log_s(src); log_s("): r_AntialiasingMode now "); log_i(cvar_int(cv))); } }
    if (g_cfg.gifull) gi_apply(src);
}
static void gi_set(int on, const char *src)
{
    g_cfg.gifull = on ? 1 : 0; g_gi_owed = 0;
    LOGC(log_s("gi: GIFullRes "); log_i(g_cfg.gifull); log_s(" ("); log_s(src); log_s(")"));
    if (g_cfg.gifull) gi_apply(src); else gi_restore(src);
}
static void gi_poll(void)   /* r_DLSSGI typed in the game console */
{
    int v;
    if (g_gi_owed && !gi_paused()) { g_gi_owed = 0; gi_restore("KCDVoxelGI off"); }
    if (!g_cv_gi) return;
    v = cvar_int(g_cv_gi); if (v == g_gi_last) return;
    g_gi_last = v;
    gi_set(v, "r_DLSSGI");
}
