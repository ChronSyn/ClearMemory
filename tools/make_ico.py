"""Builds res/app.ico from design/app-icon/*.svg (dev tool; needs Python + Playwright/Chromium).
Usage: python tools/make_ico.py"""
import os, struct, sys
from playwright.sync_api import sync_playwright

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SIZES = [16, 20, 24, 32, 48, 64, 256]

def render():
    pngs = {}
    with sync_playwright() as p:
        b = p.chromium.launch()
        pg = b.new_page(device_scale_factor=1)
        for s in SIZES:
            svg = open(os.path.join(ROOT, 'design', 'app-icon', f'app-icon-{s}.svg'), encoding='utf8').read()
            pg.set_viewport_size({'width': s, 'height': s})
            pg.set_content(f'<html><body style="margin:0;background:transparent">{svg}</body></html>')
            pngs[s] = pg.screenshot(omit_background=True, clip={'x': 0, 'y': 0, 'width': s, 'height': s})
        b.close()
    return pngs

def pack(pngs, out):
    n = len(SIZES)
    header = struct.pack('<HHH', 0, 1, n)
    offset = 6 + 16 * n
    entries, data = b'', b''
    for s in SIZES:
        d = pngs[s]
        entries += struct.pack('<BBBBHHII', s % 256, s % 256, 0, 0, 1, 32, len(d), offset + len(data))
        data += d
    open(out, 'wb').write(header + entries + data)

if __name__ == '__main__':
    out = os.path.join(ROOT, 'res', 'app.ico')
    pack(render(), out)
    print('wrote', out)
