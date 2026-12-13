/*
 * nano7_adsp.c -- the media decode co-processor at 0x38500000 (VIC IRQ 18)
 * of the iPod nano 7G (S5L8747). The MeCCADecode thread (and XNU N31Adsp)
 * hands it compressed frames through an IRAM mailbox and reads PCM back.
 *
 * Protocol reference: the project's hardware notes (not in this repository)
 *   +0xc80  ID, must read 0x004e7309
 *   +0x104  port control (OR 0xf80 during init)
 *   +0x110/+0x114  port 4 command/state: 4 = stop -> state 7; run -> state 0
 *   +0x118  port 4 config commit (written 0 after mailbox setup)
 *   +0x15c/+0x160  port 4 FIFO drain (+0x160[3:0] = count, 0 when empty)
 *   +0x190/+0x194/+0x198  port 5 command/state/commit (same semantics)
 *   +0x100  input queue head: descriptor address | 1 or | 2 (memory tag),
 *           24-byte descriptor {next, len << 16 | 0xf80, src, -, out, out}
 *   +0x400/+0x404/+0x420..+0x45c  16-word command window
 *   +0x938..+0x97c  18 packed region map descriptors
 *   +0x984 / +0x988 / +0x99c job parameters, +0x98c = 1 start doorbell
 *   interrupt group 0: +0xa8c set-enable, +0xa90 clear-enable, +0xa94
 *           mask readback, +0xa98 pending (27 bits), +0xc48 ack (W1C low 15b);
 *           group 1 at +0xb0c..+0xb18, +0xc50 ack
 *   Mailbox in IRAM: commands 0x2203ff00 (h[0]=1 MP3, h[0]=7 AAC-LC with
 *           h[3]=rate_idx 0..11), status 0x2203ff28, PCM descriptor
 *           0x22038000, PCM output 0x22038100.
 *
 * Model (host-side decode, HLE):
 *   - MP3 (h[0]=1 or default): minimp3.h (CC0, github.com/lieff/minimp3)
 *   - AAC-LC (h[0]=7): host libavcodec AV_CODEC_ID_AAC (raw AU or ADTS)
 *   Every job write completes after 20 us of guest time and raises pending
 *   bit 2.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "nano7_adsp.h"
#include "nano7_clock.h"
#include "qemu/timer.h"
#include "exec/address-spaces.h"
#include "migration/vmstate.h"

#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>
#include <libavutil/samplefmt.h>

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#include "minimp3.h"

#define ADSP_SIZE       0x2000
#define ADSP_ID         0x004e7309
#define ADSP_JOB_NS     20000
#define PEND_DONE       (1u << 2)
#define PEND_MASK       0x07ffffffu

#define MBOX_CMD        0x2203ff00      /* command halfwords */
#define MBOX_STATUS     0x2203ff28      /* result halfwords */
#define MBOX_PCM_DESC   0x22038000
#define MBOX_PCM        0x22038100
#define FRAME_HALFWORDS (2048 * 2)      /* max frame (MP3 1152*2, AAC 2048*2) */
#define MP3_HALFWORDS   (1152 * 2)
#define IN_BUF          16384           /* compressed bytes awaiting decode */
#define DESC_CTRL_TAG   0xf80

#define ADSP_CODEC_MP3  1u
#define ADSP_CODEC_AAC  7u

static const unsigned aac_sample_rates[12] = {
    96000, 88200, 64000, 48000, 44100, 32000,
    24000, 22050, 16000, 12000, 11025, 8000
};

typedef struct Nano7AdspState {
    MemoryRegion mr;
    uint32_t regs[ADSP_SIZE / 4];
    uint32_t mask[2], pending[2];
    qemu_irq irq;
    QEMUTimer *job_timer;
    uint64_t jobs, frames;
    unsigned log_lines;
    uint32_t port_state;        /* +0x114 & 7 */
    uint32_t port5_state;       /* +0x194 & 7 */
    uint32_t win_ctrl;          /* +0x400 */
    /* host-side decoders (not migrated: reset on load) */
    uint16_t codec_cmd;         /* 1=MP3, 7=AAC */
    uint16_t aac_rate_idx;      /* 0..11 from MBOX_CMD h[3] */
    uint16_t aac_channels;      /* 1 or 2 (default 2) */
    mp3dec_t dec;
    AVCodecContext *aac_ctx;
    AVPacket *aac_pkt;
    AVFrame *aac_frame;
    uint8_t in[IN_BUF];
    unsigned in_len;
    bool silent, trace;        /* NANO7_ADSP_SILENT / NANO7_ADSP_TRACE */
    uint64_t decoded, starved, in_bytes;
    unsigned rate, channels;
} Nano7AdspState;

