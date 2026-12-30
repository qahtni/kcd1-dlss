/* Part of kcd_dlss.c: depth of field without fireflies and sparkle. */
/* ---- Depth of field without fireflies. The game blurs the small picture before the upscale: MotionBlur.cfx DownscaleDofPS halves the HDR
 * scene with a plain average, a 49-tap gather blurs it, and a last pass keeps the brightest of 9 samples. One glint of a single pixel, there in
 * one frame and gone in the next (the jitter moves it), so becomes a glowing dot that flickers, too large for the upscaler to calm down.
 * Right after the halving step its two colour layers are written again from the same scene, with every pixel limited to a few times its
 * surroundings. Only the blurred layers come from there: what is in focus is not touched. Targets of that step: near layer (colour * alpha,
 * alpha = saturate(near blur)), far layer (the same with the far blur), blur sizes (near, far); it reads the depth at t0 and the scene at t1. */
#define DOF_HLSL \
"Texture2D<float4> s : register(t0); Texture2D<float2> b : register(t1);\n" \
"cbuffer C : register(b0) { float k, w, h, pad; };\n" \
"struct O { float4 n : SV_Target0; float4 f : SV_Target1; };\n" \
"float3 g(int2 p) { return max(s.Load(int3(clamp(p, int2(0, 0), int2(w, h) - 1), 0)).rgb, 0); }\n" \
"float l(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)) + 0.0001; }\n" \
"float a4(int2 p) { return log2(l(g(p))) + log2(l(g(p + int2(1, 0)))) + log2(l(g(p + int2(2, 0)))) + log2(l(g(p + int2(3, 0)))); }\n" \
"float3 c1(int2 p, float m) { float3 c = g(p); return c * min(1, m / l(c)); }\n" \
"float3 r4(int2 p, float m, float e, float i) { return c1(p, m) * e + c1(p + int2(1, 0), m) * i + c1(p + int2(2, 0), m) * i + c1(p + int2(3, 0), m) * e; }\n" \
"O ps(float4 pos : SV_Position) {\n" \
"  int2 q = int2(pos.xy), p = q * 2 - 1;\n" \
"  float m = exp2((a4(p) + a4(p + int2(0, 1)) + a4(p + int2(0, 2)) + a4(p + int2(0, 3))) / 16) * k;\n"   /* the surroundings: geometric mean of the 4x4 pixels, a single bright one hardly moves it */ \
"  float3 r = r4(p, m, 0.05, 0.05) + r4(p + int2(0, 1), m, 0.05, 0.1) + r4(p + int2(0, 2), m, 0.05, 0.1) + r4(p + int2(0, 3), m, 0.05, 0.05);\n"   /* the game's own weights */ \
"  float2 z = b.Load(int3(q, 0)); float n = saturate(z.x); O o; o.n = float4(r * n, n); o.f = float4(r * z.y, z.y); return o;\n" \
"}\n"
/* ---- Hair keeps its edge in front of a blurred background. The last step of the blur (MotionBlur.cfx CompositeDofPS) mixes the blurred layer in by the
 * depth of each pixel, but the soft ends of hair have no depth of their own (only strands above an opacity limit write it): they count as background and
 * are painted over with the blurred wall, other ones in every frame because the jitter moves them. And next to something in focus the half-size blurred
 * layer is empty (colour * 0.00001 in 16 bits, divided by it again): black or wrong specks. Right after that step the scene is put back over it where
 * (a) the blurred layer is empty, or (b) the pixel looks more like the thing in focus beside it than like the blurred background. The step's own
 * textures and constants are still bound: t0 depth, t1 near layer, t2 far layer, t4 scene, b0 as below. */
