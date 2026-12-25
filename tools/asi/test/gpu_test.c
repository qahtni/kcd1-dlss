/* gpu_test.c: the plugin's own drawing passes on a real D3D11 device (Wine's wined3d on a virtual display), checked pixel by pixel.
 *   sharpen(): Sharpness 0 hands DLSS's output through; flat areas and alpha stay as they are; an edge gets steeper, more with more strength;
 *              nothing is pushed to black or white; no reference is left over.
 * Cannot test: DLSS itself, the game. Run: see ../test.sh. Exit code = failed checks. */
#include "../kcd_dlss.c"
static int t_fail, t_n;
static void t_out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, NULL); }
static void t_num(int x) { char b[12]; int k = 11, m = x < 0; if (m) x = -x; b[k] = 0; do { b[--k] = (char)('0' + x % 10); x /= 10; } while (x); if (m) b[--k] = '-'; t_out(b + k); }
static void t_check(int ok, const char *what, int line) { t_n++; if (!ok) { t_fail++; t_out("FAIL  gpu line "); t_num(line); t_out(": "); t_out(what); t_out("\n"); } }
#define T(x) t_check((x) ? 1 : 0, #x, __LINE__)
static ID3D11Device *D; static ID3D11DeviceContext *C;
static ID3D11Texture2D *mktex(UINT w, UINT h, UINT bind, DXGI_FORMAT f, D3D11_USAGE u, const void *px, UINT pitch)
{
    D3D11_TEXTURE2D_DESC d; D3D11_SUBRESOURCE_DATA i; ID3D11Texture2D *t = NULL; memset(&d, 0, sizeof d); memset(&i, 0, sizeof i); i.pSysMem = px; i.SysMemPitch = pitch;
    d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = f; d.SampleDesc.Count = 1; d.BindFlags = bind; d.Usage = u; d.CPUAccessFlags = u == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0;
    T(SUCCEEDED(ID3D11Device_CreateTexture2D(D, &d, px ? &i : NULL, &t))); return t;
}
static void readback(ID3D11Resource *r, void *out, UINT row)   /* the whole texture, tightly packed */
{
    D3D11_TEXTURE2D_DESC d; D3D11_MAPPED_SUBRESOURCE m; ID3D11Texture2D *st; UINT y; tex_desc(r, &d); st = mktex(d.Width, d.Height, 0, d.Format, D3D11_USAGE_STAGING, NULL, 0);
    ID3D11DeviceContext_CopyResource(C, (ID3D11Resource *)st, r); memset(&m, 0, sizeof m);
    T(SUCCEEDED(ID3D11DeviceContext_Map(C, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &m)));
    if (m.pData) { for (y = 0; y < d.Height; y++) memcpy((BYTE *)out + y * row, (BYTE *)m.pData + y * m.RowPitch, row); ID3D11DeviceContext_Unmap(C, (ID3D11Resource *)st, 0); }
    ID3D11Texture2D_Release(st);
}
#define W 64
static BYTE src[W * W * 4], dst[W * W * 4], dst2[W * W * 4];
static int px(const BYTE *b, int x, int y, int c) { return b[(y * W + x) * 4 + c]; }
static void test_sharpen(void)
{
    int x, y, bad, c; ULONG r0; ID3D11Resource *r;
    for (y = 0; y < W; y++) for (x = 0; x < W; x++) {   /* grey | soft edge | light, with one noisy pixel in the grey */
        BYTE v = (BYTE)(x < 31 ? 80 : x == 31 ? 108 : x == 32 ? 148 : 176); BYTE *p = &src[(y * W + x) * 4]; if (x == 10 && y == 10) v = 90;
        p[0] = v; p[1] = (BYTE)(v + 4); p[2] = (BYTE)(v - 8); p[3] = (BYTE)(x * 4);
    }
    g_dl.out = mktex(W, W, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, src, W * 4); g_dl.nw = g_dl.nh = W;
    ID3D11Texture2D_AddRef(g_dl.out); r0 = ID3D11Texture2D_Release(g_dl.out);
    g_cfg.sharpness = 0; T(sharpen(D, C) == (ID3D11Resource *)g_dl.out); T(g_dl.shp == NULL);
    g_cfg.sharpness = 0.3f; r = sharpen(D, C); T(r != NULL && r == (ID3D11Resource *)g_dl.shp); readback(r, dst, W * 4);
    g_cfg.sharpness = 0.9f; r = sharpen(D, C); T(r == (ID3D11Resource *)g_dl.shp); readback(r, dst2, W * 4);
    for (bad = 0, y = 0; y < W; y++) for (x = 0; x < W; x++) if (px(dst, x, y, 3) != px(src, x, y, 3) || px(dst2, x, y, 3) != px(src, x, y, 3)) bad++;
    T(bad == 0);                                                                    /* alpha */
    for (bad = 0, y = 0; y < W; y++) for (x = 0; x < W; x++) if ((x < 8 || (x > 13 && x < 29) || x > 34)) for (c = 0; c < 3; c++) if (px(dst2, x, y, c) != px(src, x, y, c)) bad++;
    T(bad == 0);                                                                    /* flat areas, picture borders */
    for (c = 0; c < 3; c++) {
        int s = px(src, 32, 30, c) - px(src, 31, 30, c), lo = px(dst, 32, 30, c) - px(dst, 31, 30, c), hi = px(dst2, 32, 30, c) - px(dst2, 31, 30, c);
        T(lo > s); T(hi > lo);                                                       /* a steeper edge, more with more strength */
    }
    for (bad = 0, x = 0; x < W * W * 4; x++) if ((x & 3) != 3 && (dst2[x] < 40 || dst2[x] > 215)) bad++;
    T(bad == 0);
    t_out("note  gpu: edge 108|148 -> low "); t_num(px(dst, 31, 30, 0)); t_out("|"); t_num(px(dst, 32, 30, 0)); t_out(", high "); t_num(px(dst2, 31, 30, 0)); t_out("|"); t_num(px(dst2, 32, 30, 0)); t_out("; noisy pixel 90 -> "); t_num(px(dst2, 10, 10, 0)); t_out("\n");
    { ID3D11Texture2D *o = g_dl.out; IUnknown_AddRef((IUnknown *)o); ID3D11DeviceContext_ClearState(C); dl_release_feature(); T(g_dl.shp == NULL && g_dl.shprtv == NULL && g_dl.outsrv == NULL); T(IUnknown_Release((IUnknown *)o) == r0 - 1); }
}
static void test_info(void)   /* the status line: every pixel of a letter against the font, the rest of the picture untouched */
{
    static BYTE pic[900 * 540 * 4]; ID3D11Texture2D *t; int x, y, bad = 0, on = 0;
    for (x = 0; x < (int)sizeof pic; x++) pic[x] = 100;
    t = mktex(900, 540, D3D11_BIND_RENDER_TARGET, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, pic, 900 * 4);
    g_cfg.mode = 2; g_cfg.sharpness = 0.6f; g_in.fps = 73; g_cfg.fg = 2; g_in.made = 70; info_text();
    T(g_in.len[0] > 20 && g_in.len[0] < INFO_COLS); t_out("note  gpu: "); t_out(g_ic.text[0]); t_out("\n            "); t_out(g_ic.text[1]); t_out("\n");
    info_paint(D, C, (ID3D11Resource *)t, 900, 540); readback((ID3D11Resource *)t, pic, 900 * 4);
    for (y = 0; y < 32; y++) for (x = 0; x < g_in.len[1] * 8; x++) {
        int ch = (BYTE)g_ic.text[y / 16][x / 8], want = ch >= 32 && (((const BYTE *)FONT8X16[ch - 32])[y & 15] >> (7 - (x & 7))) & 1, v = pic[((y + 8) * 900 + x + 8) * 4];
        on += want; if (want ? v != 255 : v != 40) bad++;
    }
    T(bad == 0); T(on > 100);
    for (bad = 0, y = 0; y < 540; y++) for (x = 0; x < 900; x++) if ((y < 8 || y >= 40 || x < 8 || x >= 8 + 8 * INFO_COLS) && pic[(y * 900 + x) * 4 + 1] != 100) bad++;
    T(bad == 0); T(pic[(20 * 900 + 20) * 4 + 3] == 100);
    g_no_upscaler = 1; g_dl.why = NULL; info_text(); T(g_in.len[1] > 10); g_no_upscaler = 0; g_cfg.fg = 0; ID3D11Texture2D_Release(t);
}
static float half(unsigned h) { int e = (h >> 10) & 31, i; float v = (float)(h & 1023) / 1024.0f + (e ? 1.0f : 0.0f); if (!e) e = 1; for (i = e; i < 15; i++) v *= 0.5f; for (i = 15; i < e; i++) v *= 2; return h & 0x8000 ? -v : v; }
static BYTE enc(float v) { float a = v < 0 ? -v : v, s = 0.1f; int i; if (a == 0) return 127; for (i = 0; i < 12; i++) s = (s + a / s) * 0.5f; s *= 0.5f * 255.0f; return (BYTE)(127.0f + (v < 0 ? -s : s) + 0.5f); }
static float t_z[W * W]; static BYTE t_v[W * W * 2]; static unsigned short t_o[W * W * 2];
static void box(int x0, int x1, int y0, int y1, float metres, float vx, float vy) { int x, y; for (y = y0; y < y1; y++) for (x = x0; x < x1; x++) { t_z[y * W + x] = 0.25f / metres; t_v[(y * W + x) * 2] = enc(vx); t_v[(y * W + x) * 2 + 1] = enc(vy); } }
static int mvis(int x, int y, float vx, float vy) { float a = half(t_o[(y * W + x) * 2]) - vx * W, b = half(t_o[(y * W + x) * 2 + 1]) - vy * W; return a < 0.15f && a > -0.15f && b < 0.15f && b > -0.15f; }
static void test_motion(void)   /* VelocityDilate: hair is repaired, a still person beside a moving one is not dragged along */
{
    float M[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 }; ID3D11Texture2D *z, *v; ID3D11ShaderResourceView *zs = NULL, *vs = NULL; int i;
    for (i = 0; i < W * W; i++) t_z[i] = 0.25f / 60.0f;
    box(6, 10, 4, 60, 2.0f, 0.003f, 0); box(10, 16, 4, 60, 2.05f, 0.01f, 0);        /* beard: 30 % of the face's vector */
    box(20, 28, 4, 60, 2.0f, 0, 0); box(28, 34, 4, 32, 3.0f, 0.01f, 0); box(28, 34, 32, 60, 1.0f, 0.01f, 0);   /* still; a walking one behind, and in front */
    box(40, 48, 4, 60, 2.0f, 0, 0.004f); box(48, 54, 4, 60, 0.6f, 0.01f, 0.01f);     /* an opponent, and an arm in front */
    box(56, 58, 4, 60, 30.0f, 0.004f, 0); box(58, 63, 4, 60, 2.0f, 0.01f, 0);        /* hair ends over a far wall */
    z = mktex(W, W, D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R32_FLOAT, D3D11_USAGE_DEFAULT, t_z, W * 4); v = mktex(W, W, D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R8G8_UNORM, D3D11_USAGE_DEFAULT, t_v, W * 2);
    ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)z, NULL, &zs); ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)v, NULL, &vs);
    g_dl.mv = mktex(W, W, D3D11_BIND_RENDER_TARGET, DXGI_FORMAT_R16G16_FLOAT, D3D11_USAGE_DEFAULT, NULL, 0); g_prev_proj[14] = 0.25f; g_vdil = 3;
    mv_pass(D, C, zs, vs, W, W, M, W, W); readback((ID3D11Resource *)g_dl.mv, t_o, W * 4);
    T(mvis(9, 30, 0.01f, 0)); T(mvis(8, 30, 0.01f, 0)); T(mvis(12, 30, 0.01f, 0)); T(mvis(2, 30, 0, 0));
    T(mvis(27, 20, 0, 0)); T(mvis(27, 45, 0, 0)); T(mvis(30, 20, 0.01f, 0));
    T(mvis(47, 30, 0, 0.004f)); T(mvis(50, 30, 0.01f, 0.01f)); T(mvis(57, 30, 0.01f, 0));
    g_vdil = 0; mv_pass(D, C, zs, vs, W, W, M, W, W); readback((ID3D11Resource *)g_dl.mv, t_o, W * 4); T(mvis(9, 30, 0.003f, 0)); g_vdil = -1;
    /* the camera pans (2 % of the width): the still person has the camera's vector and keeps it, sky and walls too */
    M[12] = 0.02f; box(20, 28, 4, 60, 2.0f, 0.02f, 0); box(28, 34, 4, 60, 1.0f, 0.03f, 0);
    ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)v, 0, NULL, t_v, W * 2, 0); ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)z, 0, NULL, t_z, W * 4, 0);
    mv_pass(D, C, zs, vs, W, W, M, W, W); readback((ID3D11Resource *)g_dl.mv, t_o, W * 4); T(mvis(27, 30, 0.02f, 0)); T(mvis(2, 30, 0.02f, 0)); T(mvis(30, 30, 0.03f, 0));
    M[12] = 0.053f; box(20, 28, 4, 60, 2.0f, 0.053f, 0); ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)v, 0, NULL, t_v, W * 2, 0); mv_pass(D, C, zs, vs, W, W, M, W, W); readback((ID3D11Resource *)g_dl.mv, t_o, W * 4);
    T(half(t_o[(30 * W + 24) * 2]) == half(t_o[(30 * W + 2) * 2]) && half(t_o[(30 * W + 24) * 2 + 1]) == 0);   /* exactly the camera's, no rounding error */
    ID3D11DeviceContext_ClearState(C); REL(zs); REL(vs); REL(z); REL(v); REL(g_mv.rtv); g_mv.rtv_of = NULL; REL(g_dl.mv); g_prev_proj[14] = 0;
}
static ID3D11SamplerState *bound(int cs) { ID3D11SamplerState *s = NULL; if (cs) ID3D11DeviceContext_CSGetSamplers(C, 0, 1, &s); else ID3D11DeviceContext_PSGetSamplers(C, 0, 1, &s); if (s) ID3D11SamplerState_Release(s); return s; }
static void test_samplers(void)   /* the mip bias: pixel stage, scene target with depth, and exchanged when the target changes */
{
    static BYTE r[0x10000]; BYTE *old = g_wh_base; ID3D11Texture2D *lo, *hi, *z; ID3D11RenderTargetView *vl = NULL, *vh = NULL; ID3D11DepthStencilView *dv = NULL; ID3D11SamplerState *a = NULL, *b = NULL, *t; D3D11_SAMPLER_DESC d; CtxState s;
    g_wh_base = r; WH(A_RENDERER) = r; *(UINT *)(r + R_RENDER_W) = *(UINT *)(r + R_RENDER_H) = 32; *(UINT *)(r + R_NATIVE_W) = *(UINT *)(r + R_NATIVE_H) = 64; g_cfg.mode = 2;
    if (!g_sc_cs_init) { InitializeCriticalSection(&g_sc_cs); g_sc_cs_init = 1; }
    lo = mktex(32, 32, D3D11_BIND_RENDER_TARGET, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, NULL, 0); hi = mktex(64, 64, D3D11_BIND_RENDER_TARGET, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, NULL, 0); z = mktex(32, 32, D3D11_BIND_DEPTH_STENCIL, DXGI_FORMAT_D32_FLOAT, D3D11_USAGE_DEFAULT, NULL, 0);
    ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)lo, NULL, &vl); ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)hi, NULL, &vh); ID3D11Device_CreateDepthStencilView(D, (ID3D11Resource *)z, NULL, &dv);
    memset(&d, 0, sizeof d); d.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; d.AddressU = d.AddressV = d.AddressW = D3D11_TEXTURE_ADDRESS_WRAP; d.MaxLOD = 1000; d.MaxAnisotropy = 1; d.ComparisonFunc = D3D11_COMPARISON_NEVER;
    ID3D11Device_CreateSamplerState(D, &d, &a); d.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP; ID3D11Device_CreateSamplerState(D, &d, &b);
    hook_ctx(C); g_sc_bias = -1.5f;
    ID3D11DeviceContext_OMSetRenderTargets(C, 1, &vl, dv); ID3D11DeviceContext_PSSetSamplers(C, 0, 1, &a); ID3D11DeviceContext_CSSetSamplers(C, 0, 1, &a);
    t = bound(0); T(t && t != a); if (t) { ID3D11SamplerState_GetDesc(t, &d); T(d.MipLODBias == -1.5f); } T(bound(1) == a);
    ID3D11DeviceContext_OMSetRenderTargets(C, 1, &vl, NULL); T(bound(0) == a);              /* a full-screen pass: the game does not bind the sampler again */
    ID3D11DeviceContext_OMSetRenderTargets(C, 1, &vl, dv); T(bound(0) == t);
    ID3D11DeviceContext_OMSetRenderTargets(C, 0, NULL, dv); T(bound(0) == t);               /* the depth-only pass of the scene */
    ctx_save(C, &s); ID3D11DeviceContext_OMSetRenderTargets(C, 1, &vh, NULL); T(bound(0) == a); ctx_restore(C, &s); T(bound(0) == t && g_sc_on);
    ID3D11DeviceContext_OMSetRenderTargets(C, 1, &vh, NULL); T(bound(0) == a); ID3D11DeviceContext_PSSetSamplers(C, 0, 1, &b); T(bound(0) == b);
    ctx_save(C, &s); ctx_restore(C, &s); T(bound(0) == b && !g_sc_on);
    ID3D11DeviceContext_OMSetRenderTargets(C, 1, &vl, dv); T(bound(0) != b); g_sc_bias = -2; ID3D11DeviceContext_PSSetSamplers(C, 0, 1, &a); t = bound(0); ID3D11SamplerState_GetDesc(t, &d); T(d.MipLODBias == -2.0f);
    g_sc_bias = 0; ID3D11DeviceContext_OMSetRenderTargets(C, 1, &vh, NULL); T(bound(0) == a);   /* DLSS off */
    ID3D11DeviceContext_ClearState(C); REL(vl); REL(vh); REL(dv); REL(lo); REL(hi); REL(z); REL(a); REL(b); g_wh_base = old;
}
void gpu_entry(void)
{
    typedef HRESULT (WINAPI *PFN_Create)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
    HMODULE m = LoadLibraryW(L"d3d11.dll"); PFN_Create create = (PFN_Create)(void *)GetProcAddress(m, "D3D11CreateDevice");
    InitializeCriticalSection(&g_log_cs);
    if (FAILED(create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &D, NULL, &C))) { t_out("FAIL  gpu: no D3D11 device (needs a display: xvfb-run)\n"); ExitProcess(1); }
    test_sharpen(); test_info(); test_motion(); test_samplers();
    t_out(t_fail ? "FAIL  gpu test: " : "ok    gpu test: "); t_num(t_n - t_fail); t_out(" checks passed"); if (t_fail) t_out(" (some FAILED, see above)"); t_out("\n");
    ExitProcess((UINT)t_fail);
}
