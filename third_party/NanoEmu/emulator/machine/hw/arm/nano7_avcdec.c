/*
 * nano7_avcdec.c -- S5L8740 H.264 engine, high-level model (see nano7_avcdec.h).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "nano7_avcdec.h"
#include <stdlib.h>
#include <string.h>
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>

#define R(off) s->regs[(off) / 4]
#define ST_DONE   1u
#define ST_VLC    (1u << 1)          /* driver's name for bit 1 */
#define ST_MB     (1u << 2)

/* buffer table entry -> physical address */
static uint32_t slot_phys(AvcDec *s, uint32_t id)
{
    if (id > 102) return 0;
    return (R(0x1200 + 4 * id) & 0x3fffffu) << 10;
}

/* first_mb_in_slice: the first ue(v) after the one-byte NAL header */
static uint32_t first_mb(const uint8_t *p, uint32_t n)
{
    uint32_t pos = 8, zeros = 0, lz = 0;     /* bit position in the raw NAL; no EPB this early */
    (void)zeros;
    while (pos < n * 8 && !((p[pos >> 3] >> (7 - (pos & 7))) & 1)) { lz++; pos++; }
    if (lz > 24) return 0;
    pos++;
    uint32_t v = 0;
    for (uint32_t i = 0; i < lz && pos < n * 8; i++, pos++)
        v = (v << 1) | ((p[pos >> 3] >> (7 - (pos & 7))) & 1);
    return (1u << lz) - 1 + v;
}

static void set_irq(AvcDec *s, int level)
{
    s->irq_level = level;
    if (s->irq) s->irq(s->opaque, level);
}

/* copy the NAL the reader was just pointed at (header parsed by +0x1600) */
static void capture_nal(AvcDec *s)
{
    uint32_t a = (s->bits.page << 10) + s->bits.start, e = (s->bits.page << 10) + s->bits.end;
    uint32_t n = e > a ? e - a : 0;
    if (n > (8u << 20)) n = 0;
    if (n + 4 > s->nal_cap) {
        uint8_t *q = realloc(s->nal, n + 4);
        if (!q) { s->nal_len = 0; return; }
        s->nal = q; s->nal_cap = n + 4;
    }
    s->nal[0] = 0; s->nal[1] = 0; s->nal[2] = 0; s->nal[3] = 1;     /* Annex B start code */
    for (uint32_t i = 0; i < n; i++)
        if (!s->fetch || s->fetch(s->opaque, a + i, &s->nal[4 + i])) s->nal[4 + i] = 0;
    s->nal_len = n + 4;
    s->nal_type = n ? (s->nal[4] & 0x1f) : 0;
}

/*
 * The hardware writes a picture into its own buffers as it decodes it, in decode order.
 * libavcodec outputs pictures in display order, up to the reorder depth later, so the
 * model does not wait for output: get_buffer2 notes the buffer the decoder takes for the
 * picture, and once avcodec_send_packet has returned (single thread) that buffer holds every
 * slice decoded so far. Each slice is its own packet (AV_CODEC_FLAG2_CHUNKS), as each slice
 * is its own kick on the engine, and the picture is written after every slice, so after the
 * last slice of a picture the guest buffers hold all of it.
 */
static int get_buffer(AVCodecContext *ctx, AVFrame *f, int flags)
{
    AvcDec *s = ctx->opaque;
    int r = avcodec_default_get_buffer2(ctx, f, flags);
    if (r == 0 && s) s->cur = f;
    return r;
}

/* NV12 into the Y and C buffers named by +0x106c */
static void write_picture(AvcDec *s, AVFrame *f, uint32_t ids)
{
    uint32_t ya = slot_phys(s, ids & 0xff), ca = slot_phys(s, (ids >> 8) & 0xff);
    if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P) { s->errors++; return; }
    if (!ya || !ca || !s->store) { s->errors++; return; }
    uint32_t w = (uint32_t)f->width, h = (uint32_t)f->height;
    uint32_t W = (w + 15) & ~15u, H = (h + 15) & ~15u;
    uint8_t *row = calloc(1, W);
    if (!row) return;
    for (uint32_t y = 0; y < H; y++) {
        memset(row, 0, W);
        if (y < h) memcpy(row, f->data[0] + (size_t)y * f->linesize[0], w);
        s->store(s->opaque, ya + y * W, row, W);
    }
    for (uint32_t y = 0; y < H / 2; y++) {
        memset(row, 0, W);
        if (y < (h + 1) / 2)
            for (uint32_t x = 0; x < (w + 1) / 2; x++) {
                row[2 * x]     = f->data[1][(size_t)y * f->linesize[1] + x];
                row[2 * x + 1] = f->data[2][(size_t)y * f->linesize[2] + x];
            }
        s->store(s->opaque, ca + y * W, row, W);
    }
    free(row);
    s->written++;
}

