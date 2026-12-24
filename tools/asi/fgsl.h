/* fgsl.h - DLSS Frame Generation through NVIDIA Streamline (GeForce RTX 40: 2x, RTX 50: 2x to 6x), C interface for fg.h.
 * The code is in fgsl.cpp because Streamline's headers are C++. Every function runs on the thread that presents. */
#ifndef FGSL_H
#define FGSL_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {                             /* one rendered frame; the pointers are ID3D12Resource, all in the COMMON state */
    void *depth, *mv, *hud; unsigned rw, rh; /* depth and motion vectors at render size, HUD-less picture at output size */
    float proj[16], inv_proj[16], to_prev[16], from_prev[16];   /* row vectors, no jitter: view -> clip, clip -> view, clip -> previous clip, and back */
    float jx, jy, pos[3], up[3], right[3], fwd[3], nearz, farz, fov, aspect; int reset;
} FgslIn;
typedef void (*FgslLog)(int type, const char *msg);   /* type 0 info, 1 warning, 2 error (Streamline's own messages; any thread) */
const char *fgsl_init(const wchar_t *dir, const void *luid, FgslLog log);   /* loads Streamline; NULL = DLSS frame generation can run on this card, else the reason */
const char *fgsl_device(void *d3d12_device); /* NULL = ready */
int  fgsl_upgrade(void **iface);             /* DXGI factory / D3D12 device -> Streamline's proxy, 1 = done */
void fgsl_before_present(const FgslIn *in, int extra, int keep, int only, unsigned w, unsigned h);   /* in NULL = nothing to generate from; extra = frames to add; keep = off for a moment only */
int  fgsl_after_present(void);               /* number of pictures shown since the last call (1 = no generated ones), and the start of the next frame */
void fgsl_off(void);                         /* before the buffers or the size change */
int  fgsl_max(void);                         /* most extra frames this card can make, 0 = not known yet */
int  fgsl_vsync(void);                       /* 1 = VSync works together with frame generation */
unsigned fgsl_status(void);                  /* DLSSGStatus bits, 0 = fine */
unsigned fgsl_last_error(void);              /* last Streamline result that was not OK */
void fgsl_shutdown(void);
#ifdef __cplusplus
}
#endif
#endif
