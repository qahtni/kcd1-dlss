/* fgsl.cpp - DLSS Frame Generation through NVIDIA Streamline. See fgsl.h (interface) and fg.h (the swap chain that uses it).
 *
 * Streamline is used with manual hooking: only the DXGI factory, the D3D12 device (for the command queue) and the swap chain are its
 * proxies, nothing in the game's D3D11 is touched. It makes the extra frames inside Present and paces them itself. Reflex has to be on
 * while it runs, so the frame markers and the Reflex sleep are here too.
 * Headers: Streamline 2.14.16, MIT, tools/asi/sl. The DLLs (sl.*.dll, nvngx_dlssg.dll) are NVIDIA's signed ones and are optional:
 * without them, or on any other card, fg.h uses AMD's frame generation. Built without the C++ runtime. */
#include <windows.h>
#include <sl.h>
#include <sl_consts.h>
#include <sl_reflex.h>
#include <sl_pcl.h>
#include <sl_dlss_g.h>
#include "fgsl.h"

static struct {
    HMODULE dll; FgslLog log; int inited, device, reflex_on; unsigned err;
    PFun_slInit *Init; PFun_slShutdown *Shutdown; PFun_slIsFeatureSupported *IsFeatureSupported; PFun_slSetD3DDevice *SetD3DDevice; PFun_slUpgradeInterface *UpgradeInterface;
    PFun_slGetFeatureFunction *GetFeatureFunction; PFun_slGetNewFrameToken *GetNewFrameToken; PFun_slSetConstants *SetConstants; PFun_slSetTagForFrame *SetTagForFrame;
    PFun_slDLSSGGetState *GetState; PFun_slDLSSGSetOptions *SetOptions; PFun_slReflexSetOptions *ReflexSetOptions; PFun_slReflexSleep *ReflexSleep; PFun_slPCLSetMarker *SetMarker;
    sl::FrameToken *tok; uint32_t frame;
    int on, extra, keep, only, tagged; unsigned w, h, rw, rh;    /* what Streamline was told last */
    unsigned status, max; int vsync;
} S;

static int ok(sl::Result r) { if (r == sl::Result::eOk) return 1; S.err = (unsigned)r; return 0; }
static void sl_log(sl::LogType t, const char *m) { if (S.log && m) S.log((int)t, m); }

extern "C" const char *fgsl_init(const wchar_t *dir, const void *luid, FgslLog log)
{
    static wchar_t path[MAX_PATH + 32]; static const wchar_t *paths[1]; int n = 0; const wchar_t *t = L"\\sl.interposer.dll";
    S.log = log;
    if (!S.dll) {
        while (dir[n] && n < MAX_PATH) { path[n] = dir[n]; n++; }
        while (*t) path[n++] = *t++;
        path[n] = 0;
        S.dll = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!S.dll) { S.err = GetLastError(); return "sl.interposer.dll cannot be loaded"; }
#define GET(n) S.n = (PFun_sl##n *)(void *)GetProcAddress(S.dll, "sl" #n); if (!S.n) return "sl.interposer.dll lacks sl" #n
        GET(Init); GET(Shutdown); GET(IsFeatureSupported); GET(SetD3DDevice); GET(UpgradeInterface); GET(GetFeatureFunction); GET(GetNewFrameToken); GET(SetConstants); GET(SetTagForFrame);
    }
    if (!S.inited) {
        static const sl::Feature feat[3] = { sl::kFeatureDLSS_G, sl::kFeatureReflex, sl::kFeaturePCL };
        sl::Preferences p; paths[0] = dir;
        p.logLevel = sl::LogLevel::eDefault; p.pathsToPlugins = paths; p.numPathsToPlugins = 1; p.logMessageCallback = sl_log;
        p.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eDisableDebugText | sl::PreferenceFlags::eUseManualHooking | sl::PreferenceFlags::eUseDXGIFactoryProxy | sl::PreferenceFlags::eUseFrameBasedResourceTagging;   /* no downloads (OTA) */
        p.featuresToLoad = feat; p.numFeaturesToLoad = 3; p.engine = sl::EngineType::eCustom; p.engineVersion = "1.9.8"; p.projectId = "b1f0a3c2-6d0e-4c5b-9a57-3f1d7c2e8b46"; p.renderAPI = sl::RenderAPI::eD3D12;
        if (!ok(S.Init(p, sl::kSDKVersion))) return "slInit failed";
        S.inited = 1;
    }
    sl::AdapterInfo ad; ad.deviceLUID = (uint8_t *)luid; ad.deviceLUIDSizeInBytes = sizeof(LUID);
    sl::Result r = S.IsFeatureSupported(sl::kFeatureDLSS_G, ad);
    if (ok(r)) return NULL;
    if (r == sl::Result::eErrorOSDisabledHWS) return "Hardware-accelerated GPU scheduling is off (Windows Settings, System, Display, Graphics)";
    if (r == sl::Result::eErrorOSOutOfDate) return "this Windows version is too old (Windows 10 2004 or newer)";
    if (r == sl::Result::eErrorDriverOutOfDate) return "the NVIDIA driver is too old";
    if (r == sl::Result::eErrorAdapterNotSupported || r == sl::Result::eErrorNoSupportedAdapterFound) return "this graphics card has no DLSS frame generation (it needs a GeForce RTX 40 or newer)";
    return "DLSS frame generation is not available";
}