/* SPS/PPS are kept and sent in front of the next slice, as one access unit */
static void keep_params(AvcDec *s)
{
    uint8_t *q = realloc(s->params_buf, s->params_len + s->nal_len);
    if (!q) return;
    memcpy(q + s->params_len, s->nal, s->nal_len);
    s->params_buf = q; s->params_len += s->nal_len;
}

static int send_slice(AvcDec *s, uint32_t ids, int first)
{
    AVPacket *pkt = s->pkt;
    AVFrame *f = s->frame;
    int err = 0;
    if (!s->codec || s->nal_len <= 4) return -1;
    av_packet_unref(pkt);
    if (av_new_packet(pkt, (int)(s->params_len + s->nal_len)) < 0) return -1;
    if (s->params_len) memcpy(pkt->data, s->params_buf, s->params_len);
    memcpy(pkt->data + s->params_len, s->nal, s->nal_len);
    s->params_len = 0;
    if (first) s->cur = NULL;                /* a new picture: get_buffer2 names its buffer */
    if (avcodec_send_packet(s->codec, pkt) < 0) err = -1;
    if (s->cur) write_picture(s, s->cur, ids);
    else err = -1;
    while (avcodec_receive_frame(s->codec, f) == 0)   /* display order: not needed, drop */
        av_frame_unref(f);
    return err;
}

/* +0x1000 = 1: decode the parsed slice into the buffers named by +0x106c */
static void kick(AvcDec *s)
{
    uint32_t st = ST_DONE;
    if (s->nal_type == 1 || s->nal_type == 5) {
        int first = !(s->nal_len > 5 && first_mb(s->nal + 4, s->nal_len - 4) != 0);
        if (first) s->pictures++; else s->multislice++;
        if (send_slice(s, R(0x106c) & 0xffff, first) < 0) { st |= ST_VLC; s->errors++; }
    }
    R(0x1074) = st;
    set_irq(s, 1);
}

int avcd_init(AvcDec *s, avcb_fetch_fn fetch, avcd_write_fn store, avcd_irq_fn irq, void *opaque)
{
    memset(s, 0, sizeof(*s));
    s->fetch = fetch; s->store = store; s->irq = irq; s->opaque = opaque;
    avcb_init(&s->bits, fetch, opaque);
    const AVCodec *c = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (!c) return -1;
    AVCodecContext *ctx = avcodec_alloc_context3(c);
    if (!ctx) return -1;
    ctx->thread_count = 1;                   /* the picture must be complete when send_packet returns */
    ctx->opaque = s;
    ctx->get_buffer2 = get_buffer;
    ctx->flags2 |= AV_CODEC_FLAG2_CHUNKS;    /* one slice per packet; the frame ends at its last MB */
    ctx->error_concealment = 0;              /* a picture is only partly decoded until its last slice */
    if (avcodec_open2(ctx, c, NULL) < 0) { avcodec_free_context(&ctx); return -1; }
    s->codec = ctx;
    s->pkt = av_packet_alloc();
    s->frame = av_frame_alloc();
    return (s->pkt && s->frame) ? 0 : -1;
}

void avcd_reset(AvcDec *s)
{
    memset(s->regs, 0, sizeof(s->regs));
    avcb_init(&s->bits, s->fetch, s->opaque);
    s->nal_len = 0; s->nal_type = 0; s->params_len = 0; s->cur = NULL;
    if (s->codec) avcodec_flush_buffers(s->codec);
    set_irq(s, 0);
}

void avcd_free(AvcDec *s)
{
    AVCodecContext *ctx = s->codec;
    AVPacket *pkt = s->pkt;
    AVFrame *f = s->frame;
    avcodec_free_context(&ctx);
    av_packet_free(&pkt);
    av_frame_free(&f);
    free(s->nal);
    free(s->params_buf);
    s->params_buf = NULL; s->params_len = 0;
    s->codec = NULL; s->pkt = NULL; s->frame = NULL; s->nal = NULL;
}

uint32_t avcd_read(AvcDec *s, uint32_t off)
{
    uint32_t v;
    off &= AVCD_SIZE - 4;
    if (avcb_read(&s->bits, off, &v)) return v;
    if (off == 0x1000) return 0;                 /* engine idle: the model finishes at once */
    return R(off);
}

void avcd_write(AvcDec *s, uint32_t off, uint32_t val)
{
    off &= AVCD_SIZE - 4;
    if (off == 0x1074) { R(0x1074) &= ~val; return; }           /* write back what was read */
    if (off == 0x10c0) { R(0x10c0) = val; if (val == 0) set_irq(s, 0); return; }
    if (off == 0x10b8) { R(0x10b8) = val & ~0x10u; return; }    /* model never flags malformed */
    R(off) = val;
    if (avcb_write(&s->bits, off, val)) {
        if (off == 0x1600 && (val & 0xfff) == 0x801) {
            capture_nal(s);
            if (s->nal_type == 7 || s->nal_type == 8) { s->params++; keep_params(s); }
        }
        return;
    }
    if (off == 0x1000 && (val & 1)) kick(s);
}
