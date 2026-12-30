#ifndef KCD_WHGAME_H
#define KCD_WHGAME_H
/* Match the loader notification name without relying on null termination. */
static int is_whgame(const USTR *n)
{
    static const WCHAR want[] = L"whgame.dll"; USHORT i, len;
    if (!n || !n->Buffer) return 0;
    len = n->Length / sizeof(WCHAR);
    if (len != 10) return 0;
    for (i = 0; i < len; i++) {
        WCHAR c = n->Buffer[i];
        if (c >= L'A' && c <= L'Z') c = (WCHAR)(c + 32);
        if (c != want[i]) return 0;
    }
    return 1;
}
#endif
