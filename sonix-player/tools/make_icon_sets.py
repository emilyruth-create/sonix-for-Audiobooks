#!/usr/bin/env python3
"""Draws the 'line' and 'flat' icon sets and writes them as C.

  line  white outline glyphs, no fill: they take the colour/tint settings well.
  flat  white glyphs on solid colour badges: bold and friendly.

Output: assets/<set>/*.svg, *.png and src/gui/shell/iconset_<set>.{c,h} with
images named icon_<set>_<slot>. Needs Playwright (Chromium) and Pillow.
To add a set: add an entry to SETS and a line to the table in iconstyle.c."""
import os
from playwright.sync_api import sync_playwright
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")

# slot -> pixel size on the device
SIZES = {"library": 112, "continue": 112, "series": 112, "authors": 112, "genres": 112, "finished": 112,
         "books": 72, "more": 60, "settings": 60, "view_grid": 34, "view_list": 34}

# Glyphs on a 24x24 grid, as SVG body markup using currentColor-free attributes
# added by the set (stroke / fill are set on the wrapping <g>).
G = {
 "books": '<path d="M12 6.5C10 5 7 4.6 3.5 5v13c3.5-.4 6.5.1 8.5 1.6 2-1.5 5-2 8.5-1.6V5C17 4.6 14 5 12 6.5z"/><path d="M12 6.5v13"/>',
 "more": '<rect x="4" y="4" width="6.5" height="6.5" rx="1.6"/><rect x="13.5" y="4" width="6.5" height="6.5" rx="1.6"/><rect x="4" y="13.5" width="6.5" height="6.5" rx="1.6"/><rect x="13.5" y="13.5" width="6.5" height="6.5" rx="1.6"/>',
 "settings": '<path d="M4 6h9M18 6h2M4 12h3M12 12h8M4 18h8M17 18h3"/><circle cx="15.5" cy="6" r="2.4"/><circle cx="9.5" cy="12" r="2.4"/><circle cx="14.5" cy="18" r="2.4"/>',
 "library": '<rect x="3.5" y="4" width="4.5" height="16" rx="1.2"/><rect x="9.5" y="4" width="4.5" height="16" rx="1.2"/><path d="M16 6.2l3.7-1 3 13.6-3.7 1z"/>',
 "continue": '<circle cx="12" cy="12" r="9"/><path d="M10 8.3l5.8 3.7-5.8 3.7z"/>',
 "series": '<rect x="3.5" y="9" width="13" height="11.5" rx="2"/><path d="M7 5.8h11a3 3 0 0 1 3 3v9.2"/><path d="M10 2.8h8"/>',
 "authors": '<circle cx="12" cy="8" r="4"/><path d="M4 21c0-4.4 3.6-7 8-7s8 2.6 8 7"/>',
 "genres": '<path d="M3 12.5V4h8.5l9.5 9.5-8.5 8.5z"/><circle cx="7.6" cy="8.6" r="1.4"/>',
 "finished": '<circle cx="12" cy="12" r="9"/><path d="M7.6 12.6l3 3 5.8-6.4"/>',
 "view_grid": '<rect x="4" y="4" width="6.5" height="6.5" rx="1.4"/><rect x="13.5" y="4" width="6.5" height="6.5" rx="1.4"/><rect x="4" y="13.5" width="6.5" height="6.5" rx="1.4"/><rect x="13.5" y="13.5" width="6.5" height="6.5" rx="1.4"/>',
 "view_list": '<path d="M9 6h11M9 12h11M9 18h11"/><circle cx="4.6" cy="6" r=".9"/><circle cx="4.6" cy="12" r=".9"/><circle cx="4.6" cy="18" r=".9"/>',
}

# Badge colours for the flat set (home-screen and section tiles only).
FLAT = {"library": "#4F8DF7", "continue": "#F2994A", "series": "#9B6BE8", "authors": "#E8627F",
        "genres": "#2FB88A", "finished": "#4CB05C", "books": "#4F8DF7", "more": "#8A94A6", "settings": "#6C7A92"}

