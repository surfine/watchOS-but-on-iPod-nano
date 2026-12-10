/* ng_png.c — minimal PNG/PPM writer. Portable C, zlib for the deflate stream. */
#include "ng_png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static void be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}

static int write_chunk(FILE *f, const char *type, const uint8_t *data, size_t len) {
    uint8_t hdr[8];
    be32(hdr, (uint32_t)len);
    memcpy(hdr + 4, type, 4);
    if (fwrite(hdr, 1, 8, f) != 8) return 1;
    if (len && fwrite(data, 1, len, f) != len) return 1;
    uint32_t crc = (uint32_t)crc32(0L, (const Bytef *)type, 4);
    if (len) crc = (uint32_t)crc32(crc, (const Bytef *)data, (uInt)len);
    uint8_t tail[4];
    be32(tail, crc);
    if (fwrite(tail, 1, 4, f) != 4) return 1;
    return 0;
}

int ng_write_png_rgba8(const char *path, const uint8_t *rgba, uint32_t width,
                       uint32_t height, int flip_rows) {
    if (!path || !rgba || !width || !height) return 1;
    const size_t row = (size_t)width * 4;
    size_t raw_len = 0;
    if (height > (SIZE_MAX - height) / (row + 1)) return 1;
    raw_len = (row + 1) * (size_t)height;

    uint8_t *raw = (uint8_t *)malloc(raw_len);
    if (!raw) return 1;
    for (uint32_t y = 0; y < height; y++) {
        uint8_t *dst = raw + (size_t)y * (row + 1);
        const uint32_t sy = flip_rows ? (height - 1 - y) : y;
        dst[0] = 0; /* filter type None: the evidence stays byte-identical */
        memcpy(dst + 1, rgba + (size_t)sy * row, row);
    }

    uLongf c_len = compressBound((uLong)raw_len);
    uint8_t *c = (uint8_t *)malloc(c_len);
    if (!c) { free(raw); return 1; }
    if (compress2(c, &c_len, raw, (uLong)raw_len, 9) != Z_OK) { free(raw); free(c); return 1; }

    FILE *f = fopen(path, "wb");
    if (!f) { free(raw); free(c); return 1; }
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    int bad = fwrite(sig, 1, 8, f) != 8;

    uint8_t ihdr[13];
    be32(ihdr, width);
    be32(ihdr + 4, height);
    ihdr[8] = 8;   /* bit depth   */
    ihdr[9] = 6;   /* RGBA8       */
    ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    bad |= write_chunk(f, "IHDR", ihdr, sizeof ihdr);
    bad |= write_chunk(f, "IDAT", c, c_len);
    bad |= write_chunk(f, "IEND", NULL, 0);
    if (fclose(f) != 0) bad = 1;
    free(raw); free(c);
    return bad ? 1 : 0;
}

int ng_write_ppm_rgb8(const char *path, const uint8_t *rgba, uint32_t width,
                      uint32_t height, int flip_rows) {
    if (!path || !rgba || !width || !height) return 1;
    FILE *f = fopen(path, "wb");
    if (!f) return 1;
    int bad = fprintf(f, "P6\n%u %u\n255\n", width, height) < 0;
    uint8_t *line = (uint8_t *)malloc((size_t)width * 3);
    if (!line) { fclose(f); return 1; }
    for (uint32_t y = 0; y < height; y++) {
        const uint32_t sy = flip_rows ? (height - 1 - y) : y;
        for (uint32_t x = 0; x < width; x++) {
            const uint8_t *p = rgba + ((size_t)sy * width + x) * 4;
            line[x * 3 + 0] = p[0];
            line[x * 3 + 1] = p[1];
            line[x * 3 + 2] = p[2];
        }
        if (fwrite(line, 1, (size_t)width * 3, f) != (size_t)width * 3) bad = 1;
    }
    free(line);
    if (fclose(f) != 0) bad = 1;
    return bad ? 1 : 0;
}
