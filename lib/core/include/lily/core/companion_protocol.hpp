#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "lily/core/mesh_types.hpp"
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

inline float readFloatLe(const uint8_t* p) {
  const uint32_t bits = readLe32(p);
  float f = 0.0f;
  std::memcpy(&f, &bits, sizeof(f));
  return f;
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

// Commands (App -> Radio) — MeshCore Companion Protocol v14 (v1.19.0)
inline constexpr uint8_t kCmdAppStart = 0x01;
inline constexpr uint8_t kCmdSendTxtMsg = 0x02;
inline constexpr uint8_t kCmdSendChannelTxtMsg = 0x03;
inline constexpr uint8_t kCmdGetContacts = 0x04;
inline constexpr uint8_t kCmdGetDeviceTime = 0x05;
inline constexpr uint8_t kCmdSetDeviceTime = 0x06;
inline constexpr uint8_t kCmdSendSelfAdvert = 0x07;
inline constexpr uint8_t kCmdSetAdvertName = 0x08;
inline constexpr uint8_t kCmdAddUpdateContact = 0x09;
inline constexpr uint8_t kCmdSyncNextMessage = 0x0A;
inline constexpr uint8_t kCmdSetRadioParams = 0x0B;
inline constexpr uint8_t kCmdSetRadioTxPower = 0x0C;
inline constexpr uint8_t kCmdResetPath = 0x0D;
inline constexpr uint8_t kCmdSetAdvertLatLon = 0x0E;
inline constexpr uint8_t kCmdRemoveContact = 0x0F;
inline constexpr uint8_t kCmdShareContact = 0x10;
inline constexpr uint8_t kCmdExportContact = 0x11;
inline constexpr uint8_t kCmdImportContact = 0x12;
inline constexpr uint8_t kCmdReboot = 0x13;
inline constexpr uint8_t kCmdGetBattAndStorage = 0x14;
inline constexpr uint8_t kCmdSetTuningParams = 0x15;
inline constexpr uint8_t kCmdDeviceQuery = 0x16;
inline constexpr uint8_t kCmdExportPrivateKey = 0x17;
inline constexpr uint8_t kCmdImportPrivateKey = 0x18;
inline constexpr uint8_t kCmdSendRawData = 0x19;
inline constexpr uint8_t kCmdSendLogin = 0x1A;
inline constexpr uint8_t kCmdSendStatusReq = 0x1B;
inline constexpr uint8_t kCmdHasConnection = 0x1C;
inline constexpr uint8_t kCmdLogout = 0x1D;
inline constexpr uint8_t kCmdGetContactByKey = 0x1E;
inline constexpr uint8_t kCmdGetChannel = 0x1F;
inline constexpr uint8_t kCmdSetChannel = 0x20;
inline constexpr uint8_t kCmdSignStart = 0x21;
inline constexpr uint8_t kCmdSignData = 0x22;
inline constexpr uint8_t kCmdSignFinish = 0x23;
inline constexpr uint8_t kCmdSendTracePath = 0x24;
inline constexpr uint8_t kCmdSetDevicePin = 0x25;
inline constexpr uint8_t kCmdSetOtherParams = 0x26;
inline constexpr uint8_t kCmdSendTelemetryReq = 0x27;
inline constexpr uint8_t kCmdGetCustomVars = 0x28;
inline constexpr uint8_t kCmdSetCustomVar = 0x29;
inline constexpr uint8_t kCmdGetAdvertPath = 0x2A;
inline constexpr uint8_t kCmdGetTuningParams = 0x2B;
inline constexpr uint8_t kCmdSendBinaryReq = 0x32;
inline constexpr uint8_t kCmdFactoryReset = 0x33;
inline constexpr uint8_t kCmdSendPathDiscoveryReq = 0x34;
inline constexpr uint8_t kCmdSetFloodScopeKey = 0x36;
inline constexpr uint8_t kCmdSendControlData = 0x37;
inline constexpr uint8_t kCmdGetStats = 0x38;
inline constexpr uint8_t kCmdSendAnonReq = 0x39;
inline constexpr uint8_t kCmdSetAutoaddConfig = 0x3A;
inline constexpr uint8_t kCmdGetAutoaddConfig = 0x3B;
inline constexpr uint8_t kCmdGetAllowedRepeatFreq = 0x3C;
inline constexpr uint8_t kCmdSetPathHashMode = 0x3D;
inline constexpr uint8_t kCmdSendChannelData = 0x3E;
inline constexpr uint8_t kCmdSetDefaultFloodScope = 0x3F;
inline constexpr uint8_t kCmdGetDefaultFloodScope = 0x40;
inline constexpr uint8_t kCmdSendRawPacket = 0x41;
inline constexpr uint8_t kCmdRunCliCommand = 0x42;

// Stats sub-types for CMD_GET_STATS (0x38) / RESP_STATS (0x18)
inline constexpr uint8_t kStatsTypeCore = 0x00;
inline constexpr uint8_t kStatsTypeRadio = 0x01;
inline constexpr uint8_t kStatsTypePackets = 0x02;

// Error codes (RESP_CODE_ERR payload byte 1)
inline constexpr uint8_t kErrUnsupportedCmd = 0x01;
inline constexpr uint8_t kErrNotFound = 0x02;
inline constexpr uint8_t kErrTableFull = 0x03;
inline constexpr uint8_t kErrBadState = 0x04;
inline constexpr uint8_t kErrFileIoError = 0x05;
inline constexpr uint8_t kErrIllegalArg = 0x06;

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
inline constexpr uint8_t kRespExportContact = 0x0B;
inline constexpr uint8_t kRespBattAndStorage = 0x0C;
inline constexpr uint8_t kRespDeviceInfo = 0x0D;
inline constexpr uint8_t kRespPrivateKey = 0x0E;
inline constexpr uint8_t kRespDisabled = 0x0F;
inline constexpr uint8_t kRespContactMsgRecvV3 = 0x10;
inline constexpr uint8_t kRespChannelMsgRecvV3 = 0x11;
inline constexpr uint8_t kRespChannelInfo = 0x12;
inline constexpr uint8_t kRespSignStart = 0x13;
inline constexpr uint8_t kRespSignature = 0x14;
inline constexpr uint8_t kRespCustomVars = 0x15;
inline constexpr uint8_t kRespAdvertPath = 0x16;
inline constexpr uint8_t kRespTuningParams = 0x17;
inline constexpr uint8_t kRespStats = 0x18;
inline constexpr uint8_t kRespAutoaddConfig = 0x19;
inline constexpr uint8_t kRespAllowedRepeatFreq = 0x1A;
inline constexpr uint8_t kRespChannelDataRecv = 0x1B;
inline constexpr uint8_t kRespDefaultFloodScope = 0x1C;
inline constexpr uint8_t kRespCliReply = 0x1D;

// Asynchronous Push Notifications (Radio -> App)
inline constexpr uint8_t kPushAdvert = 0x80;
inline constexpr uint8_t kPushMsgWaiting = 0x83;
inline constexpr uint8_t kPushLogRxData = 0x88;
inline constexpr uint8_t kPushNewAdvert = 0x8A;
inline constexpr uint8_t kPushTelemetryResponse = 0x8B;
inline constexpr uint8_t kPushControlData = 0x8E;

inline size_t encodeDisabled(uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 1) return 0;
  out[0] = kRespDisabled;
  return 1;
}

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
                             size_t cap,
                             uint8_t multiAcks = 0U,
                             uint8_t advLocPolicy = 1U,
                             uint8_t telemetryModes = 0U,
                             uint8_t manualAddContacts = 0U) {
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
  out[44] = multiAcks;
  out[45] = advLocPolicy;
  out[46] = telemetryModes;
  out[47] = manualAddContacts;
  // MeshCore companion_radio MyMesh.cpp writes uint32_t freq = radio_freq_mhz * 1000 (= kHz)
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
                                 size_t cap,
                                 uint32_t recvErrors = 0U) {
  if (out == nullptr || cap < 30U) return 0;
  out[0] = kRespStats;
  out[1] = kStatsTypePackets;
  detail::writeLe32(out + 2, recvCount);
  detail::writeLe32(out + 6, sentCount);
  detail::writeLe32(out + 10, floodTx);
  detail::writeLe32(out + 14, directTx);
  detail::writeLe32(out + 18, floodRx);
  detail::writeLe32(out + 22, directRx);
  detail::writeLe32(out + 26, recvErrors);
  return 30U;
}

