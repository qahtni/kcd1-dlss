/* gpu_test.c: the plugin's own drawing passes on a real D3D11 device (Wine's wined3d on a virtual display), checked pixel by pixel.
 *   sharpen(): Sharpness 0 hands DLSS's output through; flat areas and alpha stay as they are; an edge gets steeper, more with more strength;
 *              nothing is pushed to black or white; no reference is left over.
 *   HDR: fold and unfold give the same picture back up to 25 times paper white, DLSS's input stays in 0..1, sharpening a highlight invents nothing.
 *   With "proxy" on the command line: motion blur and screen effects through a context that wraps the real one, both hooked (ReShade).
 *   hook_ctx(): a context whose function table another plugin has replaced (as KCDHDR does) is neither hooked twice nor lost.
 * Cannot test: DLSS itself, the game. Run: see ../test.sh. Exit code is nonzero on failure. */
#include "../kcd_dlss.c"
static int t_fail, t_n;
#include "finish_d3d_test.h"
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
    g_cfg.sharpness = 0; T(sharpen(D, C, 0) == (ID3D11Resource *)g_dl.out); T(g_dl.shp == NULL);
    g_cfg.sharpness = 0.3f; r = sharpen(D, C, 0); T(r != NULL && r == (ID3D11Resource *)g_dl.shp); readback(r, dst, W * 4);
    g_cfg.sharpness = 0.9f; r = sharpen(D, C, 0); T(r == (ID3D11Resource *)g_dl.shp); readback(r, dst2, W * 4);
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
static unsigned short tohalf(float v) { int e = 15; if (v < 0.0001f) return 0; while (v >= 2) { v *= 0.5f; e++; } while (v < 1) { v *= 2; e--; } return (unsigned short)(e << 10 | (int)((v - 1) * 1024.0f + 0.5f)); }
static unsigned short t_h[W * W * 4], t_f[W * W * 4], t_u[W * W * 4];
static void test_hdr(void)
{
    static const float tint[4][3] = { { 1, 1, 1 }, { 1, 0.6f, 0.2f }, { 0.2f, 0.5f, 1 }, { 1, 0.02f, 0.02f } }; int x, y, c, bad = 0, over = 0, low = 0, wrong = 0; float worst = 0, v = 0, top = 0; ID3D11Texture2D *col; ID3D11ShaderResourceView *cs = NULL; ID3D11Resource *r;
    for (y = 0; y < W; y++) for (v = 0.004f, x = 0; x < W; x++, v *= 1.149f) for (c = 0; c < 4; c++) t_h[(y * W + x) * 4 + c] = tohalf(c == 3 ? 1 : v * tint[y / 16][c]);   /* 0.004 .. 25 */
    col = mktex(W, W, D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, t_h, W * 8); ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)col, NULL, &cs);
    g_dl.nw = g_dl.nh = W; T(out_make(D, W, W, DXGI_FORMAT_R16G16B16A16_FLOAT)); r = hdr_fold(D, C, cs, W, W); T(r != NULL && r == (ID3D11Resource *)g_dl.fin); if (!r) return;
    readback(r, t_f, W * 8); ID3D11DeviceContext_CopyResource(C, (ID3D11Resource *)g_dl.out, r);   /* a DLSS that changes nothing */
    g_cfg.sharpness = 0; r = sharpen(D, C, 1); T(r == (ID3D11Resource *)g_dl.shp); readback(r, t_u, W * 8);
    for (y = 0; y < W; y++) for (x = 0; x < W; x++) for (c = 0; c < 3; c++) {
        float a = half(t_h[(y * W + x) * 4 + c]), f = half(t_f[(y * W + x) * 4 + c]), u = half(t_u[(y * W + x) * 4 + c]), m = half(t_h[(y * W + x) * 4 + (y / 16 == 2 ? 2 : 0)]), d = u > a ? u - a : a - u;
        if (f >= 1) over++; if (m < 0.85f && (f > a * 0.701f + 0.0001f || f < a * 0.699f - 0.0001f)) low++; if (a > 0.01f && d / a > worst) worst = d / a; if (d > a * 0.02f + 0.0005f) bad++; if (a > top) top = a;
        if (x && c == 0 && half(t_u[(y * W + x - 1) * 4]) > u) wrong++;
    }
#ifdef KCDDLSS_DEBUG
    T(half8(0x3c00) == 255 && half8(0x4900) == 255 && half8(0x3800) == 127 && half8(0x3400) == 63 && half8(0xbc00) == 0 && half8(0) == 0 && half8(0x3bff) == 254);
