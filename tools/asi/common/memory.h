/* Part of kcd_dlss.c: is this memory readable, may this page be changed, memory near the game. */
#include "../kcd_same.h"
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
#include "../kcd_page.h"   /* table_open, alloc_near */
