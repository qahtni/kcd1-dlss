#ifndef KCD_STR_H
#define KCD_STR_H
/* Small text helpers for plugins without the C runtime. */
static __attribute__((unused)) int streq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static __attribute__((unused)) int strieq_w(const WCHAR *a, const WCHAR *b)
{
    for (;; a++, b++) {
        WCHAR x = *a, y = *b;
        if (x >= L'A' && x <= L'Z') x += 32;
        if (y >= L'A' && y <= L'Z') y += 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
}
static __attribute__((unused)) DWORD wlen(const WCHAR *s) { DWORD n = 0; while (s[n]) n++; return n; }
static __attribute__((unused)) void wcat(WCHAR *d, DWORD cap, const WCHAR *s) { DWORD n = wlen(d); while (*s && n < cap - 1) d[n++] = *s++; d[n] = 0; }
static __attribute__((unused)) int ci_eq(const char *a, const char *b)   /* case-insensitive key compare, b is the lowercase key */
{
    for (; *a && *b; a++, b++) { char c = *a; if (c >= 'A' && c <= 'Z') c += 32; if (c != *b) return 0; }
    return *a == 0 && *b == 0;
}
#endif