#endif
    T(over == 0); T(low == 0); T(bad == 0); T(wrong == 0); T(top > 20);
    t_out("note  gpu: HDR there and back, brightest "); t_num((int)top); t_out(", largest difference "); t_num((int)(worst * 10000)); t_out(" / 10000\n");
    /* a sharp edge between 0.5 and 12: the sharpened sides stay between them */
    for (y = 0; y < W; y++) for (x = 0; x < W; x++) for (c = 0; c < 4; c++) t_h[(y * W + x) * 4 + c] = tohalf(c == 3 ? 1 : x < 32 ? 0.5f : 12.0f);
    ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)col, 0, NULL, t_h, W * 8, 0); r = hdr_fold(D, C, cs, W, W); ID3D11DeviceContext_CopyResource(C, (ID3D11Resource *)g_dl.out, r);
    g_cfg.sharpness = 0.9f; readback(sharpen(D, C, 1), t_u, W * 8); for (bad = 0, x = 0; x < W * W * 4; x++) if ((x & 3) != 3) { v = half(t_u[x]); if (v < 0 || v > 20) bad++; }
    T(bad == 0); T(half(t_u[(30 * W + 10) * 4]) < 0.51f && half(t_u[(30 * W + 10) * 4]) > 0.49f); T(half(t_u[(30 * W + 50) * 4]) > 11.8f && half(t_u[(30 * W + 50) * 4]) < 12.2f);
    t_out("note  gpu: HDR edge 0.50|12.0 sharpened to "); t_num((int)(half(t_u[(30 * W + 31) * 4]) * 100)); t_out("|"); t_num((int)(half(t_u[(30 * W + 32) * 4]) * 100)); t_out(" / 100\n");
    g_cfg.sharpness = 0; ID3D11DeviceContext_ClearState(C); dl_release_feature(); T(g_dl.fin == NULL && g_dl.finrtv == NULL); REL(cs); REL(col);
}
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
/* nothing bound at all; wined3d keeps the UAVs when only targets are set, Windows drops them */
static void om_none(void) { ID3D11UnorderedAccessView *no[8] = { 0 }; UINT k[8] = { 0 }; ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(C, 0, NULL, NULL, 0, 8, no, k); }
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
    {   /* outputs with UAVs beside them, with a gap; none lost, no reference left over */
        D3D11_TEXTURE2D_DESC ud; ID3D11Texture2D *ut = NULL; ID3D11UnorderedAccessView *u = NULL, *list[3] = { 0 }, *got[7] = { 0 }; ID3D11RenderTargetView *r0 = NULL, *r1 = NULL; ULONG n0, n1; int i; const UINT k3[3] = { (UINT)-1, (UINT)-1, (UINT)-1 };
        memset(&ud, 0, sizeof ud); ud.Width = ud.Height = 64; ud.MipLevels = ud.ArraySize = 1; ud.Format = DXGI_FORMAT_R32_FLOAT; ud.SampleDesc.Count = 1; ud.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        T(SUCCEEDED(ID3D11Device_CreateTexture2D(D, &ud, NULL, &ut)) && SUCCEEDED(ID3D11Device_CreateUnorderedAccessView(D, (ID3D11Resource *)ut, NULL, &u)));
        list[0] = NULL; list[1] = u; ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(C, 1, &vh, NULL, 1, 2, list, k3);
        IUnknown_AddRef((IUnknown *)u); n0 = IUnknown_Release((IUnknown *)u);
        ctx_save(C, &s); T(s.om.nrt == 1 && s.om.nuav == 2 && s.om.uav[1] == u); om_none(); ctx_restore(C, &s);
        ID3D11DeviceContext_OMGetRenderTargetsAndUnorderedAccessViews(C, 1, &r0, NULL, 1, 7, got); T(r0 == vh); T(got[1] == u); T(!got[0] && !got[2]); REL(r0); for (i = 0; i < 7; i++) REL(got[i]);
        IUnknown_AddRef((IUnknown *)u); n1 = IUnknown_Release((IUnknown *)u); T(n0 == n1);
        om_none();
        ID3D11DeviceContext_OMSetRenderTargets(C, 1, &vh, NULL); ctx_save(C, &s); T(s.om.nrt == 1 && !s.om.nuav); ctx_restore(C, &s); ID3D11DeviceContext_OMGetRenderTargets(C, 1, &r1, NULL); T(r1 == vh); REL(r1);
        REL(u); REL(ut);
    }
    ID3D11DeviceContext_OMSetRenderTargets(C, 1, &vl, dv); T(bound(0) != b); g_sc_bias = -2; ID3D11DeviceContext_PSSetSamplers(C, 0, 1, &a); t = bound(0); ID3D11SamplerState_GetDesc(t, &d); T(d.MipLODBias == -2.0f);
    g_sc_bias = 0; ID3D11DeviceContext_OMSetRenderTargets(C, 1, &vh, NULL); T(bound(0) == a);   /* DLSS off */
    ID3D11DeviceContext_ClearState(C); REL(vl); REL(vh); REL(dv); REL(lo); REL(hi); REL(z); REL(a); REL(b); g_wh_base = old;
}
/* a context that wraps the real one, as ReShade's: every function calls the same one of the real context through its table */
static struct { void **vt; ID3D11DeviceContext *real; } g_px;
static ID3D11DeviceContext *px_make(ID3D11DeviceContext *real)
{
    BYTE *c = VirtualAlloc(NULL, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE), *q; void **vt = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); int i, k;
    static const BYTE code[10] = { 0x48, 0x8b, 0x49, 0x08, 0x48, 0x8b, 0x01, 0xff, 0xa0, 0 };   /* rcx = this->real; jmp [vtable + 8 * i] */
    for (i = 0; i < 160; i++) { q = c + 16 * i; for (k = 0; k < 9; k++) q[k] = code[k]; *(DWORD *)(q + 9) = (DWORD)(8 * i); vt[i] = q; }
    g_px.vt = vt; g_px.real = real; return (ID3D11DeviceContext *)&g_px;
}
static void test_table(void)   /* after test_samplers: the context is hooked */
{
    static void *plain[160]; void **ours = *(void ***)C, **theirs; BYTE *code = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); ID3D11SamplerState *a = NULL, *s = NULL; D3D11_SAMPLER_DESC d; int i, n = g_ctxh_n; static void *tab[160]; void *p; ID3D11Device *D2 = NULL; ID3D11DeviceContext *C2 = NULL;
    { typedef HRESULT (WINAPI *PFN_Create)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);   /* the game makes more devices in between */
      PFN_Create create = (PFN_Create)(void *)GetProcAddress(GetModuleHandleW(L"d3d11.dll"), "D3D11CreateDevice"); T(SUCCEEDED(create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &D2, NULL, &C2)));
      if (C2) { static void *other[160]; void **was = *(void ***)C2; for (i = 0; i < 115; i++) other[i] = was[i]; other[10] = (void *)g_ctxh[0].ss[0]; *(void ***)C2 = other; hook_ctx(C2); T(other[10] == (void *)my_PSSetSamplers); n = g_ctxh_n; *(void ***)C2 = was; } }
    memset(&d, 0, sizeof d); d.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; d.AddressU = d.AddressV = d.AddressW = D3D11_TEXTURE_ADDRESS_WRAP; d.MaxLOD = 1000; d.MaxAnisotropy = 1; d.ComparisonFunc = D3D11_COMPARISON_NEVER; ID3D11Device_CreateSamplerState(D, &d, &a);
    for (i = 0; i < 115; i++) { p = &ours[i]; code[i * 16] = 0x48; code[i * 16 + 1] = 0xb8; memcpy(code + i * 16 + 2, &p, 8); code[i * 16 + 10] = 0xff; code[i * 16 + 11] = 0x20; tab[i] = code + i * 16; plain[i] = ours[i]; }   /* mov rax, &ours[i]; jmp [rax] */
    theirs = tab; *(void ***)C = theirs; hook_ctx(C);
    T(g_vt_over == theirs && g_vt_under == ours); T(theirs[33] == code + 33 * 16 && theirs[10] == code + 10 * 16); T(g_ctxh_n == n); T(ctxh_find(C) == 0);
    ID3D11DeviceContext_PSSetSamplers(C, 0, 1, &a); ID3D11DeviceContext_PSGetSamplers(C, 0, 1, &s); T(s == a); REL(s);   /* an endless loop would end here */
    ID3D11DeviceContext_OMSetRenderTargets(C, 0, NULL, NULL);
    { DWORD o; VirtualProtect(&ours[33], 8, PAGE_READWRITE, &o); ours[33] = (void *)g_ctxh[0].omrt; VirtualProtect(&ours[33], 8, PAGE_READONLY, &o); } hook_ctx(C); T(ours[33] == (void *)my_OMSetRT);
    { MEMORY_BASIC_INFORMATION m; T(VirtualQuery(&ours[33], &m, sizeof m) && (m.Protect & 0xcc)); }   /* and not locked again: another program may be about to write there */                                   /* the runtime put its own back: repaired behind their table */
    *(void ***)C = ours; hook_ctx(C); T(g_ctxh_n == n);
    for (i = 0; i < 6; i++) { static const int ix[6] = { 10, 26, 32, 61, 65, 70 }; plain[ix[i]] = (void *)g_ctxh[0].ss[i]; } plain[33] = (void *)g_ctxh[0].omrt; plain[34] = (void *)g_ctxh[0].omrtuav; plain[36] = (void *)g_ctxh[0].omds;
    *(void ***)C = plain; hook_ctx(C); T(plain[33] == (void *)my_OMSetRT && g_ctxh_n == n + 1 && g_reach == NULL);          /* one that goes past us: hooked as before */
    ID3D11DeviceContext_PSSetSamplers(C, 0, 1, &a); *(void ***)C = ours; ID3D11DeviceContext_ClearState(C); REL(a); REL(C2); REL(D2);
}
/* ENB's context with KCDHDR's table over it: a call comes to us with a table we have never seen. It has to go on to ENB's function, not to that of the first context we know. */
static void test_table_wrapped(void)
{
    ID3D11DeviceContext *p = px_make(C); void **wrap = *(void ***)p, *f = wrap[33]; static void *tab[160]; int i, n; BYTE *code = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); void *e;
    hook_ctx(p); n = ctxh_find(p); T(n > 0 && wrap[33] == (void *)my_OMSetRT && (void *)g_ctxh[n].omrt == f);
    for (i = 0; i < 160; i++) { e = &wrap[i]; code[i * 16] = 0x48; code[i * 16 + 1] = 0xb8; memcpy(code + i * 16 + 2, &e, 8); code[i * 16 + 10] = 0xff; code[i * 16 + 11] = 0x20; tab[i] = code + i * 16; }
    *(void ***)p = tab; T(ctxh_find(p) == n);
    if (ctxh_find(p) == n) { ID3D11DeviceContext_OMSetRenderTargets(p, 0, NULL, NULL); ID3D11DeviceContext_PSSetSamplers(p, 0, 0, NULL); T(ctx_real(p) == C); }
    hook_ctx(p); T(ctxh_find(p) == n && tab[33] == code + 33 * 16); ID3D11DeviceContext_OMSetRenderTargets(p, 0, NULL, NULL);   /* and after it has been looked at */
}
static void test_blur(void)   /* depth of field: one glowing pixel does not get through the halving step, everything else as the game has it */
{
    static unsigned short in[W * W * 4], o[W / 2 * (W / 2) * 4]; static const float two[4] = { 0.5f, 2, 0, 0 }, wrong[4] = { 9, 9, 9, 9 };
    ID3D11Texture2D *sc, *t[3]; ID3D11ShaderResourceView *v = NULL, *sr[2] = { 0 }, *now = NULL; ID3D11RenderTargetView *rt[4] = { 0 }, *was = NULL; int x, y, i, bad = 0, mode = g_cfg.mode; float peak = 0, f;
    for (y = 0; y < W; y++) for (x = 0; x < W; x++) for (i = 0; i < 4; i++) in[(y * W + x) * 4 + i] = tohalf(i == 3 ? 1 : x >= 48 ? 40.0f : 0.5f);   /* right: a large bright area */
    for (i = 0; i < 3; i++) in[(20 * W + 20) * 4 + i] = tohalf(400);
    sc = mktex(W, W, D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, in, W * 8); ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)sc, NULL, &v);
    for (i = 0; i < 3; i++) { t[i] = mktex(W / 2, W / 2, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, i == 2 ? DXGI_FORMAT_R16G16_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, NULL, 0); ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)t[i], NULL, &rt[i]); }
    ID3D11DeviceContext_ClearState(C); g_cfg.mode = 0; g_cfg.blur = 1; sr[1] = v;
#define STEP() do { ID3D11DeviceContext_ClearRenderTargetView(C, rt[0], wrong); ID3D11DeviceContext_ClearRenderTargetView(C, rt[1], wrong); ID3D11DeviceContext_ClearRenderTargetView(C, rt[2], two); \
        dof_watch(C, 3, rt); ID3D11DeviceContext_OMSetRenderTargets(C, 3, rt, NULL); ID3D11DeviceContext_PSSetShaderResources(C, 0, 2, sr); dof_watch(C, 0, NULL); } while (0)
    STEP(); T(g_dof.n == 1 && !g_dof.failed && !g_dof.pend);
    ID3D11DeviceContext_OMGetRenderTargets(C, 1, &was, NULL); ID3D11DeviceContext_PSGetShaderResources(C, 1, 1, &now); T(was == rt[0]); T(now == v); REL(was); REL(now);   /* the game's bindings are back */
    readback((ID3D11Resource *)t[1], o, W / 2 * 8);
    for (y = 0; y < W / 2; y++) for (x = 0; x < W / 2; x++) { f = half(o[(y * W / 2 + x) * 4]); if (half(o[(y * W / 2 + x) * 4 + 3]) != 2) bad++; if (x >= 8 && x <= 11 && y >= 8 && y <= 11) { if (f > peak) peak = f; } else if (x < 22 && (f < 0.99f || f > 1.01f)) bad++; else if (x > 24 && (f < 79 || f > 81)) bad++; }
    T(bad == 0); T(peak < 2.4f); t_out("note  gpu: blur, one pixel of 400 in 0.5: "); t_num((int)(peak * 100)); t_out(" % (the game: 8090)\n");
    readback((ID3D11Resource *)t[0], o, W / 2 * 8); T(half(o[3]) == 0.5f); f = half(o[0]); T(f > 0.24f && f < 0.26f);
    g_cfg.blur = 0; STEP(); T(g_dof.n == 1); g_cfg.blur = 1; g_cfg.mode = MODE_NATIVE; STEP(); T(g_dof.n == 1); g_cfg.mode = 0;
    { ID3D11ShaderResourceView *h = NULL; ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)t[0], NULL, &h); ID3D11DeviceContext_ClearState(C); sr[1] = h; STEP(); T(g_dof.n == 1); REL(h); }   /* a gather step: half-size input */
    ID3D11DeviceContext_ClearState(C); g_cfg.mode = mode; REL(g_dof.sizes); g_dof.of = NULL; REL(v); REL(sc); for (i = 0; i < 3; i++) { REL(rt[i]); REL(t[i]); }