def svg_line(name):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">'
            '<g fill="none" stroke="#fff" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round">'
            + G[name] + '</g></svg>')

def svg_flat(name):
    if name.startswith("view_"):  # small toggle glyphs: no badge
        return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><g fill="none" stroke="#fff" '
                'stroke-width="2" stroke-linecap="round" stroke-linejoin="round">' + G[name] + '</g></svg>')
    c = FLAT[name]
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48">'
            f'<rect x="1" y="1" width="46" height="46" rx="12" fill="{c}"/>'
            f'<rect x="1" y="1" width="46" height="23" rx="12" fill="#fff" opacity=".12"/>'
            '<g transform="translate(9 9) scale(1.25)" fill="none" stroke="#fff" stroke-width="1.9" '
            'stroke-linecap="round" stroke-linejoin="round">' + G[name] + '</g></svg>')

SETS = {"line": svg_line, "flat": svg_flat}

def render(set_name, fn):
    out = os.path.join(ROOT, "assets", set_name)
    os.makedirs(out, exist_ok=True)
    with sync_playwright() as p:
        b = p.chromium.launch()
        page = b.new_page(device_scale_factor=1)
        for name, size in SIZES.items():
            svg = fn(name)
            open(os.path.join(out, name + ".svg"), "w").write(svg)
            svg = svg.replace("<svg ", f'<svg width="{size}" height="{size}" ', 1)
            page.set_viewport_size({"width": size, "height": size})
            page.set_content(f'<html><body style="margin:0;background:transparent">{svg}</body></html>')
            page.locator("svg").screenshot(path=os.path.join(out, name + ".png"), omit_background=True)
        b.close()
    return out

def emit(set_name, src):
    pre = "icon_" + set_name + "_"
    guard = f"ICONSET_{set_name.upper()}_H"
    c = ["/*", " * GENERATED FILE -- do not edit by hand.", f" * Produced from assets/{set_name} by tools/make_icon_sets.py.", " */", "",
         f'#include "iconset_{set_name}.h"', "", "#include <stdint.h>", ""]
    h = [f"#ifndef {guard}", f"#define {guard}", "", '#include "lvgl/lvgl.h"', ""]
    for name in sorted(SIZES):
        im = Image.open(os.path.join(src, name + ".png")).convert("RGBA")
        w, hh = im.size
        data = bytearray()
        for r, g, b, a in im.getdata():
            data += bytes((b, g, r, a))
        ident = pre + name
        c += [f"// {name}.png, {w}x{hh}", f"static const uint8_t {ident}_data[] = {{"]
        for i in range(0, len(data), 24):
            c.append("\t" + ", ".join(f"0x{v:02x}" for v in data[i:i + 24]) + ",")
        c += ["};", "", f"const lv_image_dsc_t {ident} = {{", "\t.header = {", "\t\t.magic = LV_IMAGE_HEADER_MAGIC,",
              "\t\t.cf = LV_COLOR_FORMAT_ARGB8888,", f"\t\t.w = {w},", f"\t\t.h = {hh},", f"\t\t.stride = {w * 4},", "\t},",
              f"\t.data_size = sizeof({ident}_data),", f"\t.data = {ident}_data,", "};", ""]
        h.append(f"extern const lv_image_dsc_t {ident};")
    h += ["", f"#endif /* {guard} */", ""]
    d = os.path.join(ROOT, "src", "gui", "shell")
    open(os.path.join(d, f"iconset_{set_name}.c"), "w").write("\n".join(c))
    open(os.path.join(d, f"iconset_{set_name}.h"), "w").write("\n".join(h))

if __name__ == "__main__":
    for n, fn in SETS.items():
        emit(n, render(n, fn))
        print(n, "done")
