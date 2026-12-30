#ifndef KCD_PLUGIN_H
#define KCD_PLUGIN_H
/* What every plugin does in DllMain, kernel32 only. The folder of the plugin: plugin_dir() in kcd_files.h. */
/* The plugin stays loaded until the game ends (fn: any function of it). */
static __attribute__((unused)) void plugin_pin(void *fn)
{
    HMODULE pin;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)fn, &pin);
}
/* A second copy in another folder would patch over the first one: 1 = this is the first copy in this process, 0 = do nothing.
 * name: the mod's own name, at most 60 characters. It stays taken until the game ends. */
static __attribute__((unused)) int plugin_first(const WCHAR *name)
{
    static const WCHAR local[] = L"Local\\"; WCHAR one[96], t[12], *o = one; const WCHAR *q; DWORD id = GetCurrentProcessId(); int i = 0;
    for (q = local; *q; ) *o++ = *q++;
    for (q = name; *q && o < one + 70; ) *o++ = *q++;
    *o++ = L'_';
    do t[i++] = (WCHAR)(L'0' + id % 10); while (id /= 10);
    while (i) *o++ = t[--i];
    *o = 0;
    return !CreateMutexW(NULL, FALSE, one) || GetLastError() != ERROR_ALREADY_EXISTS;
}
#endif
