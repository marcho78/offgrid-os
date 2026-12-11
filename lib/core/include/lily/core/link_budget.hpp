#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace lily::core {

struct LinkBudgetEstimate {
  float bitrateBps = 0.0f;
  float airtimeMs = 0.0f;
  float sensitivityDbm = -120.0f;
  float linkBudgetDb = 120.0f;
  bool ldroRequired = false;
};

namespace detail {

inline float sfSnrLimitDb(uint8_t sf) {
  // Semtech SX1262 LoRa demodulation SNR threshold (dB)
  switch (sf) {
    case 5:
      return -2.5f;
    case 6:
      return -5.0f;
    case 7:
      return -7.5f;
    case 8:
      return -10.0f;
    case 9:
      return -12.5f;
    case 10:
      return -15.0f;
    case 11:
      return -17.5f;
    case 12:
    default:
      return -20.0f;
  }
}

}  // namespace detail

inline LinkBudgetEstimate computeLinkBudget(uint32_t bwHz,
                                            uint8_t sf,
                                            uint8_t crDenom,
                                            int8_t txPowerDbm,
                                            uint16_t preambleLen = 8,
                                            size_t payloadBytes = 32,
                                            bool crcEnabled = true) {
  if (bwHz < 7800U) bwHz = 62500U;
  if (sf < 5) sf = 5;
  if (sf > 12) sf = 12;
  if (crDenom < 5) crDenom = 5;
  if (crDenom > 8) crDenom = 8;
  if (preambleLen < 4) preambleLen = 8;
  if (txPowerDbm < -9) txPowerDbm = -9;
  if (txPowerDbm > 22) txPowerDbm = 22;

  const double bw = static_cast<double>(bwHz);
  const double twoPowSf = static_cast<double>(1U << sf);
  const double tSymSec = twoPowSf / bw;
  const bool ldro = (tSymSec > 0.016);  // Semtech SX1262 datasheet: LDRO when Tsym > 16 ms
  const int de = ldro ? 1 : 0;

  // Payload symbol count (Semtech SX1262 explicit header formula)
  const double num =
      8.0 * static_cast<double>(payloadBytes) - 4.0 * static_cast<double>(sf) + 28.0 +
      (crcEnabled ? 16.0 : 0.0);
  const double den = 4.0 * static_cast<double>(sf - 2 * de);
  double payloadCoeff = std::ceil(num / den);
  if (payloadCoeff < 0.0) {
    payloadCoeff = 0.0;
  }
  const double payloadSyms = 8.0 + payloadCoeff * static_cast<double>(crDenom);
  const double preambleSyms = static_cast<double>(preambleLen) + 4.25;
  const double airtimeMs = (preambleSyms + payloadSyms) * tSymSec * 1000.0;

  // Effective LoRa bitrate: SF * (BW / 2^SF) * (4 / CR_denom)
  const double bitrateBps =
      static_cast<double>(sf) * (bw / twoPowSf) * (4.0 / static_cast<double>(crDenom));

  // Receiver sensitivity: -174 + 10*log10(BW) + NF(6 dB) + SNR_limit(SF)
  const double sensDbm =
      -174.0 + 10.0 * std::log10(bw) + 6.0 + static_cast<double>(detail::sfSnrLimitDb(sf));
  const double linkBudgetDb = static_cast<double>(txPowerDbm) - sensDbm;

  LinkBudgetEstimate out{};
  out.bitrateBps = static_cast<float>(bitrateBps);
  out.airtimeMs = static_cast<float>(airtimeMs);
  out.sensitivityDbm = static_cast<float>(sensDbm);
  out.linkBudgetDb = static_cast<float>(linkBudgetDb);
  out.ldroRequired = ldro;
  return out;
}

}  // namespace lily::core
