#ifndef KCD_LE32_H
#define KCD_LE32_H
/* Write the low 32 bits at an unaligned address. */
static void put32(BYTE *p, INT64 v) { p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); p[2] = (BYTE)(v >> 16); p[3] = (BYTE)(v >> 24); }
#endif
