/* Part of kcd_dlss.c: where DLSS goes into the frame of the game, and the game objects it needs. */
/* ================= Milestone 1: DLSS replaces the game's UpscaleImage stretch =================
 * KCD renders the scene and ALL post-processing at r_Width x r_Height and, at the very end, stretches the final
 * LDR image ($SceneSpecular) to the native-size back buffer with a smoothstep filter (renderer vtable +0xab8 ->
 * 0x18029b51c -> UpscaleImage 0x1820901e4; see FINDINGS_KCD.md Q2). The UI is drawn after that at native size.
 * We replace that vtable entry. Our hook lets the game's stretch run (fallback picture, and it binds everything we
 * need), then reads back from the immediate context what the stretch used: the render target (back buffer, native
 * size) and the pixel-shader texture at slot 0 ($SceneSpecular, render size). The hardware depth view is the global
 * the game binds at t16. DLSS (LDR mode, depth inverted, auto exposure, low-res motion vectors) upscales into our own
 * native-size texture, which is copied over the back buffer. Milestone 1a uses an all-zero motion-vector texture
 * (camera motion is added in 1b), so only a still camera is judged.
 * Jitter: the game adds the float2 at renderer+0xf20 (NDC units, see Q3) to the projection matrix every frame but
 * recomputes it only in AA mode 3 and ZEROES it otherwise (0x1803e243f). We NOP that zeroing and write our own
 * Halton(2,3) sequence there at the end of each frame, for the next frame; the same offset (in pixels, C3R's sign
 * convention: -x, +y) goes to DLSS as Jitter.Offset.
 * Requirements (user.cfg): r_Width/r_Height = render size, r_NativeWidth/r_NativeHeight = output size (or
 * fullscreen native res), r_AntialiasingMode 0. Anything unexpected: log once, leave the game's stretch result. */
/* A_RENDERER: CD3D9Renderer instance (static object) */
/* A_VT_UPSCALE: renderer vtable entry +0xab8 */
/* A_FN_UPSCALE: expected value of that entry */
/* A_DEPTH_SRV: ID3D11ShaderResourceView* of the hardware depth buffer (bound at t16) */
/* A_VELOCITY_TEX: CTexture* $VelocityObjects[2] (slot 1 = right eye); FINDINGS_KCD_CTEXTURE.md */
/* A_STEREO_EYE: int: current eye index (0 mono) */
#define ETF_R16G16F 0x0e            /* CryEngine eTF for R16G16_FLOAT (patched in for $VelocityObjects) */
#define CT_DEVTEX 0x30u              /* CTexture+0x30 CDeviceTexture* -> +0 ID3D11Resource* */
#define CT_WIDTH 0x48u               /* u16 width, +0x4a u16 height, +0x4e u8 eTF (0x0b = R8G8S) */
#define CT_SRV 0xc0u                 /* default ID3D11ShaderResourceView* */
/* A_JITTER_ZERO: and qword ptr [r15+0xf20], 0 (8 bytes) in the jitter generator */
/* A_AA_MODE: effective r_AntialiasingMode copy */
/* A_PLOG: ILog* (gEnv->pLog); slot 2 = LogV(type, fmt, va_list), type 3 = eAlways -> game console + kcd.log (FINDINGS_KCD_LOG.md) */
typedef void (*PFN_LogV)(void *log, int type, const char *fmt, char *va);
