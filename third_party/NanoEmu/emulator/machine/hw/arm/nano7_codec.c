/*
 * nano7_codec.c -- serial port 0 (0x3c300000, VIC IRQ 9) with the audio
 * codec (CS42L81) and MikeyBus / virtual CS46L05 submodel behind it, for
 * the iPod nano 7G (S5L8747).
 *
 * SPI0 is the same synchronous serial port as port 2 (touch, see
 * nano7_touch.c for the register semantics): same transfer routine
 * 0x083f4ee8, handler 0x08000fec, flush +0x00 |= 0xc, lengths +0x34 / +0x4c,
 * START +0x04 bit8, status +0x08 (bit0/22 done, bit1 TX request, bit5 RX
 * data, W1C; RX level bits 15:11), CS +0x0c bit1. Init 0x08010bec also
 * writes +0x30/+0x38/+0x3c/+0x40/+0x44 (clock set-up, stored).
 *
 * Codec (driver table key 0x4281; Session 27 RE, spec in
 * docs/research/audio-path.md): 16-bit register address, 8-bit data.
 *   write   [0x6c, msb, lsb, 0x00, data]
 *   stereo  [0x6c, msb, lsb | 0x80, n - 1, d0, d1...] -> reg, reg + 1, ...
 *   read    [0x6d, msb, lsb, 0x00, x]  -> the data byte is rx[4]
 * Status 0x002f: bit 7 always reads set (0x80).
 *
 * MikeyBus submodel (lightning-p0-registers.md §2-§3; CS46L05 sequences
 * reference nfzerox/nano7-untethered earpods.c, MIT, Copyright (c) 2026
 * nfzerox):
 *   0x51E..0x521  TX FIFO count latch / status / avail-1 / data port
 *   0x523..0x525  RX FIFO count latch / count-1 / data port
 *   0x528         MikeyBus IRQ status (read-to-clear; drives GPIO 0x55)
 *   0x401..0x448, 0x529, 0x52A, 0x54F  MikeyBus slot table & channel fmt
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include <math.h>
#include "nano7_codec.h"
#include "nano7_clock.h"
#include "nano7_gpio.h"
#include "mikeybus.h"
#include "qemu/timer.h"
#include "migration/vmstate.h"

#define SSP_SIZE        0x1000
#define SSP_MAX_XFER    64
#define SSP_XFER_NS     20000

#define ST_DONE         (1u << 0)
#define ST_TXREQ        (1u << 1)
#define ST_RXDATA       (1u << 5)
#define ST_DONE2        (1u << 22)

#define CODEC_STATUS    0x002f

/* CS42L81 MikeyBus registers (lightning-p0-registers.md §2.2) */
#define MB_REG_BCAST_CTRL   0x0401
#define MB_REG_TX_LATCH     0x051E
#define MB_REG_FIFO_STAT    0x051F
#define MB_REG_TX_AVAIL     0x0520
#define MB_REG_TX_DATA      0x0521
#define MB_REG_RX_LATCH     0x0523
#define MB_REG_RX_COUNT     0x0524
#define MB_REG_RX_DATA      0x0525
#define MB_REG_IRQ_STAT     0x0528

#define MB_IRQ_LINK_UP      (1u << 2)
#define MB_IRQ_LINK_DOWN    (1u << 4)
#define MB_IRQ_RX_DATA      (1u << 7)

#define MB_TX_MAX_FRAME     264
#define MB_RX_FIFO_SIZE     2048

typedef struct Cs46State {
    bool synced;                /* true once first post-attach seq==0 seen */
    uint8_t tx_seq;             /* accessory -> host packet sequence */
    bool configured;
    bool powered;
    bool btn_irq_enabled;
    uint8_t wake_cfg[2];        /* ep0C reg0: init {0x02, 0x00} */
    uint8_t btn_irq;            /* ep10 reg 0x3C (read-to-clear) */
    uint8_t hp_ana_vol[2];      /* ep06 reg 0x04 (cmd 0x13) */
    uint8_t hp_dig_vol[2];      /* ep06 reg 0x06 (cmd 0x1B) */
    uint8_t chip_cfg;           /* ep00 reg 0x00 (cmd 0x03) */
    uint8_t regs[32][64];       /* [ep][reg] generic shadow */
    FILE *log_fp;               /* NANO7_CS46_LOG golden trace file */
    uint64_t write_count;
} Cs46State;

