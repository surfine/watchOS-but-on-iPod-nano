/*
 * nano7_tristar.c -- TriStar (Lightning detection & ID chip) on I2C1 slave
 * 0x1a for the iPod nano 7G (S5L8747) machine.
 *
 * Wraps the pure state machine in tristar.c/tristar.h (register semantics
 * from the project's hardware notes (not in this repository)):
 *   - I2C1 7-bit address 0x1a
 *   - Interrupt output -> PMU IRQ reg 4 bit 2 (nano7_pmu_raise(4, 1 << 2))
 *   - Lane mux reg 0x01 -> notifies nano7_codec_mikeybus_lane()
 *
 * Environment variables for automated testing:
 *   NANO7_LIGHTNING=earpods|vbus       Cold-boot with accessory plugged
 *   NANO7_LIGHTNING_ORIENT=1           Reversed plug orientation (B lane)
 *   NANO7_LIGHTNING_SCRIPT=SEC:ACT/... Timed virtual-clock events:
 *     plug, unplug, vbus, btn+, btn-, btnrel
 *   NANO7_TRISTAR_TRACE=1              Log every I2C register access
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "nano7_tristar.h"
#include "nano7_pmu.h"
#include "nano7_codec.h"
#include "nano7_clock.h"
#include "tristar.h"
#include "qemu/timer.h"
#include "migration/vmstate.h"

#define PMU_IRQ_REG_TRISTAR     4
#define PMU_IRQ_BIT_TRISTAR     (1u << 2)
#define TS_SCRIPT_MAX           64

typedef struct TsScriptEvent {
    int64_t at_ns;
    int action; /* 0=unplug, 1=earpods, 2=vbus, 3=btn+, 4=btn-, 5=btnrel */
} TsScriptEvent;

typedef struct Nano7TristarState {
    ts_state ts;
    bool have_ptr;
    bool trace;
    uint8_t last_lane_mux;
    TsScriptEvent script[TS_SCRIPT_MAX];
    unsigned nscript, next;
    QEMUTimer *script_timer;
} Nano7TristarState;

static Nano7TristarState *tristar_singleton;

static void tristar_sync_irq(Nano7TristarState *s)
{
    if (ts_irq_pending(&s->ts)) {
        nano7_pmu_raise(PMU_IRQ_REG_TRISTAR, PMU_IRQ_BIT_TRISTAR);
    }
}

static void tristar_sync_lane(Nano7TristarState *s)
{
    uint8_t mux = s->ts.regs[TS_REG_LANE_MUX];

    if (mux != s->last_lane_mux) {
        s->last_lane_mux = mux;
        nano7_codec_mikeybus_lane(mux, s->ts.acc == TS_ACC_EARPODS);
    }
}

static void tristar_i2c_start(void *opaque, bool rx)
{
    Nano7TristarState *s = opaque;

    if (!rx) {
        s->have_ptr = false;
    }
}

static bool tristar_i2c_write(void *opaque, uint8_t b)
{
    Nano7TristarState *s = opaque;

    if (!s->have_ptr) {
        ts_i2c_write(&s->ts, &b, 1);
        s->have_ptr = true;
        return true;
    }

    uint8_t reg = s->ts.ptr;
    uint8_t pair[2] = { reg, b };

    ts_i2c_write(&s->ts, pair, 2);
    if (s->trace) {
        fprintf(stderr, "[nano7-tristar] t=%.3f s W reg 0x%02x = 0x%02x\n",
                nano7_now_ns() / 1e9, reg, b);
    }
    if (reg == TS_REG_LANE_MUX) {
        tristar_sync_lane(s);
    }
    tristar_sync_irq(s);
    return true;
}

static uint8_t tristar_i2c_read(void *opaque)
{
    Nano7TristarState *s = opaque;
    uint8_t reg = s->ts.ptr;
    uint8_t b = 0;

    ts_i2c_read(&s->ts, &b, 1);
    if (s->trace) {
        fprintf(stderr, "[nano7-tristar] t=%.3f s R reg 0x%02x -> 0x%02x\n",
                nano7_now_ns() / 1e9, reg, b);
    }
    return b;
}

void nano7_tristar_plug(int kind)
{
    Nano7TristarState *s = tristar_singleton;

    if (!s) {
        return;
    }
    if (kind == NANO7_LIGHTNING_NONE) {
        ts_unplug(&s->ts);
        fprintf(stderr, "[nano7-tristar] t=%.3f s unplugged\n",
                nano7_now_ns() / 1e9);
        nano7_codec_mikeybus_lane(s->ts.regs[TS_REG_LANE_MUX], false);
    } else {
        ts_accessory acc = (kind == NANO7_LIGHTNING_VBUS) ?
                           TS_ACC_VBUS : TS_ACC_EARPODS;
        ts_plug(&s->ts, acc);
        fprintf(stderr, "[nano7-tristar] t=%.3f s plugged %s\n",
                nano7_now_ns() / 1e9,
                acc == TS_ACC_VBUS ? "VBUS" : "Lightning EarPods");
        nano7_codec_mikeybus_lane(s->ts.regs[TS_REG_LANE_MUX],
                                  acc == TS_ACC_EARPODS);
    }
    tristar_sync_irq(s);
}

