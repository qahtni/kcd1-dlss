/* Part of kcd_dlss.c: the game's saved resolution stays the player's. */
/* --- 0.8.2 (Nexus, DarkwinDuck): the saved resolution ---
 * The game's settings object saves r_Width/r_Height into the profile (attributes.xml res_x/res_y), and those hold OUR render size while
 * DLSS upscales. At the next start its Load snaps that size to the nearest display mode (960x540 -> 800x600), sets r_Width to it and
 * the Resolution row shows it, until the startup settings repair it seconds later. Two vtable slots of that object are hooked:
 * Save writes the output size over the render size after the game's own Save, Load repairs a profile an older version saved
 * (fullscreen: the output is the desktop size). The game's setters are used, no file is touched. RE: scratch res/ notes, CHANGES.md 119. */
/* A_SET_VT_LOAD: settings object vtable: Load(this+0x10, IPlayerProfile *) */
/* A_SET_VT_SAVE: Save(this+0x10, IPlayerProfile *) */
/* A_FN_ATTR_SETI: bool SetAttributeInt(IPlayerProfile *, const char *name, const int *value) */
/* A_FN_ATTR_GETI: bool GetAttributeInt(IPlayerProfile *, const char *name, int *value): value untouched when missing */
typedef void *(*PFN_SetIO)(void *self, void *profile, void *r8, void *r9);
typedef char (*PFN_AttrI)(void *profile, const char *name, int *value);
static PFN_SetIO g_orig_setload, g_orig_setsave;
static void *my_SetSave(void *self, void *profile, void *r8, void *r9)
{
    void *ret = g_orig_setsave(self, profile, r8, r9); static int logged;
    res_probe("profile save", 1);
    if (profile && g_wh_base && g_startup_done && g_mode_ups && g_mode_rw && g_mode_rh) {
        void *cw = cvar_find("r_Width"), *ch = cvar_find("r_Height"); int ow, oh, zero = 0;
        if (g_true_nw >= 640 && g_true_nh >= 480) { ow = (int)g_true_nw; oh = (int)g_true_nh; } else { ow = (int)g_mode_nw; oh = (int)g_mode_nh; }
        if (cw && ch && (UINT)cvar_int(cw) == g_mode_rw && (UINT)cvar_int(ch) == g_mode_rh && ow >= 640 && oh >= 480 && ((UINT)ow != g_mode_rw || (UINT)oh != g_mode_rh)) {
            PFN_AttrI seti = (PFN_AttrI)(void *)WH(A_FN_ATTR_SETI);
            seti(profile, "res_x", &ow); seti(profile, "res_y", &oh); seti(profile, "nat_res_x", &zero); seti(profile, "nat_res_y", &zero);
            if (logged < 4) { logged++; LOG(log_s("profile: the game saved our render size "); log_u(g_mode_rw); log_s("x"); log_u(g_mode_rh); log_s(" as its resolution: replaced with the output size "); log_i(ow); log_s("x"); log_i(oh)); }
        }
    }
    /* the pinned 0 must not end up in the profile: without the mod the game would have no anti-aliasing at all */
    if (profile && g_wh_base && g_cfg.prereq && g_aa_vt && g_aa_vt != (void **)1 && !g_aa_free && g_aa_want > 0) ((PFN_AttrI)(void *)WH(A_FN_ATTR_SETI))(profile, "r_AntialiasingMode", &g_aa_want);
    return ret;
}
static void *my_SetLoad(void *self, void *profile, void *r8, void *r9)
{
    static int logged;
    if (profile && g_wh_base && g_cfg.prereq && !g_no_upscaler && ((g_cfg.mode >= -1 && g_cfg.mode <= 4) || g_cfg.mode == MODE_DLAA)) {
        PFN_AttrI geti = (PFN_AttrI)(void *)WH(A_FN_ATTR_GETI), seti = (PFN_AttrI)(void *)WH(A_FN_ATTR_SETI);
        int w = 0, h = 0, fs = -1, zero = 0, dw = 0, dh = 0;
        geti(profile, "res_x", &w); geti(profile, "res_y", &h); geti(profile, "res_fs", &fs);
        if (logged < 4) { LOG(log_s("profile: load: saved resolution "); log_i(w); log_s("x"); log_i(h); log_s(", fullscreen "); log_i(fs)); }
        /* fullscreen (res_fs 1) with r_FullscreenNativeRes (our prerequisite) and borderless (res_fs 2): the output is always the desktop mode, so a smaller saved size is an old render size */
        if ((fs == 1 || fs == 2) && w > 0 && h > 0 && desk_size(&dw, &dh, 1) && (w < dw || h < dh)) {
            g_own_w = w; g_own_h = h; g_own_sure = 0;   /* in case DLSS turns out not to run */
            seti(profile, "res_x", &dw); seti(profile, "res_y", &dh); seti(profile, "nat_res_x", &zero); seti(profile, "nat_res_y", &zero);
            if (logged < 4) LOG(log_s("profile: load: that is a render size an older version left: using the desktop size "); log_i(dw); log_s("x"); log_i(dh));
        }
        if (logged < 4) logged++;
    }
    res_probe("profile load: before", 1);
    { void *ret = g_orig_setload(self, profile, r8, r9); res_probe("profile load: after", 1); return ret; }
}
static void profile_res_install(BYTE *base)
{
    static const unsigned char need[] = { A_SET_VT_LOAD, A_SET_VT_SAVE, A_FN_SET_LOAD, A_FN_SET_SAVE, A_FN_ATTR_SETI, A_FN_ATTR_GETI };
    BYTE **sl = (BYTE **)WH(A_SET_VT_LOAD), **ss = (BYTE **)WH(A_SET_VT_SAVE);
    (void)base;
    if (!g_cfg.saveres) { LOG(log_s("profile: SaveOutputRes 0 in KCDDLSS.ini: the game saves the render size as its resolution")); return; }
    if (!addr_all(need, sizeof need)) { LOG(log_s("profile: unsupported game version, the saved resolution is left to the game (unresolved: "); log_missing(need, sizeof need); log_s(")")); return; }
    if (ss != sl + 1) { LOG(log_s("profile: settings Load/Save slots not adjacent: unsupported game version, the saved resolution is left to the game")); return; }
    if (!readable((BYTE *)sl, 16)) { LOG(log_s("profile: settings vtable unreadable: the saved resolution is left to the game")); return; }
    if (*sl == (BYTE *)my_SetLoad) return;
    if (*sl != WH(A_FN_SET_LOAD) || *ss != WH(A_FN_SET_SAVE)) { LOG(log_s("profile: settings Load/Save slots are "); log_x((ULONG_PTR)*sl); log_s(" / "); log_x((ULONG_PTR)*ss); log_s(": unsupported game version, the saved resolution is left to the game")); return; }
    if (!table_open(sl, 16)) { LOG(log_s("profile: cannot write the settings vtable: the saved resolution is left to the game")); return; }
    g_orig_setload = (PFN_SetIO)(void *)*sl; g_orig_setsave = (PFN_SetIO)(void *)*ss;
    *sl = (BYTE *)my_SetLoad; *ss = (BYTE *)my_SetSave;
    LOG(log_s("profile: settings Load/Save hooked: the game's saved resolution stays the output size, not the DLSS render size"));
}
