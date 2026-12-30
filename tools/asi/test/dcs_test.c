/* dcs_test.c: mac_dcs.h (SwapDeviceContextState made from Get / Set calls) on a real D3D11 device: Wine's wined3d, on a virtual display.
 * Round 0 runs Wine's own SwapDeviceContextState, round 1 ours, with the same steps and the same checks:
 *   the game's state is set -> swap to the overlay's object -> the context is clear -> other state is set -> swap back -> everything is as before;
 *   second visit: the overlay's object still has its state; no reference is lost or left over.
 * Cannot test: DXMT itself, the overlay. Run: see ../test.sh. Exit code is nonzero on failure. */
#include "../kcd_dlss.c"
static int t_fail, t_n, t_round;
#include "finish_d3d_test.h"
static void t_out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, NULL); }
static void t_num(int x) { char b[12]; int k = 11, m = x < 0; if (m) x = -x; b[k] = 0; do { b[--k] = (char)('0' + x % 10); x /= 10; } while (x); if (m) b[--k] = '-'; t_out(b + k); }
static void t_check(int ok, const char *what, int line) { t_n++; if (!ok) { t_fail++; t_out("FAIL  dcs round "); t_num(t_round); t_out(" line "); t_num(line); t_out(": "); t_out(what); t_out("\n"); } }
#define T(x) t_check((x) ? 1 : 0, #x, __LINE__)
typedef HRESULT (WINAPI *PFN_D3DCompile)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *, UINT, UINT, ID3D10Blob **, ID3D10Blob **);
typedef void (STDMETHODCALLTYPE *PFN_Swap)(ID3D11DeviceContext *c, IUnknown *st, IUnknown **prev);
typedef HRESULT (STDMETHODCALLTYPE *PFN_CreateState)(void *, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, REFIID, D3D_FEATURE_LEVEL *, IUnknown **);
static ID3D11Device *D; static ID3D11DeviceContext *C;
static ULONG refs(void *p) { IUnknown_AddRef((IUnknown *)p); return IUnknown_Release((IUnknown *)p); }

static ID3D11Buffer *mkbuf(UINT bytes, UINT bind) { D3D11_BUFFER_DESC d; ID3D11Buffer *b = NULL; memset(&d, 0, sizeof d); d.ByteWidth = bytes; d.BindFlags = bind; T(SUCCEEDED(ID3D11Device_CreateBuffer(D, &d, NULL, &b))); return b; }
static ID3D11Texture2D *mktex(UINT w, UINT bind, DXGI_FORMAT f) { D3D11_TEXTURE2D_DESC d; ID3D11Texture2D *t = NULL; memset(&d, 0, sizeof d); d.Width = d.Height = w; d.MipLevels = d.ArraySize = 1; d.Format = f; d.SampleDesc.Count = 1; d.BindFlags = bind; T(SUCCEEDED(ID3D11Device_CreateTexture2D(D, &d, NULL, &t))); return t; }
static ID3D11SamplerState *mksamp(float bias) { D3D11_SAMPLER_DESC d; ID3D11SamplerState *s = NULL; memset(&d, 0, sizeof d); d.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; d.AddressU = d.AddressV = d.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; d.MipLODBias = bias; d.ComparisonFunc = D3D11_COMPARISON_NEVER; d.MaxLOD = 9; T(SUCCEEDED(ID3D11Device_CreateSamplerState(D, &d, &s))); return s; }

/* one full set of objects; set 0 = the game's, set 1 = the overlay's */
static struct Set { ID3D11Buffer *cb[6], *vb, *ib, *so; ID3D11ShaderResourceView *srv[6]; ID3D11SamplerState *ss[6]; void *sh[6]; ID3D11RenderTargetView *rt[2]; ID3D11DepthStencilView *ds; ID3D11UnorderedAccessView *uav, *csuav;
    ID3D11BlendState *bs; ID3D11DepthStencilState *dss; ID3D11RasterizerState *rs; ID3D11InputLayout *il; } S[2];