#undef STEP
}
/* the background's average over the frames: noise goes, moved things leave no trail, a cut and a gap start again, a turning camera finds the old place. Before test_table, like test_blur */
static void test_avg(void)
{
    enum { S = W / 2 }; static unsigned short in[S * S * 4], o[S * S * 4]; static float zb[W * W]; static float cam[32]; static const float keep[4] = { 7, 7, 7, 7 }; void *va = g_addr[A_POST_VIEW], *pa = g_addr[A_POST_PROJ]; unsigned int fr0 = g_dl.frames; int x, y, i, f, bad, mode = g_cfg.mode; float v, lo, hi;
    ID3D11Texture2D *t, *z; ID3D11RenderTargetView *rt = NULL; ID3D11ShaderResourceView *zv = NULL; const float n = 0.25f, fr = 1000; float *V, *P; double a[16], b[16]; float M[16];
    for (i = 0; i < W * W; i++) zb[i] = 20.0f / fr;                                 /* a wall 20 m away */
    t = mktex(S, S, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, NULL, 0); z = mktex(W, W, D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R32_FLOAT, D3D11_USAGE_DEFAULT, zb, W * 4);
    ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)t, NULL, &rt); ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)z, NULL, &zv);
    g_cfg.mode = 0; T(dof_init(D)); T(g_dof.avg != NULL); avg_free();
    V = cam; P = cam + 16; g_addr[A_POST_VIEW] = (void *)V; g_addr[A_POST_PROJ] = (void *)P;
    memset(cam, 0, sizeof cam); V[0] = V[5] = V[10] = V[15] = 1; P[0] = P[5] = 1; P[10] = n / (fr - n); P[11] = -1; P[14] = n * fr / (fr - n);   /* near = 1, far = 0 */
    memcpy(g_prev_view, V, 64); memcpy(g_prev_proj, P, 64); memset(g_prev_cam, 0, sizeof g_prev_cam); g_have_prev = 1; g_cam_t.QuadPart = 0;
#define FILL(e) do { for (y = 0; y < S; y++) for (x = 0; x < S; x++) for (i = 0; i < 4; i++) in[(y * S + x) * 4 + i] = tohalf(e); ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)t, 0, NULL, in, S * 8, 0); } while (0)
#define AVG() do { g_dl.frames++; ID3D11DeviceContext_ClearState(C); avg_pass(D, C, rt, zv, S, S); } while (0)
#define AT(px, py) half(o[((py) * S + (px)) * 4])
    FILL(1.0f); AVG(); readback((ID3D11Resource *)t, o, S * 8); T(AT(3, 3) == 1 && g_dof.hn == 1);   /* the first frame: as it is */
    for (f = 1; f < 40; f++) { FILL(((x * 7 + y * 5 + f * 3) & 3) == 0 ? 4.0f : 0.0f); AVG(); }      /* one of four pixels is lit, another one in every frame */
    readback((ID3D11Resource *)t, o, S * 8); for (lo = 9, hi = 0, y = 2; y < S - 2; y++) for (x = 2; x < S - 2; x++) { v = AT(x, y); if (v < lo) lo = v; if (v > hi) hi = v; }
    T(lo > 0.6f && hi < 1.6f); t_out("note  gpu: background of 0 and 4 with the mean 1: "); t_num((int)(lo * 100)); t_out(" to "); t_num((int)(hi * 100)); t_out(" %\n");
    FILL(9.0f); AVG(); readback((ID3D11Resource *)t, o, S * 8); T(AT(9, 9) == 9);                    /* something else is there now: no trail */
    FILL(x < S / 2 ? 1.0f : 3.0f); g_dl.frames++; AVG(); T(g_dof.hn == 1); readback((ID3D11Resource *)t, o, S * 8); T(AT(3, 3) == 1);   /* a frame without the blur: from the start */
    FILL((x & 1) ? 2.0f : 0.0f); V[12] = 50; AVG(); T(g_dof.hn == 1); readback((ID3D11Resource *)t, o, S * 8); T(AT(3, 3) == 2 && AT(4, 3) == 0); V[12] = 0;   /* a cut */
    g_avg = 0; AVG(); T(g_dof.hn == 0); g_avg = 1;                                /* off */
    /* the camera turns by exactly two pixels: the ramp of the frame before is found two pixels further, not where it was. The new frame shows it with the pattern reversed in time */
    FILL((float)x); AVG(); { float q = 4.0f / S, c2 = 1 / (1 + 0.5f * q * q), s2 = q * c2; V[0] = c2; V[2] = -s2; V[8] = s2; V[10] = c2; }
    m4d_from(a, V, P); m4d_from(b, g_prev_view, g_prev_proj); build_reprojection(M, a, b); v = P[10] / P[11] * (1 - fr / 20.0f); T(v > 0.0122f && v < 0.0123f);   /* the depth the projection gives at 20 m */
    { float u = 0.5f + 0.5f / S, w = 0.5f, qx = u * M[0] + w * M[4] + v * M[8] + M[12], qw = u * M[3] + w * M[7] + v * M[11] + M[15], dx = (qx / qw - u) * S; int dir = dx > 0 ? 1 : -1; T(dx * dir > 1.7f && dx * dir < 2.3f);
      FILL((float)(x + 2 * dir < 0 ? 0 : x + 2 * dir)); AVG(); T(g_dof.hn == 2); readback((ID3D11Resource *)t, o, S * 8); for (bad = 0, x = S / 2 - 3; x < S / 2 + 3; x++) { v = AT(x, S / 2) - (float)(x + 2 * dir); if (v < -0.25f || v > 0.25f) bad++; } T(bad == 0); }
    ID3D11DeviceContext_ClearRenderTargetView(C, rt, keep); { ID3D11ShaderResourceView *none = NULL; T(none == NULL); g_dl.frames++; avg_pass(D, C, rt, NULL, S, S); T(g_dof.hn == 0); }   /* no depth: untouched */
    readback((ID3D11Resource *)t, o, S * 8); T(AT(3, 3) == 7);
    ID3D11DeviceContext_ClearState(C); avg_free(); T(!g_dof.t[0] && !g_dof.v[1]); g_addr[A_POST_VIEW] = va; g_addr[A_POST_PROJ] = pa; g_dl.frames = fr0; g_have_prev = 0; g_cfg.mode = mode; REL(rt); REL(zv);
    IUnknown_AddRef((IUnknown *)t); T(IUnknown_Release((IUnknown *)t) == 1); REL(t); IUnknown_AddRef((IUnknown *)z); T(IUnknown_Release((IUnknown *)z) == 1); REL(z);
#undef FILL
#undef AVG
#undef AT
}
static void test_edge(void)   /* depth of field, last step: a hair strand without depth and the empty blurred layer beside it get the scene back. After test_table: through the real hook */
{
    static unsigned short in[W * W * 4], o[W * W * 4], l[W / 2 * (W / 2) * 4]; static float zb[W * W]; static const float cb[16] = { 3, 1, 9, 2,  1 / 3.0f, -1, -1 / 3.0f, 1,  0.25f, 1, 1, 1,  W, W, 0.5f / W, 0.5f / W }, five[4] = { 5, 5, 5, 0.25f };
    ID3D11Texture2D *t[5]; ID3D11ShaderResourceView *sr[5] = { 0 }; ID3D11RenderTargetView *rt = NULL, *was = NULL; ID3D11Buffer *b = NULL, *bw = NULL; ID3D11SamplerState *sm = NULL; D3D11_SAMPLER_DESC sd; D3D11_BUFFER_DESC bd; D3D11_SUBRESOURCE_DATA in0; int x, y, i, bad = 0; unsigned int n = g_dof.ne; float f;
#define AT(X, Y, I) half(o[((Y) * W + (X)) * 4 + (I)])
    for (y = 0; y < W; y++) for (x = 0; x < W; x++) { zb[y * W + x] = x < W / 2 ? 1.0f : 100.0f; for (i = 0; i < 4; i++) in[(y * W + x) * 4 + i] = tohalf(i == 3 ? 1 : x < W / 2 || (y == 30 && x < W / 2 + 6) ? 0.1f : 1.0f); }   /* left: hair in focus, one strand of it over the wall */
    for (y = 0; y < W / 2; y++) for (x = 0; x < W / 2; x++) for (i = 0; i < 4; i++) l[(y * W / 2 + x) * 4 + i] = tohalf(x <= W / 4 ? (i == 3 ? 0.00001f : 0) : i == 3 ? 2 : 1.6f);   /* blurred wall 0.8, empty beside the hair */
    t[0] = mktex(W, W, D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R32_FLOAT, D3D11_USAGE_DEFAULT, zb, W * 4); t[2] = mktex(W / 2, W / 2, D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, l, W / 2 * 8);
    memset(l, 0, sizeof l); t[1] = mktex(W / 2, W / 2, D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, l, W / 2 * 8); t[4] = mktex(W, W, D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, in, W * 8);
    t[3] = mktex(W, W, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, NULL, 0); ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)t[3], NULL, &rt);
    for (i = 0; i < 5; i++) if (i != 3) ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)t[i], NULL, &sr[i]);
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 64; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; in0.pSysMem = cb; ID3D11Device_CreateBuffer(D, &bd, &in0, &b);
    memset(&sd, 0, sizeof sd); sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.ComparisonFunc = D3D11_COMPARISON_NEVER; ID3D11Device_CreateSamplerState(D, &sd, &sm);
