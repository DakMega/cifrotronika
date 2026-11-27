#!/usr/bin/env python3
"""
Цифротроника-004 (TapeDbVst) — Local JUCE Asset Pack Baker & Archiver
---------------------------------------------------------------------
Zero external dependencies (Python 3.8+ standard library only).

Run:
    python3 build_juce_assets.py

Outputs:
    ./cifrotronika_004_juce_pack/
        ├── svg/icons/          (Logo "Ц", Transport, Power, Gear, Match, Mix, Wow, Noise, Speed 9/19/38)
        ├── svg/labels_ru/      (Authentic Elektronika-004 geometric vector labels — RU)
        ├── svg/labels_en/      (Authentic Elektronika-004 geometric vector labels — EN)
        ├── png_baked/          (1x & 2x bead-blasted aluminum tiles, static-shadow knobs, TE micro-LEDs)
        ├── juce/               (CifrotronikaDesignTokens.h, CifrotronikaLookAndFeel.h, CMake snippet)
        └── README_JUCE.md
    ./cifrotronika_004_juce_pack.zip
"""

import math
import os
import random
import shutil
import struct
import zipfile
import zlib

PACK_DIR = "cifrotronika_004_juce_pack"
ZIP_NAME = "cifrotronika_004_juce_pack.zip"


# =============================================================================
# 1. PURE-PYTHON RGBA PNG ENCODER (ZERO DEPENDENCIES)
# =============================================================================
def write_png_rgba(filepath: str, width: int, height: int, rgba_bytes: bytes) -> None:
    """Write an uncompressed/zlib-compressed 8-bit RGBA PNG file."""
    def make_chunk(chunk_type: bytes, data: bytes) -> bytes:
        chunk = chunk_type + data
        crc = zlib.crc32(chunk) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + chunk + struct.pack(">I", crc)

    raw_rows = bytearray()
    stride = width * 4
    for y in range(height):
        raw_rows.append(0)  # Filter type 0 (None)
        start = y * stride
        raw_rows.extend(rgba_bytes[start : start + stride])

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)  # 8-bit RGBA
    idat = zlib.compress(bytes(raw_rows), level=9)

    png = (
        b"\x89PNG\r\n\x1a\n"
        + make_chunk(b"IHDR", ihdr)
        + make_chunk(b"IDAT", idat)
        + make_chunk(b"IEND", b"")
    )
    os.makedirs(os.path.dirname(filepath), exist_ok=True)
    with open(filepath, "wb") as f:
        f.write(png)


def clamp(v: float, lo: float = 0.0, hi: float = 1.0) -> float:
    return lo if v < lo else (hi if v > hi else v)


def lerp(a: float, b: float, t: float) -> float:
    return a + (b - a) * t


def blend_over(dst, src):
    """Porter-Duff source-over alpha compositing in [0..1] float RGBA."""
    sr, sg, sb, sa = src
    dr, dg, db, da = dst
    out_a = sa + da * (1.0 - sa)
    if out_a <= 1e-6:
        return (0.0, 0.0, 0.0, 0.0)
    out_r = (sr * sa + dr * da * (1.0 - sa)) / out_a
    out_g = (sg * sa + dg * da * (1.0 - sa)) / out_a
    out_b = (sb * sa + db * da * (1.0 - sa)) / out_a
    return (out_r, out_g, out_b, out_a)


# =============================================================================
# 2. PROCEDURAL PNG BAKERS (ALUMINUM, STATIC-SHADOW KNOBS, FLUSH MICRO-LEDS)
# =============================================================================
def bake_beadblast_aluminum(filepath: str, size: int, seed: int = 4004) -> None:
    """Generate seamless isotropic bead-blasted loft aluminum tile (#DCDFE2)."""
    rng = random.Random(seed)
    buf = bytearray(size * size * 4)
    idx = 0
    for _ in range(size * size):
        n = (rng.random() - 0.5) * 14.0 + (rng.random() - 0.5) * 8.0
        v = int(max(198, min(238, round(220.0 + n))))
        buf[idx] = v - 1
        buf[idx + 1] = v + 1
        buf[idx + 2] = v + 3
        buf[idx + 3] = 255
        idx += 4
    write_png_rgba(filepath, size, size, bytes(buf))


