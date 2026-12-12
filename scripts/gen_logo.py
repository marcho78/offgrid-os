#!/usr/bin/env python3
"""
Generate razor-sharp supersampled ARGB8888 Off Grid OS brand emblems for LVGL 9
plus a high-res PNG preview for visual inspection.

Outputs:
  - lib/ui_kit/src/offgrid_logo_data.c  (offgrid_logo_60, offgrid_logo_36)
  - lib/ui_kit/include/lily/ui/logo.hpp
"""

import math
import pathlib
import struct
import zlib

SS = 4  # 4x4 supersampling per pixel (16 samples/px)


def clamp(v, lo=0.0, hi=1.0):
    return lo if v < lo else (hi if v > hi else v)


def smoothstep(e0, e1, x):
    t = clamp((x - e0) / (e1 - e0))
    return t * t * (3.0 - 2.0 * t)


def lerp(a, b, t):
    return a + (b - a) * t


def lerp_rgb(c1, c2, t):
    t = clamp(t)
    return (lerp(c1[0], c2[0], t), lerp(c1[1], c2[1], t), lerp(c1[2], c2[2], t))


def blend_over(dst, src_rgb, src_a):
    """Standard Porter-Duff src-over in premultiplied/straight float RGBA."""
    sa = clamp(src_a)
    if sa <= 0.0:
        return dst
    dr, dg, db, da = dst
    out_a = sa + da * (1.0 - sa)
    if out_a <= 1e-6:
        return (0.0, 0.0, 0.0, 0.0)
    out_r = (src_rgb[0] * sa + dr * da * (1.0 - sa)) / out_a
    out_g = (src_rgb[1] * sa + dg * da * (1.0 - sa)) / out_a
    out_b = (src_rgb[2] * sa + db * da * (1.0 - sa)) / out_a
    return (out_r, out_g, out_b, out_a)


def sd_segment(px, py, ax, ay, bx, by):
    pax, pay = px - ax, py - ay
    bax, bay = bx - ax, by - ay
    h = clamp((pax * bax + pay * bay) / max(1e-9, bax * bax + bay * bay))
    dx = pax - bax * h
    dy = pay - bay * h
    return math.hypot(dx, dy)


def sd_arc(px, py, cx, cy, radius, a0_deg, a1_deg, half_thick):
    """Distance to a circular arc with rounded endcaps (angles in standard screen math: 0=+X, 90=-Y/up)."""
    # Convert screen coords (y down) to math coords (y up)
    x = px - cx
    y = -(py - cy)
    r = math.hypot(x, y)
    ang = math.degrees(math.atan2(y, x)) % 360.0

    # Normalize span [a0, a1] where a1 >= a0
    span = (a1_deg - a0_deg) % 360.0
    rel = (ang - a0_deg) % 360.0

    if rel <= span:
        d = abs(r - radius)
    else:
        # Distance to nearest endpoint
        r0 = math.radians(a0_deg)
        r1 = math.radians(a1_deg)
        p0x, p0y = math.cos(r0) * radius, math.sin(r0) * radius
        p1x, p1y = math.cos(r1) * radius, math.sin(r1) * radius
        d = min(math.hypot(x - p0x, y - p0y), math.hypot(x - p1x, y - p1y))

    return d - half_thick


def eval_logo_sample(u, v, aa):
    """
    Evaluate logo RGBA at normalized coords u,v in [-1, 1] (y down).
    Concept: Clean Google-style broken-grid signal ring + 3-node off-grid mesh peak
    radiating live RF arcs out the open top-right portal.
    """
    col = (0.0, 0.0, 0.0, 0.0)

    # Palette (Material 3 / Google-inspired vibrant accents tuned for #0A0E10 OLED)
    CYAN = (90.0 / 255.0, 215.0 / 255.0, 240.0 / 255.0)
    SKY = (76.0 / 255.0, 158.0 / 255.0, 255.0 / 255.0)
    MINT = (76.0 / 255.0, 217.0 / 255.0, 100.0 / 255.0)
    AMBER = (255.0 / 255.0, 168.0 / 255.0, 58.0 / 255.0)
    WHITE = (242.0 / 255.0, 247.0 / 255.0, 250.0 / 255.0)
    ICE = (198.0 / 255.0, 240.0 / 255.0, 250.0 / 255.0)

    # Subtle radial soft glow behind center core (adds depth on dark OLED)
    rc = math.hypot(u, v)
    glow_a = 0.14 * math.exp(-3.8 * rc * rc)
    col = blend_over(col, CYAN, glow_a)

    ring_r = 0.76
    ring_ht = 0.092

    # 1. Top-Left sweeping arc (96 deg -> 212 deg): Cyan -> Electric Sky gradient
    d1 = sd_arc(u, v, 0.0, 0.0, ring_r, 96.0, 212.0, ring_ht)
    a1 = 1.0 - smoothstep(-aa, aa, d1)
    if a1 > 0.0:
        ang = math.degrees(math.atan2(-v, u)) % 360.0
        t = clamp((ang - 96.0) / 116.0)
        col = blend_over(col, lerp_rgb(CYAN, SKY, t), a1)

    # 2. Bottom sweeping arc (238 deg -> 350 deg): Mesh Mint -> Cyan-Mint gradient
    d2 = sd_arc(u, v, 0.0, 0.0, ring_r, 238.0, 350.0, ring_ht)
    a2 = 1.0 - smoothstep(-aa, aa, d2)
    if a2 > 0.0:
        ang = math.degrees(math.atan2(-v, u)) % 360.0
        t = clamp((ang - 238.0) / 112.0)
        col = blend_over(col, lerp_rgb(MINT, (72.0 / 255.0, 224.0 / 255.0, 180.0 / 255.0), t), a2)

    # 3. Escaping RF Signal Waves out the open top-right "Off-Grid" portal
    # Concentric arcs centered cleanly at the inner core, stepping cleanly outward!
    ox, oy = 0.02, -0.02
    d_w1 = sd_arc(u, v, ox, oy, 0.48, 16.0, 74.0, 0.072)
    a_w1 = 1.0 - smoothstep(-aa, aa, d_w1)
    if a_w1 > 0.0:
        col = blend_over(col, AMBER, a_w1)

    d_w2 = sd_arc(u, v, 0.0, 0.0, ring_r, 14.0, 74.0, ring_ht * 0.92)
    a_w2 = 1.0 - smoothstep(-aa, aa, d_w2)
    if a_w2 > 0.0:
        col = blend_over(col, CYAN, a_w2)

    # 4. Inner 3-Node Off-Grid Mesh Peak / Compass Triad (balanced symmetrically)
    n_top = (0.00, -0.11)
    n_bl = (-0.28, 0.25)
    n_br = (0.28, 0.25)

    # Mesh struts connecting the 3 nodes (crisp ice-white)
    strut_ht = 0.048
    d_s1 = sd_segment(u, v, n_bl[0], n_bl[1], n_top[0], n_top[1]) - strut_ht
    d_s2 = sd_segment(u, v, n_br[0], n_br[1], n_top[0], n_top[1]) - strut_ht
    d_s3 = sd_segment(u, v, n_bl[0], n_bl[1], n_br[0], n_br[1]) - (strut_ht * 0.85)
    d_struts = min(d_s1, d_s2, d_s3)
    a_struts = 1.0 - smoothstep(-aa, aa, d_struts)
    if a_struts > 0.0:
        col = blend_over(col, ICE, a_struts * 0.92)

    # Three geometric mesh nodes (with crisp colored cores)
    for (nx, ny), nr, nc in [
        (n_bl, 0.115, SKY),
        (n_br, 0.115, MINT),
        (n_top, 0.140, WHITE),
    ]:
        dn = math.hypot(u - nx, v - ny) - nr
        an = 1.0 - smoothstep(-aa, aa, dn)
        if an > 0.0:
            col = blend_over(col, nc, an)

    # Subtle glowing cyan center dot on the apex beacon node
    d_dot = math.hypot(u - n_top[0], v - n_top[1]) - 0.055
    a_dot = 1.0 - smoothstep(-aa, aa, d_dot)
    if a_dot > 0.0:
        col = blend_over(col, CYAN, a_dot)

    return col


