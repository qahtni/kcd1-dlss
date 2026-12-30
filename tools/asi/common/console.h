/* Part of kcd_dlss.c: console variables and commands of the game. */
/* ---- Mip bias: log2(renderW/nativeW) + offset. Vendor guidance (checked 2026-11-08): NVIDIA DLSS Programming Guide 3.5
 * "log2(RenderX/DisplayX) - 1.0 + epsilon" (never above plain log2), AMD FSR 2/3 "log2(render/display) - 1.0", Intel XeSS
 * "log2(input/target)" (more is optional). Default offset -1.0 (KCDDLSS.ini MipBiasOffset, console `mipbias <offset>`).
 * KCD has no mip bias of its own. 0.6.0: the bias is applied when the game BINDS samplers (context vtable hook, all stages)
 * from a cache of biased twins, so a live mode change re-biases everything at once. */
static float g_css_last_bias;

static float log2f_approx(float x)   /* x > 0; exponent from the bits + series on the mantissa, error < 1e-4 */
{
    union { float f; unsigned int u; } v; int e; float m, t, t2, s;
    v.f = x; e = (int)((v.u >> 23) & 0xff) - 127; v.u = (v.u & 0x007fffffu) | 0x3f800000u; m = v.f;   /* m in [1,2) */
    t = (m - 1.0f) / (m + 1.0f); t2 = t * t;
    s = t * (1.0f + t2 * (1.0f / 3 + t2 * (1.0f / 5 + t2 * (1.0f / 7 + t2 * (1.0f / 9)))));           /* 0.5*ln(m) */
    return (float)e + 2.0f * s * 1.4426950408889634f;
}

typedef void *(*PFN_GetCVar)(void *console, const char *name);
typedef int (*PFN_GetIVal)(void *cvar);
static void *g_cv_width, *g_cv_native, *g_cv_fsnative; static int g_cv_tried;
static int str_to_int(const char *v);
static int cvar_int(void *cv) { return cv ? ((PFN_GetIVal)VT(cv, 2))(cv) : 0; }
static void cvars_lookup(void)
{
    void *console;
    if (g_cv_tried || !g_wh_base || !WH(A_CONSOLE)) return;
    g_cv_tried = 1;
    console = *(void **)WH(A_CONSOLE);
    if (!console || !readable((BYTE *)console, 8) || !readable(*(BYTE **)console, 8 * 24)) { LOG(log_s("console object not ready: mip bias from the renderer sizes only")); g_cv_tried = 0; return; }
    g_cv_width = ((PFN_GetCVar)VT(console, 23))(console, "r_Width");
    g_cv_native = ((PFN_GetCVar)VT(console, 23))(console, "r_NativeWidth");
    g_cv_fsnative = ((PFN_GetCVar)VT(console, 23))(console, "r_FullscreenNativeRes");
    LOG(log_s("cvars: r_Width "); log_i(cvar_int(g_cv_width)); log_s(", r_NativeWidth "); log_i(cvar_int(g_cv_native)); log_s(", r_FullscreenNativeRes "); log_i(cvar_int(g_cv_fsnative)));
}
/* KCDDLSS.ini Exec = "cvar value; cvar value": applied once at frame 3 (after the game's profile has applied its own
 * values, which override user.cfg for e.g. r_ColorGrading). ICVar vtable (FINDINGS_KCD_ICVAR.md): 2 GetIVal, 7 Set(int),
 * 10 ForceSet(const char*) (bypasses cheat/read-only bits); IConsole slot 35 ExecuteString(cmd, silent, deferred) fallback. */
typedef void (*PFN_ForceSet)(void *cv, const char *v);
typedef void (*PFN_ExecStr)(void *console, const char *cmd, BYTE silent, BYTE deferred);
static void *console_ptr(void)
{
    void *console;
    if (!g_wh_base || !WH(A_CONSOLE)) return NULL;
    console = *(void **)WH(A_CONSOLE);
    if (!console || !readable((BYTE *)console, 8) || !readable(*(BYTE **)console, 8 * 36)) return NULL;
    return console;
}
/* run "name value" / "?name" / "command args" items separated by ';' or newlines. Cvars: ForceSet + read back (immediate,
 * render thread); unknown names: IConsole::ExecuteString deferred (runs on the main thread in the next Update). */
/* "!name value": write the cvar's value field directly (CXConsoleVariableInt/Float: int/float at +0x48; the *Ref
 * variants keep a pointer to the external variable there), bypassing OnBeforeVarChange which rejects guarded cvars
 * (r_DepthOfField, r_PostProcessGameFx, r_PostProcessFilters, r_HDRVignetting...). Change callbacks do not run. */
