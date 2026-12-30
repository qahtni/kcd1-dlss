/* Part of kcd_dlss.c: the settings of this mod: KCDDLSS.ini, Steam Deck defaults, what is different on a Mac. */
#include "../kcd_ini.h"
#include "../kcd_ini_save.h"
/* KCDDLSS.ini next to the plugin: Key = Value per line. Defaults below. */
/* mode: -1 Auto (the game's resolution decides), else the NGX PerfQuality value (0 Performance, 1 Balanced, 2 Quality, 3 UltraPerformance, 4 UltraQuality [0.7.4: 0.83 render scale, factor table only], 5 Native = off, 6 DLAA [1.0.0: DLSS at the output size, created as PerfQuality 5]);
 * preset: 0 Transformer, 1 CNN, 2 Default, 3 one letter (preset_val) for every mode; mipoff: added to log2(render/native) (NVIDIA/AMD -1.0, Intel 0) */
static struct { int mipbias, objectmv, probe, jitter, velpatch, dlss, mode, preset, preset_val, showinfo, prereq, gifull, menurows, saveres, invfix, ripples, deckdone, fg, fgml, fgtype; float sharpness, mipoff, blur; int mblur, latefx; char exec[512]; WCHAR ngxdll[64]; }
    g_cfg = { .mipbias = 1, .objectmv = 1, .probe = 1, .jitter = 1, .velpatch = 1, .dlss = 1, .mode = -1, .prereq = 1, .gifull = 1, .menurows = 1, .saveres = 1, .invfix = 1, .ripples = 1, .mipoff = -1.0f, .blur = 1.0f, .mblur = 1, .latefx = 1 };
static int g_edge = 1;   /* hair keeps its edge in front of a blurred background (debug console: stableedge 0 | 1) */
static int g_avg = 1;    /* the blurred background is averaged over the last frames (debug console: stableavg 0 | 1) */
static int g_vdil = -1;   /* 0.8.2: VelocityDilate (-1 auto by render height, 0 off, 1..4 pixels), see the MV pass */

/* Steam Deck = the machine itself (SMBIOS: manufacturer Valve, product Jupiter = LCD or Galileo = OLED), read from the registry
 * copy Windows keeps; Wine / Proton fill the same key from /sys/class/dmi/id. Not the SteamDeck=1 environment variable: Steam
 * sets that for every game it starts in its -steamdeck mode, so also on a desktop PC running Bazzite or SteamOS (logged only). */
static int g_deck;
static void deck_detect(void)
{
    static const char K[] = "HARDWARE\\DESCRIPTION\\System\\BIOS";
    char mf[48], pn[48], ev[8]; DWORD sz;
    sz = sizeof mf; if (RegGetValueA(HKEY_LOCAL_MACHINE, K, "SystemManufacturer", RRF_RT_REG_SZ, NULL, mf, &sz) != ERROR_SUCCESS) mf[0] = 0;
    sz = sizeof pn; if (RegGetValueA(HKEY_LOCAL_MACHINE, K, "SystemProductName", RRF_RT_REG_SZ, NULL, pn, &sz) != ERROR_SUCCESS) pn[0] = 0;
    mf[sizeof mf - 1] = 0; pn[sizeof pn - 1] = 0;
    if (!GetEnvironmentVariableA("SteamDeck", ev, sizeof ev)) ev[0] = 0;
    g_deck = ci_eq(mf, "valve") && (ci_eq(pn, "jupiter") || ci_eq(pn, "galileo"));
    LOG(log_s("env: machine \""); log_s(mf); log_s("\" \""); log_s(pn); log_s("\", Steam Deck hardware "); log_s(g_deck ? "yes" : "no");
        log_s(", SteamDeck variable \""); log_s(ev); log_s("\""));
}
static void ini_save_key(const char *key, const char *lkey, const char *name);
/* First start on a Steam Deck: GIFullRes = 0 is written into the ini once, with SteamDeckDefaults = 1 as the mark that it was
 * done. After that the ini is the player's: the plugin never changes GIFullRes again (user's rule, 2026-11-16). */
