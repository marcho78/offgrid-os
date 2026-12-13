#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "lily/core/meshtastic_codec.hpp"
#include "lily/core/radio_regions.hpp"

namespace lily::core::companion {

namespace detail {

inline uint16_t readLe16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t readLe32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline void writeLe16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
}

inline void writeLe32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
  p[2] = static_cast<uint8_t>((v >> 16) & 0xFFU);
  p[3] = static_cast<uint8_t>((v >> 24) & 0xFFU);
}

inline void writeFloatLe(uint8_t* p, float f) {
  uint32_t bits = 0;
  std::memcpy(&bits, &f, sizeof(bits));
  writeLe32(p, bits);
}

inline bool pbWriteFloatField(uint8_t* buf,
                              size_t cap,
                              size_t& pos,
                              uint32_t fieldNum,
                              float val) {
  if (!core::meshtastic::detail::pbWriteVarint(
          buf, cap, pos, (static_cast<uint64_t>(fieldNum) << 3) | 5ULL)) {
    return false;
  }
  if (pos + 4 > cap) return false;
  writeFloatLe(buf + pos, val);
  pos += 4;
  return true;
}

inline bool pbWriteSFixed32Field(uint8_t* buf,
                                 size_t cap,
                                 size_t& pos,
                                 uint32_t fieldNum,
                                 int32_t val) {
  return core::meshtastic::detail::pbWriteFixed32Field(buf, cap, pos, fieldNum,
                                                       static_cast<uint32_t>(val));
}

}  // namespace detail

// ============================================================================
// 1. MeshCore Companion Radio Protocol (BLE NUS 6E400001 + Wi-Fi TCP :5000)
// ============================================================================

namespace meshcore {

inline constexpr uint16_t kTcpPort = 5000;
inline constexpr uint8_t kTcpFrameIn = 0x3C;   // '<' App -> Radio
inline constexpr uint8_t kTcpFrameOut = 0x3E;  // '>' Radio -> App

// Commands (App -> Radio)
inline constexpr uint8_t kCmdAppStart = 0x01;
inline constexpr uint8_t kCmdSendTxtMsg = 0x02;
inline constexpr uint8_t kCmdSendChannelTxtMsg = 0x03;
inline constexpr uint8_t kCmdGetContacts = 0x04;
inline constexpr uint8_t kCmdGetDeviceTime = 0x05;
inline constexpr uint8_t kCmdSetDeviceTime = 0x06;
inline constexpr uint8_t kCmdSendSelfAdvert = 0x07;
inline constexpr uint8_t kCmdSetAdvertName = 0x08;
inline constexpr uint8_t kCmdSyncNextMessage = 0x0A;
inline constexpr uint8_t kCmdSetRadioParams = 0x0B;
inline constexpr uint8_t kCmdSetRadioTxPower = 0x0C;
inline constexpr uint8_t kCmdSetAdvertLatLon = 0x0E;
inline constexpr uint8_t kCmdGetBattAndStorage = 0x14;
inline constexpr uint8_t kCmdDeviceQuery = 0x16;
inline constexpr uint8_t kCmdGetChannel = 0x1F;
inline constexpr uint8_t kCmdSetChannel = 0x20;
inline constexpr uint8_t kCmdGetCustomVars = 0x28;
inline constexpr uint8_t kCmdGetStats = 0x38;
inline constexpr uint8_t kCmdSetPathHashMode = 0x3D;

// Stats sub-types for CMD_GET_STATS (0x38) / RESP_STATS (0x18)
inline constexpr uint8_t kStatsTypeCore = 0x00;
inline constexpr uint8_t kStatsTypeRadio = 0x01;
inline constexpr uint8_t kStatsTypePackets = 0x02;

// Responses (Radio -> App)
inline constexpr uint8_t kRespOk = 0x00;
inline constexpr uint8_t kRespErr = 0x01;
inline constexpr uint8_t kRespContactsStart = 0x02;
inline constexpr uint8_t kRespContact = 0x03;
inline constexpr uint8_t kRespEndOfContacts = 0x04;
inline constexpr uint8_t kRespSelfInfo = 0x05;
inline constexpr uint8_t kRespSent = 0x06;
inline constexpr uint8_t kRespContactMsgRecv = 0x07;
inline constexpr uint8_t kRespChannelMsgRecv = 0x08;
inline constexpr uint8_t kRespCurrTime = 0x09;
inline constexpr uint8_t kRespNoMoreMessages = 0x0A;
inline constexpr uint8_t kRespBattAndStorage = 0x0C;
inline constexpr uint8_t kRespDeviceInfo = 0x0D;
inline constexpr uint8_t kRespContactMsgRecvV3 = 0x10;
inline constexpr uint8_t kRespChannelMsgRecvV3 = 0x11;
inline constexpr uint8_t kRespChannelInfo = 0x12;
inline constexpr uint8_t kRespCustomVars = 0x15;
inline constexpr uint8_t kRespStats = 0x18;

// Asynchronous Push Notifications (Radio -> App)
inline constexpr uint8_t kPushAdvert = 0x80;
inline constexpr uint8_t kPushMsgWaiting = 0x83;

inline size_t encodeOk(uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 1) return 0;
  out[0] = kRespOk;
  return 1;
}

inline size_t encodeErr(uint8_t errCode, uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 2) return 0;
  out[0] = kRespErr;
  out[1] = errCode;
  return 2;
}

