/* KCD DLSS - ASI plugin for Kingdom Come: Deliverance (KCD1). Prototype, milestone 1 (M0):
 *   load, catch the game's D3D11 device, initialise NVIDIA NGX on it, log the DLSS capability check,
 *   compute the optimal render sizes, create and release one DLSS feature. Nothing else is changed.
 *
 * Rules (same as the grass fix): no game file is changed; no C runtime, only kernel32/advapi32;
 * everything unexpected = log it and do nothing; one log file next to the plugin.
 *
 * NGX access: the NGX core (nvngx.dll / _nvngx.dll, or OptiScaler's drop-in) is loaded at run time
 * and its plain C exports are used. Parameters are set through the NVSDK_NGX_Parameter C++ object,
 * whose vtable has MSVC's layout: adjacent overloads in REVERSE declaration order (verified in
 * Crysis 3 Remastered's statically linked NGX code, see WORKING_NOTES.md "Build route").
 */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include "sig.h"
#include "water/water.h"
#include "addr_sig.h"   /* run-time address table (gen_addr.py, ADDR_CONTRACT.md) */

#ifdef KCDDLSS_DEBUG
#define DBG 1
#define BUILD_TAG " [debug build]"
#else
#define DBG 0   /* release build: diagnostics (probe, NGX chatter, post-effect tracing) compiled out, console gets the bare minimum */
#define BUILD_TAG ""
#endif
#define PLUGIN_VERSION "2.0.5"
#define PLUGIN_TITLE "KCD DLSS " PLUGIN_VERSION BUILD_TAG
#define NGX_VERSION_API 0x15u
#define NGX_ENGINE_TYPE_CUSTOM 0
#define NGX_FEATURE_SUPERSAMPLING 1
#define NGX_PROJECT_ID "7d3c0e9a-6b4f-4c1e-9f2a-3c5d7e9f1b2d"   /* stable UUID (hex only, NGX validates it) */

/* ---- tiny runtime ---- */
void *memcpy(void *d, const void *s, size_t n) { BYTE *a = d; const BYTE *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, size_t n) { BYTE *a = d; while (n--) *a++ = (BYTE)c; return d; }
static int streq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static __attribute__((unused)) int strieq_w(const WCHAR *a, const WCHAR *b)
{
    for (;; a++, b++) {
        WCHAR x = *a, y = *b;
        if (x >= L'A' && x <= L'Z') x += 32;
        if (y >= L'A' && y <= L'Z') y += 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
}
static DWORD wlen(const WCHAR *s) { DWORD n = 0; while (s[n]) n++; return n; }
static void wcat(WCHAR *d, DWORD cap, const WCHAR *s) { DWORD n = wlen(d); while (*s && n < cap - 1) d[n++] = *s++; d[n] = 0; }

/* ---- log ---- */
static WCHAR g_log_path[MAX_PATH + 8];
static WCHAR g_log_prev[MAX_PATH + 16];   /* 0.7.1: the previous run's log survives as KCDDLSS.prev.log (crash forensics) */
static WCHAR g_dir[MAX_PATH + 8];          /* folder of the plugin (Bin\Win64), no trailing slash */
/* KCDDLSS.ini next to the plugin: Key = Value per line. Defaults below. */
/* mode: -1 Auto (the game's resolution decides), else the NGX PerfQuality value (0 Performance, 1 Balanced, 2 Quality, 3 UltraPerformance, 4 UltraQuality [0.7.4: 0.83 render scale, factor table only], 5 Native = off, 6 DLAA [1.0.0: DLSS at the output size, created as PerfQuality 5]);
 * preset: 0 Transformer, 1 CNN, 2 Default, 3 one letter (preset_val) for every mode; mipoff: added to log2(render/native) (NVIDIA/AMD -1.0, Intel 0) */
static struct { int mipbias, objectmv, probe, jitter, velpatch, dlss, mode, preset, preset_val, showinfo, prereq, gifull, menurows, saveres, invfix, ripples, deckdone, fg, fgml, fgtype; float sharpness, mipoff, blur; int mblur; char exec[512]; WCHAR ngxdll[64]; }
    g_cfg = { .mipbias = 1, .objectmv = 1, .probe = 1, .jitter = 1, .velpatch = 1, .dlss = 1, .mode = -1, .prereq = 1, .gifull = 1, .menurows = 1, .saveres = 1, .invfix = 1, .ripples = 1, .mipoff = -1.0f, .blur = 1.0f, .mblur = 1 };
static int g_log_open;
static int g_edge = 1;   /* hair keeps its edge in front of a blurred background (debug console: stableedge 0 | 1) */
static int g_avg = 1;    /* the blurred background is averaged over the last frames (debug console: stableavg 0 | 1) */
static int g_vdil = -1;   /* 0.8.2: VelocityDilate (-1 auto by render height, 0 off, 1..4 pixels), see the MV pass */
static int g_log_temp;   /* 0.8.1: the log went to %TEMP% because the plugin folder is not writable */
static char g_line[600];
static DWORD g_len;
static int g_to_console;   /* set by LOGC: this line is also printed in the game console (ILog, "[KCDDLSS] " prefix) */
static CRITICAL_SECTION g_log_cs;

static void log_s(const char *s) { while (*s && g_len < sizeof g_line - 2) g_line[g_len++] = *s++; }
static void log_x(ULONG_PTR v)
{
    char t[16]; int i = 0;
    do { t[i++] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v);
    log_s("0x");
    while (i && g_len < sizeof g_line - 2) g_line[g_len++] = t[--i];
}
static void log_u(DWORD v)
{
    char t[10]; int i = 0;
    do { t[i++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (i && g_len < sizeof g_line - 2) g_line[g_len++] = t[--i];
}
static void log_i(int v) { if (v < 0) { log_s("-"); v = -v; } log_u((DWORD)v); }
static int path_user(const WCHAR *s)   /* s is at "\\Users\\", "\\home\\" or "\\run\\media\\" (the last two: Wine's Z:): length of that part, the next one is somebody's name */
{
    static const char *const d[3] = { "/users/", "/home/", "/run/media/" }; int i, j;
    for (i = 0; i < 3; i++) {
        for (j = 0; d[i][j]; j++) { WCHAR c = s[j]; if (c == '\\') c = '/'; else if (c >= 'A' && c <= 'Z') c += 32; if (c != (WCHAR)d[i][j]) break; }
        if (!d[i][j]) return j;
    }
    return 0;
}
static void log_w(const WCHAR *s)   /* players post this log: the name in "C:\Users\NAME" becomes * */
{
    int k = 0, n;
    while (*s && g_len < sizeof g_line - 2) {
        if (!k && (*s == '\\' || *s == '/') && (n = path_user(s)) != 0) k = n;
        g_line[g_len++] = (*s < 128) ? (char)*s : '?'; s++;
        if (k && !--k && *s) { while (*s && *s != '\\' && *s != '/') s++; if (g_len < sizeof g_line - 2) g_line[g_len++] = '*'; }
    }
}
static void game_log(const char *line, int len);
static void log_end(void)
{
    HANDLE h; DWORD w;
    g_line[g_len++] = '\r'; g_line[g_len++] = '\n';
    if (g_log_path[0]) {
        if (!g_log_open) {
            int k = 0, dot = -1;
            while (g_log_path[k] && k < MAX_PATH) { g_log_prev[k] = g_log_path[k]; if (g_log_path[k] == L'.') dot = k; k++; }
            if (dot < 0) dot = k;
            { const WCHAR *ext = L".prev.log"; int j = 0; while (ext[j]) g_log_prev[dot + j] = ext[j], j++; g_log_prev[dot + j] = 0; }
            MoveFileExW(g_log_path, g_log_prev, MOVEFILE_REPLACE_EXISTING);
        }
        h = CreateFileW(g_log_path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                        g_log_open ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE && !g_log_open && !g_log_temp) {   /* 0.8.1: Bin\Win64 not writable -> %TEMP%\KCDDLSS.log */
            DWORD tn = GetTempPathW(MAX_PATH - 16, g_log_path);
            g_log_temp = 1;
            if (tn && tn < MAX_PATH - 16) { wcat(g_log_path, MAX_PATH, L"KCDDLSS.log"); h = CreateFileW(g_log_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); }
            else g_log_path[0] = 0;
        }
        if (h != INVALID_HANDLE_VALUE) {
            g_log_open = 1;
            SetFilePointer(h, 0, NULL, FILE_END);
            { SYSTEMTIME t; char at[13]; GetLocalTime(&t);
              at[0] = (char)('0' + t.wHour / 10); at[1] = (char)('0' + t.wHour % 10); at[2] = at[5] = ':'; at[3] = (char)('0' + t.wMinute / 10); at[4] = (char)('0' + t.wMinute % 10);
              at[6] = (char)('0' + t.wSecond / 10); at[7] = (char)('0' + t.wSecond % 10); at[8] = '.'; at[9] = (char)('0' + t.wMilliseconds / 100); at[10] = (char)('0' + t.wMilliseconds / 10 % 10); at[11] = (char)('0' + t.wMilliseconds % 10); at[12] = ' ';
              WriteFile(h, at, sizeof at, &w, NULL); }
            WriteFile(h, g_line, g_len, &w, NULL);
            CloseHandle(h);
        }
    }
    if (g_to_console) game_log(g_line, g_len - 2);
    g_to_console = 0;
    g_len = 0;
}
static void log_init(HINSTANCE self)
{
    DWORD n = GetModuleFileNameW(self, g_log_path, MAX_PATH), i, slash = 0;
    if (!n || n >= MAX_PATH) { g_log_path[0] = 0; return; }
    for (i = 0; i < n; i++) if (g_log_path[i] == L'\\' || g_log_path[i] == L'/') slash = i;
    memcpy(g_dir, g_log_path, slash * sizeof(WCHAR)); g_dir[slash] = 0;
    for (i = n; i > slash; i--) if (g_log_path[i - 1] == L'.') { n = i - 1; break; }
    g_log_path[n] = L'.'; g_log_path[n + 1] = L'l'; g_log_path[n + 2] = L'o'; g_log_path[n + 3] = L'g'; g_log_path[n + 4] = 0;
}
/* LOG: KCDDLSS.log only. LOGC: also the game console + kcd.log (0.7.3: the bare minimum: title, mode/preset changes, CreateFeature,
 * failures). DLOG: debug build only (diagnostics). */
#define LOG(...) do { EnterCriticalSection(&g_log_cs); __VA_ARGS__; log_end(); LeaveCriticalSection(&g_log_cs); } while (0)
#define LOGC(...) do { EnterCriticalSection(&g_log_cs); g_to_console = 1; __VA_ARGS__; log_end(); LeaveCriticalSection(&g_log_cs); } while (0)
#if DBG
#define DLOG(...) LOG(__VA_ARGS__)
#else
#define DLOG(...) do { } while (0)
#endif

static int ci_eq(const char *a, const char *b)   /* case-insensitive key compare, b is the lowercase key */
{
    for (; *a && *b; a++, b++) { char c = *a; if (c >= 'A' && c <= 'Z') c += 32; if (c != *b) return 0; }
    return *a == 0 && *b == 0;
}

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
static float parse_num(const char *v)
{
    float r = 0, f = 0.1f; int neg = 0;
    while (*v == ' ' || *v == '\t') v++;
    if (*v == '-') { neg = 1; v++; }
    while (*v >= '0' && *v <= '9') { r = r * 10 + (*v - '0'); v++; }
    if (*v == '.') { v++; while (*v >= '0' && *v <= '9') { r += (*v - '0') * f; f *= 0.1f; v++; } }
    return neg ? -r : r;
}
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
static char *ini_read(DWORD *n, DWORD *err)   /* the whole KCDDLSS.ini plus a zero; free with VirtualFree. NULL: *err says why */
{
    WCHAR path[MAX_PATH + 40]; HANDLE h; DWORD size; char *buf; int ok;
    *n = 0; *err = 0; ini_path(path, L"\\KCDDLSS.ini");
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { *err = GetLastError(); return NULL; }
    size = GetFileSize(h, NULL);
    if (size > (1u << 20)) { CloseHandle(h); *err = ERROR_FILE_TOO_LARGE; return NULL; }
    buf = VirtualAlloc(NULL, (SIZE_T)size + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);   /* zero-filled */
    ok = buf && ReadFile(h, buf, size, n, NULL) && *n == size;
    if (!ok) { *err = GetLastError(); if (!*err) *err = ERROR_READ_FAULT; if (buf) VirtualFree(buf, 0, MEM_RELEASE); buf = NULL; *n = 0; }
    CloseHandle(h);
    return buf;
}
static void cfg_load(void)
{
    DWORD n = 0, err; char *buf = ini_read(&n, &err), *line, *end, *eq, *v, *k; int i, n_seen = 0; const char *seen[64];
    if (!buf && err != ERROR_FILE_NOT_FOUND) LOGC(log_s("config: KCDDLSS.ini cannot be read (error "); log_u(err); log_s("): using the defaults"));
    if (!buf) { LOG(log_s("config: no KCDDLSS.ini, defaults (MipBias 1, ObjectMV 1, Probe 1, Sharpness 0)")); deck_first_run(); return; }
    for (line = buf + (n >= 3 && (BYTE)buf[0] == 0xef && (BYTE)buf[1] == 0xbb && (BYTE)buf[2] == 0xbf ? 3 : 0); *line; line = end) {
        end = line; while (*end && *end != '\n') end++;
        if (*end) *end++ = 0;
        k = line; while (*k == ' ' || *k == '\t') k++;
        if (*k == ';' || *k == '#' || *k == '[' || *k == 0 || *k == '\r') continue;
        eq = k; while (*eq && *eq != '=') eq++;
        if (!*eq) continue;
        v = eq + 1; i = (int)(eq - k); while (i > 0 && (k[i - 1] == ' ' || k[i - 1] == '\t')) i--; k[i] = 0;
        for (i = 0; i < n_seen && lstrcmpiA(seen[i], k); i++) { }   /* a key written twice: the first line counts, it is the one the menu saves into */
        if (i < n_seen) { LOG(log_s("config: "); log_s(k); log_s(" is in KCDDLSS.ini more than once: the first line counts")); continue; }
        if (n_seen < 64) seen[n_seen++] = k;
        if (ci_eq(k, "mipbias")) g_cfg.mipbias = (int)parse_num(v);
        else if (ci_eq(k, "objectmv")) g_cfg.objectmv = (int)parse_num(v);
        else if (ci_eq(k, "velocitydilate")) { g_vdil = (int)parse_num(v); if (g_vdil < -1) g_vdil = -1; if (g_vdil > 4) g_vdil = 4; }
        else if (ci_eq(k, "probe")) g_cfg.probe = (int)parse_num(v);
        else if (ci_eq(k, "sharpness")) g_cfg.sharpness = parse_num(v);
        else if (ci_eq(k, "stableblur")) g_cfg.blur = parse_num(v);
        else if (ci_eq(k, "cleanmotionblur")) g_cfg.mblur = (int)parse_num(v);
        else if (ci_eq(k, "smoothripples")) g_cfg.ripples = (int)parse_num(v);
        else if (ci_eq(k, "showinfo")) g_cfg.showinfo = parse_num(v) != 0;
        else if (ci_eq(k, "jitter")) g_cfg.jitter = (int)parse_num(v);
        else if (ci_eq(k, "velocitypatch")) g_cfg.velpatch = (int)parse_num(v);
        else if (ci_eq(k, "menurows")) g_cfg.menurows = (int)parse_num(v);
        else if (ci_eq(k, "saveoutputres")) g_cfg.saveres = (int)parse_num(v);
        else if (ci_eq(k, "dlss")) g_cfg.dlss = (int)parse_num(v);
        else if (ci_eq(k, "mode")) { int m = mode_parse(cfg_tight(v)); if (m != -2) g_cfg.mode = m; else LOGC(log_s("config: Mode = "); log_s(v); log_s(" is not a mode: using Auto")); }
        else if (ci_eq(k, "preset")) { int pv = 0, pk = preset_parse(cfg_word(v), &pv); if (pk >= 0) { g_cfg.preset = pk; g_cfg.preset_val = pv; } }
        else if (ci_eq(k, "mipbiasoffset")) g_cfg.mipoff = parse_num(v);
        else if (ci_eq(k, "prereq")) g_cfg.prereq = (int)parse_num(v);
        else if (ci_eq(k, "gifullres")) g_cfg.gifull = (int)parse_num(v);
        else if (ci_eq(k, "steamdeckdefaults")) g_cfg.deckdone = (int)parse_num(v);
        else if (ci_eq(k, "framegeneration")) { g_cfg.fg = fg_parse(cfg_word(v)); }   /* 0 off, 2 3 4 .. 6 = 2x 3x 4x .. 6x; 1 or On = 2x */
        else if (ci_eq(k, "framegenerationtype")) { const char *w = cfg_word(v); g_cfg.fgtype = ci_eq(w, "fsr") ? 1 : ci_eq(w, "dlss") ? 2 : 0; }   /* Auto (DLSS on a GeForce RTX 40 or newer, else FSR 3), FSR, DLSS (= Auto, also on Linux) */
#ifdef KCDDLSS_DEBUG
        else if (ci_eq(k, "framegenerationmenu")) g_fg_menu = (int)parse_num(v);   /* 1 = the menu row of a GeForce RTX 50 on any card */
#endif
        else if (ci_eq(k, "macmode")) g_mac_cfg = (int)parse_num(v);
        else if (ci_eq(k, "framegenerationmac")) g_mac_fg = (int)parse_num(v);
        else if (ci_eq(k, "framegenerationmodel")) g_cfg.fgml = (int)parse_num(v);   /* 0 FSR 3 (every GPU), 1 the library default (FSR 4 on Radeon RX 9000) */
        else if (ci_eq(k, "inventoryfix")) g_cfg.invfix = (int)parse_num(v);
        else if (ci_eq(k, "ngxdll")) { const char *w = cfg_word(v); int j = 0; while (w[j] && j < 63) { g_cfg.ngxdll[j] = (WCHAR)(unsigned char)w[j]; j++; } g_cfg.ngxdll[j] = 0; }
        else if (ci_eq(k, "exec")) { int j = 0; while (*v == ' ' || *v == '\t') v++; while (v[j] && v[j] != '\r' && j < (int)sizeof g_cfg.exec - 1) { g_cfg.exec[j] = v[j]; j++; } g_cfg.exec[j] = 0; }
    }
    VirtualFree(buf, 0, MEM_RELEASE);
    if (!DBG) g_cfg.probe = 0;   /* the probe exists in the debug build only */
    deck_first_run();
    LOG(log_s("config: KCDDLSS.ini MipBias "); log_i(g_cfg.mipbias); log_s(", ObjectMV "); log_i(g_cfg.objectmv); log_s(", Probe "); log_i(g_cfg.probe);
        log_s(", Sharpness "); log_i((int)(g_cfg.sharpness * 100)); log_s("%, Jitter "); log_i(g_cfg.jitter); log_s(", VelocityPatch "); log_i(g_cfg.velpatch); log_s(", DLSS "); log_i(g_cfg.dlss); log_s(", MenuRows "); log_i(g_cfg.menurows);
        log_s(", Mode "); log_i(g_cfg.mode); log_s(" (-1 auto), Preset "); log_i(g_cfg.preset); log_s("/"); log_i(g_cfg.preset_val); log_s(", MipBiasOffset "); log_i((int)(g_cfg.mipoff * 1000)); log_s(" milli, Prereq "); log_i(g_cfg.prereq); log_s(", GIFullRes "); log_i(g_cfg.gifull); log_s(", InventoryFix "); log_i(g_cfg.invfix); log_s(", NgxDll \""); log_w(g_cfg.ngxdll); log_s("\", Exec \""); log_s(g_cfg.exec); log_s("\""));
}

/* ---- NGX ABI (plain C view of nvsdk_ngx.h / nvsdk_ngx_params.h) ---- */
typedef struct NGX_Parameter NGX_Parameter;      /* opaque C++ object; first qword = vtable */
typedef struct NGX_Handle NGX_Handle;
typedef unsigned int NGX_Result;
#define NGX_OK 1u

typedef struct { const WCHAR *const *Path; unsigned int Length; } NGX_PathListInfo;
typedef void (*NGX_AppLogCallback)(const char *message, int level, int component);
typedef struct { NGX_AppLogCallback LoggingCallback; int MinimumLoggingLevel; unsigned char DisableOtherLoggingSinks; } NGX_LoggingInfo;
typedef struct { NGX_PathListInfo PathListInfo; void *InternalData; NGX_LoggingInfo LoggingInfo; } NGX_FeatureCommonInfo;

typedef NGX_Result (*PFN_D3D11_Init_ProjectID)(const char *id, int engine, const char *ver, const WCHAR *appData,
                                               ID3D11Device *dev, unsigned int sdkVer, const NGX_FeatureCommonInfo *info);
typedef NGX_Result (*PFN_D3D11_Init_Ext)(unsigned long long appId, const WCHAR *appData, ID3D11Device *dev,
                                         unsigned int sdkVer, const NGX_FeatureCommonInfo *info);
typedef NGX_Result (*PFN_D3D11_Shutdown1)(ID3D11Device *dev);
typedef NGX_Result (*PFN_D3D11_Params)(NGX_Parameter **out);
typedef NGX_Result (*PFN_D3D11_DestroyParameters)(NGX_Parameter *p);
typedef NGX_Result (*PFN_D3D11_CreateFeature)(ID3D11DeviceContext *ctx, int feature, NGX_Parameter *p, NGX_Handle **out);
typedef NGX_Result (*PFN_D3D11_ReleaseFeature)(NGX_Handle *h);
typedef NGX_Result (*PFN_D3D11_EvaluateFeature)(ID3D11DeviceContext *ctx, const NGX_Handle *h, const NGX_Parameter *p, void *cb);
typedef NGX_Result (*PFN_OptimalSettingsCallback)(NGX_Parameter *p);

/* vtable of NVSDK_NGX_Parameter, MSVC layout (overload groups reversed) */
enum {
    VT_SET_VOIDP = 0, VT_SET_D3D12 = 1, VT_SET_D3D11 = 2, VT_SET_INT = 3, VT_SET_UINT = 4, VT_SET_DOUBLE = 5, VT_SET_FLOAT = 6, VT_SET_ULL = 7,
    VT_GET_VOIDP = 8, VT_GET_D3D12 = 9, VT_GET_D3D11 = 10, VT_GET_INT = 11, VT_GET_UINT = 12, VT_GET_DOUBLE = 13, VT_GET_FLOAT = 14, VT_GET_ULL = 15,
    VT_RESET = 16
};
typedef void (*VT_SetU)(NGX_Parameter *, const char *, unsigned int);
typedef void (*VT_SetI)(NGX_Parameter *, const char *, int);
typedef void (*VT_SetF)(NGX_Parameter *, const char *, float);
typedef void (*VT_SetP)(NGX_Parameter *, const char *, void *);
typedef NGX_Result (*VT_GetU)(NGX_Parameter *, const char *, unsigned int *);
typedef NGX_Result (*VT_GetI)(NGX_Parameter *, const char *, int *);
typedef NGX_Result (*VT_GetF)(NGX_Parameter *, const char *, float *);
typedef NGX_Result (*VT_GetP)(NGX_Parameter *, const char *, void **);
#define VT(p, i) ((void **)*(void **)(p))[i]
static void p_set_u(NGX_Parameter *p, const char *n, unsigned int v) { ((VT_SetU)VT(p, VT_SET_UINT))(p, n, v); }
static void p_set_i(NGX_Parameter *p, const char *n, int v) { ((VT_SetI)VT(p, VT_SET_INT))(p, n, v); }
static void p_set_f(NGX_Parameter *p, const char *n, float v) { ((VT_SetF)VT(p, VT_SET_FLOAT))(p, n, v); }
static void p_set_res(NGX_Parameter *p, const char *n, ID3D11Resource *v) { ((VT_SetP)VT(p, g_mac ? VT_SET_D3D11 : VT_SET_VOIDP))(p, n, v); }   /* the same as NVIDIA's SetD3d11Resource helper on a Mac */
static NGX_Result p_get_u(NGX_Parameter *p, const char *n, unsigned int *v) { return ((VT_GetU)VT(p, VT_GET_UINT))(p, n, v); }
static NGX_Result p_get_i(NGX_Parameter *p, const char *n, int *v) { return ((VT_GetI)VT(p, VT_GET_INT))(p, n, v); }
static NGX_Result p_get_f(NGX_Parameter *p, const char *n, float *v) { return ((VT_GetF)VT(p, VT_GET_FLOAT))(p, n, v); }
static NGX_Result p_get_p(NGX_Parameter *p, const char *n, void **v) { return ((VT_GetP)VT(p, VT_GET_VOIDP))(p, n, v); }

static int g_core_from_game_dir;   /* NGX core came from the game folder (OptiScaler drop-in or a copied core) */
static int core_any_gpu(void) { return g_core_from_game_dir || g_mac; }   /* this core does not need an NVIDIA adapter (Mac: the core belongs to the Metal layer) */
static ID3D11DeviceContext *g_tick_ctx;   /* 0.8.1: the context the renderer draws with (last OMSetRenderTargets caller) */
static int g_nv_seen;       /* 0.8.1: an NVIDIA device was created while an NGX core is loaded */
static int g_ngx_dead;      /* NGX itself said no on the renderer's device: final for this start */
static int g_no_upscaler;   /* 0.7.4: set at device creation when no NGX core / no NVIDIA + no drop-in: modes keep the native size */
static struct {
    HMODULE core;
    PFN_D3D11_Init_ProjectID InitProjectID;
    PFN_D3D11_Init_Ext InitExt;
    PFN_D3D11_Shutdown1 Shutdown1;
    PFN_D3D11_Params GetCapabilityParameters, AllocateParameters;
    PFN_D3D11_DestroyParameters DestroyParameters;
    PFN_D3D11_CreateFeature CreateFeature;
    PFN_D3D11_ReleaseFeature ReleaseFeature;
    PFN_D3D11_EvaluateFeature EvaluateFeature;
    ID3D11Device *dev;
    int inited;
    int available;
    NGX_Parameter *caps;   /* capability parameters (never destroyed): carry DLSSOptimalSettingsCallback */
} g_ngx;

static void ngx_log_cb(const char *message, int level, int component)
{
    (void)component;
    DLOG(log_s("NGX["); log_i(level); log_s("]: "); log_s(message ? message : ""));   /* NGX chatter: debug build only */
}

static HMODULE ngx_load_core(void)
{
    static const WCHAR *names[] = { L"nvngx.dll", L"_nvngx.dll" };
    static const struct { const WCHAR *key, *val; } regs[] = {
        { L"System\\CurrentControlSet\\Services\\nvlddmkm\\Parameters\\NGXCore", L"NGXPath" },
        { L"System\\CurrentControlSet\\Services\\nvlddmkm\\NGXCore", L"NGXPath" },
        { L"SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore", L"FullPath" },
    };
    WCHAR path[MAX_PATH + 40]; HMODULE h; DWORD i, k, sz;
    /* 0. KCDDLSS.ini NgxDll = <file in Bin\Win64>: an alternative NGX provider, e.g. OptiScaler.dll (FSR 3.1 / FSR 4 / XeSS) */
    if (g_cfg.ngxdll[0]) {
        path[0] = 0; wcat(path, MAX_PATH + 40, g_dir); wcat(path, MAX_PATH + 40, L"\\"); wcat(path, MAX_PATH + 40, g_cfg.ngxdll);
        h = LoadLibraryW(path);
        if (h) { g_core_from_game_dir = 1; LOG(log_s("NGX provider from KCDDLSS.ini NgxDll: "); log_w(path)); return h; }
        LOG(log_s("NgxDll "); log_w(path); log_s(" did not load (error "); log_u(GetLastError()); log_s("): falling back to the normal NGX core search"));
    }
    /* 1. next to the game (an OptiScaler drop-in or a copied core wins) */
    for (i = 0; i < 2; i++) {
        path[0] = 0; wcat(path, MAX_PATH + 40, g_dir); wcat(path, MAX_PATH + 40, L"\\"); wcat(path, MAX_PATH + 40, names[i]);
        h = LoadLibraryW(path);
        if (h) { g_core_from_game_dir = 1; LOG(log_s("NGX core from the game folder: "); log_w(path)); return h; }
    }
    /* 2. the driver's NGXCore folder from the registry */
    for (k = 0; k < 3; k++) {
        sz = sizeof path - 40 * sizeof(WCHAR); path[0] = 0;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, regs[k].key, regs[k].val, RRF_RT_REG_SZ, NULL, path, &sz) != ERROR_SUCCESS || !path[0]) continue;
        for (i = 0; i < 2; i++) {
            WCHAR full[MAX_PATH + 40]; full[0] = 0;
            wcat(full, MAX_PATH + 40, path);
            if (full[wlen(full) - 1] != L'\\') wcat(full, MAX_PATH + 40, L"\\");
            wcat(full, MAX_PATH + 40, i ? names[0] : names[1]);           /* _nvngx.dll first (drivers 471.11+) */
            h = LoadLibraryW(full);
            if (h) { LOG(log_s("NGX core from the driver: "); log_w(full)); return h; }
        }
    }
    /* 3. plain search path */
    h = LoadLibraryW(L"_nvngx.dll"); if (!h) h = LoadLibraryW(L"nvngx.dll");
    if (!h && g_mac) h = LoadLibraryW(L"nvngx-on-metalfx.dll");   /* Apple's name for it in the Game Porting Toolkit */
    if (h) LOG(log_s("NGX core from the search path"));
    return h;
}

static int ngx_resolve(void)
{
    HMODULE c = g_ngx.core;
    g_ngx.InitProjectID = (PFN_D3D11_Init_ProjectID)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_Init_ProjectID");
    g_ngx.InitExt = (PFN_D3D11_Init_Ext)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_Init_Ext");
    g_ngx.Shutdown1 = (PFN_D3D11_Shutdown1)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_Shutdown1");
    g_ngx.GetCapabilityParameters = (PFN_D3D11_Params)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_GetCapabilityParameters");
    g_ngx.AllocateParameters = (PFN_D3D11_Params)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_AllocateParameters");
    g_ngx.DestroyParameters = (PFN_D3D11_DestroyParameters)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_DestroyParameters");
    g_ngx.CreateFeature = (PFN_D3D11_CreateFeature)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_CreateFeature");
    g_ngx.ReleaseFeature = (PFN_D3D11_ReleaseFeature)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_ReleaseFeature");
    g_ngx.EvaluateFeature = (PFN_D3D11_EvaluateFeature)(void *)GetProcAddress(c, "NVSDK_NGX_D3D11_EvaluateFeature");
    LOG(log_s("NGX exports: Init_ProjectID "); log_s(g_ngx.InitProjectID ? "yes" : "no");
        log_s(", Init_Ext "); log_s(g_ngx.InitExt ? "yes" : "no");
        log_s(", Shutdown1 "); log_s(g_ngx.Shutdown1 ? "yes" : "no");
        log_s(", GetCapabilityParameters "); log_s(g_ngx.GetCapabilityParameters ? "yes" : "no");
        log_s(", AllocateParameters "); log_s(g_ngx.AllocateParameters ? "yes" : "no");
        log_s(", Create/Release/Evaluate "); log_s(g_ngx.CreateFeature && g_ngx.ReleaseFeature && g_ngx.EvaluateFeature ? "yes" : "no"));
    return (g_ngx.InitProjectID || g_ngx.InitExt) && g_ngx.GetCapabilityParameters && g_ngx.AllocateParameters &&
           g_ngx.DestroyParameters && g_ngx.CreateFeature && g_ngx.ReleaseFeature && g_ngx.EvaluateFeature;
}

static void log_get_i(NGX_Parameter *p, const char *name)
{
    int v = -12345; NGX_Result r = p_get_i(p, name, &v);
    LOG(log_s("  "); log_s(name); log_s(" = "); if (r == NGX_OK) log_i(v); else { log_s("<not set, result "); log_x(r); log_s(">"); });
}

/* optimal render size for one output size and quality; exercises Set(uint) and Get(uint)/Get(void*) slots */
static void ngx_log_optimal(unsigned int ow, unsigned int oh, int quality, const char *qname, unsigned int *rw_out, unsigned int *rh_out)
{
    NGX_Parameter *p = NULL; PFN_OptimalSettingsCallback cb = NULL; unsigned int w = 0, h = 0, minw = 0, minh = 0, maxw = 0, maxh = 0;
    float sharp = 0; NGX_Result r; int own = 0;
    if (rw_out) *rw_out = 0;
    if (rh_out) *rh_out = 0;
    p = g_ngx.caps;   /* the optimal-settings callback is only present on the capability parameters (nvsdk_ngx_helpers.h) */
    if (!p) { if (g_ngx.AllocateParameters(&p) != NGX_OK || !p) { LOG(log_s("AllocateParameters failed")); return; } own = 1; }
    p_set_u(p, "Width", ow); p_set_u(p, "Height", oh);
    p_set_u(p, "OutWidth", ow); p_set_u(p, "OutHeight", oh);
    p_set_i(p, "PerfQualityValue", quality);
    p_set_i(p, "RTXValue", 0);
    r = p_get_p(p, "DLSSOptimalSettingsCallback", (void **)&cb);
    if (r != NGX_OK || !cb) { LOG(log_s("  no DLSSOptimalSettingsCallback (result "); log_x(r); log_s(")")); if (own) g_ngx.DestroyParameters(p); return; }
    r = cb(p);
    p_get_u(p, "OutWidth", &w); p_get_u(p, "OutHeight", &h);
    p_get_u(p, "DLSS.Get.Dynamic.Min.Render.Width", &minw); p_get_u(p, "DLSS.Get.Dynamic.Min.Render.Height", &minh);
    p_get_u(p, "DLSS.Get.Dynamic.Max.Render.Width", &maxw); p_get_u(p, "DLSS.Get.Dynamic.Max.Render.Height", &maxh);
    p_get_f(p, "Sharpness", &sharp);
    LOG(log_s("  optimal "); log_u(ow); log_s("x"); log_u(oh); log_s(" "); log_s(qname); log_s(": render "); log_u(w); log_s("x"); log_u(h);
        log_s(" (min "); log_u(minw); log_s("x"); log_u(minh); log_s(", max "); log_u(maxw); log_s("x"); log_u(maxh); log_s("), callback result "); log_x(r));
    if (r == NGX_OK && w >= 64 && h >= 64 && w <= ow && h <= oh) { if (rw_out) *rw_out = w; if (rh_out) *rh_out = h; }
    if (own) g_ngx.DestroyParameters(p);
}

static void ngx_init(ID3D11Device *dev)
{
    static const WCHAR *paths[1]; NGX_FeatureCommonInfo info; NGX_Parameter *caps = NULL; NGX_Result r;
    int avail = 0;
    if (g_ngx.inited) {
        LOG(log_s("NGX already initialised on device "); log_x((ULONG_PTR)g_ngx.dev); log_s(": shutting it down first"));
        if (g_ngx.Shutdown1) g_ngx.Shutdown1(g_ngx.dev);
        g_ngx.inited = 0; g_ngx.available = 0;
    }
    if (!g_ngx.core || !g_ngx.CreateFeature) { LOGC(log_s("no usable NGX core (nvngx.dll / _nvngx.dll): DLSS unavailable, nothing changed")); return; }
    paths[0] = g_dir;
    memset(&info, 0, sizeof info);
    info.PathListInfo.Path = paths; info.PathListInfo.Length = 1;
    info.LoggingInfo.LoggingCallback = ngx_log_cb; info.LoggingInfo.MinimumLoggingLevel = 1; info.LoggingInfo.DisableOtherLoggingSinks = 0;
    if (g_ngx.InitProjectID) {
        r = g_ngx.InitProjectID(NGX_PROJECT_ID, NGX_ENGINE_TYPE_CUSTOM, "0.2.0", g_dir, dev, NGX_VERSION_API, &info);
        LOG(log_s("NVSDK_NGX_D3D11_Init_ProjectID: result "); log_x(r));
    } else {
        r = g_ngx.InitExt(0x24480451ull, g_dir, dev, NGX_VERSION_API, &info);
        LOG(log_s("NVSDK_NGX_D3D11_Init_Ext: result "); log_x(r));
    }
    if (r != NGX_OK) { LOGC(log_s("NGX init failed: DLSS unavailable, nothing changed")); return; }
    g_ngx.inited = 1; g_ngx.dev = dev;

    r = g_ngx.GetCapabilityParameters(&caps);
    if (r != NGX_OK || !caps) { LOG(log_s("GetCapabilityParameters: result "); log_x(r)); return; }
    LOG(log_s("capabilities:"));
    log_get_i(caps, "SuperSampling.Available");
    log_get_i(caps, "SuperSampling.NeedsUpdatedDriver");
    log_get_i(caps, "SuperSampling.MinDriverVersionMajor");
    log_get_i(caps, "SuperSampling.MinDriverVersionMinor");
    log_get_i(caps, "SuperSampling.FeatureInitResult");
    log_get_i(caps, "Snippet.OptLevel");
    log_get_i(caps, "Snippet.IsDevBranch");
    { unsigned long long raw = 0; NGX_Result rr = ((NGX_Result (*)(NGX_Parameter *, const char *, unsigned long long *))VT(caps, VT_GET_ULL))(caps, "SuperSampling.Available", &raw);
      LOG(log_s("  slot check: Get(ull) SuperSampling.Available = "); log_x((ULONG_PTR)raw); log_s(", result "); log_x(rr)); }
    if (p_get_i(caps, "SuperSampling.Available", &avail) == NGX_OK && avail) g_ngx.available = 1;
    g_ngx.caps = caps;
}
static int file_in_dir(const WCHAR *name)   /* next to the plugin */
{
    WCHAR path[MAX_PATH + 40]; path[0] = 0; wcat(path, MAX_PATH + 40, g_dir); wcat(path, MAX_PATH + 40, L"\\"); wcat(path, MAX_PATH + 40, name);
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}
static const char *ngx_why(void)   /* why NGX has no DLSS here, in words a player can act on */
{
    int old = 0;
    if (g_mac) return "MetalFX is not available (turn on DLSS in the advanced settings of the CrossOver bottle)";
    if (g_ngx.caps && p_get_i(g_ngx.caps, "SuperSampling.NeedsUpdatedDriver", &old) == NGX_OK && old) return "the NVIDIA driver is too old for this DLSS version: update it";
    if (!core_any_gpu() && !file_in_dir(L"nvngx_dlss.dll")) return "nvngx_dlss.dll is missing in Bin\\Win64: run the installer again";
    if (!g_ngx.inited) return "NVIDIA's DLSS library did not start (result above)";
    return "this graphics card has no DLSS (GeForce RTX only). The OptiScaler download gives it FSR or XeSS";
}

/* ---- 30 FPS Grass Fix (from the 30 FPS Grass & Water Fix 1.2.0, same code, same signature) ----
 * The game simulates grass in fixed 35 ms steps and holds the pose in between. The patch adds a small
 * piece of code after the simulation that shifts each grass point along its speed by the time still
 * missing to the next step, so the drawn pose moves every frame. Found by bytes, not by address. */
static int same(const BYTE *a, const BYTE *b, SIZE_T n) { while (n--) if (*a++ != *b++) return 0; return 1; }
static int same_m(const BYTE *a, const BYTE *b, const BYTE *m, SIZE_T n) { while (n--) { if (*m++ && *a != *b) return 0; a++, b++; } return 1; }   /* m[i] 0 = any byte */
static int mac_readable(const BYTE *p, SIZE_T n)   /* memory of the Mac side: Wine does not know it, so it is read under a guard */
{
    int bad;
    InterlockedIncrement(&g_probing); bad = IsBadReadPtr(p, n); InterlockedDecrement(&g_probing);
    return !bad;
}
/* VirtualQuery walks the whole memory region, 5 us and more on the game's big heaps, and about 20 checks run every frame. A page that was
 * readable counts as readable for the next 64 frames. Entry = page number | g_rc_ep, one 64-bit write, so threads cannot mix entries. */
static volatile LONG64 g_rc[64]; static unsigned g_rc_ep;   /* g_rc_ep: hook_beginframe; 0 = no frame yet, nothing is remembered */
static int readable(const BYTE *p, SIZE_T n)
{
    MEMORY_BASIC_INFORMATION mbi; const BYTE *end = p + n; ULONG_PTR page = (ULONG_PTR)p >> 12; LONG64 key = 0;
    if (g_rc_ep && n && ((ULONG_PTR)end - 1) >> 12 == page) { key = (LONG64)(page << 20 | (g_rc_ep & 0xfffff)); if (g_rc[page & 63] == key) return 1; }
    while (p < end) {
        if (!VirtualQuery(p, &mbi, sizeof mbi)) return g_mac && mac_readable(p, (SIZE_T)(end - p));
        if (g_mac && mbi.State != MEM_COMMIT) return mac_readable(p, (SIZE_T)(end - p));
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
        p = (const BYTE *)mbi.BaseAddress + mbi.RegionSize;
    }
    if (key) g_rc[page & 63] = key;
    return 1;
}
static BYTE *alloc_near(const BYTE *target)
{
    SYSTEM_INFO si; MEMORY_BASIC_INFORMATION mbi;
    ULONG_PTR gran, lo, hi, t = (ULONG_PTR)target, p; BYTE *r; int guard;
    GetSystemInfo(&si);
    gran = si.dwAllocationGranularity;
    lo = t > 0x7ff00000u ? t - 0x7ff00000u : 0;
    hi = t + 0x7ff00000u;
    if (lo < (ULONG_PTR)si.lpMinimumApplicationAddress) lo = (ULONG_PTR)si.lpMinimumApplicationAddress;
    if (hi > (ULONG_PTR)si.lpMaximumApplicationAddress || hi < t) hi = (ULONG_PTR)si.lpMaximumApplicationAddress;
    for (p = t & ~(gran - 1), guard = 0; p > lo && guard < 200000; guard++) {
        if (!VirtualQuery((void *)p, &mbi, sizeof mbi)) break;
        if (mbi.State == MEM_FREE) {
            r = VirtualAlloc((void *)p, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (r) return r;
            p -= gran;
        } else {
            ULONG_PTR ab = (ULONG_PTR)mbi.AllocationBase;
            p = (ab && ab < p ? ab : p) - gran;
            p &= ~(gran - 1);
        }
    }
    for (p = (t + gran) & ~(gran - 1), guard = 0; p < hi && guard < 200000; guard++) {
        if (!VirtualQuery((void *)p, &mbi, sizeof mbi)) break;
        if (mbi.State == MEM_FREE) {
            r = VirtualAlloc((void *)p, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (r) return r;
            p += gran;
        } else {
            p = ((ULONG_PTR)mbi.BaseAddress + mbi.RegionSize + gran - 1) & ~(gran - 1);
        }
    }
    return NULL;
}
static void put32(BYTE *p, INT64 v) { p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); p[2] = (BYTE)(v >> 16); p[3] = (BYTE)(v >> 24); }
static BYTE *g_grass_base;

static void grass_patch(BYTE *base)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base; IMAGE_NT_HEADERS64 *nt; IMAGE_SECTION_HEADER *sec;
    BYTE *hit = NULL, *hook, *code, jmp[HOOK_LEN]; DWORD i, old, tmp; int hits = 0; INT64 rel;
    if (!base || base == g_grass_base) return;
    nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    sec = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        BYTE *s = base + sec->VirtualAddress, *p, *end; SIZE_T n = sec->Misc.VirtualSize;
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        if (n < SIG_PRE_LEN + HOOK_LEN + SIG_POST_LEN || !readable(s, n)) continue;
        end = s + n - (SIG_PRE_LEN + HOOK_LEN + SIG_POST_LEN);
        for (p = s; p <= end; p++) {
            SIZE_T k;
            if (p[0] != SIG_PRE[0] || p[1] != SIG_PRE[1] || p[2] != SIG_PRE[2]) continue;
            for (k = 3; k < SIG_PRE_LEN; k++) if (SIG_PRE_MASK[k] && p[k] != SIG_PRE[k]) break;
            if (k == SIG_PRE_LEN) { if (!hits) hit = p; hits++; }
        }
    }
    if (hits != 1) { LOG(log_s("grass: code found "); log_u((DWORD)hits); log_s(" times (need exactly 1): unsupported game version, grass unchanged")); return; }
    hook = hit + SIG_PRE_LEN;
    if (!same(hook + HOOK_LEN, SIG_POST, SIG_POST_LEN)) { LOGC(log_s("grass: code after the grass loop differs: unsupported game version, grass unchanged")); return; }
    if (!same(hook, HOOK_ORIG, HOOK_LEN)) {
        if (hook[0] == 0xE9 && hook[5] == 0x0F && hook[6] == 0x1F && hook[7] == 0x44 && hook[8] == 0 && hook[9] == 0)
            LOG(log_s("grass: already fixed (by the 30 FPS Grass & Water Fix or a patched WHGame.dll): nothing to do"));
        else
            LOGC(log_s("grass: loop already changed by something else: grass unchanged"));
        return;
    }
    code = alloc_near(hook);
    if (!code) { LOGC(log_s("grass: no free memory near WHGame.dll: grass unchanged")); return; }
    memcpy(code, CAVE, CAVE_LEN);
    memcpy(code, hit, 7);   /* mov rax,[rbp+root index]: the same instruction as at the start of the pattern, with this build's stack slot */
    rel = (INT64)(ULONG_PTR)(hook + HOOK_LEN) - (INT64)(ULONG_PTR)(code + CAVE_TAIL_OFF + 5);
    if (rel > 0x7fffffffLL || rel < -0x7fffffffLL - 1) { VirtualFree(code, 0, MEM_RELEASE); LOGC(log_s("grass: new code out of jump range: grass unchanged")); return; }
    put32(code + CAVE_TAIL_OFF + 1, rel);
    if (!VirtualProtect(code, 0x1000, PAGE_EXECUTE_READ, &old)) { VirtualFree(code, 0, MEM_RELEASE); LOGC(log_s("grass: cannot make the new code executable: grass unchanged")); return; }
    FlushInstructionCache(GetCurrentProcess(), code, CAVE_LEN);
    rel = (INT64)(ULONG_PTR)code - (INT64)(ULONG_PTR)(hook + 5);
    jmp[0] = 0xE9; put32(jmp + 1, rel);
    jmp[5] = 0x0F; jmp[6] = 0x1F; jmp[7] = 0x44; jmp[8] = 0x00; jmp[9] = 0x00;
    if (!VirtualProtect(hook, HOOK_LEN, PAGE_EXECUTE_READWRITE, &old)) { VirtualFree(code, 0, MEM_RELEASE); LOGC(log_s("grass: cannot write to WHGame.dll's code: grass unchanged")); return; }
    memcpy(hook, jmp, HOOK_LEN);
    VirtualProtect(hook, HOOK_LEN, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), hook, HOOK_LEN);
    g_grass_base = base;
    LOG(log_s("grass fix applied: hook at WHGame.dll+"); log_x((ULONG_PTR)(hook - base)); log_s(", new code at "); log_x((ULONG_PTR)code));
}

/* ---- smooth water ripples (from the 30 FPS Grass & Water Fix 1.2.0: water/ is a copy of its src/water/) ----
 * The game steps its ripples every 25 ms and shows each step until the next one; the module shows a blend on every frame. Its search
 * takes a moment, so it runs in a thread. When the standalone mod is there too, the plugin that loads first does the job. */
void water_log(const char *line) { LOG(log_s("water: "); log_s(line)); }
int water_readable(const void *p, SIZE_T n) { return p && readable(p, n); }
static DWORD WINAPI water_thread(LPVOID arg)
{
    BYTE *wh = NULL; int i;
    (void)arg;
    for (i = 0; i < 600 && !(wh = (BYTE *)GetModuleHandleW(L"WHGame.dll")); i++) Sleep(100);
    if (wh && water_start(wh) && g_mac) { char m0[] = "mode 0"; water_command(m0); }
    return 0;
}
static void water_install(void)
{
    HANDLE th;
    if (!g_cfg.ripples) { LOG(log_s("water: SmoothRipples 0: ripples unchanged")); return; }
    if (g_mac) { LOG(log_s("water: not tested on a Mac: ripples unchanged")); return; }   /* readable() accepts Metal's objects there, so the module would run */
    if (!water_claim()) { LOG(log_s("water: the 30 FPS Grass & Water Fix does the ripples already: nothing to do")); return; }
    th = CreateThread(NULL, 0, water_thread, NULL, 0, NULL); if (th) CloseHandle(th);
}

/* ---- D3D11CreateDevice interception via WHGame.dll's GetProcAddress import ---- */
typedef HRESULT (WINAPI *PFN_D3D11CreateDevice)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT,
                                                ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
static PFN_D3D11CreateDevice g_real_create;
static FARPROC (WINAPI *g_real_gpa)(HMODULE, LPCSTR);
static BYTE *g_hooked_base;

static int g_devices;
static const GUID IID_IDXGIDevice_local = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };
static const GUID IID_Tex2D_local = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };
static const GUID IID_SRV_local = { 0xb0e06fe0, 0x8192, 0x4e1a, { 0xb1, 0xca, 0x36, 0xd7, 0x41, 0x47, 0x10, 0xb2 } };

/* adapter vendor of a device: 0x10de NVIDIA, 0x1002 AMD, 0x8086 Intel, 0x1414 Microsoft (Basic Render Driver) */
static UINT device_vendor(ID3D11Device *dev, WCHAR *desc, UINT desc_cap)
{
    IDXGIDevice *dxd = NULL; IDXGIAdapter *ad = NULL; DXGI_ADAPTER_DESC d; UINT vendor = 0;
    desc[0] = 0;
    if (FAILED(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice_local, (void **)&dxd)) || !dxd) return 0;
    if (SUCCEEDED(IDXGIDevice_GetAdapter(dxd, &ad)) && ad) {
        if (SUCCEEDED(IDXGIAdapter_GetDesc(ad, &d))) {
            UINT i; vendor = d.VendorId;
            for (i = 0; i < desc_cap - 1 && d.Description[i]; i++) desc[i] = d.Description[i];
            desc[i] = 0;
        }
        IDXGIAdapter_Release(ad);
    }
    IDXGIDevice_Release(dxd);
    return vendor;
}

static void hook_ctx(ID3D11DeviceContext *ctx); static void dcs_install(ID3D11DeviceContext *c); static void aa_pin_install(const char *src); static void dlssmode_register(void);
/* ---- 0.8.1: environment block in the log, written once at the first device (support: which game build, which loader and
 * proxy dlls, which files next to the game, which GPUs, which mods). Read-only; nothing here changes the game. ---- */
static BYTE *g_wh_base;
static const GUID IID_IDXGIFactory1_local = { 0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 } };
static WCHAR wlow(WCHAR c) { return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + 32) : c; }
static int wprefix_i(const WCHAR *s, const WCHAR *pre) { while (*pre) { if (wlow(*s) != wlow(*pre)) return 0; s++; pre++; } return 1; }
static int wfind_i(const WCHAR *s, const WCHAR *sub) { for (; *s; s++) if (wprefix_i(s, sub)) return 1; return 0; }
static void env_files(const WCHAR *sub, const WCHAR *pat, const char *label)
{
    static WCHAR path[MAX_PATH + 80]; WIN32_FIND_DATAW fd; HANDLE h; int n = 0;
    path[0] = 0; wcat(path, MAX_PATH + 80, g_dir); wcat(path, MAX_PATH + 80, sub); wcat(path, MAX_PATH + 80, pat);
    h = FindFirstFileW(path, &fd);
    if (h == INVALID_HANDLE_VALUE) { LOG(log_s(label); log_s(" (none)")); return; }
    EnterCriticalSection(&g_log_cs); log_s(label);
    do {
        if (fd.cFileName[0] == L'.' && (!fd.cFileName[1] || fd.cFileName[1] == L'.')) continue;
        if (g_len > 470) { log_end(); log_s(label); n = 0; }
        log_s(n++ ? ", " : " "); log_w(fd.cFileName);
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { log_s(" "); log_u(fd.nFileSizeLow); }
    } while (FindNextFileW(h, &fd));
    FindClose(h); log_end(); LeaveCriticalSection(&g_log_cs);
}
static void env_modules(void)
{
    static HMODULE mods[768]; static WCHAR p[MAX_PATH + 4], win[MAX_PATH + 4];
    static const WCHAR *always[] = { L"\\dxgi.dll", L"\\d3d11.dll", L"\\d3d12.dll", L"\\version.dll", L"\\winmm.dll", L"\\dinput8.dll", L"\\dsound.dll", L"\\dbghelp.dll", L"\\wininet.dll", L"\\winhttp.dll" };
    typedef BOOL (WINAPI *PFN_ENUM)(HANDLE, HMODULE *, DWORD, DWORD *);
    PFN_ENUM en = (PFN_ENUM)(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32EnumProcessModules");
    DWORD need = 0, n, i, k; int show;
    if (!en || !en(GetCurrentProcess(), mods, sizeof mods, &need)) { LOG(log_s("env: module list not available")); return; }
    n = need / sizeof(HMODULE); if (n > 768) n = 768;
    win[0] = 0; GetWindowsDirectoryW(win, MAX_PATH);
    for (i = 0; i < n; i++) {
        DWORD len = GetModuleFileNameW(mods[i], p, MAX_PATH);
        if (!len || len >= MAX_PATH) continue;
        show = !win[0] || !wprefix_i(p, win) || wfind_i(p, L"\\DriverStore\\");
        for (k = 0; !show && k < sizeof always / sizeof always[0]; k++) if (len > wlen(always[k]) && wprefix_i(p + len - wlen(always[k]), always[k])) show = 1;
        if (show) LOG(log_s("env: module "); log_w(p));
    }
    LOG(log_s("env: "); log_u(n); log_s(" modules loaded (shown: all outside the Windows folder, GPU driver files, and dxgi / d3d11 / version / winmm / dinput8 wherever they are)"));
}
static int g_rtx;   /* GeForce RTX model number (4070, 5090 ...), 0 = none; the largest one in the PC */
static void rtx_note(const WCHAR *s)
{
    for (; *s; s++) if (wprefix_i(s, L"GeForce RTX ")) { int n = 0; for (s += 12; *s >= L'0' && *s <= L'9'; s++) n = n * 10 + (*s - L'0'); if (n > g_rtx) g_rtx = n; return; }
}
static void env_adapters(void)
{
    typedef HRESULT (WINAPI *PFN_CF)(REFIID, void **);
    HMODULE dx = GetModuleHandleW(L"dxgi.dll"); PFN_CF cf = dx ? (PFN_CF)(void *)GetProcAddress(dx, "CreateDXGIFactory1") : NULL;
    IDXGIFactory1 *f = NULL; IDXGIAdapter1 *a = NULL; UINT i;
    if (!cf || FAILED(cf(&IID_IDXGIFactory1_local, (void **)&f)) || !f) { LOG(log_s("env: adapter list not available")); return; }
    for (i = 0; i < 8 && IDXGIFactory1_EnumAdapters1(f, i, &a) == S_OK && a; i++) {
        DXGI_ADAPTER_DESC1 d; IDXGIOutput *o = NULL; UINT outs = 0;
        if (SUCCEEDED(IDXGIAdapter1_GetDesc1(a, &d))) {
            while (outs < 8 && IDXGIAdapter1_EnumOutputs(a, outs, &o) == S_OK && o) { IDXGIOutput_Release(o); o = NULL; outs++; }
            if (d.VendorId == 0x10de) rtx_note(d.Description);
            LOG(log_s("env: adapter "); log_u(i); log_s(": \""); log_w(d.Description); log_s("\", vendor "); log_x(d.VendorId); log_s(", device "); log_x(d.DeviceId);
                log_s(", "); log_u((DWORD)(d.DedicatedVideoMemory >> 20)); log_s(" MB, "); log_u(outs); log_s(outs == 1 ? " display" : " displays");
                if (d.Flags & 2) log_s(", software"));
        }
        IDXGIAdapter1_Release(a); a = NULL;
    }
    IDXGIFactory1_Release(f);
}
static void env_log(void)
{
    static WCHAR p[MAX_PATH + 40], v[40]; static int done;
    typedef LONG (WINAPI *PFN_VER)(OSVERSIONINFOW *); typedef const char *(*PFN_WINE)(void);   /* g_wine: platform_detect() */
    HMODULE nt = GetModuleHandleW(L"ntdll.dll"); PFN_VER rv = nt ? (PFN_VER)(void *)GetProcAddress(nt, "RtlGetVersion") : NULL;
    PFN_WINE wv = nt ? (PFN_WINE)(void *)GetProcAddress(nt, "wine_get_version") : NULL; OSVERSIONINFOW os;
    static const struct { const WCHAR *sec, *key; } keys[] = { { L"Upscalers", L"Dx11Upscaler" }, { L"FSR", L"Fsr4Update" }, { L"Menu", L"OverlayMenu" }, { L"Menu", L"ShortcutKey" }, { L"Spoofing", L"Dxgi" }, { L"Plugins", L"LoadAsiPlugins" } };
    DWORD k;
    if (done) return;
    done = 1;
    memset(&os, 0, sizeof os); os.dwOSVersionInfoSize = sizeof os;
    if (rv && rv(&os) == 0) LOG(log_s("env: Windows "); log_u(os.dwMajorVersion); log_s("."); log_u(os.dwMinorVersion); log_s(" build "); log_u(os.dwBuildNumber);
                               if (wv) { log_s(", Wine / Proton "); log_s(wv()); });
    p[0] = 0; GetModuleFileNameW(NULL, p, MAX_PATH);
    LOG(log_s("env: game "); log_w(p));
    if (g_wh_base) { IMAGE_NT_HEADERS64 *nth = (IMAGE_NT_HEADERS64 *)(g_wh_base + ((IMAGE_DOS_HEADER *)g_wh_base)->e_lfanew);
        LOG(log_s("env: WHGame.dll image size "); log_x(nth->OptionalHeader.SizeOfImage); log_s(", build stamp "); log_x(nth->FileHeader.TimeDateStamp);); }
    env_files(L"\\", L"*.dll", "env: Bin\\Win64 dll:");
    env_files(L"\\", L"*.asi*", "env: Bin\\Win64 asi:");
    env_files(L"\\", L"*.ini", "env: Bin\\Win64 ini:");
    env_files(L"\\..\\..\\Mods\\", L"*", "env: Mods:");
    env_files(L"\\..\\..\\Engine\\", L"shadercache*", "env: Engine:");
    p[0] = 0; wcat(p, MAX_PATH + 40, g_dir); wcat(p, MAX_PATH + 40, L"\\OptiScaler.ini");
    if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) {
        EnterCriticalSection(&g_log_cs); log_s("env: OptiScaler.ini:");
        for (k = 0; k < sizeof keys / sizeof keys[0]; k++) { v[0] = 0; GetPrivateProfileStringW(keys[k].sec, keys[k].key, L"(missing)", v, 40, p); log_s(" "); log_w(keys[k].key); log_s("="); log_w(v); }
        log_end(); LeaveCriticalSection(&g_log_cs);
    }
    env_adapters();
    env_modules();
}

static HMODULE mod_of(void *fn); static void log_mod(ULONG_PTR a);
static void mac_env(ID3D11Device *dev)   /* which Metal layer, and where its objects live: decides which of the Mac paths are used */
{
    static int done; void **vt = *(void ***)dev; MEMORY_BASIC_INFORMATION mbi; int known;
    if (done) return;
    done = 1;
    known = VirtualQuery(vt, &mbi, sizeof mbi) && mbi.State == MEM_COMMIT;
    LOG(log_s("mac: graphics layer "); log_s(GetModuleHandleW(L"winemetal.dll") ? "DXMT" : GetModuleHandleW(L"winevulkan.dll") ? "DXVK / wined3d" : "D3DMetal (no DXMT or Vulkan module)");
        log_s(", device functions in "); log_mod(readable((BYTE *)(vt + 3), 8) ? (ULONG_PTR)vt[3] : 0); log_s(", vtable "); log_x((ULONG_PTR)vt); log_s(known ? " in Wine's memory" : " outside Wine's memory");
        log_s("; NGX "); log_s(!g_ngx.core ? "none" : g_core_from_game_dir ? "from the game folder" : "of the graphics layer"));
}
static HRESULT WINAPI my_D3D11CreateDevice(IDXGIAdapter *a, D3D_DRIVER_TYPE dt, HMODULE sw, UINT flags, const D3D_FEATURE_LEVEL *fl, UINT nfl,
                                           UINT sdk, ID3D11Device **dev, D3D_FEATURE_LEVEL *outfl, ID3D11DeviceContext **ctx)
{
    HRESULT hr = g_real_create(a, dt, sw, flags, fl, nfl, sdk, dev, outfl, ctx);
    LOG(log_s("D3D11CreateDevice: hr "); log_x((ULONG_PTR)(DWORD)hr); log_s(", driver type "); log_u(dt); log_s(", flags "); log_x(flags);
        log_s(", device "); log_x(dev ? (ULONG_PTR)*dev : 0); log_s(", feature level "); log_x(outfl ? (ULONG_PTR)*outfl : 0));
    if (SUCCEEDED(hr) && dev && *dev && dt != D3D_DRIVER_TYPE_NULL && dt != D3D_DRIVER_TYPE_REFERENCE) {
        WCHAR desc[64]; UINT vendor;
        platform_apply();
        if (!g_ngx.core) { g_ngx.core = ngx_load_core(); if (g_ngx.core && !ngx_resolve()) { LOGC(log_s("NGX core lacks required D3D11 exports: DLSS unavailable")); if (g_mac) g_ngx.core = NULL; } }   /* Mac: an upscaler for D3D12 only = none: the modes keep the native size */
        vendor = device_vendor(*dev, desc, 64);
        g_devices++;
        env_log();
        if (g_mac) mac_env(*dev);
        LOG(log_s("  adapter vendor "); log_x(vendor); log_s(" \""); log_w(desc); log_s("\" (device #"); log_u((DWORD)g_devices); log_s(")"));
        aa_pin_install("device");
        /* 0.7.4: decide now whether any upscaler can run, so the modes keep the native render size otherwise (Steam Deck without
         * the OptiScaler Proton, 2026-11-08: the plugin set 640x400 and the game showed its own blocky stretch) */
        if (vendor == 0x10de && g_ngx.core) {   /* 0.8.1: an NVIDIA device takes the provisional "no upscaler" of another adapter back */
            g_nv_seen = 1;
            if (g_no_upscaler && !g_ngx_dead) { g_no_upscaler = 0; LOG(log_s("dlss: NVIDIA adapter found after one without an upscaler: upscaling possible again")); }
        } else if (!g_no_upscaler && !(g_nv_seen && g_ngx.core) && vendor && vendor != 0x1414 && (!g_ngx.core || (vendor != 0x10de && !core_any_gpu()))) {
            /* 0.8.1 (BUG-3): provisional only. The game makes a device on every adapter while it enumerates them (an integrated
             * GPU next to a GeForce card landed here and switched the upscaling off for good); upscaler_decide() settles it
             * on the device the renderer really draws with, before the startup settings are applied. */
            g_no_upscaler = 1;
            LOG(log_s("dlss: "); log_s(!g_ngx.core ? "no NGX core found" : "this adapter is not NVIDIA and there is no OptiScaler / drop-in core");
                log_s(": no upscaling on it (decided for good once the renderer draws)"));
        }
        dlssmode_register();   /* here, not at a frame: the main thread reads the console's list while the render thread draws */
        /* NGX is initialised lazily on the device the renderer really uses (first upscaled frame, see dlss_frame) */
        if (vendor != 0x1414) {
            ID3D11DeviceContext *ic = NULL;   /* 0.6.5: hook the immediate context now, not at the first stretch: the frame tick in
                                                 OMSetRenderTargets applies the startup settings even when the game boots at native size */

            if (ctx && *ctx) { ic = *ctx; ID3D11DeviceContext_AddRef(ic); } else ID3D11Device_GetImmediateContext(*dev, &ic);
            if (ic) { hook_ctx(ic); if (g_mac) dcs_install(ic); ID3D11DeviceContext_Release(ic); }
        }
    }
    return hr;
}

static HRESULT WINAPI my_CreateDXGIFactory1(REFIID id, void **out);   /* fg.h */
static HRESULT (WINAPI *g_real_cdf1)(REFIID, void **);
static FARPROC WINAPI my_GetProcAddress(HMODULE h, LPCSTR name)
{
    FARPROC real = g_real_gpa(h, name);
    if (real && ((ULONG_PTR)name >> 16) != 0 && streq(name, "D3D11CreateDevice")) {
        g_real_create = (PFN_D3D11CreateDevice)(void *)real;
        LOG(log_s("game asked for D3D11CreateDevice ("); log_x((ULONG_PTR)real); log_s("): handing it the hook"));
        return (FARPROC)(void *)my_D3D11CreateDevice;
    }
    if (g_cfg.fg && real && ((ULONG_PTR)name >> 16) != 0 && streq(name, "CreateDXGIFactory1")) {   /* 1.1.0: frame generation needs its own swap chain */
        g_real_cdf1 = (HRESULT (WINAPI *)(REFIID, void **))(void *)real;
        return (FARPROC)(void *)my_CreateDXGIFactory1;
    }
    return real;
}

/* ================= Milestone 1: DLSS replaces the game's UpscaleImage stretch =================
 * KCD renders the scene and ALL post-processing at r_Width x r_Height and, at the very end, stretches the final
 * LDR image ($SceneSpecular) to the native-size back buffer with a smoothstep filter (renderer vtable +0xab8 ->
 * 0x18029b51c -> UpscaleImage 0x1820901e4; see FINDINGS_KCD.md Q2). The UI is drawn after that at native size.
 * We replace that vtable entry. Our hook lets the game's stretch run (fallback picture, and it binds everything we
 * need), then reads back from the immediate context what the stretch used: the render target (back buffer, native
 * size) and the pixel-shader texture at slot 0 ($SceneSpecular, render size). The hardware depth view is the global
 * the game binds at t16. DLSS (LDR mode, depth inverted, auto exposure, low-res motion vectors) upscales into our own
 * native-size texture, which is copied over the back buffer. Milestone 1a uses an all-zero motion-vector texture
 * (camera motion is added in 1b), so only a still camera is judged.
 * Jitter: the game adds the float2 at renderer+0xf20 (NDC units, see Q3) to the projection matrix every frame but
 * recomputes it only in AA mode 3 and ZEROES it otherwise (0x1803e243f). We NOP that zeroing and write our own
 * Halton(2,3) sequence there at the end of each frame, for the next frame; the same offset (in pixels, C3R's sign
 * convention: -x, +y) goes to DLSS as Jitter.Offset.
 * Requirements (user.cfg): r_Width/r_Height = render size, r_NativeWidth/r_NativeHeight = output size (or
 * fullscreen native res), r_AntialiasingMode 0. Anything unexpected: log once, leave the game's stretch result. */
/* A_RENDERER: CD3D9Renderer instance (static object) */
/* A_VT_UPSCALE: renderer vtable entry +0xab8 */
/* A_FN_UPSCALE: expected value of that entry */
/* A_DEPTH_SRV: ID3D11ShaderResourceView* of the hardware depth buffer (bound at t16) */
/* A_VELOCITY_TEX: CTexture* $VelocityObjects[2] (slot 1 = right eye); FINDINGS_KCD_CTEXTURE.md */
/* A_STEREO_EYE: int: current eye index (0 mono) */
#define ETF_R16G16F 0x0e            /* CryEngine eTF for R16G16_FLOAT (patched in for $VelocityObjects) */
#define CT_DEVTEX 0x30u              /* CTexture+0x30 CDeviceTexture* -> +0 ID3D11Resource* */
#define CT_WIDTH 0x48u               /* u16 width, +0x4a u16 height, +0x4e u8 eTF (0x0b = R8G8S) */
#define CT_SRV 0xc0u                 /* default ID3D11ShaderResourceView* */
/* A_JITTER_ZERO: and qword ptr [r15+0xf20], 0 (8 bytes) in the jitter generator */
/* A_AA_MODE: effective r_AntialiasingMode copy */
/* A_PLOG: ILog* (gEnv->pLog); slot 2 = LogV(type, fmt, va_list), type 3 = eAlways -> game console + kcd.log (FINDINGS_KCD_LOG.md) */
typedef void (*PFN_LogV)(void *log, int type, const char *fmt, char *va);
/* ---- run-time addresses (ADDR_CONTRACT.md) ----
 * Every WHGame.dll address the plugin uses is looked up once, as soon as the dll is known (hook_whgame), by code signatures and
 * MSVC RTTI: table addr_sig.h (generated by gen_addr.py), resolver addr_resolve.h (shared with the offline test addr_test.c).
 * WH(A_X) = the address, NULL when unresolved: the feature that needs it is skipped with one log line naming the missing ids. */
static BYTE *g_addr[A_COUNT], *g_addr_base;
#define WH(id) (g_addr[id])
#define ADDR_READABLE(p, n) readable((const BYTE *)(p), (SIZE_T)(n))
#include "addr_resolve.h"
static int addr_all(const unsigned char *ids, int n) { while (n-- > 0) if (!g_addr[ids[n]]) return 0; return 1; }
static void log_missing(const unsigned char *ids, int n) { int i, k = 0; for (i = 0; i < n; i++) if (!g_addr[ids[i]]) { log_s(k++ ? ", " : ""); log_s(addr_name[ids[i]]); } }
static void addr_init(BYTE *base)
{
    static struct addr_res er[ADDR_TAB_N]; BYTE *res[A_COUNT]; LARGE_INTEGER fq, t0, t1; IMAGE_NT_HEADERS64 *nt;
    DWORD stamp, img, ms; unsigned i, j, ok = 0; int steam;
    if (!base || base == g_addr_base) return;
    nt = (IMAGE_NT_HEADERS64 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    stamp = nt->FileHeader.TimeDateStamp; img = nt->OptionalHeader.SizeOfImage;
    QueryPerformanceFrequency(&fq); QueryPerformanceCounter(&t0);
    addr_run(base, addr_tab, ADDR_TAB_N, er, res, A_COUNT);
    QueryPerformanceCounter(&t1);
    ms = fq.QuadPart ? (DWORD)((t1.QuadPart - t0.QuadPart) * 1000 / fq.QuadPart) : 0;
    steam = ADDR_STEAM_STAMP && ADDR_STEAM_IMAGE && stamp == ADDR_STEAM_STAMP && img == ADDR_STEAM_IMAGE;
    for (i = 0; i < A_COUNT; i++) {
        if (steam && res[i] && (DWORD)(res[i] - base) != addr_steam_rva[i]) {
            LOGC(log_s("addr: SELF-CHECK FAILED for "); log_s(addr_name[i]); log_s(": found WHGame.dll+"); log_x((ULONG_PTR)(res[i] - base)); log_s(", the Steam build has +"); log_x(addr_steam_rva[i]); log_s(": treated as unresolved"));
            res[i] = NULL;
        }
        if (res[i]) ok++;
    }
    LOG(log_s("addr: "); log_u(ok); log_s("/"); log_u(A_COUNT); log_s(" resolved in "); log_u(ms); log_s(" ms ("); log_u((DWORD)ADDR_TAB_N); log_s(steam ? " witnesses, Steam build: self-check on)" : " witnesses, not the proven Steam build)"));
    for (i = 0; i < A_COUNT; i++) {
        int all = 1; DWORD nw = 0, nv = 0;
        for (j = 0; j < ADDR_TAB_N; j++) if (addr_tab[j].id == i) { nw++; if (er[j].target) nv++; if (er[j].target != res[i]) all = 0; }
        if (res[i] && all) continue;
        EnterCriticalSection(&g_log_cs);
        log_s("addr: "); log_s(addr_name[i]); if (res[i]) { log_s(" +"); log_x((ULONG_PTR)(res[i] - base)); } else log_s(" UNRESOLVED");
        if (res[i] && nw >= 2 && nv < 2) { res[i] = NULL; log_s(" REJECTED (one vote only)"); }   /* several witnesses, one hit: not trusted */ log_s(", votes "); log_u(nv); log_s("/"); log_u(nw); log_s(":");
        for (j = 0, nw = 0; j < ADDR_TAB_N; j++) if (addr_tab[j].id == i) {
            log_s(nw++ ? ", " : " "); log_u(er[j].hits); log_s(er[j].hits == 1 ? " hit" : " hits"); if (er[j].target) { log_s(" +"); log_x((ULONG_PTR)(er[j].target - base)); }
        }
        log_end(); LeaveCriticalSection(&g_log_cs);
    }
    if (!steam && ok) {   /* another store build: the found RVAs, for the forum report */
        EnterCriticalSection(&g_log_cs); log_s("addr: rva");
        for (i = 0; i < A_COUNT; i++) if (res[i]) { if (g_len > 500) { log_end(); log_s("addr: rva"); } log_s(" "); log_s(addr_name[i]); log_s("="); log_x((ULONG_PTR)(res[i] - base)); }
        log_end(); LeaveCriticalSection(&g_log_cs);
    }
    for (i = 0; i < A_COUNT; i++) g_addr[i] = res[i];
    g_addr_base = base;
    if (!g_addr[A_CONSOLE]) LOG(log_s("cvars: unsupported game version, startup settings, prerequisites and the DLSS mode/preset cvars skipped (unresolved: CONSOLE)"));
    if (!g_addr[A_PLOG]) LOG(log_s("log: unsupported game version, plugin lines are not copied to the game console (unresolved: PLOG)"));
}
static BYTE *g_wh_base;   /* tentative definition; the real one with its comment follows below */
/* 0.7.2: every plugin log line also goes into the game's drop-down console and kcd.log, prefixed [KCDDLSS] (user: "same way the FPS fix
 * does it"). Lines written before WHGame.dll is known stay in KCDDLSS.log only. "%s" + a hand-made va_list: no formatting of our text. */
static void game_log(const char *line, int len)
{
    static char buf[1040]; void *log, **vt; unsigned long long args[1]; int i = 0, j; const char *pre = "[KCDDLSS] ";
    if (!g_wh_base || !WH(A_PLOG) || len <= 0 || !readable(WH(A_PLOG), 8)) return;
    log = *(void **)WH(A_PLOG);
    if (!log || !readable((BYTE *)log, 8)) return;
    vt = *(void ***)log;
    if (!vt || !readable((BYTE *)vt, 8 * 3) || !vt[2]) return;
    while (*pre) buf[i++] = *pre++;
    for (j = 0; j < len && i < (int)sizeof buf - 1; j++) buf[i++] = line[j];
    buf[i] = 0;
    args[0] = (unsigned long long)(ULONG_PTR)buf;
    ((PFN_LogV)vt[2])(log, 3, "%s", (char *)args);
}
/* A_CONSOLE: IConsole* (gEnv->pConsole copy); GetCVar = vtable slot 23, ICVar::GetIVal = slot 2 */
#define R_DOWNSCALE_X 0x6764
#define R_DOWNSCALE_Y 0x6768
#define R_JITTER_X 0xf20
#define R_JITTER_Y 0xf24
#define R_RENDER_W 0xea90
#define R_RENDER_H 0xea94
#define R_NATIVE_W 0xeaa4
#define R_NATIVE_H 0xeaa8
#define R_SUPERSAMPLE 0xeab4
#define R_CUT 0xd594         /* u8, frames left of a camera cut: the game counts it down once a frame */
#define R_SWAPCHAIN 0x28f40   /* IDXGISwapChain *, the renderer's Present (vtable +0xa98) calls slot 8 on it */
static int g_autoexp = 1;                       /* debug: autoexp 0|1 */
#if DBG
static int g_cut_jt, g_mb_hid;                  /* jtcut N = jtest N at the next camera cut; how often the game's blur was taken over (camtrace) */
#endif
#define DLSS_FLAGS ((1 << 1) | (1 << 3) | (g_autoexp ? 1 << 6 : 0))   /* MVLowRes | DepthInverted | AutoExposure; IsHDR off */

typedef void (*PFN_Stretch)(BYTE *renderer, BYTE draw);
static PFN_Stretch g_orig_stretch;
static BYTE *g_wh_base;

static struct {
    ID3D11Device *dev;
    NGX_Handle *feature; NGX_Parameter *params;
    ID3D11Texture2D *out, *mv, *col, *shp; ID3D11ShaderResourceView *outsrv; ID3D11RenderTargetView *shprtv;   /* shp: the sharpened output */
    ID3D11Texture2D *fin; ID3D11RenderTargetView *finrtv; int hdr;   /* HDR: the colour DLSS reads, squeezed into 0..1 */
    ID3D11ShaderResourceView *colsrv;   /* col: DLAA's copy of the back buffer (the back buffer itself cannot be read) */
    UINT rw, rh, nw, nh; DXGI_FORMAT out_fmt;
    int quality, phases, phase, reset, hold;
    int disabled;             /* DLSS failed while running: native size until the player picks a mode again */
    int shp_failed;
    int efail, rebuilt;       /* EvaluateFeature errors in a row; the feature was already made again because of them */
    const char *why;          /* the reason, for the log and the player */
    unsigned int frames, errs;
    float jx, jy;             /* pixel jitter in effect for the frame being rendered now */
    float pjx, pjy;           /* 0.8.2: the jitter of the frame before (object velocity carries the difference, see g_vj) */
} g_dl;

/* the saved part of the immediate-context state around EvaluateFeature (the game caches its D3D state and would
 * otherwise believe stale bindings) */
#define NSRV 32
#define NCB 14
#define NSS 16
typedef struct { ID3D11ShaderResourceView *srv[NSRV]; ID3D11Buffer *cb[NCB]; ID3D11SamplerState *ss[NSS]; } StageState;
typedef struct {
    ID3D11RenderTargetView *rtv[8]; ID3D11DepthStencilView *dsv;
    UINT nvp; D3D11_VIEWPORT vp[16]; UINT nsc; D3D11_RECT sc[16];
    StageState vs_st, hs_st, ds_st, gs_st, ps_st, cs_st;
    ID3D11UnorderedAccessView *cs_uav[8];
    ID3D11ComputeShader *cs; ID3D11PixelShader *ps; ID3D11VertexShader *vs; ID3D11GeometryShader *gs; ID3D11HullShader *hs; ID3D11DomainShader *ds;
    ID3D11Buffer *vb[16], *ib; UINT vb_stride[16], vb_off[16], ib_off; DXGI_FORMAT ib_fmt;
    ID3D11BlendState *bs; FLOAT bf[4]; UINT smask; ID3D11DepthStencilState *dss; UINT sref; ID3D11RasterizerState *rs;
    ID3D11InputLayout *il; D3D11_PRIMITIVE_TOPOLOGY topo; ID3D11Predicate *pred; BOOL pred_val;
    int sc_on;
} CtxState;
#define REL(p) do { if (p) { IUnknown_Release((IUnknown *)(p)); (p) = NULL; } } while (0)

/* complete save/restore of everything DLSS or our MV pass could touch: the game caches its bindings and would keep
 * believing stale ones (one-frame colour glitches, CHANGES row 29-31) */
#define STAGE_GET(C, S, st) do { ID3D11DeviceContext_##S##GetShaderResources(C, 0, NSRV, (st)->srv); ID3D11DeviceContext_##S##GetConstantBuffers(C, 0, NCB, (st)->cb); ID3D11DeviceContext_##S##GetSamplers(C, 0, NSS, (st)->ss); } while (0)
#define STAGE_SET(C, S, st) do { ID3D11DeviceContext_##S##SetShaderResources(C, 0, NSRV, (st)->srv); ID3D11DeviceContext_##S##SetConstantBuffers(C, 0, NCB, (st)->cb); ID3D11DeviceContext_##S##SetSamplers(C, 0, NSS, (st)->ss); } while (0)
static void stage_release(StageState *st)
{
    int i;
    for (i = 0; i < NSRV; i++) REL(st->srv[i]);
    for (i = 0; i < NCB; i++) REL(st->cb[i]);
    for (i = 0; i < NSS; i++) REL(st->ss[i]);
}
static int g_sc_raw, g_sc_on;    /* raw: ctx_restore puts bindings back, nothing is exchanged; on: the bound target takes biased samplers */
#if DBG
static int g_sc_wide; 
#define SC_WIDE g_sc_wide         /* debug build, console command `scwide 1`: the rule of 1.1.0, to compare pictures */
#else
#define SC_WIDE 0
#endif
static float g_sc_bias;          /* mip bias in effect this frame (0 = none) */
static void ctx_save(ID3D11DeviceContext *c, CtxState *s)
{
    memset(s, 0, sizeof *s); s->sc_on = g_sc_on;
    ID3D11DeviceContext_OMGetRenderTargets(c, 8, s->rtv, &s->dsv);
    s->nvp = 16; ID3D11DeviceContext_RSGetViewports(c, &s->nvp, s->vp);
    s->nsc = 16; ID3D11DeviceContext_RSGetScissorRects(c, &s->nsc, s->sc);
    STAGE_GET(c, VS, &s->vs_st); STAGE_GET(c, HS, &s->hs_st); STAGE_GET(c, DS, &s->ds_st);
    STAGE_GET(c, GS, &s->gs_st); STAGE_GET(c, PS, &s->ps_st); STAGE_GET(c, CS, &s->cs_st);
    ID3D11DeviceContext_CSGetUnorderedAccessViews(c, 0, 8, s->cs_uav);
    ID3D11DeviceContext_CSGetShader(c, &s->cs, NULL, NULL);
    ID3D11DeviceContext_PSGetShader(c, &s->ps, NULL, NULL);
    ID3D11DeviceContext_VSGetShader(c, &s->vs, NULL, NULL);
    ID3D11DeviceContext_GSGetShader(c, &s->gs, NULL, NULL);
    ID3D11DeviceContext_HSGetShader(c, &s->hs, NULL, NULL);
    ID3D11DeviceContext_DSGetShader(c, &s->ds, NULL, NULL);
    ID3D11DeviceContext_IAGetVertexBuffers(c, 0, 16, s->vb, s->vb_stride, s->vb_off);
    ID3D11DeviceContext_IAGetIndexBuffer(c, &s->ib, &s->ib_fmt, &s->ib_off);
    ID3D11DeviceContext_OMGetBlendState(c, &s->bs, s->bf, &s->smask);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &s->dss, &s->sref);
    ID3D11DeviceContext_RSGetState(c, &s->rs);
    ID3D11DeviceContext_IAGetInputLayout(c, &s->il);
    ID3D11DeviceContext_IAGetPrimitiveTopology(c, &s->topo);
    ID3D11DeviceContext_GetPredication(c, &s->pred, &s->pred_val);
}
static int g_dl_good;            /* DLSS has given at least one picture in this session */
static void ctx_restore(ID3D11DeviceContext *c, CtxState *s)
{
    int i;
    g_sc_raw = 1;   /* our own hooks: put back exactly what was bound */
    /* unbind everything first so that no resource is bound as input and output at the same time while rebinding */
    { ID3D11UnorderedAccessView *nul[8] = { 0 }; ID3D11RenderTargetView *nrt[8] = { 0 };
      ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 8, nul, NULL); ID3D11DeviceContext_OMSetRenderTargets(c, 8, nrt, NULL); }
    ID3D11DeviceContext_CSSetShader(c, s->cs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, s->ps, NULL, 0);
    ID3D11DeviceContext_VSSetShader(c, s->vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, s->gs, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, s->hs, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, s->ds, NULL, 0);
    STAGE_SET(c, VS, &s->vs_st); STAGE_SET(c, HS, &s->hs_st); STAGE_SET(c, DS, &s->ds_st);
    STAGE_SET(c, GS, &s->gs_st); STAGE_SET(c, PS, &s->ps_st); STAGE_SET(c, CS, &s->cs_st);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 8, s->cs_uav, NULL);
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, 16, s->vb, s->vb_stride, s->vb_off);
    ID3D11DeviceContext_IASetIndexBuffer(c, s->ib, s->ib_fmt, s->ib_off);
    ID3D11DeviceContext_OMSetRenderTargets(c, 8, s->rtv, s->dsv);
    ID3D11DeviceContext_RSSetViewports(c, s->nvp, s->vp);
    ID3D11DeviceContext_RSSetScissorRects(c, s->nsc, s->sc);
    ID3D11DeviceContext_OMSetBlendState(c, s->bs, s->bf, s->smask);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->dss, s->sref);
    ID3D11DeviceContext_RSSetState(c, s->rs);
    ID3D11DeviceContext_IASetInputLayout(c, s->il);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, s->topo);
    ID3D11DeviceContext_SetPredication(c, s->pred, s->pred_val);
    for (i = 0; i < 8; i++) { REL(s->rtv[i]); REL(s->cs_uav[i]); }
    for (i = 0; i < 16; i++) REL(s->vb[i]);
    REL(s->dsv);
    stage_release(&s->vs_st); stage_release(&s->hs_st); stage_release(&s->ds_st); stage_release(&s->gs_st); stage_release(&s->ps_st); stage_release(&s->cs_st);
    REL(s->cs); REL(s->ps); REL(s->vs); REL(s->gs); REL(s->hs); REL(s->ds); REL(s->ib);
    REL(s->bs); REL(s->dss); REL(s->rs); REL(s->il); REL(s->pred);
    g_sc_raw = 0; g_sc_on = s->sc_on;
}

static float halton(unsigned int i, unsigned int b) { float f = 1.0f, r = 0.0f; while (i) { f /= (float)b; r += f * (float)(i % b); i /= b; } return r; }

static void dl_fail(const char *what)   /* log the first few problems only */
{
    if (g_dl.errs++ < 6) LOG(log_s("dlss: "); log_s(what); log_s(g_dl.errs == 6 ? " (further errors not logged)" : ""));
}

/* DLSS cannot go on: the game must not stay at the small render size with its own blurry stretch, so the next frame start
 * applies the mode again, which now means the native size (mode_apply). A new pick in the menu tries DLSS again. */
static int g_up_in;   /* inside dlss_frame */
static int g_bf_on, g_bf_in, g_reapply, g_dl_stale;   /* 1.0.0: RT_BeginFrame hook state (hook_beginframe); g_bf_on = the per-frame work runs there, not in OMSetRenderTargets */
static void dl_stop(const char *why)
{
    if (g_dl.disabled) return;
    g_dl.disabled = 1; g_dl.why = why; g_dl.efail = 0;
    LOGC(log_s("dlss: switched off: "); log_s(why); log_s(". Back to the game's native resolution; pick a mode in the menu to try again"));
    g_reapply = 1;
}

static int tex_desc(ID3D11Resource *res, D3D11_TEXTURE2D_DESC *d)
{
    ID3D11Texture2D *t = NULL;
    memset(d, 0, sizeof *d);
    if (!res || FAILED(ID3D11Resource_QueryInterface(res, &IID_Tex2D_local, (void **)&t)) || !t) return 0;
    ID3D11Texture2D_GetDesc(t, d); ID3D11Texture2D_Release(t);
    return 1;
}

static DXGI_FORMAT uav_format(DXGI_FORMAT f)   /* UAVs cannot be sRGB or typeless; the copy back is bit-exact anyway */
{
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return f;
    }
}

static ID3D11ShaderResourceView *depth_view(void)   /* the game's hardware-depth SRV global; validated before use */
{
    ID3D11ShaderResourceView **pp = (ID3D11ShaderResourceView **)WH(A_DEPTH_SRV), *v, *q = NULL;
    if (!pp || !readable((BYTE *)pp, 8)) return NULL;
    v = *pp;
    if (!v || !readable((BYTE *)v, 8) || !readable(*(BYTE **)v, 8 * 4)) return NULL;
    if (FAILED(ID3D11ShaderResourceView_QueryInterface(v, &IID_SRV_local, (void **)&q))) return NULL;
    return q;
}

/* the game's object-velocity buffer ($VelocityObjects, written by moving/skinned objects within r_MotionBlurMaxViewDist;
 * x == 0 means "no object velocity", else prevUV - uv encoded sign*sqrt, *0.5 + 127/255 (Common.cfi EncodeMotionVector)) */
static ID3D11ShaderResourceView *velocity_view(UINT *vw, UINT *vh)
{
    BYTE **slot = (BYTE **)WH(A_VELOCITY_TEX), *t, *devtex; ID3D11ShaderResourceView *v, *q = NULL; int eye;
    static int logged, warned;
    if (!slot) return NULL;
    if (WH(A_STEREO_EYE) && readable(WH(A_STEREO_EYE), 4)) { eye = *(int *)WH(A_STEREO_EYE); if (eye == 1) slot++; }   /* unresolved: mono */
    if (!readable((BYTE *)slot, 8)) return NULL;
    t = *slot;
    if (!t || !readable(t, 0xd0)) return NULL;
    if (t[0x4e] != 0x0b && t[0x4e] != ETF_R16G16F) { if (!warned) { warned = 1; LOG(log_s("velocity: $VelocityObjects eTF is "); log_x(t[0x4e]); log_s(", expected 0xb/0xe: object motion vectors off")); } return NULL; }
    *vw = *(USHORT *)(t + CT_WIDTH); *vh = *(USHORT *)(t + CT_WIDTH + 2);
    v = *(ID3D11ShaderResourceView **)(t + CT_SRV);
    if (!v || !readable((BYTE *)v, 8) || !readable(*(BYTE **)v, 8 * 4)) return NULL;
    if (FAILED(ID3D11ShaderResourceView_QueryInterface(v, &IID_SRV_local, (void **)&q)) || !q) return NULL;
    if (!logged) {
        ID3D11Resource *res = NULL; D3D11_TEXTURE2D_DESC d; devtex = *(BYTE **)(t + CT_DEVTEX);
        logged = 1;
        ID3D11ShaderResourceView_GetResource(q, &res);
        LOG(log_s("velocity: $VelocityObjects "); log_u(*vw); log_s("x"); log_u(*vh); log_s(" eTF "); log_x(t[0x4e]); log_s(", srv "); log_x((ULONG_PTR)v); log_s(", resource "); log_x((ULONG_PTR)res);
            log_s(devtex && readable(devtex, 8) && *(ID3D11Resource **)devtex == res ? " (matches CTexture+0x30)" : " (CTexture+0x30 differs!)"));
        if (tex_desc(res, &d)) LOG(log_s("velocity: DXGI format "); log_u(d.Format); log_s(" "); log_u(d.Width); log_s("x"); log_u(d.Height); log_s(" bind "); log_x(d.BindFlags));
        REL(res);
    }
    return q;
}

static void dm_native_free(void);
static void mb_free(void);
static ID3D11Resource *mb_pass(ID3D11Device *dev, ID3D11DeviceContext *c, ID3D11Resource *shown, int hdr);
static void dl_release_feature(void)
{
    dm_native_free(); mb_free();
    if (g_dl.feature) { g_ngx.ReleaseFeature(g_dl.feature); g_dl.feature = NULL; }
    REL(g_dl.shp); REL(g_dl.shprtv); REL(g_dl.outsrv); g_dl.shp_failed = 0; REL(g_dl.finrtv); REL(g_dl.fin);
    REL(g_dl.out); REL(g_dl.mv); REL(g_dl.colsrv); REL(g_dl.col);
}

/* render preset hints (one per PerfQuality value, index = NGX PerfQuality: Perf, Balanced, Quality, UltraPerf, UltraQuality, DLAA) */
static const char *PRESET_PARAMS[6] = { "DLSS.Hint.Render.Preset.Performance", "DLSS.Hint.Render.Preset.Balanced", "DLSS.Hint.Render.Preset.Quality",
                                        "DLSS.Hint.Render.Preset.UltraPerformance", "DLSS.Hint.Render.Preset.UltraQuality", "DLSS.Hint.Render.Preset.DLAA" };
/* GeForce RTX 20 and 30 have no FP8 units: models M and L cost them so much that Performance can end up slower than no DLSS at all
 * (press tests of DLSS 4.5, January 2026). NVIDIA made M and L for RTX 40 and newer. The older cards get K in every mode. */
static int rtx_old(void) { return g_rtx >= 2000 && g_rtx < 4000; }
static unsigned int preset_value(int quality)   /* NVSDK_NGX_DLSS_Hint_Render_Preset value: A = 1 ... E 5, F 6, J 10, K 11, L 12, M 13; 0 = DLL default */
{
    static const unsigned int tf[6] = { 13, 11, 11, 12, 11, 11 };   /* M, K, K, L, K, K */
    static const unsigned int cnn[6] = { 5, 5, 5, 6, 6, 6 };          /* E, E, E, F, F, F */
    if (quality < 0 || quality > 5) quality = 0;
    if (g_cfg.preset == 0) return rtx_old() ? 11 : tf[quality];
    if (g_cfg.preset == 1) return cnn[quality];
    if (g_cfg.preset == 3) return (unsigned int)g_cfg.preset_val;
    return 0;
}
static void preset_apply(NGX_Parameter *p)
{
    int i; unsigned int v = preset_value(g_dl.quality); char letter[2]; static const char *kind[4] = { "Transformer", "CNN", "Default", "letter" };
    for (i = 0; i < 6; i++) p_set_u(p, PRESET_PARAMS[i], preset_value(i));
    letter[0] = v ? (char)('A' + v - 1) : '-'; letter[1] = 0;
    LOG(log_s("dlss: render preset "); log_s(kind[g_cfg.preset & 3]); log_s(": this mode gets preset "); log_s(v ? letter : "DLL default"); log_s(" (value "); log_u(v); log_s(g_cfg.preset == 0 && rtx_old() ? "), K in every mode on RTX 20 / 30" : ")"));
}
/* 1.0.0: the crash on switching modes (CreateFeature 0xbad00002 / 0xbad0000d, "CreateTexture2DResource failed", DXGI_ERROR_DEVICE_REMOVED;
 * reproduced on the PC 2026-12-23 after 11 and 36 quick switches). NGX reads the game's colour and depth textures through driver view
 * objects the D3D11 runtime does not track. On a mode switch the game destroyed those textures while the GPU was still running the last
 * upscale, and the device was lost. So: (1) before the game resizes its targets, wait until the GPU has finished and free the feature;
 * (2) hold a reference on every NGX input for 8 frames after its last use, for changes the plugin cannot see coming (save load, alt-tab). */
#define HOLD_MAX 12
static struct { ID3D11Resource *res; unsigned int last; } g_held[HOLD_MAX]; static unsigned int g_hold_now;
static void hold_input(ID3D11Resource *res)
{
    int i, k = -1;
    for (i = 0; i < HOLD_MAX; i++) { if (g_held[i].res == res) { g_held[i].last = g_hold_now; return; } if (!g_held[i].res && k < 0) k = i; }
    if (k < 0) { for (k = 0, i = 1; i < HOLD_MAX; i++) if ((int)(g_held[i].last - g_held[k].last) < 0) k = i; REL(g_held[k].res); }
    IUnknown_AddRef((IUnknown *)res); g_held[k].res = res; g_held[k].last = g_hold_now;
}
static void hold_age(int all) { int i; g_hold_now++; for (i = 0; i < HOLD_MAX; i++) if (g_held[i].res && (all || g_hold_now - g_held[i].last > 8)) REL(g_held[i].res); }
static void gpu_wait(ID3D11Device *dev, ID3D11DeviceContext *ctx)   /* everything submitted so far is finished; gives up after 1 s */
{
    D3D11_QUERY_DESC qd; ID3D11Query *q = NULL; BOOL b = FALSE; HRESULT hr = S_FALSE; DWORD t0 = GetTickCount();
    qd.Query = D3D11_QUERY_EVENT; qd.MiscFlags = 0;
    if (FAILED(ID3D11Device_CreateQuery(dev, &qd, &q)) || !q) return;
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)q); ID3D11DeviceContext_Flush(ctx);
    while ((hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q, &b, sizeof b, 0)) == S_FALSE && GetTickCount() - t0 < 1000) Sleep(0);
    if (hr != S_OK) LOG(log_s("dlss: waiting for the GPU before the switch: result "); log_x((ULONG_PTR)(DWORD)hr));
    ID3D11Query_Release(q);
}
/* debug build: the first place where the graphics device is found lost */
#ifdef KCDDLSS_DEBUG
static void dev_check(ID3D11Device *dev, const char *tag)
{
    static int said; HRESULT hr; ID3D11Device *d = dev;
    if (said || !d) return;
    hr = ID3D11Device_GetDeviceRemovedReason(d);
    if (hr != S_OK) { said = 1; LOG(log_s("DEVICE LOST, first seen at: "); log_s(tag); log_s(", reason "); log_x((ULONG_PTR)(DWORD)hr); log_s(", upscaled frame "); log_u(g_dl.frames)); }
}
#else
#define dev_check(d, t) ((void)0)
#endif
static void dl_drop_feature(void) { g_dl_stale = 1; }
static void oq_enter(void); static void oq_leave(void);   /* fg.h: OptiScaler's queues */
static void dl_retire(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
    g_dl_stale = 0;
    if (g_dl.feature) gpu_wait(dev, ctx);
    if (g_dl.feature) { dev_check(dev, "after the GPU wait, before ReleaseFeature"); }
    dl_release_feature(); hold_age(1); dev_check(dev, "after ReleaseFeature");
}
static int out_make(ID3D11Device *dev, UINT nw, UINT nh, DXGI_FORMAT fmt)
{
    D3D11_TEXTURE2D_DESC d; HRESULT hr; memset(&d, 0, sizeof d);
    d.Width = nw; d.Height = nh; d.MipLevels = 1; d.ArraySize = 1; d.Format = uav_format(fmt); d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    hr = ID3D11Device_CreateTexture2D(dev, &d, NULL, &g_dl.out);
    if (SUCCEEDED(hr) && g_dl.out) { g_dl.out_fmt = fmt; return 1; }
    LOG(log_s("dlss: output texture (format "); log_u(d.Format); log_s(") failed: hr "); log_x((ULONG_PTR)(DWORD)hr));
    g_dl.out = NULL; dl_release_feature(); dl_stop("no memory for the output texture"); return 0;
}
static int ensure_feature(ID3D11Device *dev, ID3D11DeviceContext *ctx, UINT rw, UINT rh, UINT nw, UINT nh, DXGI_FORMAT fmt)
{
    D3D11_TEXTURE2D_DESC d; D3D11_SUBRESOURCE_DATA init; void *zero; NGX_Result r; float ratio; HRESULT hr;
    static const char *qname[] = { "Performance", "Balanced", "Quality", "UltraPerformance", "UltraQuality", "DLAA" };
    if (!g_dl_stale && g_dl.feature && g_dl.dev == dev && g_dl.rw == rw && g_dl.rh == rh && g_dl.nw == nw && g_dl.nh == nh) {
        static int said;
        if (g_dl.out_fmt == fmt) return 1;
        /* only the format is another one: HDR went on or off, or a loading screen between two HDR pictures. DLSS itself stays */
        hold_input((ID3D11Resource *)g_dl.out); REL(g_dl.shp); REL(g_dl.shprtv); REL(g_dl.outsrv); REL(g_dl.out); g_dl.reset = 1;
        if (said < 8) { said++; LOG(log_s("dlss: the picture is now format "); log_u(fmt); log_s(fmt == DXGI_FORMAT_R16G16B16A16_FLOAT ? " (HDR)" : "")); }
        return out_make(dev, nw, nh, fmt);
    }
    if (g_dl.dev == dev) dl_retire(dev, ctx);
    else { dl_release_feature(); hold_age(1); g_dl_stale = 0; }   /* another device: the old one is not drawing any more */
    if (g_ngx.dev != dev || !g_ngx.inited) {
        WCHAR desc[64]; UINT vendor = device_vendor(dev, desc, 64);
        LOG(log_s("dlss: renderer device "); log_x((ULONG_PTR)dev); log_s(" vendor "); log_x(vendor); log_s(" \""); log_w(desc); log_s("\""));
        if (vendor != 0x10de && !core_any_gpu()) { dl_stop("not an NVIDIA card and no OptiScaler"); return 0; }
        ngx_init(dev);
    }
    if (!g_ngx.available) { dl_stop(ngx_why()); return 0; }
    if (!g_dl.params && (g_ngx.AllocateParameters(&g_dl.params) != NGX_OK || !g_dl.params)) { dl_stop("NGX gave no parameter block"); return 0; }
    ratio = (float)nw / (float)rw;
    g_dl.quality = ratio >= 2.9f ? 3 : ratio >= 1.9f ? 0 : ratio >= 1.6f ? 1 : ratio >= 1.2f ? 2 : 5;
    if (g_cfg.mode >= 0 && g_cfg.mode <= MODE_LAST) g_dl.quality = mode_quality(g_cfg.mode);
    if (g_dl.quality != 4) ngx_log_optimal(nw, nh, g_dl.quality, qname[g_dl.quality], NULL, NULL);
    preset_apply(g_dl.params);
    p_set_u(g_dl.params, "Width", rw); p_set_u(g_dl.params, "Height", rh);
    p_set_u(g_dl.params, "OutWidth", nw); p_set_u(g_dl.params, "OutHeight", nh);
    /* 0.7.4: UltraQuality (mode 4, 0.83) is created as PerfQuality Quality: DLSS 310 refuses value 4 (0xbad00010, tested 2026-11-08);
     * the DLL takes any render size, the value only picks the model/preset hint (Quality's K / E) */
    p_set_i(g_dl.params, "PerfQualityValue", g_dl.quality == 4 ? 2 : g_dl.quality);
    p_set_i(g_dl.params, "DLSS.Feature.Create.Flags", DLSS_FLAGS);
    p_set_u(g_dl.params, "DLSS.Enable.Output.Subrects", 0);
    dev_check(dev, "before CreateFeature");
    oq_enter();
    r = g_ngx.CreateFeature(ctx, NGX_FEATURE_SUPERSAMPLING, g_dl.params, &g_dl.feature);
    oq_leave();
    LOGC(log_s("dlss: CreateFeature "); log_u(rw); log_s("x"); log_u(rh); log_s(" -> "); log_u(nw); log_s("x"); log_u(nh); log_s(" "); log_s(g_dl.quality == 4 ? "UltraQuality (as Quality)" : qname[g_dl.quality]);
        log_s(", flags "); log_x(DLSS_FLAGS); log_s(": result "); log_x(r));
    if (r != NGX_OK) { HRESULT rr = ID3D11Device_GetDeviceRemovedReason(dev); if (rr != S_OK) LOG(log_s("dlss: the graphics device is lost, reason "); log_x((ULONG_PTR)(DWORD)rr)); }
    if (r != NGX_OK || !g_dl.feature) { g_dl.feature = NULL; dl_stop("DLSS could not be created (CreateFeature, result above)"); return 0; }
    if (!out_make(dev, nw, nh, fmt)) return 0;
    zero = VirtualAlloc(NULL, (SIZE_T)rw * rh * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);   /* zero-filled */
    memset(&d, 0, sizeof d);
    d.Width = rw; d.Height = rh; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_R16G16_FLOAT; d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    init.pSysMem = zero; init.SysMemPitch = rw * 4; init.SysMemSlicePitch = 0;
    hr = ID3D11Device_CreateTexture2D(dev, &d, zero ? &init : NULL, &g_dl.mv);
    if (zero) VirtualFree(zero, 0, MEM_RELEASE);
    if (FAILED(hr) || !g_dl.mv) { LOG(log_s("dlss: motion-vector texture failed: hr "); log_x((ULONG_PTR)(DWORD)hr); ); g_dl.mv = NULL; dl_release_feature(); dl_stop("no memory for the motion-vector texture"); return 0; }
    g_dl.dev = dev; g_dl.rw = rw; g_dl.rh = rh; g_dl.nw = nw; g_dl.nh = nh;
    g_dl.phases = (int)(8.0f * ((float)nw / (float)rw) * ((float)nh / (float)rh));
    if (g_dl.phases < 8) g_dl.phases = 8;
    if (g_dl.phases > 64) g_dl.phases = 64;
    g_dl.phase = 0; g_dl.reset = 1; g_dl.jx = g_dl.jy = 0; g_dl.pjx = g_dl.pjy = 0;
    LOG(log_s("dlss: ready, output format "); log_u(fmt); log_s(" (ours "); log_u(uav_format(fmt)); log_s("), "); log_i(g_dl.phases); log_s(" jitter phases"));
    return 1;
}

/* ---- Milestone 1b: camera motion vectors (own full-screen pass, compiled at run time with D3DCompile) ----
 * For every render-res pixel: take the hardware depth, rebuild the clip position (uv, depth), apply the
 * reprojection matrix (uv/depth of this frame -> uv of the previous frame, built on the CPU from the game's
 * current and previous view-projection matrices), write (prevUV - uv) * renderSize in pixels to the RG16F
 * motion-vector texture (MVLowRes, MV.Scale 1). Where the game has object velocity ($VelocityObjects) a later
 * milestone replaces the camera vector. All D3D state we touch is saved/restored around the pass. */
static const char MV_HLSL[] =
"#pragma pack_matrix(row_major)\n"
"cbuffer C : register(b0) { float4x4 M; float2 size; float2 velSize; float useVel; float pad; float dil; float nz; };\n"
"Texture2D<float> depthTex : register(t0);\n"
"Texture2D<float2> velTex : register(t1);\n"
"struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
"V vs(uint id : SV_VertexID) { V o; float2 t = float2((id << 1) & 2, id & 2); o.uv = t; o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
"float2 dec(float2 e) { e = (e - 127.0 / 255.0) * 2.0; return e * e * (e > 0 ? float2(1, 1) : float2(-1, -1)); }\n"
"float2 qe(float2 v) { return sqrt(abs(v)) * 0.016 + 0.0001; }\n"   /* rounding error of the game's 8-bit square-root code */
"bool part(float2 a, float2 b) { float t = dot(a, b) / max(dot(b, b), 1e-12); return t > 0 && t < 1 && all(abs(a - t * b) <= qe(a) + t * qe(b)); }\n"   /* a is a fraction of b */
"float2 ps(V i) : SV_Target {\n"
"  float d = depthTex.Load(int3(i.pos.xy, 0));\n"
"  float4 p = mul(float4(i.uv, d, 1), M);\n"
"  float2 mv = p.xy / p.w - i.uv;\n"
"  if (useVel > 0) {\n"
"    float2 e = velTex.Load(int3(i.uv * velSize, 0));\n"
"    if (e.x != 0) {\n"
"      float2 own = dec(e), best = own; float bl = dot(own, own);\n"
"      float wc = nz / max(d, 1e-7), tol = 0.15 + 0.01 * wc;\n"
"      bool still = all(abs(own - mv) <= qe(mv));\n"
"      for (int y = -4; y <= 4; y++) for (int x = -4; x <= 4; x++) {\n"
"        if (abs(x) > dil || abs(y) > dil) continue;\n"
"        float2 n = velTex.Load(int3(i.uv * velSize + float2(x, y), 0));\n"
"        if (n.x == 0) continue;\n"
"        float2 v = dec(n); float l = dot(v, v);\n"
"        if (l <= bl) continue;\n"
"        float wn = nz / max(depthTex.Load(int3(i.pos.xy + float2(x, y) * size / velSize, 0)), 1e-7);\n"
"        if (wn > wc + tol) continue;\n"
"        if (wn < wc - tol && (still || !part(own, v))) continue;\n"
"        bl = l; best = v;\n"
"      }\n"
"      if (pad > 0) return (best - mv) * size;\n"
"      float2 cp = mv * size; if (dot(cp, cp) < 4 || any(abs(best - mv) > qe(mv))) mv = best; }\n"   /* an object that stands still while the camera pans: the camera's exact vector, not its 8-bit copy (up to 3 pixels off) */

"    else if (pad > 0) return float2(0, 0);\n"
"  }\n"
"  return mv * size;\n"
"}\n";
typedef HRESULT (WINAPI *PFN_D3DCompile)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *, UINT, UINT, ID3D10Blob **, ID3D10Blob **);
static struct {
    ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11Buffer *cb; ID3D11RenderTargetView *rtv; ID3D11Texture2D *rtv_of;
    int failed;
} g_mv;
typedef struct { float m[16]; float size[2]; float velSize[2]; float useVel; float pad; float dil; float nz; } MvConst;   /* nz: metres = nz / depth (reversed, infinite far plane) */
/* 0.8.2 (BUG-6, hair/beard wobble): alpha-blended materials (hair, beards) write their velocity multiplied by the texture alpha
 * (CommonMotionBlurPass.cfi: OutputVelocityRT(cur, prev, fAlpha * diffuse alpha)), fine for motion blur, wrong for an upscaler:
 * every strand reports a different fraction of the head's motion (seen in a dump: beard edge, sideburns, eyebrows at 0-60 % of the
 * face's vector). VelocityDilate N: each object-velocity pixel takes the longest vector among the object-velocity pixels within
 * N pixels (the opaque skin / hair core next to it). Measured at 1594x896: radius 2 repairs 93 %, 3 99 %, 4 all of them.
 * -1 (default) = by render height: 3 up to 900 lines, 4 above. 0 = off.
 * 1.2.0: only from a neighbour at the same depth (15 cm + 1 % of the distance), or from one in front when this pixel's vector is a
 * fraction of the neighbour's: hair over a far background. Without that a still person beside a walking one, or a face beside a
 * swinging arm, got the other one's vector. */
#if DBG
static int g_vtr, g_vtr_n;   /* viewtrace */
#endif
static float g_prev_view[16], g_prev_proj[16], g_prev_cam[3]; static int g_have_prev;   /* camera of the last frame (get_view_proj) */
static int vdil_radius(UINT rh) { int r = g_vdil; if (r < 0) r = rh > 900 ? 4 : 3; if (r > 4) r = 4; return r; }
#if DBG
static int g_vdump, g_mvdump, g_vstat_want, g_vcand;
static UINT g_vb[4];   /* vstat box in render pixels (x0 y0 x1 y1), all 0 = whole frame */
static int g_dump_req;   /* `dump` console command: save the DLSS input/output next frame */
static float g_jt_sx = -1.0f, g_jt_sy = 1.0f;   /* test: factors on the jitter reported to the upscaler (`jsx v`, `jsy v`) */
#else
#define g_mvdump 0
#define g_vstat_want 0
#define g_vcand 0
#define g_dump_req 0
#define g_jt_sx (-1.0f)   /* the game's x offset has the other sign */
#define g_jt_sy 1.0f
#endif

static void mv_release(void) { REL(g_mv.vs); REL(g_mv.ps); REL(g_mv.cb); REL(g_mv.rtv); g_mv.rtv_of = NULL; }

static int mv_compile(ID3D11Device *dev)
{
    HMODULE dc = GetModuleHandleW(L"d3dcompiler_47.dll"); PFN_D3DCompile compile; ID3D10Blob *code = NULL, *err = NULL; HRESULT hr; D3D11_BUFFER_DESC bd;
    if (g_mv.vs && g_mv.ps && g_mv.cb) return 1;
    if (g_mv.failed) return 0;
    if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    if (!compile) { LOG(log_s("mv: D3DCompile not available: camera motion vectors off (zeros)")); g_mv.failed = 1; return 0; }
    hr = compile(MV_HLSL, sizeof MV_HLSL - 1, "kcd_dlss_mv", NULL, NULL, "vs", "vs_5_0", (1 << 15) /* OPTIMIZATION_LEVEL3 */, 0, &code, &err);
    if (FAILED(hr) || !code) { LOG(log_s("mv: vertex shader compile failed: "); if (err) log_s((const char *)ID3D10Blob_GetBufferPointer(err))); REL(err); g_mv.failed = 1; return 0; }
    hr = ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_mv.vs);
    REL(code); REL(err);
    if (FAILED(hr)) { LOG(log_s("mv: CreateVertexShader failed: hr "); log_x((ULONG_PTR)(DWORD)hr)); g_mv.failed = 1; return 0; }
    hr = compile(MV_HLSL, sizeof MV_HLSL - 1, "kcd_dlss_mv", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &code, &err);
    if (FAILED(hr) || !code) { LOG(log_s("mv: pixel shader compile failed: "); if (err) log_s((const char *)ID3D10Blob_GetBufferPointer(err))); REL(err); mv_release(); g_mv.failed = 1; return 0; }
    hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_mv.ps);
    REL(code); REL(err);
    if (FAILED(hr)) { LOG(log_s("mv: CreatePixelShader failed: hr "); log_x((ULONG_PTR)(DWORD)hr)); mv_release(); g_mv.failed = 1; return 0; }
    memset(&bd, 0, sizeof bd);
    bd.ByteWidth = sizeof(MvConst); bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    hr = ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_mv.cb);
    if (FAILED(hr)) { LOG(log_s("mv: constant buffer failed: hr "); log_x((ULONG_PTR)(DWORD)hr)); mv_release(); g_mv.failed = 1; return 0; }
    LOG(log_s("mv: shaders compiled (vs_5_0/ps_5_0), camera motion vectors on"));
    return 1;
}

/* draws the motion vectors into g_dl.mv; M = 4x4 row-major reprojection (uv,depth,1,1 row vector -> prev uv) */
static int mv_target(ID3D11Device *dev)   /* the view our vectors are written through */
{
    if (g_mv.rtv_of == g_dl.mv && g_mv.rtv) return 1;
    REL(g_mv.rtv); g_mv.rtv_of = NULL;
    if (FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_dl.mv, NULL, &g_mv.rtv))) { g_mv.rtv = NULL; dl_fail("mv: render target view failed"); return 0; }
    g_mv.rtv_of = g_dl.mv;
    return 1;
}
/* no usable camera in this frame: "nothing moved" is a better guess than the vectors of an older frame */
static void mv_clear(ID3D11Device *dev, ID3D11DeviceContext *ctx) { static const float zero[4]; if (mv_target(dev)) ID3D11DeviceContext_ClearRenderTargetView(ctx, g_mv.rtv, zero); }
static void mv_pass(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11ShaderResourceView *depth, ID3D11ShaderResourceView *vel, UINT vw, UINT vh, const float *M, UINT rw, UINT rh)
{
    MvConst c; D3D11_VIEWPORT vp; ID3D11ShaderResourceView *srv0[2] = { depth, vel }; ID3D11Buffer *cb0[1]; ID3D11RenderTargetView *rt[1];
    if (!mv_compile(dev) || !mv_target(dev)) return;
    memcpy(c.m, M, sizeof c.m); c.size[0] = (float)rw; c.size[1] = (float)rh;
    c.velSize[0] = (float)vw; c.velSize[1] = (float)vh; c.useVel = (vel && vw && vh) ? 1.0f : 0.0f; c.pad = (g_vstat_want > 0 && !g_mvdump) ? 1.0f : 0.0f;   /* vstat: object minus camera vector */
    c.dil = (float)vdil_radius(rh); c.nz = g_prev_proj[14] < 0 ? -g_prev_proj[14] : g_prev_proj[14];   /* this frame's projection: get_view_proj ran before */
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)g_mv.cb, 0, NULL, &c, 0, 0);
    rt[0] = g_mv.rtv; cb0[0] = g_mv.cb;
    vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)rw; vp.Height = (float)rh; vp.MinDepth = 0; vp.MaxDepth = 1;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, NULL);
    ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_mv.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_mv.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, cb0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 2, srv0);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    srv0[0] = srv0[1] = NULL; ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 2, srv0);
    rt[0] = NULL; ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);   /* unbind: DLSS reads g_dl.mv next */
}

/* ---- Blue-frame probe (diagnostic, CHANGES row 36): every frame the colour input and the DLSS output are point-sampled
 * on a 32x18 grid into tiny render targets, copied to staging and read back one frame later. A frame whose input is
 * blue-dominant is logged; the first 3 such frames have their full colour input (kept in a 2-deep staging ring)
 * written as KCDDLSS_blue_N.ppm next to the plugin. */
#if DBG
static unsigned int g_bmask[16]; static unsigned int g_bmask_n; static int g_bind_logged;   /* bind_check(), below */
static unsigned int g_fxh_n;
#endif

#if DBG
static void fx_log_state(unsigned int back);
#endif
static int g_fx_wrapped; static unsigned int g_fx_wrap_calls;   /* post effects module, below */
static void hook_ctx(ID3D11DeviceContext *ctx); static float mip_bias_now(void); static float g_css_last_bias; static int g_sc_n; static unsigned int g_sc_subst;   /* mip bias module, below */
#if DBG   /* blue-frame probe: debug build only */
#define PW 32
#define PH 18
static const char PROBE_HLSL[] =
"cbuffer C : register(b0) { float2 size; float2 pad; };\n"
"Texture2D<float4> colTex : register(t0);\n"
"struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
"V vs(uint id : SV_VertexID) { V o; float2 t = float2((id << 1) & 2, id & 2); o.uv = t; o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
"float4 ps(V i) : SV_Target { return colTex.Load(int3(int2(i.uv * size), 0)); }\n";
static struct {
    ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11Buffer *cb;
    ID3D11Texture2D *rt_in, *rt_out, *st_in[2], *st_out[2], *ring[2]; ID3D11RenderTargetView *rtv_in, *rtv_out; ID3D11ShaderResourceView *out_srv;
    ID3D11Texture2D *out_of; UINT rw, rh; DXGI_FORMAT fmt; int failed; unsigned int logs, dumps, frames;
    int pbi, pr, pg, pb, pflag;   /* previous frame's input stats, and whether it was flagged */
    int hist[16][4]; unsigned int hn; int after;   /* last 16 frames: blue%, mean r/g/b; frames still to log after a spike */
} g_pr;
static void probe_release(void)
{
    REL(g_pr.vs); REL(g_pr.ps); REL(g_pr.cb); REL(g_pr.rt_in); REL(g_pr.rt_out); REL(g_pr.rtv_in); REL(g_pr.rtv_out); REL(g_pr.out_srv);
    REL(g_pr.st_in[0]); REL(g_pr.st_in[1]); REL(g_pr.st_out[0]); REL(g_pr.st_out[1]); REL(g_pr.ring[0]); REL(g_pr.ring[1]); g_pr.out_of = NULL; g_pr.rw = g_pr.rh = 0;
}
#endif
static void utoa_w(char *dst, unsigned int v) { char t[12]; int i = 0; if (!v) t[i++] = '0'; while (v) { t[i++] = (char)('0' + v % 10); v /= 10; } while (i) *dst++ = t[--i]; *dst = 0; }
#if DBG
static int probe_tex(ID3D11Device *dev, UINT w, UINT h, DXGI_FORMAT fmt, UINT bind, UINT usage, UINT cpu, ID3D11Texture2D **out)
{
    D3D11_TEXTURE2D_DESC d; memset(&d, 0, sizeof d);
    d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = fmt; d.SampleDesc.Count = 1; d.Usage = usage; d.BindFlags = bind; d.CPUAccessFlags = cpu;
    return SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &d, NULL, out)) && *out;
}
static int probe_init(ID3D11Device *dev, const D3D11_TEXTURE2D_DESC *cd)
{
    HMODULE dc = GetModuleHandleW(L"d3dcompiler_47.dll"); PFN_D3DCompile compile; ID3D10Blob *code = NULL, *err = NULL; HRESULT hr; D3D11_BUFFER_DESC bd;
    if (g_pr.failed) return 0;
    if (g_pr.rw == cd->Width && g_pr.rh == cd->Height && g_pr.fmt == cd->Format && g_pr.vs) return 1;
    probe_release();
    if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    if (!compile) { g_pr.failed = 1; return 0; }
    hr = compile(PROBE_HLSL, sizeof PROBE_HLSL - 1, "kcd_dlss_probe", NULL, NULL, "vs", "vs_5_0", (1 << 15), 0, &code, &err);
    if (FAILED(hr) || !code) { REL(err); g_pr.failed = 1; DLOG(log_s("probe: vs compile failed")); return 0; }
    hr = ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_pr.vs); REL(code); REL(err);
    if (FAILED(hr)) { g_pr.failed = 1; return 0; }
    hr = compile(PROBE_HLSL, sizeof PROBE_HLSL - 1, "kcd_dlss_probe", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &code, &err);
    if (FAILED(hr) || !code) { REL(err); g_pr.failed = 1; DLOG(log_s("probe: ps compile failed")); return 0; }
    hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_pr.ps); REL(code); REL(err);
    if (FAILED(hr)) { g_pr.failed = 1; return 0; }
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_pr.cb))) { g_pr.failed = 1; return 0; }
    if (!probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, 0, &g_pr.rt_in) ||
        !probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, 0, &g_pr.rt_out) ||
        !probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.st_in[0]) ||
        !probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.st_in[1]) ||
        !probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.st_out[0]) ||
        !probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.st_out[1]) ||
        !probe_tex(dev, cd->Width, cd->Height, cd->Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.ring[0]) ||
        !probe_tex(dev, cd->Width, cd->Height, cd->Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.ring[1]) ||
        FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_pr.rt_in, NULL, &g_pr.rtv_in)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_pr.rt_out, NULL, &g_pr.rtv_out))) {
        DLOG(log_s("probe: resource creation failed: probe off")); probe_release(); g_pr.failed = 1; return 0;
    }
    g_pr.rw = cd->Width; g_pr.rh = cd->Height; g_pr.fmt = cd->Format;
    DLOG(log_s("probe: ready (32x18 colour probe of input and output, full-frame ring for dumps)"));
    return 1;
}
static void probe_draw(ID3D11DeviceContext *ctx, ID3D11ShaderResourceView *src, ID3D11RenderTargetView *rtv, UINT w, UINT h)
{
    float c[4]; D3D11_VIEWPORT vp; ID3D11ShaderResourceView *srv0[1] = { src }; ID3D11Buffer *cb0[1] = { g_pr.cb }; ID3D11RenderTargetView *rt[1] = { rtv };
    c[0] = (float)w; c[1] = (float)h; c[2] = c[3] = 0;
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)g_pr.cb, 0, NULL, c, 0, 0);
    vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = PW; vp.Height = PH; vp.MinDepth = 0; vp.MaxDepth = 1;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, NULL);
    ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_pr.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0); ID3D11DeviceContext_HSSetShader(ctx, NULL, NULL, 0); ID3D11DeviceContext_DSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_pr.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, cb0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, srv0);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    srv0[0] = NULL; ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, srv0);
    rt[0] = NULL; ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
}
/* blue-dominant fraction (percent) over the centre rows of a mapped 32x18 RGBA8 probe, plus mean RGB */
static int probe_stats(const BYTE *p, UINT pitch, int *mr, int *mg, int *mb)
{
    int x, y, blue = 0, n = 0; unsigned int sr = 0, sg = 0, sb = 0;
    for (y = PH * 3 / 10; y < PH * 88 / 100; y++) for (x = 0; x < PW; x++) {
        const BYTE *q = p + y * pitch + x * 4; int r = q[0], g = q[1], b = q[2], m = r > g ? r : g;
        sr += r; sg += g; sb += b; n++;
        if (b > 60 && b * 100 > m * 115) blue++;
    }
    if (!n) return 0;
    *mr = (int)(sr / n); *mg = (int)(sg / n); *mb = (int)(sb / n);
    return blue * 100 / n;
}
static BYTE half8(WORD h) { int e = (h >> 10) & 31; return (BYTE)((h & 0x8000) || !e ? 0 : e >= 15 ? 255 : ((1024 + (h & 1023)) * 255) >> (25 - e)); }   /* 0..1 -> 0..255, brighter = 255 */
static void dump_ppm(ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, UINT w, UINT h, const WCHAR *tag, int bgra)   /* 8-bit RGBA/BGRA or 16-bit float staging texture -> KCDDLSS_<tag>.ppm */
{
    D3D11_TEXTURE2D_DESC td; D3D11_MAPPED_SUBRESOURCE m; WCHAR path[MAX_PATH + 48]; HANDLE f; char hdr[48], num[12]; DWORD wr; UINT y, x; BYTE *row; int r0 = bgra ? 2 : 0, b0 = bgra ? 0 : 2;
    ID3D11Texture2D_GetDesc(tex, &td);
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)tex, 0, D3D11_MAP_READ, 0, &m))) return;
    path[0] = 0; wcat(path, MAX_PATH + 48, g_dir); wcat(path, MAX_PATH + 48, L"\\KCDDLSS_"); wcat(path, MAX_PATH + 48, tag); wcat(path, MAX_PATH + 48, L".ppm");
    f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)tex, 0); return; }
    hdr[0] = 'P'; hdr[1] = '6'; hdr[2] = '\n'; hdr[3] = 0; utoa_w(num, w); lstrcatA(hdr, num); lstrcatA(hdr, " "); utoa_w(num, h); lstrcatA(hdr, num); lstrcatA(hdr, "\n255\n");
    WriteFile(f, hdr, lstrlenA(hdr), &wr, NULL);
    row = VirtualAlloc(NULL, w * 3, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (row) for (y = 0; y < h; y++) {
        const BYTE *src = (const BYTE *)m.pData + y * m.RowPitch;
        if (td.Format == DXGI_FORMAT_R16G16B16A16_FLOAT) for (x = 0; x < w * 3; x++) row[x] = half8(((const WORD *)src)[x / 3 * 4 + x % 3]);
        else for (x = 0; x < w; x++) { row[x * 3] = src[x * 4 + r0]; row[x * 3 + 1] = src[x * 4 + 1]; row[x * 3 + 2] = src[x * 4 + b0]; }
        WriteFile(f, row, w * 3, &wr, NULL);
    }
    if (row) VirtualFree(row, 0, MEM_RELEASE);
    CloseHandle(f);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)tex, 0);
    LOG(log_s("dump: wrote "); log_w(path); log_s(" ("); log_u(w); log_s("x"); log_u(h); log_s(")"));
}
/* `dump` console command (0.6.0): the DLSS colour input (render size) and our output (native size) as PPM, next to the plugin */
static void dump_frame(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *col_res, const D3D11_TEXTURE2D_DESC *cd)
{
    ID3D11Texture2D *st = NULL; D3D11_TEXTURE2D_DESC od; int bgra;
    g_dump_req = 0;
    bgra = (cd->Format == 87 || cd->Format == 88 || cd->Format == 90 || cd->Format == 91);   /* B8G8R8A8 UNORM/UNORM_SRGB, TYPELESS */
    if (!(cd->Format == 27 || cd->Format == 28 || cd->Format == 29 || cd->Format == DXGI_FORMAT_R16G16B16A16_FLOAT || bgra)) {   /* 27 = R8G8B8A8_TYPELESS (the game's colour target), 16-bit float with KCDHDR (its output is still squeezed) */ LOG(log_s("dump: colour format "); log_u(cd->Format); log_s(" is not 8-bit RGBA/BGRA: not dumped")); return; }
    if (probe_tex(dev, cd->Width, cd->Height, cd->Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &st)) {
        ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)st, col_res); dump_ppm(ctx, st, cd->Width, cd->Height, L"in", bgra); REL(st);
    } else LOG(log_s("dump: staging texture for the input failed"));
    if (g_dl.out && tex_desc((ID3D11Resource *)g_dl.out, &od) && probe_tex(dev, od.Width, od.Height, od.Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &st)) {
        ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)st, (ID3D11Resource *)g_dl.out); dump_ppm(ctx, st, od.Width, od.Height, L"out", od.Format == 87 || od.Format == 91); REL(st);
    } else LOG(log_s("dump: staging texture for the output failed"));
}
/* `vstat N` (0.8.2): for the next N frames read $VelocityObjects back and log the mean decoded object velocity (render pixels,
 * pixels with x != 0 only) before and after the jitter correction, next to the jitter of this and the previous frame. On a still
 * character the corrected mean must be ~0. */
static float half2f(USHORT h)
{
    union { UINT u; float f; } v; UINT s = (UINT)(h >> 15) << 31, e = (h >> 10) & 31, m = h & 1023;
    if (e == 0) { if (!m) v.u = s; else { int k = 0; while (!(m & 1024)) { m <<= 1; k++; } v.u = s | ((UINT)(113 - k) << 23) | ((m & 1023) << 13); } }
    else if (e == 31) v.u = s | 0x7f800000u | (m << 13);
    else v.u = s | ((e + 112) << 23) | (m << 13);
    return v.f;
}
static void vstat_frame(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11ShaderResourceView *vsrv, UINT rw, UINT rh)
{
    ID3D11Resource *res = NULL; ID3D11Texture2D *st = NULL; D3D11_TEXTURE2D_DESC d; D3D11_MAPPED_SUBRESOURCE m; UINT x, y, n = 0, big = 0; double sx = 0, sy = 0, ax = 0, ay = 0; HANDLE f = INVALID_HANDLE_VALUE; BYTE *line = NULL; DWORD wr;
    if (!vsrv) { LOG(log_s("vstat: no velocity view")); return; }
    ID3D11ShaderResourceView_GetResource(vsrv, &res);
    if (!res || !tex_desc(res, &d) || d.Format != 34 /* R16G16_FLOAT */) { LOG(log_s("vstat: velocity buffer is not R16G16_FLOAT (VelocityPatch 0?)")); REL(res); return; }
    if (!probe_tex(dev, d.Width, d.Height, d.Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &st)) { LOG(log_s("vstat: staging texture failed")); REL(res); return; }
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)st, res); REL(res);
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &m))) { REL(st); return; }
    if (g_vdump) {   /* `vdump`: KCDDLSS_vel.ppm, R/G = 128 + 64 per pixel of motion x/y, B = 255 where object velocity exists */
        WCHAR path[MAX_PATH + 48]; char hdr[48], num[12];
        g_vdump = 0; path[0] = 0; wcat(path, MAX_PATH + 48, g_dir); wcat(path, MAX_PATH + 48, L"\\KCDDLSS_vel.ppm");
        f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        line = VirtualAlloc(NULL, d.Width * 3, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (f != INVALID_HANDLE_VALUE && line) { hdr[0] = 'P'; hdr[1] = '6'; hdr[2] = '\n'; hdr[3] = 0; utoa_w(num, d.Width); lstrcatA(hdr, num); lstrcatA(hdr, " "); utoa_w(num, d.Height); lstrcatA(hdr, num); lstrcatA(hdr, "\n255\n"); WriteFile(f, hdr, lstrlenA(hdr), &wr, NULL); LOG(log_s("vdump: writing KCDDLSS_vel.ppm")); }
    }
    for (y = 0; y < d.Height; y++) {
        const USHORT *row = (const USHORT *)((const BYTE *)m.pData + y * m.RowPitch);
        if (f != INVALID_HANDLE_VALUE && line) {
            for (x = 0; x < d.Width; x++) {
                float ex = 0, ey = 0; int r, g;
                if (row[x * 2]) { ex = (half2f(row[x * 2]) - 127.0f / 255.0f) * 2.0f; ey = (half2f(row[x * 2 + 1]) - 127.0f / 255.0f) * 2.0f; ex = ex * ex * (ex > 0 ? 1.0f : -1.0f) * (float)rw; ey = ey * ey * (ey > 0 ? 1.0f : -1.0f) * (float)rh; }
                r = 128 + (int)(ex * 64.0f); g = 128 + (int)(ey * 64.0f); if (r < 0) r = 0; if (r > 255) r = 255; if (g < 0) g = 0; if (g > 255) g = 255;
                line[x * 3] = (BYTE)r; line[x * 3 + 1] = (BYTE)g; line[x * 3 + 2] = row[x * 2] ? 255 : 0;
            }
            WriteFile(f, line, d.Width * 3, &wr, NULL);
        }
        for (x = 0; x < d.Width; x++) {
            float ex, ey;
            if (g_vb[2] && (x < g_vb[0] || x >= g_vb[2] || y < g_vb[1] || y >= g_vb[3])) continue;
            if (!row[x * 2]) continue;
            ex = (half2f(row[x * 2]) - 127.0f / 255.0f) * 2.0f; ey = (half2f(row[x * 2 + 1]) - 127.0f / 255.0f) * 2.0f;
            ex = ex * ex * (ex > 0 ? 1.0f : -1.0f) * (float)rw; ey = ey * ey * (ey > 0 ? 1.0f : -1.0f) * (float)rh;
            if (ex > 4.0f || ex < -4.0f || ey > 4.0f || ey < -4.0f) { big++; continue; }   /* really moving: not part of the still-object mean */
            n++; sx += ex; sy += ey; ax += ex < 0 ? -ex : ex; ay += ey < 0 ? -ey : ey;
        }
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0); REL(st);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (line) VirtualFree(line, 0, MEM_RELEASE);
    if (n) { sx /= n; sy /= n; ax /= n; ay /= n; }
    LOG(log_s("vstat: "); log_u(n); log_s(" px (+"); log_u(big); log_s(" over 4 px) of "); log_u(d.Width); log_s("x"); log_u(d.Height);
        log_s(", mean mpx "); log_i((int)(sx * 1000)); log_s(" "); log_i((int)(sy * 1000)); log_s(" (abs "); log_i((int)(ax * 1000)); log_s(" "); log_i((int)(ay * 1000));
        log_s("), jitter mpx "); log_i((int)(g_dl.jx * 1000)); log_s(" "); log_i((int)(g_dl.jy * 1000)); log_s(", prev "); log_i((int)(g_dl.pjx * 1000)); log_s(" "); log_i((int)(g_dl.pjy * 1000));
        log_s(""));
}

/* second vstat line: the MV pass drew (object vector - camera vector) in pixels for this frame (0 where there is no object velocity) */
static void vdiff_frame(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
    ID3D11Texture2D *st = NULL; D3D11_TEXTURE2D_DESC d; D3D11_MAPPED_SUBRESOURCE m; UINT x, y, n = 0, big = 0, h1 = 0, h2 = 0; double sx = 0, sy = 0, ax = 0, ay = 0;
    if (!g_dl.mv || !tex_desc((ID3D11Resource *)g_dl.mv, &d) || d.Format != 34) { LOG(log_s("vdiff: MV texture is not R16G16_FLOAT")); return; }
    if (!probe_tex(dev, d.Width, d.Height, d.Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &st)) return;
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)st, (ID3D11Resource *)g_dl.mv);
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &m))) { REL(st); return; }
    if (g_mvdump) {   /* the vectors DLSS gets this frame: KCDDLSS_mv.ppm, same scale as KCDDLSS_vel.ppm */
        WCHAR path[MAX_PATH + 48]; char hdr[48], num[12]; HANDLE f; DWORD wr; BYTE *line = VirtualAlloc(NULL, d.Width * 3, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        g_mvdump = 0; path[0] = 0; wcat(path, MAX_PATH + 48, g_dir); wcat(path, MAX_PATH + 48, L"\\KCDDLSS_mv.ppm");
        f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE && line) {
            hdr[0] = 'P'; hdr[1] = '6'; hdr[2] = '\n'; hdr[3] = 0; utoa_w(num, d.Width); lstrcatA(hdr, num); lstrcatA(hdr, " "); utoa_w(num, d.Height); lstrcatA(hdr, num); lstrcatA(hdr, "\n255\n"); WriteFile(f, hdr, lstrlenA(hdr), &wr, NULL);
            for (y = 0; y < d.Height; y++) {
                const USHORT *row = (const USHORT *)((const BYTE *)m.pData + y * m.RowPitch);
                for (x = 0; x < d.Width; x++) { int r = 128 + (int)(half2f(row[x * 2]) * 64.0f), g = 128 + (int)(half2f(row[x * 2 + 1]) * 64.0f); if (r < 0) r = 0; if (r > 255) r = 255; if (g < 0) g = 0; if (g > 255) g = 255; line[x * 3] = (BYTE)r; line[x * 3 + 1] = (BYTE)g; line[x * 3 + 2] = 0; }
                WriteFile(f, line, d.Width * 3, &wr, NULL);
            }
            LOG(log_s("vdump: wrote KCDDLSS_mv.ppm, dilation radius "); log_i(vdil_radius(d.Height)));
        }
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        if (line) VirtualFree(line, 0, MEM_RELEASE);
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0); REL(st); return;
    }
    for (y = 0; y < d.Height; y++) {
        const USHORT *row = (const USHORT *)((const BYTE *)m.pData + y * m.RowPitch);
        for (x = 0; x < d.Width; x++) {
            float ex, ey, a;
            if (g_vb[2] && (x < g_vb[0] || x >= g_vb[2] || y < g_vb[1] || y >= g_vb[3])) continue;
            if (!(row[x * 2] & 0x7fff) && !(row[x * 2 + 1] & 0x7fff)) continue;
            ex = half2f(row[x * 2]); ey = half2f(row[x * 2 + 1]);
            a = (ex < 0 ? -ex : ex) + (ey < 0 ? -ey : ey);
            if (a > 0.25f) h1++;
            if (a > 1.0f) h2++;
            if (a > 8.0f) { big++; continue; }
            n++; sx += ex; sy += ey; ax += ex < 0 ? -ex : ex; ay += ey < 0 ? -ey : ey;
        }
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0); REL(st);
    if (n) { sx /= n; sy /= n; ax /= n; ay /= n; }
    LOG(log_s("vdiff: object - camera vector on "); log_u(n); log_s(" px (+"); log_u(big); log_s(" over 8 px): mean mpx "); log_i((int)(sx * 1000)); log_s(" "); log_i((int)(sy * 1000));
        log_s(", mean abs mpx "); log_i((int)(ax * 1000)); log_s(" "); log_i((int)(ay * 1000)); log_s(", px over 0.25: "); log_u(h1); log_s(", over 1: "); log_u(h2));
}

/* jitter test (2026-11-09, user: "jitter is not creating new detail"): `jtest N` copies the DLSS colour input of the next N
 * frames into staging textures (cheap, no stall between frames), records the jitter the plugin reported to DLSS for each
 * frame plus the renderer's jitter float2 and the m20/m21 of the jittered (R+0x160) and unjittered (post snapshot)
 * projection, then writes KCDDLSS_jt_NN.ppm and one log line per frame. `jfixx v` / `jfixy v` hold a fixed jitter
 * (pixels), `jfix off` returns to the Halton sequence. */
#define JT_MAX 32
static struct { int want, n, fixed; float fx, fy; ID3D11Texture2D *st[JT_MAX]; float jx[JT_MAX], jy[JT_MAX], rx[JT_MAX], ry[JT_MAX], p20[JT_MAX], p21[JT_MAX], u20[JT_MAX], u21[JT_MAX]; int bgra; } g_jt;
static void jt_frame(ID3D11Device *dev, ID3D11DeviceContext *ctx, BYTE *self, ID3D11Resource *col_res, const D3D11_TEXTURE2D_DESC *cd)
{
    int k = g_jt.n, i; const float *U = (const float *)WH(A_POST_PROJ);
    if (!g_jt.want) return;
    g_jt.bgra = (cd->Format == 87 || cd->Format == 88 || cd->Format == 90 || cd->Format == 91);
    if (k < g_jt.want && k < JT_MAX) {
        if (!probe_tex(dev, cd->Width, cd->Height, cd->Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_jt.st[k])) { LOG(log_s("jtest: staging texture failed")); g_jt.want = k; }
        else {
            ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_jt.st[k], col_res);
            g_jt.jx[k] = g_dl.jx; g_jt.jy[k] = g_dl.jy;
            g_jt.rx[k] = *(float *)(self + 0xf20); g_jt.ry[k] = *(float *)(self + 0xf24);
            g_jt.p20[k] = *(float *)(self + 0x180); g_jt.p21[k] = *(float *)(self + 0x184);
            g_jt.u20[k] = U[8]; g_jt.u21[k] = U[9];
            g_jt.n = ++k;
        }
    }
    if (k < g_jt.want) return;
    for (i = 0; i < k; i++) {
        WCHAR tag[8]; float hw = (float)cd->Width * 500.0f, hh = (float)cd->Height * 500.0f;
        tag[0] = 'j'; tag[1] = 't'; tag[2] = '_'; tag[3] = (WCHAR)('0' + i / 10); tag[4] = (WCHAR)('0' + i % 10); tag[5] = 0;
        LOG(log_s("jtest: frame "); log_i(i); log_s(" reported jitter mpx "); log_i((int)(g_jt.jx[i] * 1000)); log_s(" "); log_i((int)(g_jt.jy[i] * 1000));
            log_s(" | renderer f20/f24 as mpx "); log_i((int)(g_jt.rx[i] * hw)); log_s(" "); log_i((int)(g_jt.ry[i] * hh));
            log_s(" | proj R+0x160 m20/m21 as mpx "); log_i((int)(g_jt.p20[i] * hw)); log_s(" "); log_i((int)(g_jt.p21[i] * hh));
            log_s(" | unjittered m20/m21 as mpx "); log_i((int)(g_jt.u20[i] * hw)); log_s(" "); log_i((int)(g_jt.u21[i] * hh)));
        dump_ppm(ctx, g_jt.st[i], cd->Width, cd->Height, tag, g_jt.bgra);
        REL(g_jt.st[i]); g_jt.st[i] = NULL;
    }
    LOG(log_s("jtest: done, "); log_i(k); log_s(" frames"));
    g_jt.want = 0; g_jt.n = 0;
}
/* called inside the saved-state window, after EvaluateFeature */
static void probe_frame(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11ShaderResourceView *csrv, ID3D11Resource *col_res, const D3D11_TEXTURE2D_DESC *cd)
{
    unsigned int cur, prev; D3D11_MAPPED_SUBRESOURCE mi, mo; int bi, bo, r1, g1, b1, r2, g2, b2;
    if (!g_cfg.probe || !probe_init(dev, cd)) return;
    if (g_pr.out_of != g_dl.out) {
        D3D11_SHADER_RESOURCE_VIEW_DESC sd; memset(&sd, 0, sizeof sd);
        sd.Format = uav_format(g_dl.out_fmt); sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
        REL(g_pr.out_srv);
        if (FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dl.out, &sd, &g_pr.out_srv))) { g_pr.out_srv = NULL; return; }
        g_pr.out_of = g_dl.out;
    }
    cur = g_pr.frames & 1; prev = cur ^ 1;
    probe_draw(ctx, csrv, g_pr.rtv_in, cd->Width, cd->Height);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_pr.st_in[cur], (ID3D11Resource *)g_pr.rt_in);
    probe_draw(ctx, g_pr.out_srv, g_pr.rtv_out, g_dl.nw, g_dl.nh);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_pr.st_out[cur], (ID3D11Resource *)g_pr.rt_out);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_pr.ring[cur], col_res);
    if (g_pr.frames > 0) {
        if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_pr.st_in[prev], 0, D3D11_MAP_READ, 0, &mi))) {
            bi = probe_stats((const BYTE *)mi.pData, mi.RowPitch, &r1, &g1, &b1);
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_pr.st_in[prev], 0);
            bo = -1; r2 = g2 = b2 = 0;
            if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_pr.st_out[prev], 0, D3D11_MAP_READ, 0, &mo))) {
                bo = probe_stats((const BYTE *)mo.pData, mo.RowPitch, &r2, &g2, &b2);
                ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_pr.st_out[prev], 0);
            }
            /* a one-frame glitch = the input jumps away from the previous frame (blue fraction or mean colour) and the
             * previous frame itself was not flagged (so loading screens / sky shots do not count) */
            { int dblue = bi - g_pr.pbi, dsum = (r1 - g_pr.pr) + (g1 - g_pr.pg) + (b1 - g_pr.pb), hue = (b1 - r1) - (g_pr.pb - g_pr.pr), pbi0 = g_pr.pbi;
              int spike = g_pr.frames > 1 && !g_pr.pflag && (dblue >= 12 || dblue <= -12 || hue >= 12 || hue <= -12 || dsum >= 60 || dsum <= -60);
              unsigned int hi = g_pr.hn & 15, k;
              g_pr.pflag = spike; g_pr.pbi = bi; g_pr.pr = r1; g_pr.pg = g1; g_pr.pb = b1;
              g_pr.hist[hi][0] = bi; g_pr.hist[hi][1] = r1; g_pr.hist[hi][2] = g1; g_pr.hist[hi][3] = b1; g_pr.hn++;
              if (g_pr.after > 0 && --g_pr.after == 0) {   /* 8 frames after a spike: print them, oldest first */
                  DLOG(log_s("probe: after spike, frames "); log_u(g_dl.frames - 8); log_s(".."); log_u(g_dl.frames - 1); log_s(" input r/g/b:");
                      for (k = 8; k >= 1; k--) { int *e = g_pr.hist[(g_pr.hn - k) & 15]; log_s(" "); log_i(e[1]); log_s("/"); log_i(e[2]); log_s("/"); log_i(e[3]); });
              }
            if (spike && g_pr.logs < 40) {
                g_pr.logs++; g_pr.after = 8;
                DLOG(log_s("probe: SPIKE frame "); log_u(g_dl.frames - 1); log_s(": prev input blue "); log_i(pbi0); log_s("% -> input blue "); log_i(bi); log_s("% mean "); log_i(r1); log_s("/"); log_i(g1); log_s("/"); log_i(b1);
                    log_s(", output blue "); log_i(bo); log_s("% mean "); log_i(r2); log_s("/"); log_i(g2); log_s("/"); log_i(b2); log_s(", reset "); log_i(g_dl.reset); log_s("; previous 7 frames r/g/b:");
                    for (k = 8; k >= 2; k--) { int *e = g_pr.hist[(g_pr.hn - k) & 15]; log_s(" "); log_i(e[1]); log_s("/"); log_i(e[2]); log_s("/"); log_i(e[3]); }
                    log_s("; bind masks last 8 hooks (spike frame = 2nd last):"); for (k = 8; k >= 1; k--) { log_s(" "); log_x(g_bmask[(g_bmask_n - k) & 15]); });
                DLOG(log_s("postfx: game FX state last 4 hooks (spike frame = 2nd last):"); for (k = 4; k >= 1; k--) fx_log_state(k));
                if (g_pr.dumps < 4 && g_dl.reset == 0) { WCHAR tag[8] = L"blue_0"; g_pr.dumps++; tag[5] = (WCHAR)('0' + g_pr.dumps % 10); dump_ppm(ctx, g_pr.ring[prev], cd->Width, cd->Height, tag, 0); }
            } else if (g_pr.frames == 2 || (g_pr.frames % 600) == 0) {
                DLOG(log_s("probe: frame "); log_u(g_dl.frames - 1); log_s(" input blue "); log_i(bi); log_s("% mean "); log_i(r1); log_s("/"); log_i(g1); log_s("/"); log_i(b1);
                    log_s(", output blue "); log_i(bo); log_s("% mean "); log_i(r2); log_s("/"); log_i(g2); log_s("/"); log_i(b2); log_s(", game FX"); if (g_fxh_n) fx_log_state(1); if (g_fx_wrapped >= 0) { log_s(" wrapped Render calls "); log_u(g_fx_wrap_calls); });
            } }
        }
    }
    g_pr.frames++;
}
#else
#define probe_frame(dev, ctx, csrv, col_res, cd) ((void)0)
#define dump_frame(dev, ctx, res, cd) ((void)0)
#define jt_frame(dev, ctx, self, res, cd) ((void)0)
#define vstat_frame(dev, ctx, v, w, h) ((void)0)
#define vdiff_frame(dev, ctx) ((void)0)
#endif

/* ---- Sharpening (1.2.0) ----
 * NVIDIA took the sharpening out of DLSS (the Sharpness value does nothing since 2.5.1), so the plugin does it: AMD's RCAS (FidelityFX
 * FSR 1, MIT licence) on the upscaled picture, before the game draws its UI. RCAS sharpens less where there is already a strong edge, so
 * it makes no halos. It works on display values, which is what this picture has. k = strength 0..1.
 * HDR (with the KCDHDR plugin): the picture is still sRGB-encoded with 1 = paper white, but highlights go on above it, to 10 and more. DLSS
 * without its HDR mode and RCAS want 0..1. fold() squeezes the colour before DLSS: everything up to 0.86 only gets the factor 0.7 (so DLSS sees the
 * picture it knows), highlights go smoothly into the rest, white at 0.68; unfold() after the sharpening is the exact way back. The strongest
 * channel decides, so colours keep their tint. DLSS's own HDR mode wants linear light and would give sun-lit edges a far bigger weight. */
static const char SHARP_HLSL[] =
"cbuffer C : register(b0) { float k; float hdr; float2 pad; };\n"
"float mx3(float3 c) { return max(c.r, max(c.g, c.b)); }\n"
"float3 fold(float3 c) { c = max(c, 0); float m = mx3(c), t = (m * 0.7 - 0.6) / 0.4; return c * (t > 0 ? (0.6 + 0.4 * t / (1 + t)) / m : 0.7); }\n"
"float3 unfold(float3 c) { c = max(c, 0); float y = mx3(c), u = (min(y, 0.992) - 0.6) / 0.4; return c * (u > 0 ? (0.6 + 0.4 * u / (1 - u)) / (0.7 * y) : 1 / 0.7); }\n"
"Texture2D<float4> t : register(t0);\n"
"float4 vs(uint id : SV_VertexID) : SV_Position { float2 u = float2((id << 1) & 2, id & 2); return float4(u * float2(2, -2) + float2(-1, 1), 0, 1); }\n"
"float l(float3 c) { return c.g + 0.5 * (c.r + c.b); }\n"
"float4 ps(float4 pos : SV_Position) : SV_Target {\n"
"  int2 s; t.GetDimensions(s.x, s.y); int2 p = int2(pos.xy), m = s - 1;\n"
"  float4 c = t.Load(int3(p, 0)); float3 e = c.rgb;\n"
"  float3 b = t.Load(int3(clamp(p + int2(0, -1), 0, m), 0)).rgb, d = t.Load(int3(clamp(p + int2(-1, 0), 0, m), 0)).rgb;\n"
"  float3 f = t.Load(int3(clamp(p + int2(1, 0), 0, m), 0)).rgb, h = t.Load(int3(clamp(p + int2(0, 1), 0, m), 0)).rgb;\n"
"  float3 mn = min(min(b, d), min(f, h)), mx = max(max(b, d), max(f, h));\n"
"  float3 lo = min(mn, e) / max(4 * mx, 1e-4), hi = (1 - max(mx, e)) / min(4 * mn - 4, -1e-4);\n"
"  float3 lobe3 = max(-lo, hi); float lobe = clamp(max(lobe3.r, max(lobe3.g, lobe3.b)), -0.1875, 0) * k;\n"
"  float bl = l(b), dl = l(d), fl = l(f), hl = l(h), el = l(e);\n"          /* single noisy pixels (film grain, DLSS leftovers) get half of it */
"  float r = max(max(max(bl, dl), max(fl, hl)), el) - min(min(min(bl, dl), min(fl, hl)), el);\n"
"  lobe *= 1 - 0.5 * saturate(abs(0.25 * (bl + dl + fl + hl) - el) / max(r, 1e-4));\n"
"  e = (lobe * (b + d + f + h) + e) / (4 * lobe + 1);\n"
"  return float4(hdr > 0 ? unfold(e) : e, c.a);\n"
"}\n"
"float4 psf(float4 pos : SV_Position) : SV_Target { float4 c = t.Load(int3(pos.xy, 0)); return float4(fold(c.rgb), c.a); }\n";
static struct { ID3D11Device *dev; ID3D11VertexShader *vs; ID3D11PixelShader *ps, *fold; ID3D11Buffer *cb; int failed; } g_sh;
static int sharp_init(ID3D11Device *dev)
{
    HMODULE dc; PFN_D3DCompile compile; ID3D10Blob *v = NULL, *p = NULL, *f = NULL, *err = NULL; D3D11_BUFFER_DESC bd; const char *at = "D3DCompile";
    if (g_sh.dev == dev && (g_sh.ps || g_sh.failed)) return !g_sh.failed;
    REL(g_sh.vs); REL(g_sh.ps); REL(g_sh.fold); REL(g_sh.cb); g_sh.dev = dev; g_sh.failed = 1;
    dc = GetModuleHandleW(L"d3dcompiler_47.dll"); if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (compile && SUCCEEDED(compile(SHARP_HLSL, sizeof SHARP_HLSL - 1, "kcd_dlss_sharp", NULL, NULL, "vs", "vs_5_0", (1 << 15), 0, &v, &err)) && v
        && SUCCEEDED(compile(SHARP_HLSL, sizeof SHARP_HLSL - 1, "kcd_dlss_sharp", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &p, &err)) && p
        && SUCCEEDED(compile(SHARP_HLSL, sizeof SHARP_HLSL - 1, "kcd_dlss_fold", NULL, NULL, "psf", "ps_5_0", (1 << 15), 0, &f, &err)) && f) {
        at = "create";
        if (SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(v), ID3D10Blob_GetBufferSize(v), NULL, &g_sh.vs))
            && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_sh.cb))
            && SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(f), ID3D10Blob_GetBufferSize(f), NULL, &g_sh.fold))
            && SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(p), ID3D10Blob_GetBufferSize(p), NULL, &g_sh.ps))) g_sh.failed = 0;
    }
    LOG(log_s(g_sh.failed ? "sharpen: shader failed at " : "sharpen: shader ready"); if (g_sh.failed) { log_s(at); if (err) { log_s(": "); log_s((const char *)ID3D10Blob_GetBufferPointer(err)); } });
    REL(v); REL(p); REL(f); REL(err);
    return !g_sh.failed;
}
static void sharp_pass(ID3D11DeviceContext *ctx, ID3D11PixelShader *ps, ID3D11ShaderResourceView *from, ID3D11RenderTargetView *to, UINT w, UINT h, float strength, int hdr)
{
    D3D11_VIEWPORT vp; ID3D11RenderTargetView *rt[1]; ID3D11ShaderResourceView *sr[1]; ID3D11Buffer *cb[1]; float k[4] = { 0, 0, 0, 0 };
    k[0] = strength > 1 ? 1 : strength; k[1] = hdr ? 1.0f : 0.0f;
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)g_sh.cb, 0, NULL, k, 0, 0);
    vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)w; vp.Height = (float)h; vp.MinDepth = 0; vp.MaxDepth = 1;
    rt[0] = to; sr[0] = from; cb[0] = g_sh.cb;
    { static ID3D11UnorderedAccessView *const none[8]; ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 8, none, NULL); }   /* an upscaler may leave its output bound there: it could not be read then */
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, NULL);
    ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_sh.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, cb);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, sr);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    sr[0] = NULL; ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, sr);
    rt[0] = NULL; ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
}
static int sharp_ready(ID3D11Device *dev)   /* shaders and the texture for the finished picture */
{
    D3D11_TEXTURE2D_DESC d;
    if (g_dl.shp_failed || !sharp_init(dev)) return 0;
    if (g_dl.shp) return 1;
    ID3D11Texture2D_GetDesc(g_dl.out, &d); d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &d, NULL, &g_dl.shp)) && SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_dl.shp, NULL, &g_dl.shprtv))
        && SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dl.out, NULL, &g_dl.outsrv))) return 1;
    REL(g_dl.shp); REL(g_dl.shprtv); REL(g_dl.outsrv); g_dl.shp_failed = 1; dl_fail("sharpen: texture failed, no sharpening"); return 0;
}
/* HDR: DLSS's colour input, folded. NULL = cannot (then DLSS gets the picture as it is and cuts the highlights) */
static ID3D11Resource *hdr_fold(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11ShaderResourceView *col, UINT w, UINT h)
{
    if (!col || !sharp_ready(dev)) return NULL;
    if (!g_dl.fin) {
        D3D11_TEXTURE2D_DESC d; memset(&d, 0, sizeof d);
        d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(ID3D11Device_CreateTexture2D(dev, &d, NULL, &g_dl.fin)) || FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_dl.fin, NULL, &g_dl.finrtv))) { REL(g_dl.fin); REL(g_dl.finrtv); dl_fail("HDR: texture failed"); return NULL; }
    }
    sharp_pass(ctx, g_sh.fold, col, g_dl.finrtv, w, h, 0, 1);
    return (ID3D11Resource *)g_dl.fin;
}
/* the picture to show: DLSS's output, or the sharpened (HDR: also unfolded) copy of it. Called inside the saved-state window. */
static ID3D11Resource *sharpen(ID3D11Device *dev, ID3D11DeviceContext *ctx, int hdr)
{
    if ((!(g_cfg.sharpness > 0) && !hdr) || !sharp_ready(dev)) return (ID3D11Resource *)g_dl.out;
    sharp_pass(ctx, g_sh.ps, g_dl.outsrv, g_dl.shprtv, g_dl.nw, g_dl.nh, g_cfg.sharpness > 0 ? g_cfg.sharpness : 0, hdr);
    return (ID3D11Resource *)g_dl.shp;
}

/* ---- 4x4 row-major float matrices (CryEngine Matrix44 convention: row vector * matrix) ---- */
static void m4_mul(float *r, const float *a, const float *b)
{
    int i, j, k;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) { float s = 0; for (k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j]; r[i * 4 + j] = s; }
}
static int m4d_inverse(double *out, const double *m)   /* general inverse via cofactors */
{
    double inv[16], det; int i;
    inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];
    det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
    if (det > -1e-30 && det < 1e-30) return 0;
    det = 1.0 / det;
    for (i = 0; i < 16; i++) out[i] = inv[i] * det;
    return 1;
}

static int m4_inverse(float *out, const float *m)
{
    double a[16], b[16]; int i;
    for (i = 0; i < 16; i++) a[i] = m[i];
    if (!m4d_inverse(b, a)) return 0;
    for (i = 0; i < 16; i++) out[i] = (float)b[i];
    return 1;
}
static void m4d_mul(double *r, const double *a, const double *b)
{
    int i, j, k;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) { double s = 0; for (k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j]; r[i * 4 + j] = s; }
}
static void m4d_from(double *r, const float *a, const float *b)   /* r = a * b */
{
    double x[16], y[16]; int i;
    for (i = 0; i < 16; i++) { x[i] = a[i]; y[i] = b[i]; }
    m4d_mul(r, x, y);
}

/* Reprojection for the shader: row vector (uv.x, uv.y, depth, 1) * M -> previous clip position (divide by w = prev uv).
 * M = uvToNdc * inverse(viewProjCur) * viewProjPrev * ndcToUv, all row-major, both matrices WITHOUT jitter. */
static void build_reprojection(float *M, const double *viewProjCur, const double *viewProjPrev)
{
    /* All in double. The camera is kilometres from the origin: in float (until 2.0.1) inverse(cur) * prev was not 1 for a camera at rest, but moved near
     * surfaces by 0.1 to 2 pixels in every frame, so the upscaler averaged their detail away (BUG-18: the table of the dice game, seen from half a metre). */
    static const double uvToNdc[16] = { 2,0,0,0,  0,-2,0,0,  0,0,1,0,  -1,1,0,1 };
    static const double ndcToUv[16] = { 0.5,0,0,0,  0,-0.5,0,0,  0,0,1,0,  0.5,0.5,0,1 };
    double inv[16], t1[16], t2[16], m[16]; int i;
    if (!m4d_inverse(inv, viewProjCur)) { memset(M, 0, 64); M[0] = M[5] = M[10] = M[15] = 1; return; }   /* identity: zero motion */
    m4d_mul(t1, uvToNdc, inv); m4d_mul(t2, t1, viewProjPrev); m4d_mul(m, t2, ndcToUv);
    for (i = 0; i < 16; i++) M[i] = (float)m[i];
}

/* Camera matrices (static analysis 2026-11-08, agent report in WORKING_NOTES): at post-processing begin the game
 * snapshots the current view matrix to WHGame+0x34b95b8 and the UNJITTERED projection to WHGame+0x34b95f8 (both
 * row-major 4x4, row-vector convention). Its own "previous view" slot (renderer+0xaa0) is already overwritten with this
 * frame's view by the time the upscale runs, so we keep our own previous view AND previous projection (the game
 * ignores FOV changes; we do not). Returns 0 (zero motion, DLSS reset) on the first frame or after a camera cut. */
static void cam_pos(const float *V, float *c)
{
    int k;
    for (k = 0; k < 3; k++) c[k] = -(V[12] * V[k * 4 + 0] + V[13] * V[k * 4 + 1] + V[14] * V[k * 4 + 2]);
}
static void cam_lost(void) { if (g_have_prev) g_dl.reset = 1; g_have_prev = 0; }   /* one reset now, one when the camera is back; in between the picture may settle */
/* 1.2.0: is this frame a camera cut? Dialogues and cutscenes jump between places a few metres apart (until 1.1.0 only 25 m counted, so the last
 * shot shone through the new one). d = the camera's step in metres, dt = seconds since the last frame. What counts is the part of the step that
 * the movement so far does not explain: riding, falling and jumping stay near 0. Turning alone is no cut (the reprojection handles it).
 * After a hitch the game's step and the time on this thread can be a frame apart, therefore two speeds and a range of times.
 * A false alarm costs one frame without history, a missed cut several with ghosts of the old picture. */
#if DBG
static int g_camtr;   /* debug console: camtrace N = one line for each of the next N frames */
#endif
static float g_cam_v[2][3], g_cam_dt[2]; static int g_cam_skip = 1; static LARGE_INTEGER g_cam_t;
static float cam_time(void)
{
    LARGE_INTEGER t, f; float dt = 0.016f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f);
    if (g_cam_t.QuadPart && f.QuadPart) dt = (float)(t.QuadPart - g_cam_t.QuadPart) / (float)f.QuadPart;
    g_cam_t = t; return dt < 0.001f ? 0.001f : dt > 0.1f ? 0.1f : dt;
}
static int cam_test(const float *V, const float *P, const float *d, float dt, float *o)   /* no side effects: also asked before the upscale (cam_ahead). o: step, unexplained step, turn, zoom */
{
    float lo = dt, hi = dt, lim, s2, m2, turn = 0, z; int i, k, cut = 0;
    for (i = 0; i < 2; i++) { if (g_cam_dt[i] > hi) hi = g_cam_dt[i]; if (g_cam_dt[i] > 0 && g_cam_dt[i] < lo) lo = g_cam_dt[i]; }
    m2 = s2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    for (i = 0; i < 2; i++) {
        const float *v = g_cam_v[i]; float vv = v[0] * v[0] + v[1] * v[1] + v[2] * v[2], t, m = 0;
        if (vv < 1e-6f) continue;
        t = (d[0] * v[0] + d[1] * v[1] + d[2] * v[2]) / vv; if (t < lo) t = lo; if (t > hi * 1.5f) t = hi * 1.5f;
        for (k = 0; k < 3; k++) { float q = d[k] - v[k] * t; m += q * q; }
        if (m < m2) m2 = m;
    }
    for (k = 0; k < 3; k++) turn += V[k * 4 + 2] * g_prev_view[k * 4 + 2];
    z = g_prev_proj[5] != 0 ? P[5] / g_prev_proj[5] : 1.0f; lim = 0.6f + 5.0f * hi;
    if (s2 >= 25.0f * 25.0f) cut = 1;
    else if (!g_cam_skip)                                         /* the frame after a cut learns the new speed */
        cut = (s2 > lim * lim && m2 > lim * lim)                  /* another speaker */
           || (s2 > 0.16f && m2 > 0.16f && turn < 0.906f)         /* 40 cm and 25 degrees at once: the reverse shot */
           || z > 1.25f || z < 0.8f;                              /* another lens on the same axis */
    else { lim = 1.0f + 20.0f * hi; cut = s2 > lim * lim || (s2 > 0.16f && turn < 0.906f) || z > 1.25f || z < 0.8f; }   /* 2.0.4: a second cut right after the first (one frame from another camera): only what no speed can explain */
    o[0] = s2; o[1] = m2; o[2] = turn; o[3] = z; return cut;
}
static int cam_cut(const float *V, const float *P, const float *d, float dt)   /* d = NULL: there was no camera in the last frame */
{
    float o[4], s2, m2, turn, z; int k, cut = 0;
    if (d) cut = cam_test(V, P, d, dt, o);
    g_cam_dt[1] = g_cam_dt[0]; g_cam_dt[0] = dt;
    if (!d) { memset(g_cam_v, 0, sizeof g_cam_v); g_cam_skip = 1; return 0; }
    s2 = o[0]; m2 = o[1]; turn = o[2]; z = o[3];
    for (k = 0; k < 3; k++) { g_cam_v[1][k] = cut ? 0 : g_cam_v[0][k]; g_cam_v[0][k] = cut ? 0 : d[k] / dt; }
    g_cam_skip = cut;
    if (cut) { static unsigned n; if (++n <= (DBG ? 200 : 6)) LOG(log_s("mv: camera cut "); log_u(n); log_s(": step "); log_i((int)(s2 * 100)); log_s(" unexplained "); log_i((int)(m2 * 100)); log_s(" (m2 x100), turn cos x1000 "); log_i((int)(turn * 1000));
                                          log_s(", zoom x1000 "); log_i((int)(z * 1000)); log_s(", ms "); log_i((int)(dt * 1000)); log_s(", frame "); log_u(g_dl.frames)); }
#if DBG
    if (g_camtr > 0) { g_camtr--; LOG(log_s("cam mb "); log_u((unsigned int)g_mb_hid); log_s(" miss 0")); LOG(log_s("cam f "); log_u(g_dl.frames); log_s(" pos cm "); for (k = 0; k < 3; k++) { log_i((int)((g_prev_cam[k] + d[k]) * 100)); log_s(" "); } log_s("fwd "); for (k = 0; k < 3; k++) { log_i((int)(V[k * 4 + 2] * 1000)); log_s(" "); }
        log_s("lens "); log_i((int)(P[5] * 1000)); log_s(" step cm2 "); log_i((int)(s2 * 10000)); log_s(" turn "); log_i((int)(turn * 1000)); log_s(" ms "); log_i((int)(dt * 1000)); log_s(cut ? " CUT" : "")); }
#endif
    return cut;
}
/* before the upscale of a frame: its camera against the one of the frame before. 0 = not known, 1 = the same shot, 2 = a cut */
static int cam_ahead(const float *V, const float *P)
{
    float cur[3], d[3], o[4], dt; LARGE_INTEGER t, f; int i;
    if (!g_have_prev || P[0] == 0 || P[5] == 0 || P[14] == 0) return 0;
    cam_pos(V, cur); for (i = 0; i < 3; i++) d[i] = cur[i] - g_prev_cam[i];
    QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); dt = g_cam_t.QuadPart && f.QuadPart ? (float)(t.QuadPart - g_cam_t.QuadPart) / (float)f.QuadPart : 0.016f;
    return cam_test(V, P, d, dt < 0.001f ? 0.001f : dt > 0.1f ? 0.1f : dt, o) ? 2 : 1;
}
static int get_view_proj(BYTE *self, double *viewProjCur, double *viewProjPrev)
{
    const float *V = (const float *)WH(A_POST_VIEW), *P = (const float *)WH(A_POST_PROJ);
    float d[3], cur[3], dt; int ok = 0;
    (void)self;
    if (!V || !P || !readable((const BYTE *)V, 64) || !readable((const BYTE *)P, 64)) { cam_lost(); return 0; }
    if (P[0] == 0 || P[5] == 0 || P[14] == 0) { cam_lost(); if (g_dl.frames < 2) LOG(log_s("mv: projection snapshot not a perspective matrix (p00/p11/p32 zero): zero vectors")); return 0; }
    cam_pos(V, cur);
    if (g_dl.frames < 2) LOG(log_s("mv: proj p00 "); log_i((int)(P[0] * 1000)); log_s(" p11 "); log_i((int)(P[5] * 1000)); log_s(" p22 "); log_i((int)(P[10] * 1000)); log_s(" p23 "); log_i((int)(P[11] * 1000));
                             log_s(" p32 "); log_i((int)(P[14] * 1000)); log_s(" (milli); view row3 "); log_i((int)V[12]); log_s(" "); log_i((int)V[13]); log_s(" "); log_i((int)V[14]); log_s(", camera "); log_i((int)cur[0]); log_s(" "); log_i((int)cur[1]); log_s(" "); log_i((int)cur[2]));
    /* camera world position c = -t * R^T (row-vector view matrix: p_view = p_world * R + t). The raw translation row
     * is -c*R and swings with every rotation when the camera is kilometres from the origin (0.3.1 bug: a reset per turn). */
    dt = cam_time();
    if (g_have_prev) {
        d[0] = cur[0] - g_prev_cam[0]; d[1] = cur[1] - g_prev_cam[1]; d[2] = cur[2] - g_prev_cam[2];
        if (!cam_cut(V, P, d, dt)) { m4d_from(viewProjCur, V, P); m4d_from(viewProjPrev, g_prev_view, g_prev_proj); ok = 1; } else {
            g_dl.reset = 1; g_dl.hold = 0;
#if DBG
            if (g_cut_jt) { g_jt.want = g_cut_jt > JT_MAX ? JT_MAX : g_cut_jt; g_jt.n = 0; g_cut_jt = 0; }
#endif
        }
    } else { g_dl.reset = 1; cam_cut(V, P, NULL, dt); }
    memcpy(g_prev_cam, cur, sizeof cur);
    memcpy(g_prev_view, V, 64); memcpy(g_prev_proj, P, 64); g_have_prev = 1;
#if DBG
    g_vtr_n = 0;
#endif
    return ok;
}

#if DBG
static void cvars_dump_once(void);
#endif
static void cvars_exec_once(void);
static void cmdfile_poll(void);
static void fx_set(const char *name, int mode, const char *src);
static void mode_apply(int mode, const char *src);
static void dlssmode_sync(int mode);
static void dlsspreset_sync(void);
static void *cvar_find(const char *name);
static void gi_set(int on, const char *src);
static int g_startup_done;
static UINT g_mode_rw, g_mode_rh;   /* render size the current mode asked for (watchdog) */
static UINT g_mode_nw, g_mode_nh;   /* output size that render size was computed from */
static UINT g_true_nw, g_true_nh;   /* 0.7.1: the real output size = the native-size target the stretch hook saw while upscaling. The
                                     * renderer's native fields lag one frame behind a r_FullscreenNativeRes flip (run 064 start: 1920x1080
                                     * read, 3840x2160 real -> 960x540 render), and the settings menu's Apply copies r_Width (our render
                                     * size) into the output size (run 064 crash: 1280x720 output, DLSS feature for 4K, DEVICE_REMOVED). */
#if DBG
/* Stale-binding check (FINDINGS_KCD_COLORGRADING.md): CTexture::Apply skips the D3D bind when its per-slot record at
 * WHGame+0x33ff908 + slot*0x40 (+0x28 SRV) already matches. Compare the record with the live PS SRVs at hook time; a
 * frame where they differ (record non-null, live different) gets a bit per slot. Masks kept for the last 16 frames. */
static void bind_check(ID3D11DeviceContext *ctx)
{
    ID3D11ShaderResourceView *live[16]; unsigned int m = 0, i; BYTE *rec = WH(A_BINDREC);
    if (!rec || !readable(rec, 16 * 0x40)) { g_bmask[g_bmask_n++ & 15] = 0x80000000u; return; }
    ID3D11DeviceContext_PSGetShaderResources(ctx, 0, 16, live);
    for (i = 0; i < 16; i++) {
        void *r = *(void **)(rec + i * 0x40 + 0x28);
        if (r && r != (void *)live[i]) m |= 1u << i;
        if (live[i]) ID3D11ShaderResourceView_Release(live[i]);
    }
    g_bmask[g_bmask_n++ & 15] = m;
    if (!g_bind_logged && g_bmask_n == 120) { g_bind_logged = 1; DLOG(log_s("bind: record vs live PS SRV mismatch mask at frame 120: "); log_x(m); log_s(" (0 = engine cache consistent at hook time)")); }
}
#endif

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
/* ---- Output-size depth mask (BUG-9, inventory character outline; 2026-11-15) ----
 * After the stretch the game fills the output-size depth-stencil from the render-size depth, point-sampled (colour writes off,
 * depth func ALWAYS, depth write on, no stencil), and Scaleform then draws the UI depth-tested against it: with a render size
 * below the output size the UI cuts the 3D character out in render-size blocks. Fix: right after the game's fill (seen as the
 * next OMSetDepthStencilState call, the Draw vtable entries cannot be hooked) write that depth again from the same render-size
 * depth, with a bilinear coverage of "something was drawn here" cut at 0.5 and the frame's jitter removed, so the outline
 * [1.0.0: pjx = the jitter of the frame on screen, dlss_frame has already moved jx on; sign opposite to what DLSS is told. BETA 6 had
 * the next frame's jitter and the other sign: a dark fringe on one side. Proven with a fixed jitter of 0.45 px, CHANGES 151]
 * steps at output pixels. Assumes background depth 0 or 1. KCDDLSS.ini `InventoryFix = 0` or the live command `invfix 0` = off. */
static int g_df_state;   /* 1 = DLSS frame done, waiting for the game's depth fill; 2 = its state is set, the fill draw comes next */
static const char DM_HLSL[] =
"Texture2D<float> dep : register(t0);\n"
"cbuffer c : register(b0) { float4 k; };\n"   /* k.xy render size, k.zw jitter in render pixels */
"struct V { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
"V vs(uint id : SV_VertexID) { V o; float2 t = float2((id << 1) & 2, id & 2); o.uv = t; o.p = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
"float f(V v) {\n"
"  float2 s = v.uv * k.xy - 0.5 - k.zw; float2 f = frac(s); int2 i = int2(floor(s)); int2 m = int2(k.xy) - 1;\n"
"  float4 d = float4(dep.Load(int3(clamp(i, 0, m), 0)), dep.Load(int3(clamp(i + int2(1, 0), 0, m), 0)), dep.Load(int3(clamp(i + int2(0, 1), 0, m), 0)), dep.Load(int3(clamp(i + int2(1, 1), 0, m), 0)));\n"
"  float4 w = float4((1 - f.x) * (1 - f.y), f.x * (1 - f.y), (1 - f.x) * f.y, f.x * f.y);\n"
"  float od = 0, bd = 0, ow = -1, bw = -1, cov = 0;\n"
"  for (int j = 0; j < 4; j++) {\n"
"    bool bg = d[j] <= 0.0 || d[j] >= 1.0;\n"
"    if (bg) { if (w[j] > bw) { bw = w[j]; bd = d[j]; } }\n"
"    else { cov += w[j]; if (w[j] > ow) { ow = w[j]; od = d[j]; } }\n"
"  }\n"
"  return (cov >= 0.5 || bw < 0) ? od : bd;\n"
"}\n"
"float ps(V v) : SV_Depth { return f(v); }\n";
static struct { ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11Buffer *cb; ID3D11DepthStencilState *dss; int failed; } g_dm;
static int dm_init(ID3D11Device *dev)
{
    HMODULE dc; PFN_D3DCompile compile; ID3D10Blob *code = NULL, *err = NULL; HRESULT hr; D3D11_BUFFER_DESC bd; D3D11_DEPTH_STENCIL_DESC dd;
    if (g_dm.vs && g_dm.ps && g_dm.cb && g_dm.dss) return 1;
    if (g_dm.failed) return 0;
    g_dm.failed = 1;
    dc = GetModuleHandleW(L"d3dcompiler_47.dll"); if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    if (!compile) { LOG(log_s("dm: D3DCompile not available")); return 0; }
    hr = compile(DM_HLSL, sizeof DM_HLSL - 1, "kcd_dlss_dm", NULL, NULL, "vs", "vs_5_0", (1 << 15), 0, &code, &err);
    if (FAILED(hr) || !code || FAILED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_dm.vs))) { REL(code); REL(err); LOG(log_s("dm: vertex shader failed")); return 0; }
    REL(code); REL(err);
    hr = compile(DM_HLSL, sizeof DM_HLSL - 1, "kcd_dlss_dm", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &code, &err);
    if (FAILED(hr) || !code || FAILED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_dm.ps))) {
        if (err) { LOG(log_s("dm: pixel shader failed: "); log_s((const char *)ID3D10Blob_GetBufferPointer(err))); } else LOG(log_s("dm: pixel shader failed"));
        REL(code); REL(err); return 0; }
    REL(code); REL(err);
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_dm.cb))) { LOG(log_s("dm: constant buffer failed")); return 0; }
    memset(&dd, 0, sizeof dd); dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(ID3D11Device_CreateDepthStencilState(dev, &dd, &g_dm.dss))) { LOG(log_s("dm: depth state failed")); return 0; }
    g_dm.failed = 0;
    return 1;
}
static void dm_draw(ID3D11DeviceContext *c, ID3D11DepthStencilView *dsv, const D3D11_VIEWPORT *vp, ID3D11ShaderResourceView **srv0, ID3D11Buffer **cb0)
{
    ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, dsv);
    ID3D11DeviceContext_RSSetViewports(c, 1, vp);
    ID3D11DeviceContext_RSSetState(c, NULL);
    ID3D11DeviceContext_OMSetBlendState(c, NULL, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g_dm.dss, 0);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, g_dm.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, g_dm.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, cb0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, srv0);
    ID3D11DeviceContext_Draw(c, 3, 0);
    srv0[0] = NULL; ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, srv0);
}
/* called from my_OMSetDS when the game sets its next depth-stencil state after the fill: the fill is drawn, the UI not yet */
static void dm_fix(ID3D11DeviceContext *c)
{
    ID3D11Device *dev = NULL; ID3D11ShaderResourceView *dsrv, *srv0[1]; ID3D11Buffer *cb0[1]; ID3D11Resource *res = NULL; D3D11_TEXTURE2D_DESC td; D3D11_VIEWPORT vp;
    CtxState st; BYTE *self = WH(A_RENDERER); float k[4]; UINT rw, rh, nw, nh; static int logged;
    if (!self) return;
    rw = *(UINT *)(self + R_RENDER_W); rh = *(UINT *)(self + R_RENDER_H); nw = *(UINT *)(self + R_NATIVE_W); nh = *(UINT *)(self + R_NATIVE_H);
    if (!rw || !rh || (rw == nw && rh == nh)) return;
    dsrv = depth_view(); if (!dsrv) return;
    ID3D11DeviceContext_GetDevice(c, &dev);
    if (dev && dm_init(dev)) {
        ctx_save(c, &st);
        if (st.dsv) ID3D11DepthStencilView_GetResource(st.dsv, &res);
        if (res && tex_desc(res, &td) && td.Width == nw && td.Height == nh) {   /* else not the output-size depth: leave it alone */
            if (!logged++) LOG(log_s("dm: depth fill seen after the stretch, rewriting the output-size depth for the UI ("); log_u(rw); log_s("x"); log_u(rh); log_s(" -> "); log_u(nw); log_s("x"); log_u(nh); log_s(")"));
            k[0] = (float)rw; k[1] = (float)rh; k[2] = -g_jt_sx * g_dl.pjx; k[3] = -g_jt_sy * g_dl.pjy;
            ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)g_dm.cb, 0, NULL, k, 0, 0);
            srv0[0] = dsrv; cb0[0] = g_dm.cb;
            vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)nw; vp.Height = (float)nh; vp.MinDepth = 0; vp.MaxDepth = 1;
            dm_draw(c, st.dsv, &vp, srv0, cb0);
        }
        REL(res);
        ctx_restore(c, &st);
    }
    REL(dev); REL(dsrv);
}
/* 1.0.0 DLAA: at render size == output size the game draws its finished picture straight into the back buffer and its stretch does
 * nothing (it is still called, once a frame, before the UI). So the colour input is a copy of the back buffer. The back buffer is asked
 * from the swap chain: what is bound at that moment is only what the last post effect happened to use. */
static ID3D11Resource *back_buffer(BYTE *self)
{
    IDXGISwapChain *sc; ID3D11Texture2D *t = NULL;
    if (!readable(self + R_SWAPCHAIN, 8)) return NULL;
    sc = *(IDXGISwapChain **)(self + R_SWAPCHAIN);
    if (!sc || !readable((BYTE *)sc, 8) || !readable(*(BYTE **)sc, 8 * 18)) return NULL;
    if (FAILED(IDXGISwapChain_GetBuffer(sc, 0, &IID_Tex2D_local, (void **)&t))) return NULL;
    return (ID3D11Resource *)t;
}
static int dlaa_input(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *bb)   /* copy of the back buffer in g_dl.col */
{
    D3D11_TEXTURE2D_DESC d, c;
    if (!tex_desc(bb, &d) || d.SampleDesc.Count != 1) return 0;
    if (!g_dl.col || !tex_desc((ID3D11Resource *)g_dl.col, &c) || c.Width != d.Width || c.Height != d.Height || c.Format != uav_format(d.Format)) {
        D3D11_SHADER_RESOURCE_VIEW_DESC sd; memset(&sd, 0, sizeof sd);
        REL(g_dl.colsrv); REL(g_dl.col);
        c = d; c.Format = uav_format(d.Format); c.MipLevels = 1; c.ArraySize = 1; c.Usage = D3D11_USAGE_DEFAULT; c.BindFlags = D3D11_BIND_SHADER_RESOURCE; c.CPUAccessFlags = 0; c.MiscFlags = 0;
        if (FAILED(ID3D11Device_CreateTexture2D(dev, &c, NULL, &g_dl.col)) || !g_dl.col) { g_dl.col = NULL; return 0; }
        sd.Format = c.Format; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
        if (FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dl.col, &sd, &g_dl.colsrv))) { g_dl.colsrv = NULL; REL(g_dl.col); return 0; }
    }
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_dl.col, bb);
    return 1;
}
/* the same fix for DLAA: there the UI is depth-tested against the scene depth itself, which carries this frame's jitter: the outline of
 * the inventory character would shake by a pixel. Rewrite the scene depth from a copy of itself with the jitter taken out (the frame is
 * finished, only the UI still reads it; stencil untouched). */
static DXGI_FORMAT dsv_format(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_R24G8_TYPELESS: return DXGI_FORMAT_D24_UNORM_S8_UINT;
    case DXGI_FORMAT_R32G8X24_TYPELESS: return DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    case DXGI_FORMAT_R32_TYPELESS: return DXGI_FORMAT_D32_FLOAT;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}
static struct { ID3D11Device *dev; ID3D11Resource *of; ID3D11Texture2D *copy; ID3D11ShaderResourceView *srv; ID3D11DepthStencilView *dsv; } g_dn;
static void dm_native_free(void) { REL(g_dn.dsv); REL(g_dn.srv); REL(g_dn.copy); g_dn.of = NULL; g_dn.dev = NULL; }
static void dm_native(BYTE *self)
{
    ID3D11Device *dev = NULL; ID3D11DeviceContext *c = NULL; ID3D11ShaderResourceView *dsrv, *srv0[1]; ID3D11Buffer *cb0[1]; ID3D11Resource *res = NULL;
    D3D11_TEXTURE2D_DESC td; D3D11_VIEWPORT vp; CtxState st; float k[4]; static int logged;
    if (!g_dl.feature || g_dl.disabled) return;
    dsrv = depth_view(); if (!dsrv) return;
    ID3D11ShaderResourceView_GetDevice(dsrv, &dev);
    if (dev) ID3D11Device_GetImmediateContext(dev, &c);
    ID3D11ShaderResourceView_GetResource(dsrv, &res);
    if (dev && c && tex_desc(res, &td) && td.SampleDesc.Count == 1 && td.Width == *(UINT *)(self + R_NATIVE_W) && td.Height == *(UINT *)(self + R_NATIVE_H) && dm_init(dev)) {
        if (g_dn.of != res || g_dn.dev != dev) {
            D3D11_TEXTURE2D_DESC cd = td; D3D11_SHADER_RESOURCE_VIEW_DESC sd; D3D11_DEPTH_STENCIL_VIEW_DESC dd;
            dm_native_free();
            cd.BindFlags = D3D11_BIND_SHADER_RESOURCE; cd.Usage = D3D11_USAGE_DEFAULT; cd.CPUAccessFlags = 0; cd.MiscFlags = 0;
            ID3D11ShaderResourceView_GetDesc(dsrv, &sd);
            memset(&dd, 0, sizeof dd); dd.Format = dsv_format(td.Format); dd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
            if (dd.Format == DXGI_FORMAT_UNKNOWN || FAILED(ID3D11Device_CreateTexture2D(dev, &cd, NULL, &g_dn.copy)) || FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dn.copy, &sd, &g_dn.srv))
                || FAILED(ID3D11Device_CreateDepthStencilView(dev, res, &dd, &g_dn.dsv))) { dm_native_free(); if (!logged++) LOG(log_s("dm: scene depth format "); log_u(td.Format); log_s(": no inventory outline fix with DLAA")); }
            g_dn.of = res; g_dn.dev = dev;   /* also after a failure: tried once per texture */
        }
        if (g_dn.dsv) {
            if (!logged++) LOG(log_s("dm: DLAA: taking the jitter out of the scene depth for the UI ("); log_u(td.Width); log_s("x"); log_u(td.Height); log_s(" format "); log_u(td.Format); log_s(")"));
            ctx_save(c, &st);
            { ID3D11RenderTargetView *nrt[8] = { 0 }; ID3D11DeviceContext_OMSetRenderTargets(c, 8, nrt, NULL); }
            ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)g_dn.copy, res);
            k[0] = (float)td.Width; k[1] = (float)td.Height; k[2] = -g_jt_sx * g_dl.pjx; k[3] = -g_jt_sy * g_dl.pjy;   /* as in dm_fix */
            ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)g_dm.cb, 0, NULL, k, 0, 0);
            srv0[0] = g_dn.srv; cb0[0] = g_dm.cb;
            vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)td.Width; vp.Height = (float)td.Height; vp.MinDepth = 0; vp.MaxDepth = 1;
            dm_draw(c, g_dn.dsv, &vp, srv0, cb0);
            ctx_restore(c, &st);
        }
    }
    REL(res); REL(dsrv); REL(c); REL(dev);
}
#include "fg.h"   /* 1.1.0: frame generation */
/* The KCDHDR plugin draws the picture after the tone map into 16-bit twins of the game's 8-bit textures and puts them in place when the game binds
 * the originals. What the game would get when it binds res: res itself, or its twin. Takes over the reference. */
static ID3D11Resource *bound_as(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *res)
{
    static HMODULE hdr; ID3D11RenderTargetView *v = NULL, *was[8], *now = NULL; ID3D11DepthStencilView *ds = NULL; ID3D11Resource *twin = NULL; int i;
    if (!hdr && !(hdr = GetModuleHandleW(L"KCDHDR.asi"))) return res;
    if (FAILED(ID3D11Device_CreateRenderTargetView(dev, res, NULL, &v))) return res;
    ID3D11DeviceContext_OMGetRenderTargets(ctx, 8, was, &ds);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &v, NULL); ID3D11DeviceContext_OMGetRenderTargets(ctx, 1, &now, NULL);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 8, was, ds);
    if (now) { ID3D11RenderTargetView_GetResource(now, &twin); ID3D11RenderTargetView_Release(now); }
    for (i = 0; i < 8; i++) REL(was[i]);
    REL(ds); ID3D11RenderTargetView_Release(v);
    if (!twin) return res;
    ID3D11Resource_Release(res); return twin;
}
static void dlss_frame(BYTE *self)
{
    int dlaa = g_cfg.mode == MODE_DLAA;
    ID3D11ShaderResourceView *dsrv, *csrv = NULL; ID3D11RenderTargetView *rtv = NULL;
    ID3D11Resource *out_res = NULL, *col_res = NULL, *dep_res = NULL, *shown = NULL; ID3D11Device *dev = NULL; ID3D11DeviceContext *ctx = NULL;
    D3D11_TEXTURE2D_DESC od, cd, dd; CtxState st; NGX_Result r; float dsx, dsy, sx, sy; int hdr = 0;
    UINT rw = *(UINT *)(self + R_RENDER_W), rh = *(UINT *)(self + R_RENDER_H), nw = *(UINT *)(self + R_NATIVE_W), nh = *(UINT *)(self + R_NATIVE_H);
    dsrv = depth_view();
    if (!dsrv) { dl_fail("hardware depth view not found"); return; }
    ID3D11ShaderResourceView_GetDevice(dsrv, &dev);
    if (!dev) { REL(dsrv); dl_fail("no device from the depth view"); return; }
    ID3D11Device_GetImmediateContext(dev, &ctx);
    g_up_in = 1; hook_ctx(ctx);
    g_sc_bias = mip_bias_now();
    if (g_sc_bias != g_css_last_bias) { g_css_last_bias = g_sc_bias; LOG(log_s("mip bias now "); log_i((int)(g_sc_bias * 1000)); log_s(" milli = log2(render/native) + offset "); log_i((int)(g_cfg.mipoff * 1000)); log_s(" milli; sampler cache "); log_i(g_sc_n); log_s(" entries, "); log_u(g_sc_subst); log_s(" biased binds so far")); }
    ID3D11DeviceContext_OMGetRenderTargets(ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_PSGetShaderResources(ctx, 0, 1, &csrv);
#if DBG
    bind_check(ctx); fx_sample();
#endif
    if (rtv) ID3D11RenderTargetView_GetResource(rtv, &out_res);
    if (dlaa) {
        ID3D11Resource *bb = back_buffer(self); static int said;
        if (bb) bb = bound_as(dev, ctx, bb);
        if (bb && bb != out_res && said < 3) { said++; LOG(log_s("dlaa: the bound target is not the back buffer, using the back buffer")); }
        if (bb) { REL(out_res); out_res = bb; }
        REL(csrv);
        if (out_res && dlaa_input(dev, ctx, out_res)) { csrv = g_dl.colsrv; ID3D11ShaderResourceView_AddRef(csrv); }
    }
    if (csrv) ID3D11ShaderResourceView_GetResource(csrv, &col_res);
    ID3D11ShaderResourceView_GetResource(dsrv, &dep_res);
    if (!tex_desc(out_res, &od)) dl_fail("no render target bound after the stretch");
    else if (!tex_desc(col_res, &cd)) dl_fail("no colour texture at pixel-shader slot 0 after the stretch");
    else if (!tex_desc(dep_res, &dd)) dl_fail("depth view has no 2D texture");
    else {
        if (g_dl.frames < 2) LOG(log_s("dlss: frame "); log_u(g_dl.frames); log_s(": colour "); log_u(cd.Width); log_s("x"); log_u(cd.Height); log_s(" fmt "); log_u(cd.Format);
                                 log_s(", depth "); log_u(dd.Width); log_s("x"); log_u(dd.Height); log_s(" fmt "); log_u(dd.Format);
                                 log_s(", target "); log_u(od.Width); log_s("x"); log_u(od.Height); log_s(" fmt "); log_u(od.Format);
                                 log_s(", renderer "); log_u(rw); log_s("x"); log_u(rh); log_s(" -> "); log_u(nw); log_s("x"); log_u(nh);
                                 log_s(", AA mode "); log_i(WH(A_AA_MODE) ? *(int *)WH(A_AA_MODE) : -1));
        {   /* diagnostic (blue flash on save load, user 2026-11-08): does the stretch input change identity? */
            static ID3D11Resource *last_col, *last_out; static unsigned int changes;
            if ((col_res != last_col || out_res != last_out) && g_dl.frames > 0 && changes < 12) {
                changes++;
                LOG(log_s("dlss: frame "); log_u(g_dl.frames); log_s(": input changed: colour "); log_x((ULONG_PTR)col_res); log_s(" fmt "); log_u(cd.Format); log_s(" "); log_u(cd.Width); log_s("x"); log_u(cd.Height);
                    log_s(" bind "); log_x(cd.BindFlags); log_s(", target "); log_x((ULONG_PTR)out_res); log_s(" fmt "); log_u(od.Format); log_s(", depth "); log_x((ULONG_PTR)dep_res); log_s(", reset "); log_i(g_dl.reset));
            }
            last_col = col_res; last_out = out_res;
        }
        if (dlaa && od.Width == nw && od.Height == nh && nw == g_mode_nw && nh == g_mode_nh) { g_true_nw = nw; g_true_nh = nh; }
        if (od.Width == nw && od.Height == nh && cd.Width == rw && cd.Height == rh && (od.Width != cd.Width || od.Height != cd.Height)) {
            g_true_nw = od.Width; g_true_nh = od.Height;   /* 0.7.1: the real output size (see g_true_nw) */
            if (g_startup_done && g_cfg.mode >= 0 && g_mode_rw && (g_mode_nw != g_true_nw || g_mode_nh != g_true_nh)) {
                static DWORD last_fix; DWORD now = GetTickCount();
                if ((int)(now - last_fix) > 1000) {
                    last_fix = now;
                    LOG(log_s("dlss: output is "); log_u(g_true_nw); log_s("x"); log_u(g_true_nh); log_s(" but the mode was computed for "); log_u(g_mode_nw); log_s("x"); log_u(g_mode_nh); log_s(": re-applying"));
                    if (g_bf_on) g_reapply = 1; else mode_apply(g_cfg.mode, "resize");
                }
            }
        }
        if (od.Width != nw || od.Height != nh) dl_fail("render target is not the native size");
        else if (cd.Width != rw || cd.Height != rh) dl_fail("colour texture is not the render size");
        else if (dd.Width != rw || dd.Height != rh) dl_fail("depth texture is not the render size");
        else if (od.SampleDesc.Count != 1 || cd.SampleDesc.Count != 1) dl_fail("multisampled target");
        else if (ensure_feature(dev, ctx, rw, rh, nw, nh, od.Format)) {
            NGX_Parameter *p = g_dl.params;
            p_set_res(p, "Color", col_res); p_set_res(p, "Output", (ID3D11Resource *)g_dl.out);
            hold_age(0); hold_input(col_res); hold_input(dep_res);
            p_set_res(p, "Depth", dep_res); p_set_res(p, "MotionVectors", (ID3D11Resource *)g_dl.mv);
            p_set_f(p, "Jitter.Offset.X", g_jt_sx * g_dl.jx); p_set_f(p, "Jitter.Offset.Y", g_jt_sy * g_dl.jy);
            p_set_f(p, "MV.Scale.X", 1.0f); p_set_f(p, "MV.Scale.Y", 1.0f);
            p_set_f(p, "Sharpness", 0.0f);   /* DLSS ignores it; FSR / XeSS behind OptiScaler and MetalFX would sharpen on top of sharpen() */
            p_set_u(p, "DLSS.Render.Subrect.Dimensions.Width", rw); p_set_u(p, "DLSS.Render.Subrect.Dimensions.Height", rh);
            p_set_f(p, "DLSS.Exposure.Scale", 1.0f); p_set_f(p, "DLSS.Pre.Exposure", 1.0f);
            ctx_save(ctx, &st);
            hdr = uav_format(cd.Format) == DXGI_FORMAT_R16G16B16A16_FLOAT;
            if (hdr) { ID3D11Resource *f = hdr_fold(dev, ctx, csrv, rw, rh); if (f) { p_set_res(p, "Color", f); hold_input(f); } else hdr = 0; }
            g_dl.hdr = hdr;
            { double vpc[16], vpp[16]; float M[16]; UINT vw = 0, vh = 0; ID3D11ShaderResourceView *vsrv = g_cfg.objectmv ? velocity_view(&vw, &vh) : NULL;
              if (vsrv && (vw != rw || vh != rh) && g_dl.frames < 2) LOG(log_s("velocity: buffer "); log_u(vw); log_s("x"); log_u(vh); log_s(" differs from the render size: sampled by uv"));
              if (g_dl.frames < 2) LOG(log_s("dlss: object motion vectors "); log_s(vsrv ? "on" : "off (no velocity view)"));
              if (g_vstat_want > 0) vstat_frame(dev, ctx, vsrv, rw, rh);
              if (get_view_proj(self, vpc, vpp)) {
                  static double vpp2[16], vpl[16];   /* vstat candidates: which matrix pair does the game's object velocity carry? */
                  if (g_vstat_want > 0 && g_vcand == 1) build_reprojection(M, vpc, vpp2);
                  else if (g_vstat_want > 0 && g_vcand == 2) build_reprojection(M, vpp, vpp2);
                  else build_reprojection(M, vpc, vpp);
                  if (!same((BYTE *)vpl, (BYTE *)vpp, sizeof vpl)) { memcpy(vpp2, vpl, sizeof vpp2); memcpy(vpl, vpp, sizeof vpl); }
                  mv_pass(dev, ctx, dsrv, vsrv, vw, vh, M, rw, rh); if (g_vstat_want > 0) vdiff_frame(dev, ctx); }
              else mv_clear(dev, ctx);
#if DBG
              if (g_vstat_want > 0) g_vstat_want--;
#endif
              REL(vsrv); }
            p_set_i(p, "Reset", g_dl.reset);   /* after the camera check above: a cut must reach DLSS in its own frame, not in the next one */
            dev_check(dev, "after our motion-vector pass");
            oq_enter(); r = g_ngx.EvaluateFeature(ctx, g_dl.feature, p, NULL); oq_leave();
            dev_check(dev, "after EvaluateFeature");
            if (r == NGX_OK) probe_frame(dev, ctx, csrv, col_res, &cd);
            if (r == NGX_OK && g_dump_req) dump_frame(dev, ctx, col_res, &cd);
            if (DBG && r == NGX_OK) jt_frame(dev, ctx, self, col_res, &cd);
            if (r == NGX_OK) { g_dl_good = 1; shown = mb_pass(dev, ctx, sharpen(dev, ctx, hdr), hdr); fg_frame(ctx, shown, dsrv, rw, rh, nw, nh); }
            ctx_restore(ctx, &st);
            if (r == NGX_OK) {
                ID3D11DeviceContext_CopyResource(ctx, out_res, shown);
                ov_arm(ctx, out_res);
                g_dl.efail = 0;
                if (g_dl.hold > 0) g_dl.hold--; else g_dl.reset = 0;   /* one frame is enough after a cut; hold: a few more after a debug switch */
                if (g_dl.frames == 1000 || g_dl.frames == 20000) LOG(log_s("dlss: "); log_u(g_dl.frames); log_s(" frames upscaled so far, "); log_u((DWORD)g_dl.errs); log_s(" errors"));
                if (g_dl.frames < 2) LOG(log_s("dlss: frame "); log_u(g_dl.frames); log_s(" evaluated and copied to the target; samplers with mip bias "); log_i(g_sc_n); log_s(", jitter "); log_i((int)(g_dl.jx * 1000)); log_s("/"); log_i((int)(g_dl.jy * 1000)); log_s(" mpx"));
            } else {
                dl_fail("EvaluateFeature failed (result logged next)");
                if (g_dl.errs <= 6) LOG(log_s("dlss: result "); log_x(r));
                if (++g_dl.efail >= 30) {   /* half a second without a picture from DLSS: make the feature again once, then give up */
                    g_dl.efail = 0;
                    if (!g_dl.rebuilt) { g_dl.rebuilt = 1; dl_drop_feature(); LOG(log_s("dlss: 30 errors in a row: creating DLSS again")); }
                    else { dl_drop_feature(); dl_stop("DLSS returns an error for every frame"); }
                }
            }
            g_dl.frames++;
#if DBG
            if (g_dl.frames == 2) cvars_dump_once();
#endif
            if (!g_bf_on && g_dl.frames >= 3) cvars_exec_once();
            if (!g_bf_on && (g_dl.frames % 30) == 0) cmdfile_poll();
            /* jitter for the NEXT frame: pixels -> the renderer's NDC float2 */
            g_dl.phase = (g_dl.phase + 1) % g_dl.phases;
            sx = halton((unsigned)g_dl.phase + 1, 2) - 0.5f; sy = halton((unsigned)g_dl.phase + 1, 3) - 0.5f;
#if DBG
            if (g_jt.fixed) { sx = g_jt.fx; sy = g_jt.fy; }
#endif
            dsx = *(float *)(self + R_DOWNSCALE_X); dsy = *(float *)(self + R_DOWNSCALE_Y);
            if (!(dsx > 0.01f && dsx < 100.0f)) dsx = 1.0f;
            if (!(dsy > 0.01f && dsy < 100.0f)) dsy = 1.0f;
            *(float *)(self + R_JITTER_X) = 2.0f * sx / (float)rw / dsx;
            *(float *)(self + R_JITTER_Y) = 2.0f * sy / (float)rh / dsy;
            g_dl.pjx = g_dl.jx; g_dl.pjy = g_dl.jy;
            g_dl.jx = sx; g_dl.jy = sy;
        }
    }
    hook_ctx(ctx); g_up_in = 0;   /* KCDHDR's passes swap the context's state object, and the runtime then writes its own functions back: what follows (UI, inventory) needs ours */
    REL(out_res); REL(col_res); REL(dep_res); REL(rtv); REL(csrv); REL(dsrv); REL(ctx); REL(dev);
}

/* ---- Mip bias: log2(renderW/nativeW) + offset. Vendor guidance (checked 2026-11-08): NVIDIA DLSS Programming Guide 3.5
 * "log2(RenderX/DisplayX) - 1.0 + epsilon" (never above plain log2), AMD FSR 2/3 "log2(render/display) - 1.0", Intel XeSS
 * "log2(input/target)" (more is optional). Default offset -1.0 (KCDDLSS.ini MipBiasOffset, console `mipbias <offset>`).
 * KCD has no mip bias of its own. 0.6.0: the bias is applied when the game BINDS samplers (context vtable hook, all stages)
 * from a cache of biased twins, so a live mode change re-biases everything at once. */
static float g_css_last_bias;

static float log2f_approx(float x)   /* x > 0; exponent from the bits + series on the mantissa, error < 1e-4 */
{
    union { float f; unsigned int u; } v; int e; float m, t, t2, s;
    v.f = x; e = (int)((v.u >> 23) & 0xff) - 127; v.u = (v.u & 0x007fffffu) | 0x3f800000u; m = v.f;   /* m in [1,2) */
    t = (m - 1.0f) / (m + 1.0f); t2 = t * t;
    s = t * (1.0f + t2 * (1.0f / 3 + t2 * (1.0f / 5 + t2 * (1.0f / 7 + t2 * (1.0f / 9)))));           /* 0.5*ln(m) */
    return (float)e + 2.0f * s * 1.4426950408889634f;
}

typedef void *(*PFN_GetCVar)(void *console, const char *name);
typedef int (*PFN_GetIVal)(void *cvar);
static void *g_cv_width, *g_cv_native, *g_cv_fsnative; static int g_cv_tried;
static int str_to_int(const char *v);
static int cvar_int(void *cv) { return cv ? ((PFN_GetIVal)VT(cv, 2))(cv) : 0; }
static void cvars_lookup(void)
{
    void *console;
    if (g_cv_tried || !g_wh_base || !WH(A_CONSOLE)) return;
    g_cv_tried = 1;
    console = *(void **)WH(A_CONSOLE);
    if (!console || !readable((BYTE *)console, 8) || !readable(*(BYTE **)console, 8 * 24)) { LOG(log_s("console object not ready: mip bias from the renderer sizes only")); g_cv_tried = 0; return; }
    g_cv_width = ((PFN_GetCVar)VT(console, 23))(console, "r_Width");
    g_cv_native = ((PFN_GetCVar)VT(console, 23))(console, "r_NativeWidth");
    g_cv_fsnative = ((PFN_GetCVar)VT(console, 23))(console, "r_FullscreenNativeRes");
    LOG(log_s("cvars: r_Width "); log_i(cvar_int(g_cv_width)); log_s(", r_NativeWidth "); log_i(cvar_int(g_cv_native)); log_s(", r_FullscreenNativeRes "); log_i(cvar_int(g_cv_fsnative)));
}
/* KCDDLSS.ini Exec = "cvar value; cvar value": applied once at frame 3 (after the game's profile has applied its own
 * values, which override user.cfg for e.g. r_ColorGrading). ICVar vtable (FINDINGS_KCD_ICVAR.md): 2 GetIVal, 7 Set(int),
 * 10 ForceSet(const char*) (bypasses cheat/read-only bits); IConsole slot 35 ExecuteString(cmd, silent, deferred) fallback. */
typedef void (*PFN_ForceSet)(void *cv, const char *v);
typedef void (*PFN_ExecStr)(void *console, const char *cmd, BYTE silent, BYTE deferred);
static void *console_ptr(void)
{
    void *console;
    if (!g_wh_base || !WH(A_CONSOLE)) return NULL;
    console = *(void **)WH(A_CONSOLE);
    if (!console || !readable((BYTE *)console, 8) || !readable(*(BYTE **)console, 8 * 36)) return NULL;
    return console;
}
/* run "name value" / "?name" / "command args" items separated by ';' or newlines. Cvars: ForceSet + read back (immediate,
 * render thread); unknown names: IConsole::ExecuteString deferred (runs on the main thread in the next Update). */
/* "!name value": write the cvar's value field directly (CXConsoleVariableInt/Float: int/float at +0x48; the *Ref
 * variants keep a pointer to the external variable there), bypassing OnBeforeVarChange which rejects guarded cvars
 * (r_DepthOfField, r_PostProcessGameFx, r_PostProcessFilters, r_HDRVignetting...). Change callbacks do not run. */
typedef float (*PFN_GetFVal)(void *cv);
static int cvar_force_write(void *cv, const char *val, int *before, int *after)
{
    int type = ((PFN_GetIVal)VT(cv, 14))(cv); BYTE *field = (BYTE *)cv + 0x48; ULONG_PTR q; BYTE *target = NULL;
    if (!readable(field, 8)) return 0;
    q = *(ULONG_PTR *)field;
    if (type == 1) {
        int v = cvar_int(cv); *before = v;
        if (*(int *)field == v) target = field;
        else if (q > 0x10000 && readable((BYTE *)q, 4) && *(int *)q == v) target = (BYTE *)q;
        if (!target) return 0;
        *(int *)target = (int)parse_num(val); *after = cvar_int(cv); return 1;
    }
    if (type == 2) {
        float v = ((PFN_GetFVal)VT(cv, 4))(cv); *before = (int)(v * 1000);
        if (*(float *)field == v) target = field;
        else if (q > 0x10000 && readable((BYTE *)q, 4) && *(float *)q == v) target = (BYTE *)q;
        if (!target) return 0;
        *(float *)target = parse_num(val); *after = (int)(((PFN_GetFVal)VT(cv, 4))(cv) * 1000); return 1;
    }
    return 0;
}
static int g_exec_quiet;   /* the watchdog repeats itself: no line per command */
static void exec_commands(char *p, const char *src)
{
    void *console = console_ptr(); char name[64], val[128]; int i;
    if (!console) { LOG(log_s("exec("); log_s(src); log_s("): console not ready, skipped")); return; }
    while (*p) {
        void *cv; char cmd[200]; int query = 0;
        while (*p == ' ' || *p == ';' || *p == '\r' || *p == '\n' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '#') { while (*p && *p != '\n') p++; continue; }
#if DBG
        if (p[0] == 'l' && p[1] == 'u' && p[2] == 'a' && p[3] == ' ') {   /* lua CODE: the rest of the line as a script line of the game's console */
            static char lua[600]; i = 0; lua[i++] = '#'; for (p += 4; *p && *p != '\r' && *p != '\n' && i < 598; ) lua[i++] = *p++;
            lua[i] = 0; ((PFN_ExecStr)VT(console, 35))(console, lua, 0, 1); LOG(log_s("exec("); log_s(src); log_s("): script line queued")); continue;
        }
#endif
        if (*p == '?') { query = 1; p++; }
        else if (*p == '!') { query = 2; p++; }
        i = 0; while (*p && *p != ' ' && *p != ';' && *p != '=' && *p != '\r' && *p != '\n' && i < 63) name[i++] = *p++; name[i] = 0;
        while (*p == ' ' || *p == '=') p++;
        i = 0; while (*p && *p != ';' && *p != '\r' && *p != '\n' && i < 127) val[i++] = *p++; val[i] = 0;
        while (i > 0 && val[i - 1] == ' ') val[--i] = 0;
        if (streq(name, "gifull")) { gi_set((int)parse_num(val), src); continue; }   /* GI size on/off, same as the console variable r_DLSSGI */
        if (streq(name, "fgdebug")) { g_fg.dbg = (UINT)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): frame generation debug flags "); log_u(g_fg.dbg)); continue; }   /* 1 tear lines, 2 reset marks, 4 debug view, 16 pacing lines */
        if (streq(name, "fgpace")) { g_pace.off = !parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): faster recovery of the frame pacing "); log_i(!g_pace.off)); continue; }
        if (DBG && streq(name, "fghitch")) { g_pace.hitch_ms = (int)parse_num(val); g_pace.hitch = 40; g_pace.log_s = 1500; LOG(log_s("exec("); log_s(src); log_s("): 40 frames with an extra wait of ms "); log_i(g_pace.hitch_ms)); continue; }
        if (streq(name, "fgonly")) { g_fg.only = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): show generated frames only "); log_i(g_fg.only)); continue; }
        if (streq(name, "fgdump")) { g_fg.dump = 1; continue; }
        if (streq(name, "invfix")) { g_cfg.invfix = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): InventoryFix "); log_i(g_cfg.invfix)); continue; }   /* BUG-9: live switch for a before/after check */
        if (streq(name, "fxoff") || streq(name, "fxon") || streq(name, "fxwrap")) { fx_set(val, name[2] == 'o' ? 1 : name[2] == 'w' ? 2 : 0, src); continue; }
        if (streq(name, "mode")) { int m = mode_parse(val); if (m == -2) LOG(log_s("exec("); log_s(src); log_s("): mode "); log_s(val); log_s(": unknown (Native, DLAA, UltraQuality, Quality, Balanced, Performance, UltraPerformance, Auto)")); else { g_dl.disabled = g_dl.rebuilt = 0; g_dl.why = NULL; mode_apply(m, src); } continue; }
        if (streq(name, "preset")) {
            int pv = 0, pk = preset_parse(val, &pv);
            if (pk < 0) LOG(log_s("exec("); log_s(src); log_s("): preset "); log_s(val); log_s(": unknown (Transformer, CNN, Default, or a letter E..O)"));
            else { g_cfg.preset = pk; g_cfg.preset_val = pv; dl_drop_feature(); LOGC(log_s("exec("); log_s(src); log_s("): preset "); log_s(val); log_s(": DLSS feature re-created next frame")); if (!streq(src, "menu")) dlsspreset_sync(); }
            continue;
        }
        if (streq(name, "mipbias")) {
            if (ci_eq(val, "off")) g_cfg.mipbias = 0; else if (ci_eq(val, "on")) g_cfg.mipbias = 1; else { g_cfg.mipbias = 1; g_cfg.mipoff = parse_num(val); }
            LOG(log_s("exec("); log_s(src); log_s("): mip bias "); if (g_cfg.mipbias) { log_s("on, offset "); log_i((int)(g_cfg.mipoff * 1000)); log_s(" milli (applied from the next frame)"); } else log_s("off"));
            continue;
        }
#ifdef KCDDLSS_DEBUG
        if (streq(name, "dlss")) { g_cfg.dlss = (int)parse_num(val); dl_drop_feature(); LOG(log_s("exec("); log_s(src); log_s("): DLSS evaluate "); log_i(g_cfg.dlss)); continue; }
#endif
        if (streq(name, "smoothripples")) { char m[] = "mode 0", st[] = "stats"; m[5] = (char)(parse_num(val) ? '1' : '0'); water_command(ci_eq(val, "stats") ? st : m); continue; }   /* 0, 1 or stats; needs the fix on at the start */
        if (streq(name, "cleanmotionblur")) { g_cfg.mblur = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): motion blur "); log_s(g_cfg.mblur ? "after" : "before"); log_s(" the upscaler")); continue; }
        if (streq(name, "stableblur")) { g_cfg.blur = parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): stable blur "); log_i((int)(g_cfg.blur * 100)); log_s("%")); continue; }
        if (streq(name, "sharpen")) { g_cfg.sharpness = parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): sharpening "); log_i((int)(g_cfg.sharpness * 100)); log_s("%")); continue; }
#if DBG
        if (streq(name, "fgfade")) { g_fade_on = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): fades for frame generation "); log_i(g_fade_on)); continue; }
        if (streq(name, "camtrace")) { g_camtr = (int)parse_num(val); continue; }
        if (streq(name, "viewtrace")) { g_vtr = (int)parse_num(val); continue; }
        if (streq(name, "uitrace")) { g_ov.trace = (int)parse_num(val); continue; }
        if (streq(name, "fgoverlay")) { g_ov.off = !(int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): overlays for frame generation "); log_i(!g_ov.off)); continue; }
        if (streq(name, "stableavg")) { g_avg = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): blur average "); log_i(g_avg)); continue; }
        if (streq(name, "stableedge")) { g_edge = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): hair edge "); log_i(g_edge)); continue; }
        if (streq(name, "scwide")) { g_sc_wide = (int)parse_num(val); LOG(log_s("exec: mip bias rule "); log_s(g_sc_wide ? "of 1.1.0" : "of 1.2.0")); continue; }
#endif
#if DBG
        if (streq(name, "autoexp")) { g_autoexp = parse_num(val) != 0; dl_drop_feature(); LOG(log_s("exec("); log_s(src); log_s("): the upscaler measures the brightness itself "); log_i(g_autoexp)); continue; }
        if (streq(name, "jtcut")) { g_cut_jt = (int)parse_num(val); continue; }
#endif
        if (streq(name, "vdil")) { g_vdil = (int)parse_num(val); g_dl.reset = 1; g_dl.hold = 5; LOG(log_s("exec("); log_s(src); log_s("): object velocity dilation radius "); log_i(g_vdil)); continue; }
#if DBG   /* development tools */
        if (streq(name, "jtest")) { int n = (int)parse_num(val); if (n < 1) n = 16; if (n > JT_MAX) n = JT_MAX; g_jt.n = 0; g_jt.want = n; LOG(log_s("exec("); log_s(src); log_s("): jitter test, "); log_i(n); log_s(" frames")); continue; }
        if (streq(name, "jsx") || streq(name, "jsy")) { if (name[2] == 'x') g_jt_sx = parse_num(val); else g_jt_sy = parse_num(val); g_dl.reset = 1; g_dl.hold = 5; LOG(log_s("exec("); log_s(src); log_s("): reported jitter factors x1000: "); log_i((int)(g_jt_sx * 1000)); log_s(" "); log_i((int)(g_jt_sy * 1000))); continue; }
        if (streq(name, "jfixx")) { g_jt.fx = parse_num(val); g_jt.fixed = 1; LOG(log_s("exec("); log_s(src); log_s("): fixed jitter x mpx "); log_i((int)(g_jt.fx * 1000))); continue; }
        if (streq(name, "jfixy")) { g_jt.fy = parse_num(val); g_jt.fixed = 1; LOG(log_s("exec("); log_s(src); log_s("): fixed jitter y mpx "); log_i((int)(g_jt.fy * 1000))); continue; }
        if (streq(name, "jfix")) { g_jt.fixed = 0; LOG(log_s("exec("); log_s(src); log_s("): fixed jitter off (Halton)")); continue; }
        if (name[0] == 'v' && name[1] == 'b' && name[2] >= '0' && name[2] <= '3' && !name[3]) { g_vb[name[2] - '0'] = (UINT)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): vstat box "); log_u(g_vb[0]); log_s(" "); log_u(g_vb[1]); log_s(" "); log_u(g_vb[2]); log_s(" "); log_u(g_vb[3])); continue; }
        if (streq(name, "vcand")) { g_vcand = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): vstat camera pair candidate "); log_i(g_vcand)); continue; }
        if (streq(name, "vstat")) { int n = (int)parse_num(val); if (n < 1) n = 8; if (n > 64) n = 64; g_vstat_want = n; LOG(log_s("exec("); log_s(src); log_s("): object velocity statistics, "); log_i(n); log_s(" frames")); continue; }
        if (streq(name, "vdump")) { g_vdump = 1; g_mvdump = 1; g_dump_req = 1; if (g_vstat_want < 1) g_vstat_want = 1; LOG(log_s("exec("); log_s(src); log_s("): velocity + colour dump requested")); continue; }
        if (streq(name, "dump")) { g_dump_req = 1; LOG(log_s("exec("); log_s(src); log_s("): dump of the DLSS input and output requested (KCDDLSS_in.ppm / KCDDLSS_out.ppm)")); continue; }
#endif
        cv = ((PFN_GetCVar)VT(console, 23))(console, name);
        if (query == 2) {
            int before = 0, after = 0;
            if (cv && cvar_force_write(cv, val, &before, &after)) { LOG(log_s("exec("); log_s(src); log_s("): forced "); log_s(name); log_s(" "); log_s(val); log_s(": was "); log_i(before); log_s(", now "); log_i(after)); }
            else LOG(log_s("exec("); log_s(src); log_s("): cannot force "); log_s(name); log_s(cv ? " (field not recognised)" : " (unknown cvar)"));
        } else if (query || (cv && !val[0])) {
            LOG(log_s("exec("); log_s(src); log_s("): "); log_s(name); log_s(" = "); if (cv) { if (((PFN_GetIVal)VT(cv, 14))(cv) == 2) log_i((int)(((float (*)(void *))VT(cv, 4))(cv) * 1000)), log_s(" (float x1000)"); else log_i(cvar_int(cv)); } else log_s("unknown cvar"));
        } else if (cv) {
            int before = cvar_int(cv), after;
            ((PFN_ForceSet)VT(cv, 10))(cv, val);
            after = cvar_int(cv);
            if (after == before && !(((PFN_GetIVal)VT(cv, 14))(cv) == 1 && before == str_to_int(val))) {   /* did not stick (guard flags): try the console command path */
                i = 0; while (name[i] && i < 63) { cmd[i] = name[i]; i++; } cmd[i++] = ' '; { int j = 0; while (val[j] && j < 127) cmd[i++] = val[j++]; } cmd[i] = 0;
                ((PFN_ExecStr)VT(console, 35))(console, cmd, 1, 0);
                after = cvar_int(cv);
            }
            if (!g_exec_quiet) LOG(log_s("exec("); log_s(src); log_s("): "); log_s(name); log_s(" "); log_s(val); log_s(": was "); log_i(before); log_s(", now "); log_i(after); log_s(after == before ? " (unchanged)" : ""));
        } else {
            i = 0; while (name[i] && i < 63) { cmd[i] = name[i]; i++; } if (val[0]) { cmd[i++] = ' '; { int j = 0; while (val[j] && j < 127) cmd[i++] = val[j++]; } } cmd[i] = 0;
            ((PFN_ExecStr)VT(console, 35))(console, cmd, 0, 1);
            LOG(log_s("exec("); log_s(src); log_s("): command queued: "); log_s(cmd));
        }
    }
}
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
static void mode_apply(int mode, const char *src)
{
    int ups, keep = 0, dw = 0, dh = 0;
    UINT nw = 0, nh = 0, rw = 0, rh = 0; char cmd[160], num[12]; const char *how = "factor table"; int i = 0, j;
    static const float factor[MODE_LAST + 1] = { 2.0f, 1.72f, 1.5f, 3.0f, 1.0f / 0.83f, 1.0f, 1.0f };   /* UltraQuality (0.7.4, user): 83 % render scale, DLSS AA with the least upscaling */
    if (mode < -1 || mode > MODE_LAST) { LOG(log_s("exec("); log_s(src); log_s("): mode: use Native, DLAA, UltraQuality, Quality, Balanced, Performance, UltraPerformance or Auto")); return; }
    if (mode == -1) { mode = auto_mode(); LOGC(log_s("mode Auto: "); log_s(MODE_NAMES[mode]); log_s(" for this screen (choose another in Settings > Graphics > Advanced)")); }
    g_cfg.mode = mode;
    if (mode != MODE_NATIVE && g_cfg.dlss && !g_no_upscaler && !g_dl.disabled) upscaler_probe();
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
        if (ow != g_win_w || oh != g_win_h) {
            for (j = 0; "r_NativeWidth "[j]; j++) cmd[i++] = "r_NativeWidth "[j];
            utoa_w(num, ow); for (j = 0; num[j]; j++) cmd[i++] = num[j];
            for (j = 0; "; r_NativeHeight "[j]; j++) cmd[i++] = "; r_NativeHeight "[j];
            utoa_w(num, oh); for (j = 0; num[j]; j++) cmd[i++] = num[j];
            cmd[i++] = ';'; cmd[i++] = ' ';
            if (keep) { cmd[i] = 0; exec_commands(cmd, src); }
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
    if (!keep) exec_commands(cmd, src);
    if (!streq(src, "menu") || g_no_upscaler || g_dl.disabled) dlssmode_sync(mode);
}
/* 0.7.0: options-menu cvar. The menu mod (tools/menu-mod, Mods/KCDDLSS) binds an "DLSS / Upscaling" row in Advanced Graphics to the
 * console variable r_DLSSMode through the UI flowgraph's Debug:ConsoleVariable node (FINDINGS_KCD_UI_PAKS.md). Menu values:
 * 0 Off (native), 1 Ultra Quality (0.7.4), 2 Quality, 3 Balanced, 4 Performance, 5 Ultra Performance. The plugin registers the cvar itself (IConsole::RegisterInt,
 * slot from FINDINGS_KCD_CONSOLE.md), polls it every tick, applies the mode and writes "Mode = X" back into KCDDLSS.ini (the game does
 * not persist foreign cvars in attributes.xml). "mode X" console/ini changes update the cvar so the menu row shows the truth. */
#define CON_SLOT_REGISTERINT 3          /* IConsole vtable slot 3 = RegisterInt(this, name, int value, int flags, help, cb) (FINDINGS_KCD_CONSOLE.md); -1 = feature off */
#define CVAR_DLSSMODE "r_DLSSMode"
#define CVAR_DLSSPRESET "r_DLSSPreset"   /* 0.7.2: menu row "DLSS Model": 0 Transformer, 1 CNN (ini Preset =) */
static void *g_cv_dlsspreset; static int g_dlsspreset_last = -99;
#define CVAR_DLSSGI "r_DLSSGI"   /* GIFullRes from the in-game console: 0 the game's own GI values, 1 the plugin's (1/3 of the render size) */
static void *g_cv_gi; static int g_gi_last = -99;
#define CVAR_DLSSFG "r_DLSSFrameGen"   /* 1.1.0: frame generation 0 off, 2 3 4 = 2x 3x 4x (ini FrameGeneration, menu row) */
static void *g_cv_fg; static int g_fg_last = -99;
#define CVAR_DLSSSHARP "r_DLSSSharpness"   /* 1.2.0: menu row "Sharpening": 0 Off, 1 Low, 2 Medium, 3 High (ini Sharpness 0..1) */
static void *g_cv_sharp; static int g_sharp_last = -99;
#define CVAR_DLSSINFO "r_DLSSInfo"     /* 1.2.0: status line in the game (ini ShowInfo) */
static void *g_cv_info; static int g_info_last = -99;
static const char *const SHARP_INI[4] = { "0", "0.3", "0.6", "0.9" };
static int sharp2menu(float v) { return v <= 0 ? 0 : v < 0.45f ? 1 : v < 0.75f ? 2 : 3; }   /* the row shows the nearest step; a value from the ini is used as it is */
typedef void *(*PFN_RegisterInt)(void *console, const char *name, int value, int flags, const char *help, void *callback);
static void *g_cv_dlssmode; static int g_dlssmode_last = -99;
#define MENU_LAST 7   /* 1.0.0: 7 DLAA, second in the row; the older numbers stay as they were */
static const int MENU2MODE[MENU_LAST + 1] = { MODE_NATIVE, 4, 2, 1, 0, 3, MODE_NATIVE, MODE_DLAA };   /* [6] = Unsupported, handled before this table */
#define MENU_MODE_UNSUPPORTED 6     /* 0.7.4: 7th choice of the row, pinned when no upscaler exists (g_no_upscaler) */
static int g_row_unsupp = -1;       /* the page has the Unsupported choices (-1: not loaded yet, it gets them when g_no_upscaler is set) */
static int mode2menu(int m) { switch (m) { case 0: return 4; case 1: return 3; case 2: return 2; case 3: return 5; case 4: return 1; case MODE_NATIVE: return 0; case MODE_DLAA: return 7; default: return 4; } }
static int menu_mode(int mode)      /* what the row shows: the truth, not the wish */
{
    if (!g_no_upscaler && !g_dl.disabled) return mode2menu(mode);
    return g_no_upscaler && g_row_unsupp ? MENU_MODE_UNSUPPORTED : 0;
}
static int menu_preset(void) { return g_cfg.preset == 1 || (g_cfg.preset == 3 && g_cfg.preset_val >= 1 && g_cfg.preset_val <= 6) ? 1 : 0; }   /* the letters A to F are CNN models */
/* rewrite the "Mode = ..." line of KCDDLSS.ini (first line whose key is Mode; appended if missing); keeps the rest byte for byte */
static int key_at(const char *buf, int k, const char *key)   /* "Key" at buf[k], case-insensitive, followed by space, tab or '=' */
{
    int j; for (j = 0; key[j]; j++) { char c = buf[k + j]; if (c >= 'A' && c <= 'Z') c = (char)(c + 32); if (c != key[j]) return 0; }
    return buf[k + j] == ' ' || buf[k + j] == '=' || buf[k + j] == '\t';
}
static void ini_save_key(const char *key, const char *lkey, const char *name)   /* rewrite "Key = name" in KCDDLSS.ini (lkey = key in lower case) */
{
    WCHAR path[MAX_PATH + 40], tmp[MAX_PATH + 40]; HANDLE h; DWORD n = 0, w = 0, err; int i = 0, o = 0, done = 0, ok, j; char *buf, *out; const char *t;
    ini_path(path, L"\\KCDDLSS.ini"); ini_path(tmp, L"\\KCDDLSS.ini.new");
    buf = ini_read(&n, &err);
    if (!buf && err != ERROR_FILE_NOT_FOUND) { LOGC(log_s("menu: KCDDLSS.ini cannot be read (error "); log_u(err); log_s("), "); log_s(key); log_s(" = "); log_s(name); log_s(" is not saved")); return; }   /* never write a file whose text we do not have */
    out = VirtualAlloc(NULL, (SIZE_T)n + 256, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!out) { if (buf) VirtualFree(buf, 0, MEM_RELEASE); return; }
    while (i < (int)n) {
        int ls = i, k = i, e; if (!i && n >= 3 && (BYTE)buf[0] == 0xef && (BYTE)buf[1] == 0xbb && (BYTE)buf[2] == 0xbf) { while (i < 3) out[o++] = buf[i++]; ls = k = 3; }   /* byte order mark: stays in front */
        while (buf[k] == ' ' || buf[k] == '\t') k++;
        e = ls; while (e < (int)n && buf[e] != '\n') e++;                     /* e = end of line (at '\n' or n) */
        if (!done && key_at(buf, k, lkey)) {
            t = key; while (*t) out[o++] = *t++; out[o++] = ' '; out[o++] = '='; out[o++] = ' '; for (j = 0; name[j]; j++) out[o++] = name[j];
            if (e > ls && buf[e - 1] == '\r') out[o++] = '\r';
            done = 1;
        } else for (j = ls; j < e; j++) out[o++] = buf[j];
        if (e < (int)n) out[o++] = '\n';
        i = e + 1;
    }
    if (!done) { t = key; if (o && out[o - 1] != '\n') { out[o++] = '\r'; out[o++] = '\n'; } while (*t) out[o++] = *t++; out[o++] = ' '; out[o++] = '='; out[o++] = ' '; for (j = 0; name[j]; j++) out[o++] = name[j]; out[o++] = '\r'; out[o++] = '\n'; }
    /* a new file, then swapped in: a crash or a full disk leaves the old settings, not half of them */
    h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    ok = h != INVALID_HANDLE_VALUE;
    if (ok) { ok = WriteFile(h, out, (DWORD)o, &w, NULL) && w == (DWORD)o; CloseHandle(h); if (ok) ok = MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING); if (!ok) DeleteFileW(tmp); }
    if (buf) VirtualFree(buf, 0, MEM_RELEASE);
    VirtualFree(out, 0, MEM_RELEASE);
    if (!ok) { LOGC(log_s("menu: KCDDLSS.ini cannot be written, "); log_s(key); log_s(" = "); log_s(name); log_s(" is not saved")); return; }
    LOG(log_s("menu: KCDDLSS.ini "); log_s(key); log_s(" = "); log_s(name); log_s(" saved"));
}
static void ini_save_mode(int mode)
{
    const char *name = (mode >= 0 && mode <= MODE_LAST) ? MODE_NAMES[mode] : "Auto";
    ini_save_key("Mode", "mode", name);
}
static int fg_menu(void) { return g_cfg.fg <= 2 ? g_cfg.fg : !fg_multi() ? 2 : g_cfg.fg > 4 ? 4 : g_cfg.fg; }   /* only what the menu row can show */
static void dlssmode_register(void)
{
    void *console; static int tried;
    if (g_cv_dlssmode || tried || CON_SLOT_REGISTERINT < 0) return;
    console = console_ptr(); if (!console) return;
    tried = 1;
    g_cv_dlssmode = cvar_find(CVAR_DLSSMODE);
    if (!g_cv_dlssmode)
        g_cv_dlssmode = ((PFN_RegisterInt)VT(console, CON_SLOT_REGISTERINT))(console, CVAR_DLSSMODE, menu_mode(g_cfg.mode), 0,
            "KCD DLSS plugin: upscaling mode set from the options menu. 0 Off (native), 1 Ultra Quality, 2 Quality, 3 Balanced, 4 Performance, 5 Ultra Performance, 6 Unsupported (no upscaler on this system), 7 DLAA (DLSS at native resolution)", NULL);
    if (g_cv_dlssmode) { g_dlssmode_last = cvar_int(g_cv_dlssmode); LOG(log_s("menu: cvar " CVAR_DLSSMODE " registered, value "); log_i(g_dlssmode_last)); }
    else LOG(log_s("menu: cvar " CVAR_DLSSMODE " could not be registered (RegisterInt returned NULL)"));
    g_cv_dlsspreset = cvar_find(CVAR_DLSSPRESET);
    if (!g_cv_dlsspreset)
        g_cv_dlsspreset = ((PFN_RegisterInt)VT(console, CON_SLOT_REGISTERINT))(console, CVAR_DLSSPRESET, menu_preset(), 0,
            "KCD DLSS plugin: DLSS model set from the options menu. 0 Transformer (DLSS 4), 1 CNN (DLSS 3)", NULL);
    if (g_cv_dlsspreset) { g_dlsspreset_last = cvar_int(g_cv_dlsspreset); LOG(log_s("menu: cvar " CVAR_DLSSPRESET " registered, value "); log_i(g_dlsspreset_last)); }
    else LOG(log_s("menu: cvar " CVAR_DLSSPRESET " could not be registered"));
    g_cv_gi = cvar_find(CVAR_DLSSGI);
    if (!g_cv_gi) g_cv_gi = ((PFN_RegisterInt)VT(console, CON_SLOT_REGISTERINT))(console, CVAR_DLSSGI, g_cfg.gifull ? 1 : 0, 0,
            "KCD DLSS plugin: global illumination size (ini GIFullRes). 0 the game's own values, 1 a third of the render size (e_svoTI_LowSpecMode 3 + e_svoTI_ResScaleBase 0)", NULL);
    if (g_cv_gi) g_gi_last = cvar_int(g_cv_gi);
    g_cv_sharp = cvar_find(CVAR_DLSSSHARP);
    if (!g_cv_sharp) g_cv_sharp = ((PFN_RegisterInt)VT(console, CON_SLOT_REGISTERINT))(console, CVAR_DLSSSHARP, sharp2menu(g_cfg.sharpness), 0,
            "KCD DLSS plugin: sharpening of the 3D picture after the upscaling. 0 off, 1 low, 2 medium, 3 high", NULL);
    if (g_cv_sharp) g_sharp_last = cvar_int(g_cv_sharp);
    g_cv_info = cvar_find(CVAR_DLSSINFO);
    if (!g_cv_info) g_cv_info = ((PFN_RegisterInt)VT(console, CON_SLOT_REGISTERINT))(console, CVAR_DLSSINFO, g_cfg.showinfo, 0,
            "KCD DLSS plugin: 1 = a line in the corner of the screen: upscaling mode, sizes, model and frame rate with and without generated frames", NULL);
    if (g_cv_info) g_info_last = cvar_int(g_cv_info) != 0;
    g_cv_fg = cvar_find(CVAR_DLSSFG);
    if (!g_cv_fg) g_cv_fg = ((PFN_RegisterInt)VT(console, CON_SLOT_REGISTERINT))(console, CVAR_DLSSFG, fg_menu(), 0,
            "KCD DLSS plugin: frame generation (needs DLSS / DLAA on). 0 off, 2 = 2x, 3 = 3x, 4 = 4x (3x and 4x: GeForce RTX 50 only). Turning it on needs a restart of the game when it was off at the start", NULL);
    if (g_cv_fg) { g_fg_last = cvar_int(g_cv_fg); LOG(log_s("menu: cvar " CVAR_DLSSFG " registered, value "); log_i(g_fg_last)); }
}
static void info_poll(void)   /* r_DLSSInfo from the console */
{
    int v = g_cv_info ? cvar_int(g_cv_info) != 0 : 0;
    if (!g_cv_info || v == g_info_last) return;
    g_info_last = v; g_cfg.showinfo = v;
    ini_save_key("ShowInfo", "showinfo", v ? "1" : "0");
}
static void cvar_put(void *cv, int *last, int v) { char num[12]; if (!cv || cvar_int(cv) == v) return; utoa_w(num, (unsigned)v); ((PFN_ForceSet)VT(cv, 10))(cv, num); *last = cvar_int(cv); }
static void cvars_resync(void)   /* the variables were registered at the first device; the adapter that draws is known only now */
{
    cvar_put(g_cv_dlsspreset, &g_dlsspreset_last, menu_preset());
    cvar_put(g_cv_fg, &g_fg_last, fg_menu());
}
static void sharp_poll(void)   /* r_DLSSSharpness from the menu or the console */
{
    int v;
    if (!g_cv_sharp) return;
    v = cvar_int(g_cv_sharp);
    if (v == g_sharp_last) return;
    if (v < 0 || v > 3) { v = v < 0 ? 0 : 3; ((PFN_ForceSet)VT(g_cv_sharp, 10))(g_cv_sharp, v ? "3" : "0"); }
    g_sharp_last = v; g_cfg.sharpness = parse_num(SHARP_INI[v]);
    LOGC(log_s("menu: " CVAR_DLSSSHARP " -> "); log_i(v); log_s(" (Sharpness "); log_s(SHARP_INI[v]); log_s(")"));
    ini_save_key("Sharpness", "sharpness", SHARP_INI[v]);
}
static void fg_poll(void)   /* r_DLSSFrameGen from the menu or the console */
{
    int v; char num[12];
    if (!g_cv_fg) return;
    v = cvar_int(g_cv_fg);
    if (v == g_fg_last) return;
    if (v == 1 || v < 0 || v > 6) { v = v == 1 ? 2 : v < 0 ? 0 : 6; utoa_w(num, (unsigned)v); ((PFN_ForceSet)VT(g_cv_fg, 10))(g_cv_fg, num); }
    g_fg_last = v; g_cfg.fg = v; utoa_w(num, (unsigned)v);
    LOGC(log_s("menu: " CVAR_DLSSFG " -> "); log_i(v); log_s(v > 0 && g_mac && !g_mac_fg ? ": not available on a Mac" : v > 0 && !g_fg.sc ? ": starts with the next launch of the game" : v > 0 ? ": frame generation on" : ": frame generation off"));
    ini_save_key("FrameGeneration", "framegeneration", num);
}
static void dlsspreset_sync(void)         /* after a preset change from the ini/console: show it in the menu cvar */
{
    int v = menu_preset();
    if (!g_cv_dlsspreset || cvar_int(g_cv_dlsspreset) == v) { g_dlsspreset_last = v; return; }
    ((PFN_ForceSet)VT(g_cv_dlsspreset, 10))(g_cv_dlsspreset, v == 2 ? "2" : v ? "1" : "0"); g_dlsspreset_last = cvar_int(g_cv_dlsspreset);
}
static void dlssmode_sync(int mode)        /* after a mode change from the ini/console: show it in the menu cvar */
{
    char num[12]; int v = menu_mode(mode);
    if (!g_cv_dlssmode || cvar_int(g_cv_dlssmode) == v) { g_dlssmode_last = v; return; }
    utoa_w(num, (unsigned)v); ((PFN_ForceSet)VT(g_cv_dlssmode, 10))(g_cv_dlssmode, num); g_dlssmode_last = cvar_int(g_cv_dlssmode);
}
static void dlssmode_poll(void)
{
    int v;
    if (!g_cv_dlssmode) return;
    v = cvar_int(g_cv_dlssmode);
    if (v == g_dlssmode_last) return;
    g_dlssmode_last = v;
    if (g_no_upscaler || v == MENU_MODE_UNSUPPORTED) {   /* 0.7.4: no upscaler -> the row stays on "Unsupported"; with one, "Unsupported" is not a choice: snap back */
        LOG(log_s("menu: " CVAR_DLSSMODE " -> "); log_i(v); log_s(g_no_upscaler ? ": no upscaler on this system, the row goes back" : ": Unsupported is not selectable here, back to the current mode"));
        if (g_no_upscaler && v == 0 && g_cfg.mode != MODE_NATIVE) { g_cfg.mode = MODE_NATIVE; ini_save_mode(MODE_NATIVE); }   /* the player knows: no notice at the next start */
        dlssmode_sync(g_cfg.mode); return;
    }
    if (v < 0 || v > MENU_LAST) { LOG(log_s("menu: " CVAR_DLSSMODE " "); log_i(v); log_s(" out of range (0..7), ignored")); return; }
    LOGC(log_s("menu: " CVAR_DLSSMODE " -> "); log_i(v); log_s(" ("); log_s(MODE_NAMES[MENU2MODE[v]]); log_s(")"));
    if (g_dl.disabled || MENU2MODE[v] != g_cfg.mode) { g_dl.disabled = g_dl.rebuilt = 0; g_dl.why = NULL; mode_apply(MENU2MODE[v], "menu"); ini_save_mode(MENU2MODE[v]); }
}
static void dlsspreset_poll(void)
{
    int v; char cmd[24]; const char *name; int j;
    if (!g_cv_dlsspreset) return;
    v = cvar_int(g_cv_dlsspreset);
    if (v == g_dlsspreset_last) return;
    g_dlsspreset_last = v;
    if (v < 0 || v > 1) { LOG(log_s("menu: " CVAR_DLSSPRESET " "); log_i(v); log_s(" out of range (0..1), ignored")); return; }
    name = v ? "CNN" : "Transformer";
    LOGC(log_s("menu: " CVAR_DLSSPRESET " -> "); log_i(v); log_s(" ("); log_s(name); log_s(")"));
    if (menu_preset() == v) return;
    { const char *t = "preset "; j = 0; while (*t) cmd[j++] = *t++; t = name; while (*t) cmd[j++] = *t++; cmd[j] = 0; }
    exec_commands(cmd, "menu");
    ini_save_key("Preset", "preset", name);
}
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
    void **vt; DWORD old, tmp; int was;
    if (g_aa_vt || !g_cfg.prereq || !g_wh_base) return;
    g_cv_aa = cvar_find("r_AntialiasingMode");
    if (!g_cv_aa) return;   /* not registered yet: retried at the next device / tick */
    vt = *(void ***)g_cv_aa;
    if (!readable((BYTE *)vt, 11 * sizeof(void *)) || !vt[7] || !vt[8] || !vt[9] || !vt[10] || !VirtualProtect(&vt[7], 4 * sizeof(void *), PAGE_READWRITE, &old)) {
        g_aa_vt = (void **)1; LOG(log_s("pin: r_AntialiasingMode vtable not writable: no pin (the 6 s tick forces it as before)")); return;
    }
    g_aa_orig_set = (PFN_SetInt)vt[7]; g_aa_orig_setf = (PFN_SetFloat)vt[8]; g_aa_orig_sets = (PFN_SetStr)vt[9]; g_aa_orig_force = (PFN_SetStr)vt[10];
    vt[7] = (void *)my_cvar_set_int; vt[8] = (void *)my_cvar_set_float; vt[9] = (void *)my_cvar_set_str; vt[10] = (void *)my_cvar_force;
    VirtualProtect(&vt[7], 4 * sizeof(void *), old, &tmp);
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
    if (!g_startup_done || (int)(now - last_fix) < (streak >= 5 ? 60000 : 3000)) return;   /* 0.7.1: no fix limit (every menu Apply puts the values back), logs thinned */
    if (g_cfg.prereq) {
        cv = cvar_find("r_AntialiasingMode"); if (cv && cvar_int(cv) != 0 && !g_aa_free) bad = 1;
        cv = cvar_find("r_FullscreenNativeRes"); if (cv && cvar_int(cv) != 1) bad = 1;
    }
    if (g_cfg.gifull && (!gi_check() || !gi_cone_ok())) bad = 1;
    if (!bad) { streak = 0; return; }
    if ((int)(now - last_fix) < 5000 || streak >= 5) { if (++streak == 5) LOG(log_s("watchdog: five times in a row and the values do not stay: trying once a minute from now on")); } else streak = 0;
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
        else if (g_true_nw && ow && (ow != g_true_nw || oh != g_true_nh)) kind = 2;              /* output size followed r_Width */
        else return;
    } else if (g_true_nw && ow >= w && oh >= h && ow == g_true_nw && oh == g_true_nh && !(ow == g_win_w && oh == g_win_h && (w != ow || h != oh))) {
        kind = 4;                                                                                 /* 0.8.2: a "1280x720 > 1080p" entry: the output (r_NativeWidth) is unchanged */
    } else if (g_true_nw && (w != g_true_nw || h != g_true_nh) && w >= 640 && h >= 480 && w <= 16384 && h <= 16384) {
        kind = 3; if ((int)w != g_own_w || (int)h != g_own_h) g_own_w = g_own_h = g_own_sure = 0;   /* the settings page writes the old size again at every Confirm */
        g_true_nw = w; g_true_nh = h;                                                   /* a real resolution change */
        if (ow >= w && oh >= h && ow <= 16384 && oh <= 16384 && !(ow == g_win_w && oh == g_win_h)) { g_true_nw = ow; g_true_nh = oh; }   /* 0.8.2: the entry carries its own output size */
    } else kind = 4;                                                                             /* r_Width = output size again */
    if ((int)(now - win_t0) > 10000) { win_t0 = now; win_n = 0; }
    if (++win_n > 20) { hold_until = now + 10000; LOG(log_s("watchdog: 20 fixes in 10 s, something fights back: pausing for 10 s")); return; }
    if (logged < 10 || (win_n % 10) == 0) {
        logged++;
        LOG(log_s("watchdog: "); log_s(kind == 1 ? "the game put r_FullscreenNativeRes back" : kind == 2 ? "the output size followed our render size" : kind == 3 ? "the game changed the resolution: new output size" : "r_Width changed to the output size");
            log_s(" (r_Width "); log_u(w); log_s("x"); log_u(h); log_s(", r_NativeWidth "); log_u(ow); log_s("x"); log_u(oh); log_s(", native-res "); log_i(fs); log_s("): re-forcing now"));
    }
    if (g_cfg.prereq && fs != 1) prereq_apply("watchdog");
    if (g_true_nw && cv_nw && cv_nh && ow && oh && (ow != g_true_nw || oh != g_true_nh)) {   /* the game keeps r_NativeWidth at 0 (run 065): leave 0 alone */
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
    if (!force && (int)(now - tl) < 100) return;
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
    if (!DeleteFileW(path)) { LOG(log_s("exec(cmd): cannot delete KCDDLSS.cmd, not executed")); return; }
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
    if ((int)(now - last) < 500) return;
    last = now;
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
static int ctxh_find(ID3D11DeviceContext *c) { void **vt = *(void ***)c; int i; if (vt == g_vt_over) vt = g_vt_under; for (i = 0; i < g_ctxh_n; i++) if (g_ctxh[i].vt == vt) return i; return 0; }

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
/* ---- Depth of field without fireflies. The game blurs the small picture before the upscale: MotionBlur.cfx DownscaleDofPS halves the HDR
 * scene with a plain average, a 49-tap gather blurs it, and a last pass keeps the brightest of 9 samples. One glint of a single pixel, there in
 * one frame and gone in the next (the jitter moves it), so becomes a glowing dot that flickers, too large for the upscaler to calm down.
 * Right after the halving step its two colour layers are written again from the same scene, with every pixel limited to a few times its
 * surroundings. Only the blurred layers come from there: what is in focus is not touched. Targets of that step: near layer (colour * alpha,
 * alpha = saturate(near blur)), far layer (the same with the far blur), blur sizes (near, far); it reads the depth at t0 and the scene at t1. */
#define DOF_HLSL \
"Texture2D<float4> s : register(t0); Texture2D<float2> b : register(t1);\n" \
"cbuffer C : register(b0) { float k, w, h, pad; };\n" \
"struct O { float4 n : SV_Target0; float4 f : SV_Target1; };\n" \
"float3 g(int2 p) { return max(s.Load(int3(clamp(p, int2(0, 0), int2(w, h) - 1), 0)).rgb, 0); }\n" \
"float l(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)) + 0.0001; }\n" \
"float a4(int2 p) { return log2(l(g(p))) + log2(l(g(p + int2(1, 0)))) + log2(l(g(p + int2(2, 0)))) + log2(l(g(p + int2(3, 0)))); }\n" \
"float3 c1(int2 p, float m) { float3 c = g(p); return c * min(1, m / l(c)); }\n" \
"float3 r4(int2 p, float m, float e, float i) { return c1(p, m) * e + c1(p + int2(1, 0), m) * i + c1(p + int2(2, 0), m) * i + c1(p + int2(3, 0), m) * e; }\n" \
"O ps(float4 pos : SV_Position) {\n" \
"  int2 q = int2(pos.xy), p = q * 2 - 1;\n" \
"  float m = exp2((a4(p) + a4(p + int2(0, 1)) + a4(p + int2(0, 2)) + a4(p + int2(0, 3))) / 16) * k;\n"   /* the surroundings: geometric mean of the 4x4 pixels, a single bright one hardly moves it */ \
"  float3 r = r4(p, m, 0.05, 0.05) + r4(p + int2(0, 1), m, 0.05, 0.1) + r4(p + int2(0, 2), m, 0.05, 0.1) + r4(p + int2(0, 3), m, 0.05, 0.05);\n"   /* the game's own weights */ \
"  float2 z = b.Load(int3(q, 0)); float n = saturate(z.x); O o; o.n = float4(r * n, n); o.f = float4(r * z.y, z.y); return o;\n" \
"}\n"
/* ---- Hair keeps its edge in front of a blurred background. The last step of the blur (MotionBlur.cfx CompositeDofPS) mixes the blurred layer in by the
 * depth of each pixel, but the soft ends of hair have no depth of their own (only strands above an opacity limit write it): they count as background and
 * are painted over with the blurred wall, other ones in every frame because the jitter moves them. And next to something in focus the half-size blurred
 * layer is empty (colour * 0.00001 in 16 bits, divided by it again): black or wrong specks. Right after that step the scene is put back over it where
 * (a) the blurred layer is empty, or (b) the pixel looks more like the thing in focus beside it than like the blurred background. The step's own
 * textures and constants are still bound: t0 depth, t1 near layer, t2 far layer, t4 scene, b0 as below. */
#define EDGE_HLSL \
"Texture2D<float> z : register(t0); Texture2D<float4> n : register(t1); Texture2D<float4> f : register(t2); Texture2D<float4> s : register(t4);\n" \
"SamplerState l : register(s2); cbuffer P : register(b0) { float4 f1, f0, nf, ss; };\n" \
"static const int2 T[20] = { int2(1,0), int2(-1,0), int2(0,1), int2(0,-1), int2(2,1), int2(-2,-1), int2(-1,2), int2(1,-2), int2(3,-1), int2(-3,1), int2(1,3), int2(-1,-3),\n" \
"  int2(4,2), int2(-4,-2), int2(-2,4), int2(2,-4), int2(5,-1), int2(-5,1), int2(1,5), int2(-1,-5) };\n" \
"float far(int2 p) { float c = saturate(z.Load(int3(clamp(p, int2(0, 0), int2(ss.xy) - 1), 0)) * nf.y * f0.x + f0.y); return saturate(c * c * f1.w); }\n" \
"float4 ps(float4 pos : SV_Position) : SV_Target {\n" \
"  int2 p = int2(pos.xy); float a = far(p); if (a < 0.02) discard;\n" \
"  float2 u = pos.xy / ss.xy; float4 b = f.SampleLevel(l, u, 0); float3 c = max(s.Load(int3(p, 0)).rgb, 0), m = 0; float w = 0;\n" \
"  float k = 1 - smoothstep(0.05, 0.4, b.a / a);\n"   /* (a) */ \
"  [loop] for (int i = 0; i < 20; i++) { int2 q = clamp(p + T[i], int2(0, 0), int2(ss.xy) - 1); float e = saturate(1 - 2 * far(q) / a); m += e * max(s.Load(int3(q, 0)).rgb, 0); w += e; }\n" \
"  if (w > 0) { float3 g = sqrt(max(b.rgb, 0) / max(b.a, 0.0001)), d = sqrt(m / w) - g; k = max(k, smoothstep(0.08, 0.35, dot(sqrt(c) - g, d) / (dot(d, d) + 0.01 * dot(g, g) + 0.000001)) * saturate(w)); }\n"   /* (b) */ \
"  k *= 1 - saturate(n.SampleLevel(l, u, 0).a); if (k <= 0.004) discard; return float4(c, k);\n" \
"}\n"
/* ---- The blurred background does not sparkle (BUG-24). The half-size picture the blur starts from is made of other pixels in every frame (the jitter moves
 * them), and the blur turns each of its bright pixels into a small disc: grass behind the depth of field is a field of flickering discs, and the upscaler
 * needs up to two seconds to calm it down, most of all right after a camera cut. So the far layer is averaged over the last frames before it is blurred:
 * the frame before is fetched from where the camera saw the same place (depth and both cameras), limited to what the pixels around it show now, so things
 * that move leave no trail (a wider limit was no calmer in the game), and mixed with 1/n, down to a tenth. A cut or a frame without the blur starts again. */
#define AVG_HLSL \
"Texture2D<float4> c : register(t0); Texture2D<float4> o : register(t1); Texture2D<float> z : register(t2); SamplerState l : register(s0);\n" \
"cbuffer C : register(b0) { float4 m0, m1, m2, m3; float a, d, w, h; };\n" \
"float4 ps(float4 pos : SV_Position) : SV_Target {\n" \
"  int2 q = int2(pos.xy), e = int2(w, h) - 1; float4 n = c.Load(int3(q, 0)), lo = n, hi = n;\n" \
"  [loop] for (int i = 0; i < 9; i++) { float4 v = c.Load(int3(clamp(q + int2(i % 3 - 1, i / 3 - 1), int2(0, 0), e), 0)); lo = min(lo, v); hi = max(hi, v); }\n" \
"  float2 b = pos.xy / float2(w, h); float g = d * (1 - 1 / max(z.Load(int3(q * 2, 0)), 0.000001));\n"   /* the game's depth is distance / far plane; d = the far end of the projection */ \
"  float4 t = b.x * m0 + b.y * m1 + g * m2 + m3; float2 u = t.xy / t.w; float s = t.w > 0 && u.x >= 0 && u.y >= 0 && u.x <= 1 && u.y <= 1 ? a : 1;\n" \
"  return lerp(clamp(o.SampleLevel(l, saturate(u), 0), lo, hi), n, s);\n" \
"}\n"
static struct { ID3D11Device *dev; ID3D11PixelShader *ps, *edge, *avg; ID3D11BlendState *mix; ID3D11Buffer *cb, *ca; ID3D11SamplerState *lin; ID3D11Texture2D *of, *t[2]; ID3D11ShaderResourceView *sizes, *v[2]; int failed, pend, told, after, hn; UINT w, h; unsigned int n, ne, na, hf; } g_dof;   /* t, v: this frame's far layer, the average */
static void avg_free(void) { int i; for (i = 0; i < 2; i++) { REL(g_dof.v[i]); REL(g_dof.t[i]); } g_dof.hn = 0; }
static ID3D11PixelShader *dof_compile(ID3D11Device *dev, const char *src, UINT len)
{
    HMODULE dc = GetModuleHandleW(L"d3dcompiler_47.dll"); PFN_D3DCompile compile; ID3D10Blob *p = NULL, *err = NULL; ID3D11PixelShader *ps = NULL;
    if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    if (!compile || FAILED(compile(src, len, "kcd_dlss_blur", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &p, &err)) || !p
        || FAILED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(p), ID3D10Blob_GetBufferSize(p), NULL, &ps))) {
        ps = NULL; LOG(log_s("blur: shader failed"); if (err) { log_s(": "); log_s((const char *)ID3D10Blob_GetBufferPointer(err)); });
    }
    REL(p); REL(err); return ps;
}
#if DBG
static void dof_live(ID3D11Device *dev)   /* KCDDLSS_blur.hlsl next to the plugin replaces the shader while the game runs */
{
    static char buf[16384]; static FILETIME was; static DWORD at; WCHAR path[MAX_PATH + 40]; WIN32_FILE_ATTRIBUTE_DATA fa; HANDLE h; DWORD n = 0; ID3D11PixelShader *ps;
    if (GetTickCount() - at < 500) return;
    at = GetTickCount(); ini_path(path, L"\\KCDDLSS_blur.hlsl");
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fa) || (fa.ftLastWriteTime.dwLowDateTime == was.dwLowDateTime && fa.ftLastWriteTime.dwHighDateTime == was.dwHighDateTime)) return;
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    ReadFile(h, buf, sizeof buf, &n, NULL); CloseHandle(h); was = fa.ftLastWriteTime;
    ps = dof_compile(dev, buf, n); LOG(log_s("blur: shader file "); log_s(ps ? "in use" : "not used")); if (ps) { REL(g_dof.ps); g_dof.ps = ps; }
}
#endif
static int dof_init(ID3D11Device *dev)
{
    static const char src[] = DOF_HLSL; D3D11_BUFFER_DESC bd;
    if (g_dof.dev == dev && (g_dof.ps || g_dof.failed)) return !g_dof.failed;
    REL(g_dof.ps); REL(g_dof.edge); REL(g_dof.avg); REL(g_dof.mix); REL(g_dof.cb); REL(g_dof.ca); REL(g_dof.lin); REL(g_dof.sizes); avg_free(); g_dof.of = NULL; g_dof.dev = dev; g_dof.failed = 1;
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (sharp_init(dev) && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_dof.cb)) && (g_dof.ps = dof_compile(dev, src, sizeof src - 1))) g_dof.failed = 0;
    if (!g_dof.failed) {
        static const char es[] = EDGE_HLSL; D3D11_BLEND_DESC b; memset(&b, 0, sizeof b);
        b.RenderTarget[0].BlendEnable = TRUE; b.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA; b.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA; b.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO; b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE; b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; b.RenderTarget[0].RenderTargetWriteMask = 7;   /* not the alpha */
        if (FAILED(ID3D11Device_CreateBlendState(dev, &b, &g_dof.mix))) g_dof.mix = NULL; else g_dof.edge = dof_compile(dev, es, sizeof es - 1);
    }
    if (!g_dof.failed) {
        static const char as[] = AVG_HLSL; D3D11_SAMPLER_DESC sd;
        memset(&sd, 0, sizeof sd); sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxAnisotropy = 1; sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        bd.ByteWidth = 80;
        if (SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_dof.ca)) && SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sd, &g_dof.lin))) g_dof.avg = dof_compile(dev, as, sizeof as - 1);
    }
    LOG(log_s(g_dof.failed ? "blur: off, the shader could not be made" : "blur: shader ready"));
    return !g_dof.failed;
}
static int view_desc(ID3D11View *v, D3D11_TEXTURE2D_DESC *d, ID3D11Resource **keep)
{
    ID3D11Resource *res = NULL; int ok; if (!v) return 0;
    ID3D11View_GetResource(v, &res); ok = res && tex_desc(res, d); if (ok && keep) *keep = res; else REL(res);
    return ok;
}
static int dof_targets(UINT n, ID3D11RenderTargetView *const *rt)   /* three half-size targets: colour, colour, blur sizes */
{
    D3D11_TEXTURE2D_DESC d[3]; UINT i;
    if (n < 3 || !rt || !rt[0] || !rt[1] || !rt[2]) return 0;
    for (i = 3; i < n; i++) if (rt[i]) return 0;
    for (i = 0; i < 3; i++) if (!view_desc((ID3D11View *)rt[i], &d[i], NULL)) return 0;
    return d[2].Format == DXGI_FORMAT_R16G16_FLOAT && d[0].Format == DXGI_FORMAT_R16G16B16A16_FLOAT && d[1].Format == DXGI_FORMAT_R16G16B16A16_FLOAT
           && d[0].Width == d[1].Width && d[0].Width == d[2].Width && d[0].Height == d[1].Height && d[0].Height == d[2].Height;
}
static void dof_state(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt, UINT w, UINT h, ID3D11BlendState *b, ID3D11PixelShader *ps)
{
    D3D11_VIEWPORT vp; vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)w; vp.Height = (float)h; vp.MinDepth = 0; vp.MaxDepth = 1;
    ID3D11DeviceContext_OMSetRenderTargets(c, n, rt, NULL);
    ID3D11DeviceContext_RSSetViewports(c, 1, &vp);
    ID3D11DeviceContext_RSSetState(c, NULL);
    ID3D11DeviceContext_OMSetBlendState(c, b, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(c, NULL, 0);
    ID3D11DeviceContext_SetPredication(c, NULL, FALSE);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, g_sh.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, ps, NULL, 0);
}
/* the step that has just been drawn: is it the last one of the blur (depth t0, half-size layers t1 and t2, scene t4 -> scene-size picture)? Then our pass over it, with its bindings */
static int edge_pass(ID3D11DeviceContext *c)
{
    ID3D11ShaderResourceView *in[5] = { 0 }; ID3D11RenderTargetView *rt = NULL; ID3D11Buffer *cb = NULL; D3D11_BUFFER_DESC bd; D3D11_TEXTURE2D_DESC d; int i, ok = 0; static CtxState st;
    ID3D11DeviceContext_OMGetRenderTargets(c, 1, &rt, NULL);
    if (!rt || !view_desc((ID3D11View *)rt, &d, NULL) || d.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || d.Width != g_dof.w || d.Height != g_dof.h) goto out;
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 5, in); ID3D11DeviceContext_PSGetConstantBuffers(c, 0, 1, &cb);
    if (!in[0] || !in[1] || !in[2] || !in[4] || !cb) goto out;
    ID3D11Buffer_GetDesc(cb, &bd); if (bd.ByteWidth < 64) goto out;
    if (!view_desc((ID3D11View *)in[0], &d, NULL) || d.Width != g_dof.w || d.Height != g_dof.h || (d.Format != DXGI_FORMAT_R32_FLOAT && d.Format != DXGI_FORMAT_R32_TYPELESS)) goto out;
    for (i = 1; i < 3; i++) if (!view_desc((ID3D11View *)in[i], &d, NULL) || d.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || d.Width != g_dof.w / 2 || d.Height != g_dof.h / 2) goto out;
    if (!view_desc((ID3D11View *)in[4], &d, NULL) || d.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || d.Width != g_dof.w || d.Height != g_dof.h) goto out;
    ok = 1; if (!g_edge) goto out;
    ctx_save(c, &st); dof_state(c, 1, &rt, g_dof.w, g_dof.h, g_dof.mix, g_dof.edge); ID3D11DeviceContext_Draw(c, 3, 0); ctx_restore(c, &st);
    if (!g_dof.ne++) LOG(log_s("blur: hair keeps its edge"));
out:
    REL(rt); REL(cb); for (i = 0; i < 5; i++) REL(in[i]);
    return ok;
}
/* the far layer (rt, w x h) mixed with the frames before; inside the saved-state window of dof_pass. depth = the game's, twice the size */
static void avg_pass(ID3D11Device *dev, ID3D11DeviceContext *c, ID3D11RenderTargetView *rt, ID3D11ShaderResourceView *depth, UINT w, UINT h)
{
    static ID3D11ShaderResourceView *const none[3]; const float *V = (const float *)WH(A_POST_VIEW), *P = (const float *)WH(A_POST_PROJ); D3D11_TEXTURE2D_DESC d; ID3D11Resource *layer = NULL; ID3D11ShaderResourceView *sr[3]; double cur[16], prev[16]; float k[20] = { 0 }; int i, cam;
    if (!g_dof.avg || !g_avg || !view_desc((ID3D11View *)depth, &d, NULL) || d.Width / 2 != w || d.Height / 2 != h || (d.Format != DXGI_FORMAT_R32_FLOAT && d.Format != DXGI_FORMAT_R32_TYPELESS)) { g_dof.hn = 0; return; }
    if (g_dof.t[0]) { ID3D11Texture2D_GetDesc(g_dof.t[0], &d); if (d.Width != w || d.Height != h) avg_free(); }
    if (!g_dof.t[0]) {
        memset(&d, 0, sizeof d); d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        for (i = 0; i < 2; i++) if (FAILED(ID3D11Device_CreateTexture2D(dev, &d, NULL, &g_dof.t[i])) || FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dof.t[i], NULL, &g_dof.v[i]))) { avg_free(); REL(g_dof.avg); LOG(log_s("blur: no memory for the average, off")); return; }
    }
    cam = cam_ahead(V, P); if (cam != 1 || g_dl.frames != g_dof.hf + 1) g_dof.hn = 0;
    g_dof.hf = g_dl.frames; ID3D11RenderTargetView_GetResource(rt, &layer);
    if (g_dof.hn) {
        m4d_from(cur, V, P); m4d_from(prev, g_prev_view, g_prev_proj); build_reprojection(k, cur, prev);
        k[16] = g_dof.hn < 9 ? 1.0f / (float)(g_dof.hn + 1) : 0.1f; k[17] = P[11] != 0 ? P[10] / P[11] : 0; k[18] = (float)w; k[19] = (float)h;
        ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, NULL); ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)g_dof.t[0], layer);
        ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)g_dof.ca, 0, NULL, k, 0, 0);
        ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, none); dof_state(c, 1, &rt, w, h, NULL, g_dof.avg);
        ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g_dof.ca); ID3D11DeviceContext_PSSetSamplers(c, 0, 1, &g_dof.lin);
        sr[0] = g_dof.v[0]; sr[1] = g_dof.v[1]; sr[2] = depth; ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, sr);
        ID3D11DeviceContext_Draw(c, 3, 0); ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, none);
        if (!g_dof.na++) LOG(log_s("blur: the background is averaged over the last frames"));
    }
    ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, NULL); ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)g_dof.t[1], layer); g_dof.hn++;
    REL(layer);
}
static void dof_pass(ID3D11DeviceContext *c)   /* the step has been drawn, its bindings are still there */
{
    ID3D11ShaderResourceView *in[2] = { 0 }, *sr[2]; ID3D11RenderTargetView *rt[3] = { 0 }; D3D11_TEXTURE2D_DESC sd, td; ID3D11Resource *sizes = NULL; ID3D11Device *dev = NULL; float k[4] = { 0 };
    static CtxState st;   /* one thread: the immediate context (dof_watch); several KB, and the plugin is built without stack probes */
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 2, in); ID3D11DeviceContext_OMGetRenderTargets(c, 3, rt, NULL);
    if (!view_desc((ID3D11View *)in[1], &sd, NULL) || !view_desc((ID3D11View *)rt[2], &td, &sizes) || sd.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || sd.Width / 2 != td.Width || sd.Height / 2 != td.Height) {
        /* the gather steps have the same targets and read the half-size layers: not ours */
#if DBG
        if (g_dof.told < 6) { g_dof.told++; LOG(log_s("blur: targets fit, t1 "); if (in[1] && view_desc((ID3D11View *)in[1], &sd, NULL)) { log_u(sd.Width); log_s("x"); log_u(sd.Height); log_s(" format "); log_u(sd.Format); } else log_s("empty")); }
#endif
        goto out;
    }
    ID3D11DeviceContext_GetDevice(c, &dev);
    if (!dev || !dof_init(dev)) goto out;
#if DBG
    dof_live(dev);
#endif
    if (g_dof.of != (ID3D11Texture2D *)sizes) { REL(g_dof.sizes); g_dof.of = NULL; if (FAILED(ID3D11Device_CreateShaderResourceView(dev, sizes, NULL, &g_dof.sizes))) { g_dof.sizes = NULL; goto out; } g_dof.of = (ID3D11Texture2D *)sizes; }
    ctx_save(c, &st);
    k[0] = 8.0f / g_cfg.blur;   /* 8 took out as much flicker as 4 in three captured frames and keeps more of the highlights */ k[1] = (float)sd.Width; k[2] = (float)sd.Height; ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)g_dof.cb, 0, NULL, k, 0, 0);
    dof_state(c, 2, rt, td.Width, td.Height, NULL, g_dof.ps);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g_dof.cb);
    sr[0] = in[1]; sr[1] = g_dof.sizes; ID3D11DeviceContext_PSSetShaderResources(c, 0, 2, sr);
    ID3D11DeviceContext_Draw(c, 3, 0);
    avg_pass(dev, c, rt[1], in[0], td.Width, td.Height);
    ctx_restore(c, &st);
    g_dof.w = sd.Width; g_dof.h = sd.Height; g_dof.after = g_dof.edge ? 24 : 0;   /* the last step follows within a few changes of the target */
    if (!g_dof.n++) LOG(log_s("blur: depth of field without fireflies, scene "); log_u(sd.Width); log_s("x"); log_u(sd.Height));
out:
    REL(dev); REL(sizes); REL(in[0]); REL(in[1]); REL(rt[0]); REL(rt[1]); REL(rt[2]);
}
static void dof_watch(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt)
{
    if (g_sc_raw) return;                                   /* our own ctx_restore */
    if (g_dof.pend) { g_dof.pend = 0; dof_pass(c); }
    else if (g_dof.after && g_dof.dev && ID3D11DeviceContext_GetType(c) == D3D11_DEVICE_CONTEXT_IMMEDIATE) { int left = g_dof.after - 1; g_dof.after = 0; if (!edge_pass(c)) g_dof.after = left; }   /* 0 first: the pass sets a target itself and comes by here */
    g_dof.pend = n >= 3 && g_cfg.blur > 0 && g_cfg.mode != MODE_NATIVE && dof_targets(n, rt) && ID3D11DeviceContext_GetType(c) == D3D11_DEVICE_CONTEXT_IMMEDIATE;   /* Off: the game as it is */
}
/* ---- Motion blur after the upscaler. The game blurs the small scene before the upscale (MotionBlur.cfx MotionBlurPS, after the lighting): the upscaler then
 * gets pixels that are already smeared, and other ones in every frame because of the jitter. It cannot match them with the frames before, so everything
 * that moves keeps the jagged edges of the small picture. Now the upscaler gets the scene without blur, and the same blur is drawn on its finished,
 * full-size picture, from the game's own velocity map and tiles (strength, length, radial and directional blur are the game's).
 * The step is found by its order (mb_watch): scene-high strip of tiles, tiles, tiles again, then the scene as the only target. For that one step nothing is
 * bound as target, so the game's own blur is neither drawn nor paid for; when the next target comes, its inputs are still bound and are kept for mb_pass.
 * Only while the upscaler gives a picture in every frame (g_mb.run), otherwise the game's step runs as it is.
 * The picture after the upscaler is tone mapped: light is added up in squared values, in SDR with the highlights stretched again (about the way back
 * through the game's curve), so bright things leave a bright trail as before. */
#define MB_HLSL \
"Texture2D<float4> t : register(t0); Texture2D<float4> v : register(t1); Texture2D<float4> m : register(t2); SamplerState l : register(s0);\n" \
"cbuffer C : register(b0) { float2 os, rs, tn, j; float hdr; float3 pad; };\n"   /* output, render and tile size, jitter in render pixels */ \
"float mx3(float3 c) { return max(c.r, max(c.g, c.b)); }\n" \
"float3 lin(float3 c) { c = max(c, 0); c *= c; return hdr > 0 ? c : c / (1 - 0.85 * min(mx3(c), 1)); }\n" \
"float3 enc(float3 c) { return sqrt(hdr > 0 ? c : c / (1 + 0.85 * mx3(c))); }\n" \
"float2 T(int2 i) { float2 e = (m.Load(int3(clamp(i, int2(0, 0), int2(tn) - 1), 0)).xy - 127.0 / 255) * 2; return e * abs(e); }\n" \
"float2 ld(float2 u) { float2 q = v.Load(int3(clamp(int2(floor(u * rs + j)), int2(0, 0), int2(rs) - 1), 0)).zw; return float2(q.x * q.x / 32, q.y * 255); }\n"   /* length, distance */ \
"float w(float2 a, float2 b, float s, float k) { float2 d = saturate(0.5 + float2(1, -1) * (b.y - a.y)), r = saturate(1 + k * float2(a.x, b.x) - s); return dot(d, r); }\n" \
"float4 ps(float4 pos : SV_Position) : SV_Target {\n" \
"  float4 o = t.Load(int3(pos.xy, 0)); float2 u = pos.xy / os, g = u * tn - 0.5, f = frac(g); int2 i = int2(floor(g));\n" \
"  float2 mv = lerp(lerp(T(i), T(i + int2(1, 0)), f.x), lerp(T(i + int2(0, 1)), T(i + 1), f.x), f.y); float n = length(mv * os);\n"   /* between the tiles smoothly, not by chance as the game: nothing cleans up noise after us */ \
"  [branch] if (n < 1) return o;\n" \
"  int c = clamp(int(ceil(n / 5)), 3, 24); float2 st = mv / (2 * c); float k = 1 / length(st), dn = frac(52.9829189 * frac(dot(pos.xy, float2(0.06711056, 0.00583715)))) - 0.5;\n" \
"  float2 z = ld(u); float4 a = 0;\n" \
"  [loop] for (int s = 0; s < c; s++) {\n" \
"    float2 q = st * (s + dn), u0 = u + q, u1 = u - q, z0 = ld(u0), z1 = ld(u1); float w0 = w(z, z0, s, k), w1 = w(z, z1, s, k);\n" \
"    bool2 r = bool2(z0.y > z1.y, z1.x > z0.x); w0 = all(r) ? w1 : w0; w1 = any(r) ? w1 : w0;\n" \
"    a += float4(lin(t.SampleLevel(l, u0, 0).rgb), 1) * w0 + float4(lin(t.SampleLevel(l, u1, 0).rgb), 1) * w1;\n" \
"  }\n" \
"  a /= 2 * c; return float4(enc(a.rgb + lin(o.rgb) * saturate(1 - a.a)), o.a);\n" \
"}\n"
static struct {
    ID3D11Device *dev; ID3D11PixelShader *ps; ID3D11Buffer *cb; ID3D11SamplerState *lin; int failed, step, run, have, binds, miss; UINT tw, th, h; unsigned int n;
    void *last; int copied;                                 /* the texture of the step before (only compared); copied = with depth of field the game copies the scene before the blur */
    ID3D11ShaderResourceView *vel, *tile;                   /* the game's inputs of this frame's step */
    ID3D11Texture2D *out; ID3D11RenderTargetView *rtv; ID3D11ShaderResourceView *in; ID3D11Resource *inof;
} g_mb;
static void mb_free(void) { REL(g_mb.vel); REL(g_mb.tile); REL(g_mb.out); REL(g_mb.rtv); REL(g_mb.in); g_mb.inof = NULL; g_mb.have = g_mb.run = 0; if (g_mb.step == 4) g_mb.step = 0; }
static int mb_init(ID3D11Device *dev)
{
    static const char src[] = MB_HLSL; D3D11_BUFFER_DESC bd; D3D11_SAMPLER_DESC sd;
    if (g_mb.dev == dev && (g_mb.ps || g_mb.failed)) return !g_mb.failed;
    REL(g_mb.ps); REL(g_mb.cb); REL(g_mb.lin); g_mb.dev = dev; g_mb.failed = 1;
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 48; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    memset(&sd, 0, sizeof sd); sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxAnisotropy = 1; sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    if (sharp_init(dev) && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_mb.cb)) && SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sd, &g_mb.lin)) && (g_mb.ps = dof_compile(dev, src, sizeof src - 1))) g_mb.failed = 0;
    LOG(log_s(g_mb.failed ? "motion blur: stays before the upscaler, the shader could not be made" : "motion blur: shader ready"));
    return !g_mb.failed;
}
/* the texture the last draw read first (only for comparing) */
static void *ps_src(ID3D11DeviceContext *c)
{
    ID3D11ShaderResourceView *v = NULL; ID3D11Resource *r = NULL; void *p;
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 1, &v); if (v) ID3D11ShaderResourceView_GetResource(v, &r);
    p = r; REL(r); REL(v); return p;
}
static int fmt_rgba8(DXGI_FORMAT f) { return f == DXGI_FORMAT_R8G8B8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_TYPELESS; }
/* the inputs of the step that has just been drawn: velocity map of the scene's size and the last tiles? Then keep them */
static int mb_take(ID3D11DeviceContext *c)
{
    ID3D11ShaderResourceView *in[2] = { 0 }; D3D11_TEXTURE2D_DESC d; ID3D11Resource *res = NULL; int ok;
    ID3D11DeviceContext_PSGetShaderResources(c, 1, 2, in);
    ok = view_desc((ID3D11View *)in[0], &d, NULL) && fmt_rgba8(d.Format) && d.Height == g_mb.h && view_desc((ID3D11View *)in[1], &d, &res) && (void *)res == g_mb.last;
    REL(res);
    if (ok) { REL(g_mb.vel); REL(g_mb.tile); g_mb.vel = in[0]; g_mb.tile = in[1]; g_mb.have = 1; g_mb.run = 0; g_mb.miss = 0; }
    else { REL(in[0]); REL(in[1]); }
    return ok;
}
/* a step was hidden and was not the blur (another order in some scene, another build of the game): never hide the wrong one again and again */
static void mb_lost(void)
{
    g_mb.step = g_mb.run = 0;
    if (++g_mb.miss >= 3 && !g_mb.failed) { g_mb.failed = 1; LOG(log_s("motion blur: its step was not found where expected, stays before the upscaler")); }
}
/* called for every change of the target; 1 = the game's blur comes next, bind nothing for it */
static int mb_watch(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt, ID3D11DepthStencilView *ds)
{
    D3D11_TEXTURE2D_DESC d; ID3D11Resource *res = NULL; UINT i; int one, hide = 0;
    if (g_sc_raw || g_up_in || ID3D11DeviceContext_GetType(c) != D3D11_DEVICE_CONTEXT_IMMEDIATE) return 0;
    if (g_mb.step == 4 && mb_take(c)) {
        g_mb.step = 0;
#if DBG
        g_mb_hid++;
#endif
    }
    if (!g_cfg.mblur || g_cfg.mode == MODE_NATIVE) { g_mb.step = 0; return 0; }
    one = n && rt && rt[0] && !ds; for (i = 1; one && i < n; i++) if (rt[i]) one = 0;
    if (!one || !view_desc((ID3D11View *)rt[0], &d, &res)) { if (g_mb.step == 4) mb_lost(); g_mb.step = 0; return 0; }
    if (g_mb.step == 4) { if (d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && d.Height == g_mb.h && ++g_mb.binds <= 3) hide = 1; else mb_lost(); }   /* the game binds a target twice before it draws */
    if (!hide && fmt_rgba8(d.Format) && d.Width <= 64 && d.Height >= 200) { g_mb.step = 1; g_mb.tw = d.Width; g_mb.h = d.Height; g_mb.copied = 0; }
    else if (!hide && g_mb.step) {
        int tiles = fmt_rgba8(d.Format) && d.Width == g_mb.tw && d.Height <= 64;
        if (g_mb.step == 1 && tiles) { g_mb.step = 2; g_mb.th = d.Height; g_mb.last = res; }
        else if (g_mb.step == 2 && tiles && d.Height == g_mb.th) { if ((void *)res != g_mb.last) { g_mb.step = 3; g_mb.last = res; } }
        else if (g_mb.step == 3 && (void *)res == g_mb.last) { }
        else if (g_mb.step == 3 && !g_mb.copied && d.Format == DXGI_FORMAT_R11G11B10_FLOAT && d.Height == g_mb.h) g_mb.copied = 1;
        else if (g_mb.step == 3 && d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && d.Height == g_mb.h && g_mb.run && !g_mb.failed && (!g_mb.copied || ps_src(c) == (void *)res)) {   /* after a copy the blur goes back into the copied scene: undrawn, that scene stays whole */ g_mb.step = 4; g_mb.binds = 1; hide = 1; }
        else g_mb.step = 0;
    }
    REL(res); return hide;
}
/* the picture to show: with this frame's motion blur on it. Called inside the saved-state window; shown = the upscaled, sharpened picture */
static ID3D11Resource *mb_pass(ID3D11Device *dev, ID3D11DeviceContext *c, ID3D11Resource *shown, int hdr)
{
    static ID3D11ShaderResourceView *const none[3]; static ID3D11UnorderedAccessView *const nouav[8]; ID3D11RenderTargetView *nort = NULL;
    D3D11_TEXTURE2D_DESC d, od, vd, td; ID3D11ShaderResourceView *sr[3]; float k[12] = { 0 }; int have = g_mb.have;
    g_mb.run = g_cfg.mblur && g_cfg.mode != MODE_NATIVE && mb_init(dev); g_mb.have = 0;   /* the next frame's step may be hidden */
    if (!have || !g_mb.ps || !g_mb.vel || !g_mb.tile || !tex_desc(shown, &d) || !view_desc((ID3D11View *)g_mb.vel, &vd, NULL) || !view_desc((ID3D11View *)g_mb.tile, &td, NULL)) goto out;
    if (g_mb.out) { ID3D11Texture2D_GetDesc(g_mb.out, &od); if (od.Width != d.Width || od.Height != d.Height || od.Format != d.Format) { REL(g_mb.out); REL(g_mb.rtv); } }
    if (!g_mb.out) {
        od = d; od.MipLevels = od.ArraySize = 1; od.Usage = D3D11_USAGE_DEFAULT; od.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; od.MiscFlags = 0; od.CPUAccessFlags = 0;
        if (FAILED(ID3D11Device_CreateTexture2D(dev, &od, NULL, &g_mb.out)) || FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_mb.out, NULL, &g_mb.rtv))) { mb_free(); g_mb.failed = 1; LOG(log_s("motion blur: texture failed, stays before the upscaler")); return shown; }
    }
    if (g_mb.inof != shown) { REL(g_mb.in); g_mb.inof = NULL; if (FAILED(ID3D11Device_CreateShaderResourceView(dev, shown, NULL, &g_mb.in))) { mb_free(); g_mb.failed = 1; LOG(log_s("motion blur: view failed, stays before the upscaler")); return shown; } g_mb.inof = shown; }
    k[0] = (float)d.Width; k[1] = (float)d.Height; k[2] = (float)vd.Width; k[3] = (float)vd.Height; k[4] = (float)td.Width; k[5] = (float)td.Height; k[6] = g_jt_sx * g_dl.jx; k[7] = g_jt_sy * g_dl.jy; k[8] = hdr ? 1.0f : 0.0f;
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)g_mb.cb, 0, NULL, k, 0, 0);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 8, nouav, NULL);   /* an upscaler may leave its output bound there */
    dof_state(c, 1, &g_mb.rtv, d.Width, d.Height, NULL, g_mb.ps);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g_mb.cb); ID3D11DeviceContext_PSSetSamplers(c, 0, 1, &g_mb.lin);
    sr[0] = g_mb.in; sr[1] = g_mb.vel; sr[2] = g_mb.tile; ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, sr);
    ID3D11DeviceContext_Draw(c, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, none); ID3D11DeviceContext_OMSetRenderTargets(c, 1, &nort, NULL);
    if (!g_mb.n++) LOG(log_s("motion blur: drawn after the upscaler, "); log_u(vd.Width); log_s("x"); log_u(vd.Height); log_s(" -> "); log_u(d.Width); log_s("x"); log_u(d.Height); log_s(", tiles "); log_u(td.Width); log_s("x"); log_u(td.Height));
    shown = (ID3D11Resource *)g_mb.out;
out:
    REL(g_mb.vel); REL(g_mb.tile); return shown;
}
/* BUG-9: find the game's depth fill after the stretch by its state, run dm_fix once it has been drawn */
static void STDMETHODCALLTYPE my_OMSetDS(ID3D11DeviceContext *c, ID3D11DepthStencilState *ds, UINT ref)
{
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
static void STDMETHODCALLTYPE my_OMSetRT(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt, ID3D11DepthStencilView *ds)
{
    static ID3D11RenderTargetView *const none[1]; int hide;
#if DBG
    vt_watch(c, n, rt);
#endif
    dof_watch(c, n, rt); hide = mb_watch(c, n, rt, ds); rt_track(c, rt, n, ds); g_tick_ctx = c; frame_tick(); g_ctxh[ctxh_find(c)].omrt(c, hide ? 1 : n, hide ? none : rt, ds);
}
static void STDMETHODCALLTYPE my_OMSetRTUAV(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt, ID3D11DepthStencilView *ds, UINT us, UINT nu, ID3D11UnorderedAccessView *const *uav, const UINT *ic)
{ if (n != D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL) { mb_watch(c, 0, NULL, NULL); rt_track(c, rt, n, ds); } g_ctxh[ctxh_find(c)].omrtuav(c, n, rt, ds, us, nu, uav, ic); }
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
{ g_ctxh[ctxh_find(c)].draw(c, n, start); if (g_ov.c == c) ov_draw(c, 0, n, start); }
static void STDMETHODCALLTYPE my_DrawIndexed(ID3D11DeviceContext *c, UINT n, UINT start, INT base)
{ g_ctxh[ctxh_find(c)].drawi(c, n, start, base); if (g_ov.c == c) ov_draw(c, 1, n, start); }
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
    void **save[CTXH_N]; DWORD old, tmp; int i, slot, rehook, lost = 0;
    for (slot = 0; slot < g_ctxh_n; slot++) if (g_ctxh[slot].vt == vt) break;
    if (slot >= CTXH_MAX) return;
    rehook = slot < g_ctxh_n;
    if (g_mac && !rehook && !readable((const BYTE *)&vt[10], 61 * sizeof(void *))) return;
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
            if ((int)(now - win_t0[slot]) > 10000) { win_t0[slot] = now; rehooks[slot] = 0; }
            if (++rehooks[slot] > 10) { if (!limited[slot]) { limited[slot] = 1; LOG(log_s("sampler cache: context vtable "); log_x((ULONG_PTR)vt); log_s(" is rewritten all the time: re-hooked once a frame")); } return; }
        }
    }
    if (!g_sc_cs_init) { InitializeCriticalSection(&g_sc_cs); g_sc_cs_init = 1; }
    if (!VirtualProtect(&vt[10], 61 * sizeof(void *), PAGE_READWRITE, &old)) {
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
    VirtualProtect(&vt[10], 61 * sizeof(void *), old, &tmp);
    if (!rehook) LOG(log_s("sampler cache: context vtable "); log_x((ULONG_PTR)vt); log_s(" hooked (#"); log_i(slot + 1); log_s(", 6 SetSamplers stages + OMSetRenderTargets): mip bias applied at bind time"));
}

/* Another plugin (KCDHDR) can give the context object a table of its own whose functions call on through the table we have hooked. Hooking that one too
 * would make an endless loop: ours -> theirs -> ours -> ... So a new table on a context we know is asked first: a call that does nothing goes
 * in; when it comes out in our function, we are behind that table already and go on looking after the old one. */
static void hook_ctx(ID3D11DeviceContext *ctx)
{
    static struct { ID3D11DeviceContext *c; void **vt; } seen[CTXH_MAX]; static int seen_n;   /* the game makes several devices: which table each context had */
    void **vt, **under = NULL; int i, k;
    if (!ctx || !(vt = *(void ***)ctx)) return;
    for (i = 0; i < g_ctxh_n; i++) if (g_ctxh[i].vt == vt) break;
    if (i == g_ctxh_n && i && vt != g_vt_over) {
        for (k = 0; k < seen_n; k++) if (seen[k].c == ctx) under = seen[k].vt;
        if (under && readable((const BYTE *)&under[10], 61 * sizeof(void *))) hook_vt(ctx, under);   /* the sampler entry has to be in place for the question */
        g_reach = ctx; ID3D11DeviceContext_PSSetSamplers(ctx, 0, 0, NULL);
        if (!g_reach) { g_vt_under = under ? under : g_ctxh[g_ctxh_n - 1].vt; g_vt_over = vt; LOG(log_s("sampler cache: the context got another table "); log_x((ULONG_PTR)vt); log_s(" ("); log_mod((ULONG_PTR)vt[33]); log_s(") that leads to our functions: left alone")); }
        g_reach = NULL;
    }
    if (vt == g_vt_over) { hook_vt(ctx, g_vt_under); return; }
    hook_vt(ctx, vt);
    vt = *(void ***)ctx;   /* Mac: a copy may be in place now */
    for (k = 0; k < seen_n; k++) if (seen[k].c == ctx) break;
    if (k == CTXH_MAX) return;
    if (k == seen_n) seen_n++;
    seen[k].c = ctx; seen[k].vt = vt;
}

#include "mac_dcs.h"   /* a function DXMT before 0.81 lacks and the Steam overlay needs */

/* DLSS does not run in this frame: no mip bias, and the last jitter offset must not stay in the picture (the game's own zeroing is patched out) */
static void upscale_off(BYTE *self)
{
    g_sc_bias = 0;
    if (g_dl.jx != 0 || g_dl.jy != 0 || !WH(A_AA_MODE) || *(int *)WH(A_AA_MODE) != 3) { *(float *)(self + R_JITTER_X) = 0; *(float *)(self + R_JITTER_Y) = 0; }   /* 3 = SMAA 2TX, the only mode of the game that jitters */
    g_dl.jx = g_dl.jy = 0;
}
/* ---- status line (1.2.0) ----
 * r_DLSSInfo 1 or ShowInfo = 1: two lines in the corner of the picture. Without it they show for 20 seconds when an upscaling mode is set
 * and nothing can upscale: most players never open the log. Drawn after the 3D picture and before the UI, so frame generation treats it as UI. */
#include "font8x16.h"
#define INFO_COLS 96
#define INFO_ROWS 2
static const char INFO_HLSL[] =
"cbuffer C : register(b0) { uint4 font[95]; uint4 text[12]; float4 org; };\n"   /* org: left, top, size of a pixel */
"float4 vs(uint id : SV_VertexID) : SV_Position { float2 u = float2((id << 1) & 2, id & 2); return float4(u * float2(2, -2) + float2(-1, 1), 0, 1); }\n"
"float4 ps(float4 pos : SV_Position) : SV_Target {\n"
"  uint2 q = uint2((pos.xy - org.xy) / org.z); uint i = (q.y >> 4) * 96 + (q.x >> 3), c = (text[i >> 4][(i >> 2) & 3] >> ((i & 3) * 8)) & 255;\n"
"  if (c < 32 || c > 126) return float4(0, 0, 0, 0.6);\n"
"  uint r = q.y & 15, b = (font[c - 32][r >> 2] >> ((r & 3) * 8)) & 255;\n"
"  return (b >> (7 - (q.x & 7))) & 1 ? float4(1, 1, 1, 1) : float4(0, 0, 0, 0.6);\n"
"}\n";
typedef struct { unsigned int font[95][4]; char text[INFO_ROWS][INFO_COLS]; float org[4]; } InfoConst;
static struct { ID3D11Device *dev; ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11Buffer *cb; ID3D11BlendState *bs; int failed, len[INFO_ROWS], fps, made; UINT n, made0; DWORD t0, notice; } g_in;
static InfoConst g_ic;
static void in_s(int row, const char *s) { while (*s && g_in.len[row] < INFO_COLS) g_ic.text[row][g_in.len[row]++] = *s++; }
static void in_u(int row, unsigned v) { char b[12]; utoa_w(b, v); in_s(row, b); }
static void info_text(void)
{
    BYTE *r = WH(A_RENDERER); unsigned p; char m[2] = { 0, 0 };
    memset(g_ic.text, 0, sizeof g_ic.text); g_in.len[0] = g_in.len[1] = 0;
    in_s(0, PLUGIN_TITLE);
    if (g_no_upscaler || g_dl.disabled) { in_s(0, " is not running, the game keeps its own resolution:"); in_s(1, g_dl.why ? g_dl.why : "see KCDDLSS.log next to the game's exe"); return; }
    in_s(0, ": ");
    if (g_cfg.mode == MODE_NATIVE) in_s(0, "off");
    else {
        in_s(0, g_cfg.mode >= 0 ? MODE_NAMES[g_cfg.mode] : "Auto");
        if (r) { in_s(0, "  "); in_u(0, *(UINT *)(r + R_RENDER_W)); in_s(0, "x"); in_u(0, *(UINT *)(r + R_RENDER_H)); in_s(0, " -> "); in_u(0, *(UINT *)(r + R_NATIVE_W)); in_s(0, "x"); in_u(0, *(UINT *)(r + R_NATIVE_H)); }
        p = preset_value(g_dl.quality); m[0] = p ? (char)('A' + p - 1) : 0;
        in_s(0, g_mac ? "  MetalFX" : g_cfg.ngxdll[0] ? "  OptiScaler" : p ? "  model " : "  default model"); if (!g_mac && !g_cfg.ngxdll[0]) in_s(0, m);
        if (g_dl.hdr) in_s(0, "  HDR");
        if (g_cfg.sharpness > 0) { in_s(0, "  sharpening "); in_u(0, (unsigned)(g_cfg.sharpness * 100 + 0.5f)); in_s(0, "%"); }
    }
    in_u(1, (unsigned)g_in.fps); in_s(1, " fps");
    if (g_cfg.fg) { if (g_in.made > 0) { in_s(1, ", "); in_u(1, (unsigned)(g_in.fps + g_in.made)); in_s(1, " with frame generation"); } else in_s(1, ", no generated frames now"); }
}
static void info_tick(void)   /* once a frame */
{
    DWORD now = GetTickCount(), dt = now - g_in.t0; g_in.n++;
    if (dt < 500) return;
    if (dt < 5000) { g_in.fps = (int)((g_in.n * 1000 + dt / 2) / dt); g_in.made = (int)(((g_fg.made - g_in.made0) * 1000 + dt / 2) / dt); if (g_in.made < 0) g_in.made = 0; }
    g_in.t0 = now; g_in.n = 0; g_in.made0 = g_fg.made;
}
static int info_init(ID3D11Device *dev)
{
    HMODULE dc; PFN_D3DCompile compile; ID3D10Blob *v = NULL, *p = NULL, *err = NULL; D3D11_BUFFER_DESC bd; D3D11_BLEND_DESC b;
    if (g_in.dev == dev) return !g_in.failed;
    REL(g_in.vs); REL(g_in.ps); REL(g_in.cb); REL(g_in.bs); g_in.dev = dev; g_in.failed = 1;
    dc = GetModuleHandleW(L"d3dcompiler_47.dll"); if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    memset(&bd, 0, sizeof bd); bd.ByteWidth = sizeof(InfoConst); bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    memset(&b, 0, sizeof b); b.RenderTarget[0].BlendEnable = TRUE; b.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA; b.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA; b.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO; b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE; b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; b.RenderTarget[0].RenderTargetWriteMask = 7;
    memcpy(g_ic.font, FONT8X16, sizeof g_ic.font);
    if (compile && SUCCEEDED(compile(INFO_HLSL, sizeof INFO_HLSL - 1, "kcd_dlss_info", NULL, NULL, "vs", "vs_5_0", (1 << 15), 0, &v, &err)) && v
        && SUCCEEDED(compile(INFO_HLSL, sizeof INFO_HLSL - 1, "kcd_dlss_info", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &p, &err)) && p
        && SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(v), ID3D10Blob_GetBufferSize(v), NULL, &g_in.vs))
        && SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(p), ID3D10Blob_GetBufferSize(p), NULL, &g_in.ps))
        && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_in.cb)) && SUCCEEDED(ID3D11Device_CreateBlendState(dev, &b, &g_in.bs))) g_in.failed = 0;
    if (g_in.failed) LOG(log_s("info: the status line cannot be drawn"); if (err) { log_s(": "); log_s((const char *)ID3D10Blob_GetBufferPointer(err)); });
    REL(v); REL(p); REL(err);
    return !g_in.failed;
}
static void info_paint(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *to, UINT w, UINT h)   /* the text in g_ic onto a picture of w x h */
{
    ID3D11RenderTargetView *rtv = NULL, *rt[1]; D3D11_VIEWPORT vp; ID3D11Buffer *cb[1]; int z = (int)(h + 540) / 1080, cols = g_in.len[0] > g_in.len[1] ? g_in.len[0] : g_in.len[1];
    if (!info_init(dev) || FAILED(ID3D11Device_CreateRenderTargetView(dev, to, NULL, &rtv))) return;   /* the view is not kept: a held back buffer blocks a resize */
    if (z < 1) z = 1;
    g_ic.org[0] = g_ic.org[1] = (float)(8 * z); g_ic.org[2] = (float)z;
    vp.TopLeftX = vp.TopLeftY = (float)(8 * z); vp.Width = (float)(cols * 8 * z); vp.Height = (float)(INFO_ROWS * 16 * z); vp.MinDepth = 0; vp.MaxDepth = 1;
    if (vp.TopLeftX + vp.Width > (float)w) vp.Width = (float)w - vp.TopLeftX;
    rt[0] = rtv; cb[0] = g_in.cb;
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)g_in.cb, 0, NULL, &g_ic, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, NULL);
    ID3D11DeviceContext_OMSetBlendState(ctx, g_in.bs, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_in.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_in.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, cb);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    rt[0] = NULL; ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    ID3D11RenderTargetView_Release(rtv);
}
static void info_draw(BYTE *self)
{
    ID3D11Resource *bb; ID3D11Device *dev = NULL; ID3D11DeviceContext *ctx = NULL; D3D11_TEXTURE2D_DESC d; CtxState st; DWORD now = GetTickCount(); int df = g_df_state;
    int stuck = g_startup_done && g_cfg.mode != MODE_NATIVE && (g_no_upscaler || g_dl.disabled);
    if (!stuck) g_in.notice = 0; else if (!g_in.notice) g_in.notice = now | 1;
    if (!g_cfg.showinfo && !(stuck && now - g_in.notice < 20000)) return;
    bb = back_buffer(self); if (!bb) return;
    if (tex_desc(bb, &d)) {
        ID3D11Resource_GetDevice(bb, &dev); if (dev) ID3D11Device_GetImmediateContext(dev, &ctx);
        if (ctx) { g_df_state = 0; info_text(); ctx_save(ctx, &st); info_paint(dev, ctx, bb, d.Width, d.Height); ctx_restore(ctx, &st); g_df_state = df; ID3D11DeviceContext_Release(ctx); }
        if (dev) ID3D11Device_Release(dev);
    }
    ID3D11Resource_Release(bb);
}
static void stretch_frame(BYTE *self, BYTE draw);
static void hook_stretch(BYTE *self, BYTE draw)
{
    g_renderer = self;
    stretch_frame(self, draw);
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
static void hook_beginframe(BYTE *self)
{
    int due = 0;
    static ID3D11DeviceContext *ctx_keep; ID3D11ShaderResourceView *dsrv;
    if (self == WH(A_RENDERER)) {
        g_bf_in = 1; g_post_up = 0; g_renderer = self;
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
    if (self == WH(A_RENDERER)) exposure_snap(self, due);
}
static void beginframe_install(BYTE **slot)
{
    BYTE *fn; DWORD old, tmp;
    if (!readable((BYTE *)slot, 8)) return;
    fn = *slot;
    if (fn == (BYTE *)(void *)hook_beginframe) return;
    if (!readable(fn, sizeof BEGINFRAME_SIG) || !same(fn, BEGINFRAME_SIG, sizeof BEGINFRAME_SIG)) { LOG(log_s("frame: RT_BeginFrame not recognised: the per-frame work stays in the OMSetRenderTargets hook")); return; }
    if (!VirtualProtect(slot, 8, PAGE_READWRITE, &old)) { LOG(log_s("frame: cannot write the renderer vtable: the per-frame work stays in the OMSetRenderTargets hook")); return; }
    g_orig_beginframe = (PFN_BeginFrame)(void *)fn;
    *slot = (BYTE *)(void *)hook_beginframe;
    VirtualProtect(slot, 8, old, &tmp);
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
    BYTE *l = WH(A_VELFMT_L), *r = WH(A_VELFMT_R); DWORD old, tmp; int n = 0;
    (void)base;
    if (!addr_all(need, sizeof need)) { LOGC(log_s("velocity: unsupported game version, 8-bit velocity kept (unresolved: "); log_missing(need, sizeof need); log_s(")")); return; }
    if (!readable(l - 20, 23) || !readable(r, 8)) { LOGC(log_s("velocity: patch site unreadable: 8-bit velocity kept")); return; }
    if (l[2] == ETF_R16G16F && r[2] == ETF_R16G16F) { LOG(log_s("velocity: format already patched")); return; }
    if (!same_m(l - 20, ctx_l, ctx_m, 23) || !same(r, ctx_r, 8)) { LOGC(log_s("velocity: creation-site bytes differ: 8-bit velocity kept")); return; }
    if (VirtualProtect(l + 2, 1, PAGE_EXECUTE_READWRITE, &old)) { l[2] = ETF_R16G16F; VirtualProtect(l + 2, 1, old, &tmp); n++; }
    if (VirtualProtect(r + 2, 1, PAGE_EXECUTE_READWRITE, &old)) { r[2] = ETF_R16G16F; VirtualProtect(r + 2, 1, old, &tmp); n++; }
    FlushInstructionCache(GetCurrentProcess(), l, 1); FlushInstructionCache(GetCurrentProcess(), r, 1);
    LOG(log_s("velocity: $VelocityObjects format eTF 0x0b R8G8S -> 0x0e R16G16F at "); log_i(n); log_s(" creation site(s)"));
}

static void dlss_install(BYTE *base)
{
    static const BYTE zero_ctx[16] = { 0x0f,0x85,0x8c,0xcb,0x86,0x00,0xb0,0x01, 0x49,0x83,0xa7,0x20,0x0f,0x00,0x00,0x00 };
    static const BYTE zero_m[16] = { 1,1,0,0,0,0,1,1, 1,1,1,1,1,1,1,1 };   /* jne rel32: the rel32 differs between store builds */
    static const BYTE nop8[8] = { 0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90 };
    static const unsigned char need[] = { A_RENDERER, A_VT_UPSCALE, A_FN_UPSCALE, A_DEPTH_SRV, A_JITTER_ZERO, A_POST_VIEW, A_POST_PROJ };   /* the per-frame DLSS path */
    BYTE *z = WH(A_JITTER_ZERO), **slot = (BYTE **)WH(A_VT_UPSCALE), *fn = WH(A_FN_UPSCALE); DWORD old, tmp;
    g_wh_base = base;
    if (g_cfg.velpatch) velocity_fmt_patch(base); else LOG(log_s("velocity: format patch disabled by KCDDLSS.ini (8-bit velocity kept)"));
    if (g_cfg.objectmv && !WH(A_VELOCITY_TEX)) LOG(log_s("velocity: unsupported game version, object motion vectors off (unresolved: VELOCITY_TEX)"));
    if (!addr_all(need, sizeof need)) { LOGC(log_s("dlss: unsupported game version, upscale hook not installed (unresolved: "); log_missing(need, sizeof need); log_s(")")); return; }
    if (!readable(z - 8, 16) || !readable((BYTE *)slot, 8)) { LOGC(log_s("dlss: patch sites unreadable: upscale hook not installed")); return; }
    if (!g_cfg.jitter) LOG(log_s("dlss: jitter patch disabled by KCDDLSS.ini (game keeps zero jitter)"));
    else if (same(z, nop8, 8)) LOG(log_s("dlss: jitter zeroing already patched"));
    else if (!same_m(z - 8, zero_ctx, zero_m, 16)) { LOGC(log_s("dlss: jitter generator bytes differ: unsupported game version, upscale hook not installed")); return; }
    else if (!VirtualProtect(z, 8, PAGE_EXECUTE_READWRITE, &old)) { LOGC(log_s("dlss: cannot write the jitter generator: upscale hook not installed")); return; }
    else { memcpy(z, nop8, 8); VirtualProtect(z, 8, old, &tmp); FlushInstructionCache(GetCurrentProcess(), z, 8); LOG(log_s("dlss: jitter zeroing NOPed at WHGame.dll+"); log_x((ULONG_PTR)(z - base))); }
    if (*slot != fn) { LOG(log_s("dlss: vtable entry +0xab8 is "); log_x((ULONG_PTR)*slot); log_s(", expected WHGame.dll+"); log_x((ULONG_PTR)(fn - base)); log_s(": upscale hook not installed")); return; }
    if (!VirtualProtect(slot, 8, PAGE_READWRITE, &old)) { LOGC(log_s("dlss: cannot write the renderer vtable: upscale hook not installed")); return; }
    g_orig_stretch = (PFN_Stretch)(void *)*slot;
    *slot = (BYTE *)(void *)hook_stretch;
    VirtualProtect(slot, 8, old, &tmp);
    LOG(log_s("dlss: upscale hook installed (renderer vtable +0xab8), waiting for the first upscaled frame"));
    beginframe_install(slot - BF_SLOT_BACK);
}

/* --- Disable Forced Conversation Sharpening (Nexus mod 2238 by its author, folded in on the user's request) ---
 * When a dialogue starts the game reads its sharpening cvar (vtable slot 4, GetFVal), keeps the old value and
 * forces 0.7 on it (slot 8, Set(float)); the dialogue end restores the kept value. The mod NOPs the Set call
 * (3 bytes) so the player's sharpening stays. Same byte pattern as the mod's SUWSF.ini, matched once. */
static const BYTE SHARP_SIG[] = {
    0x48,0x8B,0x8D,0x60,0x01,0x00,0x00, 0xF3,0x0F,0x10,0x0D,0,0,0,0, 0xF3,0x0F,0x11,0x85,0x68,0x01,0x00,0x00,
    0x48,0x8B,0x01, 0xFF,0x50,0x40, 0x48,0x8B,0x8D,0x70,0x01,0x00,0x00, 0xBA,0x01,0x00,0x00,0x00, 0x48,0x8B,0x01, 0xFF,0x50,0x38 };
static const BYTE SHARP_MASK[] = {
    1,1,1,1,1,1,1, 1,1,1,1,0,0,0,0, 1,1,1,1,1,1,1,1, 1,1,1, 1,1,1, 1,1,1,1,1,1,1, 1,1,1,1,1, 1,1,1, 1,1,1 };
#define SHARP_LEN ((SIZE_T)sizeof SHARP_SIG)
#define SHARP_OFF 26
static BYTE *g_sharp_base;
static void sharpen_patch(BYTE *base)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base; IMAGE_NT_HEADERS64 *nt; IMAGE_SECTION_HEADER *sec;
    BYTE *hit = NULL, *at; DWORD i, old, tmp; int hits = 0; static const BYTE nop3[3] = { 0x90, 0x90, 0x90 };
    if (!base || base == g_sharp_base) return;
    nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    sec = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        BYTE *s = base + sec->VirtualAddress, *p, *end; SIZE_T n = sec->Misc.VirtualSize;
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        if (n < SHARP_LEN || !readable(s, n)) continue;
        end = s + n - SHARP_LEN;
        for (p = s; p <= end; p++) {
            SIZE_T k;
            if (p[0] != SHARP_SIG[0] || p[1] != SHARP_SIG[1] || p[2] != SHARP_SIG[2] || p[3] != SHARP_SIG[3]) continue;
            for (k = 4; k < SHARP_LEN; k++) if (SHARP_MASK[k] && p[k] != SHARP_SIG[k]) break;
            if (k == SHARP_LEN) { if (!hits) hit = p; hits++; }
        }
    }
    if (hits != 1) { LOG(log_s("sharpen: code found "); log_u((DWORD)hits); log_s(" times (need exactly 1): unsupported game version, conversation sharpening unchanged")); return; }
    at = hit + SHARP_OFF;
    if (same(at, nop3, 3)) { LOG(log_s("sharpen: already patched at "); log_x((ULONG_PTR)at)); g_sharp_base = base; return; }
    if (!VirtualProtect(at, 3, PAGE_EXECUTE_READWRITE, &old)) { LOGC(log_s("sharpen: cannot write to WHGame.dll's code: conversation sharpening unchanged")); return; }
    memcpy(at, nop3, 3);
    VirtualProtect(at, 3, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), at, 3);
    g_sharp_base = base;
    LOG(log_s("sharpen: forced conversation sharpening (Set 0.7) disabled: 3 bytes NOPed at "); log_x((ULONG_PTR)at));
}

/* --- 0.8.0: pak-free menu rows (FINDINGS_KCD_UI_XMLLOAD.md) ---
 * Every UIAction flowgraph XML is parsed through ISystem::LoadXmlFromFile (CSystem vtable slot 112; the Advanced Graphics page
 * is loaded once, in CFlashUI::PostInit). The plugin takes that slot: for MM_AdvancedGraphics.xml it reads the game's own copy
 * through gEnv->pCryPak (so another mod's version of the page gets the rows too), inserts the "DLSS / Upscaling" and "DLSS Model"
 * rows as text (menu_rows.h, generated from tools/menu-mod/MM_AdvancedGraphics.xml) and parses the result with LoadXmlFromBuffer
 * (slot 111). The "Unsupported" choices are added only when no upscaler exists (g_no_upscaler). Anything unexpected -> the
 * original call, the page is the stock one and the mode comes from KCDDLSS.ini. Replaces the Mods\KCDDLSS pak of BETA 1/2. */
#include "menu_rows.h"
/* A_CSYS_VT: CSystem vtable (ISystem at offset 0, 213 slots) */
/* A_FN_LOADXML_FILE: slot 112: XmlNodeRef *LoadXmlFromFile(this, XmlNodeRef *sret, const char *file, bool bReuseStrings) */
/* A_FN_LOADXML_BUF: slot 111: XmlNodeRef *LoadXmlFromBuffer(this, XmlNodeRef *sret, const char *buf, size_t size, bool bReuseStrings) */
/* A_PCRYPAK: ICryPak *gEnv->pCryPak */
#define PAK_SLOT_FOPEN    37   /* FILE *FOpen(name, "rb", flags) */
#define PAK_SLOT_FREAD    40   /* size_t FRead(buf, size, FILE *) -> bytes read; slots as used by the game's read-whole-file helper WHGame+0x237bb0 */
#define PAK_SLOT_FGETSIZE 47
#define PAK_SLOT_FCLOSE   56
#define MENU_XML_NAME "MM_AdvancedGraphics.xml"
typedef void *(*PFN_LoadXmlFile)(void *sys, void **sret, const char *file, BYTE reuse);
typedef void *(*PFN_LoadXmlBuf)(void *sys, void **sret, const char *buf, SIZE_T size, BYTE reuse);
typedef void *(*PFN_PakOpen)(void *pak, const char *name, const char *mode, unsigned flags);
typedef SIZE_T (*PFN_PakRead)(void *pak, void *buf, SIZE_T size, void *f);
typedef SIZE_T (*PFN_PakSize)(void *pak, void *f);
typedef int (*PFN_PakClose)(void *pak, void *f);
static PFN_LoadXmlFile g_orig_loadxml; static PFN_LoadXmlBuf g_loadxml_buf; static int g_menu_xml_calls;
static int ci_eq_n(const char *a, const char *b) { for (;; a++, b++) { char x = *a, y = *b; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y) return 0; if (!x) return 1; } }
static const char *mem_find(const char *hay, SIZE_T n, const char *needle, SIZE_T from)
{
    SIZE_T k = 0, i; while (needle[k]) k++;
    if (k == 0 || n < k) return NULL;
    for (i = from; i + k <= n; i++) if (hay[i] == needle[0] && same((const BYTE *)hay + i, (const BYTE *)needle, k)) return hay + i;
    return NULL;
}
typedef struct { char *p; SIZE_T n, cap; } SB;
static void sb_mem(SB *b, const char *s, SIZE_T n) { if (b->n + n > b->cap) n = b->cap - b->n; memcpy(b->p + b->n, s, n); b->n += n; }
static void sb_s(SB *b, const char *s) { SIZE_T n = 0; while (s[n]) n++; sb_mem(b, s, n); }
static void sb_u(SB *b, unsigned v) { char t[12]; int i = 11; t[i] = 0; do { t[--i] = (char)('0' + v % 10); v /= 10; } while (v); sb_s(b, t + i); }
static void menu_fail(const char *why) { LOG(log_s("menu: " MENU_XML_NAME ": "); log_s(why); log_s(": the game's own page is loaded (no DLSS rows; set the mode in KCDDLSS.ini)")); }
/* returns the parsed node (through *sret) or NULL = let the original call load the stock page */
static void *menu_xml_load(void *sys, void **sret, const char *file, BYTE reuse)
{
    void *pak, *f, *res; char *src, *line; const char *nodes_end, *edges_end, *e, *e_start, *e_end; SIZE_T size, n, i; int unsupp = g_no_upscaler, model = !unsupp && g_nv_seen && !g_cfg.ngxdll[0] && !g_mac /* FSR, XeSS and MetalFX have no DLSS models */, fg = !g_no_upscaler && fg_available(), fg34 = fg && fg_multi(), k, prev;
    SB out = { 0, 0, 0 };
    if (!WH(A_PCRYPAK) || !readable(WH(A_PCRYPAK), 8)) { menu_fail("pCryPak slot unreadable"); return NULL; }
    pak = *(void **)WH(A_PCRYPAK);
    if (!pak || !readable((const BYTE *)pak, 8) || !readable(*(BYTE **)pak, (PAK_SLOT_FCLOSE + 1) * 8)) { menu_fail("pCryPak not ready"); return NULL; }
    f = ((PFN_PakOpen)VT(pak, PAK_SLOT_FOPEN))(pak, file, "rb", 0);
    if (!f) { menu_fail("pCryPak cannot open the file"); return NULL; }
    size = ((PFN_PakSize)VT(pak, PAK_SLOT_FGETSIZE))(pak, f);
    if (size < 1000 || size > (4u << 20)) { ((PFN_PakClose)VT(pak, PAK_SLOT_FCLOSE))(pak, f); menu_fail("unexpected file size"); return NULL; }
    src = VirtualAlloc(NULL, size + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!src) { ((PFN_PakClose)VT(pak, PAK_SLOT_FCLOSE))(pak, f); menu_fail("out of memory"); return NULL; }
    n = ((PFN_PakRead)VT(pak, PAK_SLOT_FREAD))(pak, src, size, f);
    ((PFN_PakClose)VT(pak, PAK_SLOT_FCLOSE))(pak, f);
    if (n != size) { VirtualFree(src, 0, MEM_RELEASE); menu_fail("short read"); return NULL; }
    src[size] = 0;
    if (size > 4 && (src[0] != '<' || mem_find(src, size, "<Graph", 0) == NULL)) { VirtualFree(src, 0, MEM_RELEASE); menu_fail("not a text XML (binary XML or another layout)"); return NULL; }
    if (mem_find(src, size, "SW_DLSS", 0)) { VirtualFree(src, 0, MEM_RELEASE); menu_fail("already has the DLSS rows (the BETA 1/2 Mods\\KCDDLSS pak is still installed: delete it)"); return NULL; }
    nodes_end = mem_find(src, size, "</Nodes>", 0); edges_end = mem_find(src, size, "</Edges>", 0);
    e = mem_find(src, size, "nodeIn=\"557\" nodeOut=\"824\"", 0);
    if (!nodes_end || !edges_end || !e || !(nodes_end < e && e < edges_end)) { VirtualFree(src, 0, MEM_RELEASE); menu_fail("anchors not found (changed page layout: another mod or game version)"); return NULL; }
    e_start = e; while (e_start > src && e_start[-1] != '\n') e_start--;              /* whole <Edge .../> line incl. indentation */
    e_end = mem_find(src, size, "/>", (SIZE_T)(e - src)); if (!e_end) { VirtualFree(src, 0, MEM_RELEASE); menu_fail("edge end not found"); return NULL; }
    e_end += 2; if (e_end[0] == '\r') e_end++; if (e_end[0] == '\n') e_end++;
    while (nodes_end > src && (nodes_end[-1] == ' ' || nodes_end[-1] == '\t')) nodes_end--;   /* keep the closing tag's indentation after our nodes */
    while (edges_end > src && (edges_end[-1] == ' ' || edges_end[-1] == '\t')) edges_end--;
    out.cap = size + 32768;   /* our rows are about 15 KB */ out.p = VirtualAlloc(NULL, out.cap + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!out.p) { VirtualFree(src, 0, MEM_RELEASE); menu_fail("out of memory"); return NULL; }
    sb_mem(&out, src, (SIZE_T)(nodes_end - src));
    g_row_unsupp = unsupp;
    sb_s(&out, MENU_NODES_A); if (unsupp) sb_s(&out, MENU_NODE_UNSUPP_MODE); if (model) sb_s(&out, MENU_NODES_MODEL); if (!unsupp) sb_s(&out, MENU_NODES_SHARP); if (fg) sb_s(&out, MENU_NODES_FG); if (fg34) sb_s(&out, MENU_NODES_FG34);
    sb_mem(&out, nodes_end, (SIZE_T)(e_start - nodes_end));
    for (k = 1, prev = MENU_CHAIN_IDS[0]; k < (int)(sizeof MENU_CHAIN_IDS / sizeof MENU_CHAIN_IDS[0]); k++) {
        int id = MENU_CHAIN_IDS[k];
        if (!unsupp && id == MENU_UNSUPP_MODE) continue;
        if (!model && id >= MENU_MODEL_FIRST && id <= MENU_MODEL_LAST) continue;
        if (unsupp && id >= MENU_SHARP_FIRST && id <= MENU_SHARP_LAST) continue;
        if (!fg && id >= MENU_FG_FIRST && id <= MENU_FG_LAST) continue;
        if (!fg34 && id >= MENU_FG_3X && id <= MENU_FG_LAST) continue;
        sb_s(&out, "    <Edge nodeIn=\""); sb_u(&out, (unsigned)id); sb_s(&out, "\" nodeOut=\""); sb_u(&out, (unsigned)prev); sb_s(&out, "\" portIn=\"Call\" portOut=\"OnCall\" enabled=\"1\" />\r\n");
        prev = id;
    }
    sb_mem(&out, e_end, (SIZE_T)(edges_end - e_end));
    sb_s(&out, MENU_EDGES_IO); if (model) sb_s(&out, MENU_EDGES_MODEL); if (!unsupp) sb_s(&out, MENU_EDGES_SHARP); if (fg) sb_s(&out, MENU_EDGES_FG);
    sb_mem(&out, edges_end, size - (SIZE_T)(edges_end - src));
    out.p[out.n] = 0; i = out.n;
    VirtualFree(src, 0, MEM_RELEASE);
#ifdef KCDDLSS_DEBUG
    {   /* debug build: the patched page next to the log, for offline validation (tools/menu-mod/verify_menu_mod.py) */
        WCHAR path[MAX_PATH + 40]; HANDLE h; DWORD w; path[0] = 0; wcat(path, MAX_PATH + 40, g_dir); wcat(path, MAX_PATH + 40, L"\\KCDDLSS-menu.xml");
        h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) { WriteFile(h, out.p, (DWORD)out.n, &w, NULL); CloseHandle(h); }
    }
#endif
    line = out.p;
    res = g_loadxml_buf(sys, sret, line, i, reuse);   /* the buffer stays allocated: the parser may keep string references (bReuseStrings) */
    LOG(log_s("menu: " MENU_XML_NAME " patched in memory: "); log_u((DWORD)size); log_s(" -> "); log_u((DWORD)i); log_s(unsupp ? " bytes, " : " bytes, Sharpening + "); log_s(fg ? fg34 ? "DLSS / Upscaling + DLSS Model + Frame Generation (to 4x) rows" : "DLSS / Upscaling + DLSS Model + Frame Generation rows" : "DLSS / Upscaling + DLSS Model rows");
        log_s(unsupp ? " with the Unsupported choices (no upscaler on this system)" : ""); log_s(res && *sret ? "; parsed OK (no Mods\\KCDDLSS pak needed)" : "; PARSE FAILED: the game's own page is loaded instead"));
    if (!res || !*sret) return NULL;
    return res;
}
static void *my_LoadXmlFile(void *sys, void **sret, const char *file, BYTE reuse)
{
    const char *bn, *q; void *res;
    if (file && g_wh_base) {
        for (bn = q = file; *q; q++) if (*q == '/' || *q == '\\') bn = q + 1;
        if (ci_eq_n(bn, MENU_XML_NAME)) {
            if (g_menu_xml_calls++ < 3) LOG(log_s("menu: LoadXmlFromFile(\""); log_s(file); log_s("\") call "); log_i(g_menu_xml_calls); log_s(": patching"));
            res = menu_xml_load(sys, sret, file, reuse);
            if (res) return res;
        }
    }
    return g_orig_loadxml(sys, sret, file, reuse);
}
static void menu_xml_install(BYTE *base)
{
    static const unsigned char need[] = { A_CSYS_VT, A_FN_LOADXML_FILE, A_FN_LOADXML_BUF, A_PCRYPAK, A_CONSOLE };   /* without the console the rows would be empty */
    BYTE **slot, **slot_buf; DWORD old, tmp;
    if (!g_cfg.menurows) { LOG(log_s("menu: rows disabled by KCDDLSS.ini (MenuRows 0): the page is the game's own")); return; }
    if (!addr_all(need, sizeof need)) { LOGC(log_s("menu: unsupported game version, no DLSS rows in the options menu (unresolved: "); log_missing(need, sizeof need); log_s(")")); return; }
    slot = (BYTE **)(WH(A_CSYS_VT) + 112 * 8); slot_buf = (BYTE **)(WH(A_CSYS_VT) + 111 * 8);
    if (!readable((BYTE *)slot_buf, 16)) { LOGC(log_s("menu: CSystem vtable unreadable: no DLSS rows in the options menu")); return; }
    if (*slot == (BYTE *)my_LoadXmlFile) return;
    if (*slot != WH(A_FN_LOADXML_FILE) || *slot_buf != WH(A_FN_LOADXML_BUF)) {
        LOGC(log_s("menu: ISystem::LoadXmlFromFile slot is "); log_x((ULONG_PTR)*slot); log_s(", expected WHGame.dll+"); log_x((ULONG_PTR)(WH(A_FN_LOADXML_FILE) - base)); log_s(": unsupported game version, no DLSS rows in the options menu")); return;
    }
    if (!VirtualProtect(slot, 8, PAGE_READWRITE, &old)) { LOGC(log_s("menu: cannot write the CSystem vtable: no DLSS rows in the options menu")); return; }
    g_orig_loadxml = (PFN_LoadXmlFile)(void *)*slot; g_loadxml_buf = (PFN_LoadXmlBuf)(void *)*slot_buf;
    *slot = (BYTE *)my_LoadXmlFile;
    VirtualProtect(slot, 8, old, &tmp);
    LOG(log_s("menu: ISystem::LoadXmlFromFile hooked (CSystem vtable slot 112): the DLSS rows are added to " MENU_XML_NAME " in memory when the UI loads"));
}

/* --- 0.8.2 (Nexus, DarkwinDuck): the saved resolution ---
 * The game's settings object saves r_Width/r_Height into the profile (attributes.xml res_x/res_y), and those hold OUR render size while
 * DLSS upscales. At the next start its Load snaps that size to the nearest display mode (960x540 -> 800x600), sets r_Width to it and
 * the Resolution row shows it, until the startup settings repair it seconds later. Two vtable slots of that object are hooked:
 * Save writes the output size over the render size after the game's own Save, Load repairs a profile an older version saved
 * (fullscreen: the output is the desktop size). The game's setters are used, no file is touched. RE: scratch res/ notes, CHANGES.md 119. */
/* A_SET_VT_LOAD: settings object vtable: Load(this+0x10, IPlayerProfile *) */
/* A_SET_VT_SAVE: Save(this+0x10, IPlayerProfile *) */
/* A_FN_ATTR_SETI: bool SetAttributeInt(IPlayerProfile *, const char *name, const int *value) */
/* A_FN_ATTR_GETI: bool GetAttributeInt(IPlayerProfile *, const char *name, int *value): value untouched when missing */
typedef void *(*PFN_SetIO)(void *self, void *profile, void *r8, void *r9);
typedef char (*PFN_AttrI)(void *profile, const char *name, int *value);
static PFN_SetIO g_orig_setload, g_orig_setsave;
static void *my_SetSave(void *self, void *profile, void *r8, void *r9)
{
    void *ret = g_orig_setsave(self, profile, r8, r9); static int logged;
    res_probe("profile save", 1);
    if (profile && g_wh_base && g_startup_done && g_mode_ups && g_mode_rw && g_mode_rh) {
        void *cw = cvar_find("r_Width"), *ch = cvar_find("r_Height"); int ow, oh, zero = 0;
        if (g_true_nw >= 640 && g_true_nh >= 480) { ow = (int)g_true_nw; oh = (int)g_true_nh; } else { ow = (int)g_mode_nw; oh = (int)g_mode_nh; }
        if (cw && ch && (UINT)cvar_int(cw) == g_mode_rw && (UINT)cvar_int(ch) == g_mode_rh && ow >= 640 && oh >= 480 && ((UINT)ow != g_mode_rw || (UINT)oh != g_mode_rh)) {
            PFN_AttrI seti = (PFN_AttrI)(void *)WH(A_FN_ATTR_SETI);
            seti(profile, "res_x", &ow); seti(profile, "res_y", &oh); seti(profile, "nat_res_x", &zero); seti(profile, "nat_res_y", &zero);
            if (logged < 4) { logged++; LOG(log_s("profile: the game saved our render size "); log_u(g_mode_rw); log_s("x"); log_u(g_mode_rh); log_s(" as its resolution: replaced with the output size "); log_i(ow); log_s("x"); log_i(oh)); }
        }
    }
    /* the pinned 0 must not end up in the profile: without the mod the game would have no anti-aliasing at all */
    if (profile && g_wh_base && g_cfg.prereq && g_aa_vt && g_aa_vt != (void **)1 && !g_aa_free && g_aa_want > 0) ((PFN_AttrI)(void *)WH(A_FN_ATTR_SETI))(profile, "r_AntialiasingMode", &g_aa_want);
    return ret;
}
static void *my_SetLoad(void *self, void *profile, void *r8, void *r9)
{
    static int logged;
    if (profile && g_wh_base && g_cfg.prereq && !g_no_upscaler && ((g_cfg.mode >= -1 && g_cfg.mode <= 4) || g_cfg.mode == MODE_DLAA)) {
        PFN_AttrI geti = (PFN_AttrI)(void *)WH(A_FN_ATTR_GETI), seti = (PFN_AttrI)(void *)WH(A_FN_ATTR_SETI);
        int w = 0, h = 0, fs = -1, zero = 0, dw = 0, dh = 0;
        geti(profile, "res_x", &w); geti(profile, "res_y", &h); geti(profile, "res_fs", &fs);
        if (logged < 4) { LOG(log_s("profile: load: saved resolution "); log_i(w); log_s("x"); log_i(h); log_s(", fullscreen "); log_i(fs)); }
        /* fullscreen (res_fs 1) with r_FullscreenNativeRes (our prerequisite) and borderless (res_fs 2): the output is always the desktop mode, so a smaller saved size is an old render size */
        if ((fs == 1 || fs == 2) && w > 0 && h > 0 && desk_size(&dw, &dh, 1) && (w < dw || h < dh)) {
            g_own_w = w; g_own_h = h; g_own_sure = 0;   /* in case DLSS turns out not to run */
            seti(profile, "res_x", &dw); seti(profile, "res_y", &dh); seti(profile, "nat_res_x", &zero); seti(profile, "nat_res_y", &zero);
            if (logged < 4) LOG(log_s("profile: load: that is a render size an older version left: using the desktop size "); log_i(dw); log_s("x"); log_i(dh));
        }
        if (logged < 4) logged++;
    }
    res_probe("profile load: before", 1);
    { void *ret = g_orig_setload(self, profile, r8, r9); res_probe("profile load: after", 1); return ret; }
}
static void profile_res_install(BYTE *base)
{
    static const unsigned char need[] = { A_SET_VT_LOAD, A_SET_VT_SAVE, A_FN_SET_LOAD, A_FN_SET_SAVE, A_FN_ATTR_SETI, A_FN_ATTR_GETI };
    BYTE **sl = (BYTE **)WH(A_SET_VT_LOAD), **ss = (BYTE **)WH(A_SET_VT_SAVE); DWORD old, tmp;
    (void)base;
    if (!g_cfg.saveres) { LOG(log_s("profile: SaveOutputRes 0 in KCDDLSS.ini: the game saves the render size as its resolution")); return; }
    if (!addr_all(need, sizeof need)) { LOG(log_s("profile: unsupported game version, the saved resolution is left to the game (unresolved: "); log_missing(need, sizeof need); log_s(")")); return; }
    if (ss != sl + 1) { LOG(log_s("profile: settings Load/Save slots not adjacent: unsupported game version, the saved resolution is left to the game")); return; }
    if (!readable((BYTE *)sl, 16)) { LOG(log_s("profile: settings vtable unreadable: the saved resolution is left to the game")); return; }
    if (*sl == (BYTE *)my_SetLoad) return;
    if (*sl != WH(A_FN_SET_LOAD) || *ss != WH(A_FN_SET_SAVE)) { LOG(log_s("profile: settings Load/Save slots are "); log_x((ULONG_PTR)*sl); log_s(" / "); log_x((ULONG_PTR)*ss); log_s(": unsupported game version, the saved resolution is left to the game")); return; }
    if (!VirtualProtect(sl, 16, PAGE_READWRITE, &old)) { LOG(log_s("profile: cannot write the settings vtable: the saved resolution is left to the game")); return; }
    g_orig_setload = (PFN_SetIO)(void *)*sl; g_orig_setsave = (PFN_SetIO)(void *)*ss;
    *sl = (BYTE *)my_SetLoad; *ss = (BYTE *)my_SetSave;
    VirtualProtect(sl, 16, old, &tmp);
    LOG(log_s("profile: settings Load/Save hooked: the game's saved resolution stays the output size, not the DLSS render size"));
}

#include "nvapi_fix.h"
static NvApi g_nv; static HMODULE (WINAPI *g_real_gmh)(LPCSTR);
static HMODULE WINAPI my_GetModuleHandleA(LPCSTR name)
{
    static int told; HMODULE h = g_real_gmh(name);
    if (h || !name || name != g_nv.name || !*g_nv.module) return h;
    if (!told) { told = 1; LOG(log_s("nvapi: started under another file name (OptiScaler): the game gets the running library instead of loading it again at every call")); }
    return (HMODULE)*g_nv.module;
}
static void nvapi_install(BYTE *base)
{
    DWORD old, tmp;
    if (!nv_find(base, &g_nv) || !streq(g_nv.name, "nvapi64.dll")) { LOG(log_s("nvapi: not found in this version of the game: nothing changed")); return; }
    if (!VirtualProtect(g_nv.slot, 8, PAGE_READWRITE, &old)) return;
    g_real_gmh = (HMODULE (WINAPI *)(LPCSTR))*g_nv.slot; *g_nv.slot = (void *)my_GetModuleHandleA;
    VirtualProtect(g_nv.slot, 8, old, &tmp);
}

static void hook_whgame(BYTE *base)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base; IMAGE_NT_HEADERS64 *nt; IMAGE_DATA_DIRECTORY *dir; IMAGE_IMPORT_DESCRIPTOR *imp;
    FARPROC real_gpa; int done = 0;
    if (!base || base == g_hooked_base) return;
    LOG(log_s("WHGame.dll at "); log_x((ULONG_PTR)base));
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) { LOGC(log_s("not a PE image: nothing changed")); return; }
    nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) { LOGC(log_s("not a 64-bit PE image: nothing changed")); return; }
    if (nt->OptionalHeader.SizeOfImage < 0x3800000) { LOGC(log_s("WHGame.dll image too small for this build's offsets: nothing changed")); return; }
    addr_init(base);
    grass_patch(base);
    sharpen_patch(base);
    nvapi_install(base);
    dlss_install(base);
    if (!g_orig_stretch) { g_no_upscaler = 1; g_dl.why = "this version of the game is not supported"; }   /* no place to upscale: the game must keep its full size and its anti-aliasing */
    menu_xml_install(base);
    profile_res_install(base);
    dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir->VirtualAddress) { LOGC(log_s("no import table: DLSS hook not installed")); return; }
    real_gpa = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetProcAddress");
    for (imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir->VirtualAddress); imp->Name; imp++) {
        const char *dll = (const char *)(base + imp->Name); IMAGE_THUNK_DATA64 *orig, *iat;
        if (!ci_eq(dll, "kernel32.dll")) continue;
        orig = (IMAGE_THUNK_DATA64 *)(base + imp->OriginalFirstThunk); iat = (IMAGE_THUNK_DATA64 *)(base + imp->FirstThunk);
        for (; orig->u1.AddressOfData; orig++, iat++) {
            IMAGE_IMPORT_BY_NAME *ibn; DWORD old, tmp;
            if (orig->u1.Ordinal & IMAGE_ORDINAL_FLAG64) continue;
            ibn = (IMAGE_IMPORT_BY_NAME *)(base + orig->u1.AddressOfData);
            if (!streq((const char *)ibn->Name, "GetProcAddress")) continue;
            if ((FARPROC)(void *)iat->u1.Function != real_gpa && (!mod_of((void *)iat->u1.Function) || GetProcAddress(mod_of((void *)iat->u1.Function), "KCDDLSS_OwnsSwapChain"))) {   /* a second copy of this plugin */
                LOG(log_s("WHGame.dll's GetProcAddress import already points elsewhere ("); log_x((ULONG_PTR)iat->u1.Function); log_s("): nothing changed")); return;
            }
            if (!VirtualProtect(&iat->u1.Function, sizeof(ULONGLONG), PAGE_READWRITE, &old)) { LOGC(log_s("cannot write the import table: nothing changed")); return; }
            if ((FARPROC)(void *)iat->u1.Function != real_gpa) LOG(log_s("WHGame.dll's GetProcAddress import is in use by "); log_mod((ULONG_PTR)iat->u1.Function); log_s(": we go in front of it"));
            g_real_gpa = (FARPROC (WINAPI *)(HMODULE, LPCSTR))(void *)iat->u1.Function;
            iat->u1.Function = (ULONGLONG)(ULONG_PTR)(void *)my_GetProcAddress;
            VirtualProtect(&iat->u1.Function, sizeof(ULONGLONG), old, &tmp);
            done = 1; g_hooked_base = base;
            LOG(log_s("GetProcAddress import hooked at WHGame.dll+"); log_x((ULONG_PTR)((BYTE *)&iat->u1.Function - base)); log_s(": waiting for D3D11CreateDevice"));
            break;
        }
        if (done) break;
    }
    if (!done) LOGC(log_s("GetProcAddress import not found in WHGame.dll: nothing changed"));
}

/* ---- wait for WHGame.dll when the plugin is loaded before it ---- */
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } USTR;
typedef struct { ULONG Flags; const USTR *FullDllName; const USTR *BaseDllName; PVOID DllBase; ULONG SizeOfImage; } DLL_NOTE;
typedef VOID (CALLBACK *DLL_NOTE_FN)(ULONG reason, const DLL_NOTE *data, PVOID ctx);
typedef LONG (NTAPI *REGISTER_FN)(ULONG flags, DLL_NOTE_FN fn, PVOID ctx, PVOID *cookie);

static int is_whgame(const USTR *n)
{
    static const WCHAR want[] = L"whgame.dll"; USHORT i, len;
    if (!n || !n->Buffer) return 0;
    len = n->Length / sizeof(WCHAR);
    if (len != 10) return 0;
    for (i = 0; i < len; i++) { WCHAR c = n->Buffer[i]; if (c >= L'A' && c <= L'Z') c = (WCHAR)(c + 32); if (c != want[i]) return 0; }
    return 1;
}
static VOID CALLBACK on_dll(ULONG reason, const DLL_NOTE *d, PVOID ctx)
{
    (void)ctx;
    if (!d || !is_whgame(d->BaseDllName)) return;
    if (reason == 1) hook_whgame((BYTE *)d->DllBase);
    else if (reason == 2) { if ((BYTE *)d->DllBase == g_hooked_base) g_hooked_base = NULL; if ((BYTE *)d->DllBase == g_grass_base) g_grass_base = NULL; }
}

/* 0.7.5 crash line: a first-chance hardware fault (access violation and friends) is logged once with the faulting module and the
 * return addresses on the stack that fall inside a module, so a "the game just closes" report names the place (BUG-2: ReShade). */
static const WCHAR *mod_name(ULONG_PTR addr, ULONG_PTR *base, WCHAR *buf, int n)
{
    HMODULE m = NULL; int i, k;
    *base = 0; buf[0] = 0;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)addr, &m) || !m) return NULL;
    *base = (ULONG_PTR)m;
    k = (int)GetModuleFileNameW(m, buf, (DWORD)n); if (k <= 0 || k >= n) return NULL;
    for (i = k - 1; i > 0 && buf[i - 1] != L'\\'; i--) ;
    return buf + i;
}
static LONG CALLBACK crash_handler(EXCEPTION_POINTERS *ep)
{
    static volatile LONG g_crash_n; static ULONG_PTR g_crash_pc[4]; DWORD code; ULONG_PTR pc, base, *sp, v; WCHAR nm[MAX_PATH]; const WCHAR *bn; int i, shown = 0;
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord || g_probing) return EXCEPTION_CONTINUE_SEARCH;
    code = ep->ExceptionRecord->ExceptionCode;
    if (code != 0xC0000005 && code != 0xC000001D && code != 0xC0000094 && code != 0xC0000409 && code != 0xC0000096) return EXCEPTION_CONTINUE_SEARCH;
    /* not a stack overflow: the lines below need more stack than is left then, and the game's own crash report would be lost */
    pc = (ULONG_PTR)ep->ExceptionRecord->ExceptionAddress;
    if (g_crash_n >= 4) return EXCEPTION_CONTINUE_SEARCH;   /* four different places: an early exception that the game catches must not hide the real crash */
    for (i = 0; i < (int)g_crash_n && i < 4; i++) if (g_crash_pc[i] == pc) return EXCEPTION_CONTINUE_SEARCH;
    i = (int)InterlockedIncrement(&g_crash_n) - 1; if (i >= 4) return EXCEPTION_CONTINUE_SEARCH;
    g_crash_pc[i] = pc;
    if (TryEnterCriticalSection(&g_log_cs)) {
        log_s("CRASH (only if the log ends here; the game catches some of these): exception "); log_x(code); log_s(" at "); log_x(pc);
        bn = mod_name(pc, &base, nm, MAX_PATH); if (bn) { log_s(" = "); log_w(bn); log_s("+"); log_x(pc - base); }
        if (code == 0xC0000005 && ep->ExceptionRecord->NumberParameters >= 2) { log_s(ep->ExceptionRecord->ExceptionInformation[0] ? " writing " : " reading "); log_x(ep->ExceptionRecord->ExceptionInformation[1]); }
        log_s("; stack:");
        sp = (ULONG_PTR *)ep->ContextRecord->Rsp;
        for (i = 0; i < 200 && shown < 14; i++) {
            if (!readable((BYTE *)(sp + i), 8)) break;
            v = sp[i];
            if (v < 0x10000 || !readable((BYTE *)v, 1)) continue;
            bn = mod_name(v, &base, nm, MAX_PATH); if (!bn) continue;
            log_s(" "); log_w(bn); log_s("+"); log_x(v - base); shown++;
        }
        log_end(); LeaveCriticalSection(&g_log_cs);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        HMODULE pin, wh, ntdll; REGISTER_FN reg; PVOID cookie = NULL;
        DisableThreadLibraryCalls(self);
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)(void *)on_dll, &pin);
        InitializeCriticalSection(&g_log_cs);
        log_init(self);
        AddVectoredExceptionHandler(1, crash_handler);
        LOGC(log_s(PLUGIN_TITLE));
        platform_detect();
        cfg_load();
        platform_apply();
        water_install();
        ntdll = GetModuleHandleW(L"ntdll.dll");
        reg = ntdll ? (REGISTER_FN)(void *)GetProcAddress(ntdll, "LdrRegisterDllNotification") : NULL;
        if (!reg || reg(0, on_dll, NULL, &cookie) != 0) reg = NULL;
        wh = GetModuleHandleW(L"WHGame.dll");
        if (wh) hook_whgame((BYTE *)wh);
        else if (reg) LOG(log_s("WHGame.dll not loaded yet: waiting for it"));
        else LOGC(log_s("WHGame.dll not loaded and no load notification available: nothing changed"));
    }
    return TRUE;
}