int nano7_tristar_plugged(void)
{
    Nano7TristarState *s = tristar_singleton;

    return s ? (int)s->ts.acc : NANO7_LIGHTNING_NONE;
}

void nano7_tristar_set_orientation(int reversed)
{
    Nano7TristarState *s = tristar_singleton;

    if (s) {
        ts_set_orientation(&s->ts, reversed);
    }
}

static void tristar_script_arm(Nano7TristarState *s)
{
    if (s->next < s->nscript) {
        nano7_timer_mod(s->script_timer, s->script[s->next].at_ns);
    }
}

static void tristar_script_cb(void *opaque)
{
    Nano7TristarState *s = opaque;
    int64_t now = nano7_now_ns();

    while (s->next < s->nscript && s->script[s->next].at_ns <= now) {
        int act = s->script[s->next++].action;

        switch (act) {
        case 0: nano7_tristar_plug(NANO7_LIGHTNING_NONE); break;
        case 1: nano7_tristar_plug(NANO7_LIGHTNING_EARPODS); break;
        case 2: nano7_tristar_plug(NANO7_LIGHTNING_VBUS); break;
        case 3: nano7_codec_earpods_button(0x02); break; /* Vol+ (bit1) */
        case 4: nano7_codec_earpods_button(0x01); break; /* Vol- (bit0) */
        case 5: nano7_codec_earpods_button(0x10); break; /* Release (bit4) */
        default: break;
        }
    }
    tristar_script_arm(s);
}

static void tristar_parse_script(Nano7TristarState *s, const char *spec)
{
    g_auto(GStrv) toks = g_strsplit_set(spec, "/;", -1);

    for (unsigned i = 0; toks[i] && s->nscript < TS_SCRIPT_MAX; i++) {
        char *colon = strchr(toks[i], ':');
        double sec;
        int act = -1;

        if (!colon) {
            continue;
        }
        sec = g_ascii_strtod(toks[i], NULL);
        colon++;
        if (!strcmp(colon, "unplug")) {
            act = 0;
        } else if (!strcmp(colon, "plug") || !strcmp(colon, "earpods")) {
            act = 1;
        } else if (!strcmp(colon, "vbus")) {
            act = 2;
        } else if (!strcmp(colon, "btn+")) {
            act = 3;
        } else if (!strcmp(colon, "btn-")) {
            act = 4;
        } else if (!strcmp(colon, "btnrel")) {
            act = 5;
        }
        if (act >= 0) {
            s->script[s->nscript++] = (TsScriptEvent){
                .at_ns = (int64_t)(sec * 1e9),
                .action = act,
            };
        }
    }
}

static const VMStateDescription vmstate_tristar = {
    .name = "nano7-tristar",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT8(ts.ptr, Nano7TristarState),
        VMSTATE_UINT8(ts.irq, Nano7TristarState),
        VMSTATE_UINT8(ts.orientation, Nano7TristarState),
        VMSTATE_UINT8(ts.expect_len, Nano7TristarState),
        VMSTATE_UINT8(ts.rx_len, Nano7TristarState),
        VMSTATE_UINT8_ARRAY(ts.idbuf, Nano7TristarState, TS_ID_BUF_LEN),
        VMSTATE_UINT8_ARRAY(ts.regs, Nano7TristarState, 256),
        VMSTATE_BOOL(have_ptr, Nano7TristarState),
        VMSTATE_UINT8(last_lane_mux, Nano7TristarState),
        VMSTATE_END_OF_LIST()
    }
};

void nano7_tristar_attach(Nano7I2CBus *bus)
{
    Nano7TristarState *s = g_new0(Nano7TristarState, 1);
    const char *env;

    ts_init(&s->ts);
    s->trace = getenv("NANO7_TRISTAR_TRACE") != NULL;
    if ((env = getenv("NANO7_LIGHTNING_ORIENT")) != NULL && atoi(env) != 0) {
        ts_set_orientation(&s->ts, 1);
    }
    if ((env = getenv("NANO7_LIGHTNING")) != NULL) {
        if (!strcmp(env, "earpods")) {
            ts_plug(&s->ts, TS_ACC_EARPODS);
            /* Cold-boot already plugged: condet=0, clear boot edge IRQ so
             * guest cold-boot detection path is genuinely exercised. */
            s->ts.irq = 0;
            fprintf(stderr, "[nano7-tristar] cold-boot with Lightning EarPods\n");
        } else if (!strcmp(env, "vbus")) {
            ts_plug(&s->ts, TS_ACC_VBUS);
            s->ts.irq = 0;
            fprintf(stderr, "[nano7-tristar] cold-boot with VBUS\n");
        }
    }
    s->script_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, tristar_script_cb, s);
    nano7_clock_track(s->script_timer, true);
    if ((env = getenv("NANO7_LIGHTNING_SCRIPT")) != NULL && *env) {
        tristar_parse_script(s, env);
        tristar_script_arm(s);
    }

    tristar_singleton = s;
    vmstate_register_any(NULL, &vmstate_tristar, s);
    nano7_i2c_add_slave(bus, &(Nano7I2CSlave){
        .addr   = NANO7_TRISTAR_ADDR,
        .opaque = s,
        .start  = tristar_i2c_start,
        .write  = tristar_i2c_write,
        .read   = tristar_i2c_read,
    });
}
