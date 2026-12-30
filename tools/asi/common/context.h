/* Part of kcd_dlss.c: the whole D3D11 context state, from kcd1-shared, with the switch for our own sampler hooks around it. */
#include "../kcd_ctx.h"
#define NCB KCD_NCB
#define REL KCD_REL
#define ctx_release kcd_ctx_release
typedef KcdCtxState CtxState;    /* its field own: g_sc_on at the time of the save */
static int g_sc_raw, g_sc_on;    /* raw: ctx_restore puts bindings back, nothing is exchanged; on: the bound target takes biased samplers */
#if DBG
static int g_sc_wide; 
#define SC_WIDE g_sc_wide         /* debug build, console command `scwide 1`: the rule of 1.1.0, to compare pictures */
#else
#define SC_WIDE 0
#endif
static float g_sc_bias;          /* mip bias in effect this frame (0 = none) */
static int g_dl_good;            /* DLSS has given at least one picture in this session */
static void ctx_save(ID3D11DeviceContext *c, CtxState *s) { kcd_ctx_save(c, s); s->own = g_sc_on; }
static void ctx_restore(ID3D11DeviceContext *c, CtxState *s)
{
    g_sc_raw = 1;   /* our own hooks: put back exactly what was bound */
    kcd_ctx_restore(c, s);
    g_sc_raw = 0; g_sc_on = s->own;
}