typedef struct Nano7CodecState {
    MemoryRegion mr;
    uint32_t regs[SSP_SIZE / 4];
    uint32_t flags;
    qemu_irq irq;
    QEMUTimer *xfer_timer;
    uint8_t tx[SSP_MAX_XFER], rx[SSP_MAX_XFER];
    uint32_t tx_len, tx_want, rx_len, rx_pos;
    bool busy;
    uint8_t creg[0x10000];      /* codec register file */
    uint64_t writes, reads;
    unsigned log_lines;

    /* MikeyBus + virtual CS46L05 runtime state */
    bool mb_link_up;
    bool mb_trace;
    uint8_t mb_irq_status;
    uint8_t mb_tx_buf[MB_TX_MAX_FRAME];
    unsigned mb_tx_len;
    uint8_t mb_tx_latched_avail;
    uint8_t mb_rx_fifo[MB_RX_FIFO_SIZE];
    unsigned mb_rx_rd, mb_rx_wr, mb_rx_cnt;
    uint8_t mb_rx_latched_cnt;
    uint8_t mb_fifo_stat_latched;
    Cs46State cs46;
} Nano7CodecState;

static Nano7CodecState *codec_singleton;

static void ssp_update(Nano7CodecState *s)
{
    qemu_set_irq(s->irq, (s->flags & (ST_DONE | ST_TXREQ | ST_RXDATA |
                                      ST_DONE2)) != 0);
}

static void mb_irq_update(Nano7CodecState *s)
{
    nano7_gpio_set_level(NANO7_GPIO_CODEC_IRQ, s->mb_irq_status == 0 ? 1 : 0);
}

static void mb_rx_push(Nano7CodecState *s, const uint8_t *buf, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (s->mb_rx_cnt < MB_RX_FIFO_SIZE) {
            s->mb_rx_fifo[s->mb_rx_wr] = buf[i];
            s->mb_rx_wr = (s->mb_rx_wr + 1) % MB_RX_FIFO_SIZE;
            s->mb_rx_cnt++;
        }
    }
    if (s->mb_rx_cnt > 0) {
        s->mb_irq_status |= MB_IRQ_RX_DATA;
        mb_irq_update(s);
    }
}

static uint8_t mb_rx_pop(Nano7CodecState *s)
{
    uint8_t v = 0;

    if (s->mb_rx_cnt > 0) {
        v = s->mb_rx_fifo[s->mb_rx_rd];
        s->mb_rx_rd = (s->mb_rx_rd + 1) % MB_RX_FIFO_SIZE;
        s->mb_rx_cnt--;
    }
    return v;
}

static void mb_rx_reset(Nano7CodecState *s)
{
    s->mb_rx_rd = s->mb_rx_wr = s->mb_rx_cnt = 0;
    s->mb_tx_len = 0;
}

/* Build an accessory -> host data packet + 1-byte hardware status tail (0x00) */
static void cs46_send_rx_data(Nano7CodecState *s, uint8_t sub,
                              const uint8_t *payload, size_t n)
{
    uint8_t frame[MB_HEADER_LEN + MB_MAX_PAYLOAD + MB_CRC_LEN + 1];
    uint16_t crc;

    if (n > MB_MAX_PAYLOAD) {
        return;
    }
    frame[0] = 0x00;
    frame[1] = (uint8_t)n;
    frame[2] = sub;
    frame[3] = 0x00; /* data packet (low nibble 0) */
    frame[4] = s->cs46.tx_seq++;
    if (n > 0) {
        memcpy(frame + MB_HEADER_LEN, payload, n);
    }
    crc = mb_crc16(frame, MB_HEADER_LEN + n);
    frame[MB_HEADER_LEN + n] = (uint8_t)(crc >> 8);
    frame[MB_HEADER_LEN + n + 1] = (uint8_t)(crc & 0xff);
    frame[MB_HEADER_LEN + n + 2] = 0x00; /* hardware status tail: OK */
    mb_rx_push(s, frame, MB_HEADER_LEN + n + MB_CRC_LEN + 1);
}