static Nano7AdspState *adsp_singleton;

static void adsp_update(Nano7AdspState *s)
{
    qemu_set_irq(s->irq, ((s->pending[0] & s->mask[0]) |
                          (s->pending[1] & s->mask[1])) != 0);
}

static void adsp_job_done(void *opaque)
{
    Nano7AdspState *s = opaque;

    s->pending[0] |= PEND_DONE;
    adsp_update(s);
}

static uint16_t adsp_iram_r16(hwaddr a)
{
    uint16_t le = 0;

    address_space_read(&address_space_memory, a, MEMTXATTRS_UNSPECIFIED,
                       &le, 2);
    return le16_to_cpu(le);
}

static void adsp_iram_w16(hwaddr a, uint16_t v)
{
    uint16_t le = cpu_to_le16(v);

    address_space_write(&address_space_memory, a, MEMTXATTRS_UNSPECIFIED,
                        &le, 2);
}

static void adsp_aac_close(Nano7AdspState *s)
{
    if (s->aac_ctx) {
        avcodec_free_context(&s->aac_ctx);
    }
    if (s->aac_pkt) {
        av_packet_free(&s->aac_pkt);
    }
    if (s->aac_frame) {
        av_frame_free(&s->aac_frame);
    }
}

static bool adsp_aac_open(Nano7AdspState *s, unsigned rate_idx, unsigned ch)
{
    const AVCodec *codec;
    uint16_t asc;

    adsp_aac_close(s);
    if (rate_idx >= ARRAY_SIZE(aac_sample_rates)) {
        rate_idx = 4; /* 44100 Hz default per adsp-p0-protocol.md */
    }
    if (ch != 1 && ch != 2) {
        ch = 2;
    }
    codec = avcodec_find_decoder(AV_CODEC_ID_AAC);
    if (!codec) {
        return false;
    }
    s->aac_ctx = avcodec_alloc_context3(codec);
    s->aac_pkt = av_packet_alloc();
    s->aac_frame = av_frame_alloc();
    if (!s->aac_ctx || !s->aac_pkt || !s->aac_frame) {
        adsp_aac_close(s);
        return false;
    }
    /* 2-byte AudioSpecificConfig for AAC-LC (AOT=2):
     * bits 15:11 = AOT(2), 10:7 = samplingFrequencyIndex, 6:3 = channelConfig */
    asc = (uint16_t)((2u << 11) | ((rate_idx & 0xfu) << 7) | ((ch & 0xfu) << 3));
    s->aac_ctx->extradata = av_mallocz(2 + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!s->aac_ctx->extradata) {
        adsp_aac_close(s);
        return false;
    }
    s->aac_ctx->extradata[0] = (uint8_t)(asc >> 8);
    s->aac_ctx->extradata[1] = (uint8_t)(asc & 0xffu);
    s->aac_ctx->extradata_size = 2;
    if (avcodec_open2(s->aac_ctx, codec, NULL) < 0) {
        adsp_aac_close(s);
        return false;
    }
    s->aac_rate_idx = rate_idx;
    s->aac_channels = ch;
    return true;
}

static void adsp_dec_reset(Nano7AdspState *s)
{
    mp3dec_init(&s->dec);
    adsp_aac_close(s);
    s->in_len = 0;
    s->codec_cmd = ADSP_CODEC_MP3;
    s->rate = 0;
    s->channels = 0;
}

