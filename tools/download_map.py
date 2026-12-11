#!/usr/bin/env python3
"""
LilyOS Offline Map Tile Downloader
----------------------------------
Downloads standard 256x256 Web Mercator XYZ tiles to a MicroSD card folder
(/maps/<style>/{z}/{x}/{y}.jpg or .png) for use with LilyOS on LILYGO T-Deck Plus.

Examples:
  # Preview tile count & size for a 30 km radius around Los Angeles (Z8..Z14):
  python3 tools/download_map.py --lat 34.0522 --lon -118.2437 --radius-km 30 --dry-run

  # Download dark-mode map tiles directly to your mounted MicroSD card:
  python3 tools/download_map.py --lat 34.0522 --lon -118.2437 --radius-km 30 \
      --min-zoom 8 --max-zoom 14 --style dark --out /run/media/$USER/SDCARD/maps

  # Download topographic hiking map for a bounding box:
  python3 tools/download_map.py --bbox 33.6 -118.5 34.3 -117.6 \
      --min-zoom 9 --max-zoom 14 --style topo --out ./maps
"""

import argparse
import io
import math
import os
import sys
import time
import urllib.error
import urllib.request

try:
    from PIL import Image  # Optional: enables fast compact JPEG conversion

    HAS_PIL = True
except ImportError:
    HAS_PIL = False

STYLES = {
    "dark": {
        "url": "https://a.basemaps.cartocdn.com/dark_all/{z}/{x}/{y}.png",
        "native_ext": "png",
        "desc": "CartoDB Dark Matter (matches LilyOS dark theme)",
    },
    "voyager": {
        "url": "https://a.basemaps.cartocdn.com/rastertiles/voyager/{z}/{x}/{y}.png",
        "native_ext": "png",
        "desc": "CartoDB Voyager (clean street map)",
    },
    "osm": {
        "url": "https://tile.openstreetmap.org/{z}/{x}/{y}.png",
        "native_ext": "png",
        "desc": "OpenStreetMap Standard",
    },
    "topo": {
        "url": "https://a.tile.opentopomap.org/{z}/{x}/{y}.png",
        "native_ext": "png",
        "desc": "OpenTopoMap (contours & trails)",
    },
    "sat": {
        "url": "https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/{z}/{y}/{x}",
        "native_ext": "jpg",
        "desc": "Esri World Imagery (satellite)",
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
            "User-Agent": "LilyOS-OfflineMapDownloader/1.0 (LILYGO T-Deck Plus)",
            "Accept": "image/png,image/jpeg,*/*",
        },
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read()


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Download offline slippy-map tiles for LilyOS MicroSD (/maps/<style>/z/x/y)."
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
    parser.add_argument("--min-zoom", type=int, default=8, help="Min zoom level (default: 8)")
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
        "--format",
        choices=["auto", "jpg", "png"],
        default="auto",
        help="Saved tile format (auto uses fast JPEG if Pillow is installed, else native)",
    )
    parser.add_argument(
        "--delay-ms",
        type=int,
        default=120,
        help="Polite delay between requests in ms (default: 120)",
    )
    parser.add_argument("--jpeg-quality", type=int, default=82, help="JPEG quality 1-95 (default: 82)")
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
    if args.format == "auto":
        out_ext = "jpg" if (style_cfg["native_ext"] == "jpg" or HAS_PIL) else "png"
    elif args.format == "jpg":
        if style_cfg["native_ext"] != "jpg" and not HAS_PIL:
            print("Note: Pillow not installed; saving native .png (LilyOS supports PNG directly).")
            out_ext = "png"
        else:
            out_ext = "jpg"
    else:
        out_ext = "png"

    tiles = collect_tiles(min_lat, min_lon, max_lat, max_lon, args.min_zoom, args.max_zoom)
    est_kb = len(tiles) * (11 if out_ext == "jpg" else 16)
    style_dir = os.path.join(args.out, args.style)

    print(f"Style:       {args.style} — {style_cfg['desc']}")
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
    t0 = time.monotonic()

    for idx, (z, x, y) in enumerate(tiles, start=1):
        tile_dir = os.path.join(style_dir, str(z), str(x))
        tile_path = os.path.join(tile_dir, f"{y}.{out_ext}")
        if os.path.exists(tile_path) and os.path.getsize(tile_path) > 0:
            skipped += 1
            continue

        os.makedirs(tile_dir, exist_ok=True)
        url = style_cfg["url"].format(z=z, x=x, y=y)
        try:
            raw = fetch_tile(url)
            if out_ext == "jpg" and style_cfg["native_ext"] != "jpg" and HAS_PIL:
                img = Image.open(io.BytesIO(raw)).convert("RGB")
                buf = io.BytesIO()
                img.save(buf, format="JPEG", quality=args.jpeg_quality, optimize=True)
                raw = buf.getvalue()
            elif out_ext == "png" and style_cfg["native_ext"] != "png" and HAS_PIL:
                img = Image.open(io.BytesIO(raw)).convert("RGB")
                buf = io.BytesIO()
                img.save(buf, format="PNG", optimize=True)
                raw = buf.getvalue()

            with open(tile_path, "wb") as f:
                f.write(raw)
            downloaded += 1
            consecutive_failures = 0
        except (urllib.error.URLError, OSError, ValueError) as exc:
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