inline size_t encodeTuningParams(uint32_t rxDelayMs,
                                 uint32_t airtimeFactorMs,
                                 uint8_t* out,
                                 size_t cap) {
  if (out == nullptr || cap < 9U) return 0;
  out[0] = kRespTuningParams;
  detail::writeLe32(out + 1, rxDelayMs);
  detail::writeLe32(out + 5, airtimeFactorMs);
  return 9U;
}

inline size_t encodeAutoaddConfig(uint8_t configFlags,
                                  uint8_t maxHops,
                                  uint8_t* out,
                                  size_t cap) {
  if (out == nullptr || cap < 3U) return 0;
  out[0] = kRespAutoaddConfig;
  out[1] = configFlags;
  out[2] = maxHops;
  return 3U;
}

inline size_t encodeAllowedRepeatFreq(uint8_t* out, size_t cap) {
  // Matches official MeshCore MyMesh.cpp repeat_freq_ranges
  static constexpr uint32_t kRanges[3][2] = {
      {433000U, 433000U},
      {869495U, 869495U},
      {918000U, 918000U},
  };
  if (out == nullptr || cap < 25U) return 0;
  out[0] = kRespAllowedRepeatFreq;
  size_t pos = 1;
  for (size_t i = 0; i < 3U; ++i) {
    detail::writeLe32(out + pos, kRanges[i][0]);
    pos += 4;
    detail::writeLe32(out + pos, kRanges[i][1]);
    pos += 4;
  }
  return pos;
}

inline size_t encodeDefaultFloodScope(const char* scopeName,
                                      const uint8_t scopeKey16[16],
                                      uint8_t* out,
                                      size_t cap) {
  if (out == nullptr || cap < 1U) return 0;
  out[0] = kRespDefaultFloodScope;
  if (scopeName == nullptr || scopeName[0] == '\0') {
    return 1U;
  }
  if (cap < 48U) return 0;
  std::memset(out + 1, 0, 47);
  snprintf(reinterpret_cast<char*>(out + 1), 31, "%s", scopeName);
  if (scopeKey16 != nullptr) {
    std::memcpy(out + 32, scopeKey16, 16);
  }
  return 48U;
}

inline size_t encodeSelfTelemetryPush(const uint8_t pubKey6[6],
                                      uint16_t batteryMv,
                                      uint8_t* out,
                                      size_t cap) {
  // PUSH_CODE_TELEMETRY_RESPONSE (0x8B) + reserved (0) + pub6 + CayenneLPP Voltage (ch=1, type=0x74, 0.01V BE)
  if (out == nullptr || cap < 12U) return 0;
  out[0] = kPushTelemetryResponse;
  out[1] = 0x00;
  if (pubKey6 != nullptr) {
    std::memcpy(out + 2, pubKey6, 6);
  } else {
    std::memset(out + 2, 0, 6);
  }
  const uint16_t cV = static_cast<uint16_t>(batteryMv / 10U);
  out[8] = 0x01;  // TELEM_CHANNEL_SELF
  out[9] = 0x74;  // LPP_VOLTAGE (0.01V unsigned BE)
  out[10] = static_cast<uint8_t>((cV >> 8) & 0xFFU);
  out[11] = static_cast<uint8_t>(cV & 0xFFU);
  return 12U;
}

inline size_t encodeCliReply(const char* text, uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 1U) return 0;
  out[0] = kRespCliReply;
  if (text == nullptr || text[0] == '\0') return 1U;
  const size_t tlen = std::strlen(text);
  const size_t copy = (tlen < cap - 1U) ? tlen : (cap - 1U);
  std::memcpy(out + 1, text, copy);
  return 1U + copy;
}

inline size_t encodePushAdvert(const uint8_t pubKey32[32], uint8_t* out, size_t cap) {
  if (out == nullptr || pubKey32 == nullptr || cap < 33U) return 0;
  out[0] = kPushAdvert;
  std::memcpy(out + 1, pubKey32, 32);
  return 33U;
}

