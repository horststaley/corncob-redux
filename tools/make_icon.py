#!/usr/bin/env python3
"""Draws Corncob Redux's app icon: a corncob plane with leaf wings and a propeller, in a blue sky.

The icon is original work made for the fork, drawn here at 1024 px on the macOS rounded-square grid; it takes nothing
from the game's assets. The iOS build's icon is the same picture without the frame: the sky square alone, opaque and
filling the image, since iOS rounds an icon's corners itself and refuses one that can be seen through. assets/icon
holds the files the builds use, and assets/icon/provenance.json lists them.
Needs Pillow 11.2 or later: earlier versions draw some pixels differently. Run from the repository root:

    python3 tools/make_icon.py OUTPUT_DIR   # writes every file into OUTPUT_DIR
    python3 tools/make_icon.py --check      # checks that assets/icon's files hold, pixel for pixel, what this draws

PNG bytes depend on the zlib Pillow was built with, so a regenerated file can differ in its bytes and still match.
"""
import io
import math
import pathlib
import struct
import sys
from PIL import Image, ImageDraw, ImageFilter

PNG_SIZES = (16, 32, 48, 64, 128, 256, 512)       # The Linux hicolor sizes, beside the 1024 px master.
ICO_SIZES = (16, 24, 32, 48, 64, 128, 256)
# Corncob.icns's entries in iconutil's order, by the pixel size each holds: ic04 and ic05 are run-length encoded ARGB,
# the rest PNG.
ICNS_SIZES = {b"ic12": 64, b"ic07": 128, b"ic13": 256, b"ic08": 256, b"ic04": 16, b"ic14": 512, b"ic09": 512,
              b"ic05": 32, b"ic10": 1024, b"ic11": 32}

K = 4
N = 1024 * K
def s(v): return int(round(v * K))
def pts(seq): return [(s(x), s(y)) for x, y in seq]
def layer(): return Image.new("RGBA", (N, N), (0, 0, 0, 0))

BOX = (s(100), s(100), s(924), s(924))                # The rounded square the picture fills, on the macOS grid.

def frame(scene):
    canvas = layer()
    box = BOX; radius = s(185)
    mask = Image.new("L", (N, N), 0)
    ImageDraw.Draw(mask).rounded_rectangle(box, radius, fill=255)
    shadow = layer()
    ImageDraw.Draw(shadow).rounded_rectangle((box[0], box[1] + s(12), box[2], box[3] + s(12)), radius, fill=(0, 0, 0, 110))
    canvas.alpha_composite(shadow.filter(ImageFilter.GaussianBlur(s(14))))
    clipped = layer(); clipped.paste(scene, (0, 0), mask)
    canvas.alpha_composite(clipped)
    return canvas.resize((1024, 1024), Image.LANCZOS)

def vgradient(d, y0, y1, top, bottom):
    for y in range(s(y0), s(y1)):
        t = (y - s(y0)) / max(1, s(y1) - s(y0))
        d.line([(0, y), (N, y)], fill=tuple(round(a + (b - a) * t) for a, b in zip(top, bottom)))

def leaf(base, tip, width, bend):
    (bx, by), (tx, ty) = base, tip
    mx, my = (bx + tx) / 2, (by + ty) / 2
    dx, dy = tx - bx, ty - by; length = math.hypot(dx, dy); nx, ny = -dy / length, dx / length
    cx, cy = mx + nx * bend, my + ny * bend
    left, right = [], []
    for i in range(41):
        t = i / 40
        x = (1 - t) ** 2 * bx + 2 * (1 - t) * t * cx + t * t * tx
        y = (1 - t) ** 2 * by + 2 * (1 - t) * t * cy + t * t * ty
        w = width * math.sin(math.pi * min(t * 1.15, 1)) ** 0.7 * (1 - 0.35 * t)
        left.append((x + nx * w, y + ny * w)); right.append((x - nx * w, y - ny * w))
    return left + right[::-1]

