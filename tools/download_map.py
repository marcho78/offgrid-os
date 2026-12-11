#!/usr/bin/env python3
"""
LilyOS Offline Map Tile Downloader
----------------------------------
Downloads free, no-API-key 256x256 Web Mercator XYZ tiles to a MicroSD card folder
(/maps/<style>/{z}/{x}/{y}.jpg or .png) for LilyOS on LILYGO T-Deck Plus.

Styles:
  dark   - High-contrast Dark Mode Street Map (Esri Streets styled dark via ImageMagick;
           falls back to Esri Dark Gray Canvas if ImageMagick is not installed)
  street - Esri World Street Map (native JPEG, fast 12 ms decode on ESP32-S3)
  topo   - Esri World Topo Map (contours, terrain & trails, native JPEG)
  osm    - OpenStreetMap Standard
  sat    - Esri World Imagery Satellite (native JPEG)
"""

import argparse
import hashlib
import io
import math
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

HAS_MAGICK = shutil.which("magick") is not None

STYLES = {
    "dark": {
        "url": "https://server.arcgisonline.com/ArcGIS/rest/services/World_Street_Map/MapServer/tile/{z}/{y}/{x}",
        "fallback_url": "https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer/tile/{z}/{y}/{x}",
        "ext": "jpg",
        "dark_filter": True,
        "desc": "Dark Mode Street Map (Esri Streets dark-styled JPEG)",
    },
    "street": {
        "url": "https://server.arcgisonline.com/ArcGIS/rest/services/World_Street_Map/MapServer/tile/{z}/{y}/{x}",
        "ext": "jpg",
        "dark_filter": False,
        "desc": "Esri World Street Map (native JPEG)",
    },
    "topo": {
        "url": "https://server.arcgisonline.com/ArcGIS/rest/services/World_Topo_Map/MapServer/tile/{z}/{y}/{x}",
        "ext": "jpg",
        "dark_filter": False,
        "desc": "Esri World Topo Map (terrain & trails, native JPEG)",
    },
    "osm": {
        "url": "https://tile.openstreetmap.org/{z}/{x}/{y}.png",
        "ext": "png",
        "dark_filter": False,
        "desc": "OpenStreetMap Standard (PNG)",
    },
    "sat": {
        "url": "https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/{z}/{y}/{x}",
        "ext": "jpg",
        "dark_filter": False,
        "desc": "Esri World Imagery Satellite (native JPEG)",
    },
}


def lat_lon_to_tile(lat_deg: float, lon_deg: float, zoom: int) -> tuple[int, int]:
    lat_deg = max(-85.05112878, min(85.05112878, lat_deg))
    n = 1 << zoom
    x = int(math.floor((lon_deg + 180.0) / 360.0 * n))
    lat_rad = math.radians(lat_deg)
    y = int(
        math.floor(
            (1.0 - math.log(math.tan(lat_rad) + 1.0 / math.cos(lat_rad)) / math.pi)
            * 0.5
            * n
        )
    )
    x = max(0, min(n - 1, x))
    y = max(0, min(n - 1, y))
    return x, y


def bbox_from_center(lat: float, lon: float, radius_km: float) -> tuple[float, float, float, float]:
    dlat = radius_km / 111.32
    dlon = radius_km / (111.32 * max(0.1, math.cos(math.radians(lat))))
    return (lat - dlat, lon - dlon, lat + dlat, lon + dlon)


def collect_tiles(
    min_lat: float, min_lon: float, max_lat: float, max_lon: float, zmin: int, zmax: int
) -> list[tuple[int, int, int]]:
    tiles = []
    for z in range(zmin, zmax + 1):
        x0, y0 = lat_lon_to_tile(max_lat, min_lon, z)
        x1, y1 = lat_lon_to_tile(min_lat, max_lon, z)
        if x0 > x1:
            x0, x1 = x1, x0
        if y0 > y1:
            y0, y1 = y1, y0
        for x in range(x0, x1 + 1):
            for y in range(y0, y1 + 1):
                tiles.append((z, x, y))
    return tiles


