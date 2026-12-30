/* Part of kcd_dlss.c: debug build: probes, picture dumps, velocity statistics. */
/* ---- Blue-frame probe (diagnostic, CHANGES row 36): every frame the colour input and the DLSS output are point-sampled
 * on a 32x18 grid into tiny render targets, copied to staging and read back one frame later. A frame whose input is
 * blue-dominant is logged; the first 3 such frames have their full colour input (kept in a 2-deep staging ring)
 * written as KCDDLSS_blue_N.ppm next to the plugin. */
#if DBG
static unsigned int g_bmask[16]; static unsigned int g_bmask_n; static int g_bind_logged;   /* bind_check(), below */
static unsigned int g_fxh_n;
#endif

#if DBG
static void fx_log_state(unsigned int back);
#endif
static int g_fx_wrapped; static unsigned int g_fx_wrap_calls;   /* post effects module, below */
static void hook_ctx(ID3D11DeviceContext *ctx); static float mip_bias_now(void); static float g_css_last_bias; static int g_sc_n; static unsigned int g_sc_subst;   /* mip bias module, below */
#if DBG   /* blue-frame probe: debug build only */
#define PW 32
#define PH 18
static const char PROBE_HLSL[] =
"cbuffer C : register(b0) { float2 size; float2 pad; };\n"
"Texture2D<float4> colTex : register(t0);\n"
"struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
"V vs(uint id : SV_VertexID) { V o; float2 t = float2((id << 1) & 2, id & 2); o.uv = t; o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
"float4 ps(V i) : SV_Target { return colTex.Load(int3(int2(i.uv * size), 0)); }\n";
static struct {
    ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11Buffer *cb;
    ID3D11Texture2D *rt_in, *rt_out, *st_in[2], *st_out[2], *ring[2]; ID3D11RenderTargetView *rtv_in, *rtv_out; ID3D11ShaderResourceView *out_srv;
    ID3D11Texture2D *out_of; UINT rw, rh; DXGI_FORMAT fmt; int failed; unsigned int logs, dumps, frames;
    int pbi, pr, pg, pb, pflag;   /* previous frame's input stats, and whether it was flagged */
    int hist[16][4]; unsigned int hn; int after;   /* last 16 frames: blue%, mean r/g/b; frames still to log after a spike */
} g_pr;
static void probe_release(void)
{
    REL(g_pr.vs); REL(g_pr.ps); REL(g_pr.cb); REL(g_pr.rt_in); REL(g_pr.rt_out); REL(g_pr.rtv_in); REL(g_pr.rtv_out); REL(g_pr.out_srv);
    REL(g_pr.st_in[0]); REL(g_pr.st_in[1]); REL(g_pr.st_out[0]); REL(g_pr.st_out[1]); REL(g_pr.ring[0]); REL(g_pr.ring[1]); g_pr.out_of = NULL; g_pr.rw = g_pr.rh = 0;
}
#endif
static void utoa_w(char *dst, unsigned int v) { char t[12]; int i = 0; if (!v) t[i++] = '0'; while (v) { t[i++] = (char)('0' + v % 10); v /= 10; } while (i) *dst++ = t[--i]; *dst = 0; }
#if DBG
static int probe_tex(ID3D11Device *dev, UINT w, UINT h, DXGI_FORMAT fmt, UINT bind, UINT usage, UINT cpu, ID3D11Texture2D **out)
{
    D3D11_TEXTURE2D_DESC d; memset(&d, 0, sizeof d);
    d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = fmt; d.SampleDesc.Count = 1; d.Usage = usage; d.BindFlags = bind; d.CPUAccessFlags = cpu;
    return SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &d, NULL, out)) && *out;
}
static int probe_init(ID3D11Device *dev, const D3D11_TEXTURE2D_DESC *cd)
{
    HMODULE dc = GetModuleHandleW(L"d3dcompiler_47.dll"); PFN_D3DCompile compile; ID3D10Blob *code = NULL, *err = NULL; HRESULT hr; D3D11_BUFFER_DESC bd;
    if (g_pr.failed) return 0;
    if (g_pr.rw == cd->Width && g_pr.rh == cd->Height && g_pr.fmt == cd->Format && g_pr.vs) return 1;
    probe_release();
    if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    if (!compile) { g_pr.failed = 1; return 0; }
    hr = compile(PROBE_HLSL, sizeof PROBE_HLSL - 1, "kcd_dlss_probe", NULL, NULL, "vs", "vs_5_0", (1 << 15), 0, &code, &err);
    if (FAILED(hr) || !code) { REL(err); g_pr.failed = 1; DLOG(log_s("probe: vs compile failed")); return 0; }
    hr = ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_pr.vs); REL(code); REL(err);
    if (FAILED(hr)) { g_pr.failed = 1; return 0; }
    hr = compile(PROBE_HLSL, sizeof PROBE_HLSL - 1, "kcd_dlss_probe", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &code, &err);
    if (FAILED(hr) || !code) { REL(err); g_pr.failed = 1; DLOG(log_s("probe: ps compile failed")); return 0; }
    hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_pr.ps); REL(code); REL(err);
    if (FAILED(hr)) { g_pr.failed = 1; return 0; }
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_pr.cb))) { g_pr.failed = 1; return 0; }
    if (!probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, 0, &g_pr.rt_in) ||
        !probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, 0, &g_pr.rt_out) ||
        !probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.st_in[0]) ||
        !probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.st_in[1]) ||
        !probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.st_out[0]) ||
        !probe_tex(dev, PW, PH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.st_out[1]) ||
        !probe_tex(dev, cd->Width, cd->Height, cd->Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.ring[0]) ||
        !probe_tex(dev, cd->Width, cd->Height, cd->Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_pr.ring[1]) ||
        FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_pr.rt_in, NULL, &g_pr.rtv_in)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)g_pr.rt_out, NULL, &g_pr.rtv_out))) {
        DLOG(log_s("probe: resource creation failed: probe off")); probe_release(); g_pr.failed = 1; return 0;
    }
    g_pr.rw = cd->Width; g_pr.rh = cd->Height; g_pr.fmt = cd->Format;
    DLOG(log_s("probe: ready (32x18 colour probe of input and output, full-frame ring for dumps)"));
    return 1;
}
static void probe_draw(ID3D11DeviceContext *ctx, ID3D11ShaderResourceView *src, ID3D11RenderTargetView *rtv, UINT w, UINT h)
{
    float c[4]; D3D11_VIEWPORT vp; ID3D11ShaderResourceView *srv0[1] = { src }; ID3D11Buffer *cb0[1] = { g_pr.cb }; ID3D11RenderTargetView *rt[1] = { rtv };
    c[0] = (float)w; c[1] = (float)h; c[2] = c[3] = 0;
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)g_pr.cb, 0, NULL, c, 0, 0);
    vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = PW; vp.Height = PH; vp.MinDepth = 0; vp.MaxDepth = 1;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, NULL);
    ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_pr.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0); ID3D11DeviceContext_HSSetShader(ctx, NULL, NULL, 0); ID3D11DeviceContext_DSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_pr.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, cb0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, srv0);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    srv0[0] = NULL; ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, srv0);
    rt[0] = NULL; ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
}
/* blue-dominant fraction (percent) over the centre rows of a mapped 32x18 RGBA8 probe, plus mean RGB */
static int probe_stats(const BYTE *p, UINT pitch, int *mr, int *mg, int *mb)
{
    int x, y, blue = 0, n = 0; unsigned int sr = 0, sg = 0, sb = 0;
    for (y = PH * 3 / 10; y < PH * 88 / 100; y++) for (x = 0; x < PW; x++) {
        const BYTE *q = p + y * pitch + x * 4; int r = q[0], g = q[1], b = q[2], m = r > g ? r : g;
        sr += r; sg += g; sb += b; n++;
        if (b > 60 && b * 100 > m * 115) blue++;
    }
    if (!n) return 0;
    *mr = (int)(sr / n); *mg = (int)(sg / n); *mb = (int)(sb / n);
    return blue * 100 / n;
}
static BYTE half8(WORD h) { int e = (h >> 10) & 31; return (BYTE)((h & 0x8000) || !e ? 0 : e >= 15 ? 255 : ((1024 + (h & 1023)) * 255) >> (25 - e)); }   /* 0..1 -> 0..255, brighter = 255 */
static void dump_ppm(ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, UINT w, UINT h, const WCHAR *tag, int bgra)   /* 8-bit RGBA/BGRA or 16-bit float staging texture -> KCDDLSS_<tag>.ppm */
{
    D3D11_TEXTURE2D_DESC td; D3D11_MAPPED_SUBRESOURCE m; WCHAR path[MAX_PATH + 48]; HANDLE f; char hdr[48], num[12]; DWORD wr; UINT y, x; BYTE *row; int r0 = bgra ? 2 : 0, b0 = bgra ? 0 : 2;
    ID3D11Texture2D_GetDesc(tex, &td);
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)tex, 0, D3D11_MAP_READ, 0, &m))) return;
    path[0] = 0; wcat(path, MAX_PATH + 48, g_dir); wcat(path, MAX_PATH + 48, L"\\KCDDLSS_"); wcat(path, MAX_PATH + 48, tag); wcat(path, MAX_PATH + 48, L".ppm");
    f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)tex, 0); return; }
    hdr[0] = 'P'; hdr[1] = '6'; hdr[2] = '\n'; hdr[3] = 0; utoa_w(num, w); lstrcatA(hdr, num); lstrcatA(hdr, " "); utoa_w(num, h); lstrcatA(hdr, num); lstrcatA(hdr, "\n255\n");
    WriteFile(f, hdr, lstrlenA(hdr), &wr, NULL);
    row = VirtualAlloc(NULL, w * 3, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (row) for (y = 0; y < h; y++) {
        const BYTE *src = (const BYTE *)m.pData + y * m.RowPitch;
        if (td.Format == DXGI_FORMAT_R16G16B16A16_FLOAT) for (x = 0; x < w * 3; x++) row[x] = half8(((const WORD *)src)[x / 3 * 4 + x % 3]);
        else for (x = 0; x < w; x++) { row[x * 3] = src[x * 4 + r0]; row[x * 3 + 1] = src[x * 4 + 1]; row[x * 3 + 2] = src[x * 4 + b0]; }
        WriteFile(f, row, w * 3, &wr, NULL);
    }
    if (row) VirtualFree(row, 0, MEM_RELEASE);
    CloseHandle(f);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)tex, 0);
    LOG(log_s("dump: wrote "); log_w(path); log_s(" ("); log_u(w); log_s("x"); log_u(h); log_s(")"));
}
/* `dump` console command (0.6.0): the DLSS colour input (render size) and our output (native size) as PPM, next to the plugin */
static void dump_frame(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *col_res, const D3D11_TEXTURE2D_DESC *cd)
{
    ID3D11Texture2D *st = NULL; D3D11_TEXTURE2D_DESC od; int bgra;
    g_dump_req = 0;
    bgra = (cd->Format == 87 || cd->Format == 88 || cd->Format == 90 || cd->Format == 91);   /* B8G8R8A8 UNORM/UNORM_SRGB, TYPELESS */
    if (!(cd->Format == 27 || cd->Format == 28 || cd->Format == 29 || cd->Format == DXGI_FORMAT_R16G16B16A16_FLOAT || bgra)) {   /* 27 = R8G8B8A8_TYPELESS (the game's colour target), 16-bit float with KCDHDR (its output is still squeezed) */ LOG(log_s("dump: colour format "); log_u(cd->Format); log_s(" is not 8-bit RGBA/BGRA: not dumped")); return; }
    if (probe_tex(dev, cd->Width, cd->Height, cd->Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &st)) {
        ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)st, col_res); dump_ppm(ctx, st, cd->Width, cd->Height, L"in", bgra); REL(st);
    } else LOG(log_s("dump: staging texture for the input failed"));
    if (g_dl.out && tex_desc((ID3D11Resource *)g_dl.out, &od) && probe_tex(dev, od.Width, od.Height, od.Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &st)) {
        ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)st, (ID3D11Resource *)g_dl.out); dump_ppm(ctx, st, od.Width, od.Height, L"out", od.Format == 87 || od.Format == 91); REL(st);
    } else LOG(log_s("dump: staging texture for the output failed"));
}
/* `vstat N` (0.8.2): for the next N frames read $VelocityObjects back and log the mean decoded object velocity (render pixels,
 * pixels with x != 0 only) before and after the jitter correction, next to the jitter of this and the previous frame. On a still
 * character the corrected mean must be ~0. */
