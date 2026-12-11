#!/usr/bin/env python3
"""Generate crisp 8x-supersampled LVGL 9 A8 alpha-mask icons matching the LilyOS UI concept."""
import math
import os


def dist_seg(px, py, ax, ay, bx, by):
    vx, vy = bx - ax, by - ay
    wx, wy = px - ax, py - ay
    l2 = vx * vx + vy * vy
    if l2 <= 1e-9:
        return math.hypot(px - ax, py - ay)
    t = max(0.0, min(1.0, (wx * vx + wy * vy) / l2))
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy))


def dist_rrect(px, py, x0, y0, x1, y1, r):
    cx, cy = (x0 + x1) * 0.5, (y0 + y1) * 0.5
    hx, hy = (x1 - x0) * 0.5 - r, (y1 - y0) * 0.5 - r
    dx = abs(px - cx) - max(0.0, hx)
    dy = abs(py - cy) - max(0.0, hy)
    return math.hypot(max(dx, 0.0), max(dy, 0.0)) + min(max(dx, dy), 0.0) - r


def dist_circle(px, py, cx, cy, r):
    return math.hypot(px - cx, py - cy) - r


def dist_arc(px, py, cx, cy, r, a0_deg, a1_deg):
    # Angle in standard screen coords (0=right, 90=down)
    ang = math.degrees(math.atan2(py - cy, px - cx)) % 360.0
    a0 = a0_deg % 360.0
    a1 = a1_deg % 360.0
    in_arc = (a0 <= ang <= a1) if a0 <= a1 else (ang >= a0 or ang <= a1)
    if in_arc:
        return abs(math.hypot(px - cx, py - cy) - r)
    p0 = (cx + r * math.cos(math.radians(a0)), cy + r * math.sin(math.radians(a0)))
    p1 = (cx + r * math.cos(math.radians(a1)), cy + r * math.sin(math.radians(a1)))
    return min(math.hypot(px - p0[0], py - p0[1]), math.hypot(px - p1[0], py - p1[1]))


def dist_poly_fill(px, py, pts):
    # Inside test via ray casting + distance to edges
    inside = False
    n = len(pts)
    min_d = 1e9
    for i in range(n):
        ax, ay = pts[i]
        bx, by = pts[(i + 1) % n]
        min_d = min(min_d, dist_seg(px, py, ax, ay, bx, by))
        if ((ay > py) != (by > py)) and (px < (bx - ax) * (py - ay) / (by - ay + 1e-12) + ax):
            inside = not inside
    return -min_d if inside else min_d


def render_sdf(w, h, sdf_fn, view=24.0):
    ss = 6
    out = []
    for y in range(h):
        for x in range(w):
            cov = 0
            for sy in range(ss):
                py = ((y + (sy + 0.5) / ss) / h) * view
                for sx in range(ss):
                    px = ((x + (sx + 0.5) / ss) / w) * view
                    if sdf_fn(px, py) <= 0.0:
                        cov += 1
            out.append(int(round(255.0 * cov / (ss * ss))))
    return out


# All icon SDFs authored in a 24x24 viewBox (matching the concept SVGs)
def icon_messages(x, y):
    sw = 1.15
    d_box = abs(dist_rrect(x, y, 3, 4, 21, 17, 2.2)) - sw
    # Speech tail bottom-left
    d_tail = min(dist_seg(x, y, 6, 17, 6, 21), dist_seg(x, y, 6, 21, 11, 17)) - sw
    # Cut interior gap between bubble bottom and tail
    d = min(d_box, d_tail)
    return d


def icon_radio(x, y):
    sw = 1.15
    d = dist_circle(x, y, 12, 12, 2.3)
    d = min(d, dist_arc(x, y, 12, 12, 5.2, 135, 225) - sw)
    d = min(d, dist_arc(x, y, 12, 12, 5.2, 315, 45) - sw)
    d = min(d, dist_arc(x, y, 12, 12, 9.0, 135, 225) - sw)
    d = min(d, dist_arc(x, y, 12, 12, 9.0, 315, 45) - sw)
    return d


def icon_gps(x, y):
    sw = 1.15
    d = abs(dist_circle(x, y, 12, 12, 7.0)) - sw
    d = min(d, dist_circle(x, y, 12, 12, 2.5))
    d = min(d, dist_seg(x, y, 12, 2, 12, 5.2) - sw)
    d = min(d, dist_seg(x, y, 12, 18.8, 12, 22) - sw)
    d = min(d, dist_seg(x, y, 2, 12, 5.2, 12) - sw)
    d = min(d, dist_seg(x, y, 18.8, 12, 22, 12) - sw)
    return d


def icon_sound(x, y):
    sw = 1.15
    # Speaker cone
    cone = [(3, 9), (7, 9), (12, 5), (12, 19), (7, 15), (3, 15)]
    d = dist_poly_fill(x, y, cone)
    d = min(d, dist_arc(x, y, 12, 12, 5.0, 315, 45) - sw)
    d = min(d, dist_arc(x, y, 12, 12, 8.6, 312, 48) - sw)
    return d


