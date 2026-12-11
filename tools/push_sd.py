#!/usr/bin/env python3
"""
LilyOS USB-CDC MicroSD File Uploader
------------------------------------
Pushes any local directory (e.g. downloaded offline map tiles or Lua apps) directly
onto the LILYGO T-Deck Plus MicroSD card over its existing USB cable (/dev/ttyACM0)
without removing the SD card. Verifies every file with IEEE CRC32 and skips unchanged files.

Examples:
  # Query live GPS fix from the connected T-Deck Plus:
  python3 tools/push_sd.py --port /dev/ttyACM0 --query-gps

  # Push downloaded map tiles directly to /maps on the T-Deck Plus SD card:
  python3 tools/push_sd.py --port /dev/ttyACM0 ./maps /maps
"""

import argparse
import os
import sys
import time
import zlib
import serial


def read_line_matching(ser: serial.Serial, prefixes: tuple[str, ...], timeout: float = 5.0) -> str:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        raw = ser.readline()
        if not raw:
            continue
        line = raw.decode("utf-8", errors="replace").strip()
        if any(line.startswith(p) for p in prefixes):
            return line
    return ""


def query_gps(ser: serial.Serial) -> tuple[bool, float, float]:
    ser.reset_input_buffer()
    ser.write(b"\x02G\n")
    ser.flush()
    resp = read_line_matching(ser, ("GPS ",), timeout=3.0)
    if not resp:
        return (False, 0.0, 0.0)
    parts = resp.split()
    if len(parts) != 4:
        return (False, 0.0, 0.0)
    has_fix = parts[1] == "1"
    lat = int(parts[2]) / 1e7
    lon = int(parts[3]) / 1e7
    return (has_fix, lat, lon)


def wipe_remote_dir(ser: serial.Serial, remote_path: str) -> bool:
    ser.reset_input_buffer()
    ser.write(f"\x02X {remote_path}\n".encode("utf-8"))
    ser.flush()
    resp = read_line_matching(ser, ("OK", "ERR "), timeout=30.0)
    return resp == "OK"


def remote_file_size(ser: serial.Serial, remote_path: str) -> int:
    ser.reset_input_buffer()
    ser.write(f"\x02S {remote_path}\n".encode("utf-8"))
    ser.flush()
    resp = read_line_matching(ser, ("SZ ",), timeout=3.0)
    if not resp:
        return -1
    try:
        return int(resp.split()[1])
    except (IndexError, ValueError):
        return -1


def upload_file(ser: serial.Serial, local_path: str, remote_path: str) -> tuple[bool, str]:
    with open(local_path, "rb") as f:
        data = f.read()
    if not data:
        return (False, "empty")
    crc = zlib.crc32(data) & 0xFFFFFFFF
    ser.reset_input_buffer()
    hdr = f"\x02W {remote_path} {len(data)} {crc:08x}\n".encode("utf-8")
    ser.write(hdr)
    ser.flush()
    ready = read_line_matching(ser, ("READY", "ERR "), timeout=4.0)
    if ready != "READY":
        return (False, ready or "NO_READY")

    # Stream in 200-byte flow-controlled chunks (fits safely inside ESP32-S3 HWCDC 256B RX ring)
    chunk_sz = 200
    view = memoryview(data)
    off = 0
    while off < len(data):
        part = view[off : off + chunk_sz]
        ser.write(part)
        ser.flush()
        # Wait for 1-byte '+' ACK from device before sending next chunk
        deadline = time.monotonic() + 2.0
        got_ack = False
        while time.monotonic() < deadline:
            b = ser.read(1)
            if b == b"+":
                got_ack = True
                break
        if not got_ack:
            return (False, "CHUNK_TIMEOUT")
        off += len(part)

    ack = read_line_matching(ser, ("OK", "ERR "), timeout=4.0)
    if ack == "OK":
        return (True, "OK")
    return (False, ack or "NO_ACK")


def main() -> int:
    parser = argparse.ArgumentParser(description="Push local files/folders to T-Deck Plus SD over USB.")
    parser.add_argument("src", nargs="?", help="Local file or directory to upload")
    parser.add_argument("dst", nargs="?", help="Destination path on T-Deck SD (e.g. /maps)")
    parser.add_argument("--port", default="/dev/ttyACM0", help="Serial port (default: /dev/ttyACM0)")
    parser.add_argument("--query-gps", action="store_true", help="Print live GPS fix from T-Deck and exit")
    parser.add_argument("--wipe", action="store_true", help="Recursively delete DST on SD before uploading")
    parser.add_argument("--force", action="store_true", help="Overwrite files even if same size exists")
    args = parser.parse_args()

    ser = serial.Serial(args.port, 115200, timeout=0.25)
    time.sleep(0.25)

    try:
        if args.query_gps:
            has_fix, lat, lon = query_gps(ser)
            print(f"has_fix={has_fix} lat={lat:.6f} lon={lon:.6f}")
            return 0

        if not args.src or not args.dst:
            parser.error("Provide SRC and DST paths (or --query-gps)")

        dst_root = args.dst if args.dst.startswith("/") else "/" + args.dst
        dst_root = dst_root.rstrip("/")

        if args.wipe:
            print(f"Wiping {dst_root} on T-Deck SD...")
            if not wipe_remote_dir(ser, dst_root):
                print(f"Warning: wipe of {dst_root} returned error (may not exist yet).")

        files: list[tuple[str, str]] = []
        if os.path.isfile(args.src):
            files.append((args.src, dst_root))
        elif os.path.isdir(args.src):
            src_root = os.path.abspath(args.src)
            for root, _dirs, names in os.walk(src_root):
                for name in sorted(names):
                    if name.startswith("."):
                        continue
                    lp = os.path.join(root, name)
                    rel = os.path.relpath(lp, src_root).replace(os.sep, "/")
                    files.append((lp, f"{dst_root}/{rel}"))
        else:
            print(f"Error: {args.src} not found", file=sys.stderr)
            return 1

        total = len(files)
        uploaded = 0
        skipped = 0
        failed = 0
        consec_fail = 0
        total_bytes = 0
        t0 = time.monotonic()

        for idx, (lp, rp) in enumerate(files, start=1):
            sz = os.path.getsize(lp)
            if not args.force:
                rsz = remote_file_size(ser, rp)
                if rsz == sz:
                    skipped += 1
                    consec_fail = 0
                    continue

            ok, msg = upload_file(ser, lp, rp)
            if not ok:
                # One quick retry in case an async radio log line collided
                time.sleep(0.1)
                ok, msg = upload_file(ser, lp, rp)

            if ok:
                uploaded += 1
                consec_fail = 0
                total_bytes += sz
            else:
                failed += 1
                consec_fail += 1
                print(f"\n  [fail] {rp}: {msg}")
                if consec_fail >= 5:
                    print("\nAborting after 5 consecutive transfer failures.")
                    return 1

            if idx % 5 == 0 or idx == total:
                elapsed = max(0.01, time.monotonic() - t0)
                kbps = (total_bytes / 1024.0) / elapsed
                pct = 100.0 * idx / total
                print(
                    f"\r[{pct:5.1f}%] {idx}/{total} | up={uploaded} skip={skipped} err={failed} ({kbps:.1f} KB/s)",
                    end="",
                    flush=True,
                )

        print(f"\nDone! Uploaded {uploaded:,} files ({total_bytes / 1024.0:.1f} KB), skipped {skipped:,}, errors {failed:,}.")
        return 0 if failed == 0 else 1
    finally:
        ser.close()


if __name__ == "__main__":
    sys.exit(main())
