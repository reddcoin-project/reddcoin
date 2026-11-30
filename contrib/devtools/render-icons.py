#!/usr/bin/env python3
# Copyright (c) 2026 The Reddcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Render the app icons and the toolbar wordmark from their SVG sources.

Sources:
  src/qt/res/src/reddcoin.svg           the pinwheel, filling a 256x256 box
  src/qt/res/src/reddcoin-wordmark.svg  "ReddCoin", Redd in red, Coin in black

Written:
  src/qt/res/icons/bitcoin.png          1024 px, the GUI's app icon
  src/qt/res/icons/bitcoin.ico          Windows executable icon
  src/qt/res/icons/bitcoin_testnet.ico  the same, testnet colours
  src/qt/res/icons/bitcoin.icns         macOS bundle icon
  share/pixmaps/bitcoin.ico             Windows installer icon
  share/pixmaps/bitcoin{16,32,64,128,256}.png and .xpm
  src/qt/res/images/logo.png            wordmark for a light theme
  src/qt/res/images/logo_dark.png       wordmark for a dark theme, Coin in white

The SVGs are rendered by a headless Chrome or Chromium (--chrome), so the
output matches a browser's rendering of the sources. Everything else uses
only the Python standard library.

Each size is drawn for its pixel size rather than scaled from one bitmap:
  - a margin as in the previous icons: none at 16 px, 1 px at 32, 4% above;
  - from 32 px up, a light edge so the pinwheel holds on a dark background;
  - each segment stroked half a pixel in its own colour, so neighbouring
    segments leave no dark anti-aliasing seam between them.

