#!/usr/bin/env python3
"""Renders assets/celestial/*.svg to PNGs at the sizes the firmware draws them,
with Chromium (Playwright), so no cairo is needed. Then run
tools/celestial_to_lvgl.py to turn the PNGs into C."""
import os, sys
from playwright.sync_api import sync_playwright

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "assets", "celestial")

# name -> pixel size on the device
SIZES = {
    "library": 112, "continue": 112, "series": 112, "authors": 112, "genres": 112, "finished": 112,
    "books": 72, "more": 60, "settings": 60,
    "view_grid": 34, "view_list": 34,
}

def main():
    with sync_playwright() as p:
        browser = p.chromium.launch()
        page = browser.new_page(device_scale_factor=1)
        for name, size in SIZES.items():
            svg = open(os.path.join(SRC, name + ".svg")).read()
            svg = svg.replace("<svg ", f'<svg width="{size}" height="{size}" ', 1)
            page.set_viewport_size({"width": size, "height": size})
            page.set_content(f'<html><body style="margin:0;background:transparent">{svg}</body></html>')
            page.locator("svg").screenshot(path=os.path.join(SRC, name + ".png"), omit_background=True)
        browser.close()

if __name__ == "__main__":
    main()
