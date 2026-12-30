/* Part of kcd_dlss.c: depth at the output size (inventory outline), input picture for DLAA. */
/* ---- Output-size depth mask (BUG-9, inventory character outline; 2026-11-15) ----
 * After the stretch the game fills the output-size depth-stencil from the render-size depth, point-sampled (colour writes off,
 * depth func ALWAYS, depth write on, no stencil), and Scaleform then draws the UI depth-tested against it: with a render size
 * below the output size the UI cuts the 3D character out in render-size blocks. Fix: right after the game's fill (seen as the
 * next OMSetDepthStencilState call, the Draw vtable entries cannot be hooked) write that depth again from the same render-size
 * depth, with a bilinear coverage of "something was drawn here" cut at 0.5 and the frame's jitter removed, so the outline
 * [1.0.0: pjx = the jitter of the frame on screen, dlss_frame has already moved jx on; sign opposite to what DLSS is told. BETA 6 had
 * the next frame's jitter and the other sign: a dark fringe on one side. Proven with a fixed jitter of 0.45 px, CHANGES 151]
 * steps at output pixels. Assumes background depth 0 or 1. KCDDLSS.ini `InventoryFix = 0` or the live command `invfix 0` = off. */
static int g_df_state;   /* 1 = DLSS frame done, waiting for the game's depth fill; 2 = its state is set, the fill draw comes next */
static const char DM_HLSL[] =
"Texture2D<float> dep : register(t0);\n"
"cbuffer c : register(b0) { float4 k; };\n"   /* k.xy render size, k.zw jitter in render pixels */
"struct V { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
"V vs(uint id : SV_VertexID) { V o; float2 t = float2((id << 1) & 2, id & 2); o.uv = t; o.p = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
"float f(V v) {\n"
"  float2 s = v.uv * k.xy - 0.5 - k.zw; float2 f = frac(s); int2 i = int2(floor(s)); int2 m = int2(k.xy) - 1;\n"
"  float4 d = float4(dep.Load(int3(clamp(i, 0, m), 0)), dep.Load(int3(clamp(i + int2(1, 0), 0, m), 0)), dep.Load(int3(clamp(i + int2(0, 1), 0, m), 0)), dep.Load(int3(clamp(i + int2(1, 1), 0, m), 0)));\n"
"  float4 w = float4((1 - f.x) * (1 - f.y), f.x * (1 - f.y), (1 - f.x) * f.y, f.x * f.y);\n"
"  float od = 0, bd = 0, ow = -1, bw = -1, cov = 0;\n"
"  for (int j = 0; j < 4; j++) {\n"
"    bool bg = d[j] <= 0.0 || d[j] >= 1.0;\n"
"    if (bg) { if (w[j] > bw) { bw = w[j]; bd = d[j]; } }\n"
"    else { cov += w[j]; if (w[j] > ow) { ow = w[j]; od = d[j]; } }\n"
"  }\n"
"  return (cov >= 0.5 || bw < 0) ? od : bd;\n"
"}\n"
"float ps(V v) : SV_Depth { return f(v); }\n";
static struct { ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11Buffer *cb; ID3D11DepthStencilState *dss; int failed; } g_dm;
static int dm_init(ID3D11Device *dev)
{
    HMODULE dc; PFN_D3DCompile compile; ID3D10Blob *code = NULL, *err = NULL; HRESULT hr; D3D11_BUFFER_DESC bd; D3D11_DEPTH_STENCIL_DESC dd;
    if (g_dm.vs && g_dm.ps && g_dm.cb && g_dm.dss) return 1;
    if (g_dm.failed) return 0;
    g_dm.failed = 1;
    dc = GetModuleHandleW(L"d3dcompiler_47.dll"); if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    if (!compile) { LOG(log_s("dm: D3DCompile not available")); return 0; }
    hr = compile(DM_HLSL, sizeof DM_HLSL - 1, "kcd_dlss_dm", NULL, NULL, "vs", "vs_5_0", (1 << 15), 0, &code, &err);
    if (FAILED(hr) || !code || FAILED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_dm.vs))) { REL(code); REL(err); LOG(log_s("dm: vertex shader failed")); return 0; }
    REL(code); REL(err);
    hr = compile(DM_HLSL, sizeof DM_HLSL - 1, "kcd_dlss_dm", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &code, &err);
    if (FAILED(hr) || !code || FAILED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_dm.ps))) {
        if (err) { LOG(log_s("dm: pixel shader failed: "); log_s((const char *)ID3D10Blob_GetBufferPointer(err))); } else LOG(log_s("dm: pixel shader failed"));
        REL(code); REL(err); return 0; }
    REL(code); REL(err);
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_dm.cb))) { LOG(log_s("dm: constant buffer failed")); return 0; }
    memset(&dd, 0, sizeof dd); dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(ID3D11Device_CreateDepthStencilState(dev, &dd, &g_dm.dss))) { LOG(log_s("dm: depth state failed")); return 0; }
    g_dm.failed = 0;
    return 1;
}
static void dm_draw(ID3D11DeviceContext *c, ID3D11DepthStencilView *dsv, const D3D11_VIEWPORT *vp, ID3D11ShaderResourceView **srv0, ID3D11Buffer **cb0)
{
    ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, dsv);
    ID3D11DeviceContext_RSSetViewports(c, 1, vp);
    ID3D11DeviceContext_RSSetState(c, NULL);
    ID3D11DeviceContext_OMSetBlendState(c, NULL, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g_dm.dss, 0);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, g_dm.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, g_dm.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, cb0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, srv0);
    ID3D11DeviceContext_Draw(c, 3, 0);
    srv0[0] = NULL; ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, srv0);
}
/* called from my_OMSetDS when the game sets its next depth-stencil state after the fill: the fill is drawn, the UI not yet */
static void dm_fix(ID3D11DeviceContext *c)
{
    ID3D11Device *dev = NULL; ID3D11ShaderResourceView *dsrv, *srv0[1]; ID3D11Buffer *cb0[1]; ID3D11Resource *res = NULL; D3D11_TEXTURE2D_DESC td; D3D11_VIEWPORT vp;
    CtxState st; BYTE *self = WH(A_RENDERER); float k[4]; UINT rw, rh, nw, nh; static int logged;
    if (!self) return;
    rw = *(UINT *)(self + R_RENDER_W); rh = *(UINT *)(self + R_RENDER_H); nw = *(UINT *)(self + R_NATIVE_W); nh = *(UINT *)(self + R_NATIVE_H);
    if (!rw || !rh || (rw == nw && rh == nh)) return;
    dsrv = depth_view(); if (!dsrv) return;
    ID3D11DeviceContext_GetDevice(c, &dev);
    if (dev && dm_init(dev)) {
        ctx_save(c, &st);
        if (st.om.dsv) ID3D11DepthStencilView_GetResource(st.om.dsv, &res);
        if (res && tex_desc(res, &td) && td.Width == nw && td.Height == nh) {   /* else not the output-size depth: leave it alone */
            if (!logged++) LOG(log_s("dm: depth fill seen after the stretch, rewriting the output-size depth for the UI ("); log_u(rw); log_s("x"); log_u(rh); log_s(" -> "); log_u(nw); log_s("x"); log_u(nh); log_s(")"));
            k[0] = (float)rw; k[1] = (float)rh; k[2] = -g_jt_sx * g_dl.pjx; k[3] = -g_jt_sy * g_dl.pjy;
            ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)g_dm.cb, 0, NULL, k, 0, 0);
            srv0[0] = dsrv; cb0[0] = g_dm.cb;
            vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)nw; vp.Height = (float)nh; vp.MinDepth = 0; vp.MaxDepth = 1;
            dm_draw(c, st.om.dsv, &vp, srv0, cb0);
        }
        REL(res);
        ctx_restore(c, &st);
    }
    REL(dev); REL(dsrv);
}
/* 1.0.0 DLAA: at render size == output size the game draws its finished picture straight into the back buffer and its stretch does
 * nothing (it is still called, once a frame, before the UI). So the colour input is a copy of the back buffer. The back buffer is asked
 * from the swap chain: what is bound at that moment is only what the last post effect happened to use. */
