/* Part of kcd_dlss.c: motion vectors for DLSS from the camera and the moving objects. */
/* ---- Milestone 1b: camera motion vectors (own full-screen pass, compiled at run time with D3DCompile) ----
 * For every render-res pixel: take the hardware depth, rebuild the clip position (uv, depth), apply the
 * reprojection matrix (uv/depth of this frame -> uv of the previous frame, built on the CPU from the game's
 * current and previous view-projection matrices), write (prevUV - uv) * renderSize in pixels to the RG16F
 * motion-vector texture (MVLowRes, MV.Scale 1). Where the game has object velocity ($VelocityObjects) a later
 * milestone replaces the camera vector. All D3D state we touch is saved/restored around the pass. */
static const char MV_HLSL[] =
"#pragma pack_matrix(row_major)\n"
"cbuffer C : register(b0) { float4x4 M; float2 size; float2 velSize; float useVel; float pad; float dil; float nz; };\n"
"Texture2D<float> depthTex : register(t0);\n"
"Texture2D<float2> velTex : register(t1);\n"
"struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
"V vs(uint id : SV_VertexID) { V o; float2 t = float2((id << 1) & 2, id & 2); o.uv = t; o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
"float2 dec(float2 e) { e = (e - 127.0 / 255.0) * 2.0; return e * e * (e > 0 ? float2(1, 1) : float2(-1, -1)); }\n"
"float2 qe(float2 v) { return sqrt(abs(v)) * 0.016 + 0.0001; }\n"   /* rounding error of the game's 8-bit square-root code */
"bool part(float2 a, float2 b) { float t = dot(a, b) / max(dot(b, b), 1e-12); return t > 0 && t < 1 && all(abs(a - t * b) <= qe(a) + t * qe(b)); }\n"   /* a is a fraction of b */
"float2 ps(V i) : SV_Target {\n"
"  float d = depthTex.Load(int3(i.pos.xy, 0));\n"
"  float4 p = mul(float4(i.uv, d, 1), M);\n"
"  float2 mv = p.xy / p.w - i.uv;\n"
"  if (useVel > 0) {\n"
"    float2 e = velTex.Load(int3(i.uv * velSize, 0));\n"
"    if (e.x != 0) {\n"
"      float2 own = dec(e), best = own; float bl = dot(own, own);\n"
"      float wc = nz / max(d, 1e-7), tol = 0.15 + 0.01 * wc;\n"
"      bool still = all(abs(own - mv) <= qe(mv));\n"
"      for (int y = -4; y <= 4; y++) for (int x = -4; x <= 4; x++) {\n"
"        if (abs(x) > dil || abs(y) > dil) continue;\n"
"        float2 n = velTex.Load(int3(i.uv * velSize + float2(x, y), 0));\n"
"        if (n.x == 0) continue;\n"
"        float2 v = dec(n); float l = dot(v, v);\n"
"        if (l <= bl) continue;\n"
"        float wn = nz / max(depthTex.Load(int3(i.pos.xy + float2(x, y) * size / velSize, 0)), 1e-7);\n"
"        if (wn > wc + tol) continue;\n"
"        if (wn < wc - tol && (still || !part(own, v))) continue;\n"
"        bl = l; best = v;\n"
"      }\n"
"      if (pad > 0) return (best - mv) * size;\n"
"      float2 cp = mv * size; if (dot(cp, cp) < 4 || any(abs(best - mv) > qe(mv))) mv = best; }\n"   /* an object that stands still while the camera pans: the camera's exact vector, not its 8-bit copy (up to 3 pixels off) */

