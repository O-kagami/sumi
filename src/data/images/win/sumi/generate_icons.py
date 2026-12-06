#!/usr/bin/env python3
"""Generate Sumi's original Windows icons. Requires Pillow 12.2.0."""
# Sumi-specific artwork and code. See LICENSE-SUMI.md.

import argparse
from io import BytesIO
from pathlib import Path
import struct

from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
# 16 px at 100%, with separately rasterized frames through 400%.
MODE_SIZES = (16, 20, 24, 28, 32, 36, 40, 44, 48, 56, 64)
APP_SIZES = (*MODE_SIZES, 96, 128, 256)
ART_SIZE = 512


def curve(start, *segments):
    """Expand lines and cubic Béziers in the 64×64 coordinate system."""
    points = [start]
    for segment in segments:
        if len(segment) == 2:
            points.append(segment)
            continue
        x0, y0 = points[-1]
        x1, y1, x2, y2, x3, y3 = segment
        for step in range(1, 25):
            t = step / 24
            u = 1 - t
            points.append((
                u**3 * x0 + 3 * u**2 * t * x1 + 3 * u * t**2 * x2 + t**3 * x3,
                u**3 * y0 + 3 * u**2 * t * y1 + 3 * u * t**2 * y2 + t**3 * y3,
            ))
    return points


def pixels(points):
    return [(round(x * ART_SIZE / 64), round(y * ART_SIZE / 64)) for x, y in points]


def app_art():
    """A compact 3D keyboard with raised keys and a wide spacebar."""
    art = Image.new("RGBA", (ART_SIZE, ART_SIZE))
    draw = ImageDraw.Draw(art)

    def outline(left, top, right, bottom, cut_x, cut_y, lift=0):
        corners = (
            (left + cut_x, top), (right - cut_x, top),
            (right, top + cut_y), (right, bottom - cut_y),
            (right - cut_x, bottom), (left + cut_x, bottom),
            (left, bottom - cut_y), (left, top + cut_y),
        )
        # Project from the key deck's (u, v) plane into the icon. The front
        # edge is a little wider and lower than the back.
        return [(12 + 48 * u - (9 - 5 * u) * v,
                 12 + 7 * u + (25 + 5 * u) * v - lift)
                for u, v in corners]

    def paint(points, color):
        draw.polygon(pixels(points), fill=color)

    def extrude(face, depth, surface, front, side):
        lower = [(x, y + depth) for x, y in face]
        paint(lower, side)
        # The right wall, front bevel and front wall are visible below the deck.
        for i in range(2, 6):
            paint([face[i], face[i + 1], lower[i + 1], lower[i]],
                  front if i >= 4 else side)
        paint(face, surface)

    extrude(outline(0, 0, 1, 1, 0.055, 0.085), 6,
            "#718CAF", "#3B5378", "#263858")
    paint(outline(0.028, 0.035, 0.972, 0.949, 0.044, 0.077), "#202F4C")

    # Keep recognizable gaps at 16 px: two short rows and a long spacebar.
    rows = (
        (0.13, 0.30, ((0.090, 0.245), (0.300, 0.455), (0.510, 0.665),
                      (0.720, 0.875))),
        (0.39, 0.56, ((0.105, 0.260), (0.315, 0.470), (0.525, 0.680),
                      (0.735, 0.909))),
        (0.66, 0.832, ((0.103, 0.260), (0.315, 0.715), (0.770, 0.913))),
    )
    for top, bottom, keys in rows:
        for left, right in keys:
            spacebar = right - left > 0.3
            extrude(outline(left, top, right, bottom, 0.013, 0.026, lift=1.2),
                    1.9, "#8FDFF0" if spacebar else "#F0F4FC",
                    "#4C9EBA" if spacebar else "#9BAFCC",
                    "#3F81A4" if spacebar else "#7C96BC")
    return art