inline size_t encodeSelfInfo(uint8_t advType,
                             uint8_t txPowerDbm,
                             uint8_t maxTxPowerDbm,
                             const uint8_t pubKey32[32],
                             int32_t advLatE6,
                             int32_t advLonE6,
                             uint32_t freqKhz,
                             uint32_t bwHz,
                             uint8_t sf,
                             uint8_t crDenom,
                             const char* nodeName,
                             uint8_t* out,
                             size_t cap) {
  const size_t nameLen = (nodeName != nullptr) ? std::strlen(nodeName) : 0;
  const size_t clampedName = nameLen > 31 ? 31 : nameLen;
  const size_t total = 58 + clampedName;
  if (out == nullptr || cap < total) return 0;
  std::memset(out, 0, total);
  out[0] = kRespSelfInfo;
  out[1] = advType;
  out[2] = txPowerDbm;
  out[3] = maxTxPowerDbm;
  if (pubKey32 != nullptr) {
    std::memcpy(out + 4, pubKey32, 32);
  }
  detail::writeLe32(out + 36, static_cast<uint32_t>(advLatE6));
  detail::writeLe32(out + 40, static_cast<uint32_t>(advLonE6));
  out[44] = 0;  // multi_acks
  out[45] = 1;  // adv_loc_policy = share
  out[46] = 0;  // telemetry_modes
  out[47] = 0;  // manual_add_contacts = false
  // radio_freq is in kHz * 1000 = Hz? Wait: MeshCore uses kHz (e.g. 927875 -> 927.875 MHz)
  // Wait: MeshCore companion_radio MyMesh.cpp writes uint32_t freq = radio_freq_mhz * 1000 (= kHz)!
  detail::writeLe32(out + 48, freqKhz);
  detail::writeLe32(out + 52, bwHz);  // bw in Hz (kHz * 1000, e.g. 62500)
  out[56] = sf;
  out[57] = crDenom;
  if (clampedName > 0) {
    std::memcpy(out + 58, nodeName, clampedName);
  }
  return total;
}

inline size_t encodeDeviceInfo(uint8_t protoVer,
                               uint8_t maxContacts,
                               uint8_t maxChannels,
                               uint32_t blePin,
                               const char* buildDate,
                               const char* model,
                               const char* semVer,
                               uint8_t* out,
                               size_t cap,
                               uint8_t clientRepeat = 0U,
                               uint8_t pathHashMode = 0U) {
  const size_t total = (protoVer >= 10U) ? 82U : ((protoVer >= 9U) ? 81U : 80U);
  if (out == nullptr || cap < total) return 0;
  std::memset(out, 0, total);
  out[0] = kRespDeviceInfo;
  out[1] = protoVer;
  out[2] = static_cast<uint8_t>(maxContacts / 2U);
  out[3] = maxChannels;
  detail::writeLe32(out + 4, blePin);
  if (buildDate != nullptr) {
    snprintf(reinterpret_cast<char*>(out + 8), 12, "%s", buildDate);
  }
  if (model != nullptr) {
    snprintf(reinterpret_cast<char*>(out + 20), 40, "%s", model);
  }
  if (semVer != nullptr) {
    snprintf(reinterpret_cast<char*>(out + 60), 20, "%s", semVer);
  }
  if (protoVer >= 9U) {
    out[80] = clientRepeat;
  }
  if (protoVer >= 10U) {
    out[81] = (pathHashMode <= 2U) ? pathHashMode : 0U;
  }
  return total;
}

inline size_t encodeStatsCore(uint16_t batteryMv,
                              uint32_t uptimeSec,
                              uint16_t errFlags,
                              uint8_t queueLen,
                              uint8_t* out,
                              size_t cap) {
  if (out == nullptr || cap < 11U) return 0;
  out[0] = kRespStats;
  out[1] = kStatsTypeCore;
  detail::writeLe16(out + 2, batteryMv);
  detail::writeLe32(out + 4, uptimeSec);
  detail::writeLe16(out + 8, errFlags);
  out[10] = queueLen;
  return 11U;
}

inline size_t encodeStatsRadio(int16_t noiseFloorDbm,
                               int8_t lastRssiDbm,
                               float lastSnrDb,
                               uint32_t txAirSec,
                               uint32_t rxAirSec,
                               uint8_t* out,
                               size_t cap) {
  if (out == nullptr || cap < 14U) return 0;
  out[0] = kRespStats;
  out[1] = kStatsTypeRadio;
  detail::writeLe16(out + 2, static_cast<uint16_t>(noiseFloorDbm));
  out[4] = static_cast<uint8_t>(lastRssiDbm);
  int32_t snrQ = static_cast<int32_t>(lastSnrDb * 4.0f);
  if (snrQ < -128) snrQ = -128;
  if (snrQ > 127) snrQ = 127;
  out[5] = static_cast<uint8_t>(static_cast<int8_t>(snrQ));
  detail::writeLe32(out + 6, txAirSec);
  detail::writeLe32(out + 10, rxAirSec);
  return 14U;
}

inline size_t encodeStatsPackets(uint32_t recvCount,
                                 uint32_t sentCount,
                                 uint32_t floodTx,
                                 uint32_t directTx,
                                 uint32_t floodRx,
                                 uint32_t directRx,
                                 uint8_t* out,
                                 size_t cap) {
  if (out == nullptr || cap < 26U) return 0;
  out[0] = kRespStats;
  out[1] = kStatsTypePackets;
  detail::writeLe32(out + 2, recvCount);
  detail::writeLe32(out + 6, sentCount);
  detail::writeLe32(out + 10, floodTx);
  detail::writeLe32(out + 14, directTx);
  detail::writeLe32(out + 18, floodRx);
  detail::writeLe32(out + 22, directRx);
  return 26U;
}

