#ifndef KCD_SAME_H
#define KCD_SAME_H
/* 1 = the n bytes are equal. */
static int same(const void *a, const void *b, SIZE_T n) { const BYTE *x = a, *y = b; while (n--) if (*x++ != *y++) return 0; return 1; }
#endif