def bake_knob_base(filepath: str, logical_size: int, body_diameter: int, scale: int) -> None:
    """
    Bake a static rotary knob body with physically fixed downward drop shadow
    and top-lit machined aluminum bevels. In JUCE, draw this PNG statically and
    rotate only the orange pointer line on top.
    """
    w = logical_size * scale
    h = logical_size * scale
    cx = w * 0.5
    cy = h * 0.5
    r_body = (body_diameter * 0.5) * scale
    r_cap = r_body - 5.0 * scale

    # Downward shadow offsets (fixed vertically downward)
    sh1_cy = cy + 8.0 * scale
    sh1_sigma = 5.5 * scale
    sh2_cy = cy + 3.0 * scale
    sh2_sigma = 2.4 * scale

    buf = bytearray(w * h * 4)
    idx = 0

    for py in range(h):
        y = py + 0.5
        for px in range(w):
            x = px + 0.5
            col = (0.0, 0.0, 0.0, 0.0)

            # 1. Soft broad downward drop shadow
            d_sh1 = math.hypot(x - cx, y - sh1_cy) - (r_body - 2.0 * scale)
            if d_sh1 < sh1_sigma * 3.2:
                a1 = 0.34 * (1.0 if d_sh1 <= 0 else math.exp(-0.5 * (d_sh1 / sh1_sigma) ** 2))
                col = blend_over(col, (0.0, 0.0, 0.0, a1))

            # 2. Tighter contact shadow below knob
            d_sh2 = math.hypot(x - cx, y - sh2_cy) - (r_body - 0.5 * scale)
            if d_sh2 < sh2_sigma * 3.0:
                a2 = 0.20 * (1.0 if d_sh2 <= 0 else math.exp(-0.5 * (d_sh2 / sh2_sigma) ** 2))
                col = blend_over(col, (0.0, 0.0, 0.0, a2))

            # 3. Machined aluminum knob body
            dist = math.hypot(x - cx, y - cy)
            body_cov = clamp(r_body - dist + 0.5, 0.0, 1.0)
            if body_cov > 0.0:
                # Vertical gradient: #F4F6F8 (0%) -> #D9DDE2 (54%) -> #BFC5CC (100%)
                t = clamp((y - (cy - r_body)) / (2.0 * r_body), 0.0, 1.0)
                if t < 0.54:
                    u = t / 0.54
                    br = lerp(244, 217, u) / 255.0
                    bg = lerp(246, 221, u) / 255.0
                    bb = lerp(248, 226, u) / 255.0
                else:
                    u = (t - 0.54) / 0.46
                    br = lerp(217, 191, u) / 255.0
                    bg = lerp(221, 197, u) / 255.0
                    bb = lerp(226, 204, u) / 255.0

                col = blend_over(col, (br, bg, bb, body_cov))

                # Top inner specular highlight & bottom inner rim shade
                ny = (y - cy) / max(1.0, r_body)
                rim_band = clamp(1.0 - abs(dist - (r_body - 1.2 * scale)) / (1.4 * scale), 0.0, 1.0)
                if rim_band > 0.0:
                    if ny < -0.15:
                        col = blend_over(col, (1.0, 1.0, 1.0, 0.55 * rim_band * (-ny) * body_cov))
                    elif ny > 0.15:
                        col = blend_over(col, (0.0, 0.0, 0.0, 0.16 * rim_band * ny * body_cov))

                # Crisp 1px outer border rgba(20, 24, 30, 0.28)
                border_band = clamp(1.0 - abs(dist - (r_body - 0.5 * scale)) / (0.85 * scale), 0.0, 1.0)
                if border_band > 0.0:
                    col = blend_over(col, (20 / 255.0, 24 / 255.0, 30 / 255.0, 0.28 * border_band * body_cov))

                # 4. Inner recessed cap (#E5E8EC -> #F1F3F5)
                cap_cov = clamp(r_cap - dist + 0.5, 0.0, 1.0)
                if cap_cov > 0.0:
                    tc = clamp((y - (cy - r_cap)) / (2.0 * r_cap), 0.0, 1.0)
                    cr = lerp(229, 241, tc) / 255.0
                    cg = lerp(232, 243, tc) / 255.0
                    cb = lerp(236, 245, tc) / 255.0
                    col = blend_over(col, (cr, cg, cb, cap_cov))

                    cap_ring = clamp(1.0 - abs(dist - (r_cap - 0.5 * scale)) / (0.8 * scale), 0.0, 1.0)
                    if cap_ring > 0.0:
                        col = blend_over(col, (20 / 255.0, 24 / 255.0, 30 / 255.0, 0.14 * cap_ring * cap_cov))

            buf[idx] = int(clamp(col[0]) * 255 + 0.5)
            buf[idx + 1] = int(clamp(col[1]) * 255 + 0.5)
            buf[idx + 2] = int(clamp(col[2]) * 255 + 0.5)
            buf[idx + 3] = int(clamp(col[3]) * 255 + 0.5)
            idx += 4

    write_png_rgba(filepath, w, h, bytes(buf))


def bake_te_micro_led(filepath: str, mode: str, size: int = 44) -> None:
    """
    Bake Teenage Engineering flush micro-LED sprites (2x resolution, 44x44 px)
    with soft radial bloom onto transparent alpha.
    mode: 'off' | 'green' | 'orange' | 'amber' | 'red'
    """
    cx = size * 0.5
    cy = size * 0.5
    r_led = 8.5  # 8.5px radius at 2x (= 8.5px logical diameter)

    palettes = {
        "off":    ((72, 77, 85), (28, 31, 36), (14, 16, 19), None),
        "green":  ((214, 255, 228), (52, 224, 112), (22, 156, 70), (34, 211, 102, 0.68)),
        "orange": ((255, 231, 214), (255, 99, 46), (214, 54, 10), (242, 78, 30, 0.68)),
        "amber":  ((255, 246, 209), (251, 191, 36), (201, 122, 6), (245, 158, 11, 0.68)),
        "red":    ((255, 222, 222), (255, 51, 38), (184, 15, 7), (255, 45, 34, 0.72)),
    }
    c_hi, c_mid, c_edge, glow = palettes[mode]
    hi_x, hi_y = cx - r_led * 0.2, cy - r_led * 0.22

    buf = bytearray(size * size * 4)
    idx = 0
    for py in range(size):
        y = py + 0.5
        for px in range(size):
            x = px + 0.5
            col = (0.0, 0.0, 0.0, 0.0)
            dist = math.hypot(x - cx, y - cy)

            # Soft radial bloom onto aluminum surface
            if glow is not None:
                gr, gg, gb, ga = glow
                d_out = max(0.0, dist - r_led * 0.65)
                bloom = ga * math.exp(-0.5 * (d_out / 5.8) ** 2)
                if bloom > 0.002:
                    col = blend_over(col, (gr / 255.0, gg / 255.0, gb / 255.0, bloom))

            # Subtle bottom white aluminum bevel chamfer when off
            if mode == "off" and abs(dist - (r_led + 0.8)) < 1.1 and y > cy:
                ny = (y - cy) / max(1.0, dist)
                col = blend_over(col, (1.0, 1.0, 1.0, 0.55 * ny))

            # LED lens core
            cov = clamp(r_led - dist + 0.5, 0.0, 1.0)
            if cov > 0.0:
                t = clamp(math.hypot(x - hi_x, y - hi_y) / (r_led * 1.15), 0.0, 1.0)
                if t < 0.48:
                    u = t / 0.48
                    r = lerp(c_hi[0], c_mid[0], u) / 255.0
                    g = lerp(c_hi[1], c_mid[1], u) / 255.0
                    b = lerp(c_hi[2], c_mid[2], u) / 255.0
                else:
                    u = (t - 0.48) / 0.52
                    r = lerp(c_mid[0], c_edge[0], u) / 255.0
                    g = lerp(c_mid[1], c_edge[1], u) / 255.0
                    b = lerp(c_mid[2], c_edge[2], u) / 255.0
                col = blend_over(col, (r, g, b, cov))

            buf[idx] = int(clamp(col[0]) * 255 + 0.5)
            buf[idx + 1] = int(clamp(col[1]) * 255 + 0.5)
            buf[idx + 2] = int(clamp(col[2]) * 255 + 0.5)
            buf[idx + 3] = int(clamp(col[3]) * 255 + 0.5)
            idx += 4

    write_png_rgba(filepath, size, size, bytes(buf))