inline size_t encodePushLogRxData(float snrDb,
                                  float rssiDbm,
                                  const uint8_t* raw,
                                  size_t rawLen,
                                  uint8_t* out,
                                  size_t cap) {
  if (out == nullptr || raw == nullptr || rawLen == 0 || cap < 3U + rawLen) return 0;
  int32_t snrQ = static_cast<int32_t>(snrDb * 4.0f);
  if (snrQ < -128) snrQ = -128;
  if (snrQ > 127) snrQ = 127;
  int32_t rssiI = static_cast<int32_t>(rssiDbm);
  if (rssiI < -128) rssiI = -128;
  if (rssiI > 127) rssiI = 127;
  out[0] = kPushLogRxData;
  out[1] = static_cast<uint8_t>(static_cast<int8_t>(snrQ));
  out[2] = static_cast<uint8_t>(static_cast<int8_t>(rssiI));
  std::memcpy(out + 3, raw, rawLen);
  return 3U + rawLen;
}

inline size_t encodePushControlData(float snrDb,
                                    float rssiDbm,
                                    uint8_t pathLenByte,
                                    const uint8_t* payload,
                                    size_t payloadLen,
                                    uint8_t* out,
                                    size_t cap) {
  if (out == nullptr || payload == nullptr || payloadLen == 0 || cap < 4U + payloadLen) return 0;
  int32_t snrQ = static_cast<int32_t>(snrDb * 4.0f);
  if (snrQ < -128) snrQ = -128;
  if (snrQ > 127) snrQ = 127;
  int32_t rssiI = static_cast<int32_t>(rssiDbm);
  if (rssiI < -128) rssiI = -128;
  if (rssiI > 127) rssiI = 127;
  out[0] = kPushControlData;
  out[1] = static_cast<uint8_t>(static_cast<int8_t>(snrQ));
  out[2] = static_cast<uint8_t>(static_cast<int8_t>(rssiI));
  out[3] = pathLenByte;
  std::memcpy(out + 4, payload, payloadLen);
  return 4U + payloadLen;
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
  AdminPacket,
  OtherPacket,
  Heartbeat,
  Disconnect,
};

struct ToRadioParsed {
  ToRadioKind kind = ToRadioKind::Unknown;
  uint32_t wantConfigId = 0;
  uint32_t fromNode = 0;
  uint32_t toNode = core::meshtastic::kBroadcastAddr;
  uint8_t channelIdx = 0;
  uint32_t packetId = 0;
  uint32_t replyId = 0;
  bool wantAck = false;
  bool wantResponse = false;
  uint32_t portNum = 0;
  char text[180]{};
  uint8_t rawPayload[256]{};
  size_t rawPayloadLen = 0;
};

enum class AdminKind : uint8_t {
  Unknown = 0,
  GetChannelRequest,
  GetOwnerRequest,
  GetConfigRequest,
  GetModuleConfigRequest,
  GetDeviceMetadataRequest,
  SetOwner,
  SetChannel,
  SetConfig,
  SetModuleConfig,
  SetFavoriteNode,
  RemoveFavoriteNode,
  BeginEditSettings,
  CommitEditSettings,
};

struct AdminChannelSpec {
  uint8_t index = 0;
  uint8_t role = 0;  // 0=DISABLED, 1=PRIMARY, 2=SECONDARY
  char name[24]{};
  uint8_t psk[32]{};
  size_t pskLen = 0;
  bool hasPsk = false;
};

struct AdminLoRaSpec {
  bool present = false;
  bool hasUsePreset = false;
  bool usePreset = false;
  bool hasModemPreset = false;
  uint32_t modemPreset = 0;
  bool hasBandwidth = false;
  uint32_t bandwidth = 0;
  bool hasSpreadFactor = false;
  uint32_t spreadFactor = 0;
  bool hasCodingRate = false;
  uint32_t codingRate = 0;
  bool hasRegion = false;
  uint32_t region = 0;
  bool hasHopLimit = false;
  uint32_t hopLimit = 3;
  bool hasTxEnabled = false;
  bool txEnabled = true;
  bool hasTxPower = false;
  int32_t txPower = 0;
  bool hasChannelNum = false;
  uint32_t channelNum = 0;
  bool hasBoostedGain = false;
  bool boostedGain = true;
  bool hasOverrideFreq = false;
  float overrideFreqMhz = 0.0f;
  bool hasOkToMqtt = false;
  bool okToMqtt = false;
};

