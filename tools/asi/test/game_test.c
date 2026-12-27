/* game_test.c: the parts that talk to the game, against a small imitation of it: console variables, the player profile, the page file.
 *   the player's own resolution survives without an upscaler and with DLSS off (M1); mode changes write the right sizes;
 *   the profile gets the output size and the player's anti-aliasing, not ours (M2); an old render size in it is repaired;
 *   the options page has a complete chain of rows in every combination; the menu's values reach the settings and the ini.
 * Cannot test: the real game, DLSS. Run: see ../test.sh. Exit code = failed checks. */
#include "../kcd_dlss.c"
static int t_fail, t_n;
static void t_out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, NULL); }
static void t_num(int x) { char b[12]; int k = 11, m = x < 0; if (m) x = -x; b[k] = 0; do { b[--k] = (char)('0' + x % 10); x /= 10; } while (x); if (m) b[--k] = '-'; t_out(b + k); }
static void t_check(int ok, const char *what, int line) { t_n++; if (!ok) { t_fail++; t_out("FAIL  game line "); t_num(line); t_out(": "); t_out(what); t_out("\n"); } }
#define T(x) t_check((x) ? 1 : 0, #x, __LINE__)
#define EQ(a, b) do { int a_ = (int)(a), b_ = (int)(b); t_check(a_ == b_, #a " == " #b, __LINE__); if (a_ != b_) { t_out("      it is "); t_num(a_); t_out("\n"); } } while (0)

