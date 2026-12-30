#ifndef KCD_LOG_PLAYER_H
#define KCD_LOG_PLAYER_H
/* The log a player posts: next to the plugin under the plugin's own name, in %TEMP% when that folder cannot be written. Every line has the time;
 * the log of the run before stays as NAME.prev.log. log_w() hides the player's name in paths. No C runtime.
 * Define KCD_LOG_NAME (L"KCDExample.log", the name in %TEMP%) before including, and if wanted KCD_LOG_ECHO(line, len), which gets every
 * finished line. Call InitializeCriticalSection(&g_log_cs) and log_init(self) first. g_log_open = 1 before the first line adds to the old file. */
#include "kcd_str.h"
static WCHAR g_log_path[MAX_PATH + 8];
static WCHAR g_log_prev[MAX_PATH + 16];   /* the previous run's log, for crashes */
static WCHAR g_dir[MAX_PATH + 8];          /* folder of the plugin, no trailing slash */
static int g_log_open;
static int g_log_temp;   /* the log went to %TEMP% because the plugin folder is not writable */
static char g_line[600];
static DWORD g_len;
static CRITICAL_SECTION g_log_cs;
#ifndef KCD_LOG_ECHO
#define KCD_LOG_ECHO(line, len) ((void)0)
#endif
#include "kcd_log.h"
#include "kcd_log_num.h"
static int path_user(const WCHAR *s)   /* s is at "\\Users\\", "\\home\\" or "\\run\\media\\" (the last two: Wine's Z:): length of that part, the next one is somebody's name */
{
    static const char *const d[3] = { "/users/", "/home/", "/run/media/" }; int i, j;
    for (i = 0; i < 3; i++) {
        for (j = 0; d[i][j]; j++) { WCHAR c = s[j]; if (c == '\\') c = '/'; else if (c >= 'A' && c <= 'Z') c += 32; if (c != (WCHAR)d[i][j]) break; }
        if (!d[i][j]) return j;
    }
    return 0;
}
static void log_w(const WCHAR *s)   /* players post this log: the name in "C:\Users\NAME" becomes * */
{
    int k = 0, n;
    while (*s && g_len < sizeof g_line - 2) {
        if (!k && (*s == '\\' || *s == '/') && (n = path_user(s)) != 0) k = n;
        g_line[g_len++] = (*s < 128) ? (char)*s : '?'; s++;
        if (k && !--k && *s) { while (*s && *s != '\\' && *s != '/') s++; if (g_len < sizeof g_line - 2) g_line[g_len++] = '*'; }
    }
}
static void log_end(void)
{
    HANDLE h; DWORD w;
    g_line[g_len++] = '\r'; g_line[g_len++] = '\n';
    if (g_log_path[0]) {
        if (!g_log_open) {
            int k = 0, dot = -1;
            while (g_log_path[k] && k < MAX_PATH) { g_log_prev[k] = g_log_path[k]; if (g_log_path[k] == L'.') dot = k; k++; }
            if (dot < 0) dot = k;
            { const WCHAR *ext = L".prev.log"; int j = 0; while (ext[j]) g_log_prev[dot + j] = ext[j], j++; g_log_prev[dot + j] = 0; }
            MoveFileExW(g_log_path, g_log_prev, MOVEFILE_REPLACE_EXISTING);
        }
        h = CreateFileW(g_log_path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                        g_log_open ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE && !g_log_open && !g_log_temp) {   /* 0.8.1: the folder is not writable -> %TEMP% */
            DWORD tn = GetTempPathW(MAX_PATH - 16, g_log_path);
            g_log_temp = 1;
            if (tn && tn < MAX_PATH - 16) { wcat(g_log_path, MAX_PATH, KCD_LOG_NAME); h = CreateFileW(g_log_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); }
            else g_log_path[0] = 0;
        }
        if (h != INVALID_HANDLE_VALUE) {
            g_log_open = 1;
            SetFilePointer(h, 0, NULL, FILE_END);
            { SYSTEMTIME t; char at[13]; GetLocalTime(&t);
              at[0] = (char)('0' + t.wHour / 10); at[1] = (char)('0' + t.wHour % 10); at[2] = at[5] = ':'; at[3] = (char)('0' + t.wMinute / 10); at[4] = (char)('0' + t.wMinute % 10);
              at[6] = (char)('0' + t.wSecond / 10); at[7] = (char)('0' + t.wSecond % 10); at[8] = '.'; at[9] = (char)('0' + t.wMilliseconds / 100); at[10] = (char)('0' + t.wMilliseconds / 10 % 10); at[11] = (char)('0' + t.wMilliseconds % 10); at[12] = ' ';
              WriteFile(h, at, sizeof at, &w, NULL); }
            WriteFile(h, g_line, g_len, &w, NULL);
            CloseHandle(h);
        }
    }
    KCD_LOG_ECHO(g_line, g_len - 2);
    g_len = 0;
}
static void log_init(HINSTANCE self)
{
    DWORD n = GetModuleFileNameW(self, g_log_path, MAX_PATH), i, slash = 0;
    if (!n || n >= MAX_PATH) { g_log_path[0] = 0; return; }
    for (i = 0; i < n; i++) if (g_log_path[i] == L'\\' || g_log_path[i] == L'/') slash = i;
    memcpy(g_dir, g_log_path, slash * sizeof(WCHAR)); g_dir[slash] = 0;
    for (i = n; i > slash; i--) if (g_log_path[i - 1] == L'.') { n = i - 1; break; }
    g_log_path[n] = L'.'; g_log_path[n + 1] = L'l'; g_log_path[n + 2] = L'o'; g_log_path[n + 3] = L'g'; g_log_path[n + 4] = 0;
}
#define LOG(...) do { EnterCriticalSection(&g_log_cs); __VA_ARGS__; log_end(); LeaveCriticalSection(&g_log_cs); } while (0)
#endif