#define CBUF "cbuffer c : register(b1) { float4 k; };\n"
static const char *const hlsl[6] = { CBUF "float4 main(float4 p : SV_Position) : SV_Target { return k * p.x; }\n", CBUF "float4 main(float4 p : POSITION) : SV_Position { return p * k; }\n",
    "struct V { float4 p : SV_Position; };\n[maxvertexcount(3)] void main(triangle V i[3], inout TriangleStream<V> s) { s.Append(i[0]); s.Append(i[1]); s.Append(i[2]); }\n", NULL, NULL,
    CBUF "RWTexture2D<float> u : register(u0);\n[numthreads(1,1,1)] void main(uint3 t : SV_DispatchThreadID) { u[t.xy] = k.x; }\n" };
static UINT slen(const char *s) { UINT n = 0; while (s[n]) n++; return n; }
static void mkset(struct Set *s, int n, PFN_D3DCompile cc)
{
    static const char *const prof[6] = { "ps_5_0", "vs_5_0", "gs_5_0", NULL, NULL, "cs_5_0" };
    D3D11_BLEND_DESC bd; D3D11_DEPTH_STENCIL_DESC dd; D3D11_RASTERIZER_DESC rd; ID3D11Texture2D *t; int i;
    for (i = 0; i < 6; i++) {
        ID3D10Blob *b = NULL;
        s->cb[i] = mkbuf(256, D3D11_BIND_CONSTANT_BUFFER); s->ss[i] = mksamp((float)(i + 10 * n) / 8 - 3);
        t = mktex(16, D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R8G8B8A8_UNORM); T(SUCCEEDED(ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)t, NULL, &s->srv[i]))); ID3D11Texture2D_Release(t);
        if (!prof[i]) continue;
        if (FAILED(cc(hlsl[i], slen(hlsl[i]), NULL, NULL, NULL, "main", prof[i], 0, 0, &b, NULL)) || !b) { if (!n) { t_out("note  dcs: this Wine cannot compile "); t_out(prof[i]); t_out(", stage without a shader\n"); } T(i == 2); continue; }   /* gs only */
        { void *p = ID3D10Blob_GetBufferPointer(b); SIZE_T z = ID3D10Blob_GetBufferSize(b);
          if (i == 0) ID3D11Device_CreatePixelShader(D, p, z, NULL, (ID3D11PixelShader **)&s->sh[i]);
          if (i == 1) { D3D11_INPUT_ELEMENT_DESC e; memset(&e, 0, sizeof e); e.SemanticName = "POSITION"; e.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; ID3D11Device_CreateVertexShader(D, p, z, NULL, (ID3D11VertexShader **)&s->sh[i]); T(SUCCEEDED(ID3D11Device_CreateInputLayout(D, &e, 1, p, z, &s->il))); }
          if (i == 2) ID3D11Device_CreateGeometryShader(D, p, z, NULL, (ID3D11GeometryShader **)&s->sh[i]);
          if (i == 5) ID3D11Device_CreateComputeShader(D, p, z, NULL, (ID3D11ComputeShader **)&s->sh[i]);
          T(s->sh[i] != NULL); }
        ID3D10Blob_Release(b);
    }
    s->vb = mkbuf(256, D3D11_BIND_VERTEX_BUFFER); s->ib = mkbuf(256, D3D11_BIND_INDEX_BUFFER); s->so = mkbuf(256, D3D11_BIND_STREAM_OUTPUT);
    for (i = 0; i < 2; i++) { t = mktex(64, D3D11_BIND_RENDER_TARGET, DXGI_FORMAT_R8G8B8A8_UNORM); T(SUCCEEDED(ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)t, NULL, &s->rt[i]))); ID3D11Texture2D_Release(t); }
    t = mktex(64, D3D11_BIND_DEPTH_STENCIL, DXGI_FORMAT_D24_UNORM_S8_UINT); T(SUCCEEDED(ID3D11Device_CreateDepthStencilView(D, (ID3D11Resource *)t, NULL, &s->ds))); ID3D11Texture2D_Release(t);
    t = mktex(64, D3D11_BIND_UNORDERED_ACCESS, DXGI_FORMAT_R32_FLOAT); T(SUCCEEDED(ID3D11Device_CreateUnorderedAccessView(D, (ID3D11Resource *)t, NULL, &s->uav))); ID3D11Texture2D_Release(t);
    t = mktex(64, D3D11_BIND_UNORDERED_ACCESS, DXGI_FORMAT_R32_FLOAT); T(SUCCEEDED(ID3D11Device_CreateUnorderedAccessView(D, (ID3D11Resource *)t, NULL, &s->csuav))); ID3D11Texture2D_Release(t);
    memset(&bd, 0, sizeof bd); bd.RenderTarget[0].BlendEnable = TRUE; bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE; bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = n ? D3D11_BLEND_ZERO : D3D11_BLEND_ONE;
    bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; bd.RenderTarget[0].RenderTargetWriteMask = 15; T(SUCCEEDED(ID3D11Device_CreateBlendState(D, &bd, &s->bs)));
    memset(&dd, 0, sizeof dd); dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; dd.DepthFunc = n ? D3D11_COMPARISON_LESS : D3D11_COMPARISON_GREATER; T(SUCCEEDED(ID3D11Device_CreateDepthStencilState(D, &dd, &s->dss)));
    memset(&rd, 0, sizeof rd); rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = n ? D3D11_CULL_NONE : D3D11_CULL_FRONT; rd.ScissorEnable = TRUE; T(SUCCEEDED(ID3D11Device_CreateRasterizerState(D, &rd, &s->rs)));
}
static void bind(struct Set *s, int n)   /* different slots for the two sets, so that left-over state shows */
{
    static const BYTE cb_slot[6] = { 16, 7, 22, 62, 66, 71 }; UINT str = 16 + (UINT)n, off = 32, k = (UINT)n, neg = 0, i; float bf[4] = { .1f, .2f, .3f, .4f + (float)n };
    D3D11_VIEWPORT vp[2] = { { (float)n, 1, 30, 40, 0, 1 }, { 5, 6, 7, 8, 0, 1 } }; D3D11_RECT sc[2] = { { 1, 2, 33 + n, 44 }, { 5, 6, 17, 18 } };
    ID3D11DeviceContext_ClearState(C);
    for (i = 0; i < 6; i++) {
        if (s->sh[i]) DCS_FN(C, g_dcs_st[i].set_sh, PFN_SetSh)(C, s->sh[i], NULL, 0);
        DCS_FN(C, cb_slot[i], PFN_SetN)(C, 1 + k, 1, (void *const *)&s->cb[i]); DCS_FN(C, g_dcs_st[i].set_srv, PFN_SetN)(C, 3 + 100 * k, 1, (void *const *)&s->srv[i]);
        g_ctxh[0].ss[i](C, 2 + k, 1, &s->ss[i]);
    }
    ID3D11DeviceContext_IASetInputLayout(C, s->il); ID3D11DeviceContext_IASetVertexBuffers(C, 1 + k, 1, &s->vb, &str, &off); ID3D11DeviceContext_IASetIndexBuffer(C, s->ib, n ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT, 8);
    ID3D11DeviceContext_IASetPrimitiveTopology(C, n ? D3D11_PRIMITIVE_TOPOLOGY_LINELIST : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    if (n) g_ctxh[0].omrt(C, 1, s->rt, s->ds); else g_ctxh[0].omrtuav(C, 2, s->rt, s->ds, 3, 1, &s->uav, &neg);   /* u2 empty, u3 used */
    ID3D11DeviceContext_CSSetUnorderedAccessViews(C, 1 + k, 1, &s->csuav, &neg); ID3D11DeviceContext_SOSetTargets(C, 1, &s->so, &off);
    ID3D11DeviceContext_OMSetBlendState(C, s->bs, bf, 0xff0f + k); g_ctxh[0].omds(C, s->dss, 5 + k); ID3D11DeviceContext_RSSetState(C, s->rs);
    ID3D11DeviceContext_RSSetViewports(C, 2 - k, vp); ID3D11DeviceContext_RSSetScissorRects(C, 2 - k, sc);
}
static void holds(struct Set *s, int n, int line)   /* what the context has now against what bind() has set */
{
    DcsState *q = dcs_capture(C); int i, k = n;
#define H(x) t_check((x) ? 1 : 0, #x, line)
    for (i = 0; i < 6; i++) { H(q->st[i].sh == s->sh[i]); H(q->st[i].cb[1 + k] == s->cb[i]); H(dcs_used(q->st[i].cb, DCS_CB) == (UINT)(2 + k)); H(q->st[i].num[1 + k] >= 16); H(q->st[i].srv[3 + 100 * k] == s->srv[i]);
        H(dcs_used(q->st[i].srv, DCS_SRV) == (UINT)(4 + 100 * k)); H(q->st[i].ss[2 + k] == s->ss[i]); H(dcs_used(q->st[i].ss, DCS_SS) == (UINT)(3 + k)); }
    H(q->il == s->il); H(q->vb[1 + k] == s->vb && q->vbs[1 + k] == (UINT)(16 + n) && q->vbo[1 + k] == 32); H(q->ib == s->ib && q->ibo == 8 && q->ibf == (n ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT));
    H(q->topo == (n ? D3D11_PRIMITIVE_TOPOLOGY_LINELIST : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP)); H(q->rtv[0] == s->rt[0] && q->rtv[1] == (n ? NULL : (void *)s->rt[1]) && q->nrt == (UINT)(2 - n)); H(q->dsv == s->ds);
    H(n ? !q->nuav : q->nuav == 2 && !q->uav[0] && q->uav[1] == s->uav); H(q->csuav[1 + k] == s->csuav); H(q->so[0] == s->so); H(q->bs == s->bs && q->mask == (UINT)(0xff0f + n) && q->bf[3] == .4f + (float)n);
    H(q->ds == s->dss && q->sref == (UINT)(5 + n)); H(q->rs == s->rs); H(q->nvp == (UINT)(2 - n) && q->vp[0].TopLeftX == (float)n && q->vp[0].Height == 40); H(n || q->vp[1].Width == 7); H(q->nsc == (UINT)(2 - n) && q->sc[0].right == 33 + n);
    dcs_release(q);
}
static void clear_now(int line)
{
    DcsState *q = dcs_capture(C); int i;
    for (i = 0; i < 6; i++) H(!q->st[i].sh && !dcs_used(q->st[i].cb, DCS_CB) && !dcs_used(q->st[i].srv, DCS_SRV) && !dcs_used(q->st[i].ss, DCS_SS));
    H(!q->il && !dcs_used((void *const *)q->vb, DCS_VB) && !q->ib && !q->topo && !q->nrt && !q->dsv && !q->nuav && !dcs_used(q->csuav, DCS_UAV) && !q->bs && !q->ds && !q->rs && !q->nvp && !q->nsc && !q->pred);
    dcs_release(q);
}
static ULONG sum(struct Set *s) { ULONG r = 0; void **p = (void **)s; UINT i; for (i = 0; i < sizeof *s / sizeof(void *); i++) if (p[i]) r += refs(p[i]); return r; }
static IUnknown *mkobj(void)
{
    void *d1 = NULL; IUnknown *o = NULL; D3D_FEATURE_LEVEL fl = ID3D11Device_GetFeatureLevel(D);
    T(SUCCEEDED(ID3D11Device_QueryInterface(D, &g_dcs_dev1, &d1))); T(SUCCEEDED(DCS_FN(d1, 47, PFN_CreateState)(d1, 0, &fl, 1, D3D11_SDK_VERSION, &g_dcs_dev1, NULL, &o))); T(o != NULL); dcs_rel(d1); return o;
}
void dcs_entry(void)
{
    typedef HRESULT (WINAPI *PFN_Create)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
    HMODULE m = LoadLibraryW(L"d3d11.dll"), dc = LoadLibraryW(L"d3dcompiler_47.dll"), dx; PFN_Create create = (PFN_Create)(void *)GetProcAddress(m, "D3D11CreateDevice"); void **vt; ULONG r0, r1; int i; LARGE_INTEGER a, b, f;
    InitializeCriticalSection(&g_log_cs); g_mac = 1;
    if (FAILED(create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &D, NULL, &C)) || !dc) { t_out("FAIL  dcs: no D3D11 device or no shader compiler (needs a display: xvfb-run)\n"); ExitProcess(1); }
    hook_ctx(C); T(g_ctxh_n == 1); vt = *(void ***)C;
    T(!dcs_is_stub(GetModuleHandleW(L"kernel32.dll")));
    dx = LoadLibraryExW(L"d3d11-crossover.dll", NULL, DONT_RESOLVE_DLL_REFERENCES); if (dx) T(dcs_is_stub(dx)); else t_out("note  dcs: CrossOver's d3d11.dll not here, stub detection not tested on it\n");
    { void *q = vt[DCS_SLOT]; dcs_install(C); T(vt[DCS_SLOT] == q); }   /* no DXMT here: left alone */
    mkset(&S[0], 0, (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile")); mkset(&S[1], 1, (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile"));
    for (t_round = 0; t_round < 2; t_round++) {
        IUnknown *ov = mkobj(), *game = NULL, *ov2 = NULL; PFN_Swap swap; ULONG ro;
        if (t_round) { DWORD old; T(VirtualProtect(&vt[DCS_SLOT], 8, PAGE_READWRITE, &old)); vt[DCS_SLOT] = (void *)my_SwapState; }
        swap = (PFN_Swap)vt[DCS_SLOT]; ID3D11DeviceContext_ClearState(C); r0 = sum(&S[0]); r1 = sum(&S[1]); ro = refs(ov);
        bind(&S[0], 0); holds(&S[0], 0, __LINE__);
        for (i = 0; i < 3; i++) {
            game = ov2 = NULL; swap(C, ov, &game); T(game != NULL && game != ov);
            if (i == 0) clear_now(__LINE__); else holds(&S[1], 1, __LINE__);           /* later visits: the overlay's own state is still there */
            if (i == 0) { bind(&S[1], 1); holds(&S[1], 1, __LINE__); }
            swap(C, game, i == 1 ? NULL : &ov2); T(i == 1 || ov2 == ov); holds(&S[0], 0, __LINE__);
            if (ov2) IUnknown_Release(ov2);
            IUnknown_Release(game);
        }
        T(refs(ov) == ro);
        ID3D11DeviceContext_ClearState(C); T(sum(&S[0]) == r0);
        IUnknown_Release(ov); T(sum(&S[1]) == r1);                                      /* the object is gone and with it the state it kept */
        if (t_round) { bind(&S[0], 0); QueryPerformanceFrequency(&f); ov = mkobj(); QueryPerformanceCounter(&a); for (i = 0; i < 200; i++) { swap(C, ov, &game); swap(C, game, NULL); IUnknown_Release(game); } QueryPerformanceCounter(&b);
            holds(&S[0], 0, __LINE__); t_out("note  dcs: one swap and back takes "); t_num((int)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart / 200)); t_out(" us here\n"); IUnknown_Release(ov); }
    }
    t_out(t_fail ? "FAIL  dcs test: " : "ok    dcs test: "); t_num(t_n - t_fail); t_out(" checks passed"); if (t_fail) t_out(" (some FAILED, see above)"); t_out("\n");
    finish_test(t_fail);
}