static ID3D11Resource *back_buffer(BYTE *self)
{
    IDXGISwapChain *sc; ID3D11Texture2D *t = NULL;
    if (!readable(self + R_SWAPCHAIN, 8)) return NULL;
    sc = *(IDXGISwapChain **)(self + R_SWAPCHAIN);
    if (!sc || !readable((BYTE *)sc, 8) || !readable(*(BYTE **)sc, 8 * 18)) return NULL;
    if (FAILED(IDXGISwapChain_GetBuffer(sc, 0, &IID_Tex2D_local, (void **)&t))) return NULL;
    return (ID3D11Resource *)t;
}
static int dlaa_input(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *bb)   /* copy of the back buffer in g_dl.col */
{
    D3D11_TEXTURE2D_DESC d, c;
    if (!tex_desc(bb, &d) || d.SampleDesc.Count != 1) return 0;
    if (!g_dl.col || !tex_desc((ID3D11Resource *)g_dl.col, &c) || c.Width != d.Width || c.Height != d.Height || c.Format != uav_format(d.Format)) {
        D3D11_SHADER_RESOURCE_VIEW_DESC sd; memset(&sd, 0, sizeof sd);
        REL(g_dl.colsrv); REL(g_dl.col);
        c = d; c.Format = uav_format(d.Format); c.MipLevels = 1; c.ArraySize = 1; c.Usage = D3D11_USAGE_DEFAULT; c.BindFlags = D3D11_BIND_SHADER_RESOURCE; c.CPUAccessFlags = 0; c.MiscFlags = 0;
        if (FAILED(ID3D11Device_CreateTexture2D(dev, &c, NULL, &g_dl.col)) || !g_dl.col) { g_dl.col = NULL; return 0; }
        sd.Format = c.Format; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
        if (FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dl.col, &sd, &g_dl.colsrv))) { g_dl.colsrv = NULL; REL(g_dl.col); return 0; }
    }
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_dl.col, bb);
    return 1;
}
/* the same fix for DLAA: there the UI is depth-tested against the scene depth itself, which carries this frame's jitter: the outline of
 * the inventory character would shake by a pixel. Rewrite the scene depth from a copy of itself with the jitter taken out (the frame is
 * finished, only the UI still reads it; stencil untouched). */
