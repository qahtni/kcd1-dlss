/* mac_dcs.h: ID3D11DeviceContext1::SwapDeviceContextState for DXMT before 0.81 (CrossOver 26 has 0.72).
 * There the function is a stub that ends the process (abort, exit code 3). The Steam overlay calls it around its drawing, so the game closed
 * during its start whenever it was started through Steam with the overlay on. This is the function, made from the ordinary Get / Set calls:
 *   swap(new, &previous): the pipeline state is read and kept with the current state object, the context is cleared, and the state that was
 *   kept with the new object (if any) is set.
 * The kept state hangs on its state object as private data, so it goes away with the object, like the runtime's own.
 * Only used when the stub is there (dcs_is_stub); 0.81 and later, D3DMetal, DXVK, Windows and Linux are left alone. */
#define DCS_SLOT 131            /* index of SwapDeviceContextState in ID3D11DeviceContext1 */
#define DCS_CB 14
#define DCS_SRV 128
#define DCS_SS 16
#define DCS_VB 32
#define DCS_VP 16
#define DCS_UAV 8               /* feature level 11.0 */
#define DCS_FN(c, slot, T) ((T)(*(void ***)(c))[slot])
typedef void (STDMETHODCALLTYPE *PFN_SetN)(ID3D11DeviceContext *c, UINT s, UINT n, void *const *p);
typedef void (STDMETHODCALLTYPE *PFN_GetN)(ID3D11DeviceContext *c, UINT s, UINT n, void **p);
typedef void (STDMETHODCALLTYPE *PFN_SetCB1)(ID3D11DeviceContext *c, UINT s, UINT n, void *const *p, const UINT *first, const UINT *num);
typedef void (STDMETHODCALLTYPE *PFN_GetCB1)(ID3D11DeviceContext *c, UINT s, UINT n, void **p, UINT *first, UINT *num);
typedef void (STDMETHODCALLTYPE *PFN_SetSh)(ID3D11DeviceContext *c, void *sh, void *const *ci, UINT n);
typedef void (STDMETHODCALLTYPE *PFN_GetSh)(ID3D11DeviceContext *c, void **sh, void **ci, UINT *n);
/* per stage, in the order of g_ctxh.ss: PS VS GS HS DS CS */
static const struct { BYTE set_sh, get_sh, set_srv, get_srv, get_ss, set_cb1, get_cb1; } g_dcs_st[6] = {
    { 9, 74, 8, 73, 75, 123, 129 }, { 11, 76, 25, 84, 85, 119, 125 }, { 23, 82, 31, 87, 88, 122, 128 },
    { 60, 98, 59, 97, 99, 120, 126 }, { 64, 102, 63, 101, 103, 121, 127 }, { 69, 107, 67, 105, 108, 124, 130 } };
typedef struct DcsState {
    void **vt; LONG ref; int native;
    struct { void *sh, *cb[DCS_CB], *srv[DCS_SRV], *ss[DCS_SS]; UINT first[DCS_CB], num[DCS_CB]; } st[6];
    ID3D11InputLayout *il; ID3D11Buffer *vb[DCS_VB], *ib; UINT vbs[DCS_VB], vbo[DCS_VB], ibo; DXGI_FORMAT ibf; D3D11_PRIMITIVE_TOPOLOGY topo;
    void *rtv[8], *uav[DCS_UAV], *csuav[DCS_UAV]; ID3D11DepthStencilView *dsv; UINT nrt, nuav;
    ID3D11BlendState *bs; float bf[4]; UINT mask; ID3D11DepthStencilState *ds; UINT sref;
    ID3D11RasterizerState *rs; D3D11_VIEWPORT vp[DCS_VP]; D3D11_RECT sc[DCS_VP]; UINT nvp, nsc;
    ID3D11Buffer *so[4]; ID3D11Predicate *pred; BOOL predv;
} DcsState;
static const GUID g_dcs_guid = { 0x6b1f7c52, 0x3f0a, 0x4d1e, { 0x9a, 0x57, 0x4b, 0x43, 0x44, 0x31, 0x44, 0x43 } };
static const GUID g_dcs_dev1 = { 0xa04bfb29, 0x08ef, 0x43d6, { 0xa4, 0x9c, 0xa9, 0xbd, 0xbd, 0xcb, 0xe6, 0x86 } };   /* IID_ID3D11Device1 */
static const GUID g_dcs_unk = { 0, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };                                      /* IID_IUnknown */
static struct { ID3D11DeviceContext *ctx; IUnknown *cur; } g_dcs[4]; static int g_dcs_n; static UINT g_dcs_swaps;