typedef float (*PFN_GetFVal)(void *cv);
static int cvar_force_write(void *cv, const char *val, int *before, int *after)
{
    int type = ((PFN_GetIVal)VT(cv, 14))(cv); BYTE *field = (BYTE *)cv + 0x48; ULONG_PTR q; BYTE *target = NULL;
    if (!readable(field, 8)) return 0;
    q = *(ULONG_PTR *)field;
    if (type == 1) {
        int v = cvar_int(cv); *before = v;
        if (*(int *)field == v) target = field;
        else if (q > 0x10000 && readable((BYTE *)q, 4) && *(int *)q == v) target = (BYTE *)q;
        if (!target) return 0;
        *(int *)target = (int)parse_num(val); *after = cvar_int(cv); return 1;
    }
    if (type == 2) {
        float v = ((PFN_GetFVal)VT(cv, 4))(cv); *before = (int)(v * 1000);
        if (*(float *)field == v) target = field;
        else if (q > 0x10000 && readable((BYTE *)q, 4) && *(float *)q == v) target = (BYTE *)q;
        if (!target) return 0;
        *(float *)target = parse_num(val); *after = (int)(((PFN_GetFVal)VT(cv, 4))(cv) * 1000); return 1;
    }
    return 0;
}
static int g_exec_quiet;   /* the watchdog repeats itself: no line per command */
static void exec_commands(char *p, const char *src)
{
    void *console = console_ptr(); char name[64], val[128]; int i;
    if (!console) { LOG(log_s("exec("); log_s(src); log_s("): console not ready, skipped")); return; }
    while (*p) {
        void *cv; char cmd[200]; int query = 0;
        while (*p == ' ' || *p == ';' || *p == '\r' || *p == '\n' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '#') { while (*p && *p != '\n') p++; continue; }
#if DBG
        if (p[0] == 'l' && p[1] == 'u' && p[2] == 'a' && p[3] == ' ') {   /* lua CODE: the rest of the line as a script line of the game's console */
            static char lua[600]; i = 0; lua[i++] = '#'; for (p += 4; *p && *p != '\r' && *p != '\n' && i < 598; ) lua[i++] = *p++;
            lua[i] = 0; ((PFN_ExecStr)VT(console, 35))(console, lua, 0, 1); LOG(log_s("exec("); log_s(src); log_s("): script line queued")); continue;
        }
#endif
        if (*p == '?') { query = 1; p++; }
        else if (*p == '!') { query = 2; p++; }
        i = 0; while (*p && *p != ' ' && *p != ';' && *p != '=' && *p != '\r' && *p != '\n' && i < 63) name[i++] = *p++; name[i] = 0;
        while (*p == ' ' || *p == '=') p++;
        i = 0; while (*p && *p != ';' && *p != '\r' && *p != '\n' && i < 127) val[i++] = *p++; val[i] = 0;
        while (i > 0 && val[i - 1] == ' ') val[--i] = 0;
        if (streq(name, "gifull")) { gi_set((int)parse_num(val), src); continue; }   /* GI size on/off, same as the console variable r_DLSSGI */
        if (streq(name, "fgdebug")) { g_fg.dbg = (UINT)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): frame generation debug flags "); log_u(g_fg.dbg)); continue; }   /* 1 tear lines, 2 reset marks, 4 debug view, 16 pacing lines */
        if (streq(name, "fgpace")) { g_pace.off = !parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): faster recovery of the frame pacing "); log_i(!g_pace.off)); continue; }
        if (DBG && streq(name, "fghitch")) { g_pace.hitch_ms = (int)parse_num(val); g_pace.hitch = 40; g_pace.log_s = 1500; LOG(log_s("exec("); log_s(src); log_s("): 40 frames with an extra wait of ms "); log_i(g_pace.hitch_ms)); continue; }
        if (streq(name, "fgonly")) { g_fg.only = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): show generated frames only "); log_i(g_fg.only)); continue; }
        if (streq(name, "fgdump")) { g_fg.dump = 1; continue; }
        if (streq(name, "invfix")) { g_cfg.invfix = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): InventoryFix "); log_i(g_cfg.invfix)); continue; }   /* BUG-9: live switch for a before/after check */
        if (streq(name, "fxoff") || streq(name, "fxon") || streq(name, "fxwrap")) { fx_set(val, name[2] == 'o' ? 1 : name[2] == 'w' ? 2 : 0, src); continue; }
        if (streq(name, "mode")) { int m = mode_parse(val); if (m == -2) LOG(log_s("exec("); log_s(src); log_s("): mode "); log_s(val); log_s(": unknown (Native, DLAA, UltraQuality, Quality, Balanced, Performance, UltraPerformance, Auto)")); else { g_dl.disabled = g_dl.rebuilt = 0; g_dl.why = NULL; mode_apply(m, src); } continue; }
        if (streq(name, "preset")) {
            int pv = 0, pk = preset_parse(val, &pv);
            if (pk < 0) LOG(log_s("exec("); log_s(src); log_s("): preset "); log_s(val); log_s(": unknown (Transformer, CNN, Default, or a letter E..O)"));
            else { g_cfg.preset = pk; g_cfg.preset_val = pv; dl_drop_feature(); LOGC(log_s("exec("); log_s(src); log_s("): preset "); log_s(val); log_s(": DLSS feature re-created next frame")); if (!streq(src, "menu")) dlsspreset_sync(); }
            continue;
        }
        if (streq(name, "mipbias")) {
            if (ci_eq(val, "off")) g_cfg.mipbias = 0; else if (ci_eq(val, "on")) g_cfg.mipbias = 1; else { g_cfg.mipbias = 1; g_cfg.mipoff = parse_num(val); }
            LOG(log_s("exec("); log_s(src); log_s("): mip bias "); if (g_cfg.mipbias) { log_s("on, offset "); log_i((int)(g_cfg.mipoff * 1000)); log_s(" milli (applied from the next frame)"); } else log_s("off"));
            continue;
        }
#ifdef KCDDLSS_DEBUG
        if (streq(name, "dlss")) { g_cfg.dlss = (int)parse_num(val); dl_drop_feature(); LOG(log_s("exec("); log_s(src); log_s("): DLSS evaluate "); log_i(g_cfg.dlss)); continue; }
#endif
        if (streq(name, "smoothripples")) { char m[] = "mode 0", st[] = "stats"; m[5] = (char)(parse_num(val) ? '1' : '0'); water_command(ci_eq(val, "stats") ? st : m); continue; }   /* 0, 1 or stats; needs the fix on at the start */
        if (streq(name, "cleanscreeneffects")) { g_cfg.latefx = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): screen effects "); log_s(g_cfg.latefx ? "after" : "before"); log_s(" the upscaler")); continue; }
        if (streq(name, "cleanmotionblur")) { g_cfg.mblur = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): motion blur "); log_s(g_cfg.mblur ? "after" : "before"); log_s(" the upscaler")); continue; }
        if (streq(name, "stableblur")) { g_cfg.blur = parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): stable blur "); log_i((int)(g_cfg.blur * 100)); log_s("%")); continue; }
        if (streq(name, "sharpen")) { g_cfg.sharpness = parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): sharpening "); log_i((int)(g_cfg.sharpness * 100)); log_s("%")); continue; }
#if DBG
        if (streq(name, "fgfade")) { g_fade_on = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): fades for frame generation "); log_i(g_fade_on)); continue; }
        if (streq(name, "camtrace")) { g_camtr = (int)parse_num(val); continue; }
        if (streq(name, "viewtrace")) { g_vtr = (int)parse_num(val); continue; }
        if (streq(name, "uitrace")) { g_ov.trace = (int)parse_num(val); continue; }
        if (streq(name, "fgoverlay")) { g_ov.off = !(int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): overlays for frame generation "); log_i(!g_ov.off)); continue; }
        if (streq(name, "stableavg")) { g_avg = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): blur average "); log_i(g_avg)); continue; }
        if (streq(name, "stableedge")) { g_edge = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): hair edge "); log_i(g_edge)); continue; }
        if (streq(name, "scwide")) { g_sc_wide = (int)parse_num(val); LOG(log_s("exec: mip bias rule "); log_s(g_sc_wide ? "of 1.1.0" : "of 1.2.0")); continue; }
#endif
#if DBG
        if (streq(name, "autoexp")) { g_autoexp = parse_num(val) != 0; dl_drop_feature(); LOG(log_s("exec("); log_s(src); log_s("): the upscaler measures the brightness itself "); log_i(g_autoexp)); continue; }
        if (streq(name, "jtcut")) { g_cut_jt = (int)parse_num(val); continue; }
#endif
        if (streq(name, "vdil")) { g_vdil = (int)parse_num(val); g_dl.reset = 1; g_dl.hold = 5; LOG(log_s("exec("); log_s(src); log_s("): object velocity dilation radius "); log_i(g_vdil)); continue; }
#if DBG   /* development tools */
        if (streq(name, "jtest")) { int n = (int)parse_num(val); if (n < 1) n = 16; if (n > JT_MAX) n = JT_MAX; g_jt.n = 0; g_jt.want = n; LOG(log_s("exec("); log_s(src); log_s("): jitter test, "); log_i(n); log_s(" frames")); continue; }
        if (streq(name, "jsx") || streq(name, "jsy")) { if (name[2] == 'x') g_jt_sx = parse_num(val); else g_jt_sy = parse_num(val); g_dl.reset = 1; g_dl.hold = 5; LOG(log_s("exec("); log_s(src); log_s("): reported jitter factors x1000: "); log_i((int)(g_jt_sx * 1000)); log_s(" "); log_i((int)(g_jt_sy * 1000))); continue; }
        if (streq(name, "jfixx")) { g_jt.fx = parse_num(val); g_jt.fixed = 1; LOG(log_s("exec("); log_s(src); log_s("): fixed jitter x mpx "); log_i((int)(g_jt.fx * 1000))); continue; }
        if (streq(name, "jfixy")) { g_jt.fy = parse_num(val); g_jt.fixed = 1; LOG(log_s("exec("); log_s(src); log_s("): fixed jitter y mpx "); log_i((int)(g_jt.fy * 1000))); continue; }
        if (streq(name, "jfix")) { g_jt.fixed = 0; LOG(log_s("exec("); log_s(src); log_s("): fixed jitter off (Halton)")); continue; }
        if (name[0] == 'v' && name[1] == 'b' && name[2] >= '0' && name[2] <= '3' && !name[3]) { g_vb[name[2] - '0'] = (UINT)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): vstat box "); log_u(g_vb[0]); log_s(" "); log_u(g_vb[1]); log_s(" "); log_u(g_vb[2]); log_s(" "); log_u(g_vb[3])); continue; }
        if (streq(name, "vcand")) { g_vcand = (int)parse_num(val); LOG(log_s("exec("); log_s(src); log_s("): vstat camera pair candidate "); log_i(g_vcand)); continue; }
        if (streq(name, "vstat")) { int n = (int)parse_num(val); if (n < 1) n = 8; if (n > 64) n = 64; g_vstat_want = n; LOG(log_s("exec("); log_s(src); log_s("): object velocity statistics, "); log_i(n); log_s(" frames")); continue; }
        if (streq(name, "vdump")) { g_vdump = 1; g_mvdump = 1; g_dump_req = 1; if (g_vstat_want < 1) g_vstat_want = 1; LOG(log_s("exec("); log_s(src); log_s("): velocity + colour dump requested")); continue; }
        if (streq(name, "dump")) { g_dump_req = 1; LOG(log_s("exec("); log_s(src); log_s("): dump of the DLSS input and output requested (KCDDLSS_in.ppm / KCDDLSS_out.ppm)")); continue; }
#endif
        cv = ((PFN_GetCVar)VT(console, 23))(console, name);
        if (query == 2) {
            int before = 0, after = 0;
            if (cv && cvar_force_write(cv, val, &before, &after)) { LOG(log_s("exec("); log_s(src); log_s("): forced "); log_s(name); log_s(" "); log_s(val); log_s(": was "); log_i(before); log_s(", now "); log_i(after)); }
            else LOG(log_s("exec("); log_s(src); log_s("): cannot force "); log_s(name); log_s(cv ? " (field not recognised)" : " (unknown cvar)"));
        } else if (query || (cv && !val[0])) {
            LOG(log_s("exec("); log_s(src); log_s("): "); log_s(name); log_s(" = "); if (cv) { if (((PFN_GetIVal)VT(cv, 14))(cv) == 2) log_i((int)(((float (*)(void *))VT(cv, 4))(cv) * 1000)), log_s(" (float x1000)"); else log_i(cvar_int(cv)); } else log_s("unknown cvar"));
        } else if (cv) {
            int before = cvar_int(cv), after;
            ((PFN_ForceSet)VT(cv, 10))(cv, val);
            after = cvar_int(cv);
            if (after == before && !(((PFN_GetIVal)VT(cv, 14))(cv) == 1 && before == str_to_int(val))) {   /* did not stick (guard flags): try the console command path */
                i = 0; while (name[i] && i < 63) { cmd[i] = name[i]; i++; } cmd[i++] = ' '; { int j = 0; while (val[j] && j < 127) cmd[i++] = val[j++]; } cmd[i] = 0;
                ((PFN_ExecStr)VT(console, 35))(console, cmd, 1, 0);
                after = cvar_int(cv);
            }
            if (!g_exec_quiet) LOG(log_s("exec("); log_s(src); log_s("): "); log_s(name); log_s(" "); log_s(val); log_s(": was "); log_i(before); log_s(", now "); log_i(after); log_s(after == before ? " (unchanged)" : ""));
        } else {
            i = 0; while (name[i] && i < 63) { cmd[i] = name[i]; i++; } if (val[0]) { cmd[i++] = ' '; { int j = 0; while (val[j] && j < 127) cmd[i++] = val[j++]; } } cmd[i] = 0;
            ((PFN_ExecStr)VT(console, 35))(console, cmd, 0, 1);
            LOG(log_s("exec("); log_s(src); log_s("): command queued: "); log_s(cmd));
        }
    }
}