"    else if (pad > 0) return float2(0, 0);\n"
"  }\n"
"  return mv * size;\n"
"}\n";
typedef HRESULT (WINAPI *PFN_D3DCompile)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *, UINT, UINT, ID3D10Blob **, ID3D10Blob **);
static struct {
    ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11Buffer *cb; ID3D11RenderTargetView *rtv; ID3D11Texture2D *rtv_of;
    int failed;
} g_mv;
typedef struct { float m[16]; float size[2]; float velSize[2]; float useVel; float pad; float dil; float nz; } MvConst;   /* nz: metres = nz / depth (reversed, infinite far plane) */
/* 0.8.2 (BUG-6, hair/beard wobble): alpha-blended materials (hair, beards) write their velocity multiplied by the texture alpha
 * (CommonMotionBlurPass.cfi: OutputVelocityRT(cur, prev, fAlpha * diffuse alpha)), fine for motion blur, wrong for an upscaler:
 * every strand reports a different fraction of the head's motion (seen in a dump: beard edge, sideburns, eyebrows at 0-60 % of the
 * face's vector). VelocityDilate N: each object-velocity pixel takes the longest vector among the object-velocity pixels within
 * N pixels (the opaque skin / hair core next to it). Measured at 1594x896: radius 2 repairs 93 %, 3 99 %, 4 all of them.
 * -1 (default) = by render height: 3 up to 900 lines, 4 above. 0 = off.
 * 1.2.0: only from a neighbour at the same depth (15 cm + 1 % of the distance), or from one in front when this pixel's vector is a
 * fraction of the neighbour's: hair over a far background. Without that a still person beside a walking one, or a face beside a
 * swinging arm, got the other one's vector. */
#if DBG
static int g_vtr, g_vtr_n;   /* viewtrace */
#endif
static float g_prev_view[16], g_prev_proj[16], g_prev_cam[3]; static int g_have_prev;   /* camera of the last frame (get_view_proj) */
static int vdil_radius(UINT rh) { int r = g_vdil; if (r < 0) r = rh > 900 ? 4 : 3; if (r > 4) r = 4; return r; }
#if DBG
static int g_vdump, g_mvdump, g_vstat_want, g_vcand;
static UINT g_vb[4];   /* vstat box in render pixels (x0 y0 x1 y1), all 0 = whole frame */
static int g_dump_req;   /* `dump` console command: save the DLSS input/output next frame */
static float g_jt_sx = -1.0f, g_jt_sy = 1.0f;   /* test: factors on the jitter reported to the upscaler (`jsx v`, `jsy v`) */
#else
#define g_mvdump 0
#define g_vstat_want 0
#define g_vcand 0
#define g_dump_req 0
#define g_jt_sx (-1.0f)   /* the game's x offset has the other sign */
#define g_jt_sy 1.0f
#endif

static void mv_release(void) { REL(g_mv.vs); REL(g_mv.ps); REL(g_mv.cb); REL(g_mv.rtv); g_mv.rtv_of = NULL; }

