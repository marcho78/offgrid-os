# Heltec WiFi LoRa 32 V4 — Board Guide

Complete setup, hardware revision notes, pinout, button controls, and flashing reference for running **Off-Grid OS** on the **Heltec WiFi LoRa 32 V4 / V4.2 / V4.3** (`[env:heltec_v4]`).

![Heltec WiFi LoRa 32 Adaptive Mobile Web Console](../../docs/screenshots/heltec-mobile-showcase.png)

---

## Hardware Profile

| Component | Specification |
|---|---|
| **MCU** | ESP32-S3R2 (Dual-core Xtensa LX7 @ 240 MHz) |
| **Memory** | **16 MB QIO Flash** · **2 MB QSPI PSRAM** (full 48 ch / 160 peers / 96 msgs capacity) |
| **Display** | 0.96" SSD1306 128×64 Monochrome I²C OLED (`0x3C`) |
| **Input** | Single multi-action `PRG` tactile button (`GPIO 0`, active LOW) |
| **LoRa Radio + PA/FEM** | Semtech SX1262 + auto-detected external PA/LNA: **GC1109** (V4.0/V4.2) or **KCT8103L** (V4.3), up to **28 dBm** TX |
| **GNSS / GPS** | Dedicated 8-pin SH1.25 GNSS socket with plug-and-play **Quectel L76K** auto-detect |
| **Wireless** | **Simultaneous Wi-Fi + Bluetooth LE** (thanks to 2 MB PSRAM — no reboot needed to switch!) |
| **USB** | Native ESP32-S3 USB-C CDC (`115200` monitor / upload) |
| **Power & Solar** | USB-C + LiPo battery charger + dedicated **Solar panel charging input** + VBAT ADC (`GPIO 1`) |
| **Status LED** | On-board white LED (`GPIO 35`, pulses on LoRa RX/TX) |
| **Partition Layout** | `partitions/lilyos_16mb.csv` — Dual 6 MB A/B OTA slots (`app0` / `app1`) + LittleFS |

> **Board Revision Compatibility:** Supports standard **Heltec WiFi LoRa 32 V4, V4.2, and V4.3** (2 MB QSPI PSRAM). Off-Grid OS automatically detects whether your board uses the **GC1109** (V4.0/V4.2) or **KCT8103L** (V4.3) RF front-end at boot and caps safe SX1262 drive levels accordingly. *Not* for the V4-R8 (8 MB OPI PSRAM) variant.

---

## Verified Pin Map (`lib/bsp/include/lily/bsp/pins.hpp`)

| Peripheral | GPIOs / Notes |
|---|---|
| **Vext Power Control** | `GPIO 36` (`ACTIVE LOW = ON` for OLED & 3.3 V external rail) |
| **Battery ADC / Gate** | `ADC = GPIO 1`, `ADC_Ctrl = GPIO 37` (auto-detected MOSFET polarity) |
| **PRG Button / LED** | `PRG = GPIO 0` (also BOOT), `LED = GPIO 35` |
| **OLED (SSD1306 128×64)** | `SDA = 17`, `SCL = 18`, `RST = 21`, I²C `0x3C` |
| **LoRa (SX1262 SPI)** | `SCK = 9`, `MOSI = 10`, `MISO = 11`, `CS = 8`, `RST = 12`, `BUSY = 13`, `DIO1 = 14` |
| **RF Front-End (PA/LNA)** | `VFEM_EN = 7`, `CSD/PA_EN = 2`, `GC1109_CPS = 46`, `KCT8103L_CTX = 5` |
| **GPS Socket (SH1.25 8-pin)** | `RX = 38`, `TX = 39`, `GNSS_EN = 34` (active LOW), `RST = 42`, `STANDBY = 40` |

---

## `PRG` Button Cheatsheet

| Press Pattern | Action |
|---|---|
| **1× Short Press** | Wake OLED and cycle through live status pages (Radio/RF/PA, Mesh/Last Msg, Wi-Fi/BLE/IP, GPS/System/Battery) |
| **2× Double Press** | Toggle Bluetooth LE companion advertising alongside Wi-Fi |
| **3× Triple Press** | Switch **MeshCore ↔ Meshtastic** radio profile live on the spot |
| **4× Quadruple Press** | Launch **Field Hotspot AP (`OffGrid-<NodeName>` @ `http://192.168.4.1`)** for zero-LAN phone configuration |
| **Long Press (`>= 1 s`)** | Sleep / wake OLED display |
| **Hold `PRG` + tap `RST`** | Force USB-C bootloader download mode |

---

## Flashing Instructions

> **Critical 28 dBm Antenna Safety Warning:** **NEVER** power on or transmit on a Heltec V4 without a properly matched 915 MHz (US) or 868 MHz (EU) LoRa antenna attached to the SMA/IPEX jack — transmitting into an open circuit at up to **28 dBm (~630 mW)** can permanently destroy the external PA/FEM! Do **not** attach a 2.4 GHz Wi-Fi antenna to the LoRa port.

### Method A: First-Time USB Flash (Prebuilt `factory.bin`)
Use the **Heltec V4** factory binary (`offgrid-os-vX.Y.Z-heltec-v4-factory.bin`), which bundles bootloader + 16 MB partition table + `boot_app0` + firmware at `0x0`:

1. **Browser Web Flasher (~30 seconds):** Open [https://offgrid.devsecai.sh/flasher/](https://offgrid.devsecai.sh/flasher/) in desktop Chrome, Edge, or Brave → select **Heltec WiFi LoRa 32 V4** → **Install on Heltec V4**.
2. **CLI Script (Linux/macOS):**
   ```bash
   ./tools/flash.sh --board heltec_v4 --release latest
   # or with a local downloaded file:
   ./tools/flash.sh --board heltec_v4 --file offgrid-os-v0.19.1-heltec-v4-factory.bin
   ```
3. **Manual `esptool`:**
   ```bash
   esptool --chip esp32s3 --port /dev/ttyACM0 --baud 921600 \
     write-flash 0x0 offgrid-os-v0.19.1-heltec-v4-factory.bin
   ```

### Method B: Updating via Wi-Fi OTA (Preserves All Settings, Keys & Channels)
Download the app-only **`offgrid-os-vX.Y.Z-heltec-v4-ota.bin`** file (never upload `-factory.bin` to OTA):
1. Open `http://<heltec-ip>/` → **Device → System / OTA** → upload `*-heltec-v4-ota.bin` (or use 1-click Web Console Update Check).
2. The Heltec V4 writes the inactive `app0`/`app1` slot, verifies SHA-256, reboots, and automatically rolls back if health checks fail.

### Method C: Build & Flash from Source
```bash
pio run -e heltec_v4 -t upload
pio device monitor -e heltec_v4
```
