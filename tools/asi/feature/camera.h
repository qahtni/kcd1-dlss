/* Part of kcd_dlss.c: camera matrices of this frame and the one before, camera cuts. */
/* ---- 4x4 row-major float matrices (CryEngine Matrix44 convention: row vector * matrix) ---- */
static void m4_mul(float *r, const float *a, const float *b)
{
    int i, j, k;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) { float s = 0; for (k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j]; r[i * 4 + j] = s; }
}
static int m4d_inverse(double *out, const double *m)   /* general inverse via cofactors */
{
    double inv[16], det; int i;
    inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];
    det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
    if (det > -1e-30 && det < 1e-30) return 0;
    det = 1.0 / det;
    for (i = 0; i < 16; i++) out[i] = inv[i] * det;
    return 1;
}

static int m4_inverse(float *out, const float *m)
{
    double a[16], b[16]; int i;
    for (i = 0; i < 16; i++) a[i] = m[i];
    if (!m4d_inverse(b, a)) return 0;
    for (i = 0; i < 16; i++) out[i] = (float)b[i];
    return 1;
}
static void m4d_mul(double *r, const double *a, const double *b)
{
    int i, j, k;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) { double s = 0; for (k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j]; r[i * 4 + j] = s; }
}
static void m4d_from(double *r, const float *a, const float *b)   /* r = a * b */
{
    double x[16], y[16]; int i;
    for (i = 0; i < 16; i++) { x[i] = a[i]; y[i] = b[i]; }
    m4d_mul(r, x, y);
}

/* Reprojection for the shader: row vector (uv.x, uv.y, depth, 1) * M -> previous clip position (divide by w = prev uv).
 * M = uvToNdc * inverse(viewProjCur) * viewProjPrev * ndcToUv, all row-major, both matrices WITHOUT jitter. */
static void build_reprojection(float *M, const double *viewProjCur, const double *viewProjPrev)
{
    /* All in double. The camera is kilometres from the origin: in float (until 2.0.1) inverse(cur) * prev was not 1 for a camera at rest, but moved near
     * surfaces by 0.1 to 2 pixels in every frame, so the upscaler averaged their detail away (BUG-18: the table of the dice game, seen from half a metre). */
    static const double uvToNdc[16] = { 2,0,0,0,  0,-2,0,0,  0,0,1,0,  -1,1,0,1 };
    static const double ndcToUv[16] = { 0.5,0,0,0,  0,-0.5,0,0,  0,0,1,0,  0.5,0.5,0,1 };
    double inv[16], t1[16], t2[16], m[16]; int i;
    if (!m4d_inverse(inv, viewProjCur)) { memset(M, 0, 64); M[0] = M[5] = M[10] = M[15] = 1; return; }   /* identity: zero motion */
    m4d_mul(t1, uvToNdc, inv); m4d_mul(t2, t1, viewProjPrev); m4d_mul(m, t2, ndcToUv);
    for (i = 0; i < 16; i++) M[i] = (float)m[i];
}

/* Camera matrices (static analysis 2026-11-08, agent report in WORKING_NOTES): at post-processing begin the game
 * snapshots the current view matrix to WHGame+0x34b95b8 and the UNJITTERED projection to WHGame+0x34b95f8 (both
 * row-major 4x4, row-vector convention). Its own "previous view" slot (renderer+0xaa0) is already overwritten with this
 * frame's view by the time the upscale runs, so we keep our own previous view AND previous projection (the game
 * ignores FOV changes; we do not). Returns 0 (zero motion, DLSS reset) on the first frame or after a camera cut. */
