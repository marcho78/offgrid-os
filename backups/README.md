# Stock Firmware Backup

Full 16 MB raw flash image dumped from the LILYGO T-Deck Plus prior to any firmware flashing.

## Backup File (gitignored, stored locally)
- **File:** `backups/tdeck-plus-stock-16mb.bin` *(read-only `0444`)*
- **Size:** `16,777,216` bytes (`0x1000000`)
- **SHA-256:** `885a5d5f5fd7eaef7d364abe7575559a8b66ab23e16018463771a264d5307d9d`
- **Captured:** `2026-12-10` via `esptool v5.7.0` on `/dev/ttyACM0`

## Source Device Metadata
- **Chip:** ESP32-S3 (QFN56) rev v0.2
- **Flash:** 16 MB QIO, 3.3V (Mfr `0x46`, Dev `0x4018`)
- **PSRAM:** 8 MB Embedded OPI PSRAM
- **MAC:** Per-unit factory eFuse MAC (unique per board)
- **Stock App0 Header:** `arduino-lib-builder` (`esp-idf: v4.4.4`, built Apr 20 2023)

## Verified Partition Table (`0x8000`)
| Label | Type | Subtype | Offset | Size |
| :--- | :--- | :--- | :--- | :--- |
| `nvs` | `0x01` | `0x02` | `0x00009000` | 20 KB |
| `otadata` | `0x01` | `0x00` | `0x0000e000` | 8 KB |
| `app0` | `0x00` | `0x10` | `0x00010000` | 6400 KB |
| `app1` | `0x00` | `0x11` | `0x00650000` | 6400 KB |
| `spiffs` | `0x01` | `0x82` | `0x00c90000` | 3456 KB |
| `coredump` | `0x01` | `0x03` | `0x00ff0000` | 64 KB |

## Restore Stock Firmware

Verify integrity first:
```bash
sha256sum backups/tdeck-plus-stock-16mb.bin
# Expected: 885a5d5f5fd7eaef7d364abe7575559a8b66ab23e16018463771a264d5307d9d
```

Flash back full 16 MB image:
```bash
uvx esptool --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write-flash 0x0 backups/tdeck-plus-stock-16mb.bin
```
*(If the device is unresponsive, hold the trackball center click (`GPIO 0`) while pressing RST or flipping the power switch on to enter USB download mode.)*
