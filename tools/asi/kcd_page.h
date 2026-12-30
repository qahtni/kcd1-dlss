#ifndef KCD_PAGE_H
#define KCD_PAGE_H
/* Change a page of the game or of Direct3D (table_open). Needs kernel32 only.
 *
 * A function table, or the game's code, before we change something in it. ReShade, overlays and the other KCD mods change the same pages from threads of their own: up to
 * 2.0.5 the page was locked again after each change, and a program caught between its own unlock and its write crashed the game. It stays writable
 * now; all KCD mods do it that way. Old Windows versions keep Direct3D's tables between code: such a page stays executable too. */
static int table_open(void *at, SIZE_T n)
{
    MEMORY_BASIC_INFORMATION m; DWORD old; int known = VirtualQuery(at, &m, sizeof m) && m.State == MEM_COMMIT;
    if (known && (m.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) && !(m.Protect & PAGE_GUARD) && (BYTE *)at + n <= (BYTE *)m.BaseAddress + m.RegionSize) return 1;
    return VirtualProtect(at, n, known && (m.Protect & 0xf0) ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE, &old) != 0;
}
#include "kcd_near.h"   /* alloc_near */
#endif
