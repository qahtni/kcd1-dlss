#ifndef KCD_JUMP_H
#define KCD_JUMP_H
#include "kcd_le32.h"
/* Needs memcpy (kcd_rt.h). */
/* Set the 32-bit distance of the jmp/call (E8, E9) at 'at' so that it goes to 'to'. 0 = out of reach, nothing written. */
static int jump_set(BYTE *at, const BYTE *to)
{
    INT64 rel = (INT64)(ULONG_PTR)to - (INT64)(ULONG_PTR)(at + 5);
    if (rel > 0x7fffffffLL || rel < -0x7fffffffLL - 1) return 0;
    put32(at + 1, rel);
    return 1;
}
/* Overwrite game code. The page stays writable: another mod that patches it at this moment would crash if it were locked again
 * under its hands. 0 = no write access, nothing changed. */
static int code_write(BYTE *at, const BYTE *bytes, SIZE_T n)
{
    DWORD old;
    if (!VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memcpy(at, bytes, n);
    FlushInstructionCache(GetCurrentProcess(), at, n);
    return 1;
}
#endif
