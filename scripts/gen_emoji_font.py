#!/usr/bin/env python3
"""
Generate a full-color 14x14 RGB565A8 LVGL 9 emoji fallback font from Google's
Noto Color Emoji (via PangoCairo supersampled rendering).

Outputs:
  - lib/ui_kit/src/fonts/lily_font_emoji_14.c
  - optional preview PNG when --preview <path> is passed
"""

import argparse
import pathlib
import struct
import sys
import zlib

import cairo
import gi

gi.require_version("Pango", "1.0")
gi.require_version("PangoCairo", "1.0")
from gi.repository import Pango, PangoCairo  # noqa: E402

GLYPH_W = 14
GLYPH_H = 14
ADV_W = 15
OFS_Y = -2
SUPERSAMPLE = 3  # 42x42 -> 14x14 crisp box downsample

# Curated ~250 high-frequency mesh, weather, coffee, chat, reaction & outdoor emojis
EMOJI_CHARS = (
    # Weather & sky
    "☀️🌤️⛅🌥️☁️🌦️🌧️⛈️🌩️🌨️❄️🌬️💨🌪️🌫️🌈☔⚡💧🌊🔥🌡️🌙⭐🌟✨💫🌎🌍🌏🌅🌄"
    # Coffee, food & drink
    "☕🍵🧋🍺🍻🍷🥃🍸🍾🥤🍕🍔🍟🌭🌮🌯🥪🥗🍝🍜🍣🍩🍪🎂🍰🍫🍎🍌🍊🍓🥑🥩🥓🥚🍳🥞🍿"
    # Faces & expressions
    "😀😃😄😁😆😅😂🤣😊😇🙂🙃😉😌😍🥰😘😋😛😜🤪🤨🧐🤓😎🤩🥳😏😒😞😔😟😕🙁☹️😣😖😫😩🥺😢😭😤😠😡🤬🤯😳🥵🥶😱😨😰😥😓🤗🤔🤭🤫🤥😶😐😑😬🙄😯😮😲🥱😴🤤😪😵🤐🥴🤢🤮🤧😷🤒🤕🤑🤠😈👻💀☠️👽👾🤖💩🤡"
    # Hands, gestures & people
    "👋🤚✋🖖👌🤌✌️🤞🤟🤘🤙👈👉👆👇☝️👍👎✊👊👏🙌🤝🙏💪🧠👀🗣️👤👥🏃🚴"
    # Hearts & symbols
    "❤️🧡💛💚💙💜🖤🤍🤎💔💕💞💓💗💖💘💝💯💢💥💦💬💤✅❌❓❔❕❗⚠️🚫⛔🛑🆘⭕🔴🟠🟡🟢🔵🟣⚫⚪🔺🔻🔸🔹♻️✔️✖️➕➖⬆️⬇️⬅️➡️🔄▶️⏸️⏹️🔊🔇🔔🔕📣📢"
    # Radio, tech, off-grid & nature
    "📡📻📱💻🖥️⌨️🔋🪫🔌💡🔦🕯️🔧🔨🛠️⚙️🧭🗺️📍📌🚩🏁🏔️⛰️🌋🏕️🏖️🏜️🏝️🌲🌳🌴🌵🌿🍀🍁🍂🍃🌸🌻🌹🐾🐶🐱🐻🦊🐺🦅🦉🐍🦈🐟🐝🦋🐢🐇🐰🐿️🦆🐸🐴🐷🐮🐔"
    # Transport, places & objects
    "🚗🚙🚕🚌🚐🚑🚒🚓🚚🚜🏍️🚲✈️🚁🛸🚀⛵🚤🚢⚓⛽🚦🚧🏠🏡🏢🏥⛺🔑🗝️🔒🔓🛡️🎯🏆🥇🎮🎲🎵🎶🎸🎤🎧📸📷🎥📺⏰⏱️⌛📅✉️📦📝✏️📖💰💵🎁🎈🎉🎊"
)


