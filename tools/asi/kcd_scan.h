#ifndef KCD_SCAN_H
#define KCD_SCAN_H
/* Needs readable() (kcd_readable.h or the plugin's own). */
/* The PE header of a loaded 64-bit image. NULL: *why says what is wrong with it. */
static IMAGE_NT_HEADERS64 *pe64(BYTE *base, const char **why)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base; IMAGE_NT_HEADERS64 *nt;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) { *why = "not a PE image"; return NULL; }
    nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) { *why = "not a 64-bit PE image"; return NULL; }
    return nt;
}
/* Search all code sections for one pattern (mask byte 0 = any value; the first 3 bytes must be fixed). Returns how often it was
 * found, *hit = the first place. 'room' = bytes the caller reads from the start of a hit, at least len. */
static int scan_code(BYTE *base, IMAGE_NT_HEADERS64 *nt, const BYTE *pat, const BYTE *mask, SIZE_T len, SIZE_T room, BYTE **hit)
{
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt); DWORD i; int hits = 0;
    *hit = NULL;
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        BYTE *s = base + sec->VirtualAddress, *p, *end; SIZE_T n = sec->Misc.VirtualSize, k;
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) || n < room || !readable(s, n)) continue;
        for (p = s, end = s + n - room; p <= end; p++) {
            if (p[0] != pat[0] || p[1] != pat[1] || p[2] != pat[2]) continue;
            for (k = 3; k < len; k++) if (mask[k] && p[k] != pat[k]) break;
            if (k == len && !hits++) *hit = p;
        }
    }
    return hits;
}
#endif
