/* Part of kcd_dlss.c: wait for WHGame.dll, crash line, only one copy of the plugin; all from kcd1-shared. */
#include "../kcd_dllnote.h"
#include "../kcd_plugin.h"
#define KCD_CRASH_SKIP g_probing
#include "../kcd_crash.h"
static VOID CALLBACK on_dll(ULONG reason, const DLL_NOTE *d, PVOID ctx)
{
    (void)ctx;
    if (!d || !is_whgame(d->BaseDllName)) return;
    if (reason == 1) hook_whgame((BYTE *)d->DllBase);
    else if (reason == 2) { if ((BYTE *)d->DllBase == g_hooked_base) g_hooked_base = NULL; if ((BYTE *)d->DllBase == g_grass_base) g_grass_base = NULL; }
}
