#!/usr/bin/env python3
"""Build a 48x48 AmigaOS tool icon (.info) from an RGBA image.

The file holds a classic 4-colour DiskObject (OS 2.0-3.1 fallback) followed by
an OS 3.5+ ColorIcon (FORM ICON): 31 colours plus one transparent pen.
ColorIcon transparency is 1-bit, so source alpha is thresholded at 50%.

Usage: make_icon.py SOURCE.png OUT.info [--preview PREVIEW.png]
Needs Pillow and numpy.
"""
import argparse
import struct

import numpy as np
from PIL import Image

SIZE = 48
COLOURS = 31                    # plus pen 0, transparent
STACK = 262144
NO_POSITION = 0x80000000
WBTOOL = 3
# Standard Workbench pens used by the planar fallback: grey, black, white, blue.
WB_PENS = np.array([[170, 170, 170], [0, 0, 0], [255, 255, 255], [102, 136, 187]])


def load_scaled(path):
    """Crop to the opaque bounds and fit centred into SIZE x SIZE."""
    src = Image.open(path).convert("RGBA")
    bbox = src.getchannel("A").point(lambda a: 255 if a >= 128 else 0).getbbox()
    if bbox is None:
        raise SystemExit(f"{path}: no opaque pixels")
    src = src.crop(src.getchannel("A").getbbox())
    scale = SIZE / max(src.size)
    w, h = (max(1, round(side * scale)) for side in src.size)
    out = Image.new("RGBA", (SIZE, SIZE))
    out.paste(src.resize((w, h), Image.LANCZOS), ((SIZE - w) // 2, (SIZE - h) // 2))
    return np.array(out).reshape(-1, 4).astype(float)


def kmeans(x, k, seeds=8, iterations=60):
    """Deterministic k-means++ keeping the lowest-error seed."""
    k = min(k, len(np.unique(x, axis=0)))
    best = None
    for seed in range(seeds):
        rng = np.random.default_rng(seed)
        centres = x[[rng.integers(len(x))]]
        for _ in range(k - 1):
            d = ((x[:, None] - centres[None]) ** 2).sum(2).min(1)
            centres = np.vstack([centres, x[rng.choice(len(x), p=d / d.sum())]])
        for _ in range(iterations):
            label = ((x[:, None] - centres[None]) ** 2).sum(2).argmin(1)
            for j in range(k):
                if (label == j).any():
                    centres[j] = x[label == j].mean(0)
        error = ((x - centres[label]) ** 2).sum()
        if best is None or error < best[0]:
            best = (error, centres, label)
    return best[1], best[2]


def quantize(pixels):
    opaque = pixels[:, 3] >= 128
    centres, label = kmeans(pixels[opaque, :3], COLOURS)
    index = np.zeros(len(pixels), np.uint8)
    index[opaque] = label + 1
    palette = np.vstack([[0, 0, 0], centres.round()]).astype(np.uint8)
    return index, palette


def planar_image(index, palette):
    """Classic struct Image plus 2 bitplanes."""
    rgb = palette[index].astype(float)
    pen = ((rgb[:, None] - WB_PENS[None, 1:]) ** 2).sum(2).argmin(1) + 1
    pen[index == 0] = 0
    row_bytes = (SIZE + 15) // 16 * 2
    planes = bytearray()
    for plane in range(2):
        for row in pen.reshape(SIZE, SIZE):
            bits = np.packbits((row >> plane) & 1).tobytes()
            planes += bits.ljust(row_bytes, b"\0")
    header = struct.pack(">hhhhhIBBI", 0, 0, SIZE, SIZE, 2, 1, 3, 0, 0)
    return header + bytes(planes)


def chunk(name, data):
    return name + struct.pack(">I", len(data)) + data + b"\0" * (len(data) & 1)


def imag_chunk(index, palette):
    pal = palette.tobytes()
    # transparent pen, colours-1, flags (transparent | palette), image and
    # palette uncompressed, depth, image bytes-1, palette bytes-1
    header = struct.pack(">BBBBBBHH", 0, len(palette) - 1, 3, 0, 0, 5,
                         len(index) - 1, len(pal) - 1)
    return chunk(b"IMAG", header + index.tobytes() + pal)


def build(index, palette):
    # The selected state is the same artwork, brightened.
    selected = np.clip(palette * 1.3 + 20, 0, 255).astype(np.uint8)

    gadget = struct.pack(">IhhhhHHHIIIiIHI",
                         0, 0, 0, SIZE, SIZE,
                         0x0006,        # GADGIMAGE | GADGHIMAGE
                         0x0003,        # RELVERIFY | IMMEDIATE
                         0x0001,        # BOOLGADGET
                         1, 1,          # render, select render present
                         0, 0, 0, 0,
                         1)             # WB_DISKREVISION
    disk_object = (struct.pack(">HH", 0xE310, 1) + gadget +
                   struct.pack(">BBIIIIIIi", WBTOOL, 0, 0, 0,
                               NO_POSITION, NO_POSITION, 0, 0, STACK))
    assert len(disk_object) == 78

    face = struct.pack(">BBBBH", SIZE - 1, SIZE - 1, 1,   # frameless
                       0x11, len(palette) * 3 - 1)
    body = (b"ICON" + chunk(b"FACE", face) +
            imag_chunk(index, palette) + imag_chunk(index, selected))
    return (disk_object + planar_image(index, palette) +
            planar_image(index, selected) + chunk(b"FORM", body))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source")
    ap.add_argument("output")
    ap.add_argument("--preview")
    args = ap.parse_args()

    index, palette = quantize(load_scaled(args.source))
    with open(args.output, "wb") as f:
        f.write(build(index, palette))
    if args.preview:
        alpha = np.where(index == 0, 0, 255).astype(np.uint8)
        rgba = np.dstack([palette[index].reshape(SIZE, SIZE, 3),
                          alpha.reshape(SIZE, SIZE)])
        Image.fromarray(rgba).save(args.preview)


if __name__ == "__main__":
    main()
