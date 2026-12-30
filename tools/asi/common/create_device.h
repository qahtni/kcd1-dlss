/* Part of kcd_dlss.c: the hooks that catch the device while the game makes it. */
static HRESULT WINAPI my_D3D11CreateDevice(IDXGIAdapter *a, D3D_DRIVER_TYPE dt, HMODULE sw, UINT flags, const D3D_FEATURE_LEVEL *fl, UINT nfl,
                                           UINT sdk, ID3D11Device **dev, D3D_FEATURE_LEVEL *outfl, ID3D11DeviceContext **ctx)
{
    HRESULT hr = g_real_create(a, dt, sw, flags, fl, nfl, sdk, dev, outfl, ctx);
    LOG(log_s("D3D11CreateDevice: hr "); log_x((ULONG_PTR)(DWORD)hr); log_s(", driver type "); log_u(dt); log_s(", flags "); log_x(flags);
        log_s(", device "); log_x(dev ? (ULONG_PTR)*dev : 0); log_s(" of "); if (dev && *dev) log_mod(**(ULONG_PTR **)*dev); log_s(ctx ? " with context" : " without context"); log_s(", feature level "); log_x(outfl ? (ULONG_PTR)*outfl : 0));
    if (SUCCEEDED(hr) && dev && *dev && dt != D3D_DRIVER_TYPE_NULL && dt != D3D_DRIVER_TYPE_REFERENCE) {
        WCHAR desc[64]; UINT vendor;
        platform_apply();
        if (!g_ngx.core && !g_ngx.useless) { g_ngx.core = ngx_load_core(); if (g_ngx.core && !ngx_resolve()) { g_ngx.useless = 1;   /* one try; the DLL stays loaded: it can have hooks of its own by now, unloading it could crash the game */ LOGC(log_s("NGX core lacks required D3D11 exports: DLSS unavailable")); g_ngx.core = NULL; } }   /* none: the modes keep the native size (Mac: an upscaler for D3D12 only; Windows: an old nvngx.dll) */
        vendor = device_vendor(*dev, desc, 64);
        g_devices++;
        env_log();
        if (g_mac) mac_env(*dev);
        LOG(log_s("  adapter vendor "); log_x(vendor); log_s(" \""); log_w(desc); log_s("\" (device #"); log_u((DWORD)g_devices); log_s(")"));
        aa_pin_install("device");
        /* 0.7.4: decide now whether any upscaler can run, so the modes keep the native render size otherwise (Steam Deck without
         * the OptiScaler Proton, 2026-11-08: the plugin set 640x400 and the game showed its own blocky stretch) */
        if (vendor == 0x10de && g_ngx.core) {   /* 0.8.1: an NVIDIA device takes the provisional "no upscaler" of another adapter back */
            g_nv_seen = 1;
            if (g_no_upscaler && !g_ngx_dead) { g_no_upscaler = 0; LOG(log_s("dlss: NVIDIA adapter found after one without an upscaler: upscaling possible again")); }
        } else if (!g_no_upscaler && !(g_nv_seen && g_ngx.core) && vendor && vendor != 0x1414 && (!g_ngx.core || (vendor != 0x10de && !core_any_gpu()))) {
            /* 0.8.1 (BUG-3): provisional only. The game makes a device on every adapter while it enumerates them (an integrated
             * GPU next to a GeForce card landed here and switched the upscaling off for good); upscaler_decide() settles it
             * on the device the renderer really draws with, before the startup settings are applied. */
            g_no_upscaler = 1;
            LOG(log_s("dlss: "); log_s(!g_ngx.core ? "no NGX core found" : "this adapter is not NVIDIA and there is no OptiScaler / drop-in core");
                log_s(": no upscaling on it (decided for good once the renderer draws)"));
        }
        dlssmode_register();   /* here, not at a frame: the main thread reads the console's list while the render thread draws */
        /* NGX is initialised lazily on the device the renderer really uses (first upscaled frame, see dlss_frame) */
        if (vendor != 0x1414) {
            ID3D11DeviceContext *ic = NULL;   /* 0.6.5: hook the immediate context now, not at the first stretch: the frame tick in
                                                 OMSetRenderTargets applies the startup settings even when the game boots at native size */

            if (ctx && *ctx) { ic = *ctx; ID3D11DeviceContext_AddRef(ic); } else ID3D11Device_GetImmediateContext(*dev, &ic);
            hook_lock(); g_real_ctx_n = 0; hook_unlock();
            if (ic) { hook_ctx(ic); if (g_mac) dcs_install(ic); ID3D11DeviceContext_Release(ic); }
        }
    }
    return hr;
}

static HRESULT WINAPI my_CreateDXGIFactory1(REFIID id, void **out);   /* fg.h */
static HRESULT (WINAPI *g_real_cdf1)(REFIID, void **);
static FARPROC WINAPI my_GetProcAddress(HMODULE h, LPCSTR name)
{
    FARPROC real = g_real_gpa(h, name);
    if (real && ((ULONG_PTR)name >> 16) != 0 && streq(name, "D3D11CreateDevice")) {
        g_real_create = (PFN_D3D11CreateDevice)(void *)real;
        LOG(log_s("game asked for D3D11CreateDevice ("); log_x((ULONG_PTR)real); log_s("): handing it the hook"));
        return (FARPROC)(void *)my_D3D11CreateDevice;
    }
    if (g_cfg.fg && real && ((ULONG_PTR)name >> 16) != 0 && streq(name, "CreateDXGIFactory1")) {   /* 1.1.0: frame generation needs its own swap chain */
        g_real_cdf1 = (HRESULT (WINAPI *)(REFIID, void **))(void *)real;
        return (FARPROC)(void *)my_CreateDXGIFactory1;
    }
    return real;
}