inline size_t encodeContactsStart(uint32_t count, uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 5) return 0;
  out[0] = kRespContactsStart;
  detail::writeLe32(out + 1, count);
  return 5;
}

inline size_t encodeContact(const uint8_t pubKey32[32],
                            uint8_t nodeType,
                            int8_t outPathLen,
                            const char* advName,
                            uint32_t lastAdvertSec,
                            int32_t latE6,
                            int32_t lonE6,
                            uint32_t lastModSec,
                            uint8_t* out,
                            size_t cap) {
  if (out == nullptr || cap < 148) return 0;
  std::memset(out, 0, 148);
  out[0] = kRespContact;
  if (pubKey32 != nullptr) {
    std::memcpy(out + 1, pubKey32, 32);
  }
  out[33] = nodeType == 0 ? 1U : nodeType;
  out[34] = 0;  // flags
  out[35] = static_cast<uint8_t>(outPathLen);
  // out[36..99] = 64B out_path (zeros)
  if (advName != nullptr) {
    snprintf(reinterpret_cast<char*>(out + 100), 32, "%s", advName);
  }
  detail::writeLe32(out + 132, lastAdvertSec);
  detail::writeLe32(out + 136, static_cast<uint32_t>(latE6));
  detail::writeLe32(out + 140, static_cast<uint32_t>(lonE6));
  detail::writeLe32(out + 144, lastModSec);
  return 148;
}

inline size_t encodeEndOfContacts(uint32_t mostRecentModSec, uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 5) return 0;
  out[0] = kRespEndOfContacts;
  detail::writeLe32(out + 1, mostRecentModSec);
  return 5;
}

inline size_t encodeChannelInfo(uint8_t chIdx,
                                const char* name,
                                const uint8_t secret16[16],
                                uint8_t* out,
                                size_t cap) {
  if (out == nullptr || cap < 50) return 0;
  std::memset(out, 0, 50);
  out[0] = kRespChannelInfo;
  out[1] = chIdx;
  if (name != nullptr) {
    snprintf(reinterpret_cast<char*>(out + 2), 32, "%s", name);
  }
  if (secret16 != nullptr) {
    std::memcpy(out + 34, secret16, 16);
  }
  return 50;
}

inline size_t encodeBattAndStorage(uint16_t batteryMv,
                                   uint32_t usedKb,
                                   uint32_t totalKb,
                                   uint8_t* out,
                                   size_t cap) {
  if (out == nullptr || cap < 11) return 0;
  out[0] = kRespBattAndStorage;
  detail::writeLe16(out + 1, batteryMv);
  detail::writeLe32(out + 3, usedKb);
  detail::writeLe32(out + 7, totalKb);
  return 11;
}

inline size_t encodeCurrTime(uint32_t epochSec, uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 5) return 0;
  out[0] = kRespCurrTime;
  detail::writeLe32(out + 1, epochSec);
  return 5;
}

inline size_t encodeSent(bool flood,
                         uint32_t expectedAckTag,
                         uint32_t timeoutMs,
                         uint8_t* out,
                         size_t cap) {
  if (out == nullptr || cap < 10) return 0;
  out[0] = kRespSent;
  out[1] = flood ? 1U : 0U;
  detail::writeLe32(out + 2, expectedAckTag);
  detail::writeLe32(out + 6, timeoutMs);
  return 10;
}

inline size_t encodeNoMoreMessages(uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 1) return 0;
  out[0] = kRespNoMoreMessages;
  return 1;
}

inline size_t encodePushMsgWaiting(uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 1) return 0;
  out[0] = kPushMsgWaiting;
  return 1;
}

inline size_t encodeContactMsgRecv(bool v3,
                                   float snrDb,
                                   const uint8_t pubKey6[6],
                                   uint8_t pathLen,
                                   uint8_t txtType,
                                   uint32_t timestampSec,
                                   const char* text,
                                   uint8_t* out,
                                   size_t cap) {
  const size_t hdr = v3 ? 16U : 13U;
  const size_t textLen = (text != nullptr) ? std::strlen(text) : 0;
  const size_t maxText = (cap > hdr) ? (cap - hdr) : 0;
  const size_t copyLen = textLen < maxText ? textLen : maxText;
  if (out == nullptr || cap < hdr) return 0;

  size_t pos = 0;
  if (v3) {
    out[pos++] = kRespContactMsgRecvV3;
    const int snr4 = static_cast<int>(std::lround(snrDb * 4.0f));
    out[pos++] = static_cast<uint8_t>(
        static_cast<int8_t>(snr4 < -128 ? -128 : (snr4 > 127 ? 127 : snr4)));
    out[pos++] = 0;
    out[pos++] = 0;
  } else {
    out[pos++] = kRespContactMsgRecv;
  }
  if (pubKey6 != nullptr) {
    std::memcpy(out + pos, pubKey6, 6);
  } else {
    std::memset(out + pos, 0, 6);
  }
  pos += 6;
  out[pos++] = pathLen;
  out[pos++] = txtType;
  detail::writeLe32(out + pos, timestampSec);
  pos += 4;
  if (copyLen > 0) {
    std::memcpy(out + pos, text, copyLen);
    pos += copyLen;
  }
  return pos;
}