static void dcs_rel(void *p) { if (p) IUnknown_Release((IUnknown *)p); }
static void dcs_reln(void **p, int n) { while (n--) dcs_rel(*p++); }
static HRESULT STDMETHODCALLTYPE dcs_qi(DcsState *s, REFIID id, void **o)
{
    const BYTE *a = (const BYTE *)id, *b = (const BYTE *)&g_dcs_unk; int i;
    if (!o) return E_POINTER;
    for (i = 0; i < 16; i++) if (a[i] != b[i]) { *o = NULL; return E_NOINTERFACE; }
    InterlockedIncrement(&s->ref); *o = s; return S_OK;
}
static ULONG STDMETHODCALLTYPE dcs_addref(DcsState *s) { return (ULONG)InterlockedIncrement(&s->ref); }
static ULONG STDMETHODCALLTYPE dcs_release(DcsState *s)
{
    LONG r = InterlockedDecrement(&s->ref); int i;
    if (r) return (ULONG)r;
    for (i = 0; i < 6; i++) { dcs_rel(s->st[i].sh); dcs_reln(s->st[i].cb, DCS_CB); dcs_reln(s->st[i].srv, DCS_SRV); dcs_reln(s->st[i].ss, DCS_SS); }
    dcs_rel(s->il); dcs_reln((void **)s->vb, DCS_VB); dcs_rel(s->ib); dcs_reln(s->rtv, 8); dcs_reln(s->uav, DCS_UAV); dcs_reln(s->csuav, DCS_UAV); dcs_rel(s->dsv);
    dcs_rel(s->bs); dcs_rel(s->ds); dcs_rel(s->rs); dcs_reln((void **)s->so, 4); dcs_rel(s->pred);
    HeapFree(GetProcessHeap(), 0, s);
    return 0;
}
static void *g_dcs_vt[3] = { (void *)dcs_qi, (void *)dcs_addref, (void *)dcs_release };
static UINT dcs_used(void *const *p, UINT n) { while (n && !p[n - 1]) n--; return n; }