#define LAST() do { ID3D11DeviceContext_ClearState(C); g_dof.w = g_dof.h = W; g_dof.after = 0; ID3D11DeviceContext_ClearRenderTargetView(C, rt, five); ID3D11DeviceContext_OMSetRenderTargets(C, 1, &rt, NULL); ID3D11DeviceContext_PSSetShaderResources(C, 0, 5, sr); \
        ID3D11DeviceContext_PSSetConstantBuffers(C, 0, 1, &b); ID3D11DeviceContext_PSSetSamplers(C, 2, 1, &sm); g_dof.after = 24; ID3D11DeviceContext_OMSetRenderTargets(C, 0, NULL, NULL); } while (0)
    T(g_dof.edge != NULL && g_dof.mix != NULL); LAST(); T(g_dof.ne == n + 1); T(g_dof.after == 0);   /* once: its own target change does not start it again */
    ID3D11DeviceContext_PSGetConstantBuffers(C, 0, 1, &bw); T(bw == b); REL(bw); ID3D11DeviceContext_OMGetRenderTargets(C, 1, &was, NULL); T(was == NULL); REL(was);
    readback((ID3D11Resource *)t[3], o, W * 8);
    T((f = AT(W / 2 + 4, 30, 0)) > 0.099f && f < 0.2f); T((f = AT(W / 2 + 4, 20, 0)) > 4.99f); T((f = AT(W / 2, 20, 0)) > 0.99f && f < 1.01f); T(AT(W / 2, 20, 3) == 0.25f);   /* strand back, wall beside it left alone, empty layer: scene; alpha kept */
    for (y = 0; y < W; y++) for (x = 0; x < W; x++) if ((x < W / 2 || x > W / 2 + 7) && AT(x, y, 0) != 5) bad++;
    T(bad == 0);   /* in focus, and all of the wall away from the hair */
    n = g_dof.ne; { ID3D11ShaderResourceView *k = sr[4]; sr[4] = NULL; LAST(); T(g_dof.ne == n && g_dof.after == 23); sr[4] = k; }   /* another step */
    g_edge = 0; LAST(); T(g_dof.ne == n && g_dof.after == 0); g_edge = 1; g_dof.after = 0;
    ID3D11DeviceContext_ClearState(C); REL(rt); REL(b); REL(sm); for (i = 0; i < 5; i++) { REL(sr[i]); REL(t[i]); }
#undef LAST
#undef AT
}
/* motion blur after the upscaler: the game's step is found by its order and gets no target, its inputs are kept, and our pass draws the same blur. After test_table: through the real hook */
#define MW 320
#define MH 208
static BYTE m_vel[MW * MH * 4], m_tile[16 * 16 * 4], m_in[MW * 2 * MH * 2 * 4], m_out[MW * 2 * MH * 2 * 4];
static BYTE m_enc(float v) { float e = v < 0 ? -v : v, q = e; int i; if (e > 0) for (i = 0; i < 40; i++) q = 0.5f * (q + e / q); return (BYTE)(((v < 0 ? -q : q) * 0.5f + 127.0f / 255) * 255 + 0.5f); }
static void m_set(float vx, float vy) { int i; float n = vx * vx + vy * vy, q = 1; BYTE x = m_enc(vx), y = m_enc(vy), z; if (n > 0) { for (i = 0; i < 40; i++) q = 0.5f * (q + n / q); n = q * 32; q = 1; for (i = 0; i < 40; i++) q = 0.5f * (q + n / q); } else q = 0; z = q > 1 ? 255 : (BYTE)(q * 255 + 0.5f);
    for (i = 0; i < MW * MH; i++) { m_vel[i * 4] = x; m_vel[i * 4 + 1] = y; m_vel[i * 4 + 2] = z; m_vel[i * 4 + 3] = 20; } for (i = 0; i < 256; i++) { m_tile[i * 4] = x; m_tile[i * 4 + 1] = y; m_tile[i * 4 + 2] = z; } }
static void test_mblur(void)
{
    enum { STRIP, TILE1, TILE2, VEL, SCENE, HALF, COPY, NT }; const UINT b = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; const DXGI_FORMAT u8 = DXGI_FORMAT_R8G8B8A8_UNORM, f16 = DXGI_FORMAT_R16G16B16A16_FLOAT;
    ID3D11Texture2D *t[NT], *up; ID3D11RenderTargetView *rt[NT], *now; ID3D11ShaderResourceView *sr[NT]; ID3D11Resource *r; int i, x, y, c, bad, mode = g_cfg.mode; const int P = MW * 2; BYTE *q;
    ID3D11DeviceContext_ClearState(C); g_cfg.mode = 3; g_cfg.mblur = 1; g_dl.jx = g_dl.jy = 0; m_set(0, 0);
    t[STRIP] = mktex(16, MH, b, u8, D3D11_USAGE_DEFAULT, NULL, 0); t[TILE1] = mktex(16, 16, b, u8, D3D11_USAGE_DEFAULT, NULL, 0); t[TILE2] = mktex(16, 16, b, u8, D3D11_USAGE_DEFAULT, m_tile, 64);
    t[VEL] = mktex(MW, MH, b, u8, D3D11_USAGE_DEFAULT, m_vel, MW * 4); t[SCENE] = mktex(MW, MH, b, f16, D3D11_USAGE_DEFAULT, NULL, 0); t[HALF] = mktex(MW / 2, MH / 2, b, f16, D3D11_USAGE_DEFAULT, NULL, 0); t[COPY] = mktex(MW, MH, b, DXGI_FORMAT_R11G11B10_FLOAT, D3D11_USAGE_DEFAULT, NULL, 0);
    for (i = 0; i < NT; i++) { rt[i] = NULL; sr[i] = NULL; T(SUCCEEDED(ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)t[i], NULL, &rt[i]))); T(SUCCEEDED(ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)t[i], NULL, &sr[i]))); }
    for (y = 0; y < MH * 2; y++) for (x = 0; x < P; x++) { q = &m_in[(y * P + x) * 4]; q[0] = q[1] = q[2] = (BYTE)(x < P / 2 ? 60 : 180); if (y < 60) q[0] = q[1] = q[2] = (BYTE)(y < 30 ? 60 : 180); q[3] = (BYTE)x; }
    up = mktex(P, MH * 2, b, u8, D3D11_USAGE_DEFAULT, m_in, P * 4);
#define BIND(k) do { ID3D11DeviceContext_OMSetRenderTargets(C, 1, &rt[k], NULL); ID3D11DeviceContext_OMSetRenderTargets(C, 1, &rt[k], NULL); } while (0)   /* twice, as the game does */
#define INP(n, k) ID3D11DeviceContext_PSSetShaderResources(C, n, 1, &sr[k])
#define SEEN() (now = NULL, ID3D11DeviceContext_OMGetRenderTargets(C, 1, &now, NULL), x = now != NULL, now ? (void)ID3D11RenderTargetView_Release(now) : (void)0, x)
#define FRAME() do { ID3D11DeviceContext_ClearState(C); BIND(VEL); BIND(STRIP); INP(0, VEL); BIND(TILE1); INP(0, STRIP); BIND(TILE2); INP(0, TILE1); BIND(SCENE); INP(1, VEL); INP(2, TILE2); } while (0)
    g_mb.run = 0; FRAME(); T(SEEN()); BIND(HALF); T(!g_mb.have);                    /* no picture from the upscaler yet: the game's step runs */
    r = mb_pass(D, C, (ID3D11Resource *)up, 0); T(r == (ID3D11Resource *)up); T(g_mb.run == 1);
    FRAME(); T(!SEEN()); T(!g_mb.have); BIND(HALF); T(SEEN()); T(g_mb.have && g_mb.step == 0 && !g_mb.run);
    FRAME(); T(SEEN()); BIND(HALF);                                                 /* the upscaler was not called in between: not hidden again */
    r = mb_pass(D, C, (ID3D11Resource *)up, 0); T(r == (ID3D11Resource *)g_mb.out && r); T(!g_mb.have && !g_mb.vel && !g_mb.tile);
    readback(r, m_out, P * 4); for (bad = 0, i = 0; i < (int)sizeof m_out; i++) if (m_out[i] != m_in[i]) bad++;
    T(bad == 0);                                                                    /* nothing moves: the same picture */