inline size_t encodeChannelMsgRecv(bool v3,
                                   float snrDb,
                                   uint8_t chIdx,
                                   uint8_t pathLen,
                                   uint8_t txtType,
                                   uint32_t timestampSec,
                                   const char* text,
                                   uint8_t* out,
                                   size_t cap) {
  const size_t hdr = v3 ? 11U : 8U;
  const size_t textLen = (text != nullptr) ? std::strlen(text) : 0;
  const size_t maxText = (cap > hdr) ? (cap - hdr) : 0;
  const size_t copyLen = textLen < maxText ? textLen : maxText;
  if (out == nullptr || cap < hdr) return 0;

  size_t pos = 0;
  if (v3) {
    out[pos++] = kRespChannelMsgRecvV3;
    const int snr4 = static_cast<int>(std::lround(snrDb * 4.0f));
    out[pos++] = static_cast<uint8_t>(
        static_cast<int8_t>(snr4 < -128 ? -128 : (snr4 > 127 ? 127 : snr4)));
    out[pos++] = 0;
    out[pos++] = 0;
  } else {
    out[pos++] = kRespChannelMsgRecv;
  }
  out[pos++] = chIdx;
  out[pos++] = pathLen;
  out[pos++] = txtType;
  detail::writeLe32(out + pos, timestampSec);
  pos += 4;
  if (copyLen > 0) {
    std::memcpy(out + pos, text, copyLen);
    pos += copyLen;
  }
  return pos;
}

// MeshCore TCP stream framer: '<' (0x3C) + LE16 len + payload (App -> Radio)
//                             '>' (0x3E) + LE16 len + payload (Radio -> App)
class MeshCoreTcpFramer {
 public:
  static constexpr size_t kMaxFrameLen = 256;

  void reset() {
    state_ = State::WaitStart;
    expected_ = 0;
    pos_ = 0;
  }

  // Returns true when a complete frame is ready in frame() / frameLen()
  bool feedByte(uint8_t b) {
    switch (state_) {
      case State::WaitStart:
        if (b == kTcpFrameIn) {
          state_ = State::LenLo;
        }
        return false;
      case State::LenLo:
        expected_ = b;
        state_ = State::LenHi;
        return false;
      case State::LenHi:
        expected_ = static_cast<uint16_t>(expected_ | (static_cast<uint16_t>(b) << 8));
        if (expected_ == 0 || expected_ > kMaxFrameLen) {
          state_ = State::WaitStart;
          return false;
        }
        pos_ = 0;
        state_ = State::Payload;
        return false;
      case State::Payload:
        buf_[pos_++] = b;
        if (pos_ >= expected_) {
          lastLen_ = expected_;
          state_ = State::WaitStart;
          return true;
        }
        return false;
    }
    return false;
  }

  const uint8_t* frame() const { return buf_; }
  size_t frameLen() const { return lastLen_; }

  static size_t wrapOutbound(const uint8_t* payload, size_t len, uint8_t* out, size_t cap) {
    if (payload == nullptr || out == nullptr || len == 0 || len + 3 > cap) return 0;
    out[0] = kTcpFrameOut;
    detail::writeLe16(out + 1, static_cast<uint16_t>(len));
    std::memcpy(out + 3, payload, len);
    return len + 3;
  }

 private:
  enum class State : uint8_t { WaitStart, LenLo, LenHi, Payload };
  State state_ = State::WaitStart;
  uint16_t expected_ = 0;
  uint16_t pos_ = 0;
  size_t lastLen_ = 0;
  uint8_t buf_[kMaxFrameLen]{};
};

}  // namespace meshcore

// ============================================================================
// 2. Meshtastic Companion Protobuf API (BLE 6BA1B218 + Wi-Fi TCP :4403)
// ============================================================================

