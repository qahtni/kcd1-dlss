/* Part of kcd_dlss.c: the choices of the menu as console variables, saving them in KCDDLSS.ini. */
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
static int g_ini_quiet;   /* a repeated try: no second message */
static int ini_write_key(const char *key, const char *lkey, const char *name)   /* rewrite "Key = name" in KCDDLSS.ini (lkey = key in lower case) */
{
    WCHAR path[MAX_PATH + 40], tmp[MAX_PATH + 40]; DWORD err; int r;
    ini_path(path, L"\\KCDDLSS.ini"); ini_path(tmp, L"\\KCDDLSS.ini.new");
    r = ini_set(path, tmp, key, lkey, name, &err);
    if (r == INI_SAVED) { LOG(log_s("menu: KCDDLSS.ini "); log_s(key); log_s(" = "); log_s(name); log_s(" saved")); return 1; }
    if (!g_ini_quiet) LOGC(log_s("menu: KCDDLSS.ini cannot be "); if (r == INI_NOT_READ) { log_s("read (error "); log_u(err); log_s("), "); } else log_s("written, "); log_s(key); log_s(" = "); log_s(name); log_s(" is not saved yet"));
    return 0;
}
/* A choice that could not be written (an editor holds the file) counts until the game ends anyway. It is written again every 2 s for half a minute,
 * and with the next choice that is made. The newest value of a key wins. */
static struct { const char *key, *lkey; char val[24]; } g_owe[8]; static int g_owe_n, g_owe_try;
static void ini_save_key(const char *key, const char *lkey, const char *name)
{
    int i, k, ok = ini_write_key(key, lkey, name);
    g_owe_try = 0;
    for (i = 0; i < g_owe_n && !streq(g_owe[i].key, key); i++) {}
    if (ok) { if (i < g_owe_n) g_owe[i] = g_owe[--g_owe_n]; return; }
    if (i == (int)(sizeof g_owe / sizeof *g_owe)) return;
    if (i == g_owe_n) g_owe_n++;
    g_owe[i].key = key; g_owe[i].lkey = lkey; for (k = 0; name[k] && k < 23; k++) g_owe[i].val[k] = name[k];
    g_owe[i].val[k] = 0;
}
static void ini_owed(DWORD now)   /* frame_tick, every 0.5 s */
{
    static DWORD last;
    if (!g_owe_n || g_owe_try >= 15 || now - last < 2000) return;
    last = now; g_owe_try++; g_ini_quiet = 1;
    while (g_owe_n && ini_write_key(g_owe[g_owe_n - 1].key, g_owe[g_owe_n - 1].lkey, g_owe[g_owe_n - 1].val)) g_owe_n--;
    g_ini_quiet = 0;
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