static void adsp_latch_mailbox_config(Nano7AdspState *s)
{
    uint16_t cmd = adsp_iram_r16(MBOX_CMD);

    if (cmd == ADSP_CODEC_AAC) {
        uint16_t ridx = adsp_iram_r16(MBOX_CMD + 6); /* h[3] */
        uint16_t ch = adsp_iram_r16(MBOX_CMD + 4);   /* h[2], 0 -> default 2 */
        s->codec_cmd = ADSP_CODEC_AAC;
        adsp_aac_open(s, ridx, ch ? ch : 2);
        fprintf(stderr, "[nano7-adsp] config AAC-LC rate_idx=%u (%u Hz) ch=%u\n",
                s->aac_rate_idx,
                s->aac_rate_idx < 12 ? aac_sample_rates[s->aac_rate_idx] : 0,
                s->aac_channels);
    } else {
        s->codec_cmd = ADSP_CODEC_MP3;
    }
}

/* result: n halfwords of PCM at MBOX_PCM (0 with err 2 = need more input) */
static void adsp_result(Nano7AdspState *s, const int16_t *pcm, unsigned n,
                        uint16_t err)
{
    if (n > FRAME_HALFWORDS) {
        n = FRAME_HALFWORDS;
    }
    if (n) {
        uint16_t le[FRAME_HALFWORDS];
        unsigned i;

        for (i = 0; i < n; i++) {
            le[i] = cpu_to_le16(pcm[i]);
        }
        address_space_write(&address_space_memory, MBOX_PCM,
                            MEMTXATTRS_UNSPECIFIED, le, n * 2);
    }
    adsp_iram_w16(MBOX_PCM_DESC + 2, 1);                /* single buffer */
    adsp_iram_w16(MBOX_PCM_DESC + 4, FRAME_HALFWORDS);  /* capacity */
    adsp_iram_w16(MBOX_PCM_DESC + 0xa, n != 0);         /* entry 0 ready */
    adsp_iram_w16(MBOX_PCM_DESC + 0xc, n);
    adsp_iram_w16(MBOX_STATUS, 1);                      /* valid */
    adsp_iram_w16(MBOX_STATUS + 2, err);
}

/* append the queued input descriptor's bytes to the decoder buffer */
static bool adsp_take_input(Nano7AdspState *s)
{
    uint32_t head = s->regs[0x100 / 4], w[3], src, len;

    if (!(head & 3)) {                          /* accept | 1 or | 2 tag */
        return false;
    }
    s->regs[0x100 / 4] = 0;                     /* consumed */
    address_space_read(&address_space_memory, head & 0x7ffffffc,
                       MEMTXATTRS_UNSPECIFIED, w, sizeof(w));
    if ((le32_to_cpu(w[1]) & 0xffff) != DESC_CTRL_TAG) {
        return false;
    }
    len = le32_to_cpu(w[1]) >> 16;
    src = le32_to_cpu(w[2]) & 0x7fffffff;
    if (len > IN_BUF - s->in_len) {             /* resync on overflow */
        s->in_len = 0;
        len = MIN(len, IN_BUF);
    }
    address_space_read(&address_space_memory, src, MEMTXATTRS_UNSPECIFIED,
                       s->in + s->in_len, len);
    s->in_len += len;
    s->in_bytes += len;
    return true;
}

static int16_t float_to_s16(float f)
{
    int32_t v = (int32_t)lrintf(f * 32768.0f);

    if (v > 32767) {
        return 32767;
    }
    if (v < -32768) {
        return -32768;
    }
    return (int16_t)v;
}

