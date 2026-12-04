#!/usr/bin/env python3
"""Turns assets/celestial/*.png into src/gui/shell/celestial_icons.{c,h}:
ARGB8888 LVGL image descriptors named icon_cel_<name>. The colour icons keep
their colours; the view_* glyphs are white, for the theme to tint."""
import glob, os
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
SRC = os.path.join(ROOT, "assets", "celestial")
OUT = os.path.join(ROOT, "src", "gui", "shell")

def main():
    names = sorted(os.path.splitext(os.path.basename(p))[0] for p in glob.glob(os.path.join(SRC, "*.png")))
    c = ["/*", " * GENERATED FILE -- do not edit by hand.",
         " * Produced from assets/celestial by tools/render_celestial.py and",
         " * tools/celestial_to_lvgl.py.", " */", "", '#include "celestial_icons.h"', "", "#include <stdint.h>", ""]
    h = ["#ifndef CELESTIAL_ICONS_H", "#define CELESTIAL_ICONS_H", "", '#include "lvgl/lvgl.h"', "",
         "// The celestial look: colours for the home screen and the audiobook pages.",
         "#define CELESTIAL_BG 0x0B1026     // midnight, behind everything",
         "#define CELESTIAL_SURFACE 0x1A2150 // cards",
         "#define CELESTIAL_GLOW 0xA88BFF   // lavender: borders and glows",
         "#define CELESTIAL_PINK 0xFF8AD8",
         "#define CELESTIAL_SKY 0x8FD3FF",
         "#define CELESTIAL_STAR 0xFFE9A8",
         "#define CELESTIAL_WARN 0xFFB86B   // peach: books missing from a series",
         "#define CELESTIAL_TEXT 0xF2EEFF",
         "#define CELESTIAL_TEXT_DIM 0xB4B2D9", ""]
    for name in names:
        im = Image.open(os.path.join(SRC, name + ".png")).convert("RGBA")
        w, hgt = im.size
        data = bytearray()
        for r, g, b, a in (im.get_flattened_data() if hasattr(im, "get_flattened_data") else im.getdata()):
            data += bytes((b, g, r, a))  # ARGB8888, little-endian in memory
        ident = "icon_cel_" + name
        c.append(f"// {name}.png, {w}x{hgt}")
        c.append(f"static const uint8_t {ident}_data[] = {{")
        for i in range(0, len(data), 24):
            c.append("\t" + ", ".join(f"0x{v:02x}" for v in data[i:i + 24]) + ",")
        c += ["};", "", f"const lv_image_dsc_t {ident} = {{", "\t.header = {",
              "\t\t.magic = LV_IMAGE_HEADER_MAGIC,", "\t\t.cf = LV_COLOR_FORMAT_ARGB8888,",
              f"\t\t.w = {w},", f"\t\t.h = {hgt},", f"\t\t.stride = {w * 4},", "\t},",
              f"\t.data_size = sizeof({ident}_data),", f"\t.data = {ident}_data,", "};", ""]
        h.append(f"extern const lv_image_dsc_t {ident};")
    h += ["", "#endif /* CELESTIAL_ICONS_H */", ""]
    open(os.path.join(OUT, "celestial_icons.c"), "w").write("\n".join(c))
    open(os.path.join(OUT, "celestial_icons.h"), "w").write("\n".join(h))
    print(len(names), "icons")

if __name__ == "__main__":
    main()
