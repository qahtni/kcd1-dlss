/* Part of kcd_dlss.c: one frame of DLSS from the first input to the picture shown. */
/* The KCDHDR plugin draws the picture after the tone map into 16-bit twins of the game's 8-bit textures and puts them in place when the game binds
 * the originals. What the game would get when it binds res: res itself, or its twin. Takes over the reference. */
static ID3D11Resource *bound_as(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *res)
{
    static HMODULE hdr; ID3D11RenderTargetView *v = NULL, *now = NULL; ID3D11Resource *twin = NULL; KcdOmState was;
    if (!hdr && !(hdr = GetModuleHandleW(L"KCDHDR.asi"))) return res;
    if (FAILED(ID3D11Device_CreateRenderTargetView(dev, res, NULL, &v))) return res;
    kcd_om_save(ctx->lpVtbl, ctx, &was);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &v, NULL); ID3D11DeviceContext_OMGetRenderTargets(ctx, 1, &now, NULL);
    kcd_om_restore(ctx->lpVtbl, ctx, &was);
    if (now) { ID3D11RenderTargetView_GetResource(now, &twin); ID3D11RenderTargetView_Release(now); }
    kcd_om_release(&was); ID3D11RenderTargetView_Release(v);
    if (!twin) return res;
    ID3D11Resource_Release(res); return twin;
}
static void dlss_frame(BYTE *self)
{
    int dlaa = g_cfg.mode == MODE_DLAA;
    ID3D11ShaderResourceView *dsrv, *csrv = NULL; ID3D11RenderTargetView *rtv = NULL;
    ID3D11Resource *out_res = NULL, *col_res = NULL, *dep_res = NULL, *shown = NULL; ID3D11Device *dev = NULL; ID3D11DeviceContext *ctx = NULL;
    D3D11_TEXTURE2D_DESC od, cd, dd; CtxState st; NGX_Result r; float dsx, dsy, sx, sy; int hdr = 0;
    UINT rw = *(UINT *)(self + R_RENDER_W), rh = *(UINT *)(self + R_RENDER_H), nw = *(UINT *)(self + R_NATIVE_W), nh = *(UINT *)(self + R_NATIVE_H);
    dsrv = depth_view();
    if (!dsrv) { dl_fail("hardware depth view not found"); return; }
    ID3D11ShaderResourceView_GetDevice(dsrv, &dev);
    if (!dev) { REL(dsrv); dl_fail("no device from the depth view"); return; }
    ID3D11Device_GetImmediateContext(dev, &ctx);
    g_up_in = 1; hook_ctx(ctx);
    g_sc_bias = mip_bias_now();
    if (g_sc_bias != g_css_last_bias) { g_css_last_bias = g_sc_bias; LOG(log_s("mip bias now "); log_i((int)(g_sc_bias * 1000)); log_s(" milli = log2(render/native) + offset "); log_i((int)(g_cfg.mipoff * 1000)); log_s(" milli; sampler cache "); log_i(g_sc_n); log_s(" entries, "); log_u(g_sc_subst); log_s(" biased binds so far")); }
    ID3D11DeviceContext_OMGetRenderTargets(ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_PSGetShaderResources(ctx, 0, 1, &csrv);
#if DBG
    bind_check(ctx); fx_sample();
#endif
    if (rtv) ID3D11RenderTargetView_GetResource(rtv, &out_res);
    if (dlaa) {
        ID3D11Resource *bb = back_buffer(self); static int said;
        if (bb) bb = bound_as(dev, ctx, bb);
        if (bb && bb != out_res && said < 3) { said++; LOG(log_s("dlaa: the bound target is not the back buffer, using the back buffer")); }
        if (bb) { REL(out_res); out_res = bb; }
        REL(csrv);
        if (out_res && dlaa_input(dev, ctx, out_res)) { csrv = g_dl.colsrv; ID3D11ShaderResourceView_AddRef(csrv); }
    }
    if (csrv) ID3D11ShaderResourceView_GetResource(csrv, &col_res);
    ID3D11ShaderResourceView_GetResource(dsrv, &dep_res);
    if (!tex_desc(out_res, &od)) dl_fail("no render target bound after the stretch");
    else if (!tex_desc(col_res, &cd)) dl_fail("no colour texture at pixel-shader slot 0 after the stretch");
    else if (!tex_desc(dep_res, &dd)) dl_fail("depth view has no 2D texture");
    else {
        if (g_dl.frames < 2) LOG(log_s("dlss: frame "); log_u(g_dl.frames); log_s(": colour "); log_u(cd.Width); log_s("x"); log_u(cd.Height); log_s(" fmt "); log_u(cd.Format);
                                 log_s(", depth "); log_u(dd.Width); log_s("x"); log_u(dd.Height); log_s(" fmt "); log_u(dd.Format);
                                 log_s(", target "); log_u(od.Width); log_s("x"); log_u(od.Height); log_s(" fmt "); log_u(od.Format);
                                 log_s(", renderer "); log_u(rw); log_s("x"); log_u(rh); log_s(" -> "); log_u(nw); log_s("x"); log_u(nh);
                                 log_s(", AA mode "); log_i(WH(A_AA_MODE) ? *(int *)WH(A_AA_MODE) : -1));
        {   /* diagnostic (blue flash on save load, user 2026-11-08): does the stretch input change identity? */
            static ID3D11Resource *last_col, *last_out; static unsigned int changes;
            if ((col_res != last_col || out_res != last_out) && g_dl.frames > 0 && changes < 12) {
                changes++;
                LOG(log_s("dlss: frame "); log_u(g_dl.frames); log_s(": input changed: colour "); log_x((ULONG_PTR)col_res); log_s(" fmt "); log_u(cd.Format); log_s(" "); log_u(cd.Width); log_s("x"); log_u(cd.Height);
                    log_s(" bind "); log_x(cd.BindFlags); log_s(", target "); log_x((ULONG_PTR)out_res); log_s(" fmt "); log_u(od.Format); log_s(", depth "); log_x((ULONG_PTR)dep_res); log_s(", reset "); log_i(g_dl.reset));
            }
            last_col = col_res; last_out = out_res;
        }
        if (dlaa && od.Width == nw && od.Height == nh && nw == g_mode_nw && nh == g_mode_nh) { g_true_nw = nw; g_true_nh = nh; }
        if (od.Width == nw && od.Height == nh && cd.Width == rw && cd.Height == rh && (od.Width != cd.Width || od.Height != cd.Height)) {
            g_true_nw = od.Width; g_true_nh = od.Height;   /* 0.7.1: the real output size (see g_true_nw) */
            if (g_startup_done && g_cfg.mode >= 0 && g_mode_rw && (g_mode_nw != g_true_nw || g_mode_nh != g_true_nh)) {
                static DWORD last_fix; DWORD now = GetTickCount();
                if (now - last_fix > 1000) {
                    last_fix = now;
                    LOG(log_s("dlss: output is "); log_u(g_true_nw); log_s("x"); log_u(g_true_nh); log_s(" but the mode was computed for "); log_u(g_mode_nw); log_s("x"); log_u(g_mode_nh); log_s(": re-applying"));
                    if (g_bf_on) g_reapply = 1; else mode_apply(g_cfg.mode, "resize");
                }
            }
        }
        if (od.Width != nw || od.Height != nh) dl_fail("render target is not the native size");
        else if (cd.Width != rw || cd.Height != rh) dl_fail("colour texture is not the render size");
        else if (dd.Width != rw || dd.Height != rh) dl_fail("depth texture is not the render size");
        else if (od.SampleDesc.Count != 1 || cd.SampleDesc.Count != 1) dl_fail("multisampled target");
        else if (ensure_feature(dev, ctx, rw, rh, nw, nh, od.Format)) {
            NGX_Parameter *p = g_dl.params;
            p_set_res(p, "Color", col_res); p_set_res(p, "Output", (ID3D11Resource *)g_dl.out);
            hold_age(0); hold_input(col_res); hold_input(dep_res);
            p_set_res(p, "Depth", dep_res); p_set_res(p, "MotionVectors", (ID3D11Resource *)g_dl.mv);
            p_set_f(p, "Jitter.Offset.X", g_jt_sx * g_dl.jx); p_set_f(p, "Jitter.Offset.Y", g_jt_sy * g_dl.jy);
            p_set_f(p, "MV.Scale.X", 1.0f); p_set_f(p, "MV.Scale.Y", 1.0f);
            p_set_f(p, "Sharpness", 0.0f);   /* DLSS ignores it; FSR / XeSS behind OptiScaler and MetalFX would sharpen on top of sharpen() */
            p_set_u(p, "DLSS.Render.Subrect.Dimensions.Width", rw); p_set_u(p, "DLSS.Render.Subrect.Dimensions.Height", rh);
            p_set_f(p, "DLSS.Exposure.Scale", 1.0f); p_set_f(p, "DLSS.Pre.Exposure", 1.0f);
            ctx_save(ctx, &st);
            hdr = uav_format(cd.Format) == DXGI_FORMAT_R16G16B16A16_FLOAT;
            if (hdr) { ID3D11Resource *f = hdr_fold(dev, ctx, csrv, rw, rh); if (f) { p_set_res(p, "Color", f); hold_input(f); } else hdr = 0; }
            g_dl.hdr = hdr;
            { double vpc[16], vpp[16]; float M[16]; UINT vw = 0, vh = 0; ID3D11ShaderResourceView *vsrv = g_cfg.objectmv ? velocity_view(&vw, &vh) : NULL;
              if (vsrv && (vw != rw || vh != rh) && g_dl.frames < 2) LOG(log_s("velocity: buffer "); log_u(vw); log_s("x"); log_u(vh); log_s(" differs from the render size: sampled by uv"));
              if (g_dl.frames < 2) LOG(log_s("dlss: object motion vectors "); log_s(vsrv ? "on" : "off (no velocity view)"));
              if (g_vstat_want > 0) vstat_frame(dev, ctx, vsrv, rw, rh);
              mv_device(dev);
              if (get_view_proj(self, vpc, vpp)) {
                  static double vpp2[16], vpl[16];   /* vstat candidates: which matrix pair does the game's object velocity carry? */
                  if (g_vstat_want > 0 && g_vcand == 1) build_reprojection(M, vpc, vpp2);
                  else if (g_vstat_want > 0 && g_vcand == 2) build_reprojection(M, vpp, vpp2);
                  else build_reprojection(M, vpc, vpp);
                  if (!same((BYTE *)vpl, (BYTE *)vpp, sizeof vpl)) { memcpy(vpp2, vpl, sizeof vpp2); memcpy(vpl, vpp, sizeof vpl); }
                  mv_pass(dev, ctx, dsrv, vsrv, vw, vh, M, rw, rh); if (g_vstat_want > 0) vdiff_frame(dev, ctx); }
              else mv_clear(dev, ctx);
#if DBG
              if (g_vstat_want > 0) g_vstat_want--;
#endif
              REL(vsrv); }
            p_set_i(p, "Reset", g_dl.reset);   /* after the camera check above: a cut must reach DLSS in its own frame, not in the next one */
            dev_check(dev, "after our motion-vector pass");
            oq_enter(); r = g_ngx.EvaluateFeature(ctx, g_dl.feature, p, NULL); oq_leave();
            dev_check(dev, "after EvaluateFeature");
            if (r == NGX_OK) probe_frame(dev, ctx, csrv, col_res, &cd);
            if (r == NGX_OK && g_dump_req) dump_frame(dev, ctx, col_res, &cd);
            if (DBG && r == NGX_OK) jt_frame(dev, ctx, self, col_res, &cd);
            if (r == NGX_OK) { g_dl_good = 1; shown = late_pass(dev, ctx, mb_pass(dev, ctx, sharpen(dev, ctx, hdr), hdr), dlaa ? out_res : col_res); fg_frame(dev, ctx, shown, dsrv, rw, rh, nw, nh); }
            ctx_restore(ctx, &st);
            if (r == NGX_OK) {
                ID3D11DeviceContext_CopyResource(ctx, out_res, shown);
                ov_arm(ctx, out_res);
                g_dl.efail = 0;
                if (g_dl.hold > 0) g_dl.hold--; else g_dl.reset = 0;   /* one frame is enough after a cut; hold: a few more after a debug switch */
                if (g_dl.frames == 1000 || g_dl.frames == 20000) LOG(log_s("dlss: "); log_u(g_dl.frames); log_s(" frames upscaled so far, "); log_u((DWORD)g_dl.errs); log_s(" errors"));
                if (g_dl.frames < 2) LOG(log_s("dlss: frame "); log_u(g_dl.frames); log_s(" evaluated and copied to the target; samplers with mip bias "); log_i(g_sc_n); log_s(", jitter "); log_i((int)(g_dl.jx * 1000)); log_s("/"); log_i((int)(g_dl.jy * 1000)); log_s(" mpx"));
            } else {
                dl_fail("EvaluateFeature failed (result logged next)");
                if (g_dl.errs <= 6) LOG(log_s("dlss: result "); log_x(r));
                if (++g_dl.efail >= 30) {   /* half a second without a picture from DLSS: make the feature again once, then give up */
                    g_dl.efail = 0;
                    if (!g_dl.rebuilt) { g_dl.rebuilt = 1; dl_drop_feature(); LOG(log_s("dlss: 30 errors in a row: creating DLSS again")); }
                    else { dl_drop_feature(); dl_stop("DLSS returns an error for every frame"); }
                }
            }
            g_dl.frames++;
#if DBG
            if (g_dl.frames == 2) cvars_dump_once();
#endif
            if (!g_bf_on && g_dl.frames >= 3) cvars_exec_once();
            if (!g_bf_on && (g_dl.frames % 30) == 0) cmdfile_poll();
            /* jitter for the NEXT frame: pixels -> the renderer's NDC float2 */
            g_dl.phase = (g_dl.phase + 1) % g_dl.phases;
            sx = halton((unsigned)g_dl.phase + 1, 2) - 0.5f; sy = halton((unsigned)g_dl.phase + 1, 3) - 0.5f;
#if DBG
            if (g_jt.fixed) { sx = g_jt.fx; sy = g_jt.fy; }
#endif
            dsx = *(float *)(self + R_DOWNSCALE_X); dsy = *(float *)(self + R_DOWNSCALE_Y);
            if (!(dsx > 0.01f && dsx < 100.0f)) dsx = 1.0f;
            if (!(dsy > 0.01f && dsy < 100.0f)) dsy = 1.0f;
            *(float *)(self + R_JITTER_X) = 2.0f * sx / (float)rw / dsx;
            *(float *)(self + R_JITTER_Y) = 2.0f * sy / (float)rh / dsy;
            g_dl.pjx = g_dl.jx; g_dl.pjy = g_dl.jy;
            g_dl.jx = sx; g_dl.jy = sy;
        }
    }
    hook_ctx(ctx); g_up_in = 0;   /* KCDHDR's passes swap the context's state object, and the runtime then writes its own functions back: what follows (UI, inventory) needs ours */
    REL(out_res); REL(col_res); REL(dep_res); REL(rtv); REL(csrv); REL(dsrv); REL(ctx); REL(dev);
}