static void cs46_reset(Nano7CodecState *s)
{
    FILE *fp = s->cs46.log_fp;

    memset(&s->cs46, 0, sizeof(s->cs46));
    s->cs46.log_fp = fp;
    s->cs46.wake_cfg[0] = 0x02;
    s->cs46.wake_cfg[1] = 0x00;
    s->cs46.hp_ana_vol[0] = s->cs46.hp_ana_vol[1] = 0x6a;
}

static void cs46_log_write(Nano7CodecState *s, uint8_t ep, uint8_t cmd,
                           const uint8_t *data, size_t dlen)
{
    s->cs46.write_count++;
    if (s->cs46.log_fp) {
        fprintf(s->cs46.log_fp, "W ep=%02x cmd=%02x len=%zu", ep, cmd, dlen);
        if (dlen > 0 && dlen <= 8) {
            fprintf(s->cs46.log_fp, " data=");
            for (size_t i = 0; i < dlen; i++) {
                fprintf(s->cs46.log_fp, "%02x", data[i]);
            }
        }
        fprintf(s->cs46.log_fp, "\n");
        fflush(s->cs46.log_fp);
    }
    if (s->mb_trace) {
        fprintf(stderr, "[nano7-cs46] W ep=0x%02x cmd=0x%02x dlen=%zu",
                ep, cmd, dlen);
        if (dlen > 0 && dlen <= 8) {
            fprintf(stderr, " data=");
            for (size_t i = 0; i < dlen; i++) {
                fprintf(stderr, "%02x", data[i]);
            }
        }
        fprintf(stderr, "\n");
    }
}