#define NEWVEL(vx, vy) do { m_set(vx, vy); ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)t[VEL], 0, NULL, m_vel, MW * 4, 0); ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)t[TILE2], 0, NULL, m_tile, 64, 0); } while (0)
    NEWVEL(0.05f, 0); FRAME(); T(!SEEN()); BIND(HALF); r = mb_pass(D, C, (ID3D11Resource *)up, 0); readback(r, m_out, P * 4);   /* 32 pixels to the side */
    y = 200; for (bad = 0, x = P / 2 - 24; x < P / 2 + 24; x++) if (m_out[(y * P + x + 1) * 4] + 6 < m_out[(y * P + x) * 4]) bad++;
    T(bad == 0); T(m_out[(y * P + P / 2 - 24) * 4] == 60 && m_out[(y * P + P / 2 + 24) * 4] == 180); T(m_out[(y * P + P / 2 - 8) * 4] > 70 && m_out[(y * P + P / 2 + 8) * 4] < 178);   /* a ramp about 32 pixels wide */
    for (bad = 0, x = 60; x < P - 60; x++) for (c = 0; c < 3; c++) if (m_out[(20 * P + x) * 4 + c] != 60 || m_out[(40 * P + x) * 4 + c] != 180 || m_out[(29 * P + x) * 4 + c] != 60 || m_out[(30 * P + x) * 4 + c] != 180) bad++;
    T(bad == 0);                                                                    /* an edge along the movement stays sharp */
    for (bad = 0, i = 3; i < (int)sizeof m_out; i += 4) if (m_out[i] != m_in[i]) bad++;
    T(bad == 0);
    t_out("note  gpu: blur of 32 pixels over an edge 60|180:"); for (x = -18; x <= 18; x += 4) { t_out(" "); t_num(m_out[(y * P + P / 2 + x) * 4]); } t_out("\n");
    FRAME(); INP(1, TILE1); BIND(HALF); T(!g_mb.have && g_mb.step == 0);             /* another step after the tiles: not taken */
    T(g_mb.miss == 1 && !g_mb.failed && !g_mb.run);
    mb_pass(D, C, (ID3D11Resource *)up, 0); FRAME(); BIND(HALF); T(g_mb.miss == 0 && g_mb.have); mb_pass(D, C, (ID3D11Resource *)up, 0);   /* found again: counts from the start */
    for (i = 0; i < 3; i++) { T(!g_mb.failed); mb_pass(D, C, (ID3D11Resource *)up, 0); FRAME(); T(!SEEN()); INP(1, TILE1); BIND(HALF); }
    T(g_mb.failed); mb_pass(D, C, (ID3D11Resource *)up, 0); FRAME(); T(SEEN()); BIND(HALF); g_mb.failed = g_mb.miss = 0;   /* three wrong ones in a row: the game's step stays for good */
    mb_pass(D, C, (ID3D11Resource *)up, 0); FRAME(); for (i = 0; i < 6; i++) BIND(SCENE); T(SEEN()); BIND(HALF);           /* the same target again and again is not hidden forever */
    g_cfg.mblur = 0; mb_pass(D, C, (ID3D11Resource *)up, 0); FRAME(); T(SEEN()); BIND(HALF); g_cfg.mblur = 1; g_cfg.mode = MODE_NATIVE; mb_pass(D, C, (ID3D11Resource *)up, 0); FRAME(); T(SEEN()); BIND(HALF);
    g_cfg.mode = 3; g_mb.failed = g_mb.miss = 0;                                   /* with depth of field the game copies the scene first and blurs from the copy back into the scene */
#define FRAMED(src, n) do { ID3D11DeviceContext_ClearState(C); BIND(VEL); BIND(STRIP); INP(0, VEL); BIND(TILE1); INP(0, STRIP); BIND(TILE2); INP(0, TILE1); for (i = 0; i < n; i++) { ID3D11DeviceContext_OMSetRenderTargets(C, 1, &rt[COPY], NULL); T(SEEN()); INP(0, src); } BIND(SCENE); x = SEEN(); INP(0, COPY); INP(1, VEL); INP(2, TILE2); } while (0)
    mb_pass(D, C, (ID3D11Resource *)up, 0); FRAMED(SCENE, 1); T(!x); BIND(HALF); T(SEEN()); T(g_mb.have && g_mb.miss == 0 && g_mb.copied); T(mb_pass(D, C, (ID3D11Resource *)up, 0) == (ID3D11Resource *)g_mb.out);
    FRAMED(VEL, 1); T(x); BIND(HALF); T(!g_mb.have && g_mb.miss == 0);              /* the copy came from somewhere else: undrawn, the target would keep an old picture */
    mb_pass(D, C, (ID3D11Resource *)up, 0); FRAMED(SCENE, 2); T(x); BIND(HALF); T(!g_mb.have);   /* two copies: an order that is not known */
    mb_pass(D, C, (ID3D11Resource *)up, 0); FRAME(); T(!SEEN()); BIND(HALF); T(g_mb.have); mb_pass(D, C, (ID3D11Resource *)up, 0);   /* and without depth of field again */
    ID3D11DeviceContext_ClearState(C); mb_free(); T(!g_mb.out && !g_mb.in); g_cfg.mode = mode;
    for (i = 0; i < NT; i++) { REL(rt[i]); REL(sr[i]); IUnknown_AddRef((IUnknown *)t[i]); T(IUnknown_Release((IUnknown *)t[i]) == 1); REL(t[i]); }
    IUnknown_AddRef((IUnknown *)up); T(IUnknown_Release((IUnknown *)up) == 1); REL(up);
}

/* frame generation and fades to black: the scene handed over becomes the finished picture only while a fade covers the screen */
static void test_fade(void)
{
    enum { FW = 480, FH = 280 }; static BYTE sc[FW * FH * 4], fi[FW * FH * 4], out[FW * FH * 4]; const UINT b = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; FgTex s, f; ID3D11RenderTargetView *now = NULL; int x, y, i, k, bad;
    memset(&s, 0, sizeof s); memset(&f, 0, sizeof f); s.w = f.w = FW; s.h = f.h = FH; s.f = f.f = DXGI_FORMAT_R8G8B8A8_UNORM;
    s.t11 = mktex(FW, FH, b, s.f, D3D11_USAGE_DEFAULT, NULL, 0); f.t11 = mktex(FW, FH, b, f.f, D3D11_USAGE_DEFAULT, NULL, 0);
    T(SUCCEEDED(ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)s.t11, NULL, &s.rtv))); T(SUCCEEDED(ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)f.t11, NULL, &f.rtv)));
    for (k = 0; k < 7; k++) {   /* 0 no fade, a little interface; 1 fade at half, bars; 2 all black over a bright scene; 3 a dark panel over 60 %; 4 the fade has just begun (2 %); 5 nothing drawn over it; 6 a brighter interface everywhere */
        for (y = 0; y < FH; y++) for (x = 0; x < FW; x++) for (i = 0; i < 4; i++) {
            int v = 90 + (x * 7 + y * 13 + i * 40) % 160, w; BYTE *p = &sc[(y * FW + x) * 4 + i], *q = &fi[(y * FW + x) * 4 + i];
            if (k == 1 && (y < 34 || y >= FH - 34)) v = 0;                                            /* the bars are in the scene already */
            w = v; if (k == 0 && x < 100 && y > 100 && y < 180) w = 255; if (k == 1) w = v / 2; if (k == 2) w = 0; if (k == 3 && x < FW * 6 / 10) w = v / 3; if (k == 4) w = v * 96 / 100; if (k == 6) w = v + (255 - v) / 2;
            *p = (BYTE)(i == 3 ? 255 : v); *q = (BYTE)(i == 3 ? 255 : w);
        }
        ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)s.t11, 0, NULL, sc, FW * 4, 0); ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)f.t11, 0, NULL, fi, FW * 4, 0);
        ID3D11DeviceContext_ClearState(C); ID3D11DeviceContext_OMSetRenderTargets(C, 1, &f.rtv, NULL);
        fade_pass(D, C, &s, &f); T(!g_fade.failed);
        ID3D11DeviceContext_OMGetRenderTargets(C, 1, &now, NULL); T(now == f.rtv); REL(now);      /* what was bound is bound again */
        readback((ID3D11Resource *)s.t11, out, FW * 4);
        for (bad = 0, i = 0; i < FW * FH * 4; i++) if (out[i] != (k == 1 || k == 2 || k == 4 ? fi : sc)[i]) bad++;
        T(bad == 0); if (bad) { t_out("note  gpu: fade case "); t_num(k); t_out(" wrong bytes "); t_num(bad); t_out("\n"); }
    }
    ID3D11DeviceContext_ClearState(C); REL(s.rtv); REL(f.rtv); fade_free();
    IUnknown_AddRef((IUnknown *)s.t11); T(IUnknown_Release((IUnknown *)s.t11) == 1); REL(s.t11); REL(f.t11);
}

