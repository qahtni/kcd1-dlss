/* Part of kcd_dlss.c: one block in the log: Windows or Wine, game files, graphics cards, loaded modules. */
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
