/* unit_test.c: the plugin source compiled into a test program (same freestanding flags), so its static functions can be
 * called directly: parsers, ini loading, masked compare, and every HLSL string through D3DCompile.
 * Build + run: see ../test.sh. Exit code = number of failed checks. */
#include "../kcd_dlss.c"
static int t_fail, t_n;
static void t_out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, NULL); }
static void t_check(int ok, const char *what) { t_n++; if (!ok) { t_fail++; t_out("FAIL  unit: "); t_out(what); t_out("\n"); } }
#define T(x) t_check((x) ? 1 : 0, #x)
static int t_near(float a, float b) { float d = a - b; if (d < 0) d = -d; return d < 0.0005f; }
static void t_shader(PFN_D3DCompile compile, const char *src, size_t len, const char *entry, const char *prof, const char *what)
{
    ID3D10Blob *code = NULL, *err = NULL; HRESULT hr = compile(src, len, what, NULL, NULL, entry, prof, (1 << 15), 0, &code, &err);
    t_n++;
    if (FAILED(hr) || !code) { t_fail++; t_out("FAIL  shader "); t_out(what); t_out(" "); t_out(entry); t_out(": "); if (err) t_out((const char *)ID3D10Blob_GetBufferPointer(err)); t_out("\n"); }
    if (code) ID3D10Blob_Release(code);
    if (err) ID3D10Blob_Release(err);
}
void unit_entry(void)
{
    static const BYTE a[4] = { 1, 2, 3, 4 }, b[4] = { 1, 9, 3, 4 }, m[4] = { 1, 0, 1, 1 }, m2[4] = { 1, 1, 1, 1 };
    HANDLE h; DWORD w; HMODULE dc; PFN_D3DCompile compile; int v = 0, i; char cmd[64]; const char *c;
    static const char ini[] = "; comment\r\nMode = Performance\r\nGIFullRes = 2 ; trailing\r\ninventoryfix=0\r\nSharpness = 0.5\r\nMipBiasOffset = -0.75\r\nFrameGeneration = 3\r\nFrameGenerationType = FSR\r\nUnknownKey = 7\r\n";
    InitializeCriticalSection(&g_log_cs);
    /* parsers */
    T(streq("abc", "abc")); T(!streq("abc", "abd")); T(!streq("ab", "abc"));
    T(ci_eq("GIFullRes", "gifullres")); T(!ci_eq("GIFullRes2", "gifullres")); T(!ci_eq("GIFull", "gifullres"));
    T(t_near(parse_num("1"), 1)); T(t_near(parse_num(" -0.75"), -0.75f)); T(t_near(parse_num("0.83"), 0.83f)); T(t_near(parse_num("12abc"), 12)); T(t_near(parse_num(""), 0));
    T(mode_parse("Performance") == 0); T(mode_parse("balanced") == 1); T(mode_parse("QUALITY") == 2); T(mode_parse("UltraPerformance") == 3);
    T(mode_parse("UltraQuality") == 4); T(mode_parse("Native") == 5); T(mode_parse("DLAA") == 6); T(mode_parse("off") == 5); T(mode_quality(6) == 5); T(mode_quality(2) == 2); T(mode_parse("Auto") == -1); T(mode_parse("nonsense") == -2);
    for (i = 0; i <= MODE_LAST; i++) { T(mode_parse(MODE_NAMES[i]) == i); T(MENU2MODE[mode2menu(i)] == i); }
    T(preset_parse("Transformer", &v) == 0); T(preset_parse("cnn", &v) == 1); T(preset_parse("Default", &v) == 2);
    T(preset_parse("k", &v) == 3 && v == 11); T(preset_parse("D", &v) == -1); T(preset_parse("zz", &v) == -1);
    T(mode2menu(4) == 1); T(mode2menu(2) == 2); T(mode2menu(1) == 3); T(mode2menu(0) == 4); T(mode2menu(3) == 5);
    /* what the menu row shows when the upscaler is gone: never a mode that does not run */
    T(menu_mode(0) == 4); T(menu_preset() == 0);
    g_reapply = 0; dl_stop("test"); T(g_dl.disabled == 1 && g_reapply == 1); T(menu_mode(0) == 0); g_dl.disabled = 0; g_reapply = 0; g_dl.why = NULL;
    g_no_upscaler = 1; T(menu_mode(0) == MENU_MODE_UNSUPPORTED);   /* the page is not loaded yet: it will have the choice */
    g_row_unsupp = 0; T(menu_mode(0) == 0); T(menu_preset() == 0);                                              /* found out after the page was loaded without it */
    g_row_unsupp = 1; T(menu_mode(2) == MENU_MODE_UNSUPPORTED); g_no_upscaler = 0; g_row_unsupp = -1; T(menu_mode(2) == 2);
    /* 1.1.0 frame generation: the ini / cvar number, the RTX model number */
    T(fg_parse("0") == 0); T(fg_parse("off") == 0); T(fg_parse("Off") == 0); T(fg_parse("1") == 2); T(fg_parse("On") == 2); T(fg_parse("2") == 2); T(fg_parse("2x") == 2);
    T(fg_parse("3") == 3); T(fg_parse("4x") == 4); T(fg_parse("6") == 6); T(fg_parse("99") == 6); T(fg_parse("-3") == 0); T(fg_parse("") == 0); T(fg_parse("nonsense") == 0);
    rtx_note(L"AMD Radeon RX 9070 XT"); T(g_rtx == 0); rtx_note(L"NVIDIA GeForce GTX 1070"); T(g_rtx == 0); rtx_note(L"NVIDIA GeForce RTX 4070"); T(g_rtx == 4070);
    rtx_note(L"NVIDIA GeForce RTX 3050 Laptop GPU"); T(g_rtx == 4070); rtx_note(L"NVIDIA GeForce RTX 5070 Ti Laptop GPU"); T(g_rtx == 5070); g_rtx = 0;
    /* model of each mode: M and L only where the card is made for them */
    g_cfg.preset = 0; g_rtx = 4070; T(preset_value(0) == 13); T(preset_value(3) == 12); T(preset_value(2) == 11); g_rtx = 0; T(preset_value(0) == 13);
    g_rtx = 3080; for (i = 0; i < 6; i++) T(preset_value(i) == 11);
    g_rtx = 2060; T(preset_value(0) == 11); g_cfg.preset = 1; T(preset_value(0) == 5); g_cfg.preset = 3; g_cfg.preset_val = 13; T(preset_value(0) == 13); g_cfg.preset = 0; g_rtx = 0;
    /* sharpening steps of the menu row */
    for (i = 0; i < 4; i++) T(sharp2menu(parse_num(SHARP_INI[i])) == i);
    T(sharp2menu(0.5f) == 2); T(sharp2menu(1.0f) == 3); T(sharp2menu(0.05f) == 1); T(sharp2menu(-1.0f) == 0);
    /* masked compare used by the byte-patch guards */
    T(same_m(a, a, m2, 4)); T(!same_m(a, b, m2, 4)); T(same_m(a, b, m, 4));
    /* ini: defaults, then a file in the current directory */
    T(g_cfg.invfix == 1); T(g_cfg.gifull == 1); T(g_cfg.dlss == 1); T(g_cfg.prereq == 1); T(g_cfg.saveres == 1); T(g_cfg.fg == 0); T(g_cfg.fgtype == 0); T(streq(g_cfg.exec, ""));
    g_dir[0] = L'.'; g_dir[1] = 0;
    h = CreateFileW(L".\\KCDDLSS.ini", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    T(h != INVALID_HANDLE_VALUE); WriteFile(h, ini, sizeof ini - 1, &w, NULL); CloseHandle(h);
    cfg_load();
    T(g_cfg.mode == 0); T(g_cfg.gifull == 2); T(g_cfg.invfix == 0); T(t_near(g_cfg.sharpness, 0.5f)); T(t_near(g_cfg.mipoff, -0.75f)); T(g_cfg.fg == 3); T(g_cfg.fgtype == 1); T(g_cfg.dlss == 1); T(streq(g_cfg.exec, ""));   /* no Exec line: the built-in blue-flash fix stays */
    /* saving a choice: a locked file is left alone, a big one keeps its end, a byte order mark stays in front */
    { static char big[20000]; char *r; DWORD rn, re; int k; static const char bom[] = "\xef\xbb\xbfMode = Balanced\r\n";
      h = CreateFileW(L".\\KCDDLSS.ini", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL); T(h != INVALID_HANDLE_VALUE);
      ini_save_key("Mode", "mode", "Quality"); CloseHandle(h);
      r = ini_bytes(L".\\KCDDLSS.ini", &rn, &re); T(r != NULL && rn == sizeof ini - 1 && same((const BYTE *)r, (const BYTE *)ini, rn)); if (r) VirtualFree(r, 0, MEM_RELEASE);
      /* what could not be saved is saved later, the newest value of each key; nothing is written twice */
      { DWORD t = GetTickCount() + 60000; T(g_owe_n == 1); h = CreateFileW(L".\\KCDDLSS.ini", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        ini_save_key("Sharpness", "sharpness", "0.7"); ini_save_key("Mode", "mode", "DLAA"); T(g_owe_n == 2); ini_owed(t); T(g_owe_n == 2); CloseHandle(h);
        ini_owed(t + 1000); T(g_owe_n == 2); ini_owed(t + 2000); T(g_owe_n == 0); cfg_load(); T(g_cfg.mode == 6); T(t_near(g_cfg.sharpness, 0.7f));
        h = CreateFileW(L".\\KCDDLSS.ini", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL); ini_save_key("Mode", "mode", "Quality"); T(g_owe_n == 1); CloseHandle(h);
        ini_save_key("Mode", "mode", "Balanced"); T(g_owe_n == 0); ini_owed(t + 9000); cfg_load(); T(g_cfg.mode == 1); }
      /* a function table stays writable after we were there, and executable when it lies between code */
      { BYTE *pg = VirtualAlloc(NULL, 0x3000, MEM_COMMIT | MEM_RESERVE, PAGE_READONLY); MEMORY_BASIC_INFORMATION m; DWORD was;
        T(table_open(pg + 8, 8)); VirtualQuery(pg, &m, sizeof m); T(m.Protect == PAGE_READWRITE && m.RegionSize == 0x1000); pg[8] = 1; T(table_open(pg + 8, 8));
        T(table_open(pg + 0xff8, 16)); VirtualQuery(pg + 0x1000, &m, sizeof m); T(m.Protect == PAGE_READWRITE);
        VirtualProtect(pg + 0x2000, 0x1000, PAGE_EXECUTE_READ, &was); T(table_open(pg + 0x2000, 8)); VirtualQuery(pg + 0x2000, &m, sizeof m); T(m.Protect == PAGE_EXECUTE_READWRITE);
        VirtualFree(pg, 0, MEM_RELEASE); T(!table_open(pg, 8)); }
      for (k = 0; k < (int)sizeof big; k++) big[k] = k % 50 == 48 ? '\r' : k % 50 == 49 ? '\n' : k % 50 ? 'x' : ';';
      h = CreateFileW(L".\\KCDDLSS.ini", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); WriteFile(h, big, sizeof big, &w, NULL); WriteFile(h, "Mode = Balanced", 15, &w, NULL); CloseHandle(h);
      cfg_load(); T(g_cfg.mode == 1); ini_save_key("Mode", "mode", "Quality"); r = ini_bytes(L".\\KCDDLSS.ini", &rn, &re); T(r != NULL && rn == sizeof big + 14 && same((const BYTE *)r, (const BYTE *)big, sizeof big)); if (r) VirtualFree(r, 0, MEM_RELEASE);
      cfg_load(); T(g_cfg.mode == 2);
      h = CreateFileW(L".\\KCDDLSS.ini", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); WriteFile(h, bom, sizeof bom - 1, &w, NULL); CloseHandle(h);
      cfg_load(); T(g_cfg.mode == 1); ini_save_key("Mode", "mode", "DLAA"); r = ini_bytes(L".\\KCDDLSS.ini", &rn, &re); T(r != NULL && rn == 16 && (BYTE)r[0] == 0xef && r[3] == 'M'); if (r) VirtualFree(r, 0, MEM_RELEASE);
      cfg_load(); T(g_cfg.mode == 6); T(GetFileAttributesW(L".\\KCDDLSS.ini.new") == INVALID_FILE_ATTRIBUTES);
      DeleteFileW(L".\\KCDDLSS.ini"); ini_save_key("Mode", "mode", "Quality"); cfg_load(); T(g_cfg.mode == 2);
      /* saved as UTF-16: read, and written back as plain text. Values that are no number keep the default, On and Off count */
      { static const WCHAR u16[] = L"\xfeff; K\x00f6nig\r\nMode = DLAA\r\nMipBias =\r\nObjectMV = on\r\nSmoothRipples = Off ; no\r\nSharpness = high\r\nStableBlur = -.5\r\nGIFullRes = 2 (all)\r\nShowInfo = yes\r\nMenuRows = - 1\r\n";
        float sh = g_cfg.sharpness = 0.25f; int mr = g_cfg.menurows; g_cfg.mipbias = 1; g_cfg.objectmv = 0; g_cfg.ripples = 1; g_cfg.showinfo = 0; g_cfg.gifull = 1;
        h = CreateFileW(L".\\KCDDLSS.ini", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); WriteFile(h, u16, sizeof u16 - 2, &w, NULL); CloseHandle(h);
        cfg_load(); T(g_cfg.mode == 6); T(g_cfg.mipbias == 1); T(g_cfg.objectmv == 1); T(g_cfg.ripples == 0); T(t_near(g_cfg.sharpness, sh)); T(t_near(g_cfg.blur, -0.5f)); T(g_cfg.gifull == 2); T(g_cfg.showinfo == 1); T(g_cfg.menurows == mr);
        ini_save_key("Mode", "mode", "Balanced"); r = ini_bytes(L".\\KCDDLSS.ini", &rn, &re); T(r != NULL && r[0] == ';' && (BYTE)r[3] == 0xc3 && (BYTE)r[4] == 0xb6 && mem_find(r, rn, "Mode = Balanced\r\n", 0) && mem_find(r, rn, "MenuRows = - 1\r\n", 0)); if (r) VirtualFree(r, 0, MEM_RELEASE);
        g_cfg.ripples = 0; cfg_load(); T(g_cfg.mode == 1); T(g_cfg.objectmv == 1);
        g_cfg.ripples = 1; g_cfg.showinfo = 0; g_cfg.objectmv = 1; g_cfg.blur = 0; }
      /* a write-protected command file is run once and is gone */
      { static const char c[] = "stats"; h = CreateFileW(L".\\KCDDLSS.cmd", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_READONLY, NULL); WriteFile(h, c, sizeof c - 1, &w, NULL); CloseHandle(h);
        T(GetFileAttributesW(L".\\KCDDLSS.cmd") & FILE_ATTRIBUTE_READONLY); cmdfile_poll(); T(GetFileAttributesW(L".\\KCDDLSS.cmd") == INVALID_FILE_ATTRIBUTES); }
      /* the import table entry of a function, and none for a name that is not there */
      { BYTE *me = (BYTE *)GetModuleHandleW(NULL); void **iat = kcd_import(me, "Kernel32.DLL", "GetProcAddress");
        T(iat != NULL && *iat == (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetProcAddress")); T(!kcd_import(me, "kernel32.dll", "getprocaddress")); T(!kcd_import(me, "other.dll", "GetProcAddress")); }
      /* the crash line names the place, once for each place, and not while a guarded read is running */
      { static CONTEXT cx; EXCEPTION_RECORD er; EXCEPTION_POINTERS ep = { &er, &cx }; WCHAR was[MAX_PATH + 8]; int open = g_log_open; char *q; DWORD qn, qe, n1;
        memcpy(was, g_log_path, sizeof was); g_log_path[0] = 0; wcat(g_log_path, MAX_PATH, L".\\crash.log"); g_log_open = 0;
        memset(&er, 0, sizeof er); er.ExceptionCode = 0xC0000005; er.ExceptionAddress = (void *)crash_handler; er.NumberParameters = 2; er.ExceptionInformation[1] = 0x1234; RtlCaptureContext(&cx);
        g_probing = 1; T(crash_handler(&ep) == EXCEPTION_CONTINUE_SEARCH); g_probing = 0; T(!g_log_open);
        T(crash_handler(&ep) == EXCEPTION_CONTINUE_SEARCH); q = ini_bytes(g_log_path, &n1, &qe); T(q && mem_find(q, n1, "CRASH (only if the log ends here", 0) && mem_find(q, n1, "unit_test.exe+0x", 0) && mem_find(q, n1, " reading 0x1234; stack:", 0)); if (q) VirtualFree(q, 0, MEM_RELEASE);
        crash_handler(&ep); q = ini_bytes(g_log_path, &qn, &qe); T(q && qn == n1); if (q) VirtualFree(q, 0, MEM_RELEASE);
        DeleteFileW(g_log_path); memcpy(g_log_path, was, sizeof was); g_log_open = open; }
      /* the name of this plugin and the one of the ripples can be taken once in a game; ripples switched off take it too */
      T(plugin_first(L"KCDDLSS")); T(!plugin_first(L"KCDDLSS")); g_cfg.ripples = 0; water_install(); T(!water_claim()); g_cfg.ripples = 1;
      h = CreateFileW(L".\\KCDDLSS.ini", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); WriteFile(h, ini, sizeof ini - 1, &w, NULL); CloseHandle(h); cfg_load(); }
    /* no user name in the log */
    { static const struct { const WCHAR *in; const char *out; } P[] = { { L"C:\\Users\\Jan Novak\\Desktop\\a.dll", "C:\\Users\\*\\Desktop\\a.dll" }, { L"Z:\\home\\jan\\x", "Z:\\home\\*\\x" }, { L"Z:\\run\\media\\jan\\SSD\\y", "Z:\\run\\media\\*\\SSD\\y" }, { L"c:/users/jan", "c:/users/*" }, { L"D:\\Games\\KCD", "D:\\Games\\KCD" }, { L"C:\\Users\\", "C:\\Users\\" } };
      for (i = 0; i < 6; i++) { DWORD keep = g_len; g_len = 0; log_w(P[i].in); g_line[g_len] = 0; T(streq(g_line, P[i].out)); g_len = keep; } }
    /* Steam Deck hardware check: this machine is not one; with the registry strings of a Deck it is, and GIFullRes 1 turns off (2 stays) */
    deck_detect(); T(g_deck == 0);
    { static const char K[] = "HARDWARE\\DESCRIPTION\\System\\BIOS"; char mf0[48] = "", pn0[48] = ""; DWORD sz;
      sz = sizeof mf0; RegGetValueA(HKEY_LOCAL_MACHINE, K, "SystemManufacturer", RRF_RT_REG_SZ, NULL, mf0, &sz);
      sz = sizeof pn0; RegGetValueA(HKEY_LOCAL_MACHINE, K, "SystemProductName", RRF_RT_REG_SZ, NULL, pn0, &sz);
      T(RegSetKeyValueA(HKEY_LOCAL_MACHINE, K, "SystemManufacturer", REG_SZ, "Valve", 6) == ERROR_SUCCESS);
      RegSetKeyValueA(HKEY_LOCAL_MACHINE, K, "SystemProductName", REG_SZ, "Galileo", 8); deck_detect(); T(g_deck == 1);
      cfg_load(); T(g_cfg.gifull == 0); T(g_cfg.deckdone == 1);            /* first start on a Deck: 0, written to the ini with the mark */
      g_cfg.deckdone = 0; g_cfg.gifull = 1; cfg_load(); T(g_cfg.gifull == 0); T(g_cfg.deckdone == 1);   /* read back from the file */
      ini_save_key("GIFullRes", "gifullres", "1"); cfg_load(); T(g_cfg.gifull == 1);   /* the player's 1 is kept from then on */
      ini_save_key("GIFullRes", "gifullres", "2"); g_cfg.deckdone = 0; g_cfg.gifull = 1; cfg_load(); T(g_cfg.gifull == 2); T(g_cfg.deckdone == 1);
      RegSetKeyValueA(HKEY_LOCAL_MACHINE, K, "SystemProductName", REG_SZ, "Jupiter", 8); deck_detect(); T(g_deck == 1);
      RegSetKeyValueA(HKEY_LOCAL_MACHINE, K, "SystemProductName", REG_SZ, "MS-7977", 8); deck_detect(); T(g_deck == 0);
      RegSetKeyValueA(HKEY_LOCAL_MACHINE, K, "SystemManufacturer", REG_SZ, mf0, (DWORD)lstrlenA(mf0) + 1);
      RegSetKeyValueA(HKEY_LOCAL_MACHINE, K, "SystemProductName", REG_SZ, pn0, (DWORD)lstrlenA(pn0) + 1); deck_detect(); T(g_deck == 0); }
    /* live commands need the game console: without it they are skipped and change nothing */
    c = "invfix 1"; for (i = 0; c[i]; i++) cmd[i] = c[i]; cmd[i] = 0; exec_commands(cmd, "test"); T(g_cfg.invfix == 0);
    /* no game DLL resolved: every address is "missing" and the accessors say so */
    T(WH(A_RENDERER) == NULL); T(cvar_find("r_Width") == NULL);
    /* BUG-15: after a change of the render size the game's camera-cut counter stays above 0 for some frames, then it is left alone */
    { BYTE *r = VirtualAlloc(NULL, 0x30000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); int f, before = 0, after = 0, k;
      if (r) for (k = 0; k < 3; k++) {   /* k 0: first frame of the game, 1: new size, 2: same size, but the game rebuilt its targets */
          *(UINT *)(r + R_RENDER_W) = k ? 1920 : 2258; *(UINT *)(r + R_RENDER_H) = k ? 1080 : 1270; before = after = 0;
          for (f = 0; f < 60; f++) { exposure_snap(r, k == 2 && !f); before += r[R_CUT] > 0; if (r[R_CUT]) r[R_CUT]--; after += r[R_CUT] > 0; }
          T(before >= EXPOSURE_FRAMES && before <= EXPOSURE_FRAMES + 1); T(after == EXPOSURE_FRAMES); T(r[R_CUT] == 0);
      }
      if (r) { r[R_CUT] = 200; exposure_snap(r, 1); T(r[R_CUT] == 200); r[R_CUT] = 0; exposure_snap(r, 0); T(r[R_CUT] == 2);   /* not a counter: hands off */
               r[R_CUT] = 4; exposure_snap(r, 0); T(r[R_CUT] == 4); VirtualFree(r, 0, MEM_RELEASE); } T(r != NULL); }
    /* BUG-18: a camera at rest kilometres from the origin must give zero motion on near surfaces, and a moving one the motion of the exact matrices */
    { static const double tr[4][2] = { { 3 / 5.0, 4 / 5.0 }, { 5 / 13.0, 12 / 13.0 }, { 8 / 17.0, 15 / 17.0 }, { 20 / 29.0, 21 / 29.0 } }; static const double zoom[3] = { 1.7, 3.7, 7.6 };   /* cos, sin; fov 60, 30, 15 */
      double rest = 0, old = 0, moved = 0; int n, u, w, k, j;
      for (n = 0; n < 48; n++) {
          const double *a = tr[n & 3], *b = tr[(n >> 2) & 3]; double z = zoom[n % 3], c[3] = { 611.3 + 71.7 * n, 3702.9 - 63.1 * n, 90.1 + 1.3 * n };
          double R[3][3] = { { b[1], -b[0], 0 }, { a[1] * b[0], a[1] * b[1], a[0] }, { -a[0] * b[0], -a[0] * b[1], a[1] } };   /* right, up, back; looking down at a table */
          float V[2][16], P[16], M[3][16]; double ex[2][16], vp[2][16];
          for (k = 0; k < 16; k++) P[k] = 0;
          P[0] = (float)(z * 9 / 16); P[5] = (float)z; P[10] = 0.25f / 7999.75f; P[11] = -1; P[14] = 0.25f * 8000 / 7999.75f;
          for (u = 0; u < 2; u++) {
              double q[3], e[16]; for (k = 0; k < 3; k++) q[k] = c[k] - (u ? 0.004 * (k + 1) : 0);   /* previous camera: some mm away */
              for (k = 0; k < 16; k++) e[k] = 0;
              e[15] = 1;
              for (k = 0; k < 3; k++) { for (j = 0; j < 3; j++) e[j * 4 + k] = R[k][j]; e[12 + k] = -(q[0] * R[k][0] + q[1] * R[k][1] + q[2] * R[k][2]); }
              for (k = 0; k < 16; k++) { V[u][k] = (float)e[k]; ex[u][k] = e[k]; }
              { double p[16]; for (k = 0; k < 16; k++) p[k] = P[k]; m4d_mul(ex[u], e, p); }
              m4d_from(vp[u], V[u], P);
          }
          build_reprojection(M[0], vp[0], vp[0]); build_reprojection(M[1], vp[0], vp[1]); build_reprojection(M[2], ex[0], ex[1]);
          { float f[16], i[16], t[16], t2[16]; static const float A[16] = { 2,0,0,0, 0,-2,0,0, 0,0,1,0, -1,1,0,1 }, B[16] = { 0.5f,0,0,0, 0,-0.5f,0,0, 0,0,1,0, 0.5f,0.5f,0,1 }; double g = 0;
            m4_mul(f, V[0], P); m4_inverse(i, f); m4_mul(t, A, i); m4_mul(t2, t, f); m4_mul(t, t2, B);   /* the way until 2.0.1 */
            for (u = 1; u < 10; u++) for (w = 1; w < 10; w++) {
                float x = u * 0.1f, y = w * 0.1f, d = P[10] * -0.6f + P[14], h[4][4], *mm[4]; d /= 0.6f; mm[0] = M[0]; mm[1] = M[1]; mm[2] = M[2]; mm[3] = t;   /* 60 cm away */
                for (k = 0; k < 4; k++) for (j = 0; j < 4; j++) h[k][j] = x * mm[k][j] + y * mm[k][4 + j] + d * mm[k][8 + j] + mm[k][12 + j];
                #define PX(k, ox, oy) (g = (h[k][0] / h[k][3] - (ox)) * 2258.0, g = g < 0 ? -g : g, g += (h[k][1] / h[k][3] - (oy)) * 1270.0 < 0 ? -(h[k][1] / h[k][3] - (oy)) * 1270.0 : (h[k][1] / h[k][3] - (oy)) * 1270.0)
                PX(0, x, y); if (g > rest) rest = g; PX(3, x, y); if (g > old) old = g; PX(1, h[2][0] / h[2][3], h[2][1] / h[2][3]); if (g > moved) moved = g;
            } }
      }
      T(rest < 0.002); T(old > 0.3); T(moved < 3.0);   /* moved: what is left is the rounding of the game's own view matrix (0.24 mm) */
      { char nb[64]; int q = 0, x[3], k2; x[0] = (int)(rest * 10000); x[1] = (int)(old * 10000); x[2] = (int)(moved * 10000); t_out("      camera at rest, 1/10000 pixel: now / before / moving:");
        for (k = 0; k < 3; k++) { int y = x[k], dg[12], z = 0; do { dg[z++] = y % 10; y /= 10; } while (y); nb[0] = ' '; for (k2 = 0; k2 < z; k2++) nb[1 + k2] = (char)('0' + dg[z - 1 - k2]); nb[1 + z] = 0; t_out(nb); } t_out("\n"); (void)q; } }
    /* every shader the plugin compiles at run time */
    dc = LoadLibraryW(L"d3dcompiler_47.dll"); compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    T(compile != NULL);
    if (compile) {
        t_shader(compile, MV_HLSL, sizeof MV_HLSL - 1, "vs", "vs_5_0", "MV_HLSL"); t_shader(compile, MV_HLSL, sizeof MV_HLSL - 1, "ps", "ps_5_0", "MV_HLSL");
        t_shader(compile, PROBE_HLSL, sizeof PROBE_HLSL - 1, "vs", "vs_5_0", "PROBE_HLSL"); t_shader(compile, PROBE_HLSL, sizeof PROBE_HLSL - 1, "ps", "ps_5_0", "PROBE_HLSL");
        t_shader(compile, SHARP_HLSL, sizeof SHARP_HLSL - 1, "vs", "vs_5_0", "SHARP_HLSL"); t_shader(compile, SHARP_HLSL, sizeof SHARP_HLSL - 1, "ps", "ps_5_0", "SHARP_HLSL");
        t_shader(compile, DM_HLSL, sizeof DM_HLSL - 1, "vs", "vs_5_0", "DM_HLSL"); t_shader(compile, DM_HLSL, sizeof DM_HLSL - 1, "ps", "ps_5_0", "DM_HLSL");
    }
    t_out(t_fail ? "FAIL  unit test: " : "ok    unit test: "); { char nb[12]; int k = 11, x = t_n - t_fail; nb[k] = 0; do { nb[--k] = (char)('0' + x % 10); x /= 10; } while (x); t_out(nb + k); }
    t_out(" checks passed"); if (t_fail) t_out(" (some FAILED, see above)"); t_out("\n");
    ExitProcess((UINT)t_fail);
}