def fetch_tile(url: str, timeout: float = 15.0) -> bytes:
    req = urllib.request.Request(
        url,
        headers={
            "User-Agent": "LilyOS-TDeckPlus/0.5 (Offline handheld map tool)",
            "Accept": "image/jpeg,image/png,*/*",
        },
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read()


def apply_dark_style_jpeg(raw_jpg: bytes, quality: int = 80) -> bytes:
    proc = subprocess.run(
        [
            "magick",
            "jpg:-",
            "-modulate",
            "100,55,100",
            "-negate",
            "-modulate",
            "85,120,0",
            "-level",
            "4%,96%",
            "-sampling-factor",
            "4:2:0",
            "-strip",
            "-quality",
            str(quality),
            "jpg:-",
        ],
        input=raw_jpg,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=True,
    )
    return proc.stdout


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Download free offline slippy-map tiles for LilyOS MicroSD (/maps/<style>/z/x/y)."
    )
    parser.add_argument("--lat", type=float, help="Center latitude (degrees)")
    parser.add_argument("--lon", type=float, help="Center longitude (degrees)")
    parser.add_argument("--radius-km", type=float, default=25.0, help="Radius in km (default: 25)")
    parser.add_argument(
        "--bbox",
        type=float,
        nargs=4,
        metavar=("MIN_LAT", "MIN_LON", "MAX_LAT", "MAX_LON"),
        help="Bounding box instead of --lat/--lon/--radius-km",
    )
    parser.add_argument("--min-zoom", type=int, default=4, help="Min zoom level (default: 4)")
    parser.add_argument("--max-zoom", type=int, default=14, help="Max zoom level (default: 14)")
    parser.add_argument(
        "--style",
        choices=sorted(STYLES.keys()),
        default="dark",
        help="Map tile style (default: dark)",
    )
    parser.add_argument(
        "--out",
        default="./maps",
        help="Destination /maps root folder (e.g. /run/media/$USER/SD/maps)",
    )
    parser.add_argument(
        "--delay-ms",
        type=int,
        default=60,
        help="Polite delay between requests in ms (default: 60)",
    )
    parser.add_argument("--jpeg-quality", type=int, default=78, help="JPEG quality 1-95 (default: 78)")
    parser.add_argument("--dry-run", action="store_true", help="Show tile count & estimated size only")

    args = parser.parse_args()

    if args.bbox:
        min_lat, min_lon, max_lat, max_lon = args.bbox
    elif args.lat is not None and args.lon is not None:
        min_lat, min_lon, max_lat, max_lon = bbox_from_center(args.lat, args.lon, args.radius_km)
    else:
        parser.error("Provide either --lat and --lon, or --bbox MIN_LAT MIN_LON MAX_LAT MAX_LON")

    if args.min_zoom < 2 or args.max_zoom > 16 or args.min_zoom > args.max_zoom:
        parser.error("Zoom must satisfy 2 <= min-zoom <= max-zoom <= 16")

    style_cfg = STYLES[args.style]
    use_dark_filter = bool(style_cfg.get("dark_filter")) and HAS_MAGICK
    url_tpl = (
        style_cfg["url"]
        if (not style_cfg.get("dark_filter") or HAS_MAGICK)
        else style_cfg["fallback_url"]
    )
    out_ext = style_cfg["ext"]

    tiles = collect_tiles(min_lat, min_lon, max_lat, max_lon, args.min_zoom, args.max_zoom)
    est_kb = len(tiles) * (10 if out_ext == "jpg" else 16)
    style_dir = os.path.join(args.out, args.style)

    print(f"Style:       {args.style} — {style_cfg['desc']}")
    if style_cfg.get("dark_filter") and not HAS_MAGICK:
        print("Note:        ImageMagick 'magick' not found; using Esri Dark Gray Canvas fallback.")
    print(f"Region:      lat [{min_lat:.4f}, {max_lat:.4f}], lon [{min_lon:.4f}, {max_lon:.4f}]")
    print(f"Zoom levels: Z{args.min_zoom}..Z{args.max_zoom}")
    print(f"Tiles:       {len(tiles):,} ({out_ext.upper()}, est. ~{est_kb / 1024.0:.1f} MB)")
    print(f"Target dir:  {style_dir}")

    if args.dry_run:
        return 0

    os.makedirs(style_dir, exist_ok=True)
    downloaded = 0
    skipped = 0
    failed = 0
    consecutive_failures = 0
    first_hashes: set[str] = set()
    t0 = time.monotonic()

    for idx, (z, x, y) in enumerate(tiles, start=1):
        tile_dir = os.path.join(style_dir, str(z), str(x))
        tile_path = os.path.join(tile_dir, f"{y}.{out_ext}")
        if os.path.exists(tile_path) and os.path.getsize(tile_path) > 0:
            skipped += 1
            continue

        os.makedirs(tile_dir, exist_ok=True)
        url = url_tpl.format(z=z, x=x, y=y)
        try:
            raw = fetch_tile(url)
            if len(raw) < 200 or not (raw[:2] == b"\xff\xd8" or raw[:4] == b"\x89PNG"):
                raise ValueError(f"unexpected tile payload ({len(raw)} bytes)")

            if use_dark_filter:
                raw = apply_dark_style_jpeg(raw, quality=args.jpeg_quality)

            # Detect broken tile servers returning identical API-key error tiles
            if downloaded < 12:
                first_hashes.add(hashlib.md5(raw).hexdigest())
                if downloaded == 11 and len(first_hashes) == 1:
                    print("\nAborting: tile server returned 12 identical placeholder tiles (possible API key error).")
                    return 1

            with open(tile_path, "wb") as f:
                f.write(raw)
            downloaded += 1
            consecutive_failures = 0
        except (urllib.error.URLError, OSError, ValueError, subprocess.CalledProcessError) as exc:
            failed += 1
            consecutive_failures += 1
            if failed <= 5:
                print(f"\n  [warn] Z{z}/{x}/{y} failed: {exc}")
            if downloaded == 0 and consecutive_failures >= 5:
                print("\nAborting: no network connectivity to tile server.")
                return 1

        if idx % 10 == 0 or idx == len(tiles):
            elapsed = max(0.01, time.monotonic() - t0)
            rate = downloaded / elapsed if downloaded > 0 else 0.0
            pct = 100.0 * idx / len(tiles)
            print(
                f"\r[{pct:5.1f}%] {idx}/{len(tiles)} | dl={downloaded} skip={skipped} err={failed} ({rate:.1f}/s)",
                end="",
                flush=True,
            )

        if args.delay_ms > 0:
            time.sleep(args.delay_ms / 1000.0)

    print(f"\nDone! Downloaded {downloaded:,}, skipped {skipped:,}, errors {failed:,}.")
    print(f"Copy '{args.out}' to the root of your T-Deck Plus MicroSD card as '/maps'.")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