# =============================================================================
# 3. AUTHENTIC ELEKTRONIKA-004 GEOMETRIC VECTOR FONT ENGINE (1:1 WITH STAND)
# =============================================================================
GLYPHS = {
    "A": "M2,18 L14.5,2 L27,18 M6.5,12.5 L22.5,12.5",
    "B": "M2,2 L21,2 Q26.5,2 26.5,6 Q26.5,10 21,10 L2,10 M2,10 L22,10 Q27,10 27,14 Q27,18 22,18 L2,18 L2,2",
    "C": "M27,2 L7,2 Q2,2 2,7 L2,13 Q2,18 7,18 L27,18",
    "D": "M2,2 L20,2 Q27,2 27,9 L27,11 Q27,18 20,18 L2,18 Z",
    "E": "M27,2 L2,2 L2,18 L27,18 M2,10 L23,10",
    "F": "M27,2 L2,2 L2,18 M2,10 L22,10",
    "G": "M27,2 L7,2 Q2,2 2,7 L2,13 Q2,18 7,18 L27,18 L27,10 L14.5,10",
    "H": "M2,2 L2,18 M27,2 L27,18 M2,10 L27,10",
    "I": "M7,2 L7,18",
    "J": "M24,2 L24,13 Q24,18 18,18 L7,18 Q2,18 2,14",
    "K": "M2,2 L2,18 M2,10 L11,10 L27,2 M11,10 L27,18",
    "L": "M2,2 L2,18 L27,18",
    "M": "M2,18 L2,2 L14.5,17 L27,2 L27,18",
    "N": "M2,18 L2,2 L27,18 L27,2",
    "O": "M7,2 L22,2 Q27,2 27,7 L27,13 Q27,18 22,18 L7,18 Q2,18 2,13 L2,7 Q2,2 7,2 Z",
    "P": "M2,18 L2,2 L21.5,2 Q27,2 27,6.5 Q27,11 21.5,11 L2,11",
    "Q": "M7,2 L22,2 Q27,2 27,7 L27,13 Q27,18 22,18 L7,18 Q2,18 2,13 L2,7 Q2,2 7,2 Z M18,13.5 L27.5,20",
    "R": "M2,18 L2,2 L21.5,2 Q27,2 27,6.5 Q27,11 21.5,11 L2,11 M16,11 L27,18",
    "S": "M27,2 L7,2 Q2,2 2,6 Q2,10 7,10 L22,10 Q27,10 27,14 Q27,18 22,18 L2,18",
    "T": "M2,2 L27,2 M14.5,2 L14.5,18",
    "U": "M2,2 L2,13 Q2,18 7,18 L22,18 Q27,18 27,13 L27,2",
    "V": "M2,2 L14.5,18 L27,2",
    "W": "M2,2 L8,18 L14.5,6.5 L21,18 L27,2",
    "X": "M2,2 L27,18 M27,2 L2,18",
    "Y": "M2,2 L14.5,10.5 L27,2 M14.5,10.5 L14.5,18",
    "Z": "M2,2 L27,2 L2,18 L27,18",
    "Ц": "M2,2 L2,18 L27.5,18 M24.2,2 L24.2,18 M27.5,18 L27.5,22.2",
    "Ф": "M14.5,1 L14.5,19 M7,4.2 L22,4.2 Q27,4.2 27,9.2 L27,10.8 Q27,15.8 22,15.8 L7,15.8 Q2,15.8 2,10.8 L2,9.2 Q2,4.2 7,4.2 Z",
    "Э": "M2,2 L22,2 Q27,2 27,7 L27,13 Q27,18 22,18 L2,18 M5,10 L27,10",
    "Л": "M2,18 L14.5,2 L27,18",
    "И": "M2,2 L2,18 L27,2 L27,18",
    "Й": "M2,2 L2,18 L27,2 L27,18 M9.5,-2.6 Q14.5,0.6 19.5,-2.6",
    "П": "M2,18 L2,2 L27,2 L27,18",
    "У": "M2,2 L2,8 Q2,11 5.5,11 L27,11 M27,2 L27,13.5 Q27,18 22,18 L2,18",
    "Ь": "M2,2 L2,18 L21,18 Q27,18 27,13.8 Q27,9.5 21,9.5 L2,9.5",
    "Ы": "M2,2 L2,18 L15,18 Q19.5,18 19.5,13.8 Q19.5,9.5 15,9.5 L2,9.5 M26.5,2 L26.5,18",
    "З": "M2,2 L21,2 Q26.5,2 26.5,6 Q26.5,10 21,10 L9,10 M21,10 Q27,10 27,14 Q27,18 21,18 L2,18",
    "Г": "M2,18 L2,2 L27,2",
    "Д": "M1,21.5 L1,18 L28,18 L28,21.5 M5,18 L7.5,2 L24,2 L24,18",
    "Ш": "M2,2 L2,18 L27,18 L27,2 M14.5,2 L14.5,18",
    "Я": "M27,18 L27,2 L8,2 Q2,2 2,6.5 Q2,11 8,11 L27,11 M11.5,11 L2,18",
    "0": "M7,2 L22,2 Q27,2 27,7 L27,13 Q27,18 22,18 L7,18 Q2,18 2,13 L2,7 Q2,2 7,2 Z",
    "4": "M2,2 L2,8.5 Q2,11.5 5.5,11.5 L27,11.5 M27,2 L27,18",
    "-": "M3,10 L17,10",
    "/": "M3,18 L17,2",
    "•": "M7.5,10 A1.5,1.5 0 1,0 10.5,10 A1.5,1.5 0 1,0 7.5,10",
    "&": "M22,18 L5.5,6.5 Q3,4.8 5.5,2.5 Q8,1 13,1 Q18.5,1 18.5,4.2 Q18.5,7.2 14,8.8 L5,12.5 Q2,14 4.5,16.8 Q7,18.2 13,18.2 L24,11.8",
    " ": "",
}

CYRILLIC_ALIAS = {
    "А": "A", "В": "B", "Е": "E", "К": "K", "М": "M",
    "Н": "H", "О": "O", "Р": "P", "С": "C", "Т": "T", "Х": "X",
}
GLYPH_WIDTH = {"I": 14, "-": 20, "/": 20, "•": 18, " ": 16}


def render_vector_text_svg(text: str, target_h: float, sw: float, stroke_hex: str = "#1c1e21") -> str:
    """Render standalone SVG label using the Elektronika-004 geometric font."""
    up = text.upper()
    tracking = 5.5
    x = 2.0
    paths = []
    for raw_ch in up:
        ch = CYRILLIC_ALIAS.get(raw_ch, raw_ch)
        w = GLYPH_WIDTH.get(ch, 29)
        d = GLYPHS.get(ch)
        if d:
            paths.append(f'  <path d="{d}" transform="translate({x:.1f}, 3.5)" />')
        x += w + tracking

    total_w = max(14.0, x - tracking + 2.0)
    total_h = 26.5
    px_w = (total_w / 20.0) * target_h
    px_h = (total_h / 20.0) * target_h

    body = "\n".join(paths)
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{px_w:.1f}" height="{px_h:.1f}" '
        f'viewBox="0 0 {total_w:.1f} {total_h}" fill="none" stroke="{stroke_hex}" '
        f'stroke-width="{sw}" stroke-linecap="round" stroke-linejoin="round">\n'
        f"{body}\n"
        f"</svg>\n"
    )


# =============================================================================
# 4. ALL STANDALONE SVG ICONS (EXACT GEOMETRY FROM THE APPROVED STAND)
# =============================================================================
ICONS_SVG = {
    "logo_cifrotronika.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 44 44" fill="none" stroke="#1c1e21">
  <rect x="2.5" y="2.5" width="39" height="39" stroke-width="2" />
  <circle cx="22" cy="22" r="14.5" stroke-width="1.6" />
  <path d="M14.5 13.5 L14.5 27.5 L30.2 27.5 M27 13.5 L27 27.5 M30.2 27.5 L30.2 31.4" stroke-width="3.2" stroke-linecap="square" stroke-linejoin="miter" />
</svg>
""",
    "icon_play_forward.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 42 34" fill="none" stroke="#1c1e21" stroke-width="2.1" stroke-linecap="round" stroke-linejoin="round">
  <circle cx="9.5" cy="8.5" r="5" />
  <circle cx="22.5" cy="8.5" r="5" />
  <line x1="9.5" y1="13.5" x2="22.5" y2="13.5" />
  <line x1="16" y1="13.5" x2="16" y2="27" />
  <polygon fill="#1c1e21" stroke="none" points="16,31.5 12.6,26 19.4,26" />
  <line x1="20.5" y1="22" x2="29" y2="22" />
  <polygon points="39,22 29,16.5 29,27.5" />
</svg>
""",
    "icon_stop.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 28 28" fill="none" stroke="#1c1e21" stroke-width="2.1" stroke-linejoin="round">
  <defs><clipPath id="stop-clip"><circle cx="14" cy="14" r="10.5" /></clipPath></defs>
  <polygon clip-path="url(#stop-clip)" points="5.5,9.1 22.5,9.1 14,23.8" />
  <circle cx="14" cy="14" r="10.5" />
</svg>
""",
    "icon_record.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 28 30" fill="none" stroke="#1c1e21" stroke-width="2.1" stroke-linecap="round" stroke-linejoin="round">
  <circle cx="8" cy="8" r="4.8" />
  <circle cx="20" cy="8" r="4.8" />
  <line x1="8" y1="12.8" x2="20" y2="12.8" />
  <line x1="14" y1="27.5" x2="14" y2="15.2" />
  <polyline points="10.5,19 14,15 17.5,19" />
</svg>
""",
    "icon_power.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 28 28" fill="none" stroke="#1c1e21" stroke-width="2.1" stroke-linecap="round">
  <circle cx="14" cy="14" r="10" />
  <line x1="14" y1="7.5" x2="14" y2="20.5" />
</svg>
""",
    "icon_gear.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="#1c1e21" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round">
  <circle cx="12" cy="12" r="3" />
  <path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09a1.65 1.65 0 0 0-1-1.51 1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09a1.65 1.65 0 0 0 1.51-1 1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33h.01a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51h.01a1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82v.01a1.65 1.65 0 0 0 1.51 1H21a2 2 0 1 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z" />
</svg>
""",
    "icon_gain_match.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 40 20" fill="none" stroke="#1c1e21" stroke-width="1.8" stroke-linejoin="round" stroke-linecap="round">
  <polygon points="12,4 4,10 12,16" />
  <line x1="15.5" y1="10" x2="18.5" y2="10" />
  <line x1="21.5" y1="10" x2="24.5" y2="10" />
  <polygon points="28,4 36,10 28,16" />
</svg>
""",
    "icon_stereo_mix.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 28 28" fill="none" stroke="#1c1e21" stroke-width="1.9" stroke-linecap="round">
  <line x1="5" y1="4.5" x2="5" y2="23.5" />
  <circle cx="15.5" cy="14" r="9.2" />
  <circle cx="13.2" cy="14" r="3.6" />
  <circle cx="17.8" cy="14" r="3.6" />
</svg>
""",
    "icon_wow_tension.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 28 28" fill="none" stroke="#1c1e21" stroke-width="1.9" stroke-linejoin="round">
  <circle cx="14" cy="14" r="10.5" />
  <polyline points="3.6,14 9.5,14 14,23.8 18.5,14 24.4,14" />
</svg>
""",
    "icon_noise_wedge.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 28 16" fill="none" stroke="#1c1e21" stroke-width="1.8" stroke-linejoin="round" stroke-linecap="round">
  <polygon points="2,14 2,7 24,14" />
  <line x1="24" y1="1.5" x2="24" y2="11" />
  <polyline points="21.5,8.5 24,11.3 26.5,8.5" />
</svg>
""",
    "icon_speed_9.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 34 14" fill="none">
  <path d="M1 12 L15 12 L15 10.2 L11.5 10.2 L11.5 3.6 L4.5 3.6 L4.5 10.2 L1 10.2 Z" fill="#1c1e21" />
  <text x="18" y="11.5" font-family="monospace" font-size="10.5" font-weight="700" fill="#1c1e21">9</text>
</svg>
""",
    "icon_speed_19.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 34 14" fill="none">
  <path d="M1 12 L15 12 L15 10.2 L11.5 10.2 L11.5 7.4 L4.5 7.4 L4.5 10.2 L1 10.2 Z" fill="#1c1e21" />
  <text x="18" y="11.5" font-family="monospace" font-size="10.5" font-weight="700" fill="#1c1e21">19</text>
</svg>
""",
    "icon_speed_38.svg": """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 34 14" fill="none">
  <path d="M1 12 L15 12 L15 10.2 L11.5 10.2 L11.5 7.4 L4.5 7.4 L4.5 10.2 L1 10.2 Z" fill="#1c1e21" />
  <text x="18" y="11.5" font-family="monospace" font-size="10.5" font-weight="700" fill="#1c1e21">38</text>
</svg>
""",
}

LABELS_RU = {
    "title_cifrotronika_004.svg": ("ЦИФРОТРОНИКА-004", 12.2, 2.2, "#1c1e21"),
    "subtitle_profiler.svg":      ("ПРОФАЙЛЕР МАГНИТНОЙ ЛЕНТЫ", 5.8, 1.9, "#5c616a"),
    "stereo.svg":                 ("-СТЕРЕО", 8.4, 2.1, "#f24e1e"),
    "power_set.svg":              ("СЕТЬ", 6.8, 2.2, "#1c1e21"),
    "clip_pik.svg":               ("ПИК", 6.2, 2.2, "#1c1e21"),
    "ch_lk.svg":                  ("ЛК", 5.4, 2.2, "#5c616a"),
    "ch_pk.svg":                  ("ПК", 5.4, 2.2, "#5c616a"),
    "mol.svg":                    ("MOL", 6.0, 2.2, "#1c1e21"),
    "section_record_level.svg":   ("УРОВЕНЬ ЗАПИСИ", 8.5, 2.1, "#1c1e21"),
    "knob_in.svg":                ("ВХОД", 6.8, 2.1, "#1c1e21"),
    "btn_match.svg":              ("СВЯЗЬ", 6.5, 2.1, "#1c1e21"),
    "knob_out.svg":               ("ВЫХОД", 6.8, 2.1, "#1c1e21"),
    "knob_mix.svg":               ("МИКС", 6.5, 2.1, "#1c1e21"),
    "section_reproduce_path.svg": ("ТРАКТ ВОСПРОИЗВЕДЕНИЯ", 8.2, 2.1, "#1c1e21"),
    "wow_detonaciya.svg":         ("ДЕТОНАЦИЯ", 6.8, 2.1, "#1c1e21"),
    "noise_shum.svg":             ("ШУМ ЛЕНТЫ", 6.8, 2.1, "#1c1e21"),
    "drawer_settings.svg":        ("НАСТРОЙКИ ТРАКТА", 8.0, 2.1, "#1c1e21"),
    "footer_ussr.svg":            ("СДЕЛАНО В СССР", 6.6, 1.9, "#5c616a"),
    "footer_specs.svg":           ("ЭЛЕКТРОННОЕ УПРАВЛЕНИЕ • 4 МАГНИТНЫЕ ГОЛОВКИ • РЕВЕРС", 6.0, 1.8, "#5c616a"),
}

LABELS_EN = {
    "title_cifrotronika_004.svg": ("CIFROTRONIKA-004", 12.2, 2.2, "#1c1e21"),
    "subtitle_profiler.svg":      ("MAGNETIC TAPE PROFILER", 5.8, 1.9, "#5c616a"),
    "stereo.svg":                 ("-STEREO", 8.4, 2.1, "#f24e1e"),
    "power_set.svg":              ("POWER", 6.8, 2.2, "#1c1e21"),
    "clip_pik.svg":               ("CLIP", 6.2, 2.2, "#1c1e21"),
    "ch_lk.svg":                  ("L", 5.4, 2.2, "#5c616a"),
    "ch_pk.svg":                  ("R", 5.4, 2.2, "#5c616a"),
    "mol.svg":                    ("MOL", 6.0, 2.2, "#1c1e21"),
    "section_record_level.svg":   ("RECORD LEVEL", 8.5, 2.1, "#1c1e21"),
    "knob_in.svg":                ("DRIVE / IN", 6.8, 2.1, "#1c1e21"),
    "btn_match.svg":              ("MATCH", 6.5, 2.1, "#1c1e21"),
    "knob_out.svg":               ("OUTPUT", 6.8, 2.1, "#1c1e21"),
    "knob_mix.svg":               ("DRY/WET", 6.5, 2.1, "#1c1e21"),
    "section_reproduce_path.svg": ("REPRODUCE PATH", 8.2, 2.1, "#1c1e21"),
    "wow_detonaciya.svg":         ("WOW & FLUTTER", 6.8, 2.1, "#1c1e21"),
    "noise_shum.svg":             ("TAPE NOISE", 6.8, 2.1, "#1c1e21"),
    "drawer_settings.svg":        ("ADVANCED DSP", 8.0, 2.1, "#1c1e21"),
    "footer_ussr.svg":            ("MADE IN USSR", 6.6, 1.9, "#5c616a"),
    "footer_specs.svg":           ("ELECTRONIC CONTROL • 4 MAGNETIC HEADS • REVERSE", 6.0, 1.8, "#5c616a"),
}


# =============================================================================
# 5. JUCE C++ DESIGN TOKENS, LOOKANDFEEL_V4 & CMAKE SNIPPET
# =============================================================================
DESIGN_TOKENS_H = r"""#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

namespace CifrotronikaUI
{
    // ---- Loft Bead-Blasted Aluminum Palette ----
    inline const juce::Colour kChassisBase     { 0xFFDCDFE2 };
    inline const juce::Colour kChassisBorder   { 0xFFB8BDC4 };
    inline const juce::Colour kHairline        { 0x24181C22 }; // rgba(24,28,34,0.14)
    inline const juce::Colour kHairlineStrong  { 0x3D181C22 }; // rgba(24,28,34,0.24)
    inline const juce::Colour kInkMain         { 0xFF1C1E21 };
    inline const juce::Colour kInkDim          { 0xFF5C616A };

    // ---- Teenage Engineering Accent LEDs & Pointer ----
    inline const juce::Colour kTeOrange        { 0xFFF24E1E };
    inline const juce::Colour kTeGreen         { 0xFF22C55E };
    inline const juce::Colour kTeAmber         { 0xFFF59E0B };
    inline const juce::Colour kTeRed           { 0xFFEF231C };

    // ---- Dual Recessed OLED Palette ----
    inline const juce::Colour kOledBg          { 0xFF05070A };
    inline const juce::Colour kOledTrack       { 0xFF10151C };
    inline const juce::Colour kOledWhite       { 0xFFE8F4FF };
    inline const juce::Colour kOledRed         { 0xFFFF3326 };
    inline const juce::Colour kOledDim         { 0x73CDE4FF };
    inline const juce::Colour kOledGlassEdgeHi { 0x3DBEE8FF };
    inline const juce::Colour kOledGlassEdgeLo { 0x1F82C3FF };

    // ---- Layout Metrics (1:1 with Web Stand) ----
    constexpr int   kBaseWidth        = 960;
    constexpr int   kCollapsedHeight  = 576;
    constexpr int   kExpandedHeight   = 748;
    constexpr float kHeaderSplitLeft  = 1.22f; // 1.22fr / 1.0fr shared header grid
    constexpr int   kMainOledHeight   = 146;
    constexpr int   kThdOledHeight    = 36;
    constexpr int   kBezelColWidth    = 58;
    constexpr float kClipHoldSeconds  = 1.8f;
    constexpr float kMolThdPercent    = 3.0f;

    // ---- Exact Meter & Parameter Mapping Helpers ----
    inline float dbfsToNorm (float dbfs) noexcept
    {
        return juce::jlimit (0.0f, 1.0f, (dbfs + 60.0f) / 60.0f);
    }

    // ANSI C16.5 VU (-20..+3 VU) with 0 VU placed at 68.5% width (Elektronika-004 geometry)
    inline float vuToNorm (float vu) noexcept
    {
        const float clamped = juce::jlimit (-20.0f, 3.0f, vu);
        if (clamped <= 0.0f)
            return ((clamped + 20.0f) / 20.0f) * 0.685f;
        return 0.685f + (clamped / 3.0f) * (1.0f - 0.685f);
    }

    // Two-color THD scale (0..10%) with 3.0% MOL placed at 62% width
    inline float thdToNorm (float thdPct) noexcept
    {
        const float clamped = juce::jlimit (0.0f, 10.0f, thdPct);
        if (clamped <= 3.0f)
            return (clamped / 3.0f) * 0.62f;
        return 0.62f + ((clamped - 3.0f) / 7.0f) * 0.38f;
    }
}
"""

LOOKANDFEEL_H = r"""#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "CifrotronikaDesignTokens.h"

/**
 * CifrotronikaLookAndFeel
 * -----------------------
 * Drop-in JUCE LookAndFeel_V4 implementing the approved Цифротроника-004
 * TE Field loft-aluminum aesthetic:
 *   - Static downward-shadow rotary knobs (rotating orange pointer only)
 *   - Machined aluminum buttons & flat recessed DAW transport pills
 *   - Recessed OLED glass windows with cyan-white bevel refraction & 2px pixel grid
 *   - Teenage Engineering flush pinhole micro-LEDs
 */
class CifrotronikaLookAndFeel : public juce::LookAndFeel_V4
{
public:
    enum class LedColour { Off, Green, Orange, Amber, Red };

    CifrotronikaLookAndFeel()
    {
        setColour (juce::ComboBox::backgroundColourId, juce::Colour (0x0E181C22));
        setColour (juce::ComboBox::outlineColourId,    juce::Colour (0x3814181E));
        setColour (juce::ComboBox::textColourId,       CifrotronikaUI::kInkMain);
        setColour (juce::ComboBox::arrowColourId,      CifrotronikaUI::kInkMain);
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xFFE8EBEE));
        setColour (juce::PopupMenu::textColourId,       CifrotronikaUI::kInkMain);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, CifrotronikaUI::kInkMain);
        setColour (juce::PopupMenu::highlightedTextColourId,       juce::Colour (0xFFF2F5F8));
    }

    // Optional: assign baked 2x PNG knob bases from BinaryData for zero-cost static shadows
    void setBakedKnobImages (juce::Image lgBase, juce::Image mdBase)
    {
        knobLgBase = std::move (lgBase);
        knobMdBase = std::move (mdBase);
    }

    // ---- Rotary Knob: Fixed Downward Drop Shadow + Rotating Orange Pointer ----
    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                           float sliderPosProportional, float rotaryStartAngle,
                           float rotaryEndAngle, juce::Slider& slider) override
    {
        const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height);
        const float size  = juce::jmin (bounds.getWidth(), bounds.getHeight());
        const auto centre = bounds.getCentre();
        const bool isLarge = (size >= 68.0f);

        // 1. Radial tick marks (-135 deg .. +135 deg)
        const int tickCount = isLarge ? 21 : 15;
        const float rOuter  = size * 0.5f - 2.0f;
        const float rInner  = rOuter - (isLarge ? 5.0f : 4.2f);
        g.setColour (juce::Colour (0x57181C22));

        for (int i = 0; i < tickCount; ++i)
        {
            const float t = (float) i / (float) (tickCount - 1);
            const float angle = juce::jmap (t, rotaryStartAngle, rotaryEndAngle);
            const bool isMajor = (i == 0 || i == tickCount - 1 || i == tickCount / 2);
            const float rIn = isMajor ? (rInner - 1.5f) : rInner;

            const float s = std::sin (angle);
            const float c = -std::cos (angle);
            g.drawLine (centre.x + rIn * s, centre.y + rIn * c,
                        centre.x + rOuter * s, centre.y + rOuter * c,
                        isMajor ? 1.5f : 1.0f);
        }

        // 2. Static knob body (baked PNG if provided, otherwise procedural fallback)
        const float bodyDia = isLarge ? 54.0f : 42.0f;
        const float bodyRad = bodyDia * 0.5f;
        const auto& bakedImg = isLarge ? knobLgBase : knobMdBase;

        if (bakedImg.isValid())
        {
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImageWithin (bakedImg, x, y, width, height, juce::RectanglePlacement::centred);
        }
        else
        {
            auto bodyRect = juce::Rectangle<float> (bodyDia, bodyDia).withCentre (centre);
            juce::DropShadow shadow (juce::Colour (0x54000000), 12, { 0, 7 });
            juce::Path circlePath;
            circlePath.addEllipse (bodyRect);
            shadow.drawForPath (g, circlePath);

            juce::ColourGradient bodyGrad (juce::Colour (0xFFF4F6F8), bodyRect.getX(), bodyRect.getY(),
                                           juce::Colour (0xFFBFC5CC), bodyRect.getX(), bodyRect.getBottom(), false);
            bodyGrad.addColour (0.54, juce::Colour (0xFFD9DDE2));
            g.setGradientFill (bodyGrad);
            g.fillEllipse (bodyRect);

            g.setColour (juce::Colour (0x4714181E));
            g.drawEllipse (bodyRect, 1.0f);

            auto capRect = bodyRect.reduced (5.0f);
            juce::ColourGradient capGrad (juce::Colour (0xFFE5E8EC), capRect.getX(), capRect.getY(),
                                          juce::Colour (0xFFF1F3F5), capRect.getX(), capRect.getBottom(), false);
            g.setGradientFill (capGrad);
            g.fillEllipse (capRect);
            g.setColour (juce::Colour (0x1F14181E));
            g.drawEllipse (capRect, 1.0f);
        }

        // 3. Rotating orange indicator pointer ONLY
        const float angle = juce::jmap (sliderPosProportional, rotaryStartAngle, rotaryEndAngle);
        const float ptrW  = isLarge ? 2.6f : 2.4f;
        const float ptrH  = isLarge ? 13.0f : 10.0f;
        const float ptrY  = -bodyRad + (isLarge ? 5.0f : 4.0f);

        juce::Path pointer;
        pointer.addRoundedRectangle (-ptrW * 0.5f, ptrY, ptrW, ptrH, 1.2f);

        g.setColour (slider.isEnabled() ? CifrotronikaUI::kTeOrange
                                        : CifrotronikaUI::kTeOrange.withAlpha (0.45f));
        g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (centre.x, centre.y));
    }

    // ---- Tactile Machined Aluminum Button ----
    void drawButtonBackground (juce::Graphics& g, juce::Button& button,
                               const juce::Colour&, bool isHighlighted, bool isDown) override
    {
        auto r = button.getLocalBounds().toFloat().reduced (0.5f);
        const bool pressed = isDown || button.getToggleState();

        juce::Colour topCol = pressed ? juce::Colour (0xFFCFD4DA)
                                      : (isHighlighted ? juce::Colour (0xFFF3F5F7) : juce::Colour (0xFFECEFF2));
        juce::Colour botCol = pressed ? juce::Colour (0xFFDDE1E6)
                                      : (isHighlighted ? juce::Colour (0xFFDCE0E5) : juce::Colour (0xFFD5D9DE));

        juce::ColourGradient grad (topCol, r.getX(), r.getY(), botCol, r.getX(), r.getBottom(), false);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (r, 7.0f);

        g.setColour (juce::Colour (0x3814181E));
        g.drawRoundedRectangle (r, 7.0f, 1.0f);

        if (! pressed)
        {
            g.setColour (juce::Colour (0xD9FFFFFF));
            g.drawHorizontalLine ((int) r.getY() + 1, r.getX() + 6.0f, r.getRight() - 6.0f);
        }
    }

    // ---- Helper: Flush Teenage Engineering Micro-LED ----
    static void drawFlushMicroLed (juce::Graphics& g, juce::Point<float> centre,
                                   float diameter, LedColour state)
    {
        const float r = diameter * 0.5f;
        if (state != LedColour::Off)
        {
            juce::Colour glowCol = CifrotronikaUI::kTeOrange;
            if (state == LedColour::Green) glowCol = CifrotronikaUI::kTeGreen;
            if (state == LedColour::Amber) glowCol = CifrotronikaUI::kTeAmber;
            if (state == LedColour::Red)   glowCol = CifrotronikaUI::kTeRed;

            juce::ColourGradient bloom (glowCol.withAlpha (0.62f), centre.x, centre.y,
                                        glowCol.withAlpha (0.0f), centre.x + r * 3.0f, centre.y, true);
            g.setGradientFill (bloom);
            g.fillEllipse (centre.x - r * 3.0f, centre.y - r * 3.0f, r * 6.0f, r * 6.0f);

            juce::ColourGradient core (juce::Colours::white.interpolatedWith (glowCol, 0.25f),
                                       centre.x - r * 0.2f, centre.y - r * 0.2f,
                                       glowCol.darker (0.35f), centre.x + r, centre.y + r, true);
            g.setGradientFill (core);
            g.fillEllipse (centre.x - r, centre.y - r, diameter, diameter);
        }
        else
        {
            juce::ColourGradient offGrad (juce::Colour (0xFF484D55), centre.x - r * 0.2f, centre.y - r * 0.2f,
                                          juce::Colour (0xFF0E1013), centre.x + r, centre.y + r, true);
            g.setGradientFill (offGrad);
            g.fillEllipse (centre.x - r, centre.y - r, diameter, diameter);
        }
    }

    // ---- Helper: Recessed OLED Glass Window + Edge Refraction + 2px Pixel Grid ----
    static void drawOledGlassOverlay (juce::Graphics& g, juce::Rectangle<float> bounds)
    {
        // Subtle 2px pixel matrix grid
        g.setColour (juce::Colour (0x3D000000));
        for (float y = bounds.getY(); y < bounds.getBottom(); y += 2.0f)
            g.fillRect (bounds.getX(), y, bounds.getWidth(), 0.7f);

        g.setColour (juce::Colour (0x29000000));
        for (float x = bounds.getX(); x < bounds.getRight(); x += 2.0f)
            g.fillRect (x, bounds.getY(), 0.65f, bounds.getHeight());

        // Thick cover-glass inner cyan-white refraction bevel
        g.setColour (CifrotronikaUI::kOledGlassEdgeHi);
        g.drawRoundedRectangle (bounds.reduced (1.5f), 8.0f, 1.0f);

        // Angled specular sheen
        juce::ColourGradient sheen (juce::Colour (0x14DCF0FF), bounds.getX(), bounds.getY(),
                                    juce::Colours::transparentBlack, bounds.getX() + bounds.getWidth() * 0.42f,
                                    bounds.getBottom(), false);
        g.setGradientFill (sheen);
        g.fillRoundedRectangle (bounds, 9.0f);
    }

private:
    juce::Image knobLgBase;
    juce::Image knobMdBase;
};
"""

CMAKE_SNIPPET = r"""# Paste into your JUCE plugin CMakeLists.txt after juce_add_plugin(...)
juce_add_binary_data(CifrotronikaAssets
    NAMESPACE CifrotronikaBinary
    SOURCES
        # Baked PNGs (1x & 2x)
        png_baked/aluminum_beadblast_1x.png
        png_baked/aluminum_beadblast_2x.png
        png_baked/knob_lg_base_1x.png
        png_baked/knob_lg_base_2x.png
        png_baked/knob_md_base_1x.png
        png_baked/knob_md_base_2x.png
        png_baked/led_off_2x.png
        png_baked/led_green_2x.png
        png_baked/led_orange_2x.png
        png_baked/led_amber_2x.png
        png_baked/led_red_2x.png

        # SVG Icons
        svg/icons/logo_cifrotronika.svg
        svg/icons/icon_play_forward.svg
        svg/icons/icon_stop.svg
        svg/icons/icon_record.svg
        svg/icons/icon_power.svg
        svg/icons/icon_gear.svg
        svg/icons/icon_gain_match.svg
        svg/icons/icon_stereo_mix.svg
        svg/icons/icon_wow_tension.svg
        svg/icons/icon_noise_wedge.svg
        svg/icons/icon_speed_9.svg
        svg/icons/icon_speed_19.svg
        svg/icons/icon_speed_38.svg

        # RU Geometric Vector Labels
        svg/labels_ru/title_cifrotronika_004.svg
        svg/labels_ru/subtitle_profiler.svg
        svg/labels_ru/stereo.svg
        svg/labels_ru/power_set.svg
        svg/labels_ru/clip_pik.svg
        svg/labels_ru/ch_lk.svg
        svg/labels_ru/ch_pk.svg
        svg/labels_ru/mol.svg
        svg/labels_ru/section_record_level.svg
        svg/labels_ru/knob_in.svg
        svg/labels_ru/btn_match.svg
        svg/labels_ru/knob_out.svg
        svg/labels_ru/knob_mix.svg
        svg/labels_ru/section_reproduce_path.svg
        svg/labels_ru/wow_detonaciya.svg
        svg/labels_ru/noise_shum.svg
        svg/labels_ru/drawer_settings.svg
        svg/labels_ru/footer_ussr.svg
        svg/labels_ru/footer_specs.svg

        # EN Geometric Vector Labels
        svg/labels_en/title_cifrotronika_004.svg
        svg/labels_en/subtitle_profiler.svg
        svg/labels_en/stereo.svg
        svg/labels_en/power_set.svg
        svg/labels_en/clip_pik.svg
        svg/labels_en/ch_lk.svg
        svg/labels_en/ch_pk.svg
        svg/labels_en/mol.svg
        svg/labels_en/section_record_level.svg
        svg/labels_en/knob_in.svg
        svg/labels_en/btn_match.svg
        svg/labels_en/knob_out.svg
        svg/labels_en/knob_mix.svg
        svg/labels_en/section_reproduce_path.svg
        svg/labels_en/wow_detonaciya.svg
        svg/labels_en/noise_shum.svg
        svg/labels_en/drawer_settings.svg
        svg/labels_en/footer_ussr.svg
        svg/labels_en/footer_specs.svg
)

target_link_libraries(TapeDbVst PRIVATE CifrotronikaAssets)
"""

