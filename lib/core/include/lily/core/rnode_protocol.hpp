#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace lily::core::rnode {

// Official Reticulum RNodeInterface TCP port & BLE NUS advertisement convention
inline constexpr uint16_t kTcpPort = 7633U;
inline constexpr size_t kMtu = 508U;
inline constexpr size_t kSingleAirMtu = 255U;
inline constexpr size_t kAirHeaderLen = 1U;
inline constexpr size_t kMaxSinglePayload = kSingleAirMtu - kAirHeaderLen;  // 254 bytes

// Reported RNode firmware version (RNodeInterface requires >= 1.52)
inline constexpr uint8_t kFwVersionMajor = 1U;
inline constexpr uint8_t kFwVersionMinor = 86U;  // 0x56 (matches RNode_Firmware v1.86)

// Hardware identification constants (markqvist/Reticulum RNodeInterface.py)
inline constexpr uint8_t kPlatformEsp32 = 0x80U;
inline constexpr uint8_t kMcuEsp32 = 0x92U;

// RSSI wire offset (RNodeInterface.RSSI_OFFSET = 157)
inline constexpr int16_t kRssiOffset = 157;

// Official RNode LoRa private sync word & minimum preamble symbols
inline constexpr uint8_t kDefaultSyncWord = 0x12U;
inline constexpr uint16_t kMinPreambleSymbols = 18U;

// Over-the-air 1-byte RNode header bitmasks
inline constexpr uint8_t kAirNibbleSeq = 0xF0U;
inline constexpr uint8_t kAirNibbleFlags = 0x0FU;
inline constexpr uint8_t kAirFlagSplit = 0x01U;
inline constexpr uint8_t kAirSeqUnset = 0xFFU;

// KISS framing special bytes
inline constexpr uint8_t kFend = 0xC0U;
inline constexpr uint8_t kFesc = 0xDBU;
inline constexpr uint8_t kTfend = 0xDCU;
inline constexpr uint8_t kTfesc = 0xDDU;

// Official RNode KISS command bytes (Framing.h / RNodeInterface.py)
inline constexpr uint8_t kCmdUnknown = 0xFEU;
inline constexpr uint8_t kCmdData = 0x00U;
inline constexpr uint8_t kCmdFrequency = 0x01U;
inline constexpr uint8_t kCmdBandwidth = 0x02U;
inline constexpr uint8_t kCmdTxPower = 0x03U;
inline constexpr uint8_t kCmdSf = 0x04U;
inline constexpr uint8_t kCmdCr = 0x05U;
inline constexpr uint8_t kCmdRadioState = 0x06U;
inline constexpr uint8_t kCmdRadioLock = 0x07U;
inline constexpr uint8_t kCmdDetect = 0x08U;
inline constexpr uint8_t kCmdImplicit = 0x09U;
inline constexpr uint8_t kCmdLeave = 0x0AU;
inline constexpr uint8_t kCmdStAlock = 0x0BU;
inline constexpr uint8_t kCmdLtAlock = 0x0CU;
inline constexpr uint8_t kCmdPromisc = 0x0EU;
inline constexpr uint8_t kCmdReady = 0x0FU;

inline constexpr uint8_t kCmdStatRx = 0x21U;
inline constexpr uint8_t kCmdStatTx = 0x22U;
inline constexpr uint8_t kCmdStatRssi = 0x23U;
inline constexpr uint8_t kCmdStatSnr = 0x24U;
inline constexpr uint8_t kCmdStatBat = 0x27U;
inline constexpr uint8_t kCmdBlink = 0x30U;
inline constexpr uint8_t kCmdRandom = 0x40U;
inline constexpr uint8_t kCmdFbExt = 0x41U;
inline constexpr uint8_t kCmdBoard = 0x47U;
inline constexpr uint8_t kCmdPlatform = 0x48U;
inline constexpr uint8_t kCmdMcu = 0x49U;
inline constexpr uint8_t kCmdFwVersion = 0x50U;
inline constexpr uint8_t kCmdReset = 0x55U;
inline constexpr uint8_t kCmdError = 0x90U;

// Handshake & state values
inline constexpr uint8_t kDetectReq = 0x73U;
inline constexpr uint8_t kDetectResp = 0x46U;
inline constexpr uint8_t kRadioStateOff = 0x00U;
inline constexpr uint8_t kRadioStateOn = 0x01U;
inline constexpr uint8_t kRadioStateAsk = 0xFFU;
inline constexpr uint8_t kResetByte = 0xF8U;

// Error codes
inline constexpr uint8_t kErrInitRadio = 0x01U;
inline constexpr uint8_t kErrTxFailed = 0x02U;
inline constexpr uint8_t kErrQueueFull = 0x04U;
inline constexpr uint8_t kErrMemoryLow = 0x05U;
inline constexpr uint8_t kErrModemTimeout = 0x06U;

// Battery states (CMD_STAT_BAT)
inline constexpr uint8_t kBatUnknown = 0x00U;
inline constexpr uint8_t kBatDischarging = 0x01U;
inline constexpr uint8_t kBatCharging = 0x02U;
inline constexpr uint8_t kBatCharged = 0x03U;

// Snaps any requested bandwidth (Hz) to the closest valid SX1262 LoRa bandwidth
// supported by RadioLib & official RNode firmware (7.8 kHz .. 500 kHz).
inline uint32_t snapBandwidthHz(uint32_t bwHz) {
  static constexpr uint32_t kValidBw[] = {
      7800U, 10400U, 15600U, 20800U, 31250U, 41700U, 62500U, 125000U, 250000U, 500000U,
  };
  uint32_t best = kValidBw[7];  // 125 kHz
  uint32_t bestDiff = 0xFFFFFFFFU;
  for (uint32_t v : kValidBw) {
    const uint32_t diff = (bwHz > v) ? (bwHz - v) : (v - bwHz);
    if (diff < bestDiff) {
      bestDiff = diff;
      best = v;
    }
  }
  return best;
}

// Computes exact RNode preamble symbol count matching RNode_Firmware Utilities.h
// (LORA_PREAMBLE_SYMBOLS_MIN = 18, target 24 ms or 6 ms when bitrate > 30 kbps).
inline uint16_t computePreambleSymbols(uint32_t bwHz, uint8_t sf, uint8_t crDenom) {
  if (bwHz == 0U || sf < 5U || sf > 12U || crDenom < 5U || crDenom > 8U) {
    return kMinPreambleSymbols;
  }
  const double bw = static_cast<double>(snapBandwidthHz(bwHz));
  const double twoPowSf = static_cast<double>(1U << sf);
  const double symbolRate = bw / twoPowSf;
  if (symbolRate <= 0.0) return kMinPreambleSymbols;
  const double symbolTimeMs = 1000.0 / symbolRate;
  const double bitrateBps =
      static_cast<double>(sf) * (4.0 / static_cast<double>(crDenom)) * (bw / twoPowSf);
  const double targetMs = (bitrateBps > 30000.0) ? 6.0 : 24.0;
  const long symbols = static_cast<long>(std::ceil(targetMs / symbolTimeMs));
  if (symbols < static_cast<long>(kMinPreambleSymbols)) return kMinPreambleSymbols;
  if (symbols > 256L) return 256U;
  return static_cast<uint16_t>(symbols);
}

// Convert dBm -> unsigned wire byte for CMD_STAT_RSSI (host decodes byte - 157)
inline uint8_t encodeRssiByte(float rssiDbm) {
  long v = std::lround(static_cast<double>(rssiDbm)) + static_cast<long>(kRssiOffset);
  if (v < 0L) v = 0L;
  if (v > 255L) v = 255L;
  return static_cast<uint8_t>(v);
}

// Convert SNR dB -> signed 0.25 dB steps wire byte for CMD_STAT_SNR
inline uint8_t encodeSnrByte(float snrDb) {
  long v = std::lround(static_cast<double>(snrDb) * 4.0);
  if (v < -128L) v = -128L;
  if (v > 127L) v = 127L;
  return static_cast<uint8_t>(static_cast<int8_t>(v));
}