static void cs46_handle_packet(Nano7CodecState *s, const mb_packet *pkt)
{
    uint8_t ack[MB_ACK_LEN + 1];

    if (!s->mb_link_up) {
        if (s->mb_trace) {
            fprintf(stderr, "[nano7-cs46] drop packet while link down\n");
        }
        return;
    }

    /* Enforce fresh-link TX seq == 0 requirement (lightning-earpods.md §4) */
    if (!s->cs46.synced) {
        if (pkt->seq != 0) {
            fprintf(stderr, "[nano7-cs46] fresh link seq mismatch: got %u "
                    "expected 0 (dropping)\n", pkt->seq);
            return;
        }
        s->cs46.synced = true;
    }

    /* Send ACK + 1-byte hardware status tail (0x00) */
    mb_build_ack(pkt->seq, ack);
    ack[MB_ACK_LEN] = 0x00;
    mb_rx_push(s, ack, sizeof(ack));

    if (pkt->sub == MB_SUB_STANDARD) {
        if (pkt->payload_len >= 2 && pkt->payload[0] == 0x02 &&
            pkt->payload[1] == 0x01) {
            /* GetDeviceInfo -> Apple 0x05AC / CS46L05 EarPods 0x00E1 */
            static const uint8_t info[6] = {
                0x06, 0x02, 0x05, 0xAC, 0x00, 0xE1
            };
            if (s->mb_trace) {
                fprintf(stderr, "[nano7-cs46] GetDeviceInfo -> 05AC:00E1\n");
            }
            cs46_send_rx_data(s, MB_SUB_STANDARD, info, sizeof(info));
        } else if (pkt->payload_len >= 3 && pkt->payload[1] == 0x07) {
            s->cs46.configured = (pkt->payload[2] != 0);
            if (s->mb_trace) {
                fprintf(stderr, "[nano7-cs46] SetConfiguration(%u)\n",
                        pkt->payload[2]);
            }
        } else if (pkt->payload_len >= 3 && pkt->payload[1] == 0x1F) {
            s->cs46.powered = (pkt->payload[2] != 0);
            if (s->mb_trace) {
                fprintf(stderr, "[nano7-cs46] SetPower(%u)\n",
                        pkt->payload[2]);
            }
        }
        return;
    }

    if (pkt->sub == MB_SUB_VENDOR && pkt->payload_len >= 3) {
        uint8_t cmd = pkt->payload[1];
        uint8_t ep = pkt->payload[2];
        const uint8_t *data = pkt->payload + 3;
        size_t dlen = pkt->payload_len - 3;
        uint8_t op = cmd & 3u;
        uint8_t reg = cmd >> 2;

        if (op == 3u || dlen > 0) {
            cs46_log_write(s, ep, cmd, data, dlen);
            if (ep < 32 && reg < 64 && dlen >= 1) {
                s->cs46.regs[ep][reg] = data[0];
            }
            if (ep == 0x00 && cmd == 0x03 && dlen >= 1) {
                s->cs46.chip_cfg = data[0];
                if (data[0] == 0x00) {
                    fprintf(stderr, "[nano7-cs46] StartAudio (ep00=0x00, "
                            "vol ana=0x%02x dig=0x%02x, writes=%" PRIu64 ")\n",
                            s->cs46.hp_ana_vol[0], s->cs46.hp_dig_vol[0],
                            s->cs46.write_count);
                }
            } else if (ep == 0x0C && reg == 0x00 && dlen >= 2) {
                s->cs46.wake_cfg[0] = data[0];
                s->cs46.wake_cfg[1] = data[1];
            } else if (ep == 0x06 && cmd == 0x13 && dlen >= 2) {
                s->cs46.hp_ana_vol[0] = data[0];
                s->cs46.hp_ana_vol[1] = data[1];
                fprintf(stderr, "[nano7-cs46] t=%.3f s hp_ana_vol=0x%02x/0x%02x\n",
                        nano7_now_ns() / 1e9, data[0], data[1]);
            } else if (ep == 0x06 && cmd == 0x1B && dlen >= 2) {
                s->cs46.hp_dig_vol[0] = data[0];
                s->cs46.hp_dig_vol[1] = data[1];
            } else if (ep == 0x10 && (cmd == 0xFB || cmd == 0xFF)) {
                s->cs46.btn_irq_enabled = true;
            }
        } else if (op == 1u && dlen == 0) {
            uint8_t resp[8];
            size_t rlen = 4;

            resp[1] = (uint8_t)((cmd & 0xFCu) | 2u); /* e.g. 0x01->0x02, 0xF1->0xF2 */
            resp[2] = ep;
            if (ep == 0x0C && reg == 0x00) {
                resp[3] = s->cs46.wake_cfg[0];
                resp[4] = s->cs46.wake_cfg[1];
                rlen = 5;
            } else if (ep == 0x10 && reg == 0x3C) {
                resp[3] = s->cs46.btn_irq;
                s->cs46.btn_irq = 0; /* read-to-clear */
                rlen = 4;
            } else {
                resp[3] = (ep < 32 && reg < 64) ? s->cs46.regs[ep][reg] : 0;
                rlen = 4;
            }
            resp[0] = (uint8_t)rlen;
            cs46_send_rx_data(s, MB_SUB_VENDOR, resp, rlen);
        }
    }
}

static void mb_tx_byte(Nano7CodecState *s, uint8_t v)
{
    if (s->mb_tx_len < MB_TX_MAX_FRAME) {
        s->mb_tx_buf[s->mb_tx_len++] = v;
    } else {
        s->mb_tx_len = 0;
        return;
    }
    if (s->mb_tx_len >= 2) {
        unsigned need = (unsigned)s->mb_tx_buf[1] + MB_MIN_WIRE_LEN;

        if (need > MB_TX_MAX_FRAME) {
            s->mb_tx_len = 0;
            return;
        }
        if (s->mb_tx_len == need) {
            mb_packet pkt;
            uint8_t ack_seq = 0;
            int rc = mb_parse(s->mb_tx_buf, need, &pkt);

            s->mb_tx_len = 0;
            if (rc != MB_OK) {
                fprintf(stderr, "[nano7-mb] TX parse error %d (len=%u)\n",
                        rc, need);
                return;
            }
            if (mb_is_ack(s->mb_tx_buf, need, &ack_seq) == 1) {
                return; /* host ACKed our packet */
            }
            if ((pkt.flags & MB_FLAG_NIBBLE_MASK) == 0) {
                cs46_handle_packet(s, &pkt);
            }
        }
    }
}

