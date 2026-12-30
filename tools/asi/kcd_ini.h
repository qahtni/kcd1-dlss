#ifndef KCD_INI_H
#define KCD_INI_H
/* Read a "Key = Value" file. kernel32 only; needs memcpy (kcd_rt.h). Reader and parser are separate:
 *     DWORD err; char *text = ini_load(path, &err), *p = text, *k, *v;
 *     while (p && ini_next(&p, &k, &v)) if (ini_is(k, "Rate")) rate = ini_num(v, rate);
 *     ini_free(text);
 * A key written twice is returned twice; which one counts is up to the mod. Empty and odd values keep the default. */

/* The whole file as text with a zero at the end, whichever way Notepad or PowerShell saved it (UTF-16 and a UTF-8 mark are handled).
 * NULL: *err says why (ERROR_FILE_NOT_FOUND = there is none). */
static __attribute__((unused)) char *ini_load(const WCHAR *path, DWORD *err)
{
    HANDLE h; DWORD size, n = 0, i; char *buf, *u; int c, k, ok;
    *err = 0;
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { *err = GetLastError(); return NULL; }
    size = GetFileSize(h, NULL);
    if (size > (1u << 20)) { CloseHandle(h); *err = ERROR_FILE_TOO_LARGE; return NULL; }
    buf = VirtualAlloc(NULL, (SIZE_T)size + 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);   /* zero-filled */
    ok = buf && ReadFile(h, buf, size, &n, NULL) && n == size;
    if (!ok) { *err = GetLastError(); if (!*err) *err = ERROR_READ_FAULT; }
    CloseHandle(h);
    if (!ok) { if (buf) VirtualFree(buf, 0, MEM_RELEASE); return NULL; }
    if (n >= 2 && (BYTE)buf[0] == 0xfe && (BYTE)buf[1] == 0xff) { DWORD z; for (z = 0; z + 1 < n; z += 2) { char t = buf[z]; buf[z] = buf[z + 1]; buf[z + 1] = t; } }   /* "UTF-16 BE": turned round, then like the other */
    if (n >= 2 && (BYTE)buf[0] == 0xff && (BYTE)buf[1] == 0xfe) {
        c = (int)((n - 2) / 2); k = c ? WideCharToMultiByte(CP_UTF8, 0, (const WCHAR *)(const void *)(buf + 2), c, NULL, 0, NULL, NULL) : 0;
        u = VirtualAlloc(NULL, (SIZE_T)k + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (u && k) WideCharToMultiByte(CP_UTF8, 0, (const WCHAR *)(const void *)(buf + 2), c, u, k, NULL, NULL);
        if (!u) *err = ERROR_NOT_ENOUGH_MEMORY;
        VirtualFree(buf, 0, MEM_RELEASE); return u;
    }
    if (n >= 3 && (BYTE)buf[0] == 0xef && (BYTE)buf[1] == 0xbb && (BYTE)buf[2] == 0xbf) { for (i = 3; i <= n; i++) buf[i - 3] = buf[i]; }
    return buf;
}
static __attribute__((unused)) void ini_free(char *text) { if (text) VirtualFree(text, 0, MEM_RELEASE); }

/* The next setting; the text is cut up in place. Comments (; #), [sections] and lines without "=" are skipped.
 * *key and *val have no blanks around them; a comment behind the value stays in *val. 0 = end of the text. */
static __attribute__((unused)) int ini_next(char **text, char **key, char **val)
{
    char *p = *text, *e, *q, *k;
    while (*p) {
        for (e = p; *e && *e != '\r' && *e != '\n'; e++) ;
        k = p; p = e; while (*p == '\r' || *p == '\n') p++;
        *e = 0;
        while (*k == ' ' || *k == '\t') k++;
        if (!*k || *k == ';' || *k == '#' || *k == '[') continue;
        for (q = k; *q && *q != '='; q++) ;
        if (!*q) continue;
        *key = k; *val = q + 1;
        while (q > k && (q[-1] == ' ' || q[-1] == '\t')) q--;
        *q = 0;
        while (**val == ' ' || **val == '\t') ++*val;
        while (e > *val && (e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
        *text = p; return 1;
    }
    *text = p; return 0;
}
static char ini_low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static __attribute__((unused)) int ini_is(const char *key, const char *name)
{
    while (*key && ini_low(*key) == ini_low(*name)) { key++; name++; }
    return ini_low(*key) == ini_low(*name);
}
/* A number at the start of v; leading blanks are allowed, anything behind it is ignored. A decimal comma counts like a point. No number: def. */
static __attribute__((unused)) float ini_num(const char *v, float def)
{
    float sign = 1, whole = 0, step = 1; int digits = 0;
    while (*v == ' ' || *v == '\t') v++;
    if (*v == '-') { sign = -1; v++; } else if (*v == '+') v++;
    for (; *v >= '0' && *v <= '9'; digits++) whole = whole * 10 + (float)(*v++ - '0');
    if (*v == '.' || (*v == ',' && v[1] >= '0' && v[1] <= '9')) for (v++; *v >= '0' && *v <= '9'; digits++) { step *= 0.1f; whole += step * (float)(*v++ - '0'); }
    return digits ? sign * whole : def;
}
/* The same, and also On, Yes, True = 1 and Off, No, False = 0. */
static __attribute__((unused)) float ini_switch(const char *v, float def)
{
    static const struct { char word[6]; float is; } W[6] = { { "on", 1 }, { "yes", 1 }, { "true", 1 }, { "off", 0 }, { "no", 0 }, { "false", 0 } };
    int i, k;
    while (*v == ' ' || *v == '\t') v++;
    for (i = 0; i < 6; i++) {
        for (k = 0; W[i].word[k] && ini_low(v[k]) == W[i].word[k]; k++) ;
        if (!W[i].word[k] && (!v[k] || v[k] == ' ' || v[k] == '\t' || v[k] == ';' || v[k] == '\r' || v[k] == '\n')) return W[i].is;
    }
    return ini_num(v, def);
}
#endif