static void next_frame(void)   /* a new frame starts: its token, the Reflex sleep, the markers */
{
    S.frame++; S.tok = NULL;
    if (!ok(S.GetNewFrameToken(S.tok, &S.frame)) || !S.tok) { S.tok = NULL; return; }
    ok(S.ReflexSleep(*S.tok));
    S.SetMarker(sl::PCLMarker::eSimulationStart, *S.tok); S.SetMarker(sl::PCLMarker::eSimulationEnd, *S.tok); S.SetMarker(sl::PCLMarker::eRenderSubmitStart, *S.tok);
}

extern "C" const char *fgsl_device(void *d3d12_device)
{
    void *f = NULL; sl::ReflexOptions ro;
    if (!ok(S.SetD3DDevice(d3d12_device))) return "slSetD3DDevice failed";
#define FEAT(id, n, m) f = NULL; if (!ok(S.GetFeatureFunction(id, #n, f)) || !f) return "Streamline lacks " #n; S.m = (PFun_##n *)f
    FEAT(sl::kFeatureDLSS_G, slDLSSGGetState, GetState); FEAT(sl::kFeatureDLSS_G, slDLSSGSetOptions, SetOptions);
    FEAT(sl::kFeatureReflex, slReflexSetOptions, ReflexSetOptions); FEAT(sl::kFeatureReflex, slReflexSleep, ReflexSleep); FEAT(sl::kFeaturePCL, slPCLSetMarker, SetMarker);
    ro.mode = sl::ReflexMode::eLowLatency;
    if (!ok(S.ReflexSetOptions(ro))) return "Reflex cannot be turned on";
    S.reflex_on = 1;
    S.device = 1; S.on = 0; S.tagged = 0; S.w = 0; S.max = 0;
    next_frame();
    return NULL;
}
extern "C" int fgsl_upgrade(void **iface) { return ok(S.UpgradeInterface(iface)); }

static void options(int on, int extra, int keep, int only, unsigned w, unsigned h, unsigned rw, unsigned rh)
{
    if (S.on == on && S.keep == keep && (!on || (S.extra == extra && S.only == only && S.w == w && S.h == h && S.rw == rw && S.rh == rh))) return;
    sl::DLSSGOptions o;
    o.mode = on ? sl::DLSSGMode::eOn : sl::DLSSGMode::eOff; o.numFramesToGenerate = (uint32_t)(extra > 0 ? extra : 1);
    if (keep) o.flags |= sl::DLSSGFlags::eRetainResourcesWhenOff;
    if (only) o.flags |= sl::DLSSGFlags::eShowOnlyInterpolatedFrame;
    o.colorWidth = w; o.colorHeight = h; o.mvecDepthWidth = rw; o.mvecDepthHeight = rh;
    if (ok(S.SetOptions(sl::ViewportHandle(0u), o))) { S.on = on; S.extra = extra; S.keep = keep; S.only = only; S.w = w; S.h = h; S.rw = rw; S.rh = rh; }
}
static void untag(void)
{
    if (!S.tagged || !S.tok) return;
    sl::ResourceTag t[3] = { { nullptr, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent }, { nullptr, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent }, { nullptr, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent } };
    ok(S.SetTagForFrame(*S.tok, sl::ViewportHandle(0u), t, 3, NULL)); S.tagged = 0;
}
static void m4(sl::float4x4 &d, const float *s) { int i; for (i = 0; i < 4; i++) d.setRow((uint32_t)i, sl::float4(s[i * 4], s[i * 4 + 1], s[i * 4 + 2], s[i * 4 + 3])); }