// ============================================================================
// KISS Frame Encoding Helpers (zero heap, bounds-checked)
// ============================================================================

inline bool appendEscapedByte(uint8_t* out, size_t cap, size_t& pos, uint8_t b) {
  if (b == kFend) {
    if (pos + 2U > cap) return false;
    out[pos++] = kFesc;
    out[pos++] = kTfend;
    return true;
  }
  if (b == kFesc) {
    if (pos + 2U > cap) return false;
    out[pos++] = kFesc;
    out[pos++] = kTfesc;
    return true;
  }
  if (pos + 1U > cap) return false;
  out[pos++] = b;
  return true;
}

inline size_t encodeKissFrame(uint8_t cmd,
                              const uint8_t* payload,
                              size_t payloadLen,
                              uint8_t* out,
                              size_t cap,
                              bool escapePayload = true) {
  if (out == nullptr || cap < 3U) return 0U;
  size_t pos = 0U;
  out[pos++] = kFend;
  out[pos++] = cmd;
  if (payload != nullptr) {
    for (size_t i = 0; i < payloadLen; ++i) {
      if (escapePayload) {
        if (!appendEscapedByte(out, cap, pos, payload[i])) return 0U;
      } else {
        if (pos + 1U > cap) return 0U;
        out[pos++] = payload[i];
      }
    }
  }
  if (pos + 1U > cap) return 0U;
  out[pos++] = kFend;
  return pos;
}

inline size_t encodeSingleByteCmd(uint8_t cmd, uint8_t val, uint8_t* out, size_t cap,
                                  bool escape = false) {
  return encodeKissFrame(cmd, &val, 1U, out, cap, escape);
}

inline size_t encodeU16BeCmd(uint8_t cmd, uint16_t val, uint8_t* out, size_t cap) {
  const uint8_t buf[2] = {
      static_cast<uint8_t>((val >> 8) & 0xFFU),
      static_cast<uint8_t>(val & 0xFFU),
  };
  return encodeKissFrame(cmd, buf, sizeof(buf), out, cap, true);
}

inline size_t encodeU32BeCmd(uint8_t cmd, uint32_t val, uint8_t* out, size_t cap) {
  const uint8_t buf[4] = {
      static_cast<uint8_t>((val >> 24) & 0xFFU),
      static_cast<uint8_t>((val >> 16) & 0xFFU),
      static_cast<uint8_t>((val >> 8) & 0xFFU),
      static_cast<uint8_t>(val & 0xFFU),
  };
  return encodeKissFrame(cmd, buf, sizeof(buf), out, cap, true);
}

inline size_t encodeDetectResp(uint8_t* out, size_t cap) {
  return encodeSingleByteCmd(kCmdDetect, kDetectResp, out, cap, false);
}

inline size_t encodeFwVersion(uint8_t* out, size_t cap, uint8_t major = kFwVersionMajor,
                              uint8_t minor = kFwVersionMinor) {
  const uint8_t buf[2] = {major, minor};
  return encodeKissFrame(kCmdFwVersion, buf, sizeof(buf), out, cap, true);
}

inline size_t encodePlatform(uint8_t* out, size_t cap) {
  return encodeSingleByteCmd(kCmdPlatform, kPlatformEsp32, out, cap, false);
}

inline size_t encodeMcu(uint8_t* out, size_t cap) {
  return encodeSingleByteCmd(kCmdMcu, kMcuEsp32, out, cap, false);
}

inline size_t encodeReady(bool ready, uint8_t* out, size_t cap) {
  return encodeSingleByteCmd(kCmdReady, ready ? 0x01U : 0x00U, out, cap, false);
}

inline size_t encodeStatRssi(float rssiDbm, uint8_t* out, size_t cap) {
  return encodeSingleByteCmd(kCmdStatRssi, encodeRssiByte(rssiDbm), out, cap, true);
}

inline size_t encodeStatSnr(float snrDb, uint8_t* out, size_t cap) {
  return encodeSingleByteCmd(kCmdStatSnr, encodeSnrByte(snrDb), out, cap, true);
}

