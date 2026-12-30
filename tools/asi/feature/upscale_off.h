/* Part of kcd_dlss.c: a frame without DLSS. */
/* DLSS does not run in this frame: no mip bias, and the last jitter offset must not stay in the picture (the game's own zeroing is patched out) */
static void upscale_off(BYTE *self)
{
    g_sc_bias = 0;
    if (g_dl.jx != 0 || g_dl.jy != 0 || !WH(A_AA_MODE) || *(int *)WH(A_AA_MODE) != 3) { *(float *)(self + R_JITTER_X) = 0; *(float *)(self + R_JITTER_Y) = 0; }   /* 3 = SMAA 2TX, the only mode of the game that jitters */
    g_dl.jx = g_dl.jy = 0;
}