extern "C" void fgsl_before_present(const FgslIn *in, int extra, int keep, int only, unsigned w, unsigned h)
{
    static const float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    if (!S.device) return;
    if (S.reflex_on != keep) {   /* off in the menu: Reflex off as well, on again before the frame generation is (its sleep and markers go on: NVIDIA asks for that) */
        sl::ReflexOptions ro; ro.mode = keep ? sl::ReflexMode::eLowLatency : sl::ReflexMode::eOff;
        S.ReflexSetOptions(ro); S.reflex_on = keep;
    }
    if (!S.tok) next_frame();
    if (!S.tok) { options(0, S.extra, keep, 0, w, h, S.rw, S.rh); return; }
    S.SetMarker(sl::PCLMarker::eRenderSubmitEnd, *S.tok);
    if (in && extra > 0) {
        sl::Constants c;
        m4(c.cameraViewToClip, in->proj); m4(c.clipToCameraView, in->inv_proj); m4(c.clipToLensClip, id); m4(c.clipToPrevClip, in->to_prev); m4(c.prevClipToClip, in->from_prev);
        c.jitterOffset = sl::float2(in->jx, in->jy); c.mvecScale = sl::float2(1.0f / (float)in->rw, 1.0f / (float)in->rh); c.cameraPinholeOffset = sl::float2(0, 0);
        c.cameraPos = sl::float3(in->pos[0], in->pos[1], in->pos[2]); c.cameraUp = sl::float3(in->up[0], in->up[1], in->up[2]); c.cameraRight = sl::float3(in->right[0], in->right[1], in->right[2]); c.cameraFwd = sl::float3(in->fwd[0], in->fwd[1], in->fwd[2]);
        c.cameraNear = in->nearz; c.cameraFar = in->farz; c.cameraFOV = in->fov; c.cameraAspectRatio = in->aspect;
        c.depthInverted = sl::Boolean::eTrue; c.cameraMotionIncluded = sl::Boolean::eTrue; c.motionVectors3D = sl::Boolean::eFalse; c.reset = in->reset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
        sl::Resource rd(sl::ResourceType::eTex2d, in->depth, 0u), rm(sl::ResourceType::eTex2d, in->mv, 0u), rh(sl::ResourceType::eTex2d, in->hud, 0u);   /* state 0 = D3D12_RESOURCE_STATE_COMMON */
        rd.flags = rm.flags = rh.flags = 0;
        sl::ResourceTag t[3] = { { &rd, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent }, { &rm, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent }, { &rh, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent } };
        if (ok(S.SetConstants(c, *S.tok, sl::ViewportHandle(0u))) && ok(S.SetTagForFrame(*S.tok, sl::ViewportHandle(0u), t, 3, NULL))) {
            S.tagged = 1;
            if (S.max && extra > (int)S.max) extra = (int)S.max;
            options(1, extra, keep, only, w, h, in->rw, in->rh);
        } else options(0, extra, keep, 0, w, h, S.rw, S.rh);
    } else { untag(); options(0, S.extra, keep, 0, w, h, S.rw, S.rh); }
    S.SetMarker(sl::PCLMarker::ePresentStart, *S.tok);
}
extern "C" int fgsl_after_present(void)
{
    int n = 1; sl::DLSSGState st;
    if (!S.device) return 1;
    if (S.tok) S.SetMarker(sl::PCLMarker::ePresentEnd, *S.tok);
    if (ok(S.GetState(sl::ViewportHandle(0u), st, NULL))) { S.status = S.on ? (unsigned)st.status : 0; if (st.numFramesToGenerateMax) S.max = st.numFramesToGenerateMax; S.vsync = st.bIsVsyncSupportAvailable == sl::Boolean::eTrue; n = (int)st.numFramesActuallyPresented; }
    next_frame();
    return n;
}
extern "C" void fgsl_off(void) { if (S.device) { untag(); options(0, S.extra, 0, 0, S.w, S.h, S.rw, S.rh); } }
extern "C" int fgsl_max(void) { return (int)S.max; }
extern "C" int fgsl_vsync(void) { return S.vsync; }
extern "C" unsigned fgsl_status(void) { return S.status; }
extern "C" unsigned fgsl_last_error(void) { return S.err; }
extern "C" void fgsl_shutdown(void)   /* the DLL stays loaded; fgsl_init can start it again */
{
    if (S.inited) ok(S.Shutdown());
    S.inited = S.device = S.on = S.tagged = 0; S.tok = NULL; S.max = 0; S.status = 0;
}
