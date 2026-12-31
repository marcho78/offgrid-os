#pragma once

#include <cstdint>

namespace lily::bsp::pins {

#if defined(LILYOS_BOARD_HELTEC)

// Heltec WiFi LoRa 32 V3 / V3.2 (8 MB Flash, 0 MB PSRAM) &
// Heltec WiFi LoRa 32 V4 / V4.2 / V4.3 (ESP32-S3R2, 16 MB Flash, 2 MB QSPI PSRAM, PA/FEM)
// Power & Battery
inline constexpr int8_t kPowerOn = 36;        // Vext_Ctrl (ACTIVE LOW = ON for OLED & 3.3V ext)
inline constexpr bool kPowerOnActiveLow = true;
inline constexpr int8_t kBatAdc = 1;          // VBAT 390k/100k resistive divider (x4.90)
inline constexpr int8_t kBatAdcCtrl = 37;     // MOSFET gate enabling VBAT divider (auto-detected polarity)
inline constexpr int8_t kUserLed = 35;        // On-board white status LED (active HIGH)
inline constexpr int8_t kUserBtn = 0;         // PRG / BOOT tactile button (active LOW)

// Dedicated SPI Bus (Semtech SX1262 LoRa)
inline constexpr int8_t kSpiSck = 9;
inline constexpr int8_t kSpiMosi = 10;
inline constexpr int8_t kSpiMiso = 11;

// Display (SSD1306 / SSD1315 128x64 I2C OLED; no SPI TFT)
inline constexpr int8_t kTftCs = -1;
inline constexpr int8_t kTftDc = -1;
inline constexpr int8_t kTftBl = -1;
inline constexpr int8_t kOledRst = 21;
inline constexpr uint8_t kI2cAddrOled = 0x3C;
inline constexpr uint16_t kDisplayWidth = 128;
inline constexpr uint16_t kDisplayHeight = 64;

// I2C Bus (OLED)
inline constexpr int8_t kI2cSda = 17;
inline constexpr int8_t kI2cScl = 18;
inline constexpr uint8_t kI2cAddrKeyboard = 0x00;
inline constexpr uint8_t kI2cAddrTouchPrimary = 0x00;
inline constexpr uint8_t kI2cAddrTouchAlt = 0x00;
inline constexpr uint8_t kI2cAddrEs7210 = 0x00;

// Unused T-Deck peripherals
inline constexpr int8_t kTouchInt = -1;
inline constexpr int8_t kTrackballUp = -1;
inline constexpr int8_t kTrackballDown = -1;
inline constexpr int8_t kTrackballLeft = -1;
inline constexpr int8_t kTrackballRight = -1;
inline constexpr int8_t kTrackballClick = 0;

// LoRa (Semtech SX1262)
inline constexpr int8_t kRadioCs = 8;
inline constexpr int8_t kRadioRst = 12;
inline constexpr int8_t kRadioBusy = 13;
inline constexpr int8_t kRadioDio1 = 14;

#if defined(LILYOS_TARGET_HELTEC_V4)
// External RF Front-End Module (GC1109 on V4.0/V4.2, KCT8103L on V4.3)
inline constexpr int8_t kLoraPaPower = 7;        // VFEM LDO enable (HIGH = ON)
inline constexpr int8_t kLoraPaEn = 2;           // CSD chip enable (HIGH = ON; pull-up detects KCT8103L)
inline constexpr int8_t kLoraGc1109TxEn = 46;    // GC1109 CPS (HIGH = full PA TX, LOW = bypass/RX)
inline constexpr int8_t kLoraKct8103lCtx = 5;    // KCT8103L CTX (HIGH = TX PA, LOW = RX LNA)

// Dedicated SH1.25-8Pin GNSS / GPS Socket (Quectel L76K plug-in module)
inline constexpr int8_t kGpsRx = 38;             // ESP32 RX <- GPS TX
inline constexpr int8_t kGpsTx = 39;             // ESP32 TX -> GPS RX
inline constexpr int8_t kGpsEn = 34;             // GNSS power enable (ACTIVE LOW = ON)
inline constexpr bool kGpsEnActiveLow = true;
inline constexpr int8_t kGpsRst = 42;            // GNSS hardware reset (ACTIVE LOW >100ms)
inline constexpr int8_t kGpsStandby = 40;        // GNSS standby/wake (HIGH = wake, LOW = sleep)
#else
inline constexpr int8_t kLoraPaPower = -1;
inline constexpr int8_t kLoraPaEn = -1;
inline constexpr int8_t kLoraGc1109TxEn = -1;
inline constexpr int8_t kLoraKct8103lCtx = -1;

inline constexpr int8_t kGpsRx = -1;
inline constexpr int8_t kGpsTx = -1;
inline constexpr int8_t kGpsEn = -1;
inline constexpr bool kGpsEnActiveLow = false;
inline constexpr int8_t kGpsRst = -1;
inline constexpr int8_t kGpsStandby = -1;
#endif

// MicroSD & Audio absent on bare Heltec V3 / V4
inline constexpr int8_t kSdCs = -1;
inline constexpr int8_t kI2sWs = -1;
inline constexpr int8_t kI2sBck = -1;
inline constexpr int8_t kI2sDout = -1;
inline constexpr int8_t kMicMclk = -1;
inline constexpr int8_t kMicLrck = -1;
inline constexpr int8_t kMicSck = -1;
inline constexpr int8_t kMicDin = -1;

#else  // LILYGO T-Deck Plus

// Power & Battery
inline constexpr int8_t kPowerOn = 10;   // Must be HIGH for peripheral rail on battery
inline constexpr bool kPowerOnActiveLow = false;
inline constexpr int8_t kBatAdc = 4;     // 2:1 resistive divider VBAT ADC
inline constexpr int8_t kBatAdcCtrl = -1;
inline constexpr int8_t kUserLed = -1;
inline constexpr int8_t kUserBtn = 0;

// Shared SPI Bus (ST7789 Display + SX1262 LoRa + MicroSD)
inline constexpr int8_t kSpiSck = 40;
inline constexpr int8_t kSpiMosi = 41;
inline constexpr int8_t kSpiMiso = 38;

// Display (ST7789 320x240 IPS LCD)
inline constexpr int8_t kTftCs = 12;
inline constexpr int8_t kTftDc = 11;
inline constexpr int8_t kTftBl = 42;
inline constexpr uint16_t kDisplayWidth = 320;
inline constexpr uint16_t kDisplayHeight = 240;

// Shared I2C Bus (Keyboard ESP32-C3 + Touch GT911 + Mic ADC ES7210)
inline constexpr int8_t kI2cSda = 18;
inline constexpr int8_t kI2cScl = 8;
inline constexpr uint8_t kI2cAddrKeyboard = 0x55;
inline constexpr uint8_t kI2cAddrTouchPrimary = 0x5D;
inline constexpr uint8_t kI2cAddrTouchAlt = 0x14;
inline constexpr uint8_t kI2cAddrEs7210 = 0x40;

// Touch (GT911)
inline constexpr int8_t kTouchInt = 16;

// Trackball (Directional quadrature/Hall pins + Center Click / BOOT)
inline constexpr int8_t kTrackballUp = 3;      // BOARD_TBOX_G01 (verified in bring-up)
inline constexpr int8_t kTrackballDown = 15;   // BOARD_TBOX_G03
inline constexpr int8_t kTrackballLeft = 1;    // BOARD_TBOX_G04
inline constexpr int8_t kTrackballRight = 2;   // BOARD_TBOX_G02
inline constexpr int8_t kTrackballClick = 0;   // GPIO 0 (also BOOT strapping pin)

// LoRa (Semtech SX1262 on shared SPI; no external FEM)
inline constexpr int8_t kRadioCs = 9;
inline constexpr int8_t kRadioRst = 17;
inline constexpr int8_t kRadioBusy = 13;
inline constexpr int8_t kRadioDio1 = 45;
inline constexpr int8_t kLoraPaPower = -1;
inline constexpr int8_t kLoraPaEn = -1;
inline constexpr int8_t kLoraGc1109TxEn = -1;
inline constexpr int8_t kLoraKct8103lCtx = -1;

// MicroSD (TF card on shared SPI)
inline constexpr int8_t kSdCs = 39;

// GPS / GNSS (MIA-M10Q or L76K on UART0; replaces Grove port on T-Deck Plus)
inline constexpr int8_t kGpsTx = 43;  // ESP32 TX -> GPS RX
inline constexpr int8_t kGpsRx = 44;  // ESP32 RX <- GPS TX
inline constexpr int8_t kGpsEn = -1;
inline constexpr bool kGpsEnActiveLow = false;
inline constexpr int8_t kGpsRst = -1;
inline constexpr int8_t kGpsStandby = -1;

// Audio Speaker (MAX98357A I2S Class-D amp)
inline constexpr int8_t kI2sWs = 5;
inline constexpr int8_t kI2sBck = 7;
inline constexpr int8_t kI2sDout = 6;

// Audio Mic ADC (ES7210 I2S — initialized on-demand only)
inline constexpr int8_t kMicMclk = 48;
inline constexpr int8_t kMicLrck = 21;
inline constexpr int8_t kMicSck = 47;
inline constexpr int8_t kMicDin = 14;

#endif

}  // namespace lily::bsp::pins