def picture():
    """Draws the sky and the plane, unframed, at K times the icon's size."""
    scene = Image.new("RGBA", (N, N), (0, 0, 0, 255)); d = ImageDraw.Draw(scene)
    vgradient(d, 100, 924, (64, 150, 250), (200, 232, 255))
    clouds = layer(); cl = ImageDraw.Draw(clouds)
    for cx0, cy0, sc in [(250, 760, 1.0), (760, 250, 0.7), (820, 820, 0.6)]:
        for dx, dy, r in [(-60, 10, 55), (0, -15, 70), (65, 5, 55), (20, 25, 50)]:
            cl.ellipse(pts([(cx0 + dx * sc - r * sc, cy0 + dy * sc - r * sc), (cx0 + dx * sc + r * sc, cy0 + dy * sc + r * sc)]), fill=(255, 255, 255, 200))
    scene.alpha_composite(clouds.filter(ImageFilter.GaussianBlur(s(2))))
    plane = layer(); p = ImageDraw.Draw(plane)
    cx, cy = 500, 520
    def P(seq): return pts([(cx + x, cy + y) for x, y in seq])
    green, green_dark, green_light = (84, 168, 50), (52, 118, 30), (140, 205, 90)
    p.polygon(P(leaf((-40, -40), (-150, -330), 70, 40)), fill=green_dark)                  # far wing
    for tip, w in [((-400, -120), 40), ((-420, 10), 44), ((-380, 120), 38)]:               # husk tail
        p.polygon(P(leaf((-210, 0), tip, w, 20)), fill=green_dark if tip[1] < 0 else green)
    p.rounded_rectangle(P([(-290, -26), (-220, 26)]), s(14), fill=(150, 120, 60))          # stem
    body = layer(); bd = ImageDraw.Draw(body)
    bd.ellipse(P([(-260, -100), (240, 100)]), fill=(226, 166, 20))
    kern = layer(); kd = ImageDraw.Draw(kern)
    for row, y in enumerate(range(-110, 111, 34)):
        off = 18 if row % 2 else 0
        for x in range(-280 + off, 260, 36):
            shade = 1 - 0.25 * (y + 110) / 220
            kd.rounded_rectangle(P([(x + 3, y + 3), (x + 33, y + 31)]), s(11), fill=tuple(min(255, round(v * shade)) for v in (255, 216, 74)))
    m = Image.new("L", (N, N), 0); ImageDraw.Draw(m).ellipse(P([(-252, -92), (232, 92)]), fill=255)
    body.paste(kern, (0, 0), Image.composite(kern.getchannel("A"), Image.new("L", (N, N), 0), m))
    plane.alpha_composite(body)
    p.chord(P([(60, -150), (180, -50)]), 180, 360, fill=(22, 186, 186))                     # canopy
    p.polygon(P([(232, -36), (278, 0), (232, 36)]), fill=(120, 120, 120))                   # spinner
    p.polygon(P(leaf((-20, 50), (-60, 360), 80, -50)), fill=green)                          # near wing
    p.line(P([(-24, 60), (-56, 330)]), fill=green_light, width=s(6))
    disc = layer(); q = ImageDraw.Draw(disc)
    q.ellipse(P([(238, -175), (270, 175)]), fill=(242, 236, 196, 60), outline=(232, 200, 92, 230), width=s(8))
    plane.alpha_composite(disc)
    vapour = layer(); v = ImageDraw.Draw(vapour)
    for tip in [(-150, -330), (-60, 360)]:
        for i, (w, a) in enumerate([(12, 170), (20, 100), (30, 50)]):
            x0, y0 = cx + tip[0] - i * 34, cy + tip[1]
            v.ellipse((s(x0 - w), s(y0 - w * 0.5), s(x0 + w), s(y0 + w * 0.5)), fill=(255, 255, 255, a))
    plane.alpha_composite(vapour.filter(ImageFilter.GaussianBlur(s(3))))
    scene.alpha_composite(plane.rotate(24, resample=Image.BICUBIC, center=(s(cx), s(cy))))
    return scene

def corncob_icon():
    """Draws the desktop icon: the picture in its rounded square, with a shadow, on a transparent margin."""
    return frame(picture())

def ios_icon():
    """Draws the iOS icon: the picture's square alone at 1024 px, with no transparency."""
    return picture().crop(BOX).resize((1024, 1024), Image.LANCZOS).convert("RGB")

def sized(master, size):
    return master if size == master.width else master.resize((size, size), Image.LANCZOS)

