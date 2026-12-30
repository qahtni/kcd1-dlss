#ifndef KCD_NEAR_H
#define KCD_NEAR_H
/* One free page (4 KB, readable and writable) within reach of a 32-bit jump from 'target', below it first, then above.
 * The caller makes it executable once the code is in it. */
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
    for (p = t & ~(gran - 1), guard = 0; p > lo && guard < 200000; guard++) {          /* below */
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
    for (p = (t + gran) & ~(gran - 1), guard = 0; p < hi && guard < 200000; guard++) {  /* above */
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
#endif