static float half2f(USHORT h)
{
    union { UINT u; float f; } v; UINT s = (UINT)(h >> 15) << 31, e = (h >> 10) & 31, m = h & 1023;
    if (e == 0) { if (!m) v.u = s; else { int k = 0; while (!(m & 1024)) { m <<= 1; k++; } v.u = s | ((UINT)(113 - k) << 23) | ((m & 1023) << 13); } }
    else if (e == 31) v.u = s | 0x7f800000u | (m << 13);
    else v.u = s | ((e + 112) << 23) | (m << 13);
    return v.f;
}
static void vstat_frame(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11ShaderResourceView *vsrv, UINT rw, UINT rh)
{
    ID3D11Resource *res = NULL; ID3D11Texture2D *st = NULL; D3D11_TEXTURE2D_DESC d; D3D11_MAPPED_SUBRESOURCE m; UINT x, y, n = 0, big = 0; double sx = 0, sy = 0, ax = 0, ay = 0; HANDLE f = INVALID_HANDLE_VALUE; BYTE *line = NULL; DWORD wr;
    if (!vsrv) { LOG(log_s("vstat: no velocity view")); return; }
    ID3D11ShaderResourceView_GetResource(vsrv, &res);
    if (!res || !tex_desc(res, &d) || d.Format != 34 /* R16G16_FLOAT */) { LOG(log_s("vstat: velocity buffer is not R16G16_FLOAT (VelocityPatch 0?)")); REL(res); return; }
    if (!probe_tex(dev, d.Width, d.Height, d.Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &st)) { LOG(log_s("vstat: staging texture failed")); REL(res); return; }
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)st, res); REL(res);
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &m))) { REL(st); return; }
    if (g_vdump) {   /* `vdump`: KCDDLSS_vel.ppm, R/G = 128 + 64 per pixel of motion x/y, B = 255 where object velocity exists */
        WCHAR path[MAX_PATH + 48]; char hdr[48], num[12];
        g_vdump = 0; path[0] = 0; wcat(path, MAX_PATH + 48, g_dir); wcat(path, MAX_PATH + 48, L"\\KCDDLSS_vel.ppm");
        f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        line = VirtualAlloc(NULL, d.Width * 3, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (f != INVALID_HANDLE_VALUE && line) { hdr[0] = 'P'; hdr[1] = '6'; hdr[2] = '\n'; hdr[3] = 0; utoa_w(num, d.Width); lstrcatA(hdr, num); lstrcatA(hdr, " "); utoa_w(num, d.Height); lstrcatA(hdr, num); lstrcatA(hdr, "\n255\n"); WriteFile(f, hdr, lstrlenA(hdr), &wr, NULL); LOG(log_s("vdump: writing KCDDLSS_vel.ppm")); }
    }
    for (y = 0; y < d.Height; y++) {
        const USHORT *row = (const USHORT *)((const BYTE *)m.pData + y * m.RowPitch);
        if (f != INVALID_HANDLE_VALUE && line) {
            for (x = 0; x < d.Width; x++) {
                float ex = 0, ey = 0; int r, g;
                if (row[x * 2]) { ex = (half2f(row[x * 2]) - 127.0f / 255.0f) * 2.0f; ey = (half2f(row[x * 2 + 1]) - 127.0f / 255.0f) * 2.0f; ex = ex * ex * (ex > 0 ? 1.0f : -1.0f) * (float)rw; ey = ey * ey * (ey > 0 ? 1.0f : -1.0f) * (float)rh; }
                r = 128 + (int)(ex * 64.0f); g = 128 + (int)(ey * 64.0f); if (r < 0) r = 0; if (r > 255) r = 255; if (g < 0) g = 0; if (g > 255) g = 255;
                line[x * 3] = (BYTE)r; line[x * 3 + 1] = (BYTE)g; line[x * 3 + 2] = row[x * 2] ? 255 : 0;
            }
            WriteFile(f, line, d.Width * 3, &wr, NULL);
        }
        for (x = 0; x < d.Width; x++) {
            float ex, ey;
            if (g_vb[2] && (x < g_vb[0] || x >= g_vb[2] || y < g_vb[1] || y >= g_vb[3])) continue;
            if (!row[x * 2]) continue;
            ex = (half2f(row[x * 2]) - 127.0f / 255.0f) * 2.0f; ey = (half2f(row[x * 2 + 1]) - 127.0f / 255.0f) * 2.0f;
            ex = ex * ex * (ex > 0 ? 1.0f : -1.0f) * (float)rw; ey = ey * ey * (ey > 0 ? 1.0f : -1.0f) * (float)rh;
            if (ex > 4.0f || ex < -4.0f || ey > 4.0f || ey < -4.0f) { big++; continue; }   /* really moving: not part of the still-object mean */
            n++; sx += ex; sy += ey; ax += ex < 0 ? -ex : ex; ay += ey < 0 ? -ey : ey;
        }
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0); REL(st);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (line) VirtualFree(line, 0, MEM_RELEASE);
    if (n) { sx /= n; sy /= n; ax /= n; ay /= n; }
    LOG(log_s("vstat: "); log_u(n); log_s(" px (+"); log_u(big); log_s(" over 4 px) of "); log_u(d.Width); log_s("x"); log_u(d.Height);
        log_s(", mean mpx "); log_i((int)(sx * 1000)); log_s(" "); log_i((int)(sy * 1000)); log_s(" (abs "); log_i((int)(ax * 1000)); log_s(" "); log_i((int)(ay * 1000));
        log_s("), jitter mpx "); log_i((int)(g_dl.jx * 1000)); log_s(" "); log_i((int)(g_dl.jy * 1000)); log_s(", prev "); log_i((int)(g_dl.pjx * 1000)); log_s(" "); log_i((int)(g_dl.pjy * 1000));
        log_s(""));
}