static void cam_pos(const float *V, float *c)
{
    int k;
    for (k = 0; k < 3; k++) c[k] = -(V[12] * V[k * 4 + 0] + V[13] * V[k * 4 + 1] + V[14] * V[k * 4 + 2]);
}
static void cam_lost(void) { if (g_have_prev) g_dl.reset = 1; g_have_prev = 0; }   /* one reset now, one when the camera is back; in between the picture may settle */
/* 1.2.0: is this frame a camera cut? Dialogues and cutscenes jump between places a few metres apart (until 1.1.0 only 25 m counted, so the last
 * shot shone through the new one). d = the camera's step in metres, dt = seconds since the last frame. What counts is the part of the step that
 * the movement so far does not explain: riding, falling and jumping stay near 0. Turning alone is no cut (the reprojection handles it).
 * After a hitch the game's step and the time on this thread can be a frame apart, therefore two speeds and a range of times.
 * A false alarm costs one frame without history, a missed cut several with ghosts of the old picture. */
#if DBG
static int g_camtr;   /* debug console: camtrace N = one line for each of the next N frames */
#endif
static float g_cam_v[2][3], g_cam_dt[2]; static int g_cam_skip = 1; static LARGE_INTEGER g_cam_t;
static float cam_time(void)
{
    LARGE_INTEGER t, f; float dt = 0.016f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f);
    if (g_cam_t.QuadPart && f.QuadPart) dt = (float)(t.QuadPart - g_cam_t.QuadPart) / (float)f.QuadPart;
    g_cam_t = t; return dt < 0.001f ? 0.001f : dt > 0.1f ? 0.1f : dt;
}
static int cam_test(const float *V, const float *P, const float *d, float dt, float *o)   /* no side effects: also asked before the upscale (cam_ahead). o: step, unexplained step, turn, zoom */
{
    float lo = dt, hi = dt, lim, s2, m2, turn = 0, z; int i, k, cut = 0;
    for (i = 0; i < 2; i++) { if (g_cam_dt[i] > hi) hi = g_cam_dt[i]; if (g_cam_dt[i] > 0 && g_cam_dt[i] < lo) lo = g_cam_dt[i]; }
    m2 = s2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    for (i = 0; i < 2; i++) {
        const float *v = g_cam_v[i]; float vv = v[0] * v[0] + v[1] * v[1] + v[2] * v[2], t, m = 0;
        if (vv < 1e-6f) continue;
        t = (d[0] * v[0] + d[1] * v[1] + d[2] * v[2]) / vv; if (t < lo) t = lo; if (t > hi * 1.5f) t = hi * 1.5f;
        for (k = 0; k < 3; k++) { float q = d[k] - v[k] * t; m += q * q; }
        if (m < m2) m2 = m;
    }
    for (k = 0; k < 3; k++) turn += V[k * 4 + 2] * g_prev_view[k * 4 + 2];
    z = g_prev_proj[5] != 0 ? P[5] / g_prev_proj[5] : 1.0f; lim = 0.6f + 5.0f * hi;
    if (s2 >= 25.0f * 25.0f) cut = 1;
    else if (!g_cam_skip)                                         /* the frame after a cut learns the new speed */
        cut = (s2 > lim * lim && m2 > lim * lim)                  /* another speaker */
           || (s2 > 0.16f && m2 > 0.16f && turn < 0.906f)         /* 40 cm and 25 degrees at once: the reverse shot */
           || z > 1.25f || z < 0.8f;                              /* another lens on the same axis */
    else { lim = 1.0f + 20.0f * hi; cut = s2 > lim * lim || (s2 > 0.16f && turn < 0.906f) || z > 1.25f || z < 0.8f; }   /* 2.0.4: a second cut right after the first (one frame from another camera): only what no speed can explain */
    o[0] = s2; o[1] = m2; o[2] = turn; o[3] = z; return cut;
}
static int cam_cut(const float *V, const float *P, const float *d, float dt)   /* d = NULL: there was no camera in the last frame */
{
    float o[4], s2, m2, turn, z; int k, cut = 0;
    if (d) cut = cam_test(V, P, d, dt, o);
    g_cam_dt[1] = g_cam_dt[0]; g_cam_dt[0] = dt;
    if (!d) { memset(g_cam_v, 0, sizeof g_cam_v); g_cam_skip = 1; return 0; }
    s2 = o[0]; m2 = o[1]; turn = o[2]; z = o[3];
    for (k = 0; k < 3; k++) { g_cam_v[1][k] = cut ? 0 : g_cam_v[0][k]; g_cam_v[0][k] = cut ? 0 : d[k] / dt; }
    g_cam_skip = cut;
    if (cut) { static unsigned n; if (++n <= (DBG ? 200 : 6)) LOG(log_s("mv: camera cut "); log_u(n); log_s(": step "); log_i((int)(s2 * 100)); log_s(" unexplained "); log_i((int)(m2 * 100)); log_s(" (m2 x100), turn cos x1000 "); log_i((int)(turn * 1000));
                                          log_s(", zoom x1000 "); log_i((int)(z * 1000)); log_s(", ms "); log_i((int)(dt * 1000)); log_s(", frame "); log_u(g_dl.frames)); }
#if DBG
    if (g_camtr > 0) { g_camtr--; LOG(log_s("cam mb "); log_u((unsigned int)g_mb_hid); log_s(" miss 0")); LOG(log_s("cam f "); log_u(g_dl.frames); log_s(" pos cm "); for (k = 0; k < 3; k++) { log_i((int)((g_prev_cam[k] + d[k]) * 100)); log_s(" "); } log_s("fwd "); for (k = 0; k < 3; k++) { log_i((int)(V[k * 4 + 2] * 1000)); log_s(" "); }
        log_s("lens "); log_i((int)(P[5] * 1000)); log_s(" step cm2 "); log_i((int)(s2 * 10000)); log_s(" turn "); log_i((int)(turn * 1000)); log_s(" ms "); log_i((int)(dt * 1000)); log_s(cut ? " CUT" : "")); }
#endif
    return cut;
}
/* before the upscale of a frame: its camera against the one of the frame before. 0 = not known, 1 = the same shot, 2 = a cut */
static int cam_ahead(const float *V, const float *P)
{
    float cur[3], d[3], o[4], dt; LARGE_INTEGER t, f; int i;
    if (!g_have_prev || P[0] == 0 || P[5] == 0 || P[14] == 0) return 0;
    cam_pos(V, cur); for (i = 0; i < 3; i++) d[i] = cur[i] - g_prev_cam[i];
    QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); dt = g_cam_t.QuadPart && f.QuadPart ? (float)(t.QuadPart - g_cam_t.QuadPart) / (float)f.QuadPart : 0.016f;
    return cam_test(V, P, d, dt < 0.001f ? 0.001f : dt > 0.1f ? 0.1f : dt, o) ? 2 : 1;
}
static int get_view_proj(BYTE *self, double *viewProjCur, double *viewProjPrev)
{
    const float *V = (const float *)WH(A_POST_VIEW), *P = (const float *)WH(A_POST_PROJ);
    float d[3], cur[3], dt; int ok = 0;
    (void)self;
    if (!V || !P || !readable((const BYTE *)V, 64) || !readable((const BYTE *)P, 64)) { cam_lost(); return 0; }
    if (P[0] == 0 || P[5] == 0 || P[14] == 0) { cam_lost(); if (g_dl.frames < 2) LOG(log_s("mv: projection snapshot not a perspective matrix (p00/p11/p32 zero): zero vectors")); return 0; }
    cam_pos(V, cur);
    if (g_dl.frames < 2) LOG(log_s("mv: proj p00 "); log_i((int)(P[0] * 1000)); log_s(" p11 "); log_i((int)(P[5] * 1000)); log_s(" p22 "); log_i((int)(P[10] * 1000)); log_s(" p23 "); log_i((int)(P[11] * 1000));
                             log_s(" p32 "); log_i((int)(P[14] * 1000)); log_s(" (milli); view row3 "); log_i((int)V[12]); log_s(" "); log_i((int)V[13]); log_s(" "); log_i((int)V[14]); log_s(", camera "); log_i((int)cur[0]); log_s(" "); log_i((int)cur[1]); log_s(" "); log_i((int)cur[2]));
    /* camera world position c = -t * R^T (row-vector view matrix: p_view = p_world * R + t). The raw translation row
     * is -c*R and swings with every rotation when the camera is kilometres from the origin (0.3.1 bug: a reset per turn). */
    dt = cam_time();
    if (g_have_prev) {
        d[0] = cur[0] - g_prev_cam[0]; d[1] = cur[1] - g_prev_cam[1]; d[2] = cur[2] - g_prev_cam[2];
        if (!cam_cut(V, P, d, dt)) { m4d_from(viewProjCur, V, P); m4d_from(viewProjPrev, g_prev_view, g_prev_proj); ok = 1; } else {
            g_dl.reset = 1; g_dl.hold = 0;
#if DBG
            if (g_cut_jt) { g_jt.want = g_cut_jt > JT_MAX ? JT_MAX : g_cut_jt; g_jt.n = 0; g_cut_jt = 0; }
#endif
        }
    } else { g_dl.reset = 1; cam_cut(V, P, NULL, dt); }
    memcpy(g_prev_cam, cur, sizeof cur);
    memcpy(g_prev_view, V, 64); memcpy(g_prev_proj, P, 64); g_have_prev = 1;
#if DBG
    g_vtr_n = 0;
#endif
    return ok;
}