static void adsp_frame_aac(Nano7AdspState *s)
{
    int16_t pcm[FRAME_HALFWORDS];
    unsigned out_hw = 0;

    if (!s->aac_ctx && !adsp_aac_open(s, s->aac_rate_idx, s->aac_channels)) {
        s->starved++;
        adsp_result(s, NULL, 0, 2);
        return;
    }
    av_packet_unref(s->aac_pkt);
    s->aac_pkt->data = s->in;
    s->aac_pkt->size = (int)s->in_len;
    if (avcodec_send_packet(s->aac_ctx, s->aac_pkt) < 0) {
        s->in_len = 0;
        s->starved++;
        adsp_result(s, NULL, 0, 2);
        return;
    }
    s->in_len = 0;
    if (avcodec_receive_frame(s->aac_ctx, s->aac_frame) < 0) {
        s->starved++;
        adsp_result(s, NULL, 0, 2);
        return;
    }
    int nb = s->aac_frame->nb_samples;
    int ch = s->aac_frame->ch_layout.nb_channels;
    if (ch <= 0) {
        ch = s->aac_channels;
    }
    if ((unsigned)(nb * ch) > FRAME_HALFWORDS) {
        nb = FRAME_HALFWORDS / ch;
    }
    if (s->aac_frame->format == AV_SAMPLE_FMT_FLTP) {
        for (int i = 0; i < nb; i++) {
            for (int c = 0; c < ch; c++) {
                const float *plane = (const float *)s->aac_frame->extended_data[c];
                pcm[out_hw++] = float_to_s16(plane[i]);
            }
        }
    } else if (s->aac_frame->format == AV_SAMPLE_FMT_S16) {
        memcpy(pcm, s->aac_frame->data[0], (size_t)nb * ch * 2);
        out_hw = (unsigned)(nb * ch);
    } else if (s->aac_frame->format == AV_SAMPLE_FMT_S16P) {
        for (int i = 0; i < nb; i++) {
            for (int c = 0; c < ch; c++) {
                const int16_t *plane = (const int16_t *)s->aac_frame->extended_data[c];
                pcm[out_hw++] = plane[i];
            }
        }
    }
    if (s->aac_frame->sample_rate != (int)s->rate || ch != (int)s->channels) {
        s->rate = s->aac_frame->sample_rate;
        s->channels = ch;
        fprintf(stderr, "[nano7-adsp] AAC %d Hz, %d ch, %d samples/frame\n",
                s->aac_frame->sample_rate, ch, nb);
    }
    av_frame_unref(s->aac_frame);
    s->decoded++;
    adsp_result(s, pcm, out_hw, 0);
}

/* frame doorbell: decode the queued frame (or return silence) */
static void adsp_frame(Nano7AdspState *s)
{
    static const int16_t zeros[MP3_HALFWORDS];
    int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    mp3dec_frame_info_t info;
    int samples;

    s->frames++;
    if (!adsp_take_input(s) || s->silent) {
        adsp_result(s, zeros, MP3_HALFWORDS, 0);
        return;
    }
    if (s->codec_cmd == ADSP_CODEC_AAC) {
        adsp_frame_aac(s);
        return;
    }
    samples = mp3dec_decode_frame(&s->dec, s->in, s->in_len, pcm, &info);
    if (info.frame_bytes > 0) {
        s->in_len -= MIN((unsigned)info.frame_bytes, s->in_len);
        memmove(s->in, s->in + info.frame_bytes, s->in_len);
    }
    if (samples <= 0) {                 /* syncing / bit reservoir / ID3 */
        s->starved++;
        adsp_result(s, NULL, 0, 2);
        return;
    }
    if (info.hz != (int)s->rate || info.channels != (int)s->channels) {
        s->rate = info.hz;
        s->channels = info.channels;
        fprintf(stderr, "[nano7-adsp] MP3 %d Hz, %d ch, %d kbps\n",
                info.hz, info.channels, info.bitrate_kbps);
    }
    s->decoded++;
    adsp_result(s, pcm, samples * info.channels, 0);
}

static void adsp_job(Nano7AdspState *s, hwaddr off, uint32_t v)
{
    s->jobs++;
    if (s->log_lines < 16) {
        s->log_lines++;
        fprintf(stderr, "[nano7-adsp] t=%.3f s job #%" PRIu64 " (+0x%03x = "
                "0x%x)\n", nano7_now_ns() / 1e9, s->jobs, (unsigned)off, v);
    }
    nano7_timer_mod(s->job_timer, nano7_now_ns() + ADSP_JOB_NS);
}

static uint64_t adsp_read(void *opaque, hwaddr off, unsigned size)
{
    Nano7AdspState *s = opaque;

    switch (off) {
    case 0xc80:
        return ADSP_ID;
    case 0x114:
        return s->port_state;
    case 0x160:
        return 0;                       /* port 4 FIFO empty */
    case 0x194:
        return s->port5_state;
    case 0x400:
        return s->win_ctrl;
    case 0x404:
        return 0;                       /* window status: no error (bit8=0) */
    case 0xa94:
        return s->mask[0];
    case 0xa98:
        return s->pending[0];
    case 0xb14:
        return s->mask[1];
    case 0xb18:
        return s->pending[1];
    default:
        return s->regs[off / 4];
    }
}