/* overlays: a picture over the whole screen after the upscaler belongs to frame generation's scene, the interface and what comes after it do not. After test_table: through the real hook */
static int WINAPI fake_convert(ID3D11Texture2D *from, ID3D11RenderTargetView *rtv, UINT flags)   /* KCDHDR's, for one thing: after its passes the runtime has written its own functions back */
{
    void **vt = *(void ***)C; DWORD old, tmp; (void)rtv; (void)flags;
    ID3D11DeviceContext_CopyResource(C, (ID3D11Resource *)g_fg.hud.t11, (ID3D11Resource *)from);
    VirtualProtect(&vt[12], 2 * sizeof(void *), PAGE_READWRITE, &old); vt[13] = (void *)g_ctxh[ctxh_find(C)].draw; vt[12] = (void *)g_ctxh[ctxh_find(C)].drawi; VirtualProtect(&vt[12], 2 * sizeof(void *), old, &tmp);
    return 1;
}
static ID3D11Texture2D *g_t_bb;
static HRESULT STDMETHODCALLTYPE t_getbuffer(void *s, UINT i, REFIID id, void **o) { (void)s; (void)i; (void)id; *o = g_t_bb; ID3D11Texture2D_AddRef(g_t_bb); return S_OK; }
static void test_overlay(void)
{
    static void *t_scvt[18]; static void **t_sc = t_scvt; static BYTE t_self[R_SWAPCHAIN + 16];
    static const char vsrc[] = "float4 vs(uint i : SV_VertexID) : SV_Position { return float4(i & 1 ? 1 : -1, i & 2 ? -1 : 1, 0, 1); }", psrc[] = "float4 ps() : SV_Target { return float4(1, 0, 0, 0.5); }";
    const UINT b = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; PFN_D3DCompile compile = (PFN_D3DCompile)(void *)GetProcAddress(LoadLibraryW(L"d3dcompiler_47.dll"), "D3DCompile"); ID3D10Blob *code = NULL; FgTex keep = g_fg.hud;
    ID3D11VertexShader *vs = NULL; ID3D11PixelShader *ps; ID3D11BlendState *bs = NULL; ID3D11Buffer *vb = NULL, *ib = NULL; D3D11_BUFFER_DESC bd; D3D11_BLEND_DESC bl; D3D11_VIEWPORT vp = { 0, 0, W, W, 0, 1 }, half_ = { 0, 0, W / 2, W, 0, 1 };
    static const unsigned short idx[6] = { 0, 1, 2, 2, 1, 3 }; D3D11_SUBRESOURCE_DATA in; ID3D11Texture2D *to, *other; ID3D11RenderTargetView *rt = NULL, *rto = NULL, *now = NULL; int k, i, x, bad; UINT st, zero = 0; ULONG refs;
    T(compile && SUCCEEDED(compile(vsrc, sizeof vsrc - 1, NULL, NULL, NULL, "vs", "vs_5_0", 0, 0, &code, NULL))); T(SUCCEEDED(ID3D11Device_CreateVertexShader(D, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &vs))); REL(code);
    t_scvt[9] = (void *)t_getbuffer; *(void **)(t_self + R_SWAPCHAIN) = &t_sc;
    ps = dof_compile(D, psrc, sizeof psrc - 1); T(ps != NULL);
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 256; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; T(SUCCEEDED(ID3D11Device_CreateBuffer(D, &bd, NULL, &vb)));
    memset(&in, 0, sizeof in); in.pSysMem = idx; bd.ByteWidth = sizeof idx; bd.BindFlags = D3D11_BIND_INDEX_BUFFER; T(SUCCEEDED(ID3D11Device_CreateBuffer(D, &bd, &in, &ib)));
    memset(&bl, 0, sizeof bl); bl.RenderTarget[0].BlendEnable = TRUE; bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_SRC_ALPHA; bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA; bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; bl.RenderTarget[0].RenderTargetWriteMask = 7;
    T(SUCCEEDED(ID3D11Device_CreateBlendState(D, &bl, &bs)));
    for (i = 0; i < W * W * 4; i++) src[i] = (BYTE)(i % 4 == 3 ? 255 : 40 + i % 150);
    to = mktex(W, W, b, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, src, W * 4); other = mktex(W, W, b, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, src, W * 4);
    memset(&g_fg.hud, 0, sizeof g_fg.hud); g_fg.hud.t11 = mktex(W, W, b, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, src, W * 4); g_fg.hud.w = g_fg.hud.h = W;
    ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)to, NULL, &rt); ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)other, NULL, &rto);
    IUnknown_AddRef((IUnknown *)to); refs = IUnknown_Release((IUnknown *)to);
    for (k = 0; k < 10; k++) {   /* 0 overlay, 1 overlay as six indices, 2 overlay and then interface, 3 interface first, 4 only interface, 5 a quad over half the screen, 6 on another target, 7 no frame generation this frame, 8 two overlays, 9 two overlays with KCDHDR */
        ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)to, 0, NULL, src, W * 4, 0); ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)g_fg.hud.t11, 0, NULL, src, W * 4, 0);
        ID3D11DeviceContext_ClearState(C); g_fg.have = k != 7; g_fg.ten = k == 9; if (k == 9) g_hd.Convert = (PFN_KCDHDR_Convert)fake_convert; ov_arm(C, (ID3D11Resource *)to); T((g_ov.c == C) == (k != 7));
        if (k == 0 || k == 8) { g_t_bb = to; g_cfg.showinfo = 1; info_draw((BYTE *)t_self); g_cfg.showinfo = 0; T(g_ov.watch && g_ov.c == C); ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)to, 0, NULL, src, W * 4, 0); }   /* the status line comes before the overlays */
        ID3D11DeviceContext_VSSetShader(C, vs, NULL, 0); ID3D11DeviceContext_PSSetShader(C, ps, NULL, 0); ID3D11DeviceContext_OMSetBlendState(C, bs, NULL, 0xffffffffu); ID3D11DeviceContext_IASetIndexBuffer(C, ib, DXGI_FORMAT_R16_UINT, 0);
        ID3D11DeviceContext_OMSetRenderTargets(C, 1, k == 6 ? &rto : &rt, NULL); ID3D11DeviceContext_RSSetViewports(C, 1, k == 5 ? &half_ : &vp);
#define QUAD(STRIDE) do { st = STRIDE; ID3D11DeviceContext_IASetVertexBuffers(C, 0, 1, &vb, &st, &zero); if (k == 1) { ID3D11DeviceContext_IASetPrimitiveTopology(C, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D11DeviceContext_DrawIndexed(C, 6, 0, 0); } \
                          else { ID3D11DeviceContext_IASetPrimitiveTopology(C, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP); ID3D11DeviceContext_Draw(C, 4, 0); } } while (0)
        if (k == 3) { ID3D11DeviceContext_RSSetViewports(C, 1, &half_); QUAD(8); ID3D11DeviceContext_RSSetViewports(C, 1, &vp); }
        QUAD(k == 4 ? 8 : 24);
        if (k >= 8) QUAD(24);
        if (k == 2) { ID3D11DeviceContext_RSSetViewports(C, 1, &half_); QUAD(8); }
        ID3D11DeviceContext_OMGetRenderTargets(C, 1, &now, NULL); T(now == (k == 6 ? rto : rt)); REL(now);
        T(g_ov.taken == (k < 3 ? 1 : k >= 8 ? 2 : 0)); T((g_ov.c == C) == (k < 2 || k == 6 || k >= 8)); ov_end(); T(!g_ov.c && !g_ov.watch);
        readback((ID3D11Resource *)to, dst, W * 4); readback((ID3D11Resource *)g_fg.hud.t11, dst2, W * 4);
        for (bad = 0, i = 0; i < W * W; i++) for (x = 0; x < 3; x++) {
            int o = src[i * 4 + x], once = (o + (x ? 0 : 255)) / 2, twice = (once + (x ? 0 : 255)) / 2, d2 = dst2[i * 4 + x] - (k < 3 ? once : k >= 8 ? twice : o), left = i % W < W / 2, d1;
            int want = k == 6 ? o : k == 5 ? (left ? once : o) : k >= 8 || ((k == 2 || k == 3) && left) ? twice : once; d1 = dst[i * 4 + x] - want;
            if (d1 < -1 || d1 > 1 || d2 < -1 || d2 > 1) bad++; }
        T(bad == 0); if (bad) { t_out("note  gpu: overlay case "); t_num(k); t_out(" wrong values "); t_num(bad); t_out("\n"); }
    }
#undef QUAD
    g_fg.ten = 0; g_hd.Convert = NULL; g_fg.have = 1; g_ov.off = 1; ov_arm(C, (ID3D11Resource *)to); T(!g_ov.c); g_ov.off = 0; g_fg.have = 0; ov_end();
    ID3D11DeviceContext_ClearState(C); IUnknown_AddRef((IUnknown *)to); T(IUnknown_Release((IUnknown *)to) == refs);   /* nothing holds the game's picture */ REL(g_fg.hud.t11); g_fg.hud = keep;
    REL(vs); REL(ps); REL(bs); REL(vb); REL(ib); REL(rt); REL(rto); REL(to); REL(other);
}