struct AdminParsed {
  AdminKind kind = AdminKind::Unknown;
  uint32_t requestArg = 0;  // get_channel_request (1-based), get_config_request, get_module_config_request
  uint32_t setConfigField = 0;
  uint32_t targetNodeNum = 0;  // set_favorite_node (39) / remove_favorite_node (40)
  AdminChannelSpec channel{};
  AdminLoRaSpec lora{};
  char ownerLongName[28]{};
  char ownerShortName[8]{};
  uint8_t sessionPasskey[16]{};
  size_t sessionPasskeyLen = 0;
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
        if (pf == 1U && pwt == 5U && pPos + 4 <= pLen) {
          out.fromNode = detail::readLe32(pBuf + pPos);
          pPos += 4;
        } else if (pf == 2U && pwt == 5U && pPos + 4 <= pLen) {
          out.toNode = detail::readLe32(pBuf + pPos);
          pPos += 4;
        } else if (pf == 3U && pwt == 0U) {
          uint64_t ch = 0;
          if (!core::meshtastic::detail::pbReadVarint(pBuf, pLen, pPos, ch)) break;
          out.channelIdx = static_cast<uint8_t>(ch);
        } else if (pf == 6U && pwt == 5U && pPos + 4 <= pLen) {
          out.packetId = detail::readLe32(pBuf + pPos);
          pPos += 4;
        } else if (pf == 10U && pwt == 0U) {
          // want_ack on MeshPacket is field 10 (some clients also use field 8 in older drafts)
          uint64_t wa = 0;
          if (!core::meshtastic::detail::pbReadVarint(pBuf, pLen, pPos, wa)) break;
          if (wa != 0) out.wantAck = true;
        } else if (pf == 8U && pwt == 0U) {
          uint64_t wa = 0;
          if (!core::meshtastic::detail::pbReadVarint(pBuf, pLen, pPos, wa)) break;
          if (wa != 0) out.wantAck = true;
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
              const size_t rawCopy = payLen <= sizeof(out.rawPayload)
                                         ? static_cast<size_t>(payLen)
                                         : sizeof(out.rawPayload);
              if (rawCopy > 0) {
                std::memcpy(out.rawPayload, dBuf + dPos, rawCopy);
              }
              out.rawPayloadLen = rawCopy;
              const size_t txtCopy =
                  payLen < (sizeof(out.text) - 1) ? static_cast<size_t>(payLen)
                                                  : (sizeof(out.text) - 1);
              if (txtCopy > 0) {
                std::memcpy(out.text, dBuf + dPos, txtCopy);
              }
              out.text[txtCopy] = '\0';
              dPos += static_cast<size_t>(payLen);
            } else if (df == 3U && dwt == 0U) {
              uint64_t wr = 0;
              if (!core::meshtastic::detail::pbReadVarint(dBuf, dataLen, dPos, wr)) break;
              out.wantResponse = (wr != 0);
            } else if (df == 7U && dwt == 5U && dPos + 4 <= dataLen) {
              out.replyId = detail::readLe32(dBuf + dPos);
              dPos += 4;
            } else {
              if (!core::meshtastic::detail::pbSkipField(dBuf, dataLen, dPos, dwt)) break;
            }
          }
          if (out.portNum == static_cast<uint32_t>(core::meshtastic::PortNum::TextMessage) &&
              out.text[0] != '\0') {
            out.kind = ToRadioKind::TextPacket;
          } else if (out.portNum == static_cast<uint32_t>(core::meshtastic::PortNum::Admin)) {
            out.kind = ToRadioKind::AdminPacket;
          } else if (out.portNum != 0U) {
            out.kind = ToRadioKind::OtherPacket;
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

inline bool parseAdminMessage(const uint8_t* buf, size_t len, AdminParsed& out) {
  out = AdminParsed{};
  if (buf == nullptr || len == 0) return false;
  size_t pos = 0;
  while (pos < len) {
    uint64_t tag = 0;
    if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wt = static_cast<uint8_t>(tag & 0x07U);

    if (field == 1U && wt == 0U) {
      uint64_t v = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, v)) return false;
      out.kind = AdminKind::GetChannelRequest;
      out.requestArg = static_cast<uint32_t>(v);
    } else if (field == 3U && wt == 0U) {
      uint64_t v = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, v)) return false;
      out.kind = AdminKind::GetOwnerRequest;
      out.requestArg = static_cast<uint32_t>(v);
    } else if (field == 5U && wt == 0U) {
      uint64_t v = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, v)) return false;
      out.kind = AdminKind::GetConfigRequest;
      out.requestArg = static_cast<uint32_t>(v);
    } else if (field == 7U && wt == 0U) {
      uint64_t v = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, v)) return false;
      out.kind = AdminKind::GetModuleConfigRequest;
      out.requestArg = static_cast<uint32_t>(v);
    } else if (field == 12U && wt == 0U) {
      uint64_t v = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, v)) return false;
      out.kind = AdminKind::GetDeviceMetadataRequest;
      out.requestArg = static_cast<uint32_t>(v);
    } else if (field == 32U && wt == 2U) {
      // set_owner (User)
      uint64_t subLen = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, subLen)) return false;
      if (pos + subLen > len) return false;
      const uint8_t* sb = buf + pos;
      const size_t sl = static_cast<size_t>(subLen);
      pos += sl;
      out.kind = AdminKind::SetOwner;
      size_t sp = 0;
      while (sp < sl) {
        uint64_t st = 0;
        if (!core::meshtastic::detail::pbReadVarint(sb, sl, sp, st)) break;
        const uint32_t sf = static_cast<uint32_t>(st >> 3);
        const uint8_t swt = static_cast<uint8_t>(st & 0x07U);
        if ((sf == 2U || sf == 3U) && swt == 2U) {
          uint64_t n = 0;
          if (!core::meshtastic::detail::pbReadVarint(sb, sl, sp, n)) break;
          if (sp + n > sl) break;
          if (sf == 2U) {
            const size_t cp =
                n < (sizeof(out.ownerLongName) - 1) ? static_cast<size_t>(n)
                                                    : (sizeof(out.ownerLongName) - 1);
            std::memcpy(out.ownerLongName, sb + sp, cp);
            out.ownerLongName[cp] = '\0';
          } else {
            const size_t cp =
                n < (sizeof(out.ownerShortName) - 1) ? static_cast<size_t>(n)
                                                     : (sizeof(out.ownerShortName) - 1);
            std::memcpy(out.ownerShortName, sb + sp, cp);
            out.ownerShortName[cp] = '\0';
          }
          sp += static_cast<size_t>(n);
        } else {
          if (!core::meshtastic::detail::pbSkipField(sb, sl, sp, swt)) break;
        }
      }
    } else if (field == 33U && wt == 2U) {
      // set_channel (Channel)
      uint64_t subLen = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, subLen)) return false;
      if (pos + subLen > len) return false;
      const uint8_t* cb = buf + pos;
      const size_t cl = static_cast<size_t>(subLen);
      pos += cl;
      out.kind = AdminKind::SetChannel;
      out.channel = AdminChannelSpec{};
      size_t cp = 0;
      while (cp < cl) {
        uint64_t ct = 0;
        if (!core::meshtastic::detail::pbReadVarint(cb, cl, cp, ct)) break;
        const uint32_t cf = static_cast<uint32_t>(ct >> 3);
        const uint8_t cwt = static_cast<uint8_t>(ct & 0x07U);
        if (cf == 1U && cwt == 0U) {
          uint64_t idx = 0;
          if (!core::meshtastic::detail::pbReadVarint(cb, cl, cp, idx)) break;
          out.channel.index = static_cast<uint8_t>(idx);
        } else if (cf == 3U && cwt == 0U) {
          uint64_t role = 0;
          if (!core::meshtastic::detail::pbReadVarint(cb, cl, cp, role)) break;
          out.channel.role = static_cast<uint8_t>(role);
        } else if (cf == 2U && cwt == 2U) {
          // ChannelSettings
          uint64_t setLen = 0;
          if (!core::meshtastic::detail::pbReadVarint(cb, cl, cp, setLen)) break;
          if (cp + setLen > cl) break;
          const uint8_t* sb = cb + cp;
          const size_t sl = static_cast<size_t>(setLen);
          cp += sl;
          size_t sp = 0;
          while (sp < sl) {
            uint64_t st = 0;
            if (!core::meshtastic::detail::pbReadVarint(sb, sl, sp, st)) break;
            const uint32_t sf = static_cast<uint32_t>(st >> 3);
            const uint8_t swt = static_cast<uint8_t>(st & 0x07U);
            if (sf == 2U && swt == 2U) {
              uint64_t pkLen = 0;
              if (!core::meshtastic::detail::pbReadVarint(sb, sl, sp, pkLen)) break;
              if (sp + pkLen > sl) break;
              const size_t copy =
                  pkLen <= sizeof(out.channel.psk) ? static_cast<size_t>(pkLen)
                                                   : sizeof(out.channel.psk);
              if (copy > 0) std::memcpy(out.channel.psk, sb + sp, copy);
              out.channel.pskLen = copy;
              out.channel.hasPsk = true;
              sp += static_cast<size_t>(pkLen);
            } else if (sf == 3U && swt == 2U) {
              uint64_t nmLen = 0;
              if (!core::meshtastic::detail::pbReadVarint(sb, sl, sp, nmLen)) break;
              if (sp + nmLen > sl) break;
              const size_t copy =
                  nmLen < (sizeof(out.channel.name) - 1) ? static_cast<size_t>(nmLen)
                                                         : (sizeof(out.channel.name) - 1);
              if (copy > 0) std::memcpy(out.channel.name, sb + sp, copy);
              out.channel.name[copy] = '\0';
              sp += static_cast<size_t>(nmLen);
            } else {
              if (!core::meshtastic::detail::pbSkipField(sb, sl, sp, swt)) break;
            }
          }
        } else {
          if (!core::meshtastic::detail::pbSkipField(cb, cl, cp, cwt)) break;
        }
      }
    } else if (field == 34U && wt == 2U) {
      // set_config (Config)
      uint64_t subLen = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, subLen)) return false;
      if (pos + subLen > len) return false;
      const uint8_t* cb = buf + pos;
      const size_t cl = static_cast<size_t>(subLen);
      pos += cl;
      out.kind = AdminKind::SetConfig;
      size_t cp = 0;
      while (cp < cl) {
        uint64_t ct = 0;
        if (!core::meshtastic::detail::pbReadVarint(cb, cl, cp, ct)) break;
        const uint32_t cf = static_cast<uint32_t>(ct >> 3);
        const uint8_t cwt = static_cast<uint8_t>(ct & 0x07U);
        out.setConfigField = cf;
        if (cf == 6U && cwt == 2U) {
          // Config.LoRaConfig
          uint64_t lLen = 0;
          if (!core::meshtastic::detail::pbReadVarint(cb, cl, cp, lLen)) break;
          if (cp + lLen > cl) break;
          const uint8_t* lb = cb + cp;
          const size_t ll = static_cast<size_t>(lLen);
          cp += ll;
          out.lora = AdminLoRaSpec{};
          out.lora.present = true;
          size_t lp = 0;
          while (lp < ll) {
            uint64_t lt = 0;
            if (!core::meshtastic::detail::pbReadVarint(lb, ll, lp, lt)) break;
            const uint32_t lf = static_cast<uint32_t>(lt >> 3);
            const uint8_t lwt = static_cast<uint8_t>(lt & 0x07U);
            if (lwt == 0U) {
              uint64_t v = 0;
              if (!core::meshtastic::detail::pbReadVarint(lb, ll, lp, v)) break;
              switch (lf) {
                case 1U:
                  out.lora.hasUsePreset = true;
                  out.lora.usePreset = (v != 0);
                  break;
                case 2U:
                  out.lora.hasModemPreset = true;
                  out.lora.modemPreset = static_cast<uint32_t>(v);
                  break;
                case 3U:
                  out.lora.hasBandwidth = true;
                  out.lora.bandwidth = static_cast<uint32_t>(v);
                  break;
                case 4U:
                  out.lora.hasSpreadFactor = true;
                  out.lora.spreadFactor = static_cast<uint32_t>(v);
                  break;
                case 5U:
                  out.lora.hasCodingRate = true;
                  out.lora.codingRate = static_cast<uint32_t>(v);
                  break;
                case 7U:
                  out.lora.hasRegion = true;
                  out.lora.region = static_cast<uint32_t>(v);
                  break;
                case 8U:
                  out.lora.hasHopLimit = true;
                  out.lora.hopLimit = static_cast<uint32_t>(v);
                  break;
                case 9U:
                  out.lora.hasTxEnabled = true;
                  out.lora.txEnabled = (v != 0);
                  break;
                case 10U:
                  out.lora.hasTxPower = true;
                  out.lora.txPower = static_cast<int32_t>(static_cast<uint32_t>(v));
                  break;
                case 11U:
                  out.lora.hasChannelNum = true;
                  out.lora.channelNum = static_cast<uint32_t>(v);
                  break;
                case 13U:
                  out.lora.hasBoostedGain = true;
                  out.lora.boostedGain = (v != 0);
                  break;
                case 105U:
                  out.lora.hasOkToMqtt = true;
                  out.lora.okToMqtt = (v != 0);
                  break;
                default:
                  break;
              }
            } else if (lf == 14U && lwt == 5U && lp + 4 <= ll) {
              out.lora.hasOverrideFreq = true;
              out.lora.overrideFreqMhz = detail::readFloatLe(lb + lp);
              lp += 4;
            } else {
              if (!core::meshtastic::detail::pbSkipField(lb, ll, lp, lwt)) break;
            }
          }
        } else {
          if (!core::meshtastic::detail::pbSkipField(cb, cl, cp, cwt)) break;
        }
      }
    } else if (field == 35U && wt == 2U) {
      // set_module_config
      if (!core::meshtastic::detail::pbSkipField(buf, len, pos, wt)) return false;
      out.kind = AdminKind::SetModuleConfig;
    } else if (field == 39U && wt == 0U) {
      // set_favorite_node (uint32)
      uint64_t v = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, v)) return false;
      out.kind = AdminKind::SetFavoriteNode;
      out.targetNodeNum = static_cast<uint32_t>(v);
    } else if (field == 40U && wt == 0U) {
      // remove_favorite_node (uint32)
      uint64_t v = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, v)) return false;
      out.kind = AdminKind::RemoveFavoriteNode;
      out.targetNodeNum = static_cast<uint32_t>(v);
    } else if (field == 64U && wt == 0U) {
      uint64_t v = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, v)) return false;
      if (v != 0) out.kind = AdminKind::BeginEditSettings;
    } else if (field == 65U && wt == 0U) {
      uint64_t v = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, v)) return false;
      if (v != 0) out.kind = AdminKind::CommitEditSettings;
    } else if (field == 101U && wt == 2U) {
      uint64_t pkLen = 0;
      if (!core::meshtastic::detail::pbReadVarint(buf, len, pos, pkLen)) return false;
      if (pos + pkLen > len) return false;
      const size_t copy =
          pkLen <= sizeof(out.sessionPasskey) ? static_cast<size_t>(pkLen)
                                              : sizeof(out.sessionPasskey);
      if (copy > 0) std::memcpy(out.sessionPasskey, buf + pos, copy);
      out.sessionPasskeyLen = copy;
      pos += static_cast<size_t>(pkLen);
    } else {
      if (!core::meshtastic::detail::pbSkipField(buf, len, pos, wt)) return false;
    }
  }
  return out.kind != AdminKind::Unknown;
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

