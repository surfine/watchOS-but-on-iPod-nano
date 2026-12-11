#!/usr/bin/env python3
"""Fit Carousel's honeycomb warp table to the nano 7 screen (F-027, D-016).

Carousel (CSLWarpedHexLayout, watchOS 2.2.2) mmaps <Carousel.app>/small.warpcache: a header of
four int32 (width, height, 0, 0) and then width x height cells of three float32
(diameter, dx, dy).  It covers one quadrant: the cell at (x, y) is an icon whose unwarped centre
lies x, y screen pixels from the centre of the field; the icon is drawn with that diameter, moved
by (dx, dy), all in pixels.  Carousel indexes it with point * screen scale and divides the
answer by the screen scale.  Apple's table is for the 38 mm watch (272 x 340 px, scale 2): its
edge cells land on the screen edge (x + dx = 136, y + dy = 169) with diameter 0, and its centre
cell is 72 px (36 pt) for a lattice spaced 42 pt (84 px).

The nano 7 runs at scale 1 on 240 x 432, so Carousel read 42 pt of lattice as 42 px of the
watch table (21 watch points): every icon came out near the centre size, ~70 pt, and they
overlapped.  This writes a table for this screen from Apple's own:
  * zoom k = (our half width) / (watch half width in points): the honeycomb keeps the watch's
    proportions across the width.  Carousel's lattice cannot be scaled (hf1), so the table is
    indexed in watch points and its displacement carries the zoom: warped = k * Apple's;
  * the vertical falloff band is stretched by sy so the warp reaches the top and bottom edges of
    the taller screen; near the centre (dy ~ 0) positions and sizes are Apple's unchanged.
Lookups are bilinear in Apple's table.  The output stays in the local image only.

    python3 -I warpcache_fit.py SRC OUT [--width 240 --height 432]   (prints k)
"""
import argparse
import struct
import sys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("out")
    ap.add_argument("--width", type=float, default=240.0)
    ap.add_argument("--height", type=float, default=432.0)
    a = ap.parse_args()

    d = open(a.src, "rb").read()
    W, H, z0, z1 = struct.unpack("<4i", d[:16])
    if len(d) != 16 + 12 * W * H or z0 or z1:
        sys.exit("unexpected warpcache layout: %dx%d, %d bytes" % (W, H, len(d)))
    cells = struct.unpack("<%df" % (3 * W * H), d[16:])

    def cell(x, y):
        x = min(max(x, 0), W - 1); y = min(max(y, 0), H - 1)
        i = 3 * (y * W + x)
        return cells[i], cells[i + 1], cells[i + 2]

    def sample(fx, fy):  # bilinear, Apple pixel coordinates
        fx = min(max(fx, 0.0), W - 1.0); fy = min(max(fy, 0.0), H - 1.0)
        x0, y0 = int(fx), int(fy); tx, ty = fx - x0, fy - y0
        out = []
        c00, c10, c01, c11 = cell(x0, y0), cell(x0 + 1, y0), cell(x0, y0 + 1), cell(x0 + 1, y0 + 1)
        for j in range(3):
            top = c00[j] * (1 - tx) + c10[j] * tx
            bot = c01[j] * (1 - tx) + c11[j] * tx
            out.append(top * (1 - ty) + bot * ty)
        return out

    # watch half size in pixels, read from the table's own edge (136, 169 for small.warpcache)
    edge_x = max(x + cell(x, 0)[1] for x in range(W))
    edge_y = max(y + cell(0, y)[2] for y in range(H))
    scale = 2.0                                    # watch screen scale; ours is 1
    k = (a.width / 2) / (edge_x / scale)           # zoom: our points per watch point
    sy = (a.height / 2) / (k * edge_y / scale)     # extra vertical stretch of the falloff band
    # Carousel's lattice stays 42 pt apart (measured, hf1: scaling defaultPixelDiameter moves
    # nothing), so the table is indexed in watch points and carries the zoom itself:
    # warped = k * (Apple's warped point), with the vertical falloff stretched by sy.
    W2 = int(W / scale) + 1
    H2 = int(sy * H / scale) + 1

    out = bytearray(struct.pack("<4i", W2, H2, 0, 0))
    row = struct.Struct("<%df" % (3 * W2))
    for y in range(H2):
        vals = []
        fy = y / sy * scale                        # Apple pixel row
        for x in range(W2):
            D, dx, dy = sample(x * scale, fy)
            wx = k * (x + dx / scale)              # our warped offset, points
            wy = k * sy * (y / sy + dy / scale)
            vals += [D * k / scale, wx - x, wy - y]
        out += row.pack(*vals)
    open(a.out, "wb").write(out)
    print("k=%.4f sy=%.4f table %dx%d (watch edge %.1f x %.1f px)" % (k, sy, W2, H2, edge_x, edge_y))


if __name__ == "__main__":
    main()