static void deck_first_run(void)
{
    deck_detect();
    if (!g_deck || g_cfg.deckdone) return;
    g_cfg.gifull = 0; g_cfg.deckdone = 1;
    LOG(log_s("gi: first start on a Steam Deck: GIFullRes set to 0 in KCDDLSS.ini, once (set it to 1 there to turn the GI option on)"));
    ini_save_key("GIFullRes", "gifullres", "0"); ini_save_key("SteamDeckDefaults", "steamdeckdefaults", "1");
}
static float parse_num(const char *v) { return ini_num(v, 0); }   /* console commands: no number = 0 */
#define cfg_num ini_switch   /* ini: a number, or On / Off. "Key =" and anything else keep what is set: up to 2.0.5 they counted as 0 */
static char *cfg_word(char *v) { char *e; while (*v == ' ' || *v == '\t') v++; e = v; while (*e && *e != ' ' && *e != '\t' && *e != '\r' && *e != ';' && *e != '\n') e++; *e = 0; return v; }
static char *cfg_tight(char *v) { char *r = v, *w = v; for (; *r && *r != ';' && *r != '\r' && *r != '\n'; r++) if (*r != ' ' && *r != '\t') *w++ = *r; *w = 0; return v; }   /* "Ultra Quality", as the menu writes it, is one word */
/* DLSS mode names -> NGX PerfQuality value; -1 Auto (keep the game's resolution), -2 unknown */
static int mode_parse(const char *s)
{
    if (ci_eq(s, "auto")) return -1;
    if (ci_eq(s, "performance") || ci_eq(s, "perf") || ci_eq(s, "0")) return 0;
    if (ci_eq(s, "balanced") || ci_eq(s, "1")) return 1;
    if (ci_eq(s, "quality") || ci_eq(s, "2")) return 2;
    if (ci_eq(s, "ultraperformance") || ci_eq(s, "ultra") || ci_eq(s, "ultraperf") || ci_eq(s, "3")) return 3;
    if (ci_eq(s, "ultraquality") || ci_eq(s, "uq") || ci_eq(s, "4")) return 4;
    if (ci_eq(s, "native") || ci_eq(s, "off") || ci_eq(s, "5")) return 5;
    if (ci_eq(s, "dlaa") || ci_eq(s, "6")) return 6;
    return -2;
}
#define MODE_NATIVE 5
#define MODE_DLAA 6
#define MODE_LAST 6
static const char *MODE_NAMES[MODE_LAST + 1] = { "Performance", "Balanced", "Quality", "UltraPerformance", "UltraQuality", "Native", "DLAA" };
static int mode_quality(int m) { return m == MODE_DLAA ? 5 : m; }   /* mode -> NGX PerfQuality value */
/* render preset (nvsdk_ngx_defs.h, DLSS 310.x): Transformer = K for Native/Quality/Balanced, M for Performance, L for UltraPerformance (the
 * header's stated defaults); CNN = E, F for UltraPerformance/Native (the DLSS 3.x defaults, "deprecated" but shipped); Default = 0; or one letter E..O */
static int preset_parse(const char *s, int *val)
{
    if (ci_eq(s, "transformer") || ci_eq(s, "tf")) return 0;
    if (ci_eq(s, "cnn")) return 1;
    if (ci_eq(s, "default")) return 2;
    if (s[0] && !s[1]) { char c = s[0]; if (c >= 'a' && c <= 'z') c = (char)(c - 32); if (c >= 'E' && c <= 'O') { *val = c - 'A' + 1; return 3; } }
    return -1;
}
static int g_fg_menu, g_wine;
/* ---- Mac (CrossOver / Game Porting Toolkit, Wine on Apple Silicon) ----
 * Everything that differs there hangs on g_mac, so Windows and Linux keep their tested paths:
 *   - NGX: DXMT and D3DMetal bring their own nvngx.dll, which turns DLSS into Apple's MetalFX. It counts for every adapter, not only NVIDIA;
 *   - NGX textures go through the D3D11 setter: DXMT before 0.81 (CrossOver 26 has 0.72) does not find textures set as void* (dxmt#233);
 *   - D3D objects may live in memory Wine does not manage: VirtualQuery calls it free and VirtualProtect refuses it (mac_readable, vt_copy);
 *   - MetalFX takes a scale of at most 3.0: render sizes are rounded up;
 *   - no frame generation: it needs textures and a fence shared between D3D11 and D3D12. */
