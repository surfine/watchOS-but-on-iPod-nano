/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef NANO7_AVC_H
#define NANO7_AVC_H

#include "exec/memory.h"
#include "hw/irq.h"

#define TYPE_NANO7_AVC "nano7-avc"
#define NANO7_AVC_BASE 0x38f00000
#define NANO7_IRQ_AVC  35          /* stock driver installs its handler on IRQ 35 */

/* H.264 engine, decoding on the host with libavcodec (nano7_avcdec.c) */
void nano7_avc_attach(MemoryRegion *parent, hwaddr base, qemu_irq irq);

#endif