inline size_t encodeMetadataInner(const char* fwVersion,
                                  bool hasWifi,
                                  bool hasBle,
                                  uint8_t* inner,
                                  size_t cap) {
  size_t ipos = 0;
  core::meshtastic::detail::pbWriteStringField(inner, cap, ipos, 1,
                                               fwVersion ? fwVersion : "2.7.26.offgrid");
  core::meshtastic::detail::pbWriteVarintField(inner, cap, ipos, 2, 24U);
  core::meshtastic::detail::pbWriteVarintField(inner, cap, ipos, 3, 1U);
  if (hasWifi) {
    core::meshtastic::detail::pbWriteVarintField(inner, cap, ipos, 4, 1U);
  }
  if (hasBle) {
    core::meshtastic::detail::pbWriteVarintField(inner, cap, ipos, 5, 1U);
  }
  // role = CLIENT (0) on field 7, position_flags (ALT|SATS|SEQ = 811) on field 8,
  // hw_model = 50 (T_DECK) on field 9, hasPKC = 1 on field 11
  core::meshtastic::detail::pbWriteVarintField(inner, cap, ipos, 8, 811U);
  core::meshtastic::detail::pbWriteVarintField(inner, cap, ipos, 9,
                                               core::meshtastic::kHwModelTDeck);
  core::meshtastic::detail::pbWriteVarintField(inner, cap, ipos, 11, 1U);
  return ipos;
}

