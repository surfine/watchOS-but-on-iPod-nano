/*
 * nano7_codec.h -- serial port 0 + audio codec (CS42L81) + MikeyBus /
 * virtual CS46L05 submodel for the iPod nano 7G machine. See nano7_codec.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef NANO7_CODEC_H
#define NANO7_CODEC_H

#include "exec/memory.h"
#include "hw/irq.h"

#define NANO7_IRQ_SPI0  9

void nano7_codec_attach(MemoryRegion *parent, hwaddr base, qemu_irq irq);

/* Called by nano7_tristar when lane mux reg 0x01 or plug state changes */
void nano7_codec_mikeybus_lane(uint8_t lane_mux, bool earpods_present);

/* Inject CS46L05 inline remote button bits (bit1=+, bit0=-, bit4=release) */
void nano7_codec_earpods_button(uint8_t irq_bits);

/* Current linear output gain (0.0..1.0) from active DAC (CS46L05 or CS42L81) */
void nano7_codec_output_gain(float *gain_l, float *gain_r);

#endif