void nano7_codec_mikeybus_lane(uint8_t lane_mux, bool earpods_present)
{
    Nano7CodecState *s = codec_singleton;
    bool a_mb, b_mb, want_up;

    if (!s) {
        return;
    }
    a_mb = (lane_mux & 0x08u) && ((lane_mux & 0x07u) == 3u);
    b_mb = (lane_mux & 0x80u) && (((lane_mux >> 4) & 0x07u) == 3u);
    want_up = earpods_present && (a_mb || b_mb);

    if (want_up && !s->mb_link_up) {
        s->mb_link_up = true;
        mb_rx_reset(s);
        cs46_reset(s);
        s->mb_irq_status |= MB_IRQ_LINK_UP;
        mb_irq_update(s);
        fprintf(stderr, "[nano7-mb] t=%.3f s MikeyBus link UP (lane=0x%02x)\n",
                nano7_now_ns() / 1e9, lane_mux);
    } else if (!want_up && s->mb_link_up) {
        s->mb_link_up = false;
        mb_rx_reset(s);
        s->mb_irq_status |= MB_IRQ_LINK_DOWN;
        mb_irq_update(s);
        fprintf(stderr, "[nano7-mb] t=%.3f s MikeyBus link DOWN (lane=0x%02x)\n",
                nano7_now_ns() / 1e9, lane_mux);
    }
}

void nano7_codec_earpods_button(uint8_t irq_bits)
{
    Nano7CodecState *s = codec_singleton;

    if (!s || !s->mb_link_up) {
        return;
    }
    s->cs46.btn_irq |= irq_bits;
    fprintf(stderr, "[nano7-cs46] t=%.3f s button inject bits=0x%02x\n",
            nano7_now_ns() / 1e9, irq_bits);
    if (s->cs46.btn_irq_enabled) {
        /* Unsolicited notification: rx[6]=0xF0, rx[7]=0x10, rx[8]=bits */
        uint8_t note[4] = { 0x04, 0xF0, 0x10, irq_bits };
        cs46_send_rx_data(s, MB_SUB_VENDOR, note, sizeof(note));
    }
}

static float cirrus_7bit_gain(uint8_t code)
{
    code &= 0x7fu;
    if (code == 0x40u) {
        return 0.0f; /* -90 dB hardware mute */
    }
    if (code == 0x00u) {
        return 1.0f; /* 0 dB full scale */
    }
    int db = (code >= 0x4eu) ? ((int)code - 128) : (-50 - 2 * (78 - (int)code));
    return powf(10.0f, (float)db / 20.0f);
}

void nano7_codec_output_gain(float *gain_l, float *gain_r)
{
    Nano7CodecState *s = codec_singleton;

    if (!s) {
        *gain_l = 1.0f;
        *gain_r = 1.0f;
        return;
    }
    if (s->mb_link_up) {
        *gain_l = (s->cs46.hp_dig_vol[0] == 0x19u) ? 0.0f
                  : cirrus_7bit_gain(s->cs46.hp_ana_vol[0]);
        *gain_r = (s->cs46.hp_dig_vol[1] == 0x19u) ? 0.0f
                  : cirrus_7bit_gain(s->cs46.hp_ana_vol[1]);
        return;
    }
    *gain_l = cirrus_7bit_gain(s->creg[0x0227]);
    *gain_r = cirrus_7bit_gain(s->creg[0x0228]);
}

static uint8_t codec_read(Nano7CodecState *s, uint16_t reg)
{
    switch (reg) {
    case CODEC_STATUS:
        return s->creg[reg] | 0x80;
    case MB_REG_FIFO_STAT:
        return s->mb_fifo_stat_latched;
    case MB_REG_TX_AVAIL:
        return s->mb_tx_latched_avail;
    case MB_REG_RX_COUNT:
        return s->mb_rx_latched_cnt;
    case MB_REG_RX_DATA:
        return mb_rx_pop(s);
    case MB_REG_IRQ_STAT: {
        uint8_t v = s->mb_irq_status;
        s->mb_irq_status = 0;
        mb_irq_update(s);
        return v;
    }
    default:
        return s->creg[reg];
    }
}

