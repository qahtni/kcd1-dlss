/* nvapi_fix.h: the game's NvAPI library (linked into WHGame.dll) asks GetModuleHandleA("nvapi64.dll") at the start of every call, and loads and starts
 * the library again when the answer is NULL. OptiScaler answers LoadLibrary("nvapi64.dll") with a file of another name (fakenvapi.dll), so with it
 * on an AMD card the answer is always NULL: 28 % of the render thread went into loading, over and over (29 places set the depth-bounds test this
 * way; found and measured on an RX 9070 XT by the CPU Performance Patch project, 2026-12-25).
 * The library remembers the module it has started: the wrapper around GetModuleHandleA hands that one back. Nothing else changes.
 * nv_find: the places, from the code of the library's start function (Steam 1.9.8: WHGame+0x3d580). */
typedef struct { BYTE *init; const char *name; void **module; void **slot; } NvApi;
static int nv_at(BYTE *p, NvApi *o)   /* p = start of the function? */
{
    static const BYTE head[12] = { 0x48,0x89,0x4C,0x24,0x08, 0x48,0x83,0xEC,0x38, 0x0F,0xB6,0x05 }, mid[] = { 0x85,0xC0,0x74 }, fe[] = { 0xB8,0xFE,0xFF,0xFF,0xFF };
    unsigned i; int d;
    for (i = 0; i < sizeof head; i++) if (p[i] != head[i]) return 0;
    for (i = 0; i < sizeof mid; i++) if (p[16 + i] != mid[i]) return 0;
    for (i = 0; i < sizeof fe; i++) if (p[20 + i] != fe[i]) return 0;
    if (p[0x69] != 0x48 || p[0x6a] != 0x8D || p[0x6b] != 0x0D || p[0x70] != 0xFF || p[0x71] != 0x15 || p[0x11b] != 0x48 || p[0x11c] != 0x89 || p[0x11d] != 0x05) return 0;
    o->init = p; memcpy(&d, p + 0x6c, 4); o->name = (const char *)p + 0x70 + d; memcpy(&d, p + 0x72, 4); o->slot = (void **)(void *)(p + 0x76 + d); memcpy(&d, p + 0x11e, 4); o->module = (void **)(void *)(p + 0x122 + d);
    return 1;
}
static int nv_find(BYTE *base, NvApi *o)
{
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(void *)(base + ((IMAGE_DOS_HEADER *)(void *)base)->e_lfanew); IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    BYTE *p = base + s->VirtualAddress, *e = p + s->Misc.VirtualSize - 0x130; NvApi q; int n = 0;
    if (base + 0x3d580 < e && nv_at(base + 0x3d580, o)) return 1;
    for (; p < e; p++) if (p[0] == 0x48 && p[9] == 0x0F && p[10] == 0xB6 && nv_at(p, &q)) { *o = q; n++; }
    return n == 1;
}