/* screen effects after the upscaler: the game's draws are kept and repeated on the full-size picture. After test_table: through the real hook. The right answer = the same effects drawn straight on a full-size scene */
#define LW 64
typedef struct { ID3D11Texture2D *t[5]; ID3D11RenderTargetView *rt[5]; ID3D11ShaderResourceView *sr[5]; UINT w; int old; } LGame;   /* 0 scene, 1 its copy, 2 half the size, 3 the frame before, 4 a mask as large as the scene */
static struct { LGame *g; ID3D11VertexShader *vs; ID3D11InputLayout *il; ID3D11PixelShader *copy, *sharp; ID3D11Buffer *vb, *cb, *ib; ID3D11SamplerState *ss; ID3D11BlendState *bs; int indexed, part, held, mask; ULONG refs; } g_lt;
static void lt_draw(LGame *g, int to, int t0, int t1, ID3D11PixelShader *ps, float k, ID3D11BlendState *bs)
{
    static const float tri[3][4] = { { -1, 1, 0, 0 }, { 3, 1, 2, 0 }, { -1, -3, 0, 2 } }; D3D11_MAPPED_SUBRESOURCE m; D3D11_VIEWPORT vp = { 0, 0, 0, 0, 0, 1 }; ID3D11ShaderResourceView *sr[2]; UINT st = 16, off = 32; int i; static ID3D11ShaderResourceView *const none[2];
    ID3D11DeviceContext_Map(C, (ID3D11Resource *)g_lt.vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); memcpy((BYTE *)m.pData + 32 + 6 * 16, tri, sizeof tri); ID3D11DeviceContext_Unmap(C, (ID3D11Resource *)g_lt.vb, 0);
    ID3D11DeviceContext_Map(C, (ID3D11Resource *)g_lt.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); for (i = 0; i < 4; i++) ((float *)m.pData)[i] = k; ID3D11DeviceContext_Unmap(C, (ID3D11Resource *)g_lt.cb, 0);
    ID3D11DeviceContext_PSSetShaderResources(C, 0, 2, none); vp.Width = vp.Height = (float)(to >= 2 ? g->w / 2 : g->w); if (g_lt.part && to == 0) vp.Height /= 2; ID3D11DeviceContext_OMSetRenderTargets(C, 1, &g->rt[to], NULL); ID3D11DeviceContext_RSSetViewports(C, 1, &vp);
    sr[0] = g->sr[t0]; sr[1] = t1 >= 0 ? g->sr[g_lt.mask && t1 == 2 ? 4 : t1] : NULL; ID3D11DeviceContext_PSSetShaderResources(C, 0, 2, sr); ID3D11DeviceContext_PSSetSamplers(C, 0, 1, &g_lt.ss); ID3D11DeviceContext_PSSetConstantBuffers(C, 0, 1, &g_lt.cb);
    ID3D11DeviceContext_VSSetShader(C, g_lt.vs, NULL, 0); ID3D11DeviceContext_PSSetShader(C, ps, NULL, 0); ID3D11DeviceContext_IASetInputLayout(C, g_lt.il); ID3D11DeviceContext_IASetVertexBuffers(C, 0, 1, &g_lt.vb, &st, &off);
    ID3D11DeviceContext_IASetPrimitiveTopology(C, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D11DeviceContext_OMSetBlendState(C, bs, NULL, 0xffffffffu);
    if (g_lt.indexed) { ID3D11DeviceContext_IASetIndexBuffer(C, g_lt.ib, DXGI_FORMAT_R16_UINT, 0); ID3D11DeviceContext_DrawIndexed(C, 3, 0, 6); } else   /* without an index buffer Wine hangs */ ID3D11DeviceContext_Draw(C, 3, 6);
    ID3D11DeviceContext_Map(C, (ID3D11Resource *)g_lt.vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); memset(m.pData, 0, 256); ID3D11DeviceContext_Unmap(C, (ID3D11Resource *)g_lt.vb, 0);   /* the game writes on */
    ID3D11DeviceContext_Map(C, (ID3D11Resource *)g_lt.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); memset(m.pData, 0, 16); ID3D11DeviceContext_Unmap(C, (ID3D11Resource *)g_lt.cb, 0);
}
static void lt_copy(LGame *g) { ID3D11DeviceContext_OMSetRenderTargets(C, 0, NULL, NULL); ID3D11DeviceContext_CopyResource(C, (ID3D11Resource *)g->t[1], (ID3D11Resource *)g->t[0]); }
static void lt_sharp(void *fx) { LGame *g = g_lt.g; (void)fx; lt_copy(g); lt_draw(g, 2, 1, -1, g_lt.copy, 1, NULL); lt_draw(g, 0, 1, 2, g_lt.sharp, 3, NULL); }
static void lt_ghost(void *fx) { LGame *g = g_lt.g; (void)fx; if (g->old) lt_draw(g, 0, 3, -1, g_lt.copy, 0.75f, g_lt.bs); lt_copy(g); lt_draw(g, 3, 1, -1, g_lt.copy, 1, NULL); g->old = 1; }
static LGame lt_game(UINT w)
{
    LGame g; int i; const UINT b = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; g.w = w; g.old = 0;
    for (i = 0; i < 5; i++) { g.t[i] = mktex(i == 2 || i == 3 ? w / 2 : w, i == 2 || i == 3 ? w / 2 : w, b, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, NULL, 0); g.rt[i] = NULL; g.sr[i] = NULL; T(SUCCEEDED(ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)g.t[i], NULL, &g.rt[i]))); T(SUCCEEDED(ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)g.t[i], NULL, &g.sr[i]))); }
    return g;
}
static int lt_same(const BYTE *a, const BYTE *b, int n) { int i; for (i = 0; i < n; i++) if (a[i] != b[i]) return 0; return 1; }
static void lt_free(LGame *g) { int i; for (i = 0; i < 5; i++) { REL(g->rt[i]); REL(g->sr[i]); IUnknown_AddRef((IUnknown *)g->t[i]); T(IUnknown_Release((IUnknown *)g->t[i]) == 1); REL(g->t[i]); } }
static DWORD WINAPI lt_other(void *p) { (void)p; g_lt.held = late_here() || is_inner(); inner_set(1); inner_set(0); return 0; }
static void test_late(void)
{
    static const char vsrc[] = "void vs(float2 p : POSITION, float2 t : TEXCOORD0, out float2 o : TEXCOORD0, out float4 q : SV_Position) { q = float4(p, 0, 1); o = t; }",
        csrc[] = "Texture2D<float4> a : register(t0); SamplerState l : register(s0); cbuffer B : register(b0) { float4 k; }; float4 ps(float2 t : TEXCOORD0) : SV_Target { return float4(a.Sample(l, t).rgb, k.x); }",
        ssrc[] = "Texture2D<float4> a : register(t0), b : register(t1); SamplerState l : register(s0); cbuffer B : register(b0) { float4 k; }; float4 ps(float2 t : TEXCOORD0) : SV_Target { return lerp(b.Sample(l, t), a.Sample(l, t), k.x); }";
    const D3D11_INPUT_ELEMENT_DESC el[2] = { { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    static BYTE pic[4][LW * 2 * LW * 2 * 4], small_[LW * LW * 4], want[LW * 2 * LW * 2 * 4], got[LW * 2 * LW * 2 * 4], o[LW * LW * 4]; PFN_D3DCompile compile = (PFN_D3DCompile)(void *)GetProcAddress(LoadLibraryW(L"d3dcompiler_47.dll"), "D3DCompile"); ID3D10Blob *code = NULL;
    static void *vt[2][FX_VT_SLOTS]; void *obj[2] = { vt[0], vt[1] }; const int P = LW * 2 * 4; D3D11_BUFFER_DESC bd; D3D11_SAMPLER_DESC sd; D3D11_BLEND_DESC bl; LGame lo, hi; ID3D11Texture2D *up; ID3D11Resource *r; int i, f, k, bad, mode = g_cfg.mode, n0 = g_fx_n; void *fx0 = g_fx[0].fx, *fx1 = g_fx[1].fx; ULONG refs;
    T(compile && SUCCEEDED(compile(vsrc, sizeof vsrc - 1, NULL, NULL, NULL, "vs", "vs_5_0", 0, 0, &code, NULL))); T(SUCCEEDED(ID3D11Device_CreateVertexShader(D, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_lt.vs)));
    T(SUCCEEDED(ID3D11Device_CreateInputLayout(D, el, 2, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), &g_lt.il))); REL(code);
    T((g_lt.copy = dof_compile(D, csrc, sizeof csrc - 1)) != NULL); T((g_lt.sharp = dof_compile(D, ssrc, sizeof ssrc - 1)) != NULL);
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 256; bd.Usage = D3D11_USAGE_DYNAMIC; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; T(SUCCEEDED(ID3D11Device_CreateBuffer(D, &bd, NULL, &g_lt.vb)));
    bd.ByteWidth = 16; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; T(SUCCEEDED(ID3D11Device_CreateBuffer(D, &bd, NULL, &g_lt.cb)));
    { static const unsigned short ix[3] = { 0, 1, 2 }; D3D11_SUBRESOURCE_DATA in; memset(&in, 0, sizeof in); in.pSysMem = ix; memset(&bd, 0, sizeof bd); bd.ByteWidth = 6; bd.BindFlags = D3D11_BIND_INDEX_BUFFER; T(SUCCEEDED(ID3D11Device_CreateBuffer(D, &bd, &in, &g_lt.ib))); }
    memset(&sd, 0, sizeof sd); sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.ComparisonFunc = D3D11_COMPARISON_NEVER; T(SUCCEEDED(ID3D11Device_CreateSamplerState(D, &sd, &g_lt.ss)));
    memset(&bl, 0, sizeof bl); bl.RenderTarget[0].BlendEnable = TRUE; bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_SRC_ALPHA; bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA; bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; bl.RenderTarget[0].RenderTargetWriteMask = 15; T(SUCCEEDED(ID3D11Device_CreateBlendState(D, &bl, &g_lt.bs)));
    for (f = 0; f < 4; f++) for (i = 0; i < (int)sizeof pic[0]; i++) pic[f][i] = (BYTE)(i % 4 == 3 ? 255 : 60 + ((i / 4 % (LW * 2) / 5 + i / P / 7 + f * 3) * (37 + i % 4 * 11)) % 130);
    for (i = 0; i < (int)sizeof small_; i++) small_[i] = (BYTE)(i % 200);
    lo = lt_game(LW); hi = lt_game(LW * 2); up = mktex(LW * 2, LW * 2, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, NULL, 0);
    IUnknown_AddRef((IUnknown *)lo.t[0]); refs = IUnknown_Release((IUnknown *)lo.t[0]);
    memset(&g_late, 0, sizeof g_late); g_late.hooked = 1; for (i = 0; i < LATE_N; i++) g_late.ix[i] = -1;
    vt[0][6] = (void *)lt_sharp; vt[1][6] = (void *)lt_ghost; g_fx[0].fx = &obj[0]; g_fx[0].orig_vt = vt[0]; g_fx[1].fx = &obj[1]; g_fx[1].orig_vt = vt[1]; g_late.ix[0] = 0; g_late.ix[LATE_GHOST] = 1; g_cfg.mode = 3; g_cfg.latefx = 1;
#define SMALL() do { ID3D11DeviceContext_OMSetRenderTargets(C, 0, NULL, NULL); ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)lo.t[0], 0, NULL, small_, LW * 4, 0); g_lt.g = &lo; } while (0)
#define SAME(X) (readback((ID3D11Resource *)lo.t[0], o, LW * 4), lt_same(o, small_, sizeof o) ? (X) : !(X))   /* 1: the small scene is as it was, 0: the game has drawn into it */
#define PASS(F) (ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)up, 0, NULL, pic[F], P, 0), ID3D11DeviceContext_ClearState(C), late_pass(D, C, (ID3D11Resource *)up, (ID3D11Resource *)lo.t[0]))
    ID3D11DeviceContext_ClearState(C); SMALL(); late_render(&obj[0]); T(SAME(0)); T(g_late.n == 0);   /* no picture from the upscaler yet: the game draws */
    T(PASS(0) == (ID3D11Resource *)up); T(g_late.run && g_late.scene == (void *)lo.t[0]);
    for (f = 0; f < 4; f++) {   /* sharpening in the first two frames, trails in all */
        ID3D11DeviceContext_ClearState(C); ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)hi.t[0], 0, NULL, pic[f], P, 0); g_lt.g = &hi; if (f < 2) lt_sharp(NULL); if (f) lt_ghost(NULL); /* ours begin one frame later: the first picture is only kept */ ID3D11DeviceContext_ClearState(C); readback((ID3D11Resource *)hi.t[0], want, P);
        SMALL(); if (f < 2) late_render(&obj[0]); late_render(&obj[1]); T(SAME(1)); T(g_late.n == (f < 2 ? 2 : 0) + (f > 0)); ID3D11DeviceContext_ClearState(C);
        IUnknown_AddRef((IUnknown *)lo.t[0]); T(IUnknown_Release((IUnknown *)lo.t[0]) == refs);   /* the scene can be the back buffer: nothing may hold it */
        r = PASS(f); T(g_late.n == 0 && g_late.mn == 0); T(r != (ID3D11Resource *)up); readback(r, got, P);
        for (bad = k = 0, i = 0; i < (int)sizeof got; i++) { int e = got[i] - want[i]; if (e < 0) e = -e; if (i % 4 == 3) continue; if (e > 3) bad++; if (e > k) k = e; }
        T(bad == 0); t_out("note  gpu: effects after the upscaler, frame "); t_num(f); t_out(": largest difference to a full-size scene "); t_num(k); t_out("\n");
    }
    T(!g_late.bad); T(g_late.t[3] != NULL && g_late.md[0].Width == LW);
    /* an effect that covers only the upper half: below it is this frame's picture, not an older one */
    g_lt.part = 1; ID3D11DeviceContext_ClearState(C); ID3D11DeviceContext_UpdateSubresource(C, (ID3D11Resource *)hi.t[0], 0, NULL, pic[0], P, 0); g_lt.g = &hi; lt_sharp(NULL); ID3D11DeviceContext_ClearState(C); readback((ID3D11Resource *)hi.t[0], want, P);
    SMALL(); late_render(&obj[0]); g_lt.part = 0; r = PASS(0); readback(r, got, P); for (bad = i = 0; i < (int)sizeof got; i++) { int e = got[i] - want[i]; if (i % 4 != 3 && (e > 3 || e < -3)) bad++; } T(bad == 0);
