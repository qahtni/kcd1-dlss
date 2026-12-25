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
void gpu_entry(void)
{
    typedef HRESULT (WINAPI *PFN_Create)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
    HMODULE m = LoadLibraryW(L"d3d11.dll"); PFN_Create create = (PFN_Create)(void *)GetProcAddress(m, "D3D11CreateDevice");
    InitializeCriticalSection(&g_log_cs);
    if (FAILED(create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &D, NULL, &C))) { t_out("FAIL  gpu: no D3D11 device (needs a display: xvfb-run)\n"); ExitProcess(1); }
    test_sharpen(); test_info();
    t_out(t_fail ? "FAIL  gpu test: " : "ok    gpu test: "); t_num(t_n - t_fail); t_out(" checks passed"); if (t_fail) t_out(" (some FAILED, see above)"); t_out("\n");
    ExitProcess((UINT)t_fail);
}