The testnet icon applies the GUI's own testnet tint (NetworkStyle: hue +70,
saturation -30) to the rendered pixels.
"""

import argparse
import base64
import colorsys
import os
import re
import shutil
import struct
import subprocess  # nosec B404
import sys
import tempfile
import zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
SRC_ICON = 'src/qt/res/src/reddcoin.svg'
SRC_WORDMARK = 'src/qt/res/src/reddcoin-wordmark.svg'

EDGE_COLOR = '#ffffff'
EDGE_OPACITY = 0.9
WORDMARK_HEIGHT = 192
TESTNET_HUE_SHIFT = 70
TESTNET_SATURATION_REDUCTION = 30


def margin_px(size):
    if size <= 16:
        return 0
    if size <= 32:
        return 1
    return round(size * 0.04)


def edge_px(size):
    return 0 if size < 32 else max(1.0, size / 50)


def pinwheel_svg(source, size):
    """The pinwheel for one pixel size, with its margin, edge and seam fix."""
    root_start = source.index('<svg')
    root_end = source.index('>', root_start)
    namespaces = ' '.join(re.findall(r'xmlns:[A-Za-z0-9]+="[^"]+"', source[root_start:root_end]))
    body = source[root_end + 1:source.rindex('</svg>')]

    def stroke_in_own_colour(match):
        style = match.group(1)
        fill = re.search(r'fill:(#[0-9a-fA-F]{6})', style)
        if not fill:
            return match.group(0)
        style = re.sub(r'stroke[a-z-]*:[^;]*;?', '', style).rstrip(';')
        return (f'style="{style};stroke:{fill.group(1)};stroke-width:0.5;'
                f'stroke-linejoin:round;vector-effect:non-scaling-stroke"')

    body = re.sub(r'style="([^"]*)"', stroke_in_own_colour, body)
    units = 256.0 / size
    r_out = 128 - margin_px(size) * units
    r_in = r_out - edge_px(size) * units
    ring = (f'<circle cx="128" cy="128" r="{r_out:.3f}" fill="{EDGE_COLOR}" fill-opacity="{EDGE_OPACITY}"/>'
            if edge_px(size) else '')
    return (f'<svg xmlns="http://www.w3.org/2000/svg" {namespaces} viewBox="0 0 256 256" '
            f'width="{size}" height="{size}">{ring}'
            f'<g transform="translate(128 128) scale({r_in / 128:.5f}) translate(-128 -128)">{body}</g></svg>')


def wordmark_size(source):
    _, _, w, h = (float(v) for v in re.search(r'viewBox="([^"]+)"', source).group(1).split())
    return round(WORDMARK_HEIGHT * w / h), WORDMARK_HEIGHT


def render(chrome, items):
    """Render [(name, svg, width, height)] in one headless browser run.

    Returns {name: (width, height, rgba bytes)}."""
    gap = 8
    y = gap
    placed = []
    page_w = max(w for _, _, w, _ in items) + 2 * gap
    for name, svg, w, h in items:
        placed.append((name, svg, gap, y, w, h))
        y += h + gap
    page_h = y
    images = ''.join(
        f'<img style="position:absolute;left:{x}px;top:{top}px;width:{w}px;height:{h}px" '
        f'src="data:image/svg+xml;base64,{base64.b64encode(svg.encode()).decode()}">'
        for _, svg, x, top, w, h in placed)
    html = ('<!doctype html><html><head><style>html,body{margin:0;background:transparent}</style>'
            f'</head><body>{images}</body></html>')
    with tempfile.TemporaryDirectory() as tmp:
        page = os.path.join(tmp, 'icons.html')
        shot = os.path.join(tmp, 'icons.png')
        with open(page, 'w', encoding='utf8') as f:
            f.write(html)
        # chrome is the local browser found by find_chrome() or named with --chrome, and the
        # arguments are a fixed list, so no shell and no untrusted input are involved.
        subprocess.run([chrome, '--headless=new', '--disable-gpu', '--hide-scrollbars',  # nosec B603 # nosemgrep
                        '--no-first-run', '--no-default-browser-check', '--disable-extensions',
                        f'--user-data-dir={os.path.join(tmp, "profile")}',
                        '--force-device-scale-factor=1', '--force-color-profile=srgb',
                        '--default-background-color=00000000',
                        f'--window-size={page_w},{page_h}', f'--screenshot={shot}',
                        'file://' + page],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        sw, sh, pixels = read_png(shot)
    if sw < page_w or sh < page_h:
        sys.exit(f'screenshot is {sw}x{sh}, expected at least {page_w}x{page_h}')
    out = {}
    for name, _, x, top, w, h in placed:
        rows = [pixels[((top + r) * sw + x) * 4:((top + r) * sw + x + w) * 4] for r in range(h)]
        out[name] = (w, h, b''.join(rows))
    return out


# --- PNG ---------------------------------------------------------------------

def read_png(path):
    with open(path, 'rb') as f:
        data = f.read()
    assert data[:8] == b'\x89PNG\r\n\x1a\n', path
    pos, idat = 8, b''
    while pos < len(data):
        n, kind = struct.unpack('>I4s', data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + n]
        if kind == b'IHDR':
            w, h, depth, ctype, _, _, interlace = struct.unpack('>IIBBBBB', chunk)
            if depth != 8 or ctype not in (2, 6) or interlace:
                sys.exit(f'{path}: unsupported PNG (depth {depth}, colour type {ctype})')
        elif kind == b'IDAT':
            idat += chunk
        pos += 12 + n
    bpp = 4 if ctype == 6 else 3
    raw = zlib.decompress(idat)
    stride = w * bpp
    out = bytearray()
    prev = bytearray(stride)
    i = 0
    for _ in range(h):
        filt = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if filt == 1:
                line[x] = (line[x] + a) & 255
            elif filt == 2:
                line[x] = (line[x] + b) & 255
            elif filt == 3:
                line[x] = (line[x] + ((a + b) >> 1)) & 255
            elif filt == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = line
        if bpp == 4:
            out += line
        else:
            for x in range(w):
                out += line[x * 3:x * 3 + 3] + b'\xff'
    return w, h, bytes(out)


def png_bytes(w, h, rgba):
    stride = w * 4
    raw = bytearray()
    prev = bytes(stride)
    for y in range(h):
        line = rgba[y * stride:(y + 1) * stride]
        # Adaptive filtering: keep the cheaper of "none" and "up" for each row.
        up = bytes((line[i] - prev[i]) & 255 for i in range(stride))
        if sum(min(v, 256 - v) for v in up) < sum(min(v, 256 - v) for v in line):
            raw += b'\x02' + up
        else:
            raw += b'\x00' + line
        prev = line

    def chunk(kind, payload):
        return struct.pack('>I', len(payload)) + kind + payload + struct.pack('>I', zlib.crc32(kind + payload))

    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + chunk(b'IEND', b''))


# --- ICO, ICNS, XPM ----------------------------------------------------------

def ico_bytes(images):
    """images: [(w, h, rgba)], largest last. 256 px as PNG, smaller as 32-bit DIB."""
    entries, payloads = [], []
    for w, h, rgba in images:
        if w >= 256:
            payload = png_bytes(w, h, rgba)
        else:
            header = struct.pack('<IiiHHIIiiII', 40, w, h * 2, 1, 32, 0, 0, 0, 0, 0, 0)
            pixels = bytearray()
            for y in range(h - 1, -1, -1):
                for x in range(w):
                    r, g, b, a = rgba[(y * w + x) * 4:(y * w + x) * 4 + 4]
                    pixels += bytes((b, g, r, a))
            mask_stride = ((w + 31) // 32) * 4
            mask = bytearray()
            for y in range(h - 1, -1, -1):
                row = bytearray(mask_stride)
                for x in range(w):
                    if rgba[(y * w + x) * 4 + 3] == 0:
                        row[x // 8] |= 0x80 >> (x % 8)
                mask += row
            payload = header + bytes(pixels) + bytes(mask)
        entries.append((w, h))
        payloads.append(payload)
    offset = 6 + 16 * len(images)
    out = struct.pack('<HHH', 0, 1, len(images))
    for (w, h), payload in zip(entries, payloads):
        out += struct.pack('<BBBBHHII', w % 256, h % 256, 0, 0, 1, 32, len(payload), offset)
        offset += len(payload)
    return out + b''.join(payloads)


def icns_bytes(entries):
    """entries: [(type, png bytes)]."""
    body = b''.join(kind + struct.pack('>I', 8 + len(png)) + png for kind, png in entries)
    return b'icns' + struct.pack('>I', 8 + len(body)) + body


def xpm_text(name, w, h, rgba):
    pixels = []
    colours = {}
    for i in range(w * h):
        r, g, b, a = rgba[i * 4:i * 4 + 4]
        key = None if a < 128 else f'#{r:02X}{g:02X}{b:02X}'
        pixels.append(key)
        if key is not None:
            colours.setdefault(key, len(colours))
    alphabet = [c for c in (chr(i) for i in range(33, 127)) if c not in '"\\']
    cpp = 1 if len(colours) < len(alphabet) else 2
    codes = {}
    for key, n in colours.items():
        codes[key] = alphabet[n] if cpp == 1 else alphabet[n // len(alphabet)] + alphabet[n % len(alphabet)]
    blank = ' ' * cpp
    lines = ['/* XPM */', f'static char * {name}_xpm[] = {{', f'"{w} {h} {len(colours) + 1} {cpp}",',
             f'"{blank}\tc None",']
    lines += [f'"{codes[key]}\tc {key}",' for key in colours]
    rows = [''.join(blank if key is None else codes[key] for key in pixels[y * w:(y + 1) * w]) for y in range(h)]
    lines += [f'"{row}",' for row in rows[:-1]] + [f'"{rows[-1]}"}};']
    return '\n'.join(lines) + '\n'


def testnet(rgba):
    out = bytearray(rgba)
    for i in range(0, len(out), 4):
        r, g, b = out[i:i + 3]
        hue, lightness, sat = colorsys.rgb_to_hls(r / 255, g / 255, b / 255)
        # As QColor::getHsl: hue in degrees, saturation 0..255; setHsl wraps the hue.
        h_deg = (round(hue * 360) + TESTNET_HUE_SHIFT) % 360
        s_int = round(sat * 255)
        if s_int > TESTNET_SATURATION_REDUCTION:
            s_int -= TESTNET_SATURATION_REDUCTION
        nr, ng, nb = colorsys.hls_to_rgb(h_deg / 360, lightness, s_int / 255)
        out[i:i + 3] = bytes((round(nr * 255), round(ng * 255), round(nb * 255)))
    return bytes(out)


# --- main --------------------------------------------------------------------

def find_chrome(given):
    if given:
        return given
    for name in ('google-chrome', 'google-chrome-stable', 'chromium', 'chromium-browser', 'chrome'):
        path = shutil.which(name)
        if path:
            return path
    sys.exit('no Chrome or Chromium found: pass --chrome PATH')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--chrome', help='Chrome or Chromium binary (default: search PATH)')
    args = parser.parse_args()
    chrome = find_chrome(args.chrome)

    with open(os.path.join(ROOT, SRC_ICON), encoding='utf8') as f:
        icon_source = f.read()
    with open(os.path.join(ROOT, SRC_WORDMARK), encoding='utf8') as f:
        wordmark_source = f.read()

    sizes = [16, 32, 48, 64, 128, 256, 512, 1024]
    items = [(f'icon{s}', pinwheel_svg(icon_source, s), s, s) for s in sizes]
    ww, wh = wordmark_size(wordmark_source)
    items.append(('wordmark', wordmark_source, ww, wh))
    items.append(('wordmark_dark', wordmark_source.replace('fill:#000000', 'fill:#ffffff'), ww, wh))
    img = render(chrome, items)

    def write(path, data):
        full = os.path.join(ROOT, path)
        with open(full, 'wb') as f:
            f.write(data)
        print(f'{path}: {len(data)} bytes')

    def png(name):
        return png_bytes(*img[name])

    def tn(size):
        w, h, rgba = img[f'icon{size}']
        return (w, h, testnet(rgba))

    write('src/qt/res/icons/bitcoin.png', png('icon1024'))
    write('src/qt/res/icons/bitcoin.ico', ico_bytes([img[f'icon{s}'] for s in (16, 32, 48, 256)]))
    write('src/qt/res/icons/bitcoin_testnet.ico', ico_bytes([tn(s) for s in (16, 32, 64, 128, 256)]))
    write('src/qt/res/icons/bitcoin.icns', icns_bytes([
        (b'icp4', png('icon16')), (b'icp5', png('icon32')), (b'ic11', png('icon32')),
        (b'ic12', png('icon64')), (b'ic07', png('icon128')), (b'ic08', png('icon256')),
        (b'ic13', png('icon256')), (b'ic09', png('icon512')), (b'ic14', png('icon512')),
        (b'ic10', png('icon1024'))]))
    write('share/pixmaps/bitcoin.ico', ico_bytes([img[f'icon{s}'] for s in (16, 32, 64, 128, 256)]))
    for s in (16, 32, 64, 128, 256):
        write(f'share/pixmaps/bitcoin{s}.png', png(f'icon{s}'))
        write(f'share/pixmaps/bitcoin{s}.xpm', xpm_text(f'bitcoin{s}', *img[f'icon{s}']).encode())
    write('src/qt/res/images/logo.png', png('wordmark'))
    write('src/qt/res/images/logo_dark.png', png('wordmark_dark'))


if __name__ == '__main__':
    main()