namespace meshtastic {

inline constexpr uint16_t kTcpPort = 4403;
inline constexpr uint8_t kStreamMagic0 = 0x94;
inline constexpr uint8_t kStreamMagic1 = 0xC3;
inline constexpr uint32_t kSpecialNonceOnlyConfig = 69420U;
inline constexpr uint32_t kSpecialNonceOnlyNodes = 69421U;

enum class ToRadioKind : uint8_t {
  Unknown = 0,
  WantConfig,
  TextPacket,
  Heartbeat,
  Disconnect,
};

struct ToRadioParsed {
  ToRadioKind kind = ToRadioKind::Unknown;
  uint32_t wantConfigId = 0;
  uint32_t toNode = core::meshtastic::kBroadcastAddr;
  uint8_t channelIdx = 0;
  uint32_t packetId = 0;
  bool wantAck = false;
  uint32_t portNum = 0;
  char text[180]{};
};

inline bool parseToRadio(const uint8_t* buf, size_t len, ToRadioParsed& out) {
  out = ToRadioParsed{};
  if (buf == nullptr || len == 0) return false;
  size_t pos = 0;
  while (pos < len) {
    uint64_t tag = 0;
    if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wt = static_cast<uint8_t>(tag & 0x07U);

    if (field == 3U && wt == 0U) {
      uint64_t cfgId = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, cfgId)) return false;
      out.kind = ToRadioKind::WantConfig;
      out.wantConfigId = static_cast<uint32_t>(cfgId);
    } else if (field == 4U && wt == 0U) {
      uint64_t disc = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, disc)) return false;
      if (disc != 0) out.kind = ToRadioKind::Disconnect;
    } else if (field == 7U && wt == 2U) {
      uint64_t hbLen = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, hbLen)) return false;
      if (pos + hbLen > len) return false;
      pos += static_cast<size_t>(hbLen);
      out.kind = ToRadioKind::Heartbeat;
    } else if (field == 1U && wt == 2U) {
      // MeshPacket submessage
      uint64_t pktLen = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, pktLen)) return false;
      if (pos + pktLen > len) return false;
      const uint8_t* pBuf = buf + pos;
      const size_t pLen = static_cast<size_t>(pktLen);
      pos += pLen;

      size_t pPos = 0;
      while (pPos < pLen) {
        uint64_t pTag = 0;
        if (!core::meshtastic::detail::pbReadVarint(pBuf, pLen, pPos, pTag)) break;
        const uint32_t pf = static_cast<uint32_t>(pTag >> 3);
        const uint8_t pwt = static_cast<uint8_t>(pTag & 0x07U);
        if (pf == 2U && pwt == 5U && pPos + 4 <= pLen) {
          out.toNode = detail::readLe32(pBuf + pPos);
          pPos += 4;
        } else if (pf == 3U && pwt == 0U) {
          uint64_t ch = 0;
          if (!core::meshtastic::detail::pbReadVarint(pBuf, pLen, pPos, ch)) break;
          out.channelIdx = static_cast<uint8_t>(ch);
        } else if (pf == 6U && pwt == 5U && pPos + 4 <= pLen) {
          out.packetId = detail::readLe32(pBuf + pPos);
          pPos += 4;
        } else if (pf == 8U && pwt == 0U) {
          uint64_t wa = 0;
          if (!core::meshtastic::detail::pbReadVarint(pBuf, pLen, pPos, wa)) break;
          out.wantAck = (wa != 0);
        } else if (pf == 4U && pwt == 2U) {
          // Data submessage
          uint64_t dLen = 0;
          if (!core::meshtastic::detail::pbReadVarint(pBuf, pLen, pPos, dLen)) break;
          if (pPos + dLen > pLen) break;
          const uint8_t* dBuf = pBuf + pPos;
          const size_t dataLen = static_cast<size_t>(dLen);
          pPos += dataLen;
          size_t dPos = 0;
          while (dPos < dataLen) {
            uint64_t dTag = 0;
            if (!core::meshtastic::detail::pbReadVarint(dBuf, dataLen, dPos, dTag)) break;
            const uint32_t df = static_cast<uint32_t>(dTag >> 3);
            const uint8_t dwt = static_cast<uint8_t>(dTag & 0x07U);
            if (df == 1U && dwt == 0U) {
              uint64_t pn = 0;
              if (!core::meshtastic::detail::pbReadVarint(dBuf, dataLen, dPos, pn)) break;
              out.portNum = static_cast<uint32_t>(pn);
            } else if (df == 2U && dwt == 2U) {
              uint64_t payLen = 0;
              if (!core::meshtastic::detail::pbReadVarint(dBuf, dataLen, dPos, payLen)) break;
              if (dPos + payLen > dataLen) break;
              const size_t copy =
                  payLen < (sizeof(out.text) - 1) ? static_cast<size_t>(payLen)
                                                  : (sizeof(out.text) - 1);
              std::memcpy(out.text, dBuf + dPos, copy);
              out.text[copy] = '\0';
              dPos += static_cast<size_t>(payLen);
            } else {
              if (!core::meshtastic::detail::pbSkipField(dBuf, dataLen, dPos, dwt)) break;
            }
          }
          if (out.portNum == static_cast<uint32_t>(core::meshtastic::PortNum::TextMessage) &&
              out.text[0] != '\0') {
            out.kind = ToRadioKind::TextPacket;
          }
        } else {
          if (!core::meshtastic::detail::pbSkipField(pBuf, pLen, pPos, pwt)) break;
        }
      }
    } else {
      if (!core::meshtastic::detail::pbSkipField(buf, len, pos, wt)) return false;
    }
  }
  return out.kind != ToRadioKind::Unknown;
}

inline size_t encodeFromRadioMyInfo(uint32_t seqId,
                                    uint32_t myNodeNum,
                                    uint32_t rebootCount,
                                    uint8_t* out,
                                    size_t cap,
                                    uint32_t nodedbCount = 1,
                                    const uint8_t* deviceId16 = nullptr,
                                    const char* pioEnv = "t-deck") {
  uint8_t inner[64]{};
  size_t ipos = 0;
  core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 1, myNodeNum);
  core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 8, rebootCount);
  core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 11, 30200U);
  if (deviceId16 != nullptr) {
    core::meshtastic::detail::pbWriteBytesField(inner, sizeof(inner), ipos, 12, deviceId16, 16);
  }
  if (pioEnv != nullptr && pioEnv[0] != '\0') {
    core::meshtastic::detail::pbWriteStringField(inner, sizeof(inner), ipos, 13, pioEnv);
  }
  core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 15,
                                               nodedbCount > 0 ? nodedbCount : 1U);

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 3, inner, ipos)) return 0;
  return pos;
}

inline size_t encodeFromRadioMetadata(uint32_t seqId,
                                      const char* fwVersion,
                                      bool hasWifi,
                                      bool hasBle,
                                      uint8_t* out,
                                      size_t cap) {
  uint8_t inner[80]{};
  size_t ipos = 0;
  core::meshtastic::detail::pbWriteStringField(inner, sizeof(inner), ipos, 1,
                                               fwVersion ? fwVersion : "2.7.26.offgrid");
  core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 2, 24U);
  core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 3, 1U);
  if (hasWifi) {
    core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 4, 1U);
  }
  if (hasBle) {
    core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 5, 1U);
  }
  // role = CLIENT (0) on field 7, position_flags (ALT|SATS|SEQ = 811) on field 8,
  // hw_model = 50 (T_DECK) on field 9, hasPKC = 1 on field 11
  core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 8, 811U);
  core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 9,
                                               core::meshtastic::kHwModelTDeck);
  core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 11, 1U);

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 13, inner, ipos)) return 0;
  return pos;
}

inline size_t encodeFromRadioNodeInfo(uint32_t seqId,
                                      uint32_t nodeNum,
                                      const char* longName,
                                      const char* shortName,
                                      const uint8_t* pubKey32,
                                      bool hasPos,
                                      int32_t latE7,
                                      int32_t lonE7,
                                      int32_t altMeters,
                                      float snrDb,
                                      uint32_t lastHeardSec,
                                      uint8_t hopsAway,
                                      uint8_t* out,
                                      size_t cap) {
  uint8_t userBuf[112]{};
  size_t uPos = 0;
  char idStr[12];
  snprintf(idStr, sizeof(idStr), "!%08lx", static_cast<unsigned long>(nodeNum));
  core::meshtastic::detail::pbWriteStringField(userBuf, sizeof(userBuf), uPos, 1, idStr);
  core::meshtastic::detail::pbWriteStringField(userBuf, sizeof(userBuf), uPos, 2,
                                               (longName && longName[0]) ? longName : idStr);
  core::meshtastic::detail::pbWriteStringField(userBuf, sizeof(userBuf), uPos, 3,
                                               (shortName && shortName[0]) ? shortName : "NODE");
  core::meshtastic::detail::pbWriteVarintField(userBuf, sizeof(userBuf), uPos, 5,
                                               core::meshtastic::kHwModelTDeck);
  if (pubKey32 != nullptr) {
    core::meshtastic::detail::pbWriteBytesField(userBuf, sizeof(userBuf), uPos, 8, pubKey32, 32);
  }

  uint8_t inner[196]{};
  size_t ipos = 0;
  core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 1, nodeNum);
  core::meshtastic::detail::pbWriteBytesField(inner, sizeof(inner), ipos, 2, userBuf, uPos);
  if (hasPos) {
    uint8_t posBuf[40]{};
    size_t pPos = 0;
    detail::pbWriteSFixed32Field(posBuf, sizeof(posBuf), pPos, 1, latE7);
    detail::pbWriteSFixed32Field(posBuf, sizeof(posBuf), pPos, 2, lonE7);
    core::meshtastic::detail::pbWriteVarintField(posBuf, sizeof(posBuf), pPos, 3,
                                                 static_cast<uint64_t>(altMeters));
    core::meshtastic::detail::pbWriteFixed32Field(posBuf, sizeof(posBuf), pPos, 4, lastHeardSec);
    core::meshtastic::detail::pbWriteBytesField(inner, sizeof(inner), ipos, 3, posBuf, pPos);
  }
  detail::pbWriteFloatField(inner, sizeof(inner), ipos, 4, snrDb);
  core::meshtastic::detail::pbWriteFixed32Field(inner, sizeof(inner), ipos, 5, lastHeardSec);
  if (hopsAway > 0) {
    core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 9, hopsAway);
  }

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 4, inner, ipos)) return 0;
  return pos;
}

inline uint8_t regionIdToMeshtasticEnum(core::RegionId r) {
  switch (r) {
    case core::RegionId::US:
      return 1;
    case core::RegionId::EU_433:
      return 2;
    case core::RegionId::EU_868:
      return 3;
    case core::RegionId::CN:
      return 4;
    case core::RegionId::JP:
      return 5;
    case core::RegionId::ANZ:
      return 6;
    case core::RegionId::KR:
      return 7;
    case core::RegionId::TW:
      return 8;
    case core::RegionId::RU:
      return 9;
    case core::RegionId::IN:
      return 10;
    case core::RegionId::NZ_865:
      return 11;
    case core::RegionId::TH:
      return 12;
    case core::RegionId::UA_433:
      return 14;
    case core::RegionId::UA_868:
      return 15;
    default:
      return 1;
  }
}

inline bool inferMeshtasticModemPreset(uint8_t sf, uint32_t bwKhz, uint8_t& outPreset) {
  if (sf == 11 && bwKhz == 500U) {
    outPreset = 9;  // LONG_TURBO
    return true;
  }
  if (sf == 11 && bwKhz == 250U) {
    outPreset = 0;  // LONG_FAST
    return true;
  }
  if (sf == 11 && bwKhz == 125U) {
    outPreset = 7;  // LONG_MODERATE
    return true;
  }
  if (sf == 12 && bwKhz == 125U) {
    outPreset = 1;  // LONG_SLOW
    return true;
  }
  if (sf == 9 && bwKhz == 250U) {
    outPreset = 4;  // MEDIUM_FAST
    return true;
  }
  if (sf == 10 && bwKhz == 250U) {
    outPreset = 3;  // MEDIUM_SLOW
    return true;
  }
  if (sf == 7 && bwKhz == 250U) {
    outPreset = 6;  // SHORT_FAST
    return true;
  }
  if (sf == 8 && bwKhz == 250U) {
    outPreset = 5;  // SHORT_SLOW
    return true;
  }
  if (sf == 7 && bwKhz == 500U) {
    outPreset = 8;  // SHORT_TURBO
    return true;
  }
  return false;
}

