/* Part of kcd_dlss.c: no forced sharpening in conversations. */
/* --- Disable Forced Conversation Sharpening (Nexus mod 2238 by its author, folded in on the user's request) ---
 * When a dialogue starts the game reads its sharpening cvar (vtable slot 4, GetFVal), keeps the old value and
 * forces 0.7 on it (slot 8, Set(float)); the dialogue end restores the kept value. The mod NOPs the Set call
 * (3 bytes) so the player's sharpening stays. Same byte pattern as the mod's SUWSF.ini, matched once. */
static const BYTE SHARP_SIG[] = {
    0x48,0x8B,0x8D,0x60,0x01,0x00,0x00, 0xF3,0x0F,0x10,0x0D,0,0,0,0, 0xF3,0x0F,0x11,0x85,0x68,0x01,0x00,0x00,
    0x48,0x8B,0x01, 0xFF,0x50,0x40, 0x48,0x8B,0x8D,0x70,0x01,0x00,0x00, 0xBA,0x01,0x00,0x00,0x00, 0x48,0x8B,0x01, 0xFF,0x50,0x38 };
static const BYTE SHARP_MASK[] = {
    1,1,1,1,1,1,1, 1,1,1,1,0,0,0,0, 1,1,1,1,1,1,1,1, 1,1,1, 1,1,1, 1,1,1,1,1,1,1, 1,1,1,1,1, 1,1,1, 1,1,1 };
#define SHARP_LEN ((SIZE_T)sizeof SHARP_SIG)
#define SHARP_OFF 26
static BYTE *g_sharp_base;
static void sharpen_patch(BYTE *base)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base; IMAGE_NT_HEADERS64 *nt; IMAGE_SECTION_HEADER *sec;
    BYTE *hit = NULL, *at; DWORD i; int hits = 0; static const BYTE nop3[3] = { 0x90, 0x90, 0x90 };
    if (!base || base == g_sharp_base) return;
    nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    sec = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        BYTE *s = base + sec->VirtualAddress, *p, *end; SIZE_T n = sec->Misc.VirtualSize;
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        if (n < SHARP_LEN || !readable(s, n)) continue;
        end = s + n - SHARP_LEN;
        for (p = s; p <= end; p++) {
            SIZE_T k;
            if (p[0] != SHARP_SIG[0] || p[1] != SHARP_SIG[1] || p[2] != SHARP_SIG[2] || p[3] != SHARP_SIG[3]) continue;
            for (k = 4; k < SHARP_LEN; k++) if (SHARP_MASK[k] && p[k] != SHARP_SIG[k]) break;
            if (k == SHARP_LEN) { if (!hits) hit = p; hits++; }
        }
    }
    if (hits != 1) { LOG(log_s("sharpen: code found "); log_u((DWORD)hits); log_s(" times (need exactly 1): unsupported game version, conversation sharpening unchanged")); return; }
    at = hit + SHARP_OFF;
    if (same(at, nop3, 3)) { LOG(log_s("sharpen: already patched at "); log_x((ULONG_PTR)at)); g_sharp_base = base; return; }
    if (!table_open(at, 3)) { LOGC(log_s("sharpen: cannot write to WHGame.dll's code: conversation sharpening unchanged")); return; }
    if (((ULONG_PTR)at & 7) + 3 <= 8) {   /* in one step: another thread may run this code */
        volatile LONG64 *q = (volatile LONG64 *)(void *)((ULONG_PTR)at & ~(ULONG_PTR)7); LONG64 was, now;
        do { was = *q; now = was; memcpy((BYTE *)&now + ((ULONG_PTR)at & 7), nop3, 3); } while (InterlockedCompareExchange64(q, now, was) != was);
    } else memcpy(at, nop3, 3);
    FlushInstructionCache(GetCurrentProcess(), at, 3);
    g_sharp_base = base;
    LOG(log_s("sharpen: forced conversation sharpening (Set 0.7) disabled: 3 bytes NOPed at "); log_x((ULONG_PTR)at));
}