#define EDGE_HLSL \
"Texture2D<float> z : register(t0); Texture2D<float4> n : register(t1); Texture2D<float4> f : register(t2); Texture2D<float4> s : register(t4);\n" \
"SamplerState l : register(s2); cbuffer P : register(b0) { float4 f1, f0, nf, ss; };\n" \
"static const int2 T[20] = { int2(1,0), int2(-1,0), int2(0,1), int2(0,-1), int2(2,1), int2(-2,-1), int2(-1,2), int2(1,-2), int2(3,-1), int2(-3,1), int2(1,3), int2(-1,-3),\n" \
"  int2(4,2), int2(-4,-2), int2(-2,4), int2(2,-4), int2(5,-1), int2(-5,1), int2(1,5), int2(-1,-5) };\n" \
"float far(int2 p) { float c = saturate(z.Load(int3(clamp(p, int2(0, 0), int2(ss.xy) - 1), 0)) * nf.y * f0.x + f0.y); return saturate(c * c * f1.w); }\n" \
"float4 ps(float4 pos : SV_Position) : SV_Target {\n" \
"  int2 p = int2(pos.xy); float a = far(p); if (a < 0.02) discard;\n" \
"  float2 u = pos.xy / ss.xy; float4 b = f.SampleLevel(l, u, 0); float3 c = max(s.Load(int3(p, 0)).rgb, 0), m = 0; float w = 0;\n" \
"  float k = 1 - smoothstep(0.05, 0.4, b.a / a);\n"   /* (a) */ \
"  [loop] for (int i = 0; i < 20; i++) { int2 q = clamp(p + T[i], int2(0, 0), int2(ss.xy) - 1); float e = saturate(1 - 2 * far(q) / a); m += e * max(s.Load(int3(q, 0)).rgb, 0); w += e; }\n" \
"  if (w > 0) { float3 g = sqrt(max(b.rgb, 0) / max(b.a, 0.0001)), d = sqrt(m / w) - g; k = max(k, smoothstep(0.08, 0.35, dot(sqrt(c) - g, d) / (dot(d, d) + 0.01 * dot(g, g) + 0.000001)) * saturate(w)); }\n"   /* (b) */ \
"  k *= 1 - saturate(n.SampleLevel(l, u, 0).a); if (k <= 0.004) discard; return float4(c, k);\n" \
"}\n"
/* ---- The blurred background does not sparkle (BUG-24). The half-size picture the blur starts from is made of other pixels in every frame (the jitter moves
 * them), and the blur turns each of its bright pixels into a small disc: grass behind the depth of field is a field of flickering discs, and the upscaler
 * needs up to two seconds to calm it down, most of all right after a camera cut. So the far layer is averaged over the last frames before it is blurred:
 * the frame before is fetched from where the camera saw the same place (depth and both cameras), limited to what the pixels around it show now, so things
 * that move leave no trail (a wider limit was no calmer in the game), and mixed with 1/n, down to a tenth. A cut or a frame without the blur starts again. */