inline size_t encodeFromRadioConfigEmpty(uint32_t seqId,
                                         uint32_t configFieldNum,
                                         uint8_t* out,
                                         size_t cap) {
  uint8_t cfgBuf[8]{};
  size_t cpos = 0;
  core::meshtastic::detail::pbWriteBytesField(cfgBuf, sizeof(cfgBuf), cpos, configFieldNum, nullptr,
                                              0);
  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 5, cfgBuf, cpos)) return 0;
  return pos;
}

inline size_t encodeFromRadioSecurityConfig(uint32_t seqId,
                                            const uint8_t* pubKey32,
                                            uint8_t* out,
                                            size_t cap) {
  uint8_t secBuf[48]{};
  size_t spos = 0;
  if (pubKey32 != nullptr) {
    core::meshtastic::detail::pbWriteBytesField(secBuf, sizeof(secBuf), spos, 1, pubKey32, 32);
  }
  uint8_t cfgBuf[56]{};
  size_t cpos = 0;
  core::meshtastic::detail::pbWriteBytesField(cfgBuf, sizeof(cfgBuf), cpos, 8, secBuf, spos);

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 5, cfgBuf, cpos)) return 0;
  return pos;
}

inline size_t encodeFromRadioLoRaConfig(uint32_t seqId,
                                        core::RegionId region,
                                        uint8_t sf,
                                        uint32_t bwKhz,
                                        uint8_t crDenom,
                                        float freqMhz,
                                        int8_t txPowerDbm,
                                        bool txEnabled,
                                        uint8_t* out,
                                        size_t cap) {
  uint8_t loraBuf[64]{};
  size_t lpos = 0;
  uint8_t modemPreset = 0;
  if (inferMeshtasticModemPreset(sf, bwKhz, modemPreset)) {
    core::meshtastic::detail::pbWriteVarintField(loraBuf, sizeof(loraBuf), lpos, 1, 1U);
    if (modemPreset > 0) {
      core::meshtastic::detail::pbWriteVarintField(loraBuf, sizeof(loraBuf), lpos, 2, modemPreset);
    }
  } else {
    core::meshtastic::detail::pbWriteVarintField(loraBuf, sizeof(loraBuf), lpos, 1, 0U);
    core::meshtastic::detail::pbWriteVarintField(loraBuf, sizeof(loraBuf), lpos, 3, bwKhz);
    core::meshtastic::detail::pbWriteVarintField(loraBuf, sizeof(loraBuf), lpos, 4, sf);
  }
  core::meshtastic::detail::pbWriteVarintField(loraBuf, sizeof(loraBuf), lpos, 5, crDenom);
  core::meshtastic::detail::pbWriteVarintField(loraBuf, sizeof(loraBuf), lpos, 7,
                                               regionIdToMeshtasticEnum(region));
  core::meshtastic::detail::pbWriteVarintField(loraBuf, sizeof(loraBuf), lpos, 8, 3U);
  if (txEnabled) {
    core::meshtastic::detail::pbWriteVarintField(loraBuf, sizeof(loraBuf), lpos, 9, 1U);
  }
  core::meshtastic::detail::pbWriteVarintField(loraBuf, sizeof(loraBuf), lpos, 10,
                                               static_cast<uint64_t>(txPowerDbm));
  // override_frequency is field 14 in Config.LoRaConfig
  detail::pbWriteFloatField(loraBuf, sizeof(loraBuf), lpos, 14, freqMhz);

  uint8_t cfgBuf[72]{};
  size_t cpos = 0;
  core::meshtastic::detail::pbWriteBytesField(cfgBuf, sizeof(cfgBuf), cpos, 6, loraBuf, lpos);

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 5, cfgBuf, cpos)) return 0;
  return pos;
}

inline size_t encodeFromRadioChannel(uint32_t seqId,
                                     uint8_t index,
                                     uint8_t role,  // 0=DISABLED, 1=PRIMARY, 2=SECONDARY
                                     const char* name,
                                     const uint8_t* psk,
                                     size_t pskLen,
                                     uint8_t* out,
                                     size_t cap) {
  uint8_t setBuf[64]{};
  size_t spos = 0;
  if (psk != nullptr && pskLen > 0) {
    core::meshtastic::detail::pbWriteBytesField(setBuf, sizeof(setBuf), spos, 2, psk, pskLen);
  }
  core::meshtastic::detail::pbWriteStringField(setBuf, sizeof(setBuf), spos, 3, name);

  uint8_t chBuf[80]{};
  size_t cpos = 0;
  if (index > 0) {
    core::meshtastic::detail::pbWriteVarintField(chBuf, sizeof(chBuf), cpos, 1, index);
  }
  core::meshtastic::detail::pbWriteBytesField(chBuf, sizeof(chBuf), cpos, 2, setBuf, spos);
  if (role > 0) {
    core::meshtastic::detail::pbWriteVarintField(chBuf, sizeof(chBuf), cpos, 3, role);
  }

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 10, chBuf, cpos)) return 0;
  return pos;
}