#if DBG
static void cvars_dump_once(void);
#endif
static void cvars_exec_once(void);
static void cmdfile_poll(void);
static void fx_set(const char *name, int mode, const char *src);
static void mode_apply(int mode, const char *src);
static void dlssmode_sync(int mode);
static void dlsspreset_sync(void);
static void *cvar_find(const char *name);
static void gi_set(int on, const char *src);
static int g_startup_done;
static UINT g_mode_rw, g_mode_rh;   /* render size the current mode asked for (watchdog) */
static UINT g_mode_nw, g_mode_nh;   /* output size that render size was computed from */
static UINT g_true_nw, g_true_nh;   /* 0.7.1: the real output size = the native-size target the stretch hook saw while upscaling. The
                                     * renderer's native fields lag one frame behind a r_FullscreenNativeRes flip (run 064 start: 1920x1080
                                     * read, 3840x2160 real -> 960x540 render), and the settings menu's Apply copies r_Width (our render
                                     * size) into the output size (run 064 crash: 1280x720 output, DLSS feature for 4K, DEVICE_REMOVED). */
#if DBG
/* Stale-binding check (FINDINGS_KCD_COLORGRADING.md): CTexture::Apply skips the D3D bind when its per-slot record at
 * WHGame+0x33ff908 + slot*0x40 (+0x28 SRV) already matches. Compare the record with the live PS SRVs at hook time; a
 * frame where they differ (record non-null, live different) gets a bit per slot. Masks kept for the last 16 frames. */
static void bind_check(ID3D11DeviceContext *ctx)
{
    ID3D11ShaderResourceView *live[16]; unsigned int m = 0, i; BYTE *rec = WH(A_BINDREC);
    if (!rec || !readable(rec, 16 * 0x40)) { g_bmask[g_bmask_n++ & 15] = 0x80000000u; return; }
    ID3D11DeviceContext_PSGetShaderResources(ctx, 0, 16, live);
    for (i = 0; i < 16; i++) {
        void *r = *(void **)(rec + i * 0x40 + 0x28);
        if (r && r != (void *)live[i]) m |= 1u << i;
        if (live[i]) ID3D11ShaderResourceView_Release(live[i]);
    }
    g_bmask[g_bmask_n++ & 15] = m;
    if (!g_bind_logged && g_bmask_n == 120) { g_bind_logged = 1; DLOG(log_s("bind: record vs live PS SRV mismatch mask at frame 120: "); log_x(m); log_s(" (0 = engine cache consistent at hook time)")); }
}
#endif