inline size_t encodeFromRadioMetadata(uint32_t seqId,
                                      const char* fwVersion,
                                      bool hasWifi,
                                      bool hasBle,
                                      uint8_t* out,
                                      size_t cap) {
  uint8_t inner[80]{};
  const size_t ipos = encodeMetadataInner(fwVersion, hasWifi, hasBle, inner, sizeof(inner));

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 13, inner, ipos)) return 0;
  return pos;
}

inline size_t encodeUserInner(uint32_t nodeNum,
                              const char* longName,
                              const char* shortName,
                              const uint8_t* pubKey32,
                              uint8_t* userBuf,
                              size_t cap) {
  size_t uPos = 0;
  char idStr[12];
  snprintf(idStr, sizeof(idStr), "!%08lx", static_cast<unsigned long>(nodeNum));
  char safeLong[32]{};
  char safeShort[8]{};
  core::sanitizeUtf8Copy((longName && longName[0]) ? longName : idStr, safeLong, sizeof(safeLong));
  core::sanitizeUtf8Copy((shortName && shortName[0]) ? shortName : "NODE", safeShort,
                         sizeof(safeShort));
  core::meshtastic::detail::pbWriteStringField(userBuf, cap, uPos, 1, idStr);
  core::meshtastic::detail::pbWriteStringField(userBuf, cap, uPos, 2,
                                               safeLong[0] ? safeLong : idStr);
  core::meshtastic::detail::pbWriteStringField(userBuf, cap, uPos, 3,
                                               safeShort[0] ? safeShort : "NODE");
  core::meshtastic::detail::pbWriteVarintField(userBuf, cap, uPos, 5,
                                               core::meshtastic::kHwModelTDeck);
  if (pubKey32 != nullptr) {
    core::meshtastic::detail::pbWriteBytesField(userBuf, cap, uPos, 8, pubKey32, 32);
  }
  return uPos;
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
                                      size_t cap,
                                      bool isFavorite = false) {
  uint8_t userBuf[112]{};
  const size_t uPos =
      encodeUserInner(nodeNum, longName, shortName, pubKey32, userBuf, sizeof(userBuf));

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
  // optional uint32 hops_away = 9 (emit 0 explicitly so direct nodes show "0 hops")
  core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 9, hopsAway);
  if (isFavorite) {
    // bool is_favorite = 10
    core::meshtastic::detail::pbWriteVarintField(inner, sizeof(inner), ipos, 10, 1U);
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
    case core::RegionId::MY_433:
      return 16;
    case core::RegionId::MY_919:
      return 17;
    case core::RegionId::SG_923:
      return 18;
    case core::RegionId::PH_433:
      return 19;
    case core::RegionId::PH_868:
      return 20;
    case core::RegionId::PH_915:
      return 21;
    default:
      return 1;
  }
}

inline core::RegionId meshtasticEnumToRegionId(uint32_t code) {
  switch (code) {
    case 1:
      return core::RegionId::US;
    case 2:
      return core::RegionId::EU_433;
    case 3:
      return core::RegionId::EU_868;
    case 4:
      return core::RegionId::CN;
    case 5:
      return core::RegionId::JP;
    case 6:
      return core::RegionId::ANZ;
    case 7:
      return core::RegionId::KR;
    case 8:
      return core::RegionId::TW;
    case 9:
      return core::RegionId::RU;
    case 10:
      return core::RegionId::IN;
    case 11:
      return core::RegionId::NZ_865;
    case 12:
      return core::RegionId::TH;
    case 14:
      return core::RegionId::UA_433;
    case 15:
      return core::RegionId::UA_868;
    case 16:
      return core::RegionId::MY_433;
    case 17:
      return core::RegionId::MY_919;
    case 18:
      return core::RegionId::SG_923;
    case 19:
      return core::RegionId::PH_433;
    case 20:
      return core::RegionId::PH_868;
    case 21:
      return core::RegionId::PH_915;
    default:
      return core::RegionId::US;
  }
}

