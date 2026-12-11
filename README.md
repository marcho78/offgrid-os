# LilyOS

A clean, everyday handheld operating system for the **LILYGO T-Deck Plus** (ESP32-S3, 320×240 IPS touch display, backlit QWERTY keyboard, trackball, SX1262 LoRa, GNSS, Wi-Fi, BLE 5, Audio, MicroSD).

## Vision
- **UI/UX:** Apple structure (inset grouped lists, large titles, segmented controls, live status pill, sheets) + Material 3 tonal color and expressive controls, engineered 1:1 for 320×240 and driven trackball-first with full touch & keyboard shortcut support.
- **LoRa First:** Fully functional essentials for **Meshtastic**, **MeshCore**, and **Raw LoRa** across all regional frequency bands and presets.
- **Complete Hardware Support:** GPS (with 4-constellation Sky Plot & position sharing), Wi-Fi, Bluetooth 5 LE, Speaker/Mic, Display/Keyboard/Trackball tuning, MicroSD storage, and battery/power management.
- **Extensible OS Layer:** Sandboxed **Lua 5.4** app runtime loading apps directly from `/apps/` on the MicroSD card with native-styled UI components and safe hardware APIs.

## Documentation
- [Statement of Intent](docs/intent.md)
- [Hardware Reference & Pinout](docs/hardware-reference.md)
- [Design Tokens & Input Contract](docs/design-tokens.md)
- [Stock Firmware Backup & Restore](backups/README.md)
