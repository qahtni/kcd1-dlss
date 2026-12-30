#ifndef KCD_CRASH_H
#define KCD_CRASH_H
/* AddVectoredExceptionHandler(1, crash_handler) in DllMain. Needs readable() and kcd_log_player.h (log_w, g_log_cs).
 * KCD_CRASH_SKIP: a condition of the plugin, true while a fault is expected (a read under a guard). */
#ifndef KCD_CRASH_SKIP
#define KCD_CRASH_SKIP 0
#endif
/* Crash line: a first-chance hardware fault (access violation and friends) is logged once with the faulting module and the
 * return addresses on the stack that fall inside a module, so a "the game just closes" report names the place. */
static __attribute__((unused)) const WCHAR *mod_name(ULONG_PTR addr, ULONG_PTR *base, WCHAR *buf, int n)
{
    HMODULE m = NULL; int i, k;
    *base = 0; buf[0] = 0;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)addr, &m) || !m) return NULL;
    *base = (ULONG_PTR)m;
    k = (int)GetModuleFileNameW(m, buf, (DWORD)n); if (k <= 0 || k >= n) return NULL;
    for (i = k - 1; i > 0 && buf[i - 1] != L'\\'; i--) ;
    return buf + i;
}
static LONG CALLBACK crash_handler(EXCEPTION_POINTERS *ep)
{
    static volatile LONG g_crash_n; static ULONG_PTR g_crash_pc[4]; DWORD code; ULONG_PTR pc, base, *sp, v; WCHAR nm[MAX_PATH]; const WCHAR *bn; int i, shown = 0;
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord || KCD_CRASH_SKIP) return EXCEPTION_CONTINUE_SEARCH;
    code = ep->ExceptionRecord->ExceptionCode;
    if (code != 0xC0000005 && code != 0xC000001D && code != 0xC0000094 && code != 0xC0000409 && code != 0xC0000096) return EXCEPTION_CONTINUE_SEARCH;
    /* not a stack overflow: the lines below need more stack than is left then, and the game's own crash report would be lost */
    pc = (ULONG_PTR)ep->ExceptionRecord->ExceptionAddress;
    if (g_crash_n >= 4) return EXCEPTION_CONTINUE_SEARCH;   /* four different places: an early exception that the game catches must not hide the real crash */
    for (i = 0; i < (int)g_crash_n && i < 4; i++) if (g_crash_pc[i] == pc) return EXCEPTION_CONTINUE_SEARCH;
    i = (int)InterlockedIncrement(&g_crash_n) - 1; if (i >= 4) return EXCEPTION_CONTINUE_SEARCH;
    g_crash_pc[i] = pc;
    if (TryEnterCriticalSection(&g_log_cs)) {
        log_s("CRASH (only if the log ends here; the game catches some of these): exception "); log_x(code); log_s(" at "); log_x(pc);
        bn = mod_name(pc, &base, nm, MAX_PATH); if (bn) { log_s(" = "); log_w(bn); log_s("+"); log_x(pc - base); }
        if (code == 0xC0000005 && ep->ExceptionRecord->NumberParameters >= 2) { log_s(ep->ExceptionRecord->ExceptionInformation[0] ? " writing " : " reading "); log_x(ep->ExceptionRecord->ExceptionInformation[1]); }
        log_s("; stack:");
        sp = (ULONG_PTR *)ep->ContextRecord->Rsp;
        for (i = 0; i < 200 && shown < 14; i++) {
            if (!readable((BYTE *)(sp + i), 8)) break;
            v = sp[i];
            if (v < 0x10000 || !readable((BYTE *)v, 1)) continue;
            bn = mod_name(v, &base, nm, MAX_PATH); if (!bn) continue;
            log_s(" "); log_w(bn); log_s("+"); log_x(v - base); shown++;
        }
        log_end(); LeaveCriticalSection(&g_log_cs);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif
