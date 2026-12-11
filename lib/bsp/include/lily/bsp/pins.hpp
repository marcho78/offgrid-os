#pragma once

#include <cstdint>

namespace lily::bsp::pins {

// Power & Battery
inline constexpr int8_t kPowerOn = 10;   // Must be HIGH for peripheral rail on battery
inline constexpr int8_t kBatAdc = 4;     // 2:1 resistive divider VBAT ADC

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

// LoRa (Semtech SX1262 on shared SPI)
inline constexpr int8_t kRadioCs = 9;
inline constexpr int8_t kRadioRst = 17;
inline constexpr int8_t kRadioBusy = 13;
inline constexpr int8_t kRadioDio1 = 45;

// MicroSD (TF card on shared SPI)
inline constexpr int8_t kSdCs = 39;

// GPS / GNSS (MIA-M10Q or L76K on UART0; replaces Grove port on T-Deck Plus)
inline constexpr int8_t kGpsTx = 43;  // ESP32 TX -> GPS RX
inline constexpr int8_t kGpsRx = 44;  // ESP32 RX <- GPS TX

// Audio Speaker (MAX98357A I2S Class-D amp)
inline constexpr int8_t kI2sWs = 5;
inline constexpr int8_t kI2sBck = 7;
inline constexpr int8_t kI2sDout = 6;

// Audio Mic ADC (ES7210 I2S — initialized on-demand only)
inline constexpr int8_t kMicMclk = 48;
inline constexpr int8_t kMicLrck = 21;
inline constexpr int8_t kMicSck = 47;
inline constexpr int8_t kMicDin = 14;

}  // namespace lily::bsp::pins
