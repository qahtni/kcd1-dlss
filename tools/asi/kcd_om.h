#ifndef KCD_OM_H
#define KCD_OM_H
/* KCD uses D3D11 feature level 11.0. The output merger has eight slots
 * shared by render targets and pixel UAVs. Keep holes and UAV counters.
 * Pass the original vtable when a plugin intercepts the context itself.
 * save owns one COM reference per non-null view until release. */
#include <d3d11.h>
typedef struct {
    ID3D11RenderTargetView *rtv[8];
    ID3D11DepthStencilView *dsv;
    UINT nrt, nuav;
    ID3D11UnorderedAccessView *uav[8]; /* relative to nrt */
} KcdOmState;

static inline void kcd_om_save(const ID3D11DeviceContextVtbl *v, ID3D11DeviceContext *ctx, KcdOmState *s)
{
    memset(s, 0, sizeof *s);
    v->OMGetRenderTargets(ctx, 8, s->rtv, &s->dsv);
    s->nrt = 8;
    while (s->nrt && !s->rtv[s->nrt - 1]) --s->nrt;
    if (s->nrt < 8) {
        s->nuav = 8 - s->nrt;
        v->OMGetRenderTargetsAndUnorderedAccessViews(ctx, 0, NULL, NULL, s->nrt, s->nuav, s->uav);
        while (s->nuav && !s->uav[s->nuav - 1]) --s->nuav;
    }
}

static inline void kcd_om_restore(const ID3D11DeviceContextVtbl *v, ID3D11DeviceContext *ctx, const KcdOmState *s)
{
    static const UINT keep[8] = { ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u };
    if (s->nuav)
        v->OMSetRenderTargetsAndUnorderedAccessViews(ctx, s->nrt, s->rtv, s->dsv,
                                                     s->nrt, s->nuav, s->uav, keep);
    else
        v->OMSetRenderTargets(ctx, 8, s->rtv, s->dsv);
}

static inline void kcd_om_release(KcdOmState *s)
{
    for (UINT i = 0; i < 8; ++i) {
        if (s->rtv[i]) ID3D11RenderTargetView_Release(s->rtv[i]);
        if (s->uav[i]) ID3D11UnorderedAccessView_Release(s->uav[i]);
    }
    if (s->dsv) ID3D11DepthStencilView_Release(s->dsv);
    memset(s, 0, sizeof *s);
}
#endif
