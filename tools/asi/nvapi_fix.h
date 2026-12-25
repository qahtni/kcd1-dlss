/* nvapi_fix.h: the game's NvAPI library (linked into WHGame.dll) looks for nvapi64.dll again on every call when the library can be loaded but
 * does not start: 29 places in the renderer set the depth-bounds test through it, many times a frame. It remembers "not there" only when
 * LoadLibrary finds nothing. OptiScaler answers LoadLibrary itself, so with it on an AMD card this search took 28 % of the render thread
 * (measured on an RX 9070 XT by the CPU Performance Patch project, 2026-12-25: 87 -> 101 fps with the byte set).
 * nv_find: the library's start function (Steam 1.9.8: WHGame+0x3d580), its "not there" byte and its use counter, by their code. */
typedef struct { BYTE *init, *gone; int *uses; } NvApi;
static int nv_at(BYTE *p, NvApi *o)   /* p = start of the function? */
{
    static const BYTE head[12] = { 0x48,0x89,0x4C,0x24,0x08, 0x48,0x83,0xEC,0x38, 0x0F,0xB6,0x05 }, mid[] = { 0x85,0xC0,0x74 }, fe[] = { 0xB8,0xFE,0xFF,0xFF,0xFF }, inc[] = { 0x83,0xC0,0x01,0x89,0x05 };
    unsigned i; int d;
    for (i = 0; i < sizeof head; i++) if (p[i] != head[i]) return 0;
    for (i = 0; i < sizeof mid; i++) if (p[16 + i] != mid[i]) return 0;
    for (i = 0; i < sizeof fe; i++) if (p[20 + i] != fe[i]) return 0;
    if (p[0x5a] != 0x8B || p[0x5b] != 0x05) return 0;
    for (i = 0; i < sizeof inc; i++) if (p[0x60 + i] != inc[i]) return 0;
    o->init = p; memcpy(&d, p + 12, 4); o->gone = p + 16 + d; memcpy(&d, p + 0x5c, 4); o->uses = (int *)(void *)(p + 0x60 + d);
    memcpy(&d, p + 0x65, 4); return (int *)(void *)(p + 0x69 + d) == o->uses;   /* it adds 1 to the same counter */
}
static int nv_find(BYTE *base, NvApi *o)
{
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(void *)(base + ((IMAGE_DOS_HEADER *)(void *)base)->e_lfanew); IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    BYTE *p = base + s->VirtualAddress, *e = p + s->Misc.VirtualSize - 0x80; NvApi q; int n = 0;
    if (base + 0x3d580 < e && nv_at(base + 0x3d580, o)) return 1;
    for (; p < e; p++) if (p[0] == 0x48 && p[9] == 0x0F && p[10] == 0xB6 && nv_at(p, &q)) { *o = q; n++; }
    return n == 1;
}