#define AVG_HLSL \
"Texture2D<float4> c : register(t0); Texture2D<float4> o : register(t1); Texture2D<float> z : register(t2); SamplerState l : register(s0);\n" \
"cbuffer C : register(b0) { float4 m0, m1, m2, m3; float a, d, w, h; };\n" \
"float4 ps(float4 pos : SV_Position) : SV_Target {\n" \
"  int2 q = int2(pos.xy), e = int2(w, h) - 1; float4 n = c.Load(int3(q, 0)), lo = n, hi = n;\n" \
"  [loop] for (int i = 0; i < 9; i++) { float4 v = c.Load(int3(clamp(q + int2(i % 3 - 1, i / 3 - 1), int2(0, 0), e), 0)); lo = min(lo, v); hi = max(hi, v); }\n" \
"  float2 b = pos.xy / float2(w, h); float g = d * (1 - 1 / max(z.Load(int3(q * 2, 0)), 0.000001));\n"   /* the game's depth is distance / far plane; d = the far end of the projection */ \
"  float4 t = b.x * m0 + b.y * m1 + g * m2 + m3; float2 u = t.xy / t.w; float s = t.w > 0 && u.x >= 0 && u.y >= 0 && u.x <= 1 && u.y <= 1 ? a : 1;\n" \
"  return lerp(clamp(o.SampleLevel(l, saturate(u), 0), lo, hi), n, s);\n" \
"}\n"
static struct { ID3D11Device *dev; ID3D11PixelShader *ps, *edge, *avg; ID3D11BlendState *mix; ID3D11Buffer *cb, *ca; ID3D11SamplerState *lin; ID3D11Texture2D *of, *t[2]; ID3D11ShaderResourceView *sizes, *v[2]; int failed, pend, told, after, hn; UINT w, h; unsigned int n, ne, na, hf; } g_dof;   /* t, v: this frame's far layer, the average */
static void avg_free(void) { int i; for (i = 0; i < 2; i++) { REL(g_dof.v[i]); REL(g_dof.t[i]); } g_dof.hn = 0; }
static ID3D11PixelShader *dof_compile(ID3D11Device *dev, const char *src, UINT len)
{
    HMODULE dc = GetModuleHandleW(L"d3dcompiler_47.dll"); PFN_D3DCompile compile; ID3D10Blob *p = NULL, *err = NULL; ID3D11PixelShader *ps = NULL;
    if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    if (!compile || FAILED(compile(src, len, "kcd_dlss_blur", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &p, &err)) || !p
        || FAILED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(p), ID3D10Blob_GetBufferSize(p), NULL, &ps))) {
        ps = NULL; LOG(log_s("blur: shader failed"); if (err) { log_s(": "); log_s((const char *)ID3D10Blob_GetBufferPointer(err)); });
    }
    REL(p); REL(err); return ps;
}
#if DBG
static void dof_live(ID3D11Device *dev)   /* KCDDLSS_blur.hlsl next to the plugin replaces the shader while the game runs */
{
    static char buf[16384]; static FILETIME was; static DWORD at; WCHAR path[MAX_PATH + 40]; WIN32_FILE_ATTRIBUTE_DATA fa; HANDLE h; DWORD n = 0; ID3D11PixelShader *ps;
    if (GetTickCount() - at < 500) return;
    at = GetTickCount(); ini_path(path, L"\\KCDDLSS_blur.hlsl");
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fa) || (fa.ftLastWriteTime.dwLowDateTime == was.dwLowDateTime && fa.ftLastWriteTime.dwHighDateTime == was.dwHighDateTime)) return;
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    ReadFile(h, buf, sizeof buf, &n, NULL); CloseHandle(h); was = fa.ftLastWriteTime;
    ps = dof_compile(dev, buf, n); LOG(log_s("blur: shader file "); log_s(ps ? "in use" : "not used")); if (ps) { REL(g_dof.ps); g_dof.ps = ps; }
}
#endif
static int dof_init(ID3D11Device *dev)
{
    static const char src[] = DOF_HLSL; D3D11_BUFFER_DESC bd;
    if (g_dof.dev == dev && (g_dof.ps || g_dof.failed)) return !g_dof.failed;
    REL(g_dof.ps); REL(g_dof.edge); REL(g_dof.avg); REL(g_dof.mix); REL(g_dof.cb); REL(g_dof.ca); REL(g_dof.lin); REL(g_dof.sizes); avg_free(); g_dof.of = NULL; g_dof.dev = dev; g_dof.failed = 1;
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (sharp_init(dev) && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_dof.cb)) && (g_dof.ps = dof_compile(dev, src, sizeof src - 1))) g_dof.failed = 0;
    if (!g_dof.failed) {
        static const char es[] = EDGE_HLSL; D3D11_BLEND_DESC b; memset(&b, 0, sizeof b);
        b.RenderTarget[0].BlendEnable = TRUE; b.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA; b.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA; b.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO; b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE; b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; b.RenderTarget[0].RenderTargetWriteMask = 7;   /* not the alpha */
        if (FAILED(ID3D11Device_CreateBlendState(dev, &b, &g_dof.mix))) g_dof.mix = NULL; else g_dof.edge = dof_compile(dev, es, sizeof es - 1);
    }
    if (!g_dof.failed) {
        static const char as[] = AVG_HLSL; D3D11_SAMPLER_DESC sd;
        memset(&sd, 0, sizeof sd); sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxAnisotropy = 1; sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        bd.ByteWidth = 80;
        if (SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_dof.ca)) && SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sd, &g_dof.lin))) g_dof.avg = dof_compile(dev, as, sizeof as - 1);
    }
    LOG(log_s(g_dof.failed ? "blur: off, the shader could not be made" : "blur: shader ready"));
    return !g_dof.failed;
}
static int view_desc(ID3D11View *v, D3D11_TEXTURE2D_DESC *d, ID3D11Resource **keep)
{
    ID3D11Resource *res = NULL; int ok; if (!v) return 0;
    ID3D11View_GetResource(v, &res); ok = res && tex_desc(res, d); if (ok && keep) *keep = res; else REL(res);
    return ok;
}
static int dof_targets(UINT n, ID3D11RenderTargetView *const *rt)   /* three half-size targets: colour, colour, blur sizes */
{
    D3D11_TEXTURE2D_DESC d[3]; UINT i;
    if (n < 3 || !rt || !rt[0] || !rt[1] || !rt[2]) return 0;
    for (i = 3; i < n; i++) if (rt[i]) return 0;
    for (i = 0; i < 3; i++) if (!view_desc((ID3D11View *)rt[i], &d[i], NULL)) return 0;
    return d[2].Format == DXGI_FORMAT_R16G16_FLOAT && d[0].Format == DXGI_FORMAT_R16G16B16A16_FLOAT && d[1].Format == DXGI_FORMAT_R16G16B16A16_FLOAT
           && d[0].Width == d[1].Width && d[0].Width == d[2].Width && d[0].Height == d[1].Height && d[0].Height == d[2].Height;
}
static void dof_state(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt, UINT w, UINT h, ID3D11BlendState *b, ID3D11PixelShader *ps)
{
    D3D11_VIEWPORT vp; vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)w; vp.Height = (float)h; vp.MinDepth = 0; vp.MaxDepth = 1;
    ID3D11DeviceContext_OMSetRenderTargets(c, n, rt, NULL);
    ID3D11DeviceContext_RSSetViewports(c, 1, &vp);
    ID3D11DeviceContext_RSSetState(c, NULL);
    ID3D11DeviceContext_OMSetBlendState(c, b, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(c, NULL, 0);
    ID3D11DeviceContext_SetPredication(c, NULL, FALSE);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, g_sh.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, ps, NULL, 0);
}
/* the step that has just been drawn: is it the last one of the blur (depth t0, half-size layers t1 and t2, scene t4 -> scene-size picture)? Then our pass over it, with its bindings */
static int edge_pass(ID3D11DeviceContext *c)
{
    ID3D11ShaderResourceView *in[5] = { 0 }; ID3D11RenderTargetView *rt = NULL; ID3D11Buffer *cb = NULL; D3D11_BUFFER_DESC bd; D3D11_TEXTURE2D_DESC d; int i, ok = 0; static CtxState st;
    ID3D11DeviceContext_OMGetRenderTargets(c, 1, &rt, NULL);
    if (!rt || !view_desc((ID3D11View *)rt, &d, NULL) || d.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || d.Width != g_dof.w || d.Height != g_dof.h) goto out;
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 5, in); ID3D11DeviceContext_PSGetConstantBuffers(c, 0, 1, &cb);
    if (!in[0] || !in[1] || !in[2] || !in[4] || !cb) goto out;
    ID3D11Buffer_GetDesc(cb, &bd); if (bd.ByteWidth < 64) goto out;
    if (!view_desc((ID3D11View *)in[0], &d, NULL) || d.Width != g_dof.w || d.Height != g_dof.h || (d.Format != DXGI_FORMAT_R32_FLOAT && d.Format != DXGI_FORMAT_R32_TYPELESS)) goto out;
    for (i = 1; i < 3; i++) if (!view_desc((ID3D11View *)in[i], &d, NULL) || d.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || d.Width != g_dof.w / 2 || d.Height != g_dof.h / 2) goto out;
    if (!view_desc((ID3D11View *)in[4], &d, NULL) || d.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || d.Width != g_dof.w || d.Height != g_dof.h) goto out;
    ok = 1; if (!g_edge) goto out;
    ctx_save(c, &st); dof_state(c, 1, &rt, g_dof.w, g_dof.h, g_dof.mix, g_dof.edge); ID3D11DeviceContext_Draw(c, 3, 0); ctx_restore(c, &st);
    if (!g_dof.ne++) LOG(log_s("blur: hair keeps its edge"));
