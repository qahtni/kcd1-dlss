#ifndef KCD_INI_SAVE_H
#define KCD_INI_SAVE_H
/* Write one setting back into a "Key = Value" file and leave the rest of it byte for byte as it is. kernel32 only. */
/* The whole file, byte for byte, plus a zero; UTF-16 becomes UTF-8. *n = its length. Free with VirtualFree. NULL: *err says why.
 * To read settings use ini_load() of kcd_ini.h; this one keeps the UTF-8 mark and any zero bytes, so that the file can be written back. */
static __attribute__((unused)) char *ini_bytes(const WCHAR *path, DWORD *n, DWORD *err)
{
    HANDLE h; DWORD size; char *buf; int ok;
    *n = 0; *err = 0;
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { *err = GetLastError(); return NULL; }
    size = GetFileSize(h, NULL);
    if (size > (1u << 20)) { CloseHandle(h); *err = ERROR_FILE_TOO_LARGE; return NULL; }
    buf = VirtualAlloc(NULL, (SIZE_T)size + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);   /* zero-filled */
    ok = buf && ReadFile(h, buf, size, n, NULL) && *n == size;
    if (!ok) { *err = GetLastError(); if (!*err) *err = ERROR_READ_FAULT; if (buf) VirtualFree(buf, 0, MEM_RELEASE); buf = NULL; *n = 0; }
    CloseHandle(h);
    if (buf) {
        if (*n >= 2 && (BYTE)buf[0] == 0xfe && (BYTE)buf[1] == 0xff) { DWORD z; for (z = 0; z + 1 < *n; z += 2) { char t = buf[z]; buf[z] = buf[z + 1]; buf[z + 1] = t; } }   /* "UTF-16 BE": turned round, then like the other */
    }
    if (buf && *n > 2 && (BYTE)buf[0] == 0xff && (BYTE)buf[1] == 0xfe) {   /* saved as "Unicode" (Notepad, or > in PowerShell 5): read as UTF-8 */
        const WCHAR *t = (const WCHAR *)(const void *)(buf + 2); int c = (int)((*n - 2) / 2), k = WideCharToMultiByte(CP_UTF8, 0, t, c, NULL, 0, NULL, NULL);
        char *u = k > 0 ? VirtualAlloc(NULL, (SIZE_T)k + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE) : NULL;
        if (u) { *n = (DWORD)WideCharToMultiByte(CP_UTF8, 0, t, c, u, k, NULL, NULL); VirtualFree(buf, 0, MEM_RELEASE); buf = u; }
    }
    return buf;
}
static __attribute__((unused)) int key_at(const char *buf, int k, const char *key)   /* "Key" at buf[k], case-insensitive, followed by space, tab or '=' */
{
    int j; for (j = 0; key[j]; j++) { char c = buf[k + j]; if (c >= 'A' && c <= 'Z') c = (char)(c + 32); if (c != key[j]) return 0; }
    return buf[k + j] == ' ' || buf[k + j] == '=' || buf[k + j] == '\t';
}
enum { INI_SAVED, INI_NOT_READ, INI_NOT_WRITTEN };
/* Set "key = value" (lkey: the key in lower case, value: at most 200 characters). The first line with the key is replaced, else one is added.
 * tmp: a second path in the same folder. The new file is written there and swapped in: a crash or a full disk leaves the old settings, not
 * half of them. A file that cannot be read is never written (*err says why). */
static __attribute__((unused)) int ini_set(const WCHAR *path, const WCHAR *tmp, const char *key, const char *lkey, const char *name, DWORD *err)
{
    HANDLE h; DWORD n = 0, w = 0; int i = 0, o = 0, done = 0, ok, j; char *buf, *out; const char *t;
    buf = ini_bytes(path, &n, err);
    if (!buf && *err != ERROR_FILE_NOT_FOUND) return INI_NOT_READ;
    out = VirtualAlloc(NULL, (SIZE_T)n + 256, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!out) { if (buf) VirtualFree(buf, 0, MEM_RELEASE); return INI_NOT_WRITTEN; }
    while (i < (int)n) {
        int ls = i, k = i, e; if (!i && n >= 3 && (BYTE)buf[0] == 0xef && (BYTE)buf[1] == 0xbb && (BYTE)buf[2] == 0xbf) { while (i < 3) out[o++] = buf[i++]; ls = k = 3; }   /* byte order mark: stays in front */
        while (buf[k] == ' ' || buf[k] == '\t') k++;
        e = ls; while (e < (int)n && buf[e] != '\n') e++;                     /* e = end of line (at '\n' or n) */
        if (!done && key_at(buf, k, lkey)) {
            t = key; while (*t) out[o++] = *t++; out[o++] = ' '; out[o++] = '='; out[o++] = ' '; for (j = 0; name[j]; j++) out[o++] = name[j];
            /* a comment behind the old value stays */
            for (j = k; j < e && buf[j] != '='; j++) ;
            for (j++; j < e && !((buf[j] == ';' || buf[j] == '#') && (buf[j - 1] == ' ' || buf[j - 1] == '\t')); j++) ;
            if (j < e) { while (buf[j - 1] == ' ' || buf[j - 1] == '\t') j--; for (; j < e; j++) out[o++] = buf[j]; }
            else if (e > ls && buf[e - 1] == '\r') out[o++] = '\r';
            done = 1;
        } else for (j = ls; j < e; j++) out[o++] = buf[j];
        if (e < (int)n) out[o++] = '\n';
        i = e + 1;
    }
    if (!done) { t = key; if (o && out[o - 1] != '\n') { out[o++] = '\r'; out[o++] = '\n'; } while (*t) out[o++] = *t++; out[o++] = ' '; out[o++] = '='; out[o++] = ' '; for (j = 0; name[j]; j++) out[o++] = name[j]; out[o++] = '\r'; out[o++] = '\n'; }
    /* a new file, then swapped in: a crash or a full disk leaves the old settings, not half of them */
    h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    ok = h != INVALID_HANDLE_VALUE;
    if (ok) { ok = WriteFile(h, out, (DWORD)o, &w, NULL) && w == (DWORD)o && FlushFileBuffers(h); CloseHandle(h); if (ok) ok = MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH); if (!ok) DeleteFileW(tmp); }
    if (buf) VirtualFree(buf, 0, MEM_RELEASE);
    VirtualFree(out, 0, MEM_RELEASE);
    return ok ? INI_SAVED : INI_NOT_WRITTEN;
}
#endif