inline core::ModemPresetId meshtasticModemPresetToId(uint32_t preset) {
  switch (preset) {
    case 0:
      return core::ModemPresetId::MeshLongFast;
    case 1:
      return core::ModemPresetId::MeshLongSlow;
    case 2:
      return core::ModemPresetId::MeshVeryLongSlow;
    case 3:
      return core::ModemPresetId::MeshMediumSlow;
    case 4:
      return core::ModemPresetId::MeshMediumFast;
    case 5:
      return core::ModemPresetId::MeshShortSlow;
    case 6:
      return core::ModemPresetId::MeshShortFast;
    case 7:
      return core::ModemPresetId::MeshLongModerate;
    case 8:
      return core::ModemPresetId::MeshShortTurbo;
    case 9:
      return core::ModemPresetId::MeshLongTurbo;
    default:
      return core::ModemPresetId::MeshLongFast;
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
  if (sf == 12 && bwKhz == 62U) {
    outPreset = 2;  // VERY_LONG_SLOW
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

inline size_t encodeLoRaConfigInner(core::RegionId region,
                                    uint8_t sf,
                                    uint32_t bwKhz,
                                    uint8_t crDenom,
                                    float freqMhz,
                                    int8_t txPowerDbm,
                                    bool txEnabled,
                                    uint16_t channelSlot,
                                    bool emitOverrideFreq,
                                    uint8_t* loraBuf,
                                    size_t cap,
                                    bool okToMqtt = true) {
  size_t lpos = 0;
  uint8_t modemPreset = 0;
  if (inferMeshtasticModemPreset(sf, bwKhz, modemPreset)) {
    core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 1, 1U);
    if (modemPreset > 0) {
      core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 2, modemPreset);
    }
  } else {
    core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 1, 0U);
    core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 3, bwKhz);
    core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 4, sf);
  }
  core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 5, crDenom);
  core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 7,
                                               regionIdToMeshtasticEnum(region));
  core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 8, 3U);
  if (txEnabled) {
    core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 9, 1U);
  }
  core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 10,
                                               static_cast<uint64_t>(txPowerDbm));
  if (channelSlot > 0U) {
    core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 11, channelSlot);
  }
  core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 13, 1U);
  if (emitOverrideFreq && freqMhz >= 150.0f) {
    detail::pbWriteFloatField(loraBuf, cap, lpos, 14, freqMhz);
  }
  if (okToMqtt) {
    core::meshtastic::detail::pbWriteVarintField(loraBuf, cap, lpos, 105, 1U);
  }
  return lpos;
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
                                        size_t cap,
                                        uint16_t channelSlot = 0,
                                        bool emitOverrideFreq = false,
                                        bool okToMqtt = true) {
  uint8_t loraBuf[80]{};
  const size_t lpos = encodeLoRaConfigInner(region, sf, bwKhz, crDenom, freqMhz, txPowerDbm,
                                            txEnabled, channelSlot, emitOverrideFreq, loraBuf,
                                            sizeof(loraBuf), okToMqtt);

  uint8_t cfgBuf[88]{};
  size_t cpos = 0;
  core::meshtastic::detail::pbWriteBytesField(cfgBuf, sizeof(cfgBuf), cpos, 6, loraBuf, lpos);

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 5, cfgBuf, cpos)) return 0;
  return pos;
}

inline size_t encodeChannelInner(uint8_t index,
                                 uint8_t role,  // 0=DISABLED, 1=PRIMARY, 2=SECONDARY
                                 const char* name,
                                 const uint8_t* psk,
                                 size_t pskLen,
                                 uint8_t* chBuf,
                                 size_t cap) {
  uint8_t setBuf[64]{};
  size_t spos = 0;
  if (role > 0) {
    if (psk != nullptr && pskLen == 16U &&
        std::memcmp(psk, core::meshtastic::kDefaultPsk, 16U) == 0) {
      const uint8_t shorthand = 0x01U;
      core::meshtastic::detail::pbWriteBytesField(setBuf, sizeof(setBuf), spos, 2, &shorthand, 1U);
    } else if (psk != nullptr && pskLen > 0U) {
      core::meshtastic::detail::pbWriteBytesField(setBuf, sizeof(setBuf), spos, 2, psk, pskLen);
    }
    if (name != nullptr && name[0] != '\0') {
      core::meshtastic::detail::pbWriteStringField(setBuf, sizeof(setBuf), spos, 3, name);
    }
  }

  size_t cpos = 0;
  if (index > 0) {
    core::meshtastic::detail::pbWriteVarintField(chBuf, cap, cpos, 1, index);
  }
  core::meshtastic::detail::pbWriteBytesField(chBuf, cap, cpos, 2, setBuf, spos);
  if (role > 0) {
    core::meshtastic::detail::pbWriteVarintField(chBuf, cap, cpos, 3, role);
  }
  return cpos;
}

inline size_t encodeFromRadioChannel(uint32_t seqId,
                                     uint8_t index,
                                     uint8_t role,  // 0=DISABLED, 1=PRIMARY, 2=SECONDARY
                                     const char* name,
                                     const uint8_t* psk,
                                     size_t pskLen,
                                     uint8_t* out,
                                     size_t cap) {
  uint8_t chBuf[80]{};
  const size_t cpos = encodeChannelInner(index, role, name, psk, pskLen, chBuf, sizeof(chBuf));

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 10, chBuf, cpos)) return 0;
  return pos;
}

inline size_t encodeFromRadioPacket(uint32_t seqId,
                                    uint32_t fromNode,
                                    uint32_t toNode,
                                    uint8_t chIdx,
                                    uint32_t pktId,
                                    uint32_t portNum,
                                    const uint8_t* payload,
                                    size_t payloadLen,
                                    uint32_t requestId,
                                    uint8_t* out,
                                    size_t cap) {
  uint8_t dataBuf[256]{};
  size_t dpos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(dataBuf, sizeof(dataBuf), dpos, 1, portNum)) {
    return 0;
  }
  if (payload != nullptr && payloadLen > 0) {
    if (!core::meshtastic::detail::pbWriteBytesField(dataBuf, sizeof(dataBuf), dpos, 2, payload,
                                                     payloadLen)) {
      return 0;
    }
  }
  if (requestId != 0U) {
    if (!core::meshtastic::detail::pbWriteFixed32Field(dataBuf, sizeof(dataBuf), dpos, 6,
                                                       requestId)) {
      return 0;
    }
  }

  uint8_t pktBuf[300]{};
  size_t ppos = 0;
  if (!core::meshtastic::detail::pbWriteFixed32Field(pktBuf, sizeof(pktBuf), ppos, 1, fromNode)) {
    return 0;
  }
  if (!core::meshtastic::detail::pbWriteFixed32Field(pktBuf, sizeof(pktBuf), ppos, 2, toNode)) {
    return 0;
  }
  if (chIdx > 0U) {
    core::meshtastic::detail::pbWriteVarintField(pktBuf, sizeof(pktBuf), ppos, 3, chIdx);
  }
  if (!core::meshtastic::detail::pbWriteBytesField(pktBuf, sizeof(pktBuf), ppos, 4, dataBuf,
                                                   dpos)) {
    return 0;
  }
  if (!core::meshtastic::detail::pbWriteFixed32Field(pktBuf, sizeof(pktBuf), ppos, 6, pktId)) {
    return 0;
  }

  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteVarintField(out, cap, pos, 1, seqId)) return 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 2, pktBuf, ppos)) return 0;
  return pos;
}