LATIN = (
    curve((13, 52), (32, 12), (51, 52)),
    curve((20, 38), (44, 38)),
)
HIRAGANA = (
    curve((13, 20), (49, 20)),
    curve((29, 10), (27, 23, 25, 40, 31, 49)),
    curve((43, 25), (40, 36, 32, 47, 23, 51), (14, 55, 9, 52, 10, 45),
          (11, 36, 22, 30, 34, 30), (44, 30, 54, 34, 54, 43),
          (54, 50, 48, 54, 41, 56)),
)
KATAKANA = (
    curve((11, 17), (49, 16), (53, 16, 55, 17, 53, 21),
          (49, 28, 44, 33, 38, 36)),
    curve((33, 26), (32, 40, 27, 49, 17, 54)),
)
CROSS = (curve((16, 16), (48, 48)), curve((48, 16), (16, 48)))
MODES = {
    "direct": LATIN,
    "hiragana": HIRAGANA,
    "katakana": KATAKANA,
    "half_latin": LATIN,
    "full_latin": LATIN,
    "half_katakana": KATAKANA,
    "disabled": CROSS,
}


def stroke(draw, points, width):
    points = pixels(points)
    width = round(width * ART_SIZE / 64)
    draw.line(points, fill=255, width=width, joint="curve")
    radius = width / 2
    for x, y in (points[0], points[-1]):
        draw.ellipse((x - radius, y - radius, x + radius, y + radius), fill=255)


def mode_art(name, private=False):
    """Prepare a single-channel silhouette for Windows theme recoloring."""
    mask = Image.new("L", (ART_SIZE, ART_SIZE))
    draw = ImageDraw.Draw(mask)
    half = name.startswith("half_")
    x_scale = 0.73 if half else 1.13 if name == "full_latin" else 1
    y_scale = 0.82 if half else 1
    scale = 0.77 if private else 1
    for path in MODES[name]:
        stroke(draw, [
            ((32 + (x - 32) * x_scale) * scale, y * y_scale * scale + 2)
            for x, y in path
        ], (6.25 if private else 5.75) * scale)
    if half:
        stroke(draw, [(23 * scale, 55 * scale + 2), (41 * scale, 55 * scale + 2)],
               4.5 * scale)
    if private:
        draw.polygon(pixels(curve(
            (52, 41), (61, 44), (61, 49), (61, 55, 57, 59, 52, 61),
            (47, 59, 43, 55, 43, 49), (43, 44),
        )), fill=255)
    art = Image.new("RGBA", mask.size, "white")
    art.putalpha(mask)
    return art


def png(image):
    data = BytesIO()
    image.save(data, format="PNG")
    return data.getvalue()


def dib(image):
    # 32-bit BGRA XOR + 1-bit AND, both bottom-up. Native TSF clients receive
    # the color and mask bitmaps through GetIconInfo.
    size = image.width
    flipped = image.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
    alpha = flipped.getchannel("A").point([255] + [0] * 255).convert(
        "1", dither=Image.Dither.NONE,
    ).tobytes()
    row_size = (size + 7) // 8
    stride = ((size + 31) // 32) * 4
    mask = b"".join(alpha[i:i + row_size].ljust(stride, b"\0")
                    for i in range(0, len(alpha), row_size))
    header = struct.pack("<IiiHHIIiiII", 40, size, 2 * size, 1, 32, 0,
                         0, 0, 0, 0, 0)
    return header + flipped.tobytes("raw", "BGRA") + mask


def render(art, size):
    return art.resize((size, size), Image.Resampling.LANCZOS)


def ico(art, sizes):
    directory = bytearray(struct.pack("<HHH", 0, 1, len(sizes)))
    offset = len(directory) + 16 * len(sizes)
    frames = []
    for size in sizes:
        image = render(art, size)
        frame = dib(image) if size <= 64 else png(image)
        directory += struct.pack("<BBBBHHII", size % 256, size % 256,
                                 0, 0, 1, 32, len(frame), offset)
        frames.append(frame)
        offset += len(frame)
    return bytes(directory) + b"".join(frames)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="Verify the checked-in artifacts without editing them.")
    args = parser.parse_args()
    brand = app_art()
    files = {"app.ico": ico(brand, APP_SIZES), "app.png": png(render(brand, 128))}
    for name in MODES:
        files[f"{name}.ico"] = ico(mode_art(name), MODE_SIZES)
        if name != "disabled":
            files[f"{name}_private.ico"] = ico(mode_art(name, private=True), MODE_SIZES)
    for name, data in files.items():
        file = HERE / name
        if args.check:
            if not file.is_file() or file.read_bytes() != data:
                parser.error(f"{file} differs; regenerate the icons")
        else:
            file.write_bytes(data)
    print(f"{'Verified' if args.check else 'Generated'} {len(files)} Sumi icon artifacts.")


if __name__ == "__main__":
    main()
