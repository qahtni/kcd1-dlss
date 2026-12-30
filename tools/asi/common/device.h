/* Part of kcd_dlss.c: what is needed to catch the game's D3D11 device, and which card it runs on. */
/* ---- D3D11CreateDevice interception via WHGame.dll's GetProcAddress import ---- */
typedef HRESULT (WINAPI *PFN_D3D11CreateDevice)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT,
                                                ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
static PFN_D3D11CreateDevice g_real_create;
static FARPROC (WINAPI *g_real_gpa)(HMODULE, LPCSTR);
static BYTE *g_hooked_base;

static int g_devices;
static const GUID IID_IDXGIDevice_local = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };
static const GUID IID_Tex2D_local = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };
static const GUID IID_SRV_local = { 0xb0e06fe0, 0x8192, 0x4e1a, { 0xb1, 0xca, 0x36, 0xd7, 0x41, 0x47, 0x10, 0xb2 } };

/* adapter vendor of a device: 0x10de NVIDIA, 0x1002 AMD, 0x8086 Intel, 0x1414 Microsoft (Basic Render Driver) */
static UINT device_vendor(ID3D11Device *dev, WCHAR *desc, UINT desc_cap)
{
    IDXGIDevice *dxd = NULL; IDXGIAdapter *ad = NULL; DXGI_ADAPTER_DESC d; UINT vendor = 0;
    desc[0] = 0;
    if (FAILED(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice_local, (void **)&dxd)) || !dxd) return 0;
    if (SUCCEEDED(IDXGIDevice_GetAdapter(dxd, &ad)) && ad) {
        if (SUCCEEDED(IDXGIAdapter_GetDesc(ad, &d))) {
            UINT i; vendor = d.VendorId;
            for (i = 0; i < desc_cap - 1 && d.Description[i]; i++) desc[i] = d.Description[i];
            desc[i] = 0;
        }
        IDXGIAdapter_Release(ad);
    }
    IDXGIDevice_Release(dxd);
    return vendor;
}

static volatile LONG g_real_ctx_n; static void hook_lock(void); static void hook_unlock(void); static void hook_ctx(ID3D11DeviceContext *ctx); static void dcs_install(ID3D11DeviceContext *c); static void aa_pin_install(const char *src); static void dlssmode_register(void);
