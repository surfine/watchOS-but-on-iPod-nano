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
#endif