#ifndef OLD_CODE
    SMALL(); late_render(&obj[0]); T(g_late.n > 0); late_frame(); T(!g_late.n && !g_late.mn && !g_late.run); SMALL(); late_render(&obj[0]); T(SAME(0)); PASS(0);   /* a new frame, the upscaler did not come */
    g_bf_on = 1; SMALL(); late_render(&obj[0]); i = g_late.n; late_render(&obj[0]); T(g_late.n == 2 * i && g_late.run); late_frame(); g_bf_on = 0; PASS(0);              /* twice in one frame: nothing is lost */
    g_late.failed = 1; late_again(); T(!g_late.failed); T(!is_inner());
    /* a second thread draws meanwhile: it is not the effect, and it does not touch this thread's mark */
    { HANDLE th; inner_set(1); g_late.on = 1; g_late.tid = GetCurrentThreadId(); T(late_here()); g_lt.held = 7; th = CreateThread(NULL, 0, lt_other, NULL, 0, NULL); WaitForSingleObject(th, INFINITE); CloseHandle(th); T(g_lt.held == 0); T(is_inner()); inner_set(0); T(!is_inner()); g_late.on = 0; }
    /* a mask as large as the scene and of the same format is not the scene: the game draws the effect */
    { ID3D11ShaderResourceView *half = lo.sr[2]; SMALL(); g_lt.mask = 1; late_render(&obj[0]); T(g_late.bad == 1); T(SAME(0)); T(!g_late.n && !g_late.mn && !g_late.copy); g_lt.mask = 0; T(lo.sr[2] == half); g_late.bad = 0; PASS(0);
      g_bf_on = 1; SMALL(); late_render(&obj[1]); i = g_late.n; T(i > 0); g_lt.mask = 1; late_render(&obj[0]); g_lt.mask = 0; g_bf_on = 0; T(g_late.n == i && g_late.bad == 1); g_late.bad = 0; PASS(0);   /* only the effect itself is given back, not the one before it */
      g_late.copy = up; late_frame(); T(!g_late.copy); g_late.copy = up; PASS(0); T(!g_late.copy); }
    /* the copy of a small texture follows the view, not only the texture */
    { LateDraw *q = (LateDraw *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *q); ID3D11Texture2D *ty = mktex(16, 16, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R8G8B8A8_TYPELESS, D3D11_USAGE_DEFAULT, NULL, 0), *own; ID3D11ShaderResourceView *a = NULL, *b = NULL; D3D11_SHADER_RESOURCE_VIEW_DESC v, w; D3D11_TEXTURE2D_DESC sd2;
      tex_desc((ID3D11Resource *)lo.t[0], &sd2); memset(&v, 0, sizeof v); v.Format = DXGI_FORMAT_R8G8B8A8_UNORM; v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY; v.Texture2DArray.MipLevels = v.Texture2DArray.ArraySize = 1;
      T(SUCCEEDED(ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)ty, &v, &a))); v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; memset(&v.Texture2D, 0, sizeof v.Texture2D); v.Texture2D.MipLevels = 1; T(SUCCEEDED(ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)ty, &v, &b)));
      q->to = -1; q->part = 1; q->st.ps_st.srv[0] = a; T(!late_srvs(D, C, q, &sd2)); own = q->tx[0].t; ID3D11ShaderResourceView_GetDesc(q->st.ps_st.srv[0], &w); T(w.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DARRAY); REL(q->st.ps_st.srv[0]); (void)own;
      q->st.ps_st.srv[0] = b; T(!late_srvs(D, C, q, &sd2)); ID3D11ShaderResourceView_GetDesc(q->st.ps_st.srv[0], &w); T(w.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D); REL(q->st.ps_st.srv[0]); REL(q->tx[0].t); REL(q->tx[0].v); REL(ty); HeapFree(GetProcessHeap(), 0, q); }
#endif
    SMALL(); late_render(&obj[0]); T(SAME(1)); SMALL(); late_render(&obj[0]); T(SAME(0)); T(!g_late.run && g_late.n == 0);   /* the upscaler did not come: the game draws again */
    PASS(0); g_cfg.latefx = 0; PASS(0); SMALL(); late_render(&obj[0]); T(SAME(0)); g_cfg.latefx = 1; PASS(0); T(!g_late.old_ok);
    g_cfg.mode = MODE_NATIVE; PASS(0); SMALL(); late_render(&obj[0]); T(SAME(0)); g_cfg.mode = 3; PASS(0);
    SMALL(); g_late.scene = up; late_render(&obj[0]); T(SAME(0)); T(!g_late.bad); PASS(0);             /* another picture (the inventory): not ours */
    g_lt.indexed = 1; SMALL(); late_render(&obj[0]); T(g_late.bad == 1); T(g_late.mn == 0 || g_late.n); g_lt.indexed = 0; PASS(0); SMALL(); late_render(&obj[0]); T(SAME(0)); PASS(0);   /* a draw of another kind: stays with the game for good */
    ID3D11DeviceContext_ClearState(C); late_free(); T(!g_late.t[0] && !g_late.d[0]); memset(&g_late, 0, sizeof g_late); g_fx[0].fx = fx0; g_fx[1].fx = fx1; g_fx[0].orig_vt = g_fx[1].orig_vt = NULL; g_fx_n = n0; g_cfg.mode = mode;
    lt_free(&lo); lt_free(&hi); REL(up); REL(g_lt.vs); REL(g_lt.il); REL(g_lt.copy); REL(g_lt.sharp); REL(g_lt.vb); REL(g_lt.cb); REL(g_lt.ib); REL(g_lt.ss); REL(g_lt.bs);
#undef SMALL
#undef SAME
#undef PASS
}

void gpu_entry(void)
{
    typedef HRESULT (WINAPI *PFN_Create)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
    HMODULE m = LoadLibraryW(L"d3d11.dll"); PFN_Create create = (PFN_Create)(void *)GetProcAddress(m, "D3D11CreateDevice");
    InitializeCriticalSection(&g_log_cs);
    if (FAILED(create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &D, NULL, &C))) { t_out("FAIL  gpu: no D3D11 device (needs a display: xvfb-run)\n"); ExitProcess(1); }
    {   const WCHAR *l = GetCommandLineW(); int i; for (i = 0; l[i]; i++) if (l[i] == ' ' && l[i + 1] == 'p' && l[i + 2] == 'r' && l[i + 3] == 'o') {
            ID3D11DeviceContext *real = C; C = px_make(real); hook_ctx(C); hook_ctx(real); T(g_ctxh_n == 2 && (*(void ***)C)[33] == (void *)my_OMSetRT && (*(void ***)real)[33] == (void *)my_OMSetRT);
            test_blur(); test_edge(); test_mblur(); test_late();
            t_out(t_fail ? "FAIL  gpu test: proxy " : "ok    gpu test: "); t_num(t_n - t_fail); t_out(" checks passed through a wrapped context\n"); finish_test(t_fail);
        } }
    test_sharpen(); test_hdr(); test_info(); test_blur(); test_avg(); test_motion(); test_samplers(); test_table(); test_table_wrapped(); test_edge(); test_mblur(); test_fade(); test_overlay(); test_late();
    t_out(t_fail ? "FAIL  gpu test: " : "ok    gpu test: "); t_num(t_n - t_fail); t_out(" checks passed"); if (t_fail) t_out(" (some FAILED, see above)"); t_out("\n");
    finish_test(t_fail);
}
