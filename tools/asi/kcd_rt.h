#ifndef KCD_RT_H
#define KCD_RT_H
/* The two functions the compiler may call by itself in a plugin built without the C runtime. Not static: include it in ONE source
 * file of the plugin only, after <windows.h>. */
void *memcpy(void *d, const void *s, size_t n) { BYTE *a = d; const BYTE *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, size_t n) { BYTE *a = d; while (n--) *a++ = (BYTE)c; return d; }
#endif