def icon_keyboard(x, y):
    sw = 1.15
    d = abs(dist_rrect(x, y, 2.5, 6, 21.5, 18, 2.5)) - sw
    for kx in (6.5, 10.2, 13.8, 17.5):
        d = min(d, dist_circle(x, y, kx, 10.2, 1.1))
    d = min(d, dist_seg(x, y, 7.5, 14.2, 16.5, 14.2) - sw)
    return d


def icon_settings(x, y):
    sw = 1.15
    # Clean gear: outer ring + 8 teeth + inner hole
    ring = abs(dist_circle(x, y, 12, 12, 6.2)) - 1.5
    teeth = 1e9
    for i in range(8):
        a = math.radians(i * 45.0)
        ax, ay = 12 + 6.6 * math.cos(a), 12 + 6.6 * math.sin(a)
        bx, by = 12 + 9.4 * math.cos(a), 12 + 9.4 * math.sin(a)
        teeth = min(teeth, dist_seg(x, y, ax, ay, bx, by) - 1.45)
    d = min(ring, teeth)
    return max(d, -(dist_circle(x, y, 12, 12, 3.0)))


def icon_apps(x, y):
    # 2x2 rounded squares (Apple/Material App Library icon)
    d1 = dist_rrect(x, y, 3.5, 3.5, 10.5, 10.5, 2.0)
    d2 = dist_rrect(x, y, 13.5, 3.5, 20.5, 10.5, 2.0)
    d3 = dist_rrect(x, y, 3.5, 13.5, 10.5, 20.5, 2.0)
    d4 = dist_rrect(x, y, 13.5, 13.5, 20.5, 20.5, 2.0)
    return min(d1, d2, d3, d4)


def icon_back(x, y):
    sw = 1.5
    return min(dist_seg(x, y, 15, 5.5, 8.5, 12), dist_seg(x, y, 8.5, 12, 15, 18.5)) - sw


def icon_chevron(x, y):
    sw = 1.5
    return min(dist_seg(x, y, 9, 5.5, 15.5, 12), dist_seg(x, y, 15.5, 12, 9, 18.5)) - sw


def icon_check(x, y):
    sw = 1.9
    return min(dist_seg(x, y, 4.5, 12.5, 9.5, 17.5), dist_seg(x, y, 9.5, 17.5, 19.5, 6.5)) - sw


def icon_search(x, y):
    sw = 1.35
    d = abs(dist_circle(x, y, 10.8, 10.8, 6.2)) - sw
    d = min(d, dist_seg(x, y, 15.4, 15.4, 20.2, 20.2) - sw)
    return d


def icon_bluetooth(x, y):
    sw = 1.15
    d = dist_seg(x, y, 12, 3, 12, 21) - sw
    d = min(d, dist_seg(x, y, 12, 3, 17.5, 7.8) - sw)
    d = min(d, dist_seg(x, y, 17.5, 7.8, 6.5, 16.2) - sw)
    d = min(d, dist_seg(x, y, 6.5, 7.8, 17.5, 16.2) - sw)
    d = min(d, dist_seg(x, y, 17.5, 16.2, 12, 21) - sw)
    return d


def icon_wifi(x, y):
    sw = 1.2
    d = dist_circle(x, y, 12, 19.2, 1.5)
    d = min(d, dist_arc(x, y, 12, 19.2, 5.2, 228, 312) - sw)
    d = min(d, dist_arc(x, y, 12, 19.2, 9.4, 228, 312) - sw)
    d = min(d, dist_arc(x, y, 12, 19.2, 13.6, 230, 310) - sw)
    return d


def icon_silent(x, y):
    sw = 1.15
    d = dist_arc(x, y, 12, 11, 5.5, 180, 360) - sw
    d = min(d, dist_seg(x, y, 6.5, 11, 6.5, 16.5) - sw)
    d = min(d, dist_seg(x, y, 17.5, 11, 17.5, 16.5) - sw)
    d = min(d, dist_seg(x, y, 4.5, 17.5, 19.5, 17.5) - sw)
    d = min(d, dist_circle(x, y, 12, 20.2, 1.4))
    d = min(d, dist_seg(x, y, 3.5, 3.5, 20.5, 20.5) - sw)
    return d


def icon_listen_only(x, y):
    sw = 1.15
    d = icon_radio(x, y)
    d = min(d, dist_seg(x, y, 3.5, 3.5, 20.5, 20.5) - sw)
    return d


def icon_sun(x, y):
    sw = 1.2
    d = abs(dist_circle(x, y, 12, 12, 4.0)) - sw
    for i in range(8):
        a = math.radians(i * 45.0)
        d = min(
            d,
            dist_seg(
                x, y,
                12 + 7.4 * math.cos(a), 12 + 7.4 * math.sin(a),
                12 + 9.8 * math.cos(a), 12 + 9.8 * math.sin(a),
            ) - sw,
        )
    return d


def icon_nav_arrow(x, y):
    pts = [(3, 11), (21, 3), (13, 21), (11, 13)]
    return dist_poly_fill(x, y, pts)


