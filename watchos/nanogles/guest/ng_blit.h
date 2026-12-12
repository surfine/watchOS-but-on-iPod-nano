/* ng_blit.h - user-space side of the N31Blit service (0x39000000 2D blitter). */
#ifndef NG_BLIT_H
#define NG_BLIT_H
#include <stdint.h>
#include "n31_blit_abi.h"

int ngb_open(void);   /* 1 when the service is there and opened */
/* A physically contiguous w x h buffer mapped into this process; *handle names it in ops. */
uint32_t *ngb_alloc(uint32_t w, uint32_t h, uint32_t *handle);
int ngb_submit(const n31_blit_op *ops, uint32_t n);   /* ops done, or -1 */
/* Probe word "blitu": fill, copy and over through the service, compared with the CPU. */
void ngb_selftest(void (*log)(const char *line));
/* ngl_hw callbacks (sw/ngl.h): drawables in N31Blit memory, glClear by blitter fill. */
void *ngb_hw_alloc(int w, int h);
void ngb_hw_release(void *base);
/* counters for the present log: allocs ok/failed, fills done, fills refused (not ours / bad
 * geometry / submit failed) */
typedef struct ngb_stats { unsigned aok, afail, fok, fnotours, fgeom, fsubmit; int last_kr, last_step;
                          unsigned long long vpx, vbad; } ngb_stats;   /* ngb_verify: pixels read back, pixels wrong */
extern int ngb_verify;   /* read back every hardware fill and compare with the requested colour */
extern ngb_stats ngb_st;
int ngb_hw_fill(void *base, int w, int h, int x0, int y0, int x1, int y1, uint32_t px);
#endif
