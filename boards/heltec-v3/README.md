# Heltec WiFi LoRa 32 V3 — Board Guide

Complete setup, button controls, pinout, and flashing reference for running **Off Grid OS** on the **Heltec WiFi LoRa 32 V3 / V3.1 / V3.2** (`[env:heltec_v3]`).

![Heltec WiFi LoRa 32 V3 Adaptive Mobile Web Console](../../docs/screenshots/heltec-mobile-showcase.png)

---

## Hardware Profile

| Component | Specification |
|---|---|
| **MCU** | ESP32-S3FN8 (Dual-core Xtensa LX7 @ 240 MHz) |
| **Memory** | **8 MB DIO Flash** · **0 MB PSRAM** (`LILYOS_COMPACT_RAM` + `LILYOS_HEADLESS`) |
| **Display** | 0.96" SSD1306 128×64 Monochrome I²C OLED (`0x3C`) |
| **Input** | Single multi-action `PRG` tactile button (`GPIO 0`, active LOW) |
| **LoRa Radio** | Semtech SX1262 w/ IPEX → SMA external antenna (915 MHz US / 868 MHz EU, up to 22 dBm TX) |
| **USB Bridge** | CP2102 USB-to-UART (`115200` monitor / `921600` upload on `/dev/ttyUSB0`) |
| **Power & Battery** | USB-C + JST-1.25 LiPo charger + VBAT ADC (`GPIO 1`, auto-detects V3.1/V3.2 divider MOSFET) |
| **Status LED** | On-board white LED (`GPIO 35`, pulses on LoRa RX/TX) |
| **Partition Layout** | `partitions/lilyos_8mb.csv` — Dual 3.375 MB A/B OTA slots (`app0` / `app1`) + 1.125 MB LittleFS |

> **Why Heltec V3 shines with Off Grid OS:** At ~$20 with an external SMA antenna jack and ~0.5–1 W power draw, a Heltec V3 is ideal as a **24/7 Dual-Protocol Repeater**, a **pocket BLE companion node**, or a **home Wi-Fi Web Console / MQTT node**.

---

## Verified Pin Map (`lib/bsp/include/lily/bsp/pins.hpp`)

| Peripheral | GPIOs / Notes |
|---|---|
| **Vext Power Control** | `GPIO 36` (`ACTIVE LOW = ON` for OLED & 3.3 V external rail) |
| **Battery ADC / Gate** | `ADC = GPIO 1`, `ADC_Ctrl = GPIO 37` (auto-detected polarity for V3.1 & V3.2) |
| **PRG Button / LED** | `PRG = GPIO 0` (also BOOT), `LED = GPIO 35` |
| **OLED (SSD1306 128×64)** | `SDA = 17`, `SCL = 18`, `RST = 21`, I²C `0x3C` |
| **LoRa (SX1262 SPI)** | `SCK = 9`, `MOSI = 10`, `MISO = 11`, `CS = 8`, `RST = 12`, `BUSY = 13`, `DIO1 = 14` |

---

## `PRG` Button Cheatsheet (Full Field Control — No Screen Keyboard Needed)

Everything you need in the field works directly from the physical **`PRG`** button on the board:

| Press Pattern | Action |
|---|---|
| **1× Short Press** | Wake OLED and cycle through **4 live status pages** (Radio/RF, Mesh/Last Msg, Wi-Fi/BLE/IP, System/Battery/RAM) |
| **2× Double Press** | Toggle **Wi-Fi Mode ↔ BLE Companion Mode** (persisted in NVS; performs a clean reboot so BLE/Wi-Fi never fight over DRAM) |
| **3× Triple Press** | Switch **MeshCore ↔ Meshtastic** radio profile on the spot (also refreshes BLE service UUID & advertised name if in BLE mode) |
| **4× Quadruple Press** | Launch **Field Hotspot AP (`OffGrid-<NodeName>` @ `http://192.168.4.1`)** — configure the Heltec from your phone anywhere with zero LAN/Wi-Fi! |
| **Long Press (`>= 1 s`)** | Sleep / wake OLED display |
| **Hold `PRG` + tap `RST`** | Force USB bootloader download mode (for recovery flashing) |

