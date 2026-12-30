/* Part of kcd_dlss.c: motion blur after the upscaler. */
/* ---- Motion blur after the upscaler. The game blurs the small scene before the upscale (MotionBlur.cfx MotionBlurPS, after the lighting): the upscaler then
 * gets pixels that are already smeared, and other ones in every frame because of the jitter. It cannot match them with the frames before, so everything
 * that moves keeps the jagged edges of the small picture. Now the upscaler gets the scene without blur, and the same blur is drawn on its finished,
 * full-size picture, from the game's own velocity map and tiles (strength, length, radial and directional blur are the game's).
 * The step is found by its order (mb_watch): scene-high strip of tiles, tiles, tiles again, then the scene as the only target. For that one step nothing is
 * bound as target, so the game's own blur is neither drawn nor paid for; when the next target comes, its inputs are still bound and are kept for mb_pass.
 * Only while the upscaler gives a picture in every frame (g_mb.run), otherwise the game's step runs as it is.
 * The picture after the upscaler is tone mapped: light is added up in squared values, in SDR with the highlights stretched again (about the way back
 * through the game's curve), so bright things leave a bright trail as before. */
#define MB_HLSL \
"Texture2D<float4> t : register(t0); Texture2D<float4> v : register(t1); Texture2D<float4> m : register(t2); SamplerState l : register(s0);\n" \
"cbuffer C : register(b0) { float2 os, rs, tn, j; float hdr; float3 pad; };\n"   /* output, render and tile size, jitter in render pixels */ \
"float mx3(float3 c) { return max(c.r, max(c.g, c.b)); }\n" \
"float3 lin(float3 c) { c = max(c, 0); c *= c; return hdr > 0 ? c : c / (1 - 0.85 * min(mx3(c), 1)); }\n" \
"float3 enc(float3 c) { return sqrt(hdr > 0 ? c : c / (1 + 0.85 * mx3(c))); }\n" \
"float2 T(int2 i) { float2 e = (m.Load(int3(clamp(i, int2(0, 0), int2(tn) - 1), 0)).xy - 127.0 / 255) * 2; return e * abs(e); }\n" \
"float2 ld(float2 u) { float2 q = v.Load(int3(clamp(int2(floor(u * rs + j)), int2(0, 0), int2(rs) - 1), 0)).zw; return float2(q.x * q.x / 32, q.y * 255); }\n"   /* length, distance */ \
"float w(float2 a, float2 b, float s, float k) { float2 d = saturate(0.5 + float2(1, -1) * (b.y - a.y)), r = saturate(1 + k * float2(a.x, b.x) - s); return dot(d, r); }\n" \
"float4 ps(float4 pos : SV_Position) : SV_Target {\n" \
"  float4 o = t.Load(int3(pos.xy, 0)); float2 u = pos.xy / os, g = u * tn - 0.5, f = frac(g); int2 i = int2(floor(g));\n" \
"  float2 mv = lerp(lerp(T(i), T(i + int2(1, 0)), f.x), lerp(T(i + int2(0, 1)), T(i + 1), f.x), f.y); float n = length(mv * os);\n"   /* between the tiles smoothly, not by chance as the game: nothing cleans up noise after us */ \
"  [branch] if (n < 1) return o;\n" \
"  int c = clamp(int(ceil(n / 5)), 3, 24); float2 st = mv / (2 * c); float k = 1 / length(st), dn = frac(52.9829189 * frac(dot(pos.xy, float2(0.06711056, 0.00583715)))) - 0.5;\n" \
"  float2 z = ld(u); float4 a = 0;\n" \
"  [loop] for (int s = 0; s < c; s++) {\n" \
"    float2 q = st * (s + dn), u0 = u + q, u1 = u - q, z0 = ld(u0), z1 = ld(u1); float w0 = w(z, z0, s, k), w1 = w(z, z1, s, k);\n" \
"    bool2 r = bool2(z0.y > z1.y, z1.x > z0.x); w0 = all(r) ? w1 : w0; w1 = any(r) ? w1 : w0;\n" \
"    a += float4(lin(t.SampleLevel(l, u0, 0).rgb), 1) * w0 + float4(lin(t.SampleLevel(l, u1, 0).rgb), 1) * w1;\n" \
"  }\n" \
"  a /= 2 * c; return float4(enc(a.rgb + lin(o.rgb) * saturate(1 - a.a)), o.a);\n" \
"}\n"
static struct {
    ID3D11Device *dev; ID3D11PixelShader *ps; ID3D11Buffer *cb; ID3D11SamplerState *lin; int failed, step, run, have, binds, miss; UINT tw, th, h; unsigned int n;
    void *last; int copied;                                 /* the texture of the step before (only compared); copied = with depth of field the game copies the scene before the blur */
    ID3D11ShaderResourceView *vel, *tile;                   /* the game's inputs of this frame's step */
    ID3D11Texture2D *out; ID3D11RenderTargetView *rtv; ID3D11ShaderResourceView *in; ID3D11Resource *inof;
} g_mb;
static void mb_free(void) { REL(g_mb.vel); REL(g_mb.tile); REL(g_mb.out); REL(g_mb.rtv); REL(g_mb.in); g_mb.inof = NULL; g_mb.have = g_mb.run = 0; if (g_mb.step == 4) g_mb.step = 0; }
static int mb_init(ID3D11Device *dev)
{
    static const char src[] = MB_HLSL; D3D11_BUFFER_DESC bd; D3D11_SAMPLER_DESC sd;
    if (g_mb.dev == dev && (g_mb.ps || g_mb.failed)) return !g_mb.failed;
    REL(g_mb.ps); REL(g_mb.cb); REL(g_mb.lin); g_mb.dev = dev; g_mb.failed = 1;
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 48; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    memset(&sd, 0, sizeof sd); sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxAnisotropy = 1; sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    if (sharp_init(dev) && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_mb.cb)) && SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sd, &g_mb.lin)) && (g_mb.ps = dof_compile(dev, src, sizeof src - 1))) g_mb.failed = 0;
    LOG(log_s(g_mb.failed ? "motion blur: stays before the upscaler, the shader could not be made" : "motion blur: shader ready"));
    return !g_mb.failed;
}
/* the texture the last draw read first (only for comparing) */
static void *ps_src(ID3D11DeviceContext *c)
{
    ID3D11ShaderResourceView *v = NULL; ID3D11Resource *r = NULL; void *p;
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 1, &v); if (v) ID3D11ShaderResourceView_GetResource(v, &r);
    p = r; REL(r); REL(v); return p;
}
static int fmt_rgba8(DXGI_FORMAT f) { return f == DXGI_FORMAT_R8G8B8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_TYPELESS; }
/* the inputs of the step that has just been drawn: velocity map of the scene's size and the last tiles? Then keep them */
static int mb_take(ID3D11DeviceContext *c)
{
    ID3D11ShaderResourceView *in[2] = { 0 }; D3D11_TEXTURE2D_DESC d; ID3D11Resource *res = NULL; int ok;
    ID3D11DeviceContext_PSGetShaderResources(c, 1, 2, in);
    ok = view_desc((ID3D11View *)in[0], &d, NULL) && fmt_rgba8(d.Format) && d.Height == g_mb.h && view_desc((ID3D11View *)in[1], &d, &res) && (void *)res == g_mb.last;
    REL(res);
    if (ok) { REL(g_mb.vel); REL(g_mb.tile); g_mb.vel = in[0]; g_mb.tile = in[1]; g_mb.have = 1; g_mb.run = 0; g_mb.miss = 0; }
    else { REL(in[0]); REL(in[1]); }
    return ok;
}
/* a step was hidden and was not the blur (another order in some scene, another build of the game): never hide the wrong one again and again */
static void mb_lost(void)
{
    g_mb.step = g_mb.run = 0;
    if (++g_mb.miss >= 3 && !g_mb.failed) { g_mb.failed = 1; LOG(log_s("motion blur: its step was not found where expected, stays before the upscaler")); }
}
/* called for every change of the target; 1 = the game's blur comes next, bind nothing for it */
static int mb_watch(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt, ID3D11DepthStencilView *ds)
{
    D3D11_TEXTURE2D_DESC d; ID3D11Resource *res = NULL; UINT i; int one, hide = 0;
    if (g_sc_raw || g_up_in || ID3D11DeviceContext_GetType(c) != D3D11_DEVICE_CONTEXT_IMMEDIATE) return 0;
    if (g_mb.step == 4 && mb_take(c)) {
        g_mb.step = 0;
#if DBG
        g_mb_hid++;
#endif
    }
    if (!g_cfg.mblur || g_cfg.mode == MODE_NATIVE) { g_mb.step = 0; return 0; }
    one = n && rt && rt[0] && !ds; for (i = 1; one && i < n; i++) if (rt[i]) one = 0;
    if (!one || !view_desc((ID3D11View *)rt[0], &d, &res)) { if (g_mb.step == 4) mb_lost(); g_mb.step = 0; return 0; }
    if (g_mb.step == 4) { if (d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && d.Height == g_mb.h && ++g_mb.binds <= 3) hide = 1; else mb_lost(); }   /* the game binds a target twice before it draws */
    if (!hide && fmt_rgba8(d.Format) && d.Width <= 64 && d.Height >= 200) { g_mb.step = 1; g_mb.tw = d.Width; g_mb.h = d.Height; g_mb.copied = 0; }
    else if (!hide && g_mb.step) {
        int tiles = fmt_rgba8(d.Format) && d.Width == g_mb.tw && d.Height <= 64;
        if (g_mb.step == 1 && tiles) { g_mb.step = 2; g_mb.th = d.Height; g_mb.last = res; }
        else if (g_mb.step == 2 && tiles && d.Height == g_mb.th) { if ((void *)res != g_mb.last) { g_mb.step = 3; g_mb.last = res; } }
        else if (g_mb.step == 3 && (void *)res == g_mb.last) { }
        else if (g_mb.step == 3 && !g_mb.copied && d.Format == DXGI_FORMAT_R11G11B10_FLOAT && d.Height == g_mb.h) g_mb.copied = 1;
        else if (g_mb.step == 3 && d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && d.Height == g_mb.h && g_mb.run && !g_mb.failed && (!g_mb.copied || ps_src(c) == (void *)res)) {   /* after a copy the blur goes back into the copied scene: undrawn, that scene stays whole */ g_mb.step = 4; g_mb.binds = 1; hide = 1; }
        else g_mb.step = 0;
    }
    REL(res); return hide;
}
/* the picture to show: with this frame's motion blur on it. Called inside the saved-state window; shown = the upscaled, sharpened picture */
static ID3D11Resource *mb_pass(ID3D11Device *dev, ID3D11DeviceContext *c, ID3D11Resource *shown, int hdr)
{
    static ID3D11ShaderResourceView *const none[3]; static ID3D11UnorderedAccessView *const nouav[8]; ID3D11RenderTargetView *nort = NULL;
    D3D11_TEXTURE2D_DESC d, od, vd, td; ID3D11ShaderResourceView *sr[3]; float k[12] = { 0 }; int have = g_mb.have;
    g_mb.run = g_cfg.mblur && g_cfg.mode != MODE_NATIVE && mb_init(dev); g_mb.have = 0;   /* the next frame's step may be hidden */
    if (!have || !g_mb.ps || !g_mb.vel || !g_mb.tile || !tex_desc(shown, &d) || !view_desc((ID3D11View *)g_mb.vel, &vd, NULL) || !view_desc((ID3D11View *)g_mb.tile, &td, NULL)) goto out;
    if (g_mb.out) { ID3D11Texture2D_GetDesc(g_mb.out, &od); if (od.Width != d.Width || od.Height != d.Height || od.Format != d.Format) { REL(g_mb.out); REL(g_mb.rtv); } }
    if (!g_mb.out) {
        od = d; od.MipLevels = od.ArraySize = 1; od.Usage = D3D11_USAGE_DEFAULT; od.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; od.MiscFlags = 0; od.CPUAccessFlags = 0;
        if (FAILED(ID3D11Device_CreateTexture2D(dev, &od, NULL, &g_mb.out)) || FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_mb.out, NULL, &g_mb.rtv))) { mb_free(); g_mb.failed = 1; LOG(log_s("motion blur: texture failed, stays before the upscaler")); return shown; }
    }
    if (g_mb.inof != shown) { REL(g_mb.in); g_mb.inof = NULL; if (FAILED(ID3D11Device_CreateShaderResourceView(dev, shown, NULL, &g_mb.in))) { mb_free(); g_mb.failed = 1; LOG(log_s("motion blur: view failed, stays before the upscaler")); return shown; } g_mb.inof = shown; }
    k[0] = (float)d.Width; k[1] = (float)d.Height; k[2] = (float)vd.Width; k[3] = (float)vd.Height; k[4] = (float)td.Width; k[5] = (float)td.Height; k[6] = g_jt_sx * g_dl.jx; k[7] = g_jt_sy * g_dl.jy; k[8] = hdr ? 1.0f : 0.0f;
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource *)g_mb.cb, 0, NULL, k, 0, 0);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 8, nouav, NULL);   /* an upscaler may leave its output bound there */
    dof_state(c, 1, &g_mb.rtv, d.Width, d.Height, NULL, g_mb.ps);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g_mb.cb); ID3D11DeviceContext_PSSetSamplers(c, 0, 1, &g_mb.lin);
    sr[0] = g_mb.in; sr[1] = g_mb.vel; sr[2] = g_mb.tile; ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, sr);
    ID3D11DeviceContext_Draw(c, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, none); ID3D11DeviceContext_OMSetRenderTargets(c, 1, &nort, NULL);
    if (!g_mb.n++) LOG(log_s("motion blur: drawn after the upscaler, "); log_u(vd.Width); log_s("x"); log_u(vd.Height); log_s(" -> "); log_u(d.Width); log_s("x"); log_u(d.Height); log_s(", tiles "); log_u(td.Width); log_s("x"); log_u(td.Height));
    shown = (ID3D11Resource *)g_mb.out;
out:
    REL(g_mb.vel); REL(g_mb.tile); return shown;
}