static DXGI_FORMAT dsv_format(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_R24G8_TYPELESS: return DXGI_FORMAT_D24_UNORM_S8_UINT;
    case DXGI_FORMAT_R32G8X24_TYPELESS: return DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    case DXGI_FORMAT_R32_TYPELESS: return DXGI_FORMAT_D32_FLOAT;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}
static struct { ID3D11Device *dev; ID3D11Resource *of; ID3D11Texture2D *copy; ID3D11ShaderResourceView *srv; ID3D11DepthStencilView *dsv; } g_dn;
static void dm_native_free(void) { REL(g_dn.dsv); REL(g_dn.srv); REL(g_dn.copy); g_dn.of = NULL; g_dn.dev = NULL; }
static void dm_native(BYTE *self)
{
    ID3D11Device *dev = NULL; ID3D11DeviceContext *c = NULL; ID3D11ShaderResourceView *dsrv, *srv0[1]; ID3D11Buffer *cb0[1]; ID3D11Resource *res = NULL;
    D3D11_TEXTURE2D_DESC td; D3D11_VIEWPORT vp; CtxState st; float k[4]; static int logged;
    if (!g_dl.feature || g_dl.disabled) return;
    dsrv = depth_view(); if (!dsrv) return;
    ID3D11ShaderResourceView_GetDevice(dsrv, &dev);
    if (dev) ID3D11Device_GetImmediateContext(dev, &c);
    ID3D11ShaderResourceView_GetResource(dsrv, &res);
    if (dev && c && tex_desc(res, &td) && td.SampleDesc.Count == 1 && td.Width == *(UINT *)(self + R_NATIVE_W) && td.Height == *(UINT *)(self + R_NATIVE_H) && dm_init(dev)) {
        if (g_dn.of != res || g_dn.dev != dev) {
            D3D11_TEXTURE2D_DESC cd = td; D3D11_SHADER_RESOURCE_VIEW_DESC sd; D3D11_DEPTH_STENCIL_VIEW_DESC dd;
            dm_native_free();
            cd.BindFlags = D3D11_BIND_SHADER_RESOURCE; cd.Usage = D3D11_USAGE_DEFAULT; cd.CPUAccessFlags = 0; cd.MiscFlags = 0;
            ID3D11ShaderResourceView_GetDesc(dsrv, &sd);
            memset(&dd, 0, sizeof dd); dd.Format = dsv_format(td.Format); dd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
            if (dd.Format == DXGI_FORMAT_UNKNOWN || FAILED(ID3D11Device_CreateTexture2D(dev, &cd, NULL, &g_dn.copy)) || FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dn.copy, &sd, &g_dn.srv))
                || FAILED(ID3D11Device_CreateDepthStencilView(dev, res, &dd, &g_dn.dsv))) { dm_native_free(); if (!logged++) LOG(log_s("dm: scene depth format "); log_u(td.Format); log_s(": no inventory outline fix with DLAA")); }
            g_dn.of = res; g_dn.dev = dev;   /* also after a failure: tried once per texture */
        }
        if (g_dn.dsv) {
            if (!logged++) LOG(log_s("dm: DLAA: taking the jitter out of the scene depth for the UI ("); log_u(td.Width); log_s("x"); log_u(td.Height); log_s(" format "); log_u(td.Format); log_s(")"));
            ctx_save(c, &st);
            { ID3D11RenderTargetView *nrt[8] = { 0 }; ID3D11DeviceContext_OMSetRenderTargets(c, 8, nrt, NULL); }
            ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)g_dn.copy, res);
            k[0] = (float)td.Width; k[1] = (float)td.Height; k[2] = -g_jt_sx * g_dl.pjx; k[3] = -g_jt_sy * g_dl.pjy;   /* as in dm_fix */
            ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)g_dm.cb, 0, NULL, k, 0, 0);
            srv0[0] = g_dn.srv; cb0[0] = g_dm.cb;
            vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)td.Width; vp.Height = (float)td.Height; vp.MinDepth = 0; vp.MaxDepth = 1;
            dm_draw(c, g_dn.dsv, &vp, srv0, cb0);
            ctx_restore(c, &st);
        }
    }
    REL(res); REL(dsrv); REL(c); REL(dev);
}
