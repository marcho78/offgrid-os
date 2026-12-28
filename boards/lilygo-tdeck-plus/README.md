# LILYGO T-Deck Plus — Board Guide

Complete setup, controls, flashing, and hardware reference for running **Off Grid OS** on the **LILYGO T-Deck Plus** (`[env:tdeck_plus]`).

![LILYGO T-Deck Plus Native UI Showcase](../../docs/screenshots/tdeck-screen-showcase.png)

---

## Hardware Profile

| Component | Specification |
|---|---|
| **MCU** | ESP32-S3FN16R8 (Dual-core Xtensa LX7 @ 240 MHz) |
| **Memory** | **16 MB QIO Flash** · **8 MB OPI PSRAM** |
| **Display** | 2.8" ST7789 IPS LCD (320×240) + GT911 Capacitive Touch |
| **Input** | Backlit I²C QWERTY Keyboard (`0x55`) + Optical Trackball + Center Click (`GPIO 0`) |
| **LoRa Radio** | Semtech SX1262 (915 MHz US / 868 MHz EU / 433 MHz, up to 22 dBm TX) |
| **GNSS / GPS** | u-blox MIA-M10Q or Quectel L76K on UART0 (`TX=43`, `RX=44`, auto-baud) |
| **Audio** | MAX98357A I²S Speaker + ES7210 I²S Microphone |
| **Storage** | LittleFS (~3.9 MB internal) + MicroSD card slot (`SPI CS=39`) |
| **Partition Layout** | `partitions/lilyos_16mb.csv` — Dual 6 MB A/B OTA slots (`app0` / `app1`) |

Full pinout & bus arbitration rules: [docs/hardware-reference.md](../../docs/hardware-reference.md).

---

## Physical Controls & Shortcuts

| Action | Behavior |
|---|---|
| **Roll Trackball** | Navigate lists, buttons, sliders, and scroll chats |
| **Click Trackball** | Select / activate focused control |
| **Hold Trackball (`500 ms`)** | **Jump straight to Home** from any screen (opens **Quick Controls** when already on Home, or closes an open overlay) |
| **Swipe Down / Tap Status Bar** | Open **Quick Controls** from any screen (Wi-Fi, BLE, Radio, Brightness, Sleep) |
| **Keyboard `Alt + S`** | Open **Universal Search** |
| **Keyboard `?` / `Alt + ?`** | Open **Shortcut Help** sheet |
| **Left-Side Button (`RST`)** | **Hardware Reset (`CHIP_PU`)** — hardwired to the ESP32 reset pin on the T-Deck PCB; reboots the board (cannot be remapped in software) |
| **Enter USB Bootloader Mode** | **Hold Trackball Center Click (`GPIO 0`)** while tapping the left-side `RST` button (or switching power ON) |

*(Hold threshold is configurable from 250–1500 ms under **Settings → Keyboard & Trackball**.)*

---

## Flashing Instructions

> **Always attach a LoRa antenna before powering on or transmitting.**

### Method A: First-Time USB Flash (Prebuilt `factory.bin`)
Use the **T-Deck Plus** factory binary (`offgrid-os-vX.Y.Z-tdeck-plus-factory.bin`), which bundles bootloader + 16 MB partition table + `boot_app0` + firmware at `0x0`:

1. **Browser Web Flasher:** Open `flasher/index.html` in Chrome/Edge → select **LILYGO T-Deck Plus** → **Install Off Grid OS**.
2. **CLI Script (Linux/macOS):**
   ```bash
   ./tools/flash.sh --board tdeck_plus --release latest
   # or with a local downloaded file:
   ./tools/flash.sh --board tdeck_plus --file offgrid-os-v0.18.0-tdeck-plus-factory.bin
   ```
3. **Manual `esptool`:**
   ```bash
   esptool --chip esp32s3 --port /dev/ttyACM0 --baud 921600 \
     write-flash 0x0 offgrid-os-v0.18.0-tdeck-plus-factory.bin
   ```

### Method B: Updating via Wi-Fi OTA or MicroSD (Preserves All Settings & Messages)
Download the app-only **`offgrid-os-vX.Y.Z-tdeck-plus-ota.bin`** file:
- **Web Console OTA:** Open `http://<tdeck-ip>/` → **System / OTA** → upload `*-tdeck-plus-ota.bin`.
- **Offline MicroSD OTA:** Copy `*-tdeck-plus-ota.bin` to `/ota/` on the MicroSD card, then open **Settings → System → Firmware Update (SD)** on the T-Deck.
- **Auto-Rollback Safety:** If a newly flashed slot fails its post-boot health check, the bootloader automatically reverts to the previous working `app0`/`app1` slot. You can also trigger manual rollback anytime in **Settings → System → Rollback**.

### Method C: Build & Flash from Source
```bash
pio run -e tdeck_plus -t upload
pio device monitor -e tdeck_plus
```

---

## MicroSD Card Folder Layout

Insert a FAT32-formatted MicroSD card to unlock offline maps, custom wallpapers, Lua apps, and Agent history:

```text
/maps/          # Offline slippy PNG map tiles (download with tools/download_map.py or built-in Map Downloader)
/apps/          # Sandboxed Lua 5.4 apps (see docs/LUA-APP-API.md and examples/lua_apps/)
/wallpapers/    # T-Deck 320x240 RGB565 wallpapers (uploaded automatically via Web Console Appearance Studio)
/logs/          # Persistent Agent Mode JSONL conversation logs (/logs/agent_history.jsonl)
/ota/           # Offline .bin firmware files for on-device SD flashing
```

---

## First-Boot Setup Tips
1. Connect to Wi-Fi via **Settings → Wi-Fi** (or enable Hotspot AP) to access the full **Web Console** at `http://<ip>/` and standalone **Off Grid Chat** at `http://<ip>/chat`.
2. Customize your look on-device under **Settings → Appearance** (6 built-in themes + 10 accent swatches + Dark/Light toggle) or upload a photo wallpaper in the Web Console's **Appearance Studio**.
3. Before flashing for the very first time, consider dumping your factory 16 MB flash image — see [backups/README.md](../../backups/README.md).