static void mv_device(ID3D11Device *dev)   /* made for another device: made again */
{
    static ID3D11Device *of;
    if (of != dev) { if (of) { mv_release(); g_mv.failed = 0; } of = dev; }
}
static int mv_compile(ID3D11Device *dev)
{
    HMODULE dc = GetModuleHandleW(L"d3dcompiler_47.dll"); PFN_D3DCompile compile; ID3D10Blob *code = NULL, *err = NULL; HRESULT hr; D3D11_BUFFER_DESC bd;
    if (g_mv.vs && g_mv.ps && g_mv.cb) return 1;
    if (g_mv.failed) return 0;
    if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    if (!compile) { LOG(log_s("mv: D3DCompile not available: camera motion vectors off (zeros)")); g_mv.failed = 1; return 0; }
    hr = compile(MV_HLSL, sizeof MV_HLSL - 1, "kcd_dlss_mv", NULL, NULL, "vs", "vs_5_0", (1 << 15) /* OPTIMIZATION_LEVEL3 */, 0, &code, &err);
    if (FAILED(hr) || !code) { LOG(log_s("mv: vertex shader compile failed: "); if (err) log_s((const char *)ID3D10Blob_GetBufferPointer(err))); REL(err); g_mv.failed = 1; return 0; }
    hr = ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_mv.vs);
    REL(code); REL(err);
    if (FAILED(hr)) { LOG(log_s("mv: CreateVertexShader failed: hr "); log_x((ULONG_PTR)(DWORD)hr)); g_mv.failed = 1; return 0; }
    hr = compile(MV_HLSL, sizeof MV_HLSL - 1, "kcd_dlss_mv", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &code, &err);
    if (FAILED(hr) || !code) { LOG(log_s("mv: pixel shader compile failed: "); if (err) log_s((const char *)ID3D10Blob_GetBufferPointer(err))); REL(err); mv_release(); g_mv.failed = 1; return 0; }
    hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_mv.ps);
    REL(code); REL(err);
    if (FAILED(hr)) { LOG(log_s("mv: CreatePixelShader failed: hr "); log_x((ULONG_PTR)(DWORD)hr)); mv_release(); g_mv.failed = 1; return 0; }
    memset(&bd, 0, sizeof bd);
    bd.ByteWidth = sizeof(MvConst); bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    hr = ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_mv.cb);
    if (FAILED(hr)) { LOG(log_s("mv: constant buffer failed: hr "); log_x((ULONG_PTR)(DWORD)hr)); mv_release(); g_mv.failed = 1; return 0; }
    LOG(log_s("mv: shaders compiled (vs_5_0/ps_5_0), camera motion vectors on"));
    return 1;
}

/* draws the motion vectors into g_dl.mv; M = 4x4 row-major reprojection (uv,depth,1,1 row vector -> prev uv) */
static int mv_target(ID3D11Device *dev)   /* the view our vectors are written through */
{
    if (g_mv.rtv_of == g_dl.mv && g_mv.rtv) return 1;
    REL(g_mv.rtv); g_mv.rtv_of = NULL;
    if (FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_dl.mv, NULL, &g_mv.rtv))) { g_mv.rtv = NULL; dl_fail("mv: render target view failed"); return 0; }
    g_mv.rtv_of = g_dl.mv;
    return 1;
}
/* no usable camera in this frame: "nothing moved" is a better guess than the vectors of an older frame */
static void mv_clear(ID3D11Device *dev, ID3D11DeviceContext *ctx) { static const float zero[4]; if (mv_target(dev)) ID3D11DeviceContext_ClearRenderTargetView(ctx, g_mv.rtv, zero); }
static void mv_pass(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11ShaderResourceView *depth, ID3D11ShaderResourceView *vel, UINT vw, UINT vh, const float *M, UINT rw, UINT rh)
{
    MvConst c; D3D11_VIEWPORT vp; ID3D11ShaderResourceView *srv0[2] = { depth, vel }; ID3D11Buffer *cb0[1]; ID3D11RenderTargetView *rt[1];
    if (!mv_compile(dev) || !mv_target(dev)) return;
    memcpy(c.m, M, sizeof c.m); c.size[0] = (float)rw; c.size[1] = (float)rh;
    c.velSize[0] = (float)vw; c.velSize[1] = (float)vh; c.useVel = (vel && vw && vh) ? 1.0f : 0.0f; c.pad = (g_vstat_want > 0 && !g_mvdump) ? 1.0f : 0.0f;   /* vstat: object minus camera vector */
    c.dil = (float)vdil_radius(rh); c.nz = g_prev_proj[14] < 0 ? -g_prev_proj[14] : g_prev_proj[14];   /* this frame's projection: get_view_proj ran before */
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)g_mv.cb, 0, NULL, &c, 0, 0);
    rt[0] = g_mv.rtv; cb0[0] = g_mv.cb;
    vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)rw; vp.Height = (float)rh; vp.MinDepth = 0; vp.MaxDepth = 1;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, NULL);
    ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_mv.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_mv.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, cb0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 2, srv0);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    srv0[0] = srv0[1] = NULL; ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 2, srv0);
    rt[0] = NULL; ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);   /* unbind: DLSS reads g_dl.mv next */
}
