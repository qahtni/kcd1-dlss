#ifndef KCD_DLLNOTE_H
#define KCD_DLLNOTE_H
/* Hear about WHGame.dll while it is being loaded, before any game code runs (optional ntdll call). */
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } USTR;
typedef struct { ULONG Flags; const USTR *FullDllName; const USTR *BaseDllName; PVOID DllBase; ULONG SizeOfImage; } DLL_NOTE;   /* reason 1 = loaded, 2 = unloaded */
typedef VOID (CALLBACK *DLL_NOTE_FN)(ULONG reason, const DLL_NOTE *data, PVOID ctx);
typedef LONG (NTAPI *REGISTER_FN)(ULONG flags, DLL_NOTE_FN fn, PVOID ctx, PVOID *cookie);
#include "kcd_whgame.h"   /* is_whgame(d->BaseDllName) */
/* 1 = fn will be called for every DLL loaded or unloaded from now on. */
static int dll_notify(DLL_NOTE_FN fn)
{
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll"); PVOID cookie = NULL;
    REGISTER_FN reg = ntdll ? (REGISTER_FN)(void *)GetProcAddress(ntdll, "LdrRegisterDllNotification") : NULL;
    return reg && reg(0, fn, NULL, &cookie) == 0;
}
#endif