/* second vstat line: the MV pass drew (object vector - camera vector) in pixels for this frame (0 where there is no object velocity) */
static void vdiff_frame(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
    ID3D11Texture2D *st = NULL; D3D11_TEXTURE2D_DESC d; D3D11_MAPPED_SUBRESOURCE m; UINT x, y, n = 0, big = 0, h1 = 0, h2 = 0; double sx = 0, sy = 0, ax = 0, ay = 0;
    if (!g_dl.mv || !tex_desc((ID3D11Resource *)g_dl.mv, &d) || d.Format != 34) { LOG(log_s("vdiff: MV texture is not R16G16_FLOAT")); return; }
    if (!probe_tex(dev, d.Width, d.Height, d.Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &st)) return;
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)st, (ID3D11Resource *)g_dl.mv);
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &m))) { REL(st); return; }
    if (g_mvdump) {   /* the vectors DLSS gets this frame: KCDDLSS_mv.ppm, same scale as KCDDLSS_vel.ppm */
        WCHAR path[MAX_PATH + 48]; char hdr[48], num[12]; HANDLE f; DWORD wr; BYTE *line = VirtualAlloc(NULL, d.Width * 3, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        g_mvdump = 0; path[0] = 0; wcat(path, MAX_PATH + 48, g_dir); wcat(path, MAX_PATH + 48, L"\\KCDDLSS_mv.ppm");
        f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE && line) {
            hdr[0] = 'P'; hdr[1] = '6'; hdr[2] = '\n'; hdr[3] = 0; utoa_w(num, d.Width); lstrcatA(hdr, num); lstrcatA(hdr, " "); utoa_w(num, d.Height); lstrcatA(hdr, num); lstrcatA(hdr, "\n255\n"); WriteFile(f, hdr, lstrlenA(hdr), &wr, NULL);
            for (y = 0; y < d.Height; y++) {
                const USHORT *row = (const USHORT *)((const BYTE *)m.pData + y * m.RowPitch);
                for (x = 0; x < d.Width; x++) { int r = 128 + (int)(half2f(row[x * 2]) * 64.0f), g = 128 + (int)(half2f(row[x * 2 + 1]) * 64.0f); if (r < 0) r = 0; if (r > 255) r = 255; if (g < 0) g = 0; if (g > 255) g = 255; line[x * 3] = (BYTE)r; line[x * 3 + 1] = (BYTE)g; line[x * 3 + 2] = 0; }
                WriteFile(f, line, d.Width * 3, &wr, NULL);
            }
            LOG(log_s("vdump: wrote KCDDLSS_mv.ppm, dilation radius "); log_i(vdil_radius(d.Height)));
        }
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        if (line) VirtualFree(line, 0, MEM_RELEASE);
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0); REL(st); return;
    }
    for (y = 0; y < d.Height; y++) {
        const USHORT *row = (const USHORT *)((const BYTE *)m.pData + y * m.RowPitch);
        for (x = 0; x < d.Width; x++) {
            float ex, ey, a;
            if (g_vb[2] && (x < g_vb[0] || x >= g_vb[2] || y < g_vb[1] || y >= g_vb[3])) continue;
            if (!(row[x * 2] & 0x7fff) && !(row[x * 2 + 1] & 0x7fff)) continue;
            ex = half2f(row[x * 2]); ey = half2f(row[x * 2 + 1]);
            a = (ex < 0 ? -ex : ex) + (ey < 0 ? -ey : ey);
            if (a > 0.25f) h1++;
            if (a > 1.0f) h2++;
            if (a > 8.0f) { big++; continue; }
            n++; sx += ex; sy += ey; ax += ex < 0 ? -ex : ex; ay += ey < 0 ? -ey : ey;
        }
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0); REL(st);
    if (n) { sx /= n; sy /= n; ax /= n; ay /= n; }
    LOG(log_s("vdiff: object - camera vector on "); log_u(n); log_s(" px (+"); log_u(big); log_s(" over 8 px): mean mpx "); log_i((int)(sx * 1000)); log_s(" "); log_i((int)(sy * 1000));
        log_s(", mean abs mpx "); log_i((int)(ax * 1000)); log_s(" "); log_i((int)(ay * 1000)); log_s(", px over 0.25: "); log_u(h1); log_s(", over 1: "); log_u(h2));
}