def unique_base_codepoints(s: str) -> list[int]:
    """Extract unique base codepoints (skipping FE0F/FE0E/ZWJ) sorted ascending."""
    seen: set[int] = set()
    cps: list[int] = []
    for ch in s:
        cp = ord(ch)
        if cp in (0xFE0F, 0xFE0E, 0x200D, 0x20E3) or cp < 0x80:
            continue
        if cp not in seen:
            seen.add(cp)
            cps.append(cp)
    cps.sort()
    return cps


def render_emoji_rgba(cp: int) -> list[tuple[int, int, int, int]] | None:
    """Render codepoint via PangoCairo (Noto Color Emoji) and downsample to 14x14 straight RGBA."""
    canvas_sz = 96
    surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, canvas_sz, canvas_sz)
    ctx = cairo.Context(surf)
    ctx.set_operator(cairo.OPERATOR_SOURCE)
    ctx.set_source_rgba(0, 0, 0, 0)
    ctx.paint()
    ctx.set_operator(cairo.OPERATOR_OVER)

    layout = PangoCairo.create_layout(ctx)
    layout.set_font_description(Pango.FontDescription("Noto Color Emoji 36"))
    # Append FE0F so text-default symbols like sun (2600) or heart (2764) render in full color
    text = chr(cp) + "\ufe0f"
    layout.set_text(text, -1)
    ctx.move_to(12, 12)
    PangoCairo.show_layout(ctx, layout)
    surf.flush()

    raw = bytes(surf.get_data())
    stride = surf.get_stride()

    # Find tight alpha bounding box of rendered glyph
    min_x, min_y = canvas_sz, canvas_sz
    max_x, max_y = -1, -1
    for y in range(canvas_sz):
        row_off = y * stride
        for x in range(canvas_sz):
            a = raw[row_off + x * 4 + 3]
            if a > 8:
                if x < min_x:
                    min_x = x
                if x > max_x:
                    max_x = x
                if y < min_y:
                    min_y = y
                if y > max_y:
                    max_y = y

    if max_x < min_x or max_y < min_y:
        return None

    bw = max_x - min_x + 1
    bh = max_y - min_y + 1
    side = max(bw, bh)
    # Center inside a square crop with 1px breathing pad
    pad = max(1, int(round(side * 0.04)))
    crop_side = side + pad * 2
    cx = (min_x + max_x + 1) / 2.0
    cy = (min_y + max_y + 1) / 2.0
    x0 = cx - crop_side / 2.0
    y0 = cy - crop_side / 2.0

    # Render scaled crop onto supersampled 42x42 surface using Cairo's high-quality filter
    ss_w = GLYPH_W * SUPERSAMPLE
    ss_h = GLYPH_H * SUPERSAMPLE
    dst_surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, ss_w, ss_h)
    dctx = cairo.Context(dst_surf)
    scale = ss_w / crop_side
    dctx.scale(scale, scale)
    dctx.set_source_surface(surf, -x0, -y0)
    dctx.get_source().set_filter(cairo.FILTER_BEST)
    dctx.paint()
    dst_surf.flush()

    sraw = bytes(dst_surf.get_data())
    sstride = dst_surf.get_stride()

    # Box-average 3x3 supersamples (premultiplied BGRA -> straight RGBA)
    out: list[tuple[int, int, int, int]] = []
    n_samples = SUPERSAMPLE * SUPERSAMPLE
    for gy in range(GLYPH_H):
        for gx in range(GLYPH_W):
            sb = sg = sr = sa = 0
            for sy in range(SUPERSAMPLE):
                row_off = (gy * SUPERSAMPLE + sy) * sstride
                for sx in range(SUPERSAMPLE):
                    px_off = row_off + (gx * SUPERSAMPLE + sx) * 4
                    sb += sraw[px_off]
                    sg += sraw[px_off + 1]
                    sr += sraw[px_off + 2]
                    sa += sraw[px_off + 3]
            a_avg = sa / n_samples
            a = min(255, int(round(a_avg)))
            if a <= 3:
                out.append((0, 0, 0, 0))
            else:
                # Un-premultiply cleanly
                r = min(255, int(round((sr / n_samples) * 255.0 / a_avg)))
                g = min(255, int(round((sg / n_samples) * 255.0 / a_avg)))
                b = min(255, int(round((sb / n_samples) * 255.0 / a_avg)))
                out.append((r, g, b, a))
    return out


