import argparse
import os
import sys

from PIL import Image, ImageFont

# Use Roboto for Latin glyphs (google/fonts ofl/roboto, Apache 2.0) and Noto Sans SC
# for Han characters (google/fonts ofl/notosanssc, OFL). Neither font file is checked in.
LATIN_TTF = os.environ.get('FONT_TTF', 'Roboto[wdth,wght].ttf')
CJK_TTF = os.environ.get('FONT_CJK_TTF', 'NotoSansSC[wght].ttf')

# Save flash by keeping only non-ASCII glyphs used in app, UI, and weather string literals.
# The provisioning portal uses browser fonts and does not need bundled glyphs.
import re


def screen_chars():
    used = set()
    for path in ('main/main.c', 'main/ui/ui.c', 'main/weather/weather.c'):
        for lit in re.findall(r'"([^"\\]*(?:\\.[^"\\]*)*)"', open(path, encoding='utf-8').read()):
            used.update(ch for ch in lit if ord(ch) > 0x7F)
    return ''.join(sorted(used))


# City names arrive at runtime. Include common names and let the UI fall back for missing glyphs.
CITIES = ('北京上海天津重庆哈尔滨长春沈阳呼和浩特石家庄太原济南郑州南京杭州合肥福州厦门南昌'
          '武汉长沙广州深圳南宁海口成都贵阳昆明拉萨西安兰州西宁银川乌鲁木齐香港澳门台北')
CJK = screen_chars() + CITIES

# name, pixel size, weight, include Han characters
# Han strokes become illegible at 12 px, so use the 16 px font_mid for Chinese text.
# The daily temperature row uses 14 px: `12°-25°` is 47 px wide, versus 53 px at 16 px
# in a 52 px column.
parser = argparse.ArgumentParser(description='Generate the bundled 1bpp text fonts.')
parser.add_argument('--only', choices=('clock',), help='generate only font_clock.c; no CJK font required')
args = parser.parse_args()

SPECS = [('font_mid', 16, 'Medium', True),
         ('font_temp', 14, 'Medium', False),
         ('font_small', 12, 'Regular', False),
         ('font_clock', 12, 'Bold', False)]


def load(path, size, weight):
    f = ImageFont.truetype(path, size)
    try:
        f.set_variation_by_name(weight)
    except Exception as e:
        print('variation failed for', weight, e, file=sys.stderr)
    return f


out = ['// Generated from Roboto + Noto Sans SC with PIL; 1bpp glyphs, FreeType mono rasterizer.',
       '#include "fonts_aa.h"', '', '']
outputs = {}

for name, size, weight, cjk in SPECS:
    if args.only and name != f'font_{args.only}':
        continue
    path = 'main/ui/font_clock.c' if name == 'font_clock' else 'main/ui/fonts_aa.c'
    decls, tables = outputs.setdefault(path, ([], []))
    latin = load(LATIN_TTF, size, weight)
    han = load(CJK_TTF, size, weight) if cjk else None
    cps = list(range(0x20, 0x80))
    if han:
        cps = sorted(set(cps + [ord(ch) for ch in CJK]))
    # Include U+00B0 so temperature labels can display the degree symbol.
    cps = sorted(set(cps + [0xB0]))
    data, glyphs = [], []
    for cp in cps:
        # Use Noto for Han characters and Roboto for Latin text, digits, and the degree symbol.
        f = han if han and cp > 0xFF else latin
        ch = chr(cp)
        adv = int(round(f.getlength(ch)))
        # Dithering breaks thin strokes into speckles on a 1-bit display.
        # FreeType's mono mode aligns strokes to whole pixels for crisp, consistent glyphs.
        mask, (x0, y0) = f.getmask2(ch, anchor='ls', mode='1')
        img = Image.Image()._new(mask)
        w, h = img.size
        off = len(data)
        if w and h:
            px = img.load()
            stride = (w + 7) // 8
            for row in range(h):
                line = bytearray(stride)
                for col in range(w):
                    if px[col, row]:
                        line[col >> 3] |= 0x80 >> (col & 7)
                data.extend(line)
        glyphs.append((off, w, h, adv, x0, y0))
    decls.append(f'static const uint8_t {name}_data[] = {{{",".join("0x%02x" % b for b in data)}}};')
    rows = '\n'.join('    {%d,%d,%d,%d,%d,%d},' % g for g in glyphs)
    decls.append(f'static const aaglyph {name}_glyphs[] = {{\n{rows}\n}};')
    decls.append(f'static const uint16_t {name}_cps[] = {{{",".join(str(c) for c in cps)}}};')
    tables.append(f'const aafont {name} = {{{name}_data, {name}_glyphs, {name}_cps, {len(cps)}, {size + 4}}};')
    print(f'{name}: {len(cps)} glyphs, {len(data)} bytes', file=sys.stderr)

for path, (decls, tables) in outputs.items():
    header = out if path == 'main/ui/fonts_aa.c' else [
        '// Generated from Roboto Variable Bold with PIL; 1bpp glyphs, FreeType mono rasterizer.',
        '#include "fonts_aa.h"', '', '']
    with open(path, 'w', encoding='utf-8') as output:
        output.write('\n'.join(header + decls + [''] + tables + ['']))
