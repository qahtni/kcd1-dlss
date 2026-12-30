#ifndef KCD_LOG_H
#define KCD_LOG_H
/* Include after declaring the plugin-local g_line and g_len. Leave two bytes for CRLF. */
static void log_s(const char *s) { while (*s && g_len < sizeof g_line - 2) g_line[g_len++] = *s++; }
static void log_u(ULONGLONG v) { char t[24]; int i = 0; do { t[i++] = (char)('0' + v % 10); v /= 10; } while (v); while (i && g_len < sizeof g_line - 2) g_line[g_len++] = t[--i]; }
static void log_x(ULONG_PTR v) { char t[16]; int i = 0; do { t[i++] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v); log_s("0x"); while (i && g_len < sizeof g_line - 2) g_line[g_len++] = t[--i]; }
#endif
