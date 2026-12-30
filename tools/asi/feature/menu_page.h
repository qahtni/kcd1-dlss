/* Part of kcd_dlss.c: the DLSS rows on the Advanced Graphics page. */
/* --- 0.8.0: pak-free menu rows (FINDINGS_KCD_UI_XMLLOAD.md) ---
 * Every UIAction flowgraph XML is parsed through ISystem::LoadXmlFromFile (CSystem vtable slot 112; the Advanced Graphics page
 * is loaded once, in CFlashUI::PostInit). The plugin takes that slot: for MM_AdvancedGraphics.xml it reads the game's own copy
 * through gEnv->pCryPak (so another mod's version of the page gets the rows too), inserts the "DLSS / Upscaling" and "DLSS Model"
 * rows as text (menu_rows.h, generated from tools/menu-mod/MM_AdvancedGraphics.xml) and parses the result with LoadXmlFromBuffer
 * (slot 111). The "Unsupported" choices are added only when no upscaler exists (g_no_upscaler). Anything unexpected -> the
 * original call, the page is the stock one and the mode comes from KCDDLSS.ini. Replaces the Mods\KCDDLSS pak of BETA 1/2. */
#include "../menu_rows.h"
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
    e_start = e; while (e_start > nodes_end && *e_start != '<') e_start--;            /* the whole <Edge .../> with its indentation. Not "the line": another mod's page may be a single one */
    while (e_start > nodes_end + 8 && (e_start[-1] == ' ' || e_start[-1] == '\t')) e_start--;
    e_end = mem_find(src, size, "/>", (SIZE_T)(e - src)); if (!e_end || e_end > edges_end || e_start <= nodes_end) { VirtualFree(src, 0, MEM_RELEASE); menu_fail("edge end not found"); return NULL; }
    e_end += 2; if (e_end[0] == '\r') e_end++; if (e_end[0] == '\n') e_end++;
    while (nodes_end > src && (nodes_end[-1] == ' ' || nodes_end[-1] == '\t')) nodes_end--;   /* keep the closing tag's indentation after our nodes */
    while (edges_end > src && (edges_end[-1] == ' ' || edges_end[-1] == '\t')) edges_end--;
    out.cap = size + 32768;   /* our rows are about 15 KB */ out.p = VirtualAlloc(NULL, out.cap + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!out.p) { VirtualFree(src, 0, MEM_RELEASE); menu_fail("out of memory"); return NULL; }
    sb_mem(&out, src, (SIZE_T)(nodes_end - src));
    g_row_unsupp = unsupp;
    sb_s(&out, MENU_NODES_A); if (unsupp) sb_s(&out, MENU_NODE_UNSUPP_MODE);
    {   /* Reset goes to what a new installation gets on this screen (the text says Performance) */
        const char *v = mem_find(out.p, out.n, "Node Id=\"1015\"", 0); if (v) v = mem_find(out.p, out.n, "Value=\"", (SIZE_T)(v - out.p));
        if (v) out.p[v - out.p + 7] = (char)('0' + mode2menu(auto_mode()));
    }
    if (model) sb_s(&out, MENU_NODES_MODEL);
    if (!unsupp) sb_s(&out, MENU_NODES_SHARP);
    if (fg) sb_s(&out, MENU_NODES_FG);
    if (fg34) sb_s(&out, MENU_NODES_FG34);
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
    BYTE **slot, **slot_buf;
    if (!g_cfg.menurows) { LOG(log_s("menu: rows disabled by KCDDLSS.ini (MenuRows 0): the page is the game's own")); return; }
    if (!addr_all(need, sizeof need)) { LOGC(log_s("menu: unsupported game version, no DLSS rows in the options menu (unresolved: "); log_missing(need, sizeof need); log_s(")")); return; }
    slot = (BYTE **)(WH(A_CSYS_VT) + 112 * 8); slot_buf = (BYTE **)(WH(A_CSYS_VT) + 111 * 8);
    if (!readable((BYTE *)slot_buf, 16)) { LOGC(log_s("menu: CSystem vtable unreadable: no DLSS rows in the options menu")); return; }
    if (*slot == (BYTE *)my_LoadXmlFile) return;
    if (*slot != WH(A_FN_LOADXML_FILE) || *slot_buf != WH(A_FN_LOADXML_BUF)) {
        LOGC(log_s("menu: ISystem::LoadXmlFromFile slot is "); log_x((ULONG_PTR)*slot); log_s(", expected WHGame.dll+"); log_x((ULONG_PTR)(WH(A_FN_LOADXML_FILE) - base)); log_s(": unsupported game version, no DLSS rows in the options menu")); return;
    }
    if (!table_open(slot, 8)) { LOGC(log_s("menu: cannot write the CSystem vtable: no DLSS rows in the options menu")); return; }
    g_orig_loadxml = (PFN_LoadXmlFile)(void *)*slot; g_loadxml_buf = (PFN_LoadXmlBuf)(void *)*slot_buf;
    *slot = (BYTE *)my_LoadXmlFile;
    LOG(log_s("menu: ISystem::LoadXmlFromFile hooked (CSystem vtable slot 112): the DLSS rows are added to " MENU_XML_NAME " in memory when the UI loads"));
}
