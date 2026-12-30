/* Part of kcd_dlss.c: sharpening after the upscaler, folding of HDR colours. */
/* ---- Sharpening (1.2.0) ----
 * NVIDIA took the sharpening out of DLSS (the Sharpness value does nothing since 2.5.1), so the plugin does it: AMD's RCAS (FidelityFX
 * FSR 1, MIT licence) on the upscaled picture, before the game draws its UI. RCAS sharpens less where there is already a strong edge, so
 * it makes no halos. It works on display values, which is what this picture has. k = strength 0..1.
 * HDR (with the KCDHDR plugin): the picture is still sRGB-encoded with 1 = paper white, but highlights go on above it, to 10 and more. DLSS
 * without its HDR mode and RCAS want 0..1. fold() squeezes the colour before DLSS: everything up to 0.86 only gets the factor 0.7 (so DLSS sees the
 * picture it knows), highlights go smoothly into the rest, white at 0.68; unfold() after the sharpening is the exact way back. The strongest
 * channel decides, so colours keep their tint. DLSS's own HDR mode wants linear light and would give sun-lit edges a far bigger weight. */
static const char SHARP_HLSL[] =
"cbuffer C : register(b0) { float k; float hdr; float2 pad; };\n"
"float mx3(float3 c) { return max(c.r, max(c.g, c.b)); }\n"
"float3 fold(float3 c) { c = max(c, 0); float m = mx3(c), t = (m * 0.7 - 0.6) / 0.4; return c * (t > 0 ? (0.6 + 0.4 * t / (1 + t)) / m : 0.7); }\n"
"float3 unfold(float3 c) { c = max(c, 0); float y = mx3(c), u = (min(y, 0.992) - 0.6) / 0.4; return c * (u > 0 ? (0.6 + 0.4 * u / (1 - u)) / (0.7 * y) : 1 / 0.7); }\n"
"Texture2D<float4> t : register(t0);\n"
"float4 vs(uint id : SV_VertexID) : SV_Position { float2 u = float2((id << 1) & 2, id & 2); return float4(u * float2(2, -2) + float2(-1, 1), 0, 1); }\n"
"float l(float3 c) { return c.g + 0.5 * (c.r + c.b); }\n"
"float4 ps(float4 pos : SV_Position) : SV_Target {\n"
"  int2 s; t.GetDimensions(s.x, s.y); int2 p = int2(pos.xy), m = s - 1;\n"
"  float4 c = t.Load(int3(p, 0)); float3 e = c.rgb;\n"
"  float3 b = t.Load(int3(clamp(p + int2(0, -1), 0, m), 0)).rgb, d = t.Load(int3(clamp(p + int2(-1, 0), 0, m), 0)).rgb;\n"
"  float3 f = t.Load(int3(clamp(p + int2(1, 0), 0, m), 0)).rgb, h = t.Load(int3(clamp(p + int2(0, 1), 0, m), 0)).rgb;\n"
"  float3 mn = min(min(b, d), min(f, h)), mx = max(max(b, d), max(f, h));\n"
"  float3 lo = min(mn, e) / max(4 * mx, 1e-4), hi = (1 - max(mx, e)) / min(4 * mn - 4, -1e-4);\n"
"  float3 lobe3 = max(-lo, hi); float lobe = clamp(max(lobe3.r, max(lobe3.g, lobe3.b)), -0.1875, 0) * k;\n"
"  float bl = l(b), dl = l(d), fl = l(f), hl = l(h), el = l(e);\n"          /* single noisy pixels (film grain, DLSS leftovers) get half of it */
"  float r = max(max(max(bl, dl), max(fl, hl)), el) - min(min(min(bl, dl), min(fl, hl)), el);\n"
"  lobe *= 1 - 0.5 * saturate(abs(0.25 * (bl + dl + fl + hl) - el) / max(r, 1e-4));\n"
"  e = (lobe * (b + d + f + h) + e) / (4 * lobe + 1);\n"
"  return float4(hdr > 0 ? unfold(e) : e, c.a);\n"
"}\n"
"float4 psf(float4 pos : SV_Position) : SV_Target { float4 c = t.Load(int3(pos.xy, 0)); return float4(fold(c.rgb), c.a); }\n";
static struct { ID3D11Device *dev; ID3D11VertexShader *vs; ID3D11PixelShader *ps, *fold; ID3D11Buffer *cb; int failed; } g_sh;
static int sharp_init(ID3D11Device *dev)
{
    HMODULE dc; PFN_D3DCompile compile; ID3D10Blob *v = NULL, *p = NULL, *f = NULL, *err = NULL; D3D11_BUFFER_DESC bd; const char *at = "D3DCompile";
    if (g_sh.dev == dev && (g_sh.ps || g_sh.failed)) return !g_sh.failed;
    REL(g_sh.vs); REL(g_sh.ps); REL(g_sh.fold); REL(g_sh.cb); g_sh.dev = dev; g_sh.failed = 1;
    dc = GetModuleHandleW(L"d3dcompiler_47.dll"); if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (compile && SUCCEEDED(compile(SHARP_HLSL, sizeof SHARP_HLSL - 1, "kcd_dlss_sharp", NULL, NULL, "vs", "vs_5_0", (1 << 15), 0, &v, &err)) && v
        && SUCCEEDED(compile(SHARP_HLSL, sizeof SHARP_HLSL - 1, "kcd_dlss_sharp", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &p, &err)) && p
        && SUCCEEDED(compile(SHARP_HLSL, sizeof SHARP_HLSL - 1, "kcd_dlss_fold", NULL, NULL, "psf", "ps_5_0", (1 << 15), 0, &f, &err)) && f) {
        at = "create";
        if (SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(v), ID3D10Blob_GetBufferSize(v), NULL, &g_sh.vs))
            && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_sh.cb))
            && SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(f), ID3D10Blob_GetBufferSize(f), NULL, &g_sh.fold))
            && SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(p), ID3D10Blob_GetBufferSize(p), NULL, &g_sh.ps))) g_sh.failed = 0;
    }
    LOG(log_s(g_sh.failed ? "sharpen: shader failed at " : "sharpen: shader ready"); if (g_sh.failed) { log_s(at); if (err) { log_s(": "); log_s((const char *)ID3D10Blob_GetBufferPointer(err)); } });
    REL(v); REL(p); REL(f); REL(err);
    return !g_sh.failed;
}
static void sharp_pass(ID3D11DeviceContext *ctx, ID3D11PixelShader *ps, ID3D11ShaderResourceView *from, ID3D11RenderTargetView *to, UINT w, UINT h, float strength, int hdr)
{
    D3D11_VIEWPORT vp; ID3D11RenderTargetView *rt[1]; ID3D11ShaderResourceView *sr[1]; ID3D11Buffer *cb[1]; float k[4] = { 0, 0, 0, 0 };
    k[0] = strength > 1 ? 1 : strength; k[1] = hdr ? 1.0f : 0.0f;
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)g_sh.cb, 0, NULL, k, 0, 0);
    vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)w; vp.Height = (float)h; vp.MinDepth = 0; vp.MaxDepth = 1;
    rt[0] = to; sr[0] = from; cb[0] = g_sh.cb;
    { static ID3D11UnorderedAccessView *const none[8]; ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 8, none, NULL); }   /* an upscaler may leave its output bound there: it could not be read then */
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, NULL);
    ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_sh.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, cb);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, sr);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    sr[0] = NULL; ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, sr);
    rt[0] = NULL; ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
}
static int sharp_ready(ID3D11Device *dev)   /* shaders and the texture for the finished picture */
{
    D3D11_TEXTURE2D_DESC d;
    if (g_dl.shp_failed || !sharp_init(dev)) return 0;
    if (g_dl.shp) return 1;
    ID3D11Texture2D_GetDesc(g_dl.out, &d); d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &d, NULL, &g_dl.shp)) && SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_dl.shp, NULL, &g_dl.shprtv))
        && SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dl.out, NULL, &g_dl.outsrv))) return 1;
    REL(g_dl.shp); REL(g_dl.shprtv); REL(g_dl.outsrv); g_dl.shp_failed = 1; dl_fail("sharpen: texture failed, no sharpening"); return 0;
}
/* HDR: DLSS's colour input, folded. NULL = cannot (then DLSS gets the picture as it is and cuts the highlights) */
static ID3D11Resource *hdr_fold(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11ShaderResourceView *col, UINT w, UINT h)
{
    if (!col || !sharp_ready(dev)) return NULL;
    if (!g_dl.fin) {
        D3D11_TEXTURE2D_DESC d; memset(&d, 0, sizeof d);
        d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(ID3D11Device_CreateTexture2D(dev, &d, NULL, &g_dl.fin)) || FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_dl.fin, NULL, &g_dl.finrtv))) { REL(g_dl.fin); REL(g_dl.finrtv); dl_fail("HDR: texture failed"); return NULL; }
    }
    sharp_pass(ctx, g_sh.fold, col, g_dl.finrtv, w, h, 0, 1);
    return (ID3D11Resource *)g_dl.fin;
}
/* the picture to show: DLSS's output, or the sharpened (HDR: also unfolded) copy of it. Called inside the saved-state window. */
static ID3D11Resource *sharpen(ID3D11Device *dev, ID3D11DeviceContext *ctx, int hdr)
{
    if ((!(g_cfg.sharpness > 0) && !hdr) || !sharp_ready(dev)) return (ID3D11Resource *)g_dl.out;
    sharp_pass(ctx, g_sh.ps, g_dl.outsrv, g_dl.shprtv, g_dl.nw, g_dl.nh, g_cfg.sharpness > 0 ? g_cfg.sharpness : 0, hdr);
    return (ID3D11Resource *)g_dl.shp;
}