static void codec_write(Nano7CodecState *s, uint16_t reg, uint8_t v)
{
    s->creg[reg] = v;
    switch (reg) {
    case MB_REG_TX_LATCH:
        if (v & 1u) {
            unsigned free_sp = MB_TX_MAX_FRAME - s->mb_tx_len;
            if (free_sp == 0) {
                s->mb_fifo_stat_latched |= 0x02u;
                s->mb_tx_latched_avail = 0;
            } else {
                s->mb_fifo_stat_latched &= ~0x02u;
                s->mb_tx_latched_avail = (uint8_t)MIN(free_sp - 1u, 255u);
            }
        }
        break;
    case MB_REG_TX_DATA:
        mb_tx_byte(s, v);
        break;
    case MB_REG_RX_LATCH:
        if (v & 1u) {
            if (s->mb_rx_cnt == 0) {
                s->mb_fifo_stat_latched |= 0x01u;
                s->mb_rx_latched_cnt = 0;
            } else {
                s->mb_fifo_stat_latched &= ~0x01u;
                s->mb_rx_latched_cnt = (uint8_t)MIN(s->mb_rx_cnt - 1u, 255u);
            }
        }
        break;
    case MB_REG_BCAST_CTRL:
        if (v == 0x12u) {
            unsigned ch0 = ((unsigned)s->creg[0x408] << 8) | s->creg[0x409];
            unsigned ch1 = ((unsigned)s->creg[0x40b] << 8) | s->creg[0x40c];
            fprintf(stderr, "[nano7-mb] layout commit: ch0=%u ch1=%u "
                    "fmt=0x%02x/0x%02x\n", ch0, ch1,
                    s->creg[0x529], s->creg[0x52a]);
        }
        break;
    default:
        break;
    }
}

static void codec_log(Nano7CodecState *s, const char *what, uint16_t reg,
                      uint8_t v)
{
    if (s->log_lines++ < 64) {
        fprintf(stderr, "[nano7-codec] t=%.3f s %s 0x%04x %s 0x%02x\n",
                nano7_now_ns() / 1e9, what, reg,
                what[0] == 'R' ? "->" : "=", v);
    }
}

/* all TX bytes are in: act on the codec command, build the full-duplex RX */
static void codec_xfer(Nano7CodecState *s)
{
    uint8_t *t = s->tx;
    unsigned n = s->tx_want, i;

    memset(s->rx, 0, n);
    if (n >= 5 && (t[0] == 0x6c || t[0] == 0x6d)) {
        bool multi = t[0] == 0x6c && (t[2] & 0x80) && t[3];
        uint16_t reg = t[1] << 8 | (multi ? t[2] & 0x7f : t[2]);

        if (t[0] == 0x6d) {
            s->rx[4] = codec_read(s, reg);
            s->reads++;
            codec_log(s, "R", reg, s->rx[4]);
        } else if (multi) {
            for (i = 0; i <= t[3] && 4 + i < n; i++) {
                codec_write(s, (uint16_t)(reg + i), t[4 + i]);
                codec_log(s, "W", reg + i, t[4 + i]);
            }
            s->writes++;
        } else {
            codec_write(s, reg, t[4]);
            s->writes++;
            codec_log(s, "W", reg, t[4]);
        }
    }
    s->rx_len = n;
    s->rx_pos = 0;
}

static void ssp_xfer_done(void *opaque)
{
    Nano7CodecState *s = opaque;

    codec_xfer(s);
    s->busy = false;
    s->flags |= ST_DONE | ST_DONE2 | ST_RXDATA;
    ssp_update(s);
}

static uint64_t ssp_read(void *opaque, hwaddr off, unsigned size)
{
    Nano7CodecState *s = opaque;

    switch (off) {
    case 0x08:
        return s->flags | MIN(s->rx_len - s->rx_pos, 31u) << 11;
    case 0x20:
        return s->rx_pos < s->rx_len ? s->rx[s->rx_pos++] : 0;
    default:
        return s->regs[off / 4];
    }
}

