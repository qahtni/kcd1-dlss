/* Part of kcd_dlss.c: text helpers and the log, from kcd1-shared; what this plugin adds is the line in the game console. */
#include "../kcd_rt.h"
static int g_to_console;   /* set by LOGC: this line is also printed in the game console (ILog, "[KCDDLSS] " prefix) */
static void game_log(const char *line, int len);
#define KCD_LOG_NAME L"KCDDLSS.log"
#define KCD_LOG_ECHO(line, len) do { if (g_to_console) game_log(line, len); g_to_console = 0; } while (0)
#include "../kcd_log_player.h"
/* LOG: KCDDLSS.log only. LOGC: also the game console + kcd.log (0.7.3: the bare minimum: title, mode/preset changes, CreateFeature,
 * failures). DLOG: debug build only (diagnostics). */
#define LOGC(...) do { EnterCriticalSection(&g_log_cs); g_to_console = 1; __VA_ARGS__; log_end(); LeaveCriticalSection(&g_log_cs); } while (0)
#if DBG
#define DLOG(...) LOG(__VA_ARGS__)
#else
#define DLOG(...) do { } while (0)
#endif