static DcsState *dcs_capture(ID3D11DeviceContext *c)
{
    DcsState *s = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *s); int i;
    if (!s) return NULL;
    s->vt = g_dcs_vt; s->ref = 1; s->native = g_rt_native;
    for (i = 0; i < 6; i++) {
        DCS_FN(c, g_dcs_st[i].get_sh, PFN_GetSh)(c, &s->st[i].sh, NULL, NULL);
        DCS_FN(c, g_dcs_st[i].get_cb1, PFN_GetCB1)(c, 0, DCS_CB, s->st[i].cb, s->st[i].first, s->st[i].num);
        DCS_FN(c, g_dcs_st[i].get_srv, PFN_GetN)(c, 0, DCS_SRV, s->st[i].srv);
        DCS_FN(c, g_dcs_st[i].get_ss, PFN_GetN)(c, 0, DCS_SS, s->st[i].ss);
    }
    ID3D11DeviceContext_IAGetInputLayout(c, &s->il); ID3D11DeviceContext_IAGetVertexBuffers(c, 0, DCS_VB, s->vb, s->vbs, s->vbo);
    ID3D11DeviceContext_IAGetIndexBuffer(c, &s->ib, &s->ibf, &s->ibo); ID3D11DeviceContext_IAGetPrimitiveTopology(c, &s->topo);
    ID3D11DeviceContext_OMGetRenderTargets(c, 8, (ID3D11RenderTargetView **)s->rtv, &s->dsv); s->nrt = dcs_used(s->rtv, 8);
    if (s->nrt < DCS_UAV) {   /* UAV slots start behind the render targets */
        ID3D11DeviceContext_OMGetRenderTargetsAndUnorderedAccessViews(c, 0, NULL, NULL, s->nrt, DCS_UAV - s->nrt, (ID3D11UnorderedAccessView **)s->uav);
        s->nuav = dcs_used(s->uav, DCS_UAV - s->nrt);
    }
    ID3D11DeviceContext_OMGetBlendState(c, &s->bs, s->bf, &s->mask); ID3D11DeviceContext_OMGetDepthStencilState(c, &s->ds, &s->sref);
    ID3D11DeviceContext_RSGetState(c, &s->rs);
    s->nvp = s->nsc = DCS_VP; ID3D11DeviceContext_RSGetViewports(c, &s->nvp, s->vp); ID3D11DeviceContext_RSGetScissorRects(c, &s->nsc, s->sc);
    ID3D11DeviceContext_SOGetTargets(c, 4, s->so); ID3D11DeviceContext_GetPredication(c, &s->pred, &s->predv);
    ID3D11DeviceContext_CSGetUnorderedAccessViews(c, 0, DCS_UAV, (ID3D11UnorderedAccessView **)s->csuav);
    return s;
}
/* on a cleared context; the functions we have hooked are called behind our hooks: no second mip bias, no frame tick */
static void dcs_apply(ID3D11DeviceContext *c, DcsState *s)
{
    int i, h = ctxh_find(c); UINT n, k; UINT keep[DCS_UAV];
    for (i = 0; i < DCS_UAV; i++) keep[i] = (UINT)-1;   /* keep the hidden counters */
    for (i = 0; i < 6; i++) {
        if (s->st[i].sh) DCS_FN(c, g_dcs_st[i].set_sh, PFN_SetSh)(c, s->st[i].sh, NULL, 0);
        n = dcs_used(s->st[i].cb, DCS_CB);
        for (k = 0; k < n; k++) if (!s->st[i].num[k]) s->st[i].num[k] = 4096;   /* an empty slot between used ones */
        if (n) DCS_FN(c, g_dcs_st[i].set_cb1, PFN_SetCB1)(c, 0, n, s->st[i].cb, s->st[i].first, s->st[i].num);
        if ((n = dcs_used(s->st[i].ss, DCS_SS)) != 0) g_ctxh[h].ss[i](c, 0, n, (ID3D11SamplerState *const *)s->st[i].ss);
    }
    if (s->il) ID3D11DeviceContext_IASetInputLayout(c, s->il);
    if ((n = dcs_used((void *const *)s->vb, DCS_VB)) != 0) ID3D11DeviceContext_IASetVertexBuffers(c, 0, n, s->vb, s->vbs, s->vbo);
    if (s->ib) ID3D11DeviceContext_IASetIndexBuffer(c, s->ib, s->ibf, s->ibo);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, s->topo);
    /* outputs before the shader resources: a resource cannot be both, and the state we read had no such pair */
    if (s->nuav) g_ctxh[h].omrtuav(c, s->nrt, (ID3D11RenderTargetView *const *)s->rtv, s->dsv, s->nrt, s->nuav, (ID3D11UnorderedAccessView *const *)s->uav, keep);
    else if (s->nrt || s->dsv) g_ctxh[h].omrt(c, s->nrt, (ID3D11RenderTargetView *const *)s->rtv, s->dsv);
    if ((n = dcs_used(s->csuav, DCS_UAV)) != 0) ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, n, (ID3D11UnorderedAccessView *const *)s->csuav, keep);
    if ((n = dcs_used((void *const *)s->so, 4)) != 0) ID3D11DeviceContext_SOSetTargets(c, n, s->so, keep);
    for (i = 0; i < 6; i++) if ((n = dcs_used(s->st[i].srv, DCS_SRV)) != 0) DCS_FN(c, g_dcs_st[i].set_srv, PFN_SetN)(c, 0, n, s->st[i].srv);
    ID3D11DeviceContext_OMSetBlendState(c, s->bs, s->bf, s->mask); g_ctxh[h].omds(c, s->ds, s->sref);
    if (s->rs) ID3D11DeviceContext_RSSetState(c, s->rs);
    if (s->nvp) ID3D11DeviceContext_RSSetViewports(c, s->nvp, s->vp);
    if (s->nsc) ID3D11DeviceContext_RSSetScissorRects(c, s->nsc, s->sc);
    if (s->pred) ID3D11DeviceContext_SetPredication(c, s->pred, s->predv);
    g_rt_native = s->native;
}