def pack_argb(image):
    """Encodes an icns ARGB entry: alpha, red, green and blue in turn, each run-length encoded."""
    data = bytearray(b"ARGB")
    r, g, b, a = image.split()
    for values in (channel.tobytes() for channel in (a, r, g, b)):
        i = 0
        while i < len(values):
            run = 1
            while i + run < len(values) and run < 130 and values[i + run] == values[i]: run += 1
            if run >= 3:
                data += bytes([0x80 + run - 3, values[i]]); i += run
                continue
            start = i
            while i < len(values) and i - start < 128 and values[i:i + 3] != bytes([values[i]]) * 3: i += 1
            data += bytes([i - start - 1]) + values[start:i]
    return bytes(data)

def png(image):
    stream = io.BytesIO(); image.save(stream, "PNG")
    return stream.getvalue()

def write(master, ios, out):
    out.mkdir(parents=True, exist_ok=True)
    ios.save(out / "corncob-icon-ios-1024.png")
    master.save(out / "corncob-icon-1024.png")
    for size in PNG_SIZES: sized(master, size).save(out / f"corncob-icon-{size}.png")
    master.save(out / "corncob.ico", sizes=[(size, size) for size in ICO_SIZES])
    entries = b""
    for kind, size in ICNS_SIZES.items():
        body = (pack_argb if kind in (b"ic04", b"ic05") else png)(sized(master, size))
        entries += kind + struct.pack(">I", 8 + len(body)) + body
    (out / "Corncob.icns").write_bytes(b"icns" + struct.pack(">I", 8 + len(entries)) + entries)

def unpack_argb(data, size):
    """Decodes an icns ARGB entry, as pack_argb encodes it."""
    channels, i = [], 4
    for _ in range(4):
        channel = bytearray()
        while len(channel) < size * size:
            count = data[i]; i += 1
            if count < 0x80: channel += data[i:i + count + 1]; i += count + 1
            else: channel += bytes([data[i]]) * (count - 0x80 + 3); i += 1
        channels.append(Image.frombytes("L", (size, size), bytes(channel[:size * size])))
    a, r, g, b = channels
    return Image.merge("RGBA", (r, g, b, a))

def icns_frames(path):
    data, i = path.read_bytes(), 8
    while i < len(data):
        kind, length = struct.unpack(">4sI", data[i:i + 8])
        body = data[i + 8:i + length]; i += length
        if kind not in ICNS_SIZES: continue
        size = ICNS_SIZES[kind]
        image = unpack_argb(body, size) if body.startswith(b"ARGB") else Image.open(io.BytesIO(body))
        yield kind.decode(), size, image

def ico_frames(path):
    icon = Image.open(path)
    for size in sorted(icon.info["sizes"]):
        icon.size = size; icon.load()
        yield size[0], icon.copy()

def check(master, ios, folder):
    shipped = Image.open(folder / "corncob-icon-ios-1024.png")
    problems = [] if shipped.mode == "RGB" and shipped.tobytes() == ios.tobytes() else ["differs: corncob-icon-ios-1024.png"]
    frames = [(f"corncob-icon-{size}.png", size, Image.open(folder / f"corncob-icon-{size}.png")) for size in (*PNG_SIZES, 1024)]
    ico = list(ico_frames(folder / "corncob.ico"))
    icns = list(icns_frames(folder / "Corncob.icns"))
    frames += [(f"corncob.ico {size} px", size, image) for size, image in ico]
    frames += [(f"Corncob.icns {kind}", size, image) for kind, size, image in icns]
    problems += [f"differs: {name}" for name, size, image in frames
                if image.size != (size, size) or image.convert("RGBA").tobytes() != sized(master, size).tobytes()]
    if sorted(size for size, _ in ico) != sorted(ICO_SIZES): problems.append("corncob.ico's sizes differ")
    if [kind for kind, _, _ in icns] != [kind.decode() for kind in ICNS_SIZES]: problems.append("Corncob.icns's entries differ")
    for problem in problems: print(problem)
    print(f"{len(frames) + 1} images checked, {len(problems)} problems")
    return not problems

if __name__ == "__main__":
    if len(sys.argv) != 2: sys.exit(__doc__)
    if sys.argv[1] == "--check": sys.exit(0 if check(corncob_icon(), ios_icon(), pathlib.Path("assets/icon")) else 1)
    write(corncob_icon(), ios_icon(), pathlib.Path(sys.argv[1]))
