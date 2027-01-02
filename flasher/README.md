# Off Grid OS — Browser Web Flasher

Static [ESP Web Tools](https://esphome.github.io/esp-web-tools/) flasher page supporting **LILYGO T-Deck Plus** (`tdeck_plus`), **Heltec WiFi LoRa 32 V4** (`heltec_v4`), and **Heltec WiFi LoRa 32 V3** (`heltec_v3`) directly from Chrome, Edge, or Brave over WebSerial.

## Local Preview & Flashing
Copy (or download from GitHub Releases) the prebuilt binaries into `flasher/firmware/`:

```bash
mkdir -p flasher/firmware
cp .pio/build/tdeck_plus/firmware.factory.bin flasher/firmware/offgrid-os-tdeck-plus-factory.bin
cp .pio/build/tdeck_plus/firmware.bin         flasher/firmware/offgrid-os-tdeck-plus-ota.bin
cp .pio/build/heltec_v3/firmware.factory.bin  flasher/firmware/offgrid-os-heltec-v3-factory.bin
cp .pio/build/heltec_v3/firmware.bin          flasher/firmware/offgrid-os-heltec-v3-ota.bin
cp .pio/build/heltec_v4/firmware.factory.bin  flasher/firmware/offgrid-os-heltec-v4-factory.bin
cp .pio/build/heltec_v4/firmware.bin          flasher/firmware/offgrid-os-heltec-v4-ota.bin

python3 -m http.server -d flasher 8080
```

Then open **`http://localhost:8080`** in Chrome or Edge.

> Binary files inside `flasher/firmware/*.bin` are gitignored so the repository stays lean; GitHub Releases and the Pages workflow populate them automatically for each version tag.
