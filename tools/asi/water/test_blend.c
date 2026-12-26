/* blend.h at many frame rates, with the game's own step rule (step when t - last >= 25 ms, last = t - fmodf(t - last, 25 ms),
 * one step per frame). Unevenness = how much the ripple speed differs from frame to frame (0 = perfectly even).
 * cc -O2 -o /tmp/test_blend test_blend.c -lm && /tmp/test_blend */
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include "blend.h"
static double rnd(void) { return rand() / (RAND_MAX + 1.0) * 2.0 - 1.0; }
static void run(double fps0, double fps1, double jit, double *u, double *back)   /* u[0] stock, u[1] 1.2.0, u[2] blend.h */
{
    double t = 1000.0, last = 1000.0, a = 0, pos[3] = { 0 }, s1[3] = { 0 }, s2[3] = { 0 }; long n = 0, k, N = 40000; int i;
    srand(1); *back = 0;
    for (k = 0; k < N; k++) {
        double fps = fps0 + (fps1 - fps0) * (0.5 - 0.5 * cos(k / 300.0)), dt = (1.0 + jit * rnd()) / fps, p[3], o; int st;
        t += dt; st = !(0.025 > t - last);
        if (st) { last = t - (double)fmodf((float)(t - last), 0.025f); n++; }
        a = blend_pos(k ? a : 0, k ? dt : -1, 0.025, st, t - last);
        o = (t - last) / 0.025; o = o < 0 ? 0 : o > 1 ? 1 : o;
        p[0] = n; p[1] = n - 1 + o; p[2] = n - 1 + a;
        if (k > 100) for (i = 0; i < 3; i++) {
            double v = (p[i] - pos[i]) / (dt < 0.025 ? dt / 0.025 : 1.0);
            s1[i] += v; s2[i] += v * v; if (i == 2 && p[i] < pos[i] - 1e-9) *back += 1;
        }
        for (i = 0; i < 3; i++) pos[i] = p[i];
    }
    for (i = 0; i < 3; i++) { double m = s1[i] / (N - 101), q = s2[i] / (N - 101) - m * m; u[i] = sqrt(q > 0 ? q : 0) / m; }
}
int main(void)
{
    static const double C[][3] = { {20,20,0},{30,30,0},{30,30,.05},{33,33,.03},{35,35,0},{38,38,.03},{40,40,0},{40,40,.02},{40,40,.1},{42,42,.03},{45,45,0},
        {50,50,.03},{60,60,0},{60,60,.05},{72,72,0},{90,90,.03},{120,120,0},{120,120,.05},{144,144,0},{240,240,.05},{30,60,.03},{35,45,.05},{25,120,.05} };
    int i, bad = 0; double u[3], b;
    printf("  fps       jitter  stock  1.2.0  now\n");
    for (i = 0; i < (int)(sizeof C / sizeof *C); i++) {
        int f; run(C[i][0], C[i][1], C[i][2], u, &b);
        f = u[2] > u[0] + 0.01 || u[2] > u[1] + 0.01 || b > 0; bad += f;   /* never less even than the game or 1.2.0, never backwards */
        printf("%4.0f-%-4.0f   %3.0f%%    %.3f  %.3f  %.3f %s\n", C[i][0], C[i][1], C[i][2] * 100, u[0], u[1], u[2], f ? "FAIL" : "ok");
    }
    printf("%s\n", bad ? "FAILED" : "ALL OK"); return bad != 0;
}