---

## USB Serial Console Commands (`115200 baud`)

Connect over USB (`pio device monitor -e heltec_v3` or any serial terminal at `115200 8N1`):

| Command | Action |
|---|---|
| `d` | Print full boot & live diagnostics (RAM, flash slot, SX1262, Mesh, Repeater, Wi-Fi, BLE) |
| `w <ssid> <password>` | Save Wi-Fi credentials and connect immediately |
| `wf` | Switch to Wi-Fi Mode |
| `b` | Switch to Bluetooth LE Companion Mode |
| `ap` | Start Field Hotspot AP (`http://192.168.4.1`) |
| `mc` / `mt` | Switch active radio profile to **MeshCore** or **Meshtastic** |
| `rep` | Toggle Dual-Protocol Repeater Mode ON/OFF |
| `p` | Broadcast a LoRa node announcement / ping |
| `r` | Reboot |

---

## Flashing Instructions

> **Antenna Safety Warning:** **NEVER** power on or transmit on a Heltec V3 without a properly matched 915/868 MHz LoRa antenna connected to the IPEX/SMA connector — operating the SX1262 PA open-circuit can permanently damage the RF frontend. Also do **not** confuse a 2.4 GHz Wi-Fi antenna with a 915 MHz LoRa antenna!

### Method A: First-Time USB Flash (Prebuilt `factory.bin`)
Use the **Heltec V3** factory binary (`offgrid-os-vX.Y.Z-heltec-v3-factory.bin`), which bundles bootloader + 8 MB partition table + `boot_app0` + firmware at `0x0`:

1. **Browser Web Flasher:** Open `flasher/index.html` in Chrome/Edge → select **Heltec WiFi LoRa 32 V3** → **Install Off Grid OS**.
2. **CLI Script (Linux/macOS):**
   ```bash
   ./tools/flash.sh --board heltec_v3 --release latest
   # or with a local downloaded file:
   ./tools/flash.sh --board heltec_v3 --file offgrid-os-v0.18.0-heltec-v3-factory.bin
   ```
3. **Manual `esptool`:**
   ```bash
   esptool --chip esp32s3 --port /dev/ttyUSB0 --baud 921600 \
     write-flash 0x0 offgrid-os-v0.18.0-heltec-v3-factory.bin
   ```

### Method B: Updating via Wi-Fi OTA (Preserves All Settings, Keys & Channels)
Download the app-only **`offgrid-os-vX.Y.Z-heltec-v3-ota.bin`** file (never upload `-factory.bin` to OTA):
1. Ensure the Heltec is in **Wi-Fi Mode** (`2× PRG` if currently in BLE mode, or `4× PRG` for Field Hotspot AP).
2. Open `http://<heltec-ip>/` → **Device → System / OTA** → upload `*-heltec-v3-ota.bin`.
3. The Heltec writes the inactive `app0`/`app1` slot, verifies SHA-256, reboots, and automatically rolls back if health checks fail.

### Method C: Build & Flash from Source
```bash
pio run -e heltec_v3 -t upload
pio device monitor -e heltec_v3
```

---

## First-Boot Setup & Mobile Web Console
- On first boot with no saved Wi-Fi credentials, the Heltec automatically opens its setup Hotspot AP (**`OffGrid-Heltec`**) — connect from your phone and open **`http://192.168.4.1/`**.
- The Web Console detects Heltec's headless capabilities automatically and adapts to a clean **5-tab mobile bar (`Home · Mesh · Radio · Network · Device`)**, hiding unsupported T-Deck hardware tabs (Lua Studio, GPS Maps, Audio, Screen Mirror).
- **Repeater Tip:** Before enabling **Repeater Mode**, verify **TX Power = 22 dBm** under **Radio** (Off Grid OS displays a Low-TX-Power warning banner automatically if TX power is accidentally set below 17 dBm).
