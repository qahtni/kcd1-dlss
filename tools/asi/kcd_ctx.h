#ifndef KCD_CTX_H
#define KCD_CTX_H
/* Save and restore everything a plugin can change on a D3D11 context. The game remembers what it bound and does not bind it
 * again, so whatever a plugin leaves changed shows up as wrong colours for a frame. Needs memset and COBJMACROS.
 * save owns one COM reference per object, restore gives them back; without a restore call release on every way out.
 * The calls go through the context's own table: a plugin that hooks it has to let its hooks pass meanwhile. */
#define KCD_REL(p) do { if (p) { IUnknown_Release((IUnknown *)(p)); (p) = NULL; } } while (0)
#define KCD_NSRV 32
#define KCD_NCB 14
#define KCD_NSS 16
typedef struct { ID3D11ShaderResourceView *srv[KCD_NSRV]; ID3D11Buffer *cb[KCD_NCB]; ID3D11SamplerState *ss[KCD_NSS]; } KcdStageState;
#include "kcd_om.h"
typedef struct {
    KcdOmState om;
    UINT nvp; D3D11_VIEWPORT vp[16]; UINT nsc; D3D11_RECT sc[16];
    KcdStageState vs_st, hs_st, ds_st, gs_st, ps_st, cs_st;
    ID3D11UnorderedAccessView *cs_uav[8];
    ID3D11ComputeShader *cs; ID3D11PixelShader *ps; ID3D11VertexShader *vs; ID3D11GeometryShader *gs; ID3D11HullShader *hs; ID3D11DomainShader *ds;
    ID3D11Buffer *vb[16], *ib; UINT vb_stride[16], vb_off[16], ib_off; DXGI_FORMAT ib_fmt;
    ID3D11BlendState *bs; FLOAT bf[4]; UINT smask; ID3D11DepthStencilState *dss; UINT sref; ID3D11RasterizerState *rs;
    ID3D11InputLayout *il; D3D11_PRIMITIVE_TOPOLOGY topo; ID3D11Predicate *pred; BOOL pred_val;
    int own;   /* for the plugin: 0 after save, not used here */
} KcdCtxState;
#define KCD_STAGE_GET(C, S, st) do { ID3D11DeviceContext_##S##GetShaderResources(C, 0, KCD_NSRV, (st)->srv); ID3D11DeviceContext_##S##GetConstantBuffers(C, 0, KCD_NCB, (st)->cb); ID3D11DeviceContext_##S##GetSamplers(C, 0, KCD_NSS, (st)->ss); } while (0)
#define KCD_STAGE_SET(C, S, st) do { ID3D11DeviceContext_##S##SetShaderResources(C, 0, KCD_NSRV, (st)->srv); ID3D11DeviceContext_##S##SetConstantBuffers(C, 0, KCD_NCB, (st)->cb); ID3D11DeviceContext_##S##SetSamplers(C, 0, KCD_NSS, (st)->ss); } while (0)
static void kcd_stage_release(KcdStageState *st)
{
    int i;
    for (i = 0; i < KCD_NSRV; i++) KCD_REL(st->srv[i]);
    for (i = 0; i < KCD_NCB; i++) KCD_REL(st->cb[i]);
    for (i = 0; i < KCD_NSS; i++) KCD_REL(st->ss[i]);
}
static void kcd_ctx_save(ID3D11DeviceContext *c, KcdCtxState *s)
{
    memset(s, 0, sizeof *s);
    kcd_om_save(c->lpVtbl, c, &s->om);
    s->nvp = 16; ID3D11DeviceContext_RSGetViewports(c, &s->nvp, s->vp);
    s->nsc = 16; ID3D11DeviceContext_RSGetScissorRects(c, &s->nsc, s->sc);
    KCD_STAGE_GET(c, VS, &s->vs_st); KCD_STAGE_GET(c, HS, &s->hs_st); KCD_STAGE_GET(c, DS, &s->ds_st);
    KCD_STAGE_GET(c, GS, &s->gs_st); KCD_STAGE_GET(c, PS, &s->ps_st); KCD_STAGE_GET(c, CS, &s->cs_st);
    ID3D11DeviceContext_CSGetUnorderedAccessViews(c, 0, 8, s->cs_uav);
    ID3D11DeviceContext_CSGetShader(c, &s->cs, NULL, NULL);
    ID3D11DeviceContext_PSGetShader(c, &s->ps, NULL, NULL);
    ID3D11DeviceContext_VSGetShader(c, &s->vs, NULL, NULL);
    ID3D11DeviceContext_GSGetShader(c, &s->gs, NULL, NULL);
    ID3D11DeviceContext_HSGetShader(c, &s->hs, NULL, NULL);
    ID3D11DeviceContext_DSGetShader(c, &s->ds, NULL, NULL);
    ID3D11DeviceContext_IAGetVertexBuffers(c, 0, 16, s->vb, s->vb_stride, s->vb_off);
    ID3D11DeviceContext_IAGetIndexBuffer(c, &s->ib, &s->ib_fmt, &s->ib_off);
    ID3D11DeviceContext_OMGetBlendState(c, &s->bs, s->bf, &s->smask);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &s->dss, &s->sref);
    ID3D11DeviceContext_RSGetState(c, &s->rs);
    ID3D11DeviceContext_IAGetInputLayout(c, &s->il);
    ID3D11DeviceContext_IAGetPrimitiveTopology(c, &s->topo);
    ID3D11DeviceContext_GetPredication(c, &s->pred, &s->pred_val);
}
static void kcd_ctx_release(KcdCtxState *s)
{
    int i;
    kcd_om_release(&s->om);
    for (i = 0; i < 8; i++) KCD_REL(s->cs_uav[i]);
    for (i = 0; i < 16; i++) KCD_REL(s->vb[i]);
    kcd_stage_release(&s->vs_st); kcd_stage_release(&s->hs_st); kcd_stage_release(&s->ds_st); kcd_stage_release(&s->gs_st); kcd_stage_release(&s->ps_st); kcd_stage_release(&s->cs_st);
    KCD_REL(s->cs); KCD_REL(s->ps); KCD_REL(s->vs); KCD_REL(s->gs); KCD_REL(s->hs); KCD_REL(s->ds); KCD_REL(s->ib);
    KCD_REL(s->bs); KCD_REL(s->dss); KCD_REL(s->rs); KCD_REL(s->il); KCD_REL(s->pred);
}
static void kcd_ctx_restore(ID3D11DeviceContext *c, KcdCtxState *s)
{
    /* unbind everything first so that no resource is bound as input and output at the same time while rebinding */
    { ID3D11UnorderedAccessView *nul[8] = { 0 }; ID3D11RenderTargetView *nrt[8] = { 0 };
      ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 8, nul, NULL); ID3D11DeviceContext_OMSetRenderTargets(c, 8, nrt, NULL); }
    ID3D11DeviceContext_CSSetShader(c, s->cs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, s->ps, NULL, 0);
    ID3D11DeviceContext_VSSetShader(c, s->vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, s->gs, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, s->hs, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, s->ds, NULL, 0);
    KCD_STAGE_SET(c, VS, &s->vs_st); KCD_STAGE_SET(c, HS, &s->hs_st); KCD_STAGE_SET(c, DS, &s->ds_st);
    KCD_STAGE_SET(c, GS, &s->gs_st); KCD_STAGE_SET(c, PS, &s->ps_st); KCD_STAGE_SET(c, CS, &s->cs_st);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 8, s->cs_uav, NULL);
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, 16, s->vb, s->vb_stride, s->vb_off);
    ID3D11DeviceContext_IASetIndexBuffer(c, s->ib, s->ib_fmt, s->ib_off);
    kcd_om_restore(c->lpVtbl, c, &s->om);
    ID3D11DeviceContext_RSSetViewports(c, s->nvp, s->vp);
    ID3D11DeviceContext_RSSetScissorRects(c, s->nsc, s->sc);
    ID3D11DeviceContext_OMSetBlendState(c, s->bs, s->bf, s->smask);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->dss, s->sref);
    ID3D11DeviceContext_RSSetState(c, s->rs);
    ID3D11DeviceContext_IASetInputLayout(c, s->il);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, s->topo);
    ID3D11DeviceContext_SetPredication(c, s->pred, s->pred_val);
    kcd_ctx_release(s);
}
#endif