inline size_t encodeStatBattery(uint8_t state, uint8_t percent, uint8_t* out, size_t cap) {
  const uint8_t clamped = (percent > 100U) ? 100U : percent;
  const uint8_t buf[2] = {state, clamped};
  return encodeKissFrame(kCmdStatBat, buf, sizeof(buf), out, cap, true);
}

// ============================================================================
// Streaming KISS Decoder (handles Serial, TCP, and arbitrarily chunked BLE NUS)
// ============================================================================

struct KissEvent {
  uint8_t cmd = kCmdUnknown;
  const uint8_t* data = nullptr;
  size_t len = 0;
};

class KissStreamDecoder {
 public:
  void reset() {
    inFrame_ = false;
    escape_ = false;
    cmd_ = kCmdUnknown;
    len_ = 0;
    lastEvent_ = {};
  }

  // Feed one raw wire byte. Returns true when a complete KISS frame is ready in event().
  bool feedByte(uint8_t b) {
    if (b == kFend) {
      if (inFrame_ && cmd_ != kCmdUnknown && len_ > 0U) {
        lastEvent_.cmd = cmd_;
        lastEvent_.data = buf_;
        lastEvent_.len = len_;
        // Keep inFrame_ = true because RNodeInterface packs consecutive frames with a single
        // shared FEND delimiter (e.g. [FEND, DETECT, REQ, FEND, FW_VER, 0, FEND]).
        cmd_ = kCmdUnknown;
        len_ = 0U;
        escape_ = false;
        return true;
      }
      inFrame_ = true;
      escape_ = false;
      cmd_ = kCmdUnknown;
      len_ = 0U;
      return false;
    }

    if (!inFrame_) {
      return false;
    }

    if (cmd_ == kCmdUnknown) {
      cmd_ = b;
      len_ = 0U;
      escape_ = false;
      return false;
    }

    if (b == kFesc) {
      escape_ = true;
      return false;
    }

    if (escape_) {
      if (b == kTfend) {
        b = kFend;
      } else if (b == kTfesc) {
        b = kFesc;
      }
      escape_ = false;
    }

    if (len_ < sizeof(buf_)) {
      buf_[len_++] = b;
    }
    return false;
  }

  const KissEvent& event() const { return lastEvent_; }

 private:
  bool inFrame_ = false;
  bool escape_ = false;
  uint8_t cmd_ = kCmdUnknown;
  uint8_t buf_[kMtu]{};
  size_t len_ = 0U;
  KissEvent lastEvent_{};
};

// ============================================================================
// Over-the-Air RNode Packet Splitting (TX) & Reassembly (RX)
// Matches RNode_Firmware.ino transmit() & receive_callback() byte-for-byte.
// ============================================================================

struct AirSplitFrames {
  uint8_t partCount = 0;  // 1 or 2
  uint8_t part1[kSingleAirMtu]{};
  uint8_t part1Len = 0;
  uint8_t part2[kSingleAirMtu]{};
  uint8_t part2Len = 0;
};

inline bool buildAirFrames(const uint8_t* payload,
                           size_t payloadLen,
                           uint8_t seq4Bit,
                           bool promisc,
                           AirSplitFrames& out) {
  out.partCount = 0;
  out.part1Len = 0;
  out.part2Len = 0;
  if (payload == nullptr || payloadLen == 0U || payloadLen > kMtu) {
    return false;
  }
  if (promisc) {
    const size_t n = payloadLen > kSingleAirMtu ? kSingleAirMtu : payloadLen;
    std::memcpy(out.part1, payload, n);
    out.part1Len = static_cast<uint8_t>(n);
    out.partCount = 1U;
    return true;
  }

  uint8_t header = static_cast<uint8_t>((seq4Bit & 0x0FU) << 4);
  if (payloadLen <= kMaxSinglePayload) {
    out.part1[0] = header;
    std::memcpy(out.part1 + 1U, payload, payloadLen);
    out.part1Len = static_cast<uint8_t>(payloadLen + 1U);
    out.partCount = 1U;
    return true;
  }

  header = static_cast<uint8_t>(header | kAirFlagSplit);
  out.part1[0] = header;
  std::memcpy(out.part1 + 1U, payload, kMaxSinglePayload);
  out.part1Len = static_cast<uint8_t>(kSingleAirMtu);

  const size_t rem = payloadLen - kMaxSinglePayload;
  out.part2[0] = header;
  std::memcpy(out.part2 + 1U, payload + kMaxSinglePayload, rem);
  out.part2Len = static_cast<uint8_t>(rem + 1U);
  out.partCount = 2U;
  return true;
}

