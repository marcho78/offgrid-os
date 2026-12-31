#pragma once

#include <cstddef>
#include <cstdint>

namespace lily::core {

enum class LoraFemType : uint8_t {
  None = 0,
  Gc1109 = 1,    // Heltec WiFi LoRa 32 V4.0 / V4.2 (CSD=GPIO2, CPS=GPIO46, VFEM=GPIO7)
  Kct8103l = 2,  // Heltec WiFi LoRa 32 V4.3 (CSD=GPIO2, CTX=GPIO5, VFEM=GPIO7)
};

inline constexpr const char* loraFemName(LoraFemType fem) {
  switch (fem) {
    case LoraFemType::Gc1109:
      return "GC1109";
    case LoraFemType::Kct8103l:
      return "KCT8103L";
    case LoraFemType::None:
    default:
      return "none";
  }
}

inline constexpr int8_t loraFemMaxOutputDbm(LoraFemType fem) {
  switch (fem) {
    case LoraFemType::Gc1109:
    case LoraFemType::Kct8103l:
      return 28;
    case LoraFemType::None:
    default:
      return 22;
  }
}

// Convert requested antenna output power (dBm) into the safe Semtech SX1262
// drive power (dBm) feeding an external PA/FEM + onboard Pi attenuator.
// Measured non-linear PA compression gain tables match upstream Meshtastic
// LoRaFEMInterface calibration for Heltec WiFi LoRa 32 V4.2 (GC1109) and
// V4.3 (KCT8103L), preventing PA saturation/overdrive.
inline int8_t femConvertTxPowerDbm(LoraFemType fem, int8_t requestedOutputDbm) {
  if (fem == LoraFemType::None) {
    if (requestedOutputDbm < -9) return -9;
    if (requestedOutputDbm > 22) return 22;
    return requestedOutputDbm;
  }

  // Indexed by SX1262 output power 0..21 dBm -> net external gain (dB) after Pi pad
  static constexpr int8_t kGc1109Gain[22] = {
      11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11,
      11, 11, 11, 11, 11, 10, 10, 9,  9,  8,  7,
  };
  static constexpr int8_t kKct8103lGain[22] = {
      13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13,
      13, 13, 13, 12, 12, 11, 11, 10, 9,  8,  7,
  };

  const int8_t* gainTable =
      (fem == LoraFemType::Kct8103l) ? kKct8103lGain : kGc1109Gain;
  constexpr int kPoints = 22;

  int8_t clampedTarget = requestedOutputDbm;
  const int8_t maxOut = loraFemMaxOutputDbm(fem);
  if (clampedTarget > maxOut) {
    clampedTarget = maxOut;
  }

  int8_t sxDbm = clampedTarget;
  for (int radioDbm = 0; radioDbm < kPoints; ++radioDbm) {
    const int achieved = radioDbm + static_cast<int>(gainTable[radioDbm]);
    if (achieved > static_cast<int>(clampedTarget) ||
        (radioDbm == (kPoints - 1) && achieved <= static_cast<int>(clampedTarget))) {
      sxDbm = static_cast<int8_t>(static_cast<int>(clampedTarget) -
                                  static_cast<int>(gainTable[radioDbm]));
      break;
    }
  }

  if (sxDbm < -9) sxDbm = -9;
  if (sxDbm > 21) sxDbm = 21;  // Never drive SX1262 past 21 dBm into the FEM
  return sxDbm;
}

}  // namespace lily::core