/* ---- console */
typedef struct { void **vt; char name[40]; int v, writes; } Cv;
static void *cv_vt[40], *con_vt[64]; static Cv cv[64]; static int n_cv; static void **con_obj = con_vt, *con_ptr = &con_obj;
static int cv_get(Cv *c) { return c->v; }
static void cv_seti(Cv *c, int v) { c->v = v; c->writes++; }
static void cv_setf(Cv *c, float v) { cv_seti(c, (int)v); }
static void cv_sets(Cv *c, const char *v) { cv_seti(c, str_to_int(v)); }
static float cv_getf(Cv *c) { return (float)c->v; }
static int cv_type(Cv *c) { (void)c; return 1; }
static Cv *cv_new(const char *n, int v) { Cv *c = &cv[n_cv++]; int i; for (i = 0; n[i] && i < 39; i++) c->name[i] = n[i]; c->name[i] = 0; c->vt = cv_vt; c->v = v; c->writes = 0; return c; }
static Cv *cv_at(const char *n) { int i; for (i = 0; i < n_cv; i++) if (streq(cv[i].name, n)) return &cv[i]; return NULL; }
static void *con_get(void *c, const char *n) { (void)c; return cv_at(n); }
static void *con_reg(void *c, const char *n, int v, int fl, const char *h, void *cb) { (void)c; (void)fl; (void)h; (void)cb; return cv_new(n, v); }
static void con_exec(void *c, const char *s, BYTE a, BYTE b) { (void)c; (void)s; (void)a; (void)b; }
static int val(const char *n) { Cv *c = cv_at(n); return c ? c->v : -999; }
/* ---- profile */
static struct { const char *n; int v; } pr[8]; static int n_pr;
static char pr_set(void *p, const char *n, const int *v) { int i; (void)p; for (i = 0; i < n_pr; i++) if (streq(pr[i].n, n)) { pr[i].v = *v; return 1; } pr[n_pr].n = n; pr[n_pr++].v = *v; return 1; }
static char pr_get(void *p, const char *n, int *v) { int i; (void)p; for (i = 0; i < n_pr; i++) if (streq(pr[i].n, n)) { *v = pr[i].v; return 1; } return 0; }
static int pv(const char *n) { int v = -1; pr_get(NULL, n, &v); return v; }
static void pput(const char *n, int v) { pr_set(NULL, n, &v); }
static void *game_save(void *s, void *p, void *a, void *b) { int w = val("r_Width"), h = val("r_Height"), aa = val("r_AntialiasingMode"); (void)s; (void)a; (void)b; pr_set(p, "res_x", &w); pr_set(p, "res_y", &h); pr_set(p, "r_AntialiasingMode", &aa); return NULL; }
static void *game_load(void *s, void *p, void *a, void *b) { (void)s; (void)a; (void)b; (void)p; cv_at("r_Width")->v = pv("res_x"); cv_at("r_Height")->v = pv("res_y"); my_cvar_set_str(cv_at("r_AntialiasingMode"), pv("r_AntialiasingMode") == 0 ? "0" : pv("r_AntialiasingMode") == 2 ? "2" : "1"); return NULL; }
/* a new game start: the profile holds w x h and AA mode aa */
static void boot(int mode, int noups, int w, int h, int aa)
{
    n_cv = 0; cv_new("r_Width", 1280); cv_new("r_Height", 720); cv_new("r_NativeWidth", 0); cv_new("r_NativeHeight", 0); cv_new("r_Fullscreen", 1); cv_new("r_FullscreenNativeRes", 1);
    cv_new("r_AntialiasingMode", 2); cv_new("r_MotionVectors", 1); cv_new("r_MotionBlurGBufferVelocity", 1);
    g_cfg.mode = mode; g_no_upscaler = noups; g_dl.disabled = 0; g_mode_ups = 0; g_mode_rw = g_mode_rh = 0; g_own_w = g_own_h = g_own_sure = 0; g_dl.frames = g_dl_good = 0; g_bf_on = 1; g_true_nw = g_true_nh = 0; g_startup_done = 0;
    if (g_aa_vt && g_aa_vt != (void **)1) { g_aa_vt[7] = cv_seti; g_aa_vt[8] = cv_setf; g_aa_vt[9] = cv_sets; g_aa_vt[10] = cv_sets; }
    g_aa_vt = NULL; aa_pin_install("test");
    n_pr = 0; pput("res_x", w); pput("res_y", h); pput("res_fs", 1); pput("r_AntialiasingMode", aa);
    my_SetLoad(NULL, pr, NULL, NULL);
    g_startup_done = 1; g_bf_in = 1; mode_apply(mode, "ini");
}
#define Q(x) ((int)((float)(x) / 1.5f + 0.5f))
static void test_window(void)   /* DLSS in a plain window: the window keeps its size, the game renders smaller; every way in and out */
{
    int dw = 0, dh = 0; desk_size(&dw, &dh, 0);
    g_win_w = g_win_h = 0; boot(2, 0, dw, dh, 2); g_true_nw = (UINT)dw; g_true_nh = (UINT)dh; window_follow();
    EQ(val("r_NativeWidth"), 0); EQ(val("r_Width"), Q(dw));
    cv_at("r_Fullscreen")->v = 0; window_follow(); EQ(val("r_NativeWidth"), dw); EQ(val("r_NativeHeight"), dh); EQ(val("r_Width"), Q(dw)); EQ(val("r_Height"), Q(dh));
    my_SetSave(NULL, pr, NULL, NULL); EQ(pv("res_x"), dw); EQ(pv("nat_res_x"), 0);                                                         /* the profile: no trace of us */
    cv_at("r_Width")->v = 1000; cv_at("r_Height")->v = 600; watchdog_fast(); EQ(val("r_NativeWidth"), 1000); EQ(val("r_NativeHeight"), 600); EQ(val("r_Width"), Q(1000));   /* another window size */
    { int k = cv_at("r_Width")->writes; watchdog_fast(); window_follow(); EQ(cv_at("r_Width")->writes, k); }                              /* and then it is quiet */
    mode_apply(0, "menu"); EQ(val("r_NativeWidth"), 1000); EQ(val("r_Width"), 500);
    mode_apply(MODE_NATIVE, "menu"); EQ(val("r_NativeWidth"), 0); EQ(val("r_NativeHeight"), 0); EQ(val("r_Width"), 1000); EQ(val("r_Height"), 600);
    mode_apply(2, "menu"); EQ(val("r_NativeWidth"), 1000); EQ(val("r_Width"), Q(1000));
    cv_at("r_Fullscreen")->v = 1; window_follow(); EQ(val("r_NativeWidth"), 0); EQ(val("r_NativeHeight"), 0); EQ(val("r_Width"), Q(dw)); EQ(val("r_Height"), Q(dh));
    cv_at("r_Fullscreen")->v = 0; cv_at("r_Width")->v = 1000; cv_at("r_Height")->v = 600; window_follow(); EQ(val("r_NativeWidth"), 1000); EQ(val("r_Width"), Q(1000));   /* window and size in one Confirm */
    g_dl.disabled = 1; mode_apply(2, "resize"); EQ(val("r_NativeWidth"), 0); EQ(val("r_Width"), 1000); g_dl.disabled = 0;                    /* DLSS fails: the window keeps its size */
    cv_at("r_Fullscreen")->v = 1; window_follow();
}
static void test_sizes(void)
{
    int dw = 0, dh = 0; desk_size(&dw, &dh, 0); T(dw >= 640 && dh >= 480);
    /* no upscaler: the player's lower resolution stays, in the game and in the profile */
    boot(2, 1, dw - 100, dh - 80, 2); EQ(val("r_Width"), dw - 100); EQ(val("r_Height"), dh - 80); EQ(cv_at("r_Width")->writes, 0); EQ(val("r_AntialiasingMode"), 2);
    my_SetSave(NULL, pr, NULL, NULL); EQ(pv("res_x"), dw - 100); EQ(pv("r_AntialiasingMode"), 2);
    /* DLSS off: the same */
    boot(MODE_NATIVE, 0, dw - 100, dh - 80, 2); EQ(val("r_Width"), dw - 100); EQ(cv_at("r_Width")->writes, 0); EQ(val("r_AntialiasingMode"), 2);
    my_SetSave(NULL, pr, NULL, NULL); EQ(pv("res_x"), dw - 100);
    /* DLSS Performance: half of the output; the profile gets the output size and the player's anti-aliasing */
    boot(0, 0, dw, dh, 2); EQ(val("r_Width"), (dw + 1) / 2); EQ(val("r_AntialiasingMode"), 0); EQ(g_aa_want, 2);
    my_SetSave(NULL, pr, NULL, NULL); EQ(pv("res_x"), dw); EQ(pv("res_y"), dh); EQ(pv("r_AntialiasingMode"), 2);
    /* the settings page writes the 0 it reads back: the player's value is not lost */
    my_cvar_set_int(cv_at("r_AntialiasingMode"), 0); my_SetSave(NULL, pr, NULL, NULL); EQ(pv("r_AntialiasingMode"), 2);
    /* Off in the menu: output size, the game's own anti-aliasing; then the player picks a lower size and it stays */
    g_true_nw = (UINT)dw; g_true_nh = (UINT)dh; mode_apply(MODE_NATIVE, "menu"); EQ(val("r_Width"), dw); EQ(val("r_AntialiasingMode"), 2);
    cv_at("r_Width")->v = dw - 100; cv_at("r_Height")->v = dh - 80; watchdog_fast(); mode_apply(MODE_NATIVE, "menu"); EQ(val("r_Width"), dw - 100);
    my_SetSave(NULL, pr, NULL, NULL); EQ(pv("res_x"), dw - 100);
    /* and back on: DLSS Quality of the output */
    mode_apply(2, "menu"); EQ(val("r_Width"), (int)((float)dw / 1.5f + 0.5f)); EQ(val("r_AntialiasingMode"), 0);
    mode_apply(MODE_NATIVE, "menu"); EQ(val("r_Width"), dw - 100); EQ(val("r_Height"), dh - 80);   /* and off: the player's lower size again */
    /* a profile with an old render size: repaired while DLSS runs, given back when it turns out that it cannot */
    boot(2, 0, 853, 480, 2); EQ(pv("res_x"), dw); EQ(g_own_w, 853);
    n_cv = 0; boot(2, 0, 800, 600 < dh ? 600 : 480, 2); g_no_upscaler = 1; g_mode_ups = 0; mode_apply(2, "ini"); EQ(val("r_Width"), 800);
    /* DLSS fails in the middle of the game: the output size comes back */
    boot(0, 0, dw, dh, 2); g_dl.disabled = 1; mode_apply(0, "resize"); EQ(val("r_Width"), dw); my_SetSave(NULL, pr, NULL, NULL); EQ(pv("res_x"), dw);
    boot(0, 0, 1000, 600, 2); g_dl.disabled = 1; mode_apply(0, "resize"); EQ(val("r_Width"), 1000);   /* it never worked: the player's own size */
    boot(0, 0, 1000, 600, 2); g_dl.frames = 5000; g_dl_good = 1; g_dl.disabled = 1; mode_apply(0, "resize"); EQ(val("r_Width"), dw);
    /* DLAA: the output size, DLSS does the anti-aliasing */
    boot(MODE_DLAA, 0, dw - 100, dh - 80, 2); EQ(val("r_Width"), dw); EQ(val("r_AntialiasingMode"), 0);
    g_dl.feature = (void *)8; g_dl.quality = 5; g_dl_stale = 0; mode_apply(MODE_NATIVE, "menu"); EQ(g_dl_stale, 1); g_dl.feature = NULL; g_dl_stale = 0;   /* DLAA -> Off frees DLSS */
}
static void test_menu(void)
{
    boot(2, 0, 1024, 768, 2); g_cv_dlssmode = g_cv_dlsspreset = g_cv_sharp = g_cv_fg = g_cv_gi = NULL; g_cfg.sharpness = 0.3f; g_cfg.preset = 0; g_cfg.fg = 0; g_cfg.gifull = 0;
    { g_cfg.mode = -1; mode_apply(-1, "ini"); EQ(g_cfg.mode, auto_mode()); T(auto_pick(1920, 1080) == 2 && auto_pick(2560, 1440) == 2 && auto_pick(3440, 1440) == 2 && auto_pick(1280, 800) == 2 && auto_pick(3840, 2160) == 0 && auto_pick(5120, 1440) == 0 && auto_pick(7680, 4320) == 3); mode_apply(2, "ini"); }
    { char w1[] = " Ultra Quality ; note", w2[] = "Ultra Perf\r", w3[] = "Off", w4[] = "DLAA"; T(mode_parse(cfg_tight(w1)) == 4); T(mode_parse(cfg_tight(w2)) == 3); T(mode_parse(cfg_tight(w3)) == MODE_NATIVE); T(mode_parse(cfg_tight(w4)) == MODE_DLAA); }
    dlssmode_register(); EQ(val("r_DLSSMode"), 2); EQ(val("r_DLSSPreset"), 0); EQ(val("r_DLSSSharpness"), 1); EQ(val("r_DLSSFrameGen"), 0);
    cv_at("r_DLSSMode")->v = 4; dlssmode_poll(); EQ(g_cfg.mode, 0);
    cv_at("r_DLSSSharpness")->v = 3; sharp_poll(); T(g_cfg.sharpness > 0.85f && g_cfg.sharpness < 0.95f);
    cv_at("r_DLSSPreset")->v = 1; dlsspreset_poll(); EQ(g_cfg.preset, 1);
    g_cfg.mode = 3; g_cfg.sharpness = 0; g_cfg.preset = 0; cfg_load(); EQ(g_cfg.mode, 0); T(g_cfg.sharpness > 0.85f); EQ(g_cfg.preset, 1);   /* what the menu saved is read back */
    g_cfg.preset = 3; g_cfg.preset_val = 6; EQ(menu_preset(), 1); g_cfg.preset_val = 11; EQ(menu_preset(), 0);
    cv_at("r_DLSSMode")->v = 0; dlssmode_poll(); EQ(g_cfg.mode, MODE_NATIVE);
    cv_at("r_DLSSInfo")->v = 1; info_poll(); EQ(g_cfg.showinfo, 1); g_cfg.showinfo = 0; cfg_load(); EQ(g_cfg.showinfo, 1);
    g_cfg.fg = 3; cvars_resync(); EQ(val("r_DLSSFrameGen"), fg_multi() ? 3 : 2); g_cfg.fg = 0;
    /* a key twice: the first line counts */
    { WCHAR p[MAX_PATH + 40]; HANDLE h; DWORD w; static const char s[] = "Mode = DLAA\r\nmode = Balanced\r\n"; ini_path(p, L"\\KCDDLSS.ini");
      h = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); WriteFile(h, s, sizeof s - 1, &w, NULL); CloseHandle(h);
      cfg_load(); EQ(g_cfg.mode, MODE_DLAA); ini_save_key("Mode", "mode", "Quality"); cfg_load(); EQ(g_cfg.mode, 2); }
}
/* ---- the options page */
static void *pak_vt[60]; static void **pak_obj = pak_vt, *pak_ptr = &pak_obj; static char page[4096]; static SIZE_T page_n; static char got[65536]; static SIZE_T got_n;
static void *pk_open(void *p, const char *n, const char *m, unsigned f) { (void)p; (void)n; (void)m; (void)f; return page; }
static SIZE_T pk_read(void *p, void *b, SIZE_T n, void *f) { (void)p; (void)f; memcpy(b, page, n); return n; }
static SIZE_T pk_size(void *p, void *f) { (void)p; (void)f; return page_n; }
static int pk_close(void *p, void *f) { (void)p; (void)f; return 0; }
static void *xml_buf(void *s, void **ret, const char *b, SIZE_T n, BYTE r) { (void)s; (void)ret; (void)r; got_n = n < sizeof got ? n : 0; memcpy(got, b, got_n); got[got_n] = 0; return got; }
static void pg(const char *s) { while (*s) page[page_n++] = *s++; page[page_n] = 0; }
static int num_after(const char *p, const char *key) { const char *q = mem_find(p, 400, key, 0); return q ? str_to_int(q + lstrlenA(key)) : -1; }
static int has_node(int id) { char b[24], n[12]; int i, j; const char *t = "Node Id=\""; for (i = 0; t[i]; i++) b[i] = t[i]; utoa_w(n, (unsigned)id); for (j = 0; n[j]; j++) b[i++] = n[j]; b[i++] = '"'; b[i] = 0; return mem_find(got, got_n, b, 0) != NULL; }
static int page_rows(int noups, int nv, int fg, int fg34)   /* nodes on the chain between the game's rows 824 and 557; -1: broken */
{
    static int from[128], to[128]; int n = 0, i, at = 824, steps = 0, bad = 0; const char *e; void *ret = NULL;
    g_no_upscaler = noups; g_nv_seen = nv; g_fg_menu = fg34; { WCHAR p[MAX_PATH + 40]; HANDLE h; ini_path(p, L"\\" FG_DLL); if (fg) { h = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); if (h != INVALID_HANDLE_VALUE) CloseHandle(h); } else DeleteFileW(p); }
    got_n = 0; menu_xml_load(NULL, &ret, "Libs/UI/UIActions/" MENU_XML_NAME, 0);
    if (!got_n) return -2;
    for (e = got; (e = mem_find(e, got_n - (SIZE_T)(e - got), "<Edge ", 0)) != NULL; e += 6) {
        int in = num_after(e, "nodeIn=\""), out = num_after(e, "nodeOut=\"");
        if ((in >= 980 && !has_node(in)) || (out >= 980 && !has_node(out))) { bad++; t_out("      edge to a missing node "); t_num(in); t_out(" "); t_num(out); t_out("\n"); }
        if (mem_find(e, 90, "portIn=\"Call\" portOut=\"OnCall\"", 0) && n < 128) { from[n] = out; to[n++] = in; }
    }
    while (at != 557 && steps < 100) { for (i = 0; i < n && from[i] != at; i++) { } if (i == n) return -1; at = to[i]; steps++; }
    return bad || steps >= 100 ? -1 : steps - 1;
}
static void test_page(void)
{
    int i; page_n = 0; pg("<Graph>\r\n  <Nodes>\r\n"); for (i = 0; i < 12; i++) pg("    <Node Id=\"1\" Class=\"Game:Start\" pos=\"0,0,0\" flags=\"0\">\r\n      <Inputs />\r\n    </Node>\r\n");
    pg("  </Nodes>\r\n  <Edges>\r\n    <Edge nodeIn=\"557\" nodeOut=\"824\" portIn=\"Call\" portOut=\"OnCall\" enabled=\"1\" />\r\n  </Edges>\r\n</Graph>\r\n");
    pak_vt[PAK_SLOT_FOPEN] = pk_open; pak_vt[PAK_SLOT_FREAD] = pk_read; pak_vt[PAK_SLOT_FGETSIZE] = pk_size; pak_vt[PAK_SLOT_FCLOSE] = pk_close; WH(A_PCRYPAK) = (BYTE *)&pak_ptr; g_loadxml_buf = (PFN_LoadXmlBuf)xml_buf;
    EQ(page_rows(0, 1, 0, 0), 16);   /* mode 1 + 7, model 1 + 2, sharpening 1 + 4 */
    EQ(page_rows(0, 1, 1, 0), 19);   /* + frame generation 1 + off, 2x */
    EQ(page_rows(0, 1, 1, 1), 21);   /* + 3x, 4x */
    EQ(page_rows(0, 0, 1, 0), 16);   /* FSR / XeSS through OptiScaler: no model */
    EQ(page_rows(1, 0, 0, 0), 9);    /* no upscaler: the mode row with Unsupported */
    g_no_upscaler = 0;
}
/* camera cuts: n frames of steady movement, then one step */
static float t_view[16], t_projm[16];
static void cam_ride(float speed, float dt, int n) { float d[3] = { 0 }; int k; for (k = 0; k < 16; k++) g_prev_view[k] = t_view[k] = k % 5 == 0; memset(t_projm, 0, 64); t_projm[5] = 1.7f; memcpy(g_prev_proj, t_projm, 64); cam_cut(t_view, t_projm, NULL, dt); d[0] = speed * dt; while (n--) EQ(cam_cut(t_view, t_projm, d, dt), 0); }
static int cam_step(float x, float y, float z, float dt) { float d[3]; d[0] = x; d[1] = y; d[2] = z; return cam_cut(t_view, t_projm, d, dt); }
static int nv_calls; static HMODULE WINAPI nv_none(LPCSTR n) { (void)n; nv_calls++; return NULL; }
static HMODULE WINAPI nv_some(LPCSTR n) { (void)n; return (HMODULE)(ULONG_PTR)0x1000; }
static void t_nvapi(void)
{
    static const char nm[] = "nvapi64.dll", other[] = "nvapi64.dll "; void *m = NULL; g_nv.name = nm; g_nv.module = &m; g_real_gmh = nv_none;
    EQ(my_GetModuleHandleA(nm) == NULL, 1); m = (void *)(ULONG_PTR)0x2000; EQ(my_GetModuleHandleA(nm) == (HMODULE)m, 1); EQ(my_GetModuleHandleA(other) == NULL, 1); EQ(my_GetModuleHandleA(NULL) == NULL, 1);
    g_real_gmh = nv_some; EQ(my_GetModuleHandleA(nm) == (HMODULE)(ULONG_PTR)0x1000, 1);   /* NVIDIA: the real answer */
}
static void t_cuts(void)
{
    static const float DT[4] = { 0.05f, 0.033f, 0.0167f, 0.007f }; int i;
    for (i = 0; i < 4; i++) {
        float dt = DT[i];
        cam_ride(0, dt, 5); EQ(cam_step(0, 1.5f, 0, dt), 1); EQ(cam_step(0, 0, 0, dt), 0); EQ(cam_step(0, -1.5f, 0, dt), 1);   /* speakers 1.5 m apart, there and back */
        cam_ride(15, dt, 20); EQ(cam_step(0, 15 * dt, 0, dt), 0); EQ(cam_step(0, 0, 0, dt), 0);                                    /* gallop, a turn, a stop */
        cam_ride(15, dt, 20); EQ(cam_step(15 * dt, 0, 0, 0.1f), 0); EQ(cam_step(1.5f, 0, 0, dt), 0); EQ(cam_step(15 * dt, 0, 0, dt), 0);   /* a hitch: the long step comes a frame late */
        cam_ride(15, dt, 20); EQ(cam_step(1.5f, 0, 0, 0.1f), 0); EQ(cam_step(15 * dt, 0, 0, dt), 0);                               /* or at once */
        cam_ride(0, dt, 5); { float v = 0; int n; for (n = 0; n < 40; n++) { v += 9.8f * dt; EQ(cam_step(0, 0, -v * dt, dt), 0); } }   /* falling */
        cam_ride(0, dt, 5); g_prev_view[2] = 1; g_prev_view[10] = 0; EQ(cam_step(0.3f, 0, 0, dt), 0); EQ(cam_step(0, 0.5f, 0, dt), 1);     /* a mouse flick; a reverse shot */
        cam_ride(0, dt, 5); g_prev_proj[5] = 1.7f / 1.07f; EQ(cam_step(0, 0, 0, dt), 0); g_prev_proj[5] = 1.1f; EQ(cam_step(0, 0, 0, dt), 1);     /* zoom; another lens */
        cam_ride(0, dt, 5); EQ(cam_step(0, 1.5f, 0, dt), 1); g_prev_view[2] = 1; g_prev_view[10] = 0; EQ(cam_step(0, 0.5f, 0, dt), 1); g_prev_view[2] = 0; g_prev_view[10] = 1; EQ(cam_step(0, 0, 0, dt), 0);   /* one frame from another camera: both changes are cuts */
        cam_ride(0, dt, 5); EQ(cam_step(0, 1.5f, 0, dt), 1); g_prev_proj[5] = 1.1f; EQ(cam_step(0, 0, 0, dt), 1); g_prev_proj[5] = 1.7f; EQ(cam_step(0, 0, 0, dt), 0);
        cam_ride(0, dt, 5); EQ(cam_step(0, 1.5f, 0, dt), 1); EQ(cam_step(15 * dt, 0, 0, dt), 0); EQ(cam_step(15 * dt, 0, 0, dt), 0);       /* a cut to a rider: one cut only */
        cam_ride(0, dt, 5); EQ(cam_step(300, 0, 0, dt), 1);                                                                        /* fast travel */
    }
    memset(g_prev_view, 0, 64); memset(g_prev_proj, 0, 64);
}