out:
    REL(rt); REL(cb); for (i = 0; i < 5; i++) REL(in[i]);
    return ok;
}
/* the far layer (rt, w x h) mixed with the frames before; inside the saved-state window of dof_pass. depth = the game's, twice the size */
static void avg_pass(ID3D11Device *dev, ID3D11DeviceContext *c, ID3D11RenderTargetView *rt, ID3D11ShaderResourceView *depth, UINT w, UINT h)
{
    static ID3D11ShaderResourceView *const none[3]; const float *V = (const float *)WH(A_POST_VIEW), *P = (const float *)WH(A_POST_PROJ); D3D11_TEXTURE2D_DESC d; ID3D11Resource *layer = NULL; ID3D11ShaderResourceView *sr[3]; double cur[16], prev[16]; float k[20] = { 0 }; int i, cam;
    if (!g_dof.avg || !g_avg || !view_desc((ID3D11View *)depth, &d, NULL) || d.Width / 2 != w || d.Height / 2 != h || (d.Format != DXGI_FORMAT_R32_FLOAT && d.Format != DXGI_FORMAT_R32_TYPELESS)) { g_dof.hn = 0; return; }
    if (g_dof.t[0]) { ID3D11Texture2D_GetDesc(g_dof.t[0], &d); if (d.Width != w || d.Height != h) avg_free(); }
    if (!g_dof.t[0]) {
        memset(&d, 0, sizeof d); d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        for (i = 0; i < 2; i++) if (FAILED(ID3D11Device_CreateTexture2D(dev, &d, NULL, &g_dof.t[i])) || FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dof.t[i], NULL, &g_dof.v[i]))) { avg_free(); REL(g_dof.avg); LOG(log_s("blur: no memory for the average, off")); return; }
    }
    cam = cam_ahead(V, P); if (cam != 1 || g_dl.frames != g_dof.hf + 1) g_dof.hn = 0;
    g_dof.hf = g_dl.frames; ID3D11RenderTargetView_GetResource(rt, &layer);
    if (g_dof.hn) {
        m4d_from(cur, V, P); m4d_from(prev, g_prev_view, g_prev_proj); build_reprojection(k, cur, prev);
        k[16] = g_dof.hn < 9 ? 1.0f / (float)(g_dof.hn + 1) : 0.1f; k[17] = P[11] != 0 ? P[10] / P[11] : 0; k[18] = (float)w; k[19] = (float)h;
        ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, NULL); ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)g_dof.t[0], layer);
        ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)g_dof.ca, 0, NULL, k, 0, 0);
        ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, none); dof_state(c, 1, &rt, w, h, NULL, g_dof.avg);
        ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g_dof.ca); ID3D11DeviceContext_PSSetSamplers(c, 0, 1, &g_dof.lin);
        sr[0] = g_dof.v[0]; sr[1] = g_dof.v[1]; sr[2] = depth; ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, sr);
        ID3D11DeviceContext_Draw(c, 3, 0); ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, none);
        if (!g_dof.na++) LOG(log_s("blur: the background is averaged over the last frames"));
    }
    ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, NULL); ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)g_dof.t[1], layer); g_dof.hn++;
    REL(layer);
}
static void dof_pass(ID3D11DeviceContext *c)   /* the step has been drawn, its bindings are still there */
{
    ID3D11ShaderResourceView *in[2] = { 0 }, *sr[2]; ID3D11RenderTargetView *rt[3] = { 0 }; D3D11_TEXTURE2D_DESC sd, td; ID3D11Resource *sizes = NULL; ID3D11Device *dev = NULL; float k[4] = { 0 };
    static CtxState st;   /* one thread: the immediate context (dof_watch); several KB, and the plugin is built without stack probes */
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 2, in); ID3D11DeviceContext_OMGetRenderTargets(c, 3, rt, NULL);
    if (!view_desc((ID3D11View *)in[1], &sd, NULL) || !view_desc((ID3D11View *)rt[2], &td, &sizes) || sd.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || sd.Width / 2 != td.Width || sd.Height / 2 != td.Height) {
        /* the gather steps have the same targets and read the half-size layers: not ours */
#if DBG
        if (g_dof.told < 6) { g_dof.told++; LOG(log_s("blur: targets fit, t1 "); if (in[1] && view_desc((ID3D11View *)in[1], &sd, NULL)) { log_u(sd.Width); log_s("x"); log_u(sd.Height); log_s(" format "); log_u(sd.Format); } else log_s("empty")); }
#endif
        goto out;
    }
    ID3D11DeviceContext_GetDevice(c, &dev);
    if (!dev || !dof_init(dev)) goto out;
