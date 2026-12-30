/* KCD DLSS - ASI plugin for Kingdom Come: Deliverance (KCD1). Prototype, milestone 1 (M0):
 *   load, catch the game's D3D11 device, initialise NVIDIA NGX on it, log the DLSS capability check,
 *   compute the optimal render sizes, create and release one DLSS feature. Nothing else is changed.
 *
 * Rules (same as the grass fix): no game file is changed; no C runtime, only kernel32/advapi32;
 * everything unexpected = log it and do nothing; one log file next to the plugin.
 *
 * NGX access: the NGX core (nvngx.dll / _nvngx.dll, or OptiScaler's drop-in) is loaded at run time
 * and its plain C exports are used. Parameters are set through the NVSDK_NGX_Parameter C++ object,
 * whose vtable has MSVC's layout: adjacent overloads in REVERSE declaration order (verified in
 * Crysis 3 Remastered's statically linked NGX code, see WORKING_NOTES.md "Build route").
 */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include "water/water.h"
#include "addr_sig.h"   /* run-time address table (gen_addr.py, ADDR_CONTRACT.md) */

#ifdef KCDDLSS_DEBUG
#define DBG 1
#define BUILD_TAG " [debug build]"
#else
#define DBG 0   /* release build: diagnostics (probe, NGX chatter, post-effect tracing) compiled out, console gets the bare minimum */
#define BUILD_TAG ""
#endif
#define PLUGIN_VERSION "2.0.6"
#define PLUGIN_TITLE "KCD DLSS " PLUGIN_VERSION BUILD_TAG
#define NGX_VERSION_API 0x15u
#define NGX_ENGINE_TYPE_CUSTOM 0
#define NGX_FEATURE_SUPERSAMPLING 1
#define NGX_PROJECT_ID "7d3c0e9a-6b4f-4c1e-9f2a-3c5d7e9f1b2d"   /* stable UUID (hex only, NGX validates it) */

#include "common/runtime.h"            /* text helpers, the log file, small parsers of values */
#include "feature/settings.h"          /* the settings of this mod: KCDDLSS.ini, Steam Deck defaults, what is different on a Mac */
#include "feature/ngx.h"               /* NVIDIA's NGX library: loading it, its parameter object, the DLSS capability check */
#include "common/memory.h"             /* is this memory readable, may this page be changed, memory near the game */
#define GRASS_OTHER "the 30 FPS Grass & Water Fix"
#define GRASS_LOG_BAD LOGC
#include "grass.h"                     /* 30 FPS grass fix, one source with the Grass & Water Fix */
#include "feature/ripples.h"           /* smooth water ripples: start of the module in water/ */
#include "common/device.h"             /* what is needed to catch the game's D3D11 device, and which card it runs on */
#include "common/environment.h"        /* one block in the log: Windows or Wine, game files, graphics cards, loaded modules */
#include "common/create_device.h"      /* the hooks that catch the device while the game makes it */
#include "feature/renderer.h"          /* where DLSS goes into the frame of the game, and the game objects it needs */
#include "common/address.h"            /* addresses in WHGame.dll, found once by pattern; lines for the game console */
#include "feature/dlss_state.h"        /* offsets in the renderer object and the state of the upscaler */
#include "common/context.h"            /* save and restore the whole D3D11 context state */
#include "feature/dlss.h"              /* the DLSS feature: making it, dropping it, textures, presets, failures */
#include "feature/motion_vectors.h"    /* motion vectors for DLSS from the camera and the moving objects */
#include "feature/diagnostics.h"       /* debug build: probes, picture dumps, velocity statistics */
#include "feature/sharpening.h"        /* sharpening after the upscaler, folding of HDR colours */
#include "feature/camera.h"            /* camera matrices of this frame and the one before, camera cuts */
#include "feature/post_effects.h"      /* the game's post effects: list, switch off, wrap */
#include "feature/depth_mask.h"        /* depth at the output size (inventory outline), input picture for DLAA */
#include "fg.h"   /* 1.1.0: frame generation */
#include "feature/upscale.h"           /* one frame of DLSS from the first input to the picture shown */
#include "common/console.h"            /* console variables and commands of the game */
#include "feature/modes.h"             /* Performance, Balanced, Quality ...: render size and mode switches */
#include "feature/menu_settings.h"     /* the choices of the menu as console variables, saving them in KCDDLSS.ini */
#include "feature/prerequisites.h"     /* game settings DLSS depends on, and the pin on the anti-aliasing */
#include "feature/gi.h"                /* size of the global illumination (GIFullRes) */
#include "feature/frame_tick.h"        /* work done once a frame: watchdogs, command file, start settings */
#include "feature/samplers.h"          /* texture sharpness: biased twins of the game's samplers */
#include "feature/depth_of_field.h"    /* depth of field without fireflies and sparkle */
#include "feature/motion_blur.h"       /* motion blur after the upscaler */
#include "latefx.h"
#include "common/context_hook.h"       /* the hooks in the function table of the D3D11 context */
#include "mac_dcs.h"   /* a function DXMT before 0.81 lacks and the Steam overlay needs */

#include "feature/upscale_off.h"       /* a frame without DLSS */
#include "feature/status_line.h"       /* the two lines in the corner of the picture */
#include "feature/frame_hooks.h"       /* the hooks in the game's renderer: start of a frame, stretch to the screen */
#include "feature/talk_sharpening.h"   /* no forced sharpening in conversations */
#include "feature/menu_page.h"         /* the DLSS rows on the Advanced Graphics page */
#include "feature/saved_resolution.h"  /* the game's saved resolution stays the player's */
#include "nvapi_fix.h"
#include "feature/start.h"             /* WHGame.dll is there: install everything */
#include "common/loader.h"             /* wait for WHGame.dll, crash line, only one copy of the plugin */
BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        HMODULE wh; int note;
        DisableThreadLibraryCalls(self);
        plugin_pin((void *)on_dll);
        InitializeCriticalSection(&g_log_cs);
        log_init(self);
        if (!plugin_first(L"KCDDLSS")) { g_log_open = 1; LOG(log_s("another copy of KCDDLSS.asi is already loaded: this one ("); log_w(g_dir); log_s(") does nothing. Delete one of the two")); return TRUE; }   /* g_log_open: add to the log, do not start a new one */
        AddVectoredExceptionHandler(1, crash_handler);
        LOGC(log_s(PLUGIN_TITLE));
        platform_detect();
        cfg_load();
        platform_apply();
        water_install();
        note = dll_notify(on_dll);
        wh = GetModuleHandleW(L"WHGame.dll");
        if (wh) hook_whgame((BYTE *)wh);
        else if (note) LOG(log_s("WHGame.dll not loaded yet: waiting for it"));
        else LOGC(log_s("WHGame.dll not loaded and no load notification available: nothing changed"));
    }
    return TRUE;
}