/* asked before the upscale, the camera test gives the answer that the upscale will give, and changes nothing */
static void t_ahead(void)
{
    BYTE *ov = WH(A_POST_VIEW), *op = WH(A_POST_PROJ); int k, oh = g_have_prev; static const float at[] = { 100, 100, 100.02f, 100.04f, 102, 102, 102, 102.02f, 100, 100 }; double a[16], b[16];
    WH(A_POST_VIEW) = (BYTE *)t_view; WH(A_POST_PROJ) = (BYTE *)t_projm; for (k = 0; k < 16; k++) t_view[k] = k % 5 == 0;
    memset(t_projm, 0, 64); t_projm[0] = 1; t_projm[5] = 1.7f; t_projm[14] = -1; g_have_prev = 0; t_view[12] = -100;
    EQ(cam_ahead(t_view, t_projm), 0); get_view_proj(NULL, a, b);                               /* no frame before */
    for (k = 0; k < 10; k++) { int said; t_view[12] = -at[k]; said = cam_ahead(t_view, t_projm); EQ(cam_ahead(t_view, t_projm), said); EQ(said, k == 4 || k == 8 ? 2 : 1); g_dl.reset = 0; EQ(get_view_proj(NULL, a, b), said == 1); EQ(g_dl.reset, said == 2); }
    t_projm[5] = 0; EQ(cam_ahead(t_view, t_projm), 0);
    WH(A_POST_VIEW) = ov; WH(A_POST_PROJ) = op; g_have_prev = oh; g_dl.reset = 0; cam_lost(); memset(g_prev_view, 0, 64); memset(g_prev_proj, 0, 64);
}

/* GIFullRes next to KCDVoxelGI.asi, which has its own values for the same four cvars while e_svoTI_IntegrationMode is above 0 */
static void gi_put(int lsm, int rsb, int len, int wid) { cv_at("e_svoTI_LowSpecMode")->v = lsm; cv_at("e_svoTI_ResScaleBase")->v = rsb; cv_at("e_svoTI_ConeMaxLength")->v = len; cv_at("e_svoTI_DiffuseConeWidth")->v = wid; }
static int gi_is(int lsm, int rsb, int len, int wid) { return val("e_svoTI_LowSpecMode") == lsm && val("e_svoTI_ResScaleBase") == rsb && val("e_svoTI_ConeMaxLength") == len && val("e_svoTI_DiffuseConeWidth") == wid; }
static void t_voxelgi(void)
{
    WCHAR me[MAX_PATH]; HMODULE m; Cv *mode; void *old = cv_vt[4];
    cv_vt[4] = cv_getf; n_cv = 0; mode = cv_new("e_svoTI_IntegrationMode", 0); cv_new("e_svoTI_LowSpecMode", 4); cv_new("e_svoTI_ResScaleBase", 2); cv_new("e_svoTI_ConeMaxLength", 12); cv_new("e_svoTI_DiffuseConeWidth", 24);
    g_cv_gi = NULL; g_gi_slm = g_gi_srb = g_gi_cone[0] = g_gi_cone[1] = -1;
    gi_set(1, "test"); T(gi_is(3, 0, 16, 32)); EQ(g_gi_slm, 4); EQ(g_gi_srb, 2); EQ(g_gi_cone[0], 12000); EQ(g_gi_cone[1], 24000);
    mode->v = 2; gi_put(2, 0, 25, 12); gi_apply("test"); T(gi_is(3, 0, 16, 32));                                    /* mode 2 without that plugin: as always */
    gi_put(4, 2, 12, 24); gi_apply("test"); T(gi_is(3, 0, 16, 32));                                                 /* the game's own again */
    GetModuleFileNameW(NULL, me, MAX_PATH); T(CopyFileW(me, L"KCDVoxelGI.asi", FALSE)); m = LoadLibraryExW(L"KCDVoxelGI.asi", NULL, DONT_RESOLVE_DLL_REFERENCES); T(m != NULL);
    mode->v = 0; gi_put(4, 2, 12, 24); gi_apply("test"); T(gi_is(3, 0, 16, 32));                                    /* loaded but off: as always */
    gi_put(2, 0, 25, 12); mode->v = 2; T(gi_check() && gi_cone_ok()); gi_apply("test"); T(gi_is(2, 0, 25, 12));     /* on: its values stay ... */
    EQ(g_gi_slm, 4); EQ(g_gi_srb, 2); EQ(g_gi_cone[0], 12000); EQ(g_gi_cone[1], 24000);                             /* ... and are not taken for the game's */
    mode->v = 1; gi_apply("test"); T(gi_is(2, 0, 25, 12));
    gi_put(3, 0, 16, 32); mode->v = 0; T(gi_check() && gi_cone_ok()); gi_put(4, 2, 12, 24); T(!gi_check()); gi_apply("test"); T(gi_is(3, 0, 16, 32));   /* off: ours are back, and are kept again */
    gi_put(2, 0, 25, 12); mode->v = 2; gi_set(0, "test"); gi_poll(); T(gi_is(2, 0, 25, 12));                        /* GIFullRes off while it runs: owed */
    gi_put(3, 0, 16, 32); mode->v = 0; gi_poll(); T(gi_is(4, 2, 12, 24));                                           /* it puts ours back: the game's own follow */
    gi_put(5, 1, 9, 9); gi_poll(); T(gi_is(5, 1, 9, 9));                                                            /* once */
    mode->v = 2; gi_set(0, "test"); gi_set(1, "test"); mode->v = 0; gi_poll(); T(gi_is(5, 1, 9, 9)); gi_apply("test"); T(gi_is(3, 0, 16, 32));   /* off and on again meanwhile: nothing owed */
    if (m) FreeLibrary(m); DeleteFileW(L"KCDVoxelGI.asi"); gi_set(0, "test"); cv_vt[4] = old;
}
void game_entry(void)
{
    static BYTE renderer[0x10000]; int i;
    InitializeCriticalSection(&g_log_cs); GetCurrentDirectoryW(MAX_PATH, g_dir);
    for (i = 0; i < 40; i++) cv_vt[i] = cv_get; for (i = 0; i < 64; i++) con_vt[i] = con_get;
    cv_vt[2] = cv_get; cv_vt[7] = cv_seti; cv_vt[8] = cv_setf; cv_vt[9] = cv_sets; cv_vt[10] = cv_sets; cv_vt[14] = cv_type; con_vt[CON_SLOT_REGISTERINT] = con_reg; con_vt[23] = con_get; con_vt[35] = con_exec;
    g_wh_base = renderer; WH(A_CONSOLE) = (BYTE *)&con_ptr; WH(A_RENDERER) = renderer; WH(A_FN_ATTR_SETI) = (BYTE *)pr_set; WH(A_FN_ATTR_GETI) = (BYTE *)pr_get;
    g_orig_setload = game_load; g_orig_setsave = game_save; g_cfg.prereq = 1; g_cfg.dlss = 1; g_cfg.gifull = 0; g_cfg.menurows = 1;
    test_sizes(); test_window(); test_menu(); test_page(); t_cuts(); t_ahead(); t_nvapi(); t_voxelgi();
    t_out(t_fail ? "FAIL  game test: " : "ok    game test: "); t_num(t_n - t_fail); t_out(" checks passed"); if (t_fail) t_out(" (some FAILED, see above)"); t_out("\n");
    ExitProcess((UINT)t_fail);
}
