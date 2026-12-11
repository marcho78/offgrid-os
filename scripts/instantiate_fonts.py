#!/usr/bin/env python3
"""Instantiate static TTF weights with tabular numerals (tnum) from WOFF2 sources."""
import os
import sys
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont


def apply_tnum_to_cmap(font: TTFont) -> int:
    """Substitute proportional digit glyphs (0-9) with tabular (tnum) glyphs if present."""
    if "GSUB" not in font:
        return 0
    gsub = font["GSUB"].table
    if not gsub.FeatureList or not gsub.LookupList:
        return 0

    tnum_lookups = []
    for rec in gsub.FeatureList.FeatureRecord:
        if rec.FeatureTag == "tnum":
            tnum_lookups.extend(rec.Feature.LookupListIndex)

    mapping = {}
    for idx in tnum_lookups:
        lookup = gsub.LookupList.Lookup[idx]
        for sub in lookup.SubTable:
            if hasattr(sub, "mapping") and isinstance(sub.mapping, dict):
                mapping.update(sub.mapping)

    if not mapping:
        return 0

    swapped = 0
    for table in font["cmap"].tables:
        if not table.isUnicode():
            continue
        for cp in range(ord("0"), ord("9") + 1):
            gname = table.cmap.get(cp)
            if gname and gname in mapping:
                table.cmap[cp] = mapping[gname]
                swapped += 1
    return swapped


def main() -> None:
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} <src_woff2_dir> <out_ttf_dir>", file=sys.stderr)
        sys.exit(1)

    src_dir, out_dir = sys.argv[1], sys.argv[2]
    os.makedirs(out_dir, exist_ok=True)

    inter_woff2 = os.path.join(src_dir, "Inter-Latin-Var.woff2")
    weights = [
        ("Inter-Light-300.ttf", 300),
        ("Inter-Regular-400.ttf", 400),
        ("Inter-Medium-500.ttf", 500),
        ("Inter-SemiBold-600.ttf", 600),
        ("Inter-Bold-700.ttf", 700),
    ]
    for fname, wght in weights:
        font = TTFont(inter_woff2)
        if "fvar" in font:
            instantiateVariableFont(font, {"wght": wght}, inplace=True)
        swapped = apply_tnum_to_cmap(font)
        font.flavor = None
        out_path = os.path.join(out_dir, fname)
        font.save(out_path)
        print(f"Saved {fname} (wght={wght}, tnum_swaps={swapped})")

    mono_woff2 = os.path.join(src_dir, "JetBrainsMono-Medium-Latin.woff2")
    mono = TTFont(mono_woff2)
    mono.flavor = None
    mono_out = os.path.join(out_dir, "JetBrainsMono-Medium.ttf")
    mono.save(mono_out)
    print(f"Saved JetBrainsMono-Medium.ttf")


if __name__ == "__main__":
    main()