README_MD = """# Цифротроника-004 (TapeDbVst) — JUCE Asset Pack

Этот пакет содержит все векторные и запечённые графические ассеты, а также готовый каркас `JUCE LookAndFeel_V4`, полностью соответствующие утверждённому веб-стенду (`tapedbvst_gui_stand.html`).

## Структура пакета
- `svg/icons/` — логотип **«Ц»**, иконки транспорта DAW (`play`, `stop`, `record`), питание, шестерёнка, связь (`◁--▷`), стерео-микс, натяжение ленты, клин уровня шума и скорости `9 / 19 / 38` см/с.
- `svg/labels_ru/` и `svg/labels_en/` — все надписи интерфейса в оригинальной геометрической типографике «Электроники-004» для обеих локалей.
- `png_baked/` — бесшовные плитки пескоструйного алюминия (`1x`/`2x`), статичные базы ручек с фиксированной тенью вниз (`lg` 78px / `md` 60px, `1x`/`2x`) и утопленные микро-диоды TE (`off`, `green`, `orange`, `amber`, `red` в `2x`).
- `juce/` — `CifrotronikaDesignTokens.h`, `CifrotronikaLookAndFeel.h` и `CMakeLists_assets_snippet.cmake`.

## Быстрое подключение в JUCE
1. Скопируйте содержимое `cifrotronika_004_juce_pack/` в папку `assets/` вашего проекта.
2. Подключите `CMakeLists_assets_snippet.cmake` (или добавьте файлы в Projucer как Binary Resources).
3. В конструкторе вашего `AudioProcessorEditor`:
   ```cpp
   auto lgKnob = juce::ImageCache::getFromMemory(
       CifrotronikaBinary::knob_lg_base_2x_png,
       CifrotronikaBinary::knob_lg_base_2x_pngSize);
   auto mdKnob = juce::ImageCache::getFromMemory(
       CifrotronikaBinary::knob_md_base_2x_png,
       CifrotronikaBinary::knob_md_base_2x_pngSize);
   lookAndFeel.setBakedKnobImages(lgKnob, mdKnob);
   setLookAndFeel(&lookAndFeel);
   ```
4. Фон шасси заливается тайлом `aluminum_beadblast_2x.png` через `juce::FillType(tileImage, juce::AffineTransform::scale(0.5f))`.
5. Для рендеринга OLED-экранов (`VU/dBFS` и `КНИ/THD`) используйте математические функции `dbfsToNorm()`, `vuToNorm()`, `thdToNorm()` из `CifrotronikaDesignTokens.h` и накладывайте поверх `CifrotronikaLookAndFeel::drawOledGlassOverlay(g, oledBounds)`.
"""


# =============================================================================
# 6. BUILD PIPELINE & ZIP ARCHIVER
# =============================================================================
def write_text(rel_path: str, content: str) -> None:
    full = os.path.join(PACK_DIR, rel_path)
    os.makedirs(os.path.dirname(full), exist_ok=True)
    with open(full, "w", encoding="utf-8") as f:
        f.write(content)


def main() -> None:
    print("Building Цифротроника-004 JUCE Asset Pack...")

    # 1. Write SVG icons
    for name, svg in ICONS_SVG.items():
        write_text(os.path.join("svg", "icons", name), svg)

    # 2. Write RU & EN geometric vector labels
    for name, (txt, h, sw, col) in LABELS_RU.items():
        write_text(os.path.join("svg", "labels_ru", name), render_vector_text_svg(txt, h, sw, col))

    for name, (txt, h, sw, col) in LABELS_EN.items():
        write_text(os.path.join("svg", "labels_en", name), render_vector_text_svg(txt, h, sw, col))

    # 3. Bake 1x & 2x PNG assets
    png_dir = os.path.join(PACK_DIR, "png_baked")
    bake_beadblast_aluminum(os.path.join(png_dir, "aluminum_beadblast_1x.png"), 180, seed=4004)
    bake_beadblast_aluminum(os.path.join(png_dir, "aluminum_beadblast_2x.png"), 360, seed=4005)

    bake_knob_base(os.path.join(png_dir, "knob_lg_base_1x.png"), logical_size=78, body_diameter=54, scale=1)
    bake_knob_base(os.path.join(png_dir, "knob_lg_base_2x.png"), logical_size=78, body_diameter=54, scale=2)
    bake_knob_base(os.path.join(png_dir, "knob_md_base_1x.png"), logical_size=60, body_diameter=42, scale=1)
    bake_knob_base(os.path.join(png_dir, "knob_md_base_2x.png"), logical_size=60, body_diameter=42, scale=2)

    for mode in ("off", "green", "orange", "amber", "red"):
        bake_te_micro_led(os.path.join(png_dir, f"led_{mode}_2x.png"), mode=mode, size=44)

    # 4. Write JUCE C++ headers, CMake snippet & README
    write_text(os.path.join("juce", "CifrotronikaDesignTokens.h"), DESIGN_TOKENS_H)
    write_text(os.path.join("juce", "CifrotronikaLookAndFeel.h"), LOOKANDFEEL_H)
    write_text(os.path.join("juce", "CMakeLists_assets_snippet.cmake"), CMAKE_SNIPPET)
    write_text("README_JUCE.md", README_MD)

    # 4b. Include the self-contained web stand if placed next to this script
    stand_file = "tapedbvst_gui_stand.html"
    if os.path.isfile(stand_file):
        stand_dst = os.path.join(PACK_DIR, "web_stand", stand_file)
        os.makedirs(os.path.dirname(stand_dst), exist_ok=True)
        shutil.copy2(stand_file, stand_dst)
        print(f"Included web stand -> {stand_dst}")

    # 5. Pack everything into a clean ZIP archive
    file_count = 0
    with zipfile.ZipFile(ZIP_NAME, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for root, _, files in os.walk(PACK_DIR):
            for fname in sorted(files):
                abs_path = os.path.join(root, fname)
                arc_name = os.path.relpath(abs_path, os.path.dirname(PACK_DIR))
                zf.write(abs_path, arc_name)
                file_count += 1

    print(f"Done! Generated {file_count} files -> {PACK_DIR}/ and {ZIP_NAME}")


if __name__ == "__main__":
    main()