inline size_t encodeFromRadioRoutingAck(uint32_t seqId,
                                        uint32_t fromNode,
                                        uint32_t toNode,
                                        uint32_t pktId,
                                        uint32_t requestId,
                                        uint32_t errorReason,
                                        uint8_t* out,
                                        size_t cap) {
  // Routing.error_reason is field 3 (oneof variant -> always serialize even when 0 = NONE)
  uint8_t rBuf[8]{};
  size_t rpos = 0;
  core::meshtastic::detail::pbWriteVarintField(rBuf, sizeof(rBuf), rpos, 3, errorReason);
  return encodeFromRadioPacket(seqId, fromNode, toNode, 0, pktId,
                               static_cast<uint32_t>(core::meshtastic::PortNum::Routing), rBuf,
                               rpos, requestId, out, cap);
}

inline size_t encodeAdminChannelResponse(uint8_t index,
                                         uint8_t role,
                                         const char* name,
                                         const uint8_t* psk,
                                         size_t pskLen,
                                         const uint8_t* passkey,
                                         size_t passkeyLen,
                                         uint8_t* out,
                                         size_t cap) {
  uint8_t chBuf[80]{};
  const size_t cpos = encodeChannelInner(index, role, name, psk, pskLen, chBuf, sizeof(chBuf));
  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 2, chBuf, cpos)) return 0;
  if (passkey != nullptr && passkeyLen > 0) {
    if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 101, passkey, passkeyLen)) {
      return 0;
    }
  }
  return pos;
}

inline size_t encodeAdminConfigResponse(uint32_t configFieldNum,
                                        const uint8_t* innerBytes,
                                        size_t innerLen,
                                        const uint8_t* passkey,
                                        size_t passkeyLen,
                                        uint8_t* out,
                                        size_t cap) {
  uint8_t cfgBuf[96]{};
  size_t cpos = 0;
  if (!core::meshtastic::detail::pbWriteBytesField(cfgBuf, sizeof(cfgBuf), cpos, configFieldNum,
                                                   innerBytes, innerLen)) {
    return 0;
  }
  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 6, cfgBuf, cpos)) return 0;
  if (passkey != nullptr && passkeyLen > 0) {
    if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 101, passkey, passkeyLen)) {
      return 0;
    }
  }
  return pos;
}

inline size_t encodeAdminOwnerResponse(uint32_t nodeNum,
                                       const char* longName,
                                       const char* shortName,
                                       const uint8_t* pubKey32,
                                       const uint8_t* passkey,
                                       size_t passkeyLen,
                                       uint8_t* out,
                                       size_t cap) {
  uint8_t userBuf[112]{};
  const size_t uPos =
      encodeUserInner(nodeNum, longName, shortName, pubKey32, userBuf, sizeof(userBuf));
  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 4, userBuf, uPos)) return 0;
  if (passkey != nullptr && passkeyLen > 0) {
    if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 101, passkey, passkeyLen)) {
      return 0;
    }
  }
  return pos;
}

inline size_t encodeAdminMetadataResponse(const char* fwVersion,
                                          bool hasWifi,
                                          bool hasBle,
                                          const uint8_t* passkey,
                                          size_t passkeyLen,
                                          uint8_t* out,
                                          size_t cap) {
  uint8_t metaBuf[80]{};
  const size_t mPos = encodeMetadataInner(fwVersion, hasWifi, hasBle, metaBuf, sizeof(metaBuf));
  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 13, metaBuf, mPos)) return 0;
  if (passkey != nullptr && passkeyLen > 0) {
    if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 101, passkey, passkeyLen)) {
      return 0;
    }
  }
  return pos;
}

inline size_t encodeAdminModuleConfigResponse(uint32_t moduleFieldNum,
                                              const uint8_t* passkey,
                                              size_t passkeyLen,
                                              uint8_t* out,
                                              size_t cap) {
  uint8_t modBuf[16]{};
  size_t mPos = 0;
  const uint32_t fld = (moduleFieldNum >= 1U && moduleFieldNum <= 16U) ? moduleFieldNum : 1U;
  core::meshtastic::detail::pbWriteBytesField(modBuf, sizeof(modBuf), mPos, fld, nullptr, 0);
  size_t pos = 0;
  if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 8, modBuf, mPos)) return 0;
  if (passkey != nullptr && passkeyLen > 0) {
    if (!core::meshtastic::detail::pbWriteBytesField(out, cap, pos, 101, passkey, passkeyLen)) {
      return 0;
    }
  }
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
                                        size_t cap,
                                        bool pkiEncrypted = false,
                                        const uint8_t* publicKey32 = nullptr,
                                        uint32_t replyId = 0) {
  char safeText[184]{};
  core::sanitizeUtf8Copy(text ? text : "", safeText, sizeof(safeText));

  uint8_t dataBuf[208]{};
  size_t dpos = 0;
  core::meshtastic::detail::pbWriteVarintField(
      dataBuf, sizeof(dataBuf), dpos, 1,
      static_cast<uint64_t>(core::meshtastic::PortNum::TextMessage));
  core::meshtastic::detail::pbWriteStringField(dataBuf, sizeof(dataBuf), dpos, 2, safeText);
  if (replyId != 0U) {
    core::meshtastic::detail::pbWriteFixed32Field(dataBuf, sizeof(dataBuf), dpos, 7, replyId);
  }

  uint8_t pktBuf[296]{};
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
  if (pkiEncrypted) {
    // MeshPacket.public_key = 16 (32B X25519 key; include when it still fits within 256B BLE slot)
    if (publicKey32 != nullptr && ppos + 38U <= 246U) {
      core::meshtastic::detail::pbWriteBytesField(pktBuf, sizeof(pktBuf), ppos, 16, publicKey32, 32);
    }
    // MeshPacket.pki_encrypted = 17 (bool)
    core::meshtastic::detail::pbWriteVarintField(pktBuf, sizeof(pktBuf), ppos, 17, 1U);
  }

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