class AirReassembler {
 public:
  void reset() {
    seq_ = kAirSeqUnset;
    len_ = 0U;
    rssiDbm_ = -120.0f;
    snrDb_ = 0.0f;
  }

  // Feed one raw LoRa air packet. Returns true when a complete Reticulum payload
  // is ready via payload()/payloadLen()/rssiDbm()/snrDb().
  bool feedAirPacket(const uint8_t* raw,
                     size_t rawLen,
                     float rssiDbm,
                     float snrDb,
                     bool promisc) {
    if (raw == nullptr || rawLen == 0U) return false;

    if (promisc) {
      const size_t n = rawLen > kMtu ? kMtu : rawLen;
      std::memcpy(buf_, raw, n);
      len_ = n;
      seq_ = kAirSeqUnset;
      rssiDbm_ = rssiDbm;
      snrDb_ = snrDb;
      return true;
    }

    if (rawLen < 2U) {
      return false;  // Needs at least 1-byte header + 1-byte payload
    }
    const uint8_t header = raw[0];
    const uint8_t seq = static_cast<uint8_t>((header & kAirNibbleSeq) >> 4);
    const bool isSplit = (header & kAirFlagSplit) != 0U;
    const uint8_t* body = raw + 1U;
    const size_t bodyLen = rawLen - 1U;

    if (isSplit && seq_ == kAirSeqUnset) {
      // First half of a split packet
      const size_t n = bodyLen > kMtu ? kMtu : bodyLen;
      std::memcpy(buf_, body, n);
      len_ = n;
      seq_ = seq;
      rssiDbm_ = rssiDbm;
      snrDb_ = snrDb;
      return false;
    }

    if (isSplit && seq_ == seq) {
      // Second half of matching split packet
      const size_t space = (len_ < kMtu) ? (kMtu - len_) : 0U;
      const size_t n = bodyLen < space ? bodyLen : space;
      if (n > 0U) {
        std::memcpy(buf_ + len_, body, n);
        len_ += n;
      }
      rssiDbm_ = (rssiDbm_ + rssiDbm) * 0.5f;
      snrDb_ = (snrDb_ + snrDb) * 0.5f;
      seq_ = kAirSeqUnset;
      return true;
    }

    if (isSplit && seq_ != seq) {
      // Missed part 2 of earlier split; start fresh with new split packet's part 1
      const size_t n = bodyLen > kMtu ? kMtu : bodyLen;
      std::memcpy(buf_, body, n);
      len_ = n;
      seq_ = seq;
      rssiDbm_ = rssiDbm;
      snrDb_ = snrDb;
      return false;
    }

    // Non-split packet: discard any incomplete prior split fragment
    const size_t n = bodyLen > kMtu ? kMtu : bodyLen;
    std::memcpy(buf_, body, n);
    len_ = n;
    seq_ = kAirSeqUnset;
    rssiDbm_ = rssiDbm;
    snrDb_ = snrDb;
    return true;
  }

  const uint8_t* payload() const { return buf_; }
  size_t payloadLen() const { return len_; }
  float rssiDbm() const { return rssiDbm_; }
  float snrDb() const { return snrDb_; }

 private:
  uint8_t seq_ = kAirSeqUnset;
  uint8_t buf_[kMtu]{};
  size_t len_ = 0U;
  float rssiDbm_ = -120.0f;
  float snrDb_ = 0.0f;
};

}  // namespace lily::core::rnode