def icon_folder(x, y):
    sw = 1.15
    d = abs(dist_rrect(x, y, 3, 6.5, 21, 19.5, 2.0)) - sw
    d = min(d, dist_seg(x, y, 3, 7, 10, 7) - sw)
    d = min(d, dist_seg(x, y, 3, 4.5, 9.5, 4.5) - sw)
    d = min(d, dist_seg(x, y, 9.5, 4.5, 11.5, 6.5) - sw)
    return d


def icon_note(x, y):
    sw = 1.15
    d = abs(dist_rrect(x, y, 4.5, 3, 19.5, 21, 2.0)) - sw
    d = min(d, dist_seg(x, y, 8, 8.5, 16, 8.5) - sw)
    d = min(d, dist_seg(x, y, 8, 12.5, 16, 12.5) - sw)
    d = min(d, dist_seg(x, y, 8, 16.5, 13.5, 16.5) - sw)
    return d


def icon_battery(x, y):
    sw = 1.2
    d = abs(dist_rrect(x, y, 2, 6.5, 19.5, 17.5, 2.4)) - sw
    d = min(d, dist_seg(x, y, 21.8, 10, 21.8, 14) - 1.1)
    d = min(d, dist_rrect(x, y, 5, 9.5, 12.5, 14.5, 0.8))
    return d


def icon_sd(x, y):
    sw = 1.15
    d = abs(dist_rrect(x, y, 5.5, 3, 18.5, 21, 1.8)) - sw
    d = min(d, dist_seg(x, y, 9.5, 6.5, 9.5, 10) - sw)
    d = min(d, dist_seg(x, y, 12.5, 6.5, 12.5, 10) - sw)
    d = min(d, dist_seg(x, y, 15.5, 6.5, 15.5, 10) - sw)
    return d


def icon_info(x, y):
    sw = 1.15
    d = abs(dist_circle(x, y, 12, 12, 9.0)) - sw
    d = min(d, dist_circle(x, y, 12, 7.6, 1.25))
    d = min(d, dist_seg(x, y, 12, 11.2, 12, 16.8) - sw)
    return d


def icon_edit(x, y):
    sw = 1.15
    d = dist_seg(x, y, 5, 19, 17, 7) - sw
    d = min(d, dist_seg(x, y, 14.5, 4.5, 19.5, 9.5) - sw)
    d = min(d, dist_seg(x, y, 4, 20, 8.5, 19.5) - sw)
    return d


ICONS = [
    ("messages", 14, 14, icon_messages),
    ("radio", 14, 14, icon_radio),
    ("gps", 14, 14, icon_gps),
    ("sound", 14, 14, icon_sound),
    ("keyboard", 14, 14, icon_keyboard),
    ("settings", 14, 14, icon_settings),
    ("apps", 14, 14, icon_apps),
    ("back", 14, 14, icon_back),
    ("chevron", 12, 12, icon_chevron),
    ("check", 10, 10, icon_check),
    ("search", 12, 12, icon_search),
    ("bluetooth", 14, 14, icon_bluetooth),
    ("wifi", 14, 14, icon_wifi),
    ("silent", 14, 14, icon_silent),
    ("listen_only", 14, 14, icon_listen_only),
    ("sun", 14, 14, icon_sun),
    ("nav_arrow", 10, 10, icon_nav_arrow),
    ("folder", 14, 14, icon_folder),
    ("note", 14, 14, icon_note),
    ("battery", 14, 14, icon_battery),
    ("sd", 14, 14, icon_sd),
    ("info", 14, 14, icon_info),
    ("edit", 16, 16, icon_edit),
]


def main():
    out_c = "lib/ui_kit/src/icons_data.c"
    os.makedirs(os.path.dirname(out_c), exist_ok=True)
    lines = [
        "/* Auto-generated by scripts/gen_icons.py — do not hand edit */",
        "#include <lvgl.h>",
        "",
    ]
    total_bytes = 0
    for name, w, h, fn in ICONS:
        pixels = render_sdf(w, h, fn)
        total_bytes += len(pixels)
        lines.append(f"static const uint8_t lily_icon_{name}_map[{len(pixels)}] = {{")
        for row in range(0, len(pixels), 16):
            chunk = ", ".join(f"0x{b:02X}" for b in pixels[row : row + 16])
            lines.append(f"    {chunk},")
        lines.append("};")
        lines.append(f"const lv_image_dsc_t lily_icon_{name} = {{")
        lines.append("    .header = {")
        lines.append("        .magic = LV_IMAGE_HEADER_MAGIC,")
        lines.append("        .cf = LV_COLOR_FORMAT_A8,")
        lines.append("        .flags = 0,")
        lines.append(f"        .w = {w},")
        lines.append(f"        .h = {h},")
        lines.append(f"        .stride = {w},")
        lines.append("    },")
        lines.append(f"    .data_size = sizeof(lily_icon_{name}_map),")
        lines.append(f"    .data = lily_icon_{name}_map,")
        lines.append("};")
        lines.append("")

    open(out_c, "w").write("\n".join(lines))
    print(f"Generated {len(ICONS)} crisp A8 icons ({total_bytes} bytes total) -> {out_c}")


if __name__ == "__main__":
    main()