#if DBG
    dof_live(dev);
#endif
    if (g_dof.of != (ID3D11Texture2D *)sizes) { REL(g_dof.sizes); g_dof.of = NULL; if (FAILED(ID3D11Device_CreateShaderResourceView(dev, sizes, NULL, &g_dof.sizes))) { g_dof.sizes = NULL; goto out; } g_dof.of = (ID3D11Texture2D *)sizes; }
    ctx_save(c, &st);
    k[0] = 8.0f / g_cfg.blur;   /* 8 took out as much flicker as 4 in three captured frames and keeps more of the highlights */ k[1] = (float)sd.Width; k[2] = (float)sd.Height; ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)g_dof.cb, 0, NULL, k, 0, 0);
    dof_state(c, 2, rt, td.Width, td.Height, NULL, g_dof.ps);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g_dof.cb);
    sr[0] = in[1]; sr[1] = g_dof.sizes; ID3D11DeviceContext_PSSetShaderResources(c, 0, 2, sr);
    ID3D11DeviceContext_Draw(c, 3, 0);
    avg_pass(dev, c, rt[1], in[0], td.Width, td.Height);
    ctx_restore(c, &st);
    g_dof.w = sd.Width; g_dof.h = sd.Height; g_dof.after = g_dof.edge ? 24 : 0;   /* the last step follows within a few changes of the target */
    if (!g_dof.n++) LOG(log_s("blur: depth of field without fireflies, scene "); log_u(sd.Width); log_s("x"); log_u(sd.Height));
out:
    REL(dev); REL(sizes); REL(in[0]); REL(in[1]); REL(rt[0]); REL(rt[1]); REL(rt[2]);
}
static void dof_watch(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt)
{
    if (g_sc_raw) return;                                   /* our own ctx_restore */
    if (g_dof.pend) { if (ID3D11DeviceContext_GetType(c) != D3D11_DEVICE_CONTEXT_IMMEDIATE) return; g_dof.pend = 0; dof_pass(c); }
    else if (g_dof.after && g_dof.dev && ID3D11DeviceContext_GetType(c) == D3D11_DEVICE_CONTEXT_IMMEDIATE) { int left = g_dof.after - 1; g_dof.after = 0; if (!edge_pass(c)) g_dof.after = left; }   /* 0 first: the pass sets a target itself and comes by here */
    g_dof.pend = n >= 3 && g_cfg.blur > 0 && g_cfg.mode != MODE_NATIVE && dof_targets(n, rt) && ID3D11DeviceContext_GetType(c) == D3D11_DEVICE_CONTEXT_IMMEDIATE;   /* Off: the game as it is */
}