static void adsp_write(void *opaque, hwaddr off, uint64_t value,
                       unsigned size)
{
    Nano7AdspState *s = opaque;
    uint32_t v = value;

    if (s->trace && s->frames < 4) {    /* first frames' register writes */
        fprintf(stderr, "[nano7-adsp] t=%.6f W +0x%03x = 0x%08x\n",
                nano7_now_ns() / 1e9, (unsigned)off, v);
    }
    switch (off) {
    case 0xa8c:
        s->mask[0] |= v & PEND_MASK;
        break;
    case 0xa90:
        s->mask[0] &= ~v;
        break;
    case 0xb0c:
        s->mask[1] |= v & PEND_MASK;
        break;
    case 0xb10:
        s->mask[1] &= ~v;
        break;
    case 0xc48:
        s->pending[0] &= ~(v & 0x7fffu);
        break;
    case 0xc50:
        s->pending[1] &= ~(v & 0x7fffu);
        break;
    case 0x110:                         /* port 4 command: 4 = stop */
        s->port_state = v == 4 ? 7 : 0;
        if (v == 4) {
            adsp_dec_reset(s);
        }
        break;
    case 0x118:                         /* port 4 config commit */
        if (v == 0) {
            adsp_latch_mailbox_config(s);
        }
        break;
    case 0x190:                         /* port 5 command */
        s->port5_state = v == 4 ? 7 : 0;
        break;
    case 0x400:                         /* command window open/close */
        s->win_ctrl = v & 3u;
        break;
    case 0x984:                         /* config job: new stream */
        adsp_dec_reset(s);
        adsp_job(s, off, v);
        break;
    case 0x98c:
        if (v & 1) {
            adsp_frame(s);
            adsp_job(s, off, v);
        }
        break;
    }
    s->regs[off / 4] = v;
    adsp_update(s);
}

static const MemoryRegionOps adsp_ops = {
    .read = adsp_read,
    .write = adsp_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
    .impl = { .min_access_size = 4, .max_access_size = 4 },
};

static void adsp_summary(void)
{
    if (adsp_singleton && adsp_singleton->jobs) {
        Nano7AdspState *s = adsp_singleton;

        fprintf(stderr, "[nano7-adsp] summary: %" PRIu64 " jobs, %" PRIu64
                " frame doorbells: %" PRIu64 " frames decoded from %"
                PRIu64 " input bytes, %" PRIu64 " need-more-input%s\n",
                s->jobs, s->frames, s->decoded, s->in_bytes, s->starved,
                s->silent ? " (NANO7_ADSP_SILENT)" : "");
    }
}

static int adsp_post_load(void *opaque, int version_id)
{
    adsp_dec_reset(opaque);
    adsp_update(opaque);
    return 0;
}

static const VMStateDescription vmstate_adsp = {
    .name = "nano7-adsp",
    .version_id = 1,
    .minimum_version_id = 1,
    .post_load = adsp_post_load,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(regs, Nano7AdspState, ADSP_SIZE / 4),
        VMSTATE_UINT32_ARRAY(mask, Nano7AdspState, 2),
        VMSTATE_UINT32_ARRAY(pending, Nano7AdspState, 2),
        VMSTATE_TIMER_PTR(job_timer, Nano7AdspState),
        VMSTATE_UINT64(jobs, Nano7AdspState),
        VMSTATE_UINT64(frames, Nano7AdspState),
        VMSTATE_UINT32(port_state, Nano7AdspState),
        VMSTATE_END_OF_LIST()
    }
};

void nano7_adsp_attach(MemoryRegion *parent, hwaddr base, qemu_irq irq)
{
    Nano7AdspState *s = g_new0(Nano7AdspState, 1);

    s->irq = irq;
    s->silent = getenv("NANO7_ADSP_SILENT") != NULL;
    s->trace = getenv("NANO7_ADSP_TRACE") != NULL;
    adsp_dec_reset(s);
    s->job_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, adsp_job_done, s);
    nano7_clock_track(s->job_timer, true);
    adsp_singleton = s;
    atexit(adsp_summary);
    vmstate_register_any(NULL, &vmstate_adsp, s);
    memory_region_init_io(&s->mr, NULL, &adsp_ops, s, "nano7.adsp",
                          ADSP_SIZE);
    memory_region_add_subregion_overlap(parent, base, &s->mr, 0);
}