def rgba_to_rgb565a8(pixels: list[tuple[int, int, int, int]]) -> bytes:
    """Encode 14x14 straight RGBA as LVGL 9 LV_COLOR_FORMAT_RGB565A8 (LE RGB565 plane + A8 plane)."""
    rgb_bytes = bytearray()
    alpha_bytes = bytearray()
    for r, g, b, a in pixels:
        rgb565 = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        rgb_bytes.append(rgb565 & 0xFF)
        rgb_bytes.append((rgb565 >> 8) & 0xFF)
        alpha_bytes.append(a)
    return bytes(rgb_bytes) + bytes(alpha_bytes)


def write_preview_png(path: pathlib.Path, glyphs: list[tuple[int, list[tuple[int, int, int, int]]]]):
    """Write a 3x-zoomed dark-background contact sheet PNG for visual verification."""
    cols = 16
    scale = 3
    cell = (GLYPH_W + 4) * scale
    rows = (len(glyphs) + cols - 1) // cols
    w = cols * cell
    h = rows * cell
    # Dark Off Grid OS background (#0E151B)
    bg = (0x0E, 0x15, 0x1B)
    buf = bytearray([bg[0], bg[1], bg[2]] * (w * h))

    for idx, (_, pixels) in enumerate(glyphs):
        col = idx % cols
        row = idx // cols
        ox = col * cell + 2 * scale
        oy = row * cell + 2 * scale
        for py in range(GLYPH_H):
            for px in range(GLYPH_W):
                r, g, b, a = pixels[py * GLYPH_W + px]
                if a == 0:
                    continue
                af = a / 255.0
                cr = int(round(r * af + bg[0] * (1.0 - af)))
                cg = int(round(g * af + bg[1] * (1.0 - af)))
                cb = int(round(b * af + bg[2] * (1.0 - af)))
                for dy in range(scale):
                    for dx in range(scale):
                        off = ((oy + py * scale + dy) * w + (ox + px * scale + dx)) * 3
                        buf[off] = cr
                        buf[off + 1] = cg
                        buf[off + 2] = cb

    def png_chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    raw_rows = bytearray()
    row_bytes = w * 3
    for y in range(h):
        raw_rows.append(0)
        raw_rows.extend(buf[y * row_bytes : (y + 1) * row_bytes])

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    png = (
        b"\x89PNG\r\n\x1a\n"
        + png_chunk(b"IHDR", ihdr)
        + png_chunk(b"IDAT", zlib.compress(bytes(raw_rows), 9))
        + png_chunk(b"IEND", b"")
    )
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def emit_c_file(path: pathlib.Path, glyphs: list[tuple[int, bytes]]):
    pixel_bytes = GLYPH_W * GLYPH_H * 3
    fallback_idx = 0
    for i, (cp, _) in enumerate(glyphs):
        if cp == 0x2728:  # sparkles ✨ as graceful unknown-emoji icon
            fallback_idx = i
            break

    lines = [
        "/* Auto-generated by scripts/gen_emoji_font.py — DO NOT EDIT BY HAND */",
        "#include <lvgl.h>",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        "extern const lv_font_t lily_font_inter_13_med;",
        "",
        f"#define LILY_EMOJI_W {GLYPH_W}",
        f"#define LILY_EMOJI_H {GLYPH_H}",
        f"#define LILY_EMOJI_ADV {ADV_W}",
        f"#define LILY_EMOJI_OFS_Y ({OFS_Y})",
        f"#define LILY_EMOJI_BYTES {pixel_bytes}",
        f"#define LILY_EMOJI_COUNT {len(glyphs)}",
        f"#define LILY_EMOJI_FALLBACK_IDX {fallback_idx}",
        "",
        "/* Flat RGB565A8 pixel atlas in Flash (0 bytes RAM) */",
        "static const uint8_t kEmojiAtlas[LILY_EMOJI_COUNT][LILY_EMOJI_BYTES] = {",
    ]

    for cp, blob in glyphs:
        hex_items = ",".join(f"0x{b:02X}" for b in blob)
        lines.append(f"  /* U+{cp:04X} */ {{{hex_items}}},")

    lines.append("};")
    lines.append("")
    lines.append("static const uint32_t kEmojiCodepoints[LILY_EMOJI_COUNT] = {")
    for i in range(0, len(glyphs), 10):
        chunk = glyphs[i : i + 10]
        lines.append("  " + ", ".join(f"0x{cp:04X}U" for cp, _ in chunk) + ",")
    lines.append("};")
    lines.append("")
    lines.append("static const lv_image_dsc_t kEmojiImgs[LILY_EMOJI_COUNT] = {")
    for i, (cp, _) in enumerate(glyphs):
        lines.append(
            f"  {{ .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, "
            f".flags = 0, .w = LILY_EMOJI_W, .h = LILY_EMOJI_H, .stride = LILY_EMOJI_W * 2, .reserved_2 = 0 }}, "
            f".data_size = LILY_EMOJI_BYTES, .data = kEmojiAtlas[{i}], .reserved = NULL, .reserved_2 = NULL }},"
        )
    lines.append("};")
    lines.append("")
    lines.append(
        """static int32_t find_emoji_idx(uint32_t cp) {
  int32_t lo = 0;
  int32_t hi = LILY_EMOJI_COUNT - 1;
  while (lo <= hi) {
    int32_t mid = lo + ((hi - lo) >> 1);
    uint32_t v = kEmojiCodepoints[mid];
    if (v == cp) return mid;
    if (v < cp) lo = mid + 1;
    else hi = mid - 1;
  }
  return -1;
}

static uint32_t map_smart_ascii(uint32_t cp) {
  switch (cp) {
    case 0x2018U: /* left single quote */
    case 0x2019U: /* right single quote / iOS apostrophe */
      return (uint32_t)'\\'';
    case 0x201CU: /* left double quote */
    case 0x201DU: /* right double quote */
      return (uint32_t)'"';
    case 0x2014U: /* em-dash */
      return (uint32_t)'-';
    case 0x00A0U: /* non-breaking space */
      return (uint32_t)' ';
    default:
      break;
  }
  /* Regional indicator flag letters (e.g., US flag -> "US") */
  if (cp >= 0x1F1E6U && cp <= 0x1F1FFU) {
    return (uint32_t)'A' + (cp - 0x1F1E6U);
  }
  return 0U;
}

static bool is_zero_width_modifier(uint32_t cp) {
  return (cp == 0xFE0FU || cp == 0xFE0EU || cp == 0x200DU || cp == 0x200BU || cp == 0x200CU ||
          cp == 0x20E3U || (cp >= 0x1F3FBU && cp <= 0x1F3FFU));
}

static bool is_emoji_unicode_block(uint32_t cp) {
  return ((cp >= 0x1F300U && cp <= 0x1FAFFU) || (cp >= 0x2600U && cp <= 0x27BFU) ||
          (cp >= 0x2300U && cp <= 0x23FFU) || (cp >= 0x2B00U && cp <= 0x2BFFU));
}

static bool emoji_get_glyph_dsc(const lv_font_t * font, lv_font_glyph_dsc_t * dsc_out,
                                uint32_t unicode, uint32_t unicode_next) {
  LV_UNUSED(font);
  LV_UNUSED(unicode_next);

  /* 1. Variation selectors, ZWJ, skin-tone modifiers -> zero-width (never draw placeholder box!) */
  if (is_zero_width_modifier(unicode)) {
    dsc_out->adv_w = 0;
    dsc_out->box_w = 0;
    dsc_out->box_h = 0;
    dsc_out->ofs_x = 0;
    dsc_out->ofs_y = 0;
    dsc_out->format = LV_FONT_GLYPH_FORMAT_NONE;
    dsc_out->is_placeholder = 0;
    return true;
  }

  /* 2. iOS/Desktop smart quotes, em-dash, NBSP & country flag letters -> clean ASCII via Inter */
  uint32_t ascii_cp = map_smart_ascii(unicode);
  if (ascii_cp != 0U) {
    return lily_font_inter_13_med.get_glyph_dsc(&lily_font_inter_13_med, dsc_out, ascii_cp, 0);
  }

  /* 3. Exact full-color Google Noto Emoji match */
  int32_t idx = find_emoji_idx(unicode);
  if (idx < 0 && is_emoji_unicode_block(unicode)) {
    /* Graceful sparkle icon for rare/unlisted emojis instead of an empty box */
    idx = LILY_EMOJI_FALLBACK_IDX;
  }
  if (idx < 0) return false;

  dsc_out->adv_w = LILY_EMOJI_ADV;
  dsc_out->box_w = LILY_EMOJI_W;
  dsc_out->box_h = LILY_EMOJI_H;
  dsc_out->ofs_x = 0;
  dsc_out->ofs_y = LILY_EMOJI_OFS_Y;
  dsc_out->format = LV_FONT_GLYPH_FORMAT_IMAGE;
  dsc_out->is_placeholder = 0;
  dsc_out->gid.src = &kEmojiImgs[idx];
  return true;
}

static const void * emoji_get_glyph_bitmap(lv_font_glyph_dsc_t * g_dsc, lv_draw_buf_t * draw_buf) {
  if (g_dsc->format == LV_FONT_GLYPH_FORMAT_IMAGE) {
    LV_UNUSED(draw_buf);
    return g_dsc->gid.src;
  }
  /* Forward smart-quote/flag ASCII glyphs to Inter 13 */
  const lv_font_t * saved = g_dsc->resolved_font;
  g_dsc->resolved_font = &lily_font_inter_13_med;
  const void * bmp = lily_font_inter_13_med.get_glyph_bitmap(g_dsc, draw_buf);
  g_dsc->resolved_font = saved;
  return bmp;
}

const lv_font_t lily_font_emoji_14 = {
  .get_glyph_dsc = emoji_get_glyph_dsc,
  .get_glyph_bitmap = emoji_get_glyph_bitmap,
  .release_glyph = NULL,
  .line_height = 15,
  .base_line = 3,
  .subpx = LV_FONT_SUBPX_NONE,
  .underline_position = -2,
  .underline_thickness = 1,
  .static_bitmap = 0,
  .dsc = NULL,
  .fallback = NULL,
  .user_data = NULL,
};
"""
    )

    path.write_text("\n".join(lines), encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="lib/ui_kit/src/fonts/lily_font_emoji_14.c")
    ap.add_argument("--preview", default="")
    args = ap.parse_args()

    cps = unique_base_codepoints(EMOJI_CHARS)
    rgba_glyphs: list[tuple[int, list[tuple[int, int, int, int]]]] = []
    bin_glyphs: list[tuple[int, bytes]] = []
    skipped = []

    for cp in cps:
        px = render_emoji_rgba(cp)
        if px is None:
            skipped.append(cp)
            continue
        rgba_glyphs.append((cp, px))
        bin_glyphs.append((cp, rgba_to_rgb565a8(px)))

    out_path = pathlib.Path(args.out)
    emit_c_file(out_path, bin_glyphs)
    total_kb = (len(bin_glyphs) * GLYPH_W * GLYPH_H * 3) / 1024.0
    print(f"Generated {out_path}: {len(bin_glyphs)} full-color 14x14 RGB565A8 emojis ({total_kb:.1f} KB flash, skipped {len(skipped)})")

    if args.preview:
        p = pathlib.Path(args.preview)
        write_preview_png(p, rgba_glyphs)
        print(f"Wrote preview contact sheet: {p}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