/* jitter test (2026-11-09, user: "jitter is not creating new detail"): `jtest N` copies the DLSS colour input of the next N
 * frames into staging textures (cheap, no stall between frames), records the jitter the plugin reported to DLSS for each
 * frame plus the renderer's jitter float2 and the m20/m21 of the jittered (R+0x160) and unjittered (post snapshot)
 * projection, then writes KCDDLSS_jt_NN.ppm and one log line per frame. `jfixx v` / `jfixy v` hold a fixed jitter
 * (pixels), `jfix off` returns to the Halton sequence. */
#define JT_MAX 32
static struct { int want, n, fixed; float fx, fy; ID3D11Texture2D *st[JT_MAX]; float jx[JT_MAX], jy[JT_MAX], rx[JT_MAX], ry[JT_MAX], p20[JT_MAX], p21[JT_MAX], u20[JT_MAX], u21[JT_MAX]; int bgra; } g_jt;
static void jt_frame(ID3D11Device *dev, ID3D11DeviceContext *ctx, BYTE *self, ID3D11Resource *col_res, const D3D11_TEXTURE2D_DESC *cd)
{
    int k = g_jt.n, i; const float *U = (const float *)WH(A_POST_PROJ);
    if (!g_jt.want) return;
    g_jt.bgra = (cd->Format == 87 || cd->Format == 88 || cd->Format == 90 || cd->Format == 91);
    if (k < g_jt.want && k < JT_MAX) {
        if (!probe_tex(dev, cd->Width, cd->Height, cd->Format, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, &g_jt.st[k])) { LOG(log_s("jtest: staging texture failed")); g_jt.want = k; }
        else {
            ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_jt.st[k], col_res);
            g_jt.jx[k] = g_dl.jx; g_jt.jy[k] = g_dl.jy;
            g_jt.rx[k] = *(float *)(self + 0xf20); g_jt.ry[k] = *(float *)(self + 0xf24);
            g_jt.p20[k] = *(float *)(self + 0x180); g_jt.p21[k] = *(float *)(self + 0x184);
            g_jt.u20[k] = U[8]; g_jt.u21[k] = U[9];
            g_jt.n = ++k;
        }
    }
    if (k < g_jt.want) return;
    for (i = 0; i < k; i++) {
        WCHAR tag[8]; float hw = (float)cd->Width * 500.0f, hh = (float)cd->Height * 500.0f;
        tag[0] = 'j'; tag[1] = 't'; tag[2] = '_'; tag[3] = (WCHAR)('0' + i / 10); tag[4] = (WCHAR)('0' + i % 10); tag[5] = 0;
        LOG(log_s("jtest: frame "); log_i(i); log_s(" reported jitter mpx "); log_i((int)(g_jt.jx[i] * 1000)); log_s(" "); log_i((int)(g_jt.jy[i] * 1000));
            log_s(" | renderer f20/f24 as mpx "); log_i((int)(g_jt.rx[i] * hw)); log_s(" "); log_i((int)(g_jt.ry[i] * hh));
            log_s(" | proj R+0x160 m20/m21 as mpx "); log_i((int)(g_jt.p20[i] * hw)); log_s(" "); log_i((int)(g_jt.p21[i] * hh));
            log_s(" | unjittered m20/m21 as mpx "); log_i((int)(g_jt.u20[i] * hw)); log_s(" "); log_i((int)(g_jt.u21[i] * hh)));
        dump_ppm(ctx, g_jt.st[i], cd->Width, cd->Height, tag, g_jt.bgra);
        REL(g_jt.st[i]); g_jt.st[i] = NULL;
    }
    LOG(log_s("jtest: done, "); log_i(k); log_s(" frames"));
    g_jt.want = 0; g_jt.n = 0;
}
/* called inside the saved-state window, after EvaluateFeature */
static void probe_frame(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11ShaderResourceView *csrv, ID3D11Resource *col_res, const D3D11_TEXTURE2D_DESC *cd)
{
    unsigned int cur, prev; D3D11_MAPPED_SUBRESOURCE mi, mo; int bi, bo, r1, g1, b1, r2, g2, b2;
    if (!g_cfg.probe || !probe_init(dev, cd)) return;
    if (g_pr.out_of != g_dl.out) {
        D3D11_SHADER_RESOURCE_VIEW_DESC sd; memset(&sd, 0, sizeof sd);
        sd.Format = uav_format(g_dl.out_fmt); sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
        REL(g_pr.out_srv);
        if (FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dl.out, &sd, &g_pr.out_srv))) { g_pr.out_srv = NULL; return; }
        g_pr.out_of = g_dl.out;
    }
    cur = g_pr.frames & 1; prev = cur ^ 1;
    probe_draw(ctx, csrv, g_pr.rtv_in, cd->Width, cd->Height);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_pr.st_in[cur], (ID3D11Resource *)g_pr.rt_in);
    probe_draw(ctx, g_pr.out_srv, g_pr.rtv_out, g_dl.nw, g_dl.nh);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_pr.st_out[cur], (ID3D11Resource *)g_pr.rt_out);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_pr.ring[cur], col_res);
    if (g_pr.frames > 0) {
        if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_pr.st_in[prev], 0, D3D11_MAP_READ, 0, &mi))) {
            bi = probe_stats((const BYTE *)mi.pData, mi.RowPitch, &r1, &g1, &b1);
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_pr.st_in[prev], 0);
            bo = -1; r2 = g2 = b2 = 0;
            if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_pr.st_out[prev], 0, D3D11_MAP_READ, 0, &mo))) {
                bo = probe_stats((const BYTE *)mo.pData, mo.RowPitch, &r2, &g2, &b2);
                ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_pr.st_out[prev], 0);
            }
            /* a one-frame glitch = the input jumps away from the previous frame (blue fraction or mean colour) and the
             * previous frame itself was not flagged (so loading screens / sky shots do not count) */
            { int dblue = bi - g_pr.pbi, dsum = (r1 - g_pr.pr) + (g1 - g_pr.pg) + (b1 - g_pr.pb), hue = (b1 - r1) - (g_pr.pb - g_pr.pr), pbi0 = g_pr.pbi;
              int spike = g_pr.frames > 1 && !g_pr.pflag && (dblue >= 12 || dblue <= -12 || hue >= 12 || hue <= -12 || dsum >= 60 || dsum <= -60);
              unsigned int hi = g_pr.hn & 15, k;
              g_pr.pflag = spike; g_pr.pbi = bi; g_pr.pr = r1; g_pr.pg = g1; g_pr.pb = b1;
              g_pr.hist[hi][0] = bi; g_pr.hist[hi][1] = r1; g_pr.hist[hi][2] = g1; g_pr.hist[hi][3] = b1; g_pr.hn++;
              if (g_pr.after > 0 && --g_pr.after == 0) {   /* 8 frames after a spike: print them, oldest first */
                  DLOG(log_s("probe: after spike, frames "); log_u(g_dl.frames - 8); log_s(".."); log_u(g_dl.frames - 1); log_s(" input r/g/b:");
                      for (k = 8; k >= 1; k--) { int *e = g_pr.hist[(g_pr.hn - k) & 15]; log_s(" "); log_i(e[1]); log_s("/"); log_i(e[2]); log_s("/"); log_i(e[3]); });
              }
            if (spike && g_pr.logs < 40) {
                g_pr.logs++; g_pr.after = 8;
                DLOG(log_s("probe: SPIKE frame "); log_u(g_dl.frames - 1); log_s(": prev input blue "); log_i(pbi0); log_s("% -> input blue "); log_i(bi); log_s("% mean "); log_i(r1); log_s("/"); log_i(g1); log_s("/"); log_i(b1);
                    log_s(", output blue "); log_i(bo); log_s("% mean "); log_i(r2); log_s("/"); log_i(g2); log_s("/"); log_i(b2); log_s(", reset "); log_i(g_dl.reset); log_s("; previous 7 frames r/g/b:");
                    for (k = 8; k >= 2; k--) { int *e = g_pr.hist[(g_pr.hn - k) & 15]; log_s(" "); log_i(e[1]); log_s("/"); log_i(e[2]); log_s("/"); log_i(e[3]); }
                    log_s("; bind masks last 8 hooks (spike frame = 2nd last):"); for (k = 8; k >= 1; k--) { log_s(" "); log_x(g_bmask[(g_bmask_n - k) & 15]); });
                DLOG(log_s("postfx: game FX state last 4 hooks (spike frame = 2nd last):"); for (k = 4; k >= 1; k--) fx_log_state(k));
                if (g_pr.dumps < 4 && g_dl.reset == 0) { WCHAR tag[8] = L"blue_0"; g_pr.dumps++; tag[5] = (WCHAR)('0' + g_pr.dumps % 10); dump_ppm(ctx, g_pr.ring[prev], cd->Width, cd->Height, tag, 0); }
            } else if (g_pr.frames == 2 || (g_pr.frames % 600) == 0) {
                DLOG(log_s("probe: frame "); log_u(g_dl.frames - 1); log_s(" input blue "); log_i(bi); log_s("% mean "); log_i(r1); log_s("/"); log_i(g1); log_s("/"); log_i(b1);
                    log_s(", output blue "); log_i(bo); log_s("% mean "); log_i(r2); log_s("/"); log_i(g2); log_s("/"); log_i(b2); log_s(", game FX"); if (g_fxh_n) fx_log_state(1); if (g_fx_wrapped >= 0) { log_s(" wrapped Render calls "); log_u(g_fx_wrap_calls); });
            } }
        }
    }
    g_pr.frames++;
}
#else
#define probe_frame(dev, ctx, csrv, col_res, cd) ((void)0)
#define dump_frame(dev, ctx, res, cd) ((void)0)
#define jt_frame(dev, ctx, self, res, cd) ((void)0)
#define vstat_frame(dev, ctx, v, w, h) ((void)0)
#define vdiff_frame(dev, ctx) ((void)0)
#endif
