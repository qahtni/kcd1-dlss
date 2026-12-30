#ifndef KCD_LOG_NUM_H
#define KCD_LOG_NUM_H
/* Signed and decimal numbers for the common line buffer. Include after kcd_log.h. */
static __attribute__((unused)) void log_i(int v)
{
    ULONGLONG u = v < 0 ? (ULONGLONG)-(INT64)v : (ULONGLONG)v;
    if (v < 0) log_s("-");
    log_u(u);
}
/* four digits after the point, cut off, not rounded */
static __attribute__((unused)) void log_f(float v)
{
    ULONGLONG ip; int fr;
    if (v != v) { log_s("nan"); return; }
    if (v < 0) { log_s("-"); v = -v; }
    if (v > 1e15f) { log_s("big"); return; }
    ip = (ULONGLONG)v; fr = (int)((v - (float)ip) * 10000.0f);
    log_u(ip); log_s("."); log_u((ULONGLONG)(fr / 1000)); log_u((ULONGLONG)(fr / 100 % 10)); log_u((ULONGLONG)(fr / 10 % 10)); log_u((ULONGLONG)(fr % 10));
}
#endif