static void ssp_write(void *opaque, hwaddr off, uint64_t value, unsigned size)
{
    Nano7CodecState *s = opaque;
    uint32_t v = value, old = s->regs[off / 4];

    switch (off) {
    case 0x00:
        if (v & 0xc) {                  /* flush FIFOs */
            s->rx_len = s->rx_pos = 0;
            if (!s->busy) {
                s->tx_len = 0;
            }
        }
        break;
    case 0x0c:
        if ((v & 2) && !s->busy) {      /* CS high: end polled xfer */
            s->tx_len = 0;
            s->rx_len = s->rx_pos = 0;
        }
        break;
    case 0x04:
        if ((v & 0x100) && !(old & 0x100) && !s->busy) {    /* START */
            s->tx_want = MIN(s->regs[0x4c / 4] ? s->regs[0x4c / 4] :
                             s->regs[0x34 / 4], SSP_MAX_XFER);
            s->tx_len = 0;
            s->busy = true;
            s->flags |= ST_TXREQ;
        }
        break;
    case 0x08:
        s->flags &= ~v;
        break;
    case 0x10:
        if (s->busy && s->tx_len < s->tx_want) {
            s->tx[s->tx_len++] = v;
            if (s->tx_len == s->tx_want) {
                s->flags &= ~ST_TXREQ;
                timer_mod_ns(s->xfer_timer,
                             qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                             SSP_XFER_NS);
            }
        } else if (!s->busy && !(s->regs[0x0c / 4] & 2) &&
                   s->tx_len < SSP_MAX_XFER) {
            /* Polled byte-by-byte SPI0 transfer (XNU N31Peripherals) */
            s->tx[s->tx_len++] = v;
            if (s->rx_len < s->tx_len) {
                s->rx[s->rx_len++] = 0;
            }
            if (s->tx_len == 5 && (s->tx[0] == 0x6c || s->tx[0] == 0x6d) &&
                !(s->tx[0] == 0x6c && (s->tx[2] & 0x80) && s->tx[3])) {
                s->tx_want = 5;
                codec_xfer(s);
                s->rx_pos = 4;
            }
        }
        break;
    }
    s->regs[off / 4] = v;
    ssp_update(s);
}

static const MemoryRegionOps ssp_ops = {
    .read = ssp_read,
    .write = ssp_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
    .impl = { .min_access_size = 4, .max_access_size = 4 },
};

static int codec_post_load(void *opaque, int version_id)
{
    ssp_update(opaque);
    return 0;
}

static const VMStateDescription vmstate_codec = {
    .name = "nano7-codec",
    .version_id = 1,
    .minimum_version_id = 1,
    .post_load = codec_post_load,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(regs, Nano7CodecState, SSP_SIZE / 4),
        VMSTATE_UINT32(flags, Nano7CodecState),
        VMSTATE_TIMER_PTR(xfer_timer, Nano7CodecState),
        VMSTATE_UINT8_ARRAY(tx, Nano7CodecState, SSP_MAX_XFER),
        VMSTATE_UINT8_ARRAY(rx, Nano7CodecState, SSP_MAX_XFER),
        VMSTATE_UINT32(tx_len, Nano7CodecState),
        VMSTATE_UINT32(tx_want, Nano7CodecState),
        VMSTATE_UINT32(rx_len, Nano7CodecState),
        VMSTATE_UINT32(rx_pos, Nano7CodecState),
        VMSTATE_BOOL(busy, Nano7CodecState),
        VMSTATE_BUFFER(creg, Nano7CodecState),
        VMSTATE_END_OF_LIST()
    }
};

void nano7_codec_attach(MemoryRegion *parent, hwaddr base, qemu_irq irq)
{
    Nano7CodecState *s = g_new0(Nano7CodecState, 1);
    const char *logpath;

    s->irq = irq;
    s->creg[0x0000] = 0x42;
    s->creg[0x0001] = 0x81;
    s->mb_fifo_stat_latched = 0x01; /* RX empty */
    s->mb_tx_latched_avail = 255;
    s->mb_trace = getenv("NANO7_MB_TRACE") != NULL;
    cs46_reset(s);
    if ((logpath = getenv("NANO7_CS46_LOG")) != NULL && *logpath) {
        s->cs46.log_fp = fopen(logpath, "w");
    }
    nano7_gpio_model_pin(NANO7_GPIO_CODEC_IRQ, 1); /* idle high */
    s->xfer_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, ssp_xfer_done, s);
    nano7_clock_track(s->xfer_timer, false);
    codec_singleton = s;
    vmstate_register_any(NULL, &vmstate_codec, s);
    memory_region_init_io(&s->mr, NULL, &ssp_ops, s, "nano7.spi0-codec",
                          SSP_SIZE);
    memory_region_add_subregion_overlap(parent, base, &s->mr, 0);
}
