# LILYGO T-Deck Plus — Hardware Reference

Verified hardware profile for this project's target device (detected via `esptool v5.7.0` on `/dev/ttyACM0`).

## Detected Unit Profile
- **Chip:** ESP32-S3 (QFN56), revision v0.2
- **CPU:** Dual-core Xtensa LX7 @ up to 240 MHz + LP Core
- **Flash:** 16 MB QIO, 3.3V (Manufacturer `0x46`, Device `0x4018`)
- **PSRAM:** 8 MB Embedded OPI PSRAM (`AP_3v3`)
- **Crystal:** 40 MHz
- **USB:** Native USB-Serial/JTAG (`303a:1001`)
- **MAC:** Per-unit factory eFuse MAC (unique per board)

## Shared Buses
| Bus | Pins | Connected Devices |
| :--- | :--- | :--- |
| **SPI** | `SCK=40`, `MOSI=41`, `MISO=38` | Display (`ST7789`), LoRa (`SX1262`), MicroSD (`TF`) |
| **I²C** | `SDA=18`, `SCL=8` | Keyboard (`0x55`), Touch (`GT911` `0x5D`/`0x14`), Mic ADC (`ES7210` `0x40`) |

## Per-Peripheral Pin Map
| Peripheral | Interface / Address | GPIOs & Notes |
| :--- | :--- | :--- |
| **Peripheral Power Rail** | Digital Out | `GPIO 10` (`BOARD_POWERON` — must be driven `HIGH` at boot on battery) |
| **Battery Voltage** | ADC | `GPIO 4` (`BOARD_BAT_ADC`) |
| **Display (ST7789 320×240)** | SPI | `CS=12`, `DC=11`, `BL=42` (PWM backlight) |
| **Touch (GT911)** | I²C (`0x5D` / `0x14`) | `INT=16` |
| **Keyboard (ESP32-C3)** | I²C (`0x55`) | Read key: `0x00`; Backlight cmd: `0x01` (no-ACK write, short delay before read) |
| **Trackball** | Digital In / IRQ | Directions: `GPIO 1, 2, 3, 15`; Center Click / BOOT: `GPIO 0` |
| **LoRa (SX1262)** | SPI | `CS=9`, `RST=17`, `BUSY=13`, `DIO1=45` |
| **MicroSD (TF)** | SPI | `CS=39` |
| **GPS (MIA-M10Q / L76K)** | UART | `TX=43`, `RX=44` (replaces Grove; auto-detect `38400` vs `9600` baud) |
| **Speaker (MAX98357A)** | I²S | `WS/LRCK=5`, `BCK=7`, `DOUT=6` |
| **Mic (ES7210)** | I²C (`0x40`) + I²S | `MCLK=48`, `LRCK=21`, `SCK=47`, `DIN=14` *(init on-demand; check `GPIO 0` conflict)* |

## Critical Hardware Rules
1. Pull `GPIO 10` (`BOARD_POWERON`) `HIGH` before initializing SPI/I²C/UART peripherals.
2. Pull all three SPI Chip Select pins (`12`, `9`, `39`) `HIGH` before initializing the shared SPI bus, and guard every SPI transaction with a FreeRTOS mutex.
3. Route all debug logging to native USB CDC (`ARDUINO_USB_CDC_ON_BOOT=1` / ESP-IDF USB Serial JTAG), never UART0 (`GPIO 43/44` belongs to GPS).
4. Initialize ES7210 microphone only when actively recording to avoid interfering with `GPIO 0` (trackball click) and save power.
