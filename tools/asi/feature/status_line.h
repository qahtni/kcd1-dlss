/* Part of kcd_dlss.c: the two lines in the corner of the picture. */
/* ---- status line (1.2.0) ----
 * r_DLSSInfo 1 or ShowInfo = 1: two lines in the corner of the picture. Without it they show for 20 seconds when an upscaling mode is set
 * and nothing can upscale: most players never open the log. Drawn after the 3D picture and before the UI, so frame generation treats it as UI. */
#include "../font8x16.h"
#define INFO_COLS 96
#define INFO_ROWS 2
static const char INFO_HLSL[] =
"cbuffer C : register(b0) { uint4 font[95]; uint4 text[12]; float4 org; };\n"   /* org: left, top, size of a pixel */
"float4 vs(uint id : SV_VertexID) : SV_Position { float2 u = float2((id << 1) & 2, id & 2); return float4(u * float2(2, -2) + float2(-1, 1), 0, 1); }\n"
"float4 ps(float4 pos : SV_Position) : SV_Target {\n"
"  uint2 q = uint2((pos.xy - org.xy) / org.z); uint i = (q.y >> 4) * 96 + (q.x >> 3), c = (text[i >> 4][(i >> 2) & 3] >> ((i & 3) * 8)) & 255;\n"
"  if (c < 32 || c > 126) return float4(0, 0, 0, 0.6);\n"
"  uint r = q.y & 15, b = (font[c - 32][r >> 2] >> ((r & 3) * 8)) & 255;\n"
"  return (b >> (7 - (q.x & 7))) & 1 ? float4(1, 1, 1, 1) : float4(0, 0, 0, 0.6);\n"
"}\n";
typedef struct { unsigned int font[95][4]; char text[INFO_ROWS][INFO_COLS]; float org[4]; } InfoConst;
static struct { ID3D11Device *dev; ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11Buffer *cb; ID3D11BlendState *bs; int failed, len[INFO_ROWS], fps, made; UINT n, made0; DWORD t0, notice; } g_in;
static InfoConst g_ic;
static void in_s(int row, const char *s) { while (*s && g_in.len[row] < INFO_COLS) g_ic.text[row][g_in.len[row]++] = *s++; }
static void in_u(int row, unsigned v) { char b[12]; utoa_w(b, v); in_s(row, b); }
static void info_text(void)
{
    BYTE *r = WH(A_RENDERER); unsigned p; char m[2] = { 0, 0 };
    memset(g_ic.text, 0, sizeof g_ic.text); g_in.len[0] = g_in.len[1] = 0;
    in_s(0, PLUGIN_TITLE);
    if (g_no_upscaler || g_dl.disabled) { in_s(0, " is not running, the game keeps its own resolution:"); in_s(1, g_dl.why ? g_dl.why : "see KCDDLSS.log next to the game's exe"); return; }
    in_s(0, ": ");
    if (g_cfg.mode == MODE_NATIVE) in_s(0, "off");
    else {
        in_s(0, g_cfg.mode >= 0 ? MODE_NAMES[g_cfg.mode] : "Auto");
        if (r) { in_s(0, "  "); in_u(0, *(UINT *)(r + R_RENDER_W)); in_s(0, "x"); in_u(0, *(UINT *)(r + R_RENDER_H)); in_s(0, " -> "); in_u(0, *(UINT *)(r + R_NATIVE_W)); in_s(0, "x"); in_u(0, *(UINT *)(r + R_NATIVE_H)); }
        p = preset_value(g_dl.quality); m[0] = p ? (char)('A' + p - 1) : 0;
        in_s(0, g_mac ? "  MetalFX" : g_cfg.ngxdll[0] ? "  OptiScaler" : p ? "  model " : "  default model"); if (!g_mac && !g_cfg.ngxdll[0]) in_s(0, m);
        if (g_dl.hdr) in_s(0, "  HDR");
        if (g_cfg.sharpness > 0) { in_s(0, "  sharpening "); in_u(0, (unsigned)(g_cfg.sharpness * 100 + 0.5f)); in_s(0, "%"); }
    }
    in_u(1, (unsigned)g_in.fps); in_s(1, " fps");
    if (g_cfg.fg) { if (g_in.made > 0) { in_s(1, ", "); in_u(1, (unsigned)(g_in.fps + g_in.made)); in_s(1, " with frame generation"); } else in_s(1, ", no generated frames now"); }
}
static void info_tick(void)   /* once a frame */
{
    DWORD now = GetTickCount(), dt = now - g_in.t0; g_in.n++;
    if (dt < 500) return;
    if (dt < 5000) { g_in.fps = (int)((g_in.n * 1000 + dt / 2) / dt); g_in.made = (int)(((g_fg.made - g_in.made0) * 1000 + dt / 2) / dt); if (g_in.made < 0) g_in.made = 0; }
    g_in.t0 = now; g_in.n = 0; g_in.made0 = g_fg.made;
}
static int info_init(ID3D11Device *dev)
{
    HMODULE dc; PFN_D3DCompile compile; ID3D10Blob *v = NULL, *p = NULL, *err = NULL; D3D11_BUFFER_DESC bd; D3D11_BLEND_DESC b;
    if (g_in.dev == dev) return !g_in.failed;
    REL(g_in.vs); REL(g_in.ps); REL(g_in.cb); REL(g_in.bs); g_in.dev = dev; g_in.failed = 1;
    dc = GetModuleHandleW(L"d3dcompiler_47.dll"); if (!dc) dc = LoadLibraryW(L"d3dcompiler_47.dll");
    compile = dc ? (PFN_D3DCompile)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    memset(&bd, 0, sizeof bd); bd.ByteWidth = sizeof(InfoConst); bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    memset(&b, 0, sizeof b); b.RenderTarget[0].BlendEnable = TRUE; b.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA; b.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA; b.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO; b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE; b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; b.RenderTarget[0].RenderTargetWriteMask = 7;
    memcpy(g_ic.font, FONT8X16, sizeof g_ic.font);
    if (compile && SUCCEEDED(compile(INFO_HLSL, sizeof INFO_HLSL - 1, "kcd_dlss_info", NULL, NULL, "vs", "vs_5_0", (1 << 15), 0, &v, &err)) && v
        && SUCCEEDED(compile(INFO_HLSL, sizeof INFO_HLSL - 1, "kcd_dlss_info", NULL, NULL, "ps", "ps_5_0", (1 << 15), 0, &p, &err)) && p
        && SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(v), ID3D10Blob_GetBufferSize(v), NULL, &g_in.vs))
        && SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(p), ID3D10Blob_GetBufferSize(p), NULL, &g_in.ps))
        && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_in.cb)) && SUCCEEDED(ID3D11Device_CreateBlendState(dev, &b, &g_in.bs))) g_in.failed = 0;
    if (g_in.failed) LOG(log_s("info: the status line cannot be drawn"); if (err) { log_s(": "); log_s((const char *)ID3D10Blob_GetBufferPointer(err)); });
    REL(v); REL(p); REL(err);
    return !g_in.failed;
}
static void info_paint(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *to, UINT w, UINT h)   /* the text in g_ic onto a picture of w x h */
{
    ID3D11RenderTargetView *rtv = NULL, *rt[1]; D3D11_VIEWPORT vp; ID3D11Buffer *cb[1]; int z = (int)(h + 540) / 1080, cols = g_in.len[0] > g_in.len[1] ? g_in.len[0] : g_in.len[1];
    if (!info_init(dev) || FAILED(ID3D11Device_CreateRenderTargetView(dev, to, NULL, &rtv))) return;   /* the view is not kept: a held back buffer blocks a resize */
    if (z < 1) z = 1;
    g_ic.org[0] = g_ic.org[1] = (float)(8 * z); g_ic.org[2] = (float)z;
    vp.TopLeftX = vp.TopLeftY = (float)(8 * z); vp.Width = (float)(cols * 8 * z); vp.Height = (float)(INFO_ROWS * 16 * z); vp.MinDepth = 0; vp.MaxDepth = 1;
    if (vp.TopLeftX + vp.Width > (float)w) vp.Width = (float)w - vp.TopLeftX;
    rt[0] = rtv; cb[0] = g_in.cb;
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)g_in.cb, 0, NULL, &g_ic, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, NULL);
    ID3D11DeviceContext_OMSetBlendState(ctx, g_in.bs, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_in.vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_in.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, cb);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    rt[0] = NULL; ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rt, NULL);
    ID3D11RenderTargetView_Release(rtv);
}
static void info_draw(BYTE *self)
{
    ID3D11Resource *bb; ID3D11Device *dev = NULL; ID3D11DeviceContext *ctx = NULL; D3D11_TEXTURE2D_DESC d; CtxState st; DWORD now = GetTickCount(); int df = g_df_state;
    int stuck = g_startup_done && g_cfg.mode != MODE_NATIVE && (g_no_upscaler || g_dl.disabled);
    if (!stuck) g_in.notice = 0; else if (!g_in.notice) g_in.notice = now | 1;
    if (!g_cfg.showinfo && !(stuck && now - g_in.notice < 20000)) return;
    bb = back_buffer(self); if (!bb) return;
    if (tex_desc(bb, &d)) {
        ID3D11Resource_GetDevice(bb, &dev); if (dev) ID3D11Device_GetImmediateContext(dev, &ctx);
        if (ctx) { ID3D11DeviceContext *ov = g_ov.c; g_ov.c = NULL; g_df_state = 0; info_text(); ctx_save(ctx, &st); info_paint(dev, ctx, bb, d.Width, d.Height); ctx_restore(ctx, &st); g_df_state = df; g_ov.c = ov;   /* our own draw: the interface has not begun */ ID3D11DeviceContext_Release(ctx); }
        if (dev) ID3D11Device_Release(dev);
    }
    ID3D11Resource_Release(bb);
}
static void stretch_frame(BYTE *self, BYTE draw);