def render_image(size):
    """Returns flat list of (r, g, b, a) uint8 tuples of length size*size."""
    aa = 1.6 / size
    pixels = []
    for py in range(size):
        for px in range(size):
            # Premultiplied accumulation across SSxSS subsamples for crisp AA
            pr = pg = pb = pa = 0.0
            for sy in range(SS):
                for sx in range(SS):
                    u = ((px + (sx + 0.5) / SS) / size) * 2.0 - 1.0
                    v = ((py + (sy + 0.5) / SS) / size) * 2.0 - 1.0
                    r, g, b, a = eval_logo_sample(u, v, aa)
                    pr += r * a
                    pg += g * a
                    pb += b * a
                    pa += a
            n = float(SS * SS)
            pa /= n
            if pa > 1e-5:
                r = clamp(pr / (n * pa))
                g = clamp(pg / (n * pa))
                b = clamp(pb / (n * pa))
            else:
                r = g = b = 0.0
            pixels.append((
                int(round(r * 255.0)),
                int(round(g * 255.0)),
                int(round(b * 255.0)),
                int(round(clamp(pa) * 255.0)),
            ))
    return pixels


def write_png(path, w, h, rgba_pixels, bg_rgb=None):
    """Minimal zero-dependency PNG writer."""
    def chunk(tag, data):
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    raw = bytearray()
    for y in range(h):
        raw.append(0)  # Filter None
        for x in range(w):
            r, g, b, a = rgba_pixels[y * w + x]
            if bg_rgb is not None:
                af = a / 255.0
                r = int(round(r * af + bg_rgb[0] * (1.0 - af)))
                g = int(round(g * af + bg_rgb[1] * (1.0 - af)))
                b = int(round(b * af + bg_rgb[2] * (1.0 - af)))
                a = 255
            raw.extend((r, g, b, a))

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", ihdr)
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    pathlib.Path(path).write_bytes(png)


def format_c_array(name, size, pixels):
    # LVGL 9 LV_COLOR_FORMAT_ARGB8888 is {blue, green, red, alpha} per pixel
    bs = []
    for r, g, b, a in pixels:
        bs.extend((b, g, r, a))
    lines = [f"static const uint8_t {name}_map[{len(bs)}] = {{"]
    for i in range(0, len(bs), 16):
        chunk = ", ".join(f"0x{v:02X}" for v in bs[i : i + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append(f"const lv_image_dsc_t {name} = {{")
    lines.append("    .header = {")
    lines.append("        .magic = LV_IMAGE_HEADER_MAGIC,")
    lines.append("        .cf = LV_COLOR_FORMAT_ARGB8888,")
    lines.append("        .flags = 0,")
    lines.append(f"        .w = {size},")
    lines.append(f"        .h = {size},")
    lines.append(f"        .stride = {size * 4},")
    lines.append("    },")
    lines.append(f"    .data_size = sizeof({name}_map),")
    lines.append(f"    .data = {name}_map,")
    lines.append("};")
    return "\n".join(lines)


def main():
    p60 = render_image(60)
    p36 = render_image(36)
    p256 = render_image(256)

    c_src = [
        "/* Auto-generated by scripts/gen_logo.py — do not hand edit */",
        "#include <lvgl.h>",
        "",
        format_c_array("offgrid_logo_60", 60, p60),
        "",
        format_c_array("offgrid_logo_36", 36, p36),
        "",
    ]
    pathlib.Path("lib/ui_kit/src/offgrid_logo_data.c").write_text("\n".join(c_src), encoding="utf-8")

    hpp = """#pragma once

#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_image_dsc_t offgrid_logo_60;
extern const lv_image_dsc_t offgrid_logo_36;

#ifdef __cplusplus
}
#endif
"""
    pathlib.Path("lib/ui_kit/include/lily/ui/logo.hpp").write_text(hpp, encoding="utf-8")

    # Save visual preview on #0A0E10 OLED background to scratch dir
    preview_dir = pathlib.Path(
        "/home/marcho/.gemini/antigravity-cli/brain/c5ef59e1-4a56-4438-a9b9-9cf2f1af2d8d/scratch"
    )
    preview_dir.mkdir(parents=True, exist_ok=True)
    write_png(preview_dir / "offgrid_logo_256.png", 256, 256, p256, bg_rgb=(10, 14, 16))
    write_png(preview_dir / "offgrid_logo_60.png", 60, 60, p60, bg_rgb=(10, 14, 16))
    print("Generated offgrid_logo_60 (14.4 KB) and offgrid_logo_36 (5.2 KB) + previews!")


if __name__ == "__main__":
    main()
