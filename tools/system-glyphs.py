#!/usr/bin/env python3
"""Draws the ROM system icons of the tab rail into source/ui/tab_glyphs/systems_glyph.cpp.

    python3 -I tools/system-glyphs.py [preview.png]      needs Pillow

Each icon is 96x96 white with alpha, like the other glyphs, drawn at 8x and scaled down.
The shapes are our own simplified controllers, cartridges and handhelds.
"""
import io
import pathlib
import sys

from PIL import Image, ImageDraw

S = 8
OUT = pathlib.Path(__file__).resolve().parent.parent / "source/ui/tab_glyphs/systems_glyph.cpp"


class Pen:
    def __init__(self):
        self.im = Image.new("L", (96 * S, 96 * S), 0)
        self.d = ImageDraw.Draw(self.im)

    def box(self, x, y, w, h, r=0, on=True):
        self.d.rounded_rectangle([x * S, y * S, (x + w) * S - 1, (y + h) * S - 1], r * S, fill=255 if on else 0)

    def dot(self, x, y, r, on=True):
        self.d.ellipse([(x - r) * S, (y - r) * S, (x + r) * S, (y + r) * S], fill=255 if on else 0)

    def poly(self, points, on=True):
        self.d.polygon([(x * S, y * S) for x, y in points], fill=255 if on else 0)

    def cross(self, x, y, r, t, on=False):
        self.box(x - r, y - t / 2, 2 * r, t, 1, on)
        self.box(x - t / 2, y - r, t, 2 * r, 1, on)

    def png(self):
        a = self.im.resize((96, 96), Image.LANCZOS)
        out = Image.merge("RGBA", [Image.new("L", a.size, 255)] * 3 + [a])
        buf = io.BytesIO()
        out.save(buf, "PNG", optimize=True)
        return buf.getvalue()


def nes(p):
    p.box(8, 28, 80, 40, 4)
    p.cross(25, 48, 10, 7)
    p.box(41, 52, 7, 4, 2, False); p.box(51, 52, 7, 4, 2, False)
    p.dot(67, 52, 5, False); p.dot(79, 52, 5, False)


def snes(p):
    p.dot(26, 48, 21); p.dot(70, 48, 21); p.box(26, 29, 44, 32)
    p.cross(26, 48, 10, 7)
    for x, y in ((70, 38), (70, 58), (60, 48), (80, 48)):
        p.dot(x, y, 4.2, False)
    p.box(38, 53, 6, 4, 2, False); p.box(46, 53, 6, 4, 2, False)


def n64(p):
    p.box(12, 24, 72, 30, 14)
    for x in (12, 39, 66):
        p.poly([(x, 38), (x + 18, 38), (x + 14, 80), (x + 9, 84), (x + 4, 80)])
    p.dot(48, 50, 6, False); p.cross(24, 37, 7, 5)
    p.dot(72, 32, 3, False); p.dot(72, 42, 3, False); p.dot(67, 37, 3, False); p.dot(77, 37, 3, False)


def gb(p):
    p.box(24, 8, 48, 80, 6)
    p.box(31, 16, 34, 28, 2, False)
    p.cross(37, 60, 7, 5)
    p.dot(63, 56, 4, False); p.dot(54, 62, 4, False)
    p.box(40, 76, 7, 3, 1, False); p.box(50, 76, 7, 3, 1, False)


def gba(p):
    p.box(6, 28, 84, 42, 16)
    p.box(29, 35, 38, 28, 2, False)
    p.cross(18, 47, 6, 4)
    p.dot(82, 44, 3.6, False); p.dot(74, 50, 3.6, False)


def nds(p):
    p.box(18, 8, 60, 38, 5); p.box(18, 50, 60, 38, 5)
    p.box(31, 14, 34, 26, 1, False); p.box(31, 56, 34, 26, 1, False)
    p.cross(24.5, 66, 4, 3)
    p.dot(71.5, 62, 2.4, False); p.dot(71.5, 70, 2.4, False)


def genesis(p):
    p.d.pieslice([6 * S, 22 * S, 90 * S, 94 * S], 180, 360, fill=255)
    p.box(6, 56, 26, 18, 9); p.box(64, 56, 26, 18, 9)
    p.box(33, 58, 30, 36, 0, False)
    p.dot(27, 50, 11, False); p.cross(27, 50, 8, 5, True)
    for x, y in ((58, 54), (67, 49), (76, 45)):
        p.dot(x, y, 4, False)


def pad2(p):
    p.box(8, 28, 80, 40, 7)
    p.box(16, 36, 24, 24, 4, False); p.dot(28, 48, 8)
    p.dot(60, 50, 6.5, False); p.dot(76, 50, 6.5, False)


def handheld(p):
    p.box(6, 26, 84, 46, 9)
    p.box(29, 33, 38, 30, 2, False)
    p.dot(18, 48, 7, False)
    p.dot(78, 42, 4, False); p.dot(78, 54, 4, False)


def disc(p):
    p.dot(48, 48, 40); p.dot(48, 48, 14, False); p.dot(48, 48, 10); p.dot(48, 48, 5, False)


def threedo(p):
    p.box(20, 12, 56, 10, 3)
    p.dot(48, 58, 32); p.dot(48, 58, 11, False); p.dot(48, 58, 7.5); p.dot(48, 58, 3.5, False)
    p.box(16, 22, 64, 5, 0, False)


def arcade(p):
    p.poly([(26, 6), (70, 6), (70, 44), (78, 56), (78, 90), (18, 90), (18, 56), (26, 44)])
    p.box(32, 20, 32, 22, 2, False)
    p.box(32, 11, 32, 4, 1, False)
    p.dot(36, 54, 4, False); p.dot(54, 54, 3, False); p.dot(63, 54, 3, False)
    p.box(40, 68, 16, 12, 1, False)


def joystick(p):
    p.box(16, 56, 64, 28, 6); p.box(43, 22, 10, 38); p.dot(48, 20, 12)
    p.dot(27, 66, 5, False)


def cartridge(p):
    p.box(16, 12, 64, 66, 5); p.box(26, 78, 44, 8)
    p.box(26, 22, 44, 32, 2, False)
    for x in (28, 37, 46, 55, 64):
        p.box(x, 62, 4, 10, 0, False)


ICONS = [nes, snes, n64, gb, gba, nds, genesis, pad2, handheld, disc, threedo, arcade, joystick, cartridge]


def main():
    out = ['#include "ui/tab_glyphs/glyph_png.h"\n', "// Written by tools/system-glyphs.py. Do not edit.",
           "namespace ui::tab_glyphs {", "namespace {"]
    images = []
    for draw in ICONS:
        pen = Pen()
        draw(pen)
        data = pen.png()
        images.append(Image.open(io.BytesIO(data)))
        out.append(f"const unsigned char k_{draw.__name__}[] = {{")
        for i in range(0, len(data), 20):
            out.append("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + 20]) + ",")
        out.append("};")
    out.append("}")
    for draw in ICONS:
        n = draw.__name__
        out.append(f"extern const GlyphPng sys_{n};\nconst GlyphPng sys_{n} = {{k_{n}, sizeof(k_{n})}};")
    out.append("}")
    OUT.write_text("\n".join(out) + "\n")
    if len(sys.argv) > 1:
        sheet = Image.new("RGB", (7 * 110, 2 * 110), (24, 26, 32))
        for i, im in enumerate(images):
            sheet.paste(im, (7 + i % 7 * 110, 7 + i // 7 * 110), im)
        sheet.save(sys.argv[1])


main()
