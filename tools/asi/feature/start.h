/* Part of kcd_dlss.c: WHGame.dll is there: install everything. */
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
    if (!nv_find(base, &g_nv) || !streq(g_nv.name, "nvapi64.dll")) { LOG(log_s("nvapi: not found in this version of the game: nothing changed")); return; }
    if (!table_open(g_nv.slot, 8)) return;
    g_real_gmh = (HMODULE (WINAPI *)(LPCSTR))*g_nv.slot; *g_nv.slot = (void *)my_GetModuleHandleA;
}

#include "../kcd_import.h"
static void hook_whgame(BYTE *base)
{
    IMAGE_NT_HEADERS64 *nt; const char *why; FARPROC real_gpa; void **iat;
    if (!base || base == g_hooked_base) return;
    if (!(nt = pe64(base, &why))) { LOGC(log_s(why); log_s(": nothing changed")); return; }
    if (nt->OptionalHeader.SizeOfImage < 0x3800000) { LOGC(log_s("WHGame.dll image too small for this build's offsets: nothing changed")); return; }
    addr_init(base);
    grass_patch(base);
    sharpen_patch(base);
    nvapi_install(base);
    dlss_install(base);
    if (!g_orig_stretch) { g_no_upscaler = 1; g_dl.why = "this version of the game is not supported"; }   /* no place to upscale: the game must keep its full size and its anti-aliasing */
    menu_xml_install(base);
    profile_res_install(base);
    iat = kcd_import(base, "kernel32.dll", "GetProcAddress");
    if (!iat) { LOGC(log_s("GetProcAddress import not found in WHGame.dll: DLSS hook not installed")); return; }
    real_gpa = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetProcAddress");
    if ((FARPROC)*iat != real_gpa && (!mod_of(*iat) || GetProcAddress(mod_of(*iat), "KCDDLSS_OwnsSwapChain"))) {   /* a second copy of this plugin */
        LOG(log_s("WHGame.dll's GetProcAddress import already points elsewhere ("); log_x((ULONG_PTR)*iat); log_s("): nothing changed")); return;
    }
    if (!table_open(iat, sizeof *iat)) { LOGC(log_s("cannot write the import table: nothing changed")); return; }
    if ((FARPROC)*iat != real_gpa) LOG(log_s("WHGame.dll's GetProcAddress import is in use by "); log_mod((ULONG_PTR)*iat); log_s(": we go in front of it"));
    g_real_gpa = (FARPROC (WINAPI *)(HMODULE, LPCSTR))*iat;
    *iat = (void *)my_GetProcAddress;
    g_hooked_base = base;
    LOG(log_s("GetProcAddress import hooked at WHGame.dll+"); log_x((ULONG_PTR)((BYTE *)iat - base)); log_s(": waiting for D3D11CreateDevice"));
}