inline size_t encodeFromRadioQueueStatus(uint32_t seqId,
                                         int32_t res,
                                         uint32_t freeEntries,
                                         uint32_t maxEntries,
                                         uint32_t meshPacketId,
                                         uint8_t* out,
                                         size_t cap) {
  uint8_t qBuf[32]{};
  size_t qpos = 0;
  if (res != 0) {
    core::meshtastic::detail::pbWriteVarintField(qBuf, sizeof(qBuf), qpos, 1,
                                                 static_cast<uint64_t>(static_cast<int64_t>(res)));
  }
  core::meshtastic::detail::pbWriteVarintField(qBuf, sizeof(qBuf), qpos, 2, freeEntries);
  core::meshtastic::detail::pbWriteVarintField(qBuf, sizeof(qBuf), qpos, 3, maxEntries);
  if (meshPacketId != 0) {
    core::meshtastic::detail::pbWriteVarintField(qBuf, sizeof(qBuf), qpos, 4, meshPacketId);
  }

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 11, qBuf, qpos)) return 0;
  return pos;
}

inline size_t encodeFromRadioConfigComplete(uint32_t seqId,
                                            uint32_t configId,
                                            uint8_t* out,
                                            size_t cap) {
  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 7, configId)) return 0;
  return pos;
}

inline size_t encodeFromRadioTextPacket(uint32_t seqId,
                                        uint32_t fromNode,
                                        uint32_t toNode,
                                        uint8_t chIdx,
                                        uint32_t pktId,
                                        uint32_t rxTimeSec,
                                        float rxSnrDb,
                                        int32_t rxRssiDbm,
                                        const char* text,
                                        uint8_t* out,
                                        size_t cap) {
  uint8_t dataBuf[200]{};
  size_t dpos = 0;
  core::meshtastic::detail::pbWriteVarintField(
      dataBuf, sizeof(dataBuf), dpos, 1,
      static_cast<uint64_t>(core::meshtastic::PortNum::TextMessage));
  core::meshtastic::detail::pbWriteStringField(dataBuf, sizeof(dataBuf), dpos, 2, text);

  uint8_t pktBuf[248]{};
  size_t ppos = 0;
  core::meshtastic::detail::pbWriteFixed32Field(pktBuf, sizeof(pktBuf), ppos, 1, fromNode);
  core::meshtastic::detail::pbWriteFixed32Field(pktBuf, sizeof(pktBuf), ppos, 2, toNode);
  if (chIdx > 0) {
    core::meshtastic::detail::pbWriteVarintField(pktBuf, sizeof(pktBuf), ppos, 3, chIdx);
  }
  core::meshtastic::detail::pbWriteBytesField(pktBuf, sizeof(pktBuf), ppos, 4, dataBuf, dpos);
  core::meshtastic::detail::pbWriteFixed32Field(pktBuf, sizeof(pktBuf), ppos, 6, pktId);
  detail::pbWriteFloatField(pktBuf, sizeof(pktBuf), ppos, 10, rxSnrDb);
  core::meshtastic::detail::pbWriteFixed32Field(pktBuf, sizeof(pktBuf), ppos, 11, rxTimeSec);
  core::meshtastic::detail::pbWriteVarintField(pktBuf, sizeof(pktBuf), ppos, 12,
                                               static_cast<uint64_t>(static_cast<int64_t>(rxRssiDbm)));

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 2, pktBuf, ppos)) return 0;
  return pos;
}

// Meshtastic TCP stream framer: [0x94, 0xC3, lenHi, lenLo, protobuf...]
class MeshtasticTcpFramer {
 public:
  static constexpr size_t kMaxFrameLen = 512;

  void reset() {
    state_ = State::Magic0;
    expected_ = 0;
    pos_ = 0;
  }

  bool feedByte(uint8_t b) {
    switch (state_) {
      case State::Magic0:
        if (b == kStreamMagic0) state_ = State::Magic1;
        return false;
      case State::Magic1:
        if (b == kStreamMagic1) {
          state_ = State::LenHi;
        } else if (b != kStreamMagic0) {
          state_ = State::Magic0;
        }
        return false;
      case State::LenHi:
        expected_ = static_cast<uint16_t>(static_cast<uint16_t>(b) << 8);
        state_ = State::LenLo;
        return false;
      case State::LenLo:
        expected_ = static_cast<uint16_t>(expected_ | b);
        if (expected_ == 0 || expected_ > kMaxFrameLen) {
          state_ = State::Magic0;
          return false;
        }
        pos_ = 0;
        state_ = State::Payload;
        return false;
      case State::Payload:
        buf_[pos_++] = b;
        if (pos_ >= expected_) {
          lastLen_ = expected_;
          state_ = State::Magic0;
          return true;
        }
        return false;
    }
    return false;
  }

  const uint8_t* frame() const { return buf_; }
  size_t frameLen() const { return lastLen_; }

  static size_t wrapOutbound(const uint8_t* payload, size_t len, uint8_t* out, size_t cap) {
    if (payload == nullptr || out == nullptr || len == 0 || len + 4 > cap) return 0;
    out[0] = kStreamMagic0;
    out[1] = kStreamMagic1;
    out[2] = static_cast<uint8_t>((len >> 8) & 0xFFU);
    out[3] = static_cast<uint8_t>(len & 0xFFU);
    std::memcpy(out + 4, payload, len);
    return len + 4;
  }

 private:
  enum class State : uint8_t { Magic0, Magic1, LenHi, LenLo, Payload };
  State state_ = State::Magic0;
  uint16_t expected_ = 0;
  uint16_t pos_ = 0;
  size_t lastLen_ = 0;
  uint8_t buf_[kMaxFrameLen]{};
};

}  // namespace meshtastic

}  // namespace lily::core::companion
