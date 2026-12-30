#ifndef KCD_GRASS_H
#define KCD_GRASS_H
/* The grass fix as one shared source: 30 FPS Grass & Water Fix and Native DLSS Support (which has it built in) include it.
 *
 * The game simulates grass in fixed 35 ms steps and holds the pose in between, so grass moves at
 * about 28.6 updates per second at any frame rate. This adds a small piece of code after the
 * simulation that shifts each grass point back along its speed by the time still missing to the next
 * step. The drawn pose then moves every frame; the simulation itself is unchanged.
 *
 * Call grass_patch() with the address of WHGame.dll, best while it is being loaded; set g_grass_base = NULL when it is unloaded.
 * The plugin provides LOG, log_s, log_u, log_x, memcpy, same, readable and alloc_near, and may define before the include
 *   GRASS_OTHER    who else may have done it already (text for the log)
 *   GRASS_LOG_BAD  a LOG that also tells the player, for the cases where the grass stays unfixed
 */
#include "sig.h"        /* grass_sig.h: search pattern and the new code, from tools/gen_grass_sig.py */
#include "kcd_scan.h"
#include "kcd_jump.h"
#ifndef GRASS_OTHER
#define GRASS_OTHER "another mod"
#endif
#ifndef GRASS_LOG_BAD
#define GRASS_LOG_BAD LOG
#endif

static BYTE *g_grass_base;

static void grass_patch(BYTE *base)
{
    IMAGE_NT_HEADERS64 *nt; const char *why;
    BYTE *hit, *hook, *code, jmp[HOOK_LEN] = {0xE9, 0, 0, 0, 0, 0x0F, 0x1F, 0x44, 0x00, 0x00};   /* jmp to the new code + a 5-byte nop */
    DWORD old; int hits;

    if (!base || base == g_grass_base) return;
    LOG(log_s("WHGame.dll at "); log_x((ULONG_PTR)base));
    if (!(nt = pe64(base, &why))) { GRASS_LOG_BAD(log_s("grass: "); log_s(why); log_s(": grass unchanged")); return; }
    hits = scan_code(base, nt, SIG_PRE, SIG_PRE_MASK, SIG_PRE_LEN, SIG_PRE_LEN + HOOK_LEN + SIG_POST_LEN, &hit);
    if (hits != 1) {
        LOG(log_s("grass: code found "); log_u((ULONGLONG)hits); log_s(" times (need exactly 1): unsupported game version, grass unchanged")); return;
    }
    hook = hit + SIG_PRE_LEN;
    if (!same(hook + HOOK_LEN, SIG_POST, SIG_POST_LEN)) {
        GRASS_LOG_BAD(log_s("grass: code after the grass loop differs: unsupported game version, grass unchanged")); return;
    }
    if (!same(hook, HOOK_ORIG, HOOK_LEN)) {
        if (hook[0] == 0xE9 && hook[5] == 0x0F && hook[6] == 0x1F && hook[7] == 0x44 && hook[8] == 0 && hook[9] == 0)
            LOG(log_s("grass: already fixed (by " GRASS_OTHER " or a patched WHGame.dll): nothing to do"));
        else
            GRASS_LOG_BAD(log_s("grass: loop already changed by something else: grass unchanged"));
        return;
    }
    code = alloc_near(hook);
    if (!code) { GRASS_LOG_BAD(log_s("grass: no free memory near WHGame.dll: grass unchanged")); return; }
    memcpy(code, CAVE, CAVE_LEN);
    memcpy(code, hit, 7);   /* mov rax,[rbp+root index]: the same instruction as at the start of the pattern, with this build's stack slot */
    if (!jump_set(code + CAVE_TAIL_OFF, hook + HOOK_LEN)) { VirtualFree(code, 0, MEM_RELEASE); GRASS_LOG_BAD(log_s("grass: new code out of jump range: grass unchanged")); return; }
    if (!VirtualProtect(code, 0x1000, PAGE_EXECUTE_READ, &old)) { VirtualFree(code, 0, MEM_RELEASE); GRASS_LOG_BAD(log_s("grass: cannot make the new code executable: grass unchanged")); return; }
    FlushInstructionCache(GetCurrentProcess(), code, CAVE_LEN);
    put32(jmp + 1, (INT64)(ULONG_PTR)code - (INT64)(ULONG_PTR)(hook + 5));
    if (!code_write(hook, jmp, HOOK_LEN)) { VirtualFree(code, 0, MEM_RELEASE); GRASS_LOG_BAD(log_s("grass: cannot write to WHGame.dll's code: grass unchanged")); return; }
    g_grass_base = base;
    LOG(log_s("grass fix applied: hook at WHGame.dll+"); log_x((ULONG_PTR)(hook - base)); log_s(", new code at "); log_x((ULONG_PTR)code));
}
#endif
