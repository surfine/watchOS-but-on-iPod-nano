/*
 * nano7_tristar.h -- TriStar (Lightning detection & ID) on I2C1 0x1a for
 * the iPod nano 7G machine. See nano7_tristar.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef NANO7_TRISTAR_H
#define NANO7_TRISTAR_H

#include "nano7_i2c.h"

#define NANO7_TRISTAR_ADDR      0x1a

/* Accessory kinds (matches ts_accessory in tristar.h) */
enum {
    NANO7_LIGHTNING_NONE    = 0,
    NANO7_LIGHTNING_EARPODS = 1,
    NANO7_LIGHTNING_VBUS    = 2,
};

void nano7_tristar_attach(Nano7I2CBus *bus);
void nano7_tristar_plug(int kind);
int nano7_tristar_plugged(void);
void nano7_tristar_set_orientation(int reversed);

#endif
