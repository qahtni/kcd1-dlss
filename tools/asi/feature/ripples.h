/* Part of kcd_dlss.c: smooth water ripples: start of the module in water/. */
/* ---- smooth water ripples (water/: one source with the 30 FPS Grass & Water Fix, in kcd1-shared) ----
 * The game steps its ripples every 25 ms and shows each step until the next one; the module shows a blend on every frame. Its search
 * takes a moment, so it runs in a thread. When the standalone mod is there too, the plugin that loads first does the job. */
void water_log(const char *line) { LOG(log_s("water: "); log_s(line)); }
int water_readable(const void *p, SIZE_T n) { return p && readable(p, n); }
static DWORD WINAPI water_thread(LPVOID arg)
{
    BYTE *wh = NULL; int i;
    (void)arg;
    for (i = 0; i < 600 && !(wh = (BYTE *)GetModuleHandleW(L"WHGame.dll")); i++) Sleep(100);
    if (wh && water_start(wh) && g_mac) { char m0[] = "mode 0"; water_command(m0); }
    return 0;
}
static void water_install(void)
{
    HANDLE th;
    if (!g_cfg.ripples) { (void)water_claim(); LOG(log_s("water: SmoothRipples 0: ripples unchanged")); return; }   /* claimed all the same: the Grass & Water Fix next to us would switch them on again */
    if (g_mac) { LOG(log_s("water: not tested on a Mac: ripples unchanged")); return; }   /* readable() accepts Metal's objects there, so the module would run */
    if (!water_claim()) { LOG(log_s("water: the 30 FPS Grass & Water Fix does the ripples already: nothing to do")); return; }
    th = CreateThread(NULL, 0, water_thread, NULL, 0, NULL); if (th) CloseHandle(th);
}