static int g_mac, g_mac_cfg = -1, g_mac_fg;   /* ini (hidden): MacMode -1 auto, 0, 1; FrameGenerationMac 1 = try it */
static volatile LONG g_probing;               /* > 0: a guarded read is running, its fault is not a crash */
static const char *g_host_sys = "", *g_host_rel = "";
static void platform_detect(void)
{
    typedef const char *(*PFN_WINE)(void); typedef void (*PFN_HOST)(const char **, const char **);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    PFN_WINE wv = nt ? (PFN_WINE)(void *)GetProcAddress(nt, "wine_get_version") : NULL;
    PFN_HOST hv = nt ? (PFN_HOST)(void *)GetProcAddress(nt, "wine_get_host_version") : NULL;
    g_wine = wv != NULL;
    if (hv) hv(&g_host_sys, &g_host_rel);
    if (!g_host_sys) g_host_sys = "";
    if (!g_host_rel) g_host_rel = "";
    g_mac = streq(g_host_sys, "Darwin");
}
static void platform_apply(void)   /* after the ini; again at the first device (a Wine that hides its host shows DXMT's module by then) */
{
    static int said;
    if (g_mac_cfg >= 0) g_mac = g_mac_cfg != 0;
    else if (!g_mac) g_mac = GetModuleHandleW(L"winemetal.dll") != NULL;
    if (said) return;
    said = g_mac;
    if (!g_mac) return;
    LOG(log_s("mac: running on macOS ("); log_s(g_host_sys); log_s(" "); log_s(g_host_rel); log_s(")"); if (g_mac_cfg == 1) log_s(", forced by MacMode"));
    if (g_cfg.fg && !g_mac_fg) { g_cfg.fg = 0; LOGC(log_s("mac: frame generation is not available on a Mac: off")); }
    { char m0[] = "mode 0"; water_command(m0); }   /* a Mac seen only now, after the ripples were hooked: see water_install */
}
static int fg_parse(const char *w) { int n = ci_eq(w, "on") ? 2 : (int)parse_num(w); return n <= 0 ? 0 : n == 1 ? 2 : n > 6 ? 6 : n; }
static void ini_path(WCHAR *path, const WCHAR *file) { path[0] = 0; wcat(path, MAX_PATH + 40, g_dir); wcat(path, MAX_PATH + 40, file); }
static void cfg_load(void)
{
    WCHAR path[MAX_PATH + 40]; DWORD err; char *buf, *next, *v, *k; int i, n_seen = 0; const char *seen[64];
    ini_path(path, L"\\KCDDLSS.ini"); next = buf = ini_load(path, &err);
    if (!buf && err != ERROR_FILE_NOT_FOUND) LOGC(log_s("config: KCDDLSS.ini cannot be read (error "); log_u(err); log_s("): using the defaults"));
    if (!buf) { LOG(log_s("config: no KCDDLSS.ini, defaults (MipBias 1, ObjectMV 1, Probe 1, Sharpness 0)")); deck_first_run(); return; }
    while (ini_next(&next, &k, &v)) {
        for (i = 0; i < n_seen && lstrcmpiA(seen[i], k); i++) { }   /* a key written twice: the first line counts, it is the one the menu saves into */
        if (i < n_seen) { LOG(log_s("config: "); log_s(k); log_s(" is in KCDDLSS.ini more than once: the first line counts")); continue; }
        if (n_seen < 64) seen[n_seen++] = k;
        if (ci_eq(k, "mipbias")) g_cfg.mipbias = (int)cfg_num(v, (float)g_cfg.mipbias);
        else if (ci_eq(k, "objectmv")) g_cfg.objectmv = (int)cfg_num(v, (float)g_cfg.objectmv);
        else if (ci_eq(k, "velocitydilate")) { g_vdil = (int)cfg_num(v, (float)g_vdil); if (g_vdil < -1) g_vdil = -1; if (g_vdil > 4) g_vdil = 4; }
        else if (ci_eq(k, "probe")) g_cfg.probe = (int)cfg_num(v, (float)g_cfg.probe);
        else if (ci_eq(k, "sharpness")) g_cfg.sharpness = cfg_num(v, g_cfg.sharpness);
        else if (ci_eq(k, "stableblur")) g_cfg.blur = cfg_num(v, g_cfg.blur);
        else if (ci_eq(k, "cleanmotionblur")) g_cfg.mblur = (int)cfg_num(v, (float)g_cfg.mblur);
        else if (ci_eq(k, "cleanscreeneffects")) g_cfg.latefx = (int)cfg_num(v, (float)g_cfg.latefx);
        else if (ci_eq(k, "smoothripples")) g_cfg.ripples = (int)cfg_num(v, (float)g_cfg.ripples);
        else if (ci_eq(k, "showinfo")) g_cfg.showinfo = cfg_num(v, (float)g_cfg.showinfo) != 0;
        else if (ci_eq(k, "jitter")) g_cfg.jitter = (int)cfg_num(v, (float)g_cfg.jitter);
        else if (ci_eq(k, "velocitypatch")) g_cfg.velpatch = (int)cfg_num(v, (float)g_cfg.velpatch);
        else if (ci_eq(k, "menurows")) g_cfg.menurows = (int)cfg_num(v, (float)g_cfg.menurows);
        else if (ci_eq(k, "saveoutputres")) g_cfg.saveres = (int)cfg_num(v, (float)g_cfg.saveres);
        else if (ci_eq(k, "dlss")) g_cfg.dlss = (int)cfg_num(v, (float)g_cfg.dlss);
        else if (ci_eq(k, "mode")) { int m = mode_parse(cfg_tight(v)); if (m != -2) g_cfg.mode = m; else LOGC(log_s("config: Mode = "); log_s(v); log_s(" is not a mode: using Auto")); }
        else if (ci_eq(k, "preset")) { int pv = 0, pk = preset_parse(cfg_word(v), &pv); if (pk >= 0) { g_cfg.preset = pk; g_cfg.preset_val = pv; } }
        else if (ci_eq(k, "mipbiasoffset")) g_cfg.mipoff = cfg_num(v, g_cfg.mipoff);
        else if (ci_eq(k, "prereq")) g_cfg.prereq = (int)cfg_num(v, (float)g_cfg.prereq);
        else if (ci_eq(k, "gifullres")) g_cfg.gifull = (int)cfg_num(v, (float)g_cfg.gifull);
        else if (ci_eq(k, "steamdeckdefaults")) g_cfg.deckdone = (int)cfg_num(v, (float)g_cfg.deckdone);
        else if (ci_eq(k, "framegeneration")) { g_cfg.fg = fg_parse(cfg_word(v)); }   /* 0 off, 2 3 4 .. 6 = 2x 3x 4x .. 6x; 1 or On = 2x */
        else if (ci_eq(k, "framegenerationtype")) { const char *w = cfg_word(v); g_cfg.fgtype = ci_eq(w, "fsr") ? 1 : ci_eq(w, "dlss") ? 2 : 0; }   /* Auto (DLSS on a GeForce RTX 40 or newer, else FSR 3), FSR, DLSS (= Auto, also on Linux) */
#ifdef KCDDLSS_DEBUG
        else if (ci_eq(k, "framegenerationmenu")) g_fg_menu = (int)cfg_num(v, (float)g_fg_menu);   /* 1 = the menu row of a GeForce RTX 50 on any card */
#endif
        else if (ci_eq(k, "macmode")) g_mac_cfg = (int)cfg_num(v, (float)g_mac_cfg);
        else if (ci_eq(k, "framegenerationmac")) g_mac_fg = (int)cfg_num(v, (float)g_mac_fg);
        else if (ci_eq(k, "framegenerationmodel")) g_cfg.fgml = (int)cfg_num(v, (float)g_cfg.fgml);   /* 0 FSR 3 (every GPU), 1 the library default (FSR 4 on Radeon RX 9000) */
        else if (ci_eq(k, "inventoryfix")) g_cfg.invfix = (int)cfg_num(v, (float)g_cfg.invfix);
        else if (ci_eq(k, "ngxdll")) { const char *w = cfg_word(v); int j = 0; while (w[j] && j < 63) { g_cfg.ngxdll[j] = (WCHAR)(unsigned char)w[j]; j++; } g_cfg.ngxdll[j] = 0; }
        else if (ci_eq(k, "exec")) { int j = 0; while (*v == ' ' || *v == '\t') v++; while (v[j] && v[j] != '\r' && j < (int)sizeof g_cfg.exec - 1) { g_cfg.exec[j] = v[j]; j++; } g_cfg.exec[j] = 0; }
    }
    ini_free(buf);
    if (!DBG) g_cfg.probe = 0;   /* the probe exists in the debug build only */
    deck_first_run();
    LOG(log_s("config: KCDDLSS.ini MipBias "); log_i(g_cfg.mipbias); log_s(", ObjectMV "); log_i(g_cfg.objectmv); log_s(", Probe "); log_i(g_cfg.probe);
        log_s(", Sharpness "); log_i((int)(g_cfg.sharpness * 100)); log_s("%, Jitter "); log_i(g_cfg.jitter); log_s(", VelocityPatch "); log_i(g_cfg.velpatch); log_s(", DLSS "); log_i(g_cfg.dlss); log_s(", MenuRows "); log_i(g_cfg.menurows);
        log_s(", Mode "); log_i(g_cfg.mode); log_s(" (-1 auto), Preset "); log_i(g_cfg.preset); log_s("/"); log_i(g_cfg.preset_val); log_s(", MipBiasOffset "); log_i((int)(g_cfg.mipoff * 1000)); log_s(" milli, Prereq "); log_i(g_cfg.prereq); log_s(", GIFullRes "); log_i(g_cfg.gifull); log_s(", InventoryFix "); log_i(g_cfg.invfix); log_s(", NgxDll \""); log_w(g_cfg.ngxdll); log_s("\", Exec \""); log_s(g_cfg.exec); log_s("\""));
}
