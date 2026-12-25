/* KCDHDR.asi interface for a plugin that owns the swap chain itself (frame generation). C, x64, all calls on the thread that uses the immediate context.
 *
 * Who owns the swap chain: at the game's CreateSwapChain KCDHDR asks KCDDLSS.asi for the export
 *     int KCDDLSS_OwnsSwapChain(void)      -> 1: KCDHDR passes the call on and works through this interface; 0 or no such export: KCDHDR makes its own.
 * The host then does, with functions found by GetProcAddress in KCDHDR.asi:
 *     creation      a = KCDHDR_Attach(dev, wnd, bb)    bb = the RGBA8 texture (render target + shader resource) the game gets as its back buffer
 *     resize        KCDHDR_Attach(dev, wnd, NULL) before bb is freed, KCDHDR_Attach(dev, wnd, new_bb) after
 *     each Present  KCDHDR_State(&s): s.hdr = 1 -> back buffers R10G10B10A2, colour space G2084 / P2020; 0 -> G22 / P709. It can change while the game runs.
 *                   KCDHDR_Convert(bb, rtv, KCDHDR_FINAL)       finished picture (scene + HUD + KCDHDR's window) into rtv
 *                   ... Present ...
 *                   KCDHDR_FrameEnd()
 *     HUD-less      KCDHDR_Convert(texture, rtv, 0) at the moment the scene is finished and the HUD not yet drawn: same conversion, no window
 * src of Convert: the game's RGBA8 texture (its 16-bit twin is taken if it has one in this frame) or a 16-bit float texture bound by KCDHDR.
 * rtv: R10G10B10A2_UNORM (or 16-bit float), same size as src. The context state is kept. */
#pragma once
#define KCDHDR_API_VERSION 1
#define KCDHDR_FINAL 1
typedef struct { UINT size, version, hdr; float paper_white, peak; } KcdHdrState;   /* set size = sizeof before the call; nits */
typedef int  (*PFN_KCDHDR_Attach)(ID3D11Device *dev, HWND wnd, ID3D11Texture2D *bb);     /* 1 = KCDHDR takes part, 0 = go on without it */
typedef int  (*PFN_KCDHDR_State)(KcdHdrState *s);                                       /* 1 = filled */
typedef int  (*PFN_KCDHDR_Convert)(ID3D11Texture2D *src, ID3D11RenderTargetView *dst, UINT flags);   /* 1 = dst written, 0 = nothing done */
typedef void (*PFN_KCDHDR_FrameEnd)(void);