static IUnknown *dcs_new_object(ID3D11DeviceContext *c)   /* the state object for "what the game has": made on the first swap */
{
    typedef HRESULT (STDMETHODCALLTYPE *PFN_CreateState)(void *, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, REFIID, D3D_FEATURE_LEVEL *, IUnknown **);
    ID3D11Device *d = NULL; void *d1 = NULL; IUnknown *o = NULL; D3D_FEATURE_LEVEL fl;
    ID3D11DeviceContext_GetDevice(c, &d);
    if (!d) return NULL;
    fl = ID3D11Device_GetFeatureLevel(d);
    if (SUCCEEDED(ID3D11Device_QueryInterface(d, &g_dcs_dev1, &d1)) && d1) {
        if (FAILED(DCS_FN(d1, 47, PFN_CreateState)(d1, 0, &fl, 1, D3D11_SDK_VERSION, &g_dcs_dev1, NULL, &o))) o = NULL;
        dcs_rel(d1);
    }
    ID3D11Device_Release(d);
    return o;
}
static void STDMETHODCALLTYPE my_SwapState(ID3D11DeviceContext *c, IUnknown *st, IUnknown **prev)
{
    DcsState *s; void *kept = NULL; UINT sz = sizeof kept; int i;
    if (prev) *prev = NULL;
    if (!st) return;
    for (i = 0; i < g_dcs_n; i++) if (g_dcs[i].ctx == c) break;
    if (i == g_dcs_n) { if (i == 4) return; g_dcs[i].ctx = c; g_dcs[i].cur = NULL; g_dcs_n++; }
    if (!g_dcs[i].cur && !(g_dcs[i].cur = dcs_new_object(c))) { static int said; if (!said++) LOG(log_s("mac: SwapDeviceContextState: no state object, call ignored")); return; }
    if (!g_dcs_swaps++) LOG(log_s("mac: SwapDeviceContextState called for the first time by "); log_mod((ULONG_PTR)__builtin_return_address(0)));
    if (st == g_dcs[i].cur) { if (prev) { IUnknown_AddRef(st); *prev = st; } return; }
    if ((s = dcs_capture(c)) != NULL) { ID3D11DeviceChild_SetPrivateDataInterface((ID3D11DeviceChild *)g_dcs[i].cur, &g_dcs_guid, (IUnknown *)s); dcs_release(s); }
    if (prev) *prev = g_dcs[i].cur; else IUnknown_Release(g_dcs[i].cur);
    IUnknown_AddRef(st); g_dcs[i].cur = st;
    ID3D11DeviceContext_ClearState(c);
    if (SUCCEEDED(ID3D11DeviceChild_GetPrivateData((ID3D11DeviceChild *)st, &g_dcs_guid, &sz, &kept)) && kept) {
        dcs_apply(c, (DcsState *)kept);
        ID3D11DeviceChild_SetPrivateDataInterface((ID3D11DeviceChild *)st, &g_dcs_guid, NULL);
        dcs_release((DcsState *)kept);
    }
}

/* The stub writes its own name to the log before it ends the process, so the name is a text in DXMT's d3d11.dll; the real function has no such text. */
static int dcs_is_stub(HMODULE m)
{
    static const char name[] = "SwapDeviceContextState"; BYTE *b = (BYTE *)m; IMAGE_NT_HEADERS64 *nt; IMAGE_SECTION_HEADER *sec; int i, k; DWORD o;
    if (!m) return 0;
    nt = (IMAGE_NT_HEADERS64 *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew); sec = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (!(sec[i].Name[0] == '.' && sec[i].Name[1] == 'r' && sec[i].Name[2] == 'd') || sec[i].Misc.VirtualSize < sizeof name) continue;
        for (o = 0; o <= sec[i].Misc.VirtualSize - sizeof name; o++) {
            const BYTE *p = b + sec[i].VirtualAddress + o;
            if (p[0] != 'S' || p[1] != 'w') continue;
            for (k = 2; k < (int)sizeof name && p[k] == (BYTE)name[k]; k++) ;
            if (k == (int)sizeof name) return 1;
        }
    }
    return 0;
}
static void dcs_install(ID3D11DeviceContext *c)
{
    static int stub = -1; void **vt = *(void ***)c; DWORD old, tmp;
    if (stub < 0) stub = GetModuleHandleW(L"winemetal.dll") && dcs_is_stub(mod_of(vt[2]));
    if (!stub || !readable((const BYTE *)&vt[DCS_SLOT], 8) || vt[DCS_SLOT] == (void *)my_SwapState) return;
    if (!VirtualProtect(&vt[DCS_SLOT], sizeof(void *), PAGE_READWRITE, &old)) { LOG(log_s("mac: this DXMT lacks SwapDeviceContextState and it cannot be added: turn the Steam overlay off")); return; }
    vt[DCS_SLOT] = (void *)my_SwapState;
    VirtualProtect(&vt[DCS_SLOT], sizeof(void *), old, &tmp);
    LOG(log_s("mac: this DXMT lacks SwapDeviceContextState (the Steam overlay calls it, the game would close): added"));
}
