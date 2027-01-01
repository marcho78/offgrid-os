#include <cstring>
#include <unity.h>
#include "lily/core/companion_protocol.hpp"

using namespace lily::core;
namespace mc = lily::core::companion::meshcore;
namespace mt = lily::core::companion::meshtastic;
namespace cdetail = lily::core::companion::detail;

void test_meshcore_companion_frames_and_tcp_framer() {
  uint8_t pubKey[32]{};
  for (uint8_t i = 0; i < 32; ++i) pubKey[i] = static_cast<uint8_t>(0xA0U + i);

  uint8_t buf[256]{};
  const size_t nSelf = mc::encodeSelfInfo(1, 20, 22, pubKey, 34052200, -118243700, 927875,
                                          62500, 7, 5, "TDK-NODE", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(58 + 8, nSelf);
  TEST_ASSERT_EQUAL_UINT8(mc::kRespSelfInfo, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(20, buf[2]);
  TEST_ASSERT_EQUAL_UINT8(0xA0, buf[4]);
  TEST_ASSERT_EQUAL_UINT32(927875U, cdetail::readLe32(buf + 48));
  TEST_ASSERT_EQUAL_UINT32(62500U, cdetail::readLe32(buf + 52));
  TEST_ASSERT_EQUAL_UINT8(7, buf[56]);
  TEST_ASSERT_EQUAL_UINT8(5, buf[57]);
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(buf + 58, "TDK-NODE", 8));

  const size_t nDev = mc::encodeDeviceInfo(7, 32, 8, 0, "LilyOS 0.7", "LILYGO T-Deck Plus",
                                           "0.7.0", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(80, nDev);
  TEST_ASSERT_EQUAL_UINT8(mc::kRespDeviceInfo, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(7, buf[1]);
  TEST_ASSERT_EQUAL_UINT8(16, buf[2]);  // 32 / 2
  TEST_ASSERT_EQUAL_UINT8(8, buf[3]);

  // MeshCore v1.19.0 / Companion Protocol v10 (82 bytes with client_repeat & path_hash_mode)
  const size_t nDevV10 = mc::encodeDeviceInfo(10, 64, 8, 0, "OffGrid 0.9", "LILYGO T-Deck Plus",
                                              "1.19.0", buf, sizeof(buf), 0U, 2U);
  TEST_ASSERT_EQUAL_UINT32(82, nDevV10);
  TEST_ASSERT_EQUAL_UINT8(10, buf[1]);
  TEST_ASSERT_EQUAL_UINT8(32, buf[2]);  // 64 / 2
  TEST_ASSERT_EQUAL_STRING("1.19.0", reinterpret_cast<const char*>(buf + 60));
  TEST_ASSERT_EQUAL_UINT8(0, buf[80]);  // client_repeat
  TEST_ASSERT_EQUAL_UINT8(2, buf[81]);  // path_hash_mode (3-byte hashes)

  // MeshCore CMD_GET_STATS (0x38) -> RESP_STATS (0x18) encoders
  const size_t nCore = mc::encodeStatsCore(4120, 3600, 0, 2, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(11, nCore);
  TEST_ASSERT_EQUAL_UINT8(mc::kRespStats, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(mc::kStatsTypeCore, buf[1]);
  TEST_ASSERT_EQUAL_UINT16(4120, cdetail::readLe16(buf + 2));
  TEST_ASSERT_EQUAL_UINT32(3600U, cdetail::readLe32(buf + 4));
  TEST_ASSERT_EQUAL_UINT8(2, buf[10]);

  const size_t nRad = mc::encodeStatsRadio(-108, -92, 5.25f, 12, 500, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(14, nRad);
  TEST_ASSERT_EQUAL_UINT8(mc::kRespStats, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(mc::kStatsTypeRadio, buf[1]);
  TEST_ASSERT_EQUAL_INT16(-108, static_cast<int16_t>(cdetail::readLe16(buf + 2)));
  TEST_ASSERT_EQUAL_INT8(-92, static_cast<int8_t>(buf[4]));
  TEST_ASSERT_EQUAL_INT8(21, static_cast<int8_t>(buf[5]));  // 5.25 * 4

  const size_t nPkts = mc::encodeStatsPackets(42, 7, 5, 2, 40, 2, buf, sizeof(buf), 3);
  TEST_ASSERT_EQUAL_UINT32(30, nPkts);
  TEST_ASSERT_EQUAL_UINT8(mc::kStatsTypePackets, buf[1]);
  TEST_ASSERT_EQUAL_UINT32(42U, cdetail::readLe32(buf + 2));
  TEST_ASSERT_EQUAL_UINT32(7U, cdetail::readLe32(buf + 6));
  TEST_ASSERT_EQUAL_UINT32(3U, cdetail::readLe32(buf + 26));

  // MeshCore v14 (v1.19.0) tuning, autoadd, repeat freq, flood scope, telemetry & CLI encoders
  const size_t nTune = mc::encodeTuningParams(500, 1000, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(9, nTune);
  TEST_ASSERT_EQUAL_UINT8(mc::kRespTuningParams, buf[0]);
  TEST_ASSERT_EQUAL_UINT32(500U, cdetail::readLe32(buf + 1));
  TEST_ASSERT_EQUAL_UINT32(1000U, cdetail::readLe32(buf + 5));

  const size_t nAuto = mc::encodeAutoaddConfig(0x1E, 4, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(3, nAuto);
  TEST_ASSERT_EQUAL_UINT8(mc::kRespAutoaddConfig, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(0x1E, buf[1]);
  TEST_ASSERT_EQUAL_UINT8(4, buf[2]);

  const size_t nFreq = mc::encodeAllowedRepeatFreq(buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(25, nFreq);
  TEST_ASSERT_EQUAL_UINT8(mc::kRespAllowedRepeatFreq, buf[0]);
  TEST_ASSERT_EQUAL_UINT32(433000U, cdetail::readLe32(buf + 1));
  TEST_ASSERT_EQUAL_UINT32(918000U, cdetail::readLe32(buf + 21));

  const size_t nScopeEmpty = mc::encodeDefaultFloodScope("", nullptr, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(1, nScopeEmpty);
  TEST_ASSERT_EQUAL_UINT8(mc::kRespDefaultFloodScope, buf[0]);

  const uint8_t scopeKey[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  const size_t nScope = mc::encodeDefaultFloodScope("#socal", scopeKey, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(48, nScope);
  TEST_ASSERT_EQUAL_STRING("#socal", reinterpret_cast<const char*>(buf + 1));
  TEST_ASSERT_EQUAL_UINT8(16, buf[47]);

  const size_t nTel = mc::encodeSelfTelemetryPush(pubKey, 4050, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(12, nTel);
  TEST_ASSERT_EQUAL_UINT8(mc::kPushTelemetryResponse, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(0x74, buf[9]);
  TEST_ASSERT_EQUAL_UINT16(405U, (static_cast<uint16_t>(buf[10]) << 8) | buf[11]);

  const size_t nCli = mc::encodeCliReply("v1.19.0", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(8, nCli);
  TEST_ASSERT_EQUAL_UINT8(mc::kRespCliReply, buf[0]);
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(buf + 1, "v1.19.0", 7));

  const size_t nAdv = mc::encodePushAdvert(pubKey, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(33, nAdv);
  TEST_ASSERT_EQUAL_UINT8(mc::kPushAdvert, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(0xA0, buf[1]);

  const uint8_t rawRx[4] = {0x2E, 0x00, 0x90, 0x01};
  const size_t nLog = mc::encodePushLogRxData(-8.5f, -124.0f, rawRx, sizeof(rawRx), buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(7, nLog);
  TEST_ASSERT_EQUAL_UINT8(mc::kPushLogRxData, buf[0]);
  TEST_ASSERT_EQUAL_INT8(-34, static_cast<int8_t>(buf[1]));
  TEST_ASSERT_EQUAL_INT8(-124, static_cast<int8_t>(buf[2]));

  const uint8_t ctrlPl[2] = {0x90, 0x01};
  const size_t nCtrl =
      mc::encodePushControlData(2.5f, -95.0f, 0x00, ctrlPl, sizeof(ctrlPl), buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(6, nCtrl);
  TEST_ASSERT_EQUAL_UINT8(mc::kPushControlData, buf[0]);
  TEST_ASSERT_EQUAL_INT8(10, static_cast<int8_t>(buf[1]));
  TEST_ASSERT_EQUAL_INT8(-95, static_cast<int8_t>(buf[2]));
  TEST_ASSERT_EQUAL_UINT8(0x90, buf[4]);

  const size_t nContact = mc::encodeContact(pubKey, 1, -1, "Alice", 1700000100U, 34000000,
                                            -118000000, 1700000100U, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(148, nContact);
  TEST_ASSERT_EQUAL_UINT8(mc::kRespContact, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(0xFF, buf[35]);
  TEST_ASSERT_EQUAL_STRING("Alice", reinterpret_cast<const char*>(buf + 100));

  const size_t nMsgV3 = mc::encodeChannelMsgRecv(true, 6.5f, 0, 2, 0, 1700000200U,
                                                 "Bob: hello", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(11 + 10, nMsgV3);
  TEST_ASSERT_EQUAL_UINT8(mc::kRespChannelMsgRecvV3, buf[0]);
  TEST_ASSERT_EQUAL_INT8(26, static_cast<int8_t>(buf[1]));  // 6.5 * 4
  TEST_ASSERT_EQUAL_UINT8(0, buf[4]);
  TEST_ASSERT_EQUAL_UINT8(2, buf[5]);

  // TCP framer roundtrip
  uint8_t wire[32]{};
  const uint8_t cmd[4] = {mc::kCmdAppStart, 3, 0, 0};
  const size_t wLen = mc::MeshCoreTcpFramer::wrapOutbound(cmd, sizeof(cmd), wire, sizeof(wire));
  TEST_ASSERT_EQUAL_UINT32(7, wLen);
  TEST_ASSERT_EQUAL_UINT8(mc::kTcpFrameOut, wire[0]);
  TEST_ASSERT_EQUAL_UINT16(4, cdetail::readLe16(wire + 1));

  // Inbound stream decode ('<')
  wire[0] = mc::kTcpFrameIn;
  mc::MeshCoreTcpFramer framer;
  bool ready = false;
  for (size_t i = 0; i < wLen; ++i) {
    ready = framer.feedByte(wire[i]);
  }
  TEST_ASSERT_TRUE(ready);
  TEST_ASSERT_EQUAL_UINT32(4, framer.frameLen());
  TEST_ASSERT_EQUAL_UINT8(mc::kCmdAppStart, framer.frame()[0]);
}

void test_meshtastic_companion_protobuf_and_tcp_framer() {
  // Parse ToRadio want_config_id = 42 (field 3 varint: tag=0x18, val=42)
  const uint8_t wantCfg[2] = {0x18, 42};
  mt::ToRadioParsed parsed{};
  TEST_ASSERT_TRUE(mt::parseToRadio(wantCfg, sizeof(wantCfg), parsed));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::ToRadioKind::WantConfig),
                          static_cast<uint8_t>(parsed.kind));
  TEST_ASSERT_EQUAL_UINT32(42U, parsed.wantConfigId);

  // Verify two-stage Meshtastic handshake nonces
  TEST_ASSERT_EQUAL_UINT32(69420U, mt::kSpecialNonceOnlyConfig);
  TEST_ASSERT_EQUAL_UINT32(69421U, mt::kSpecialNonceOnlyNodes);

  // Encode FromRadio payloads and verify official protobuf wire field numbers
  uint8_t pb[256]{};
  uint8_t devId[16]{};
  for (uint8_t i = 0; i < 16; ++i) devId[i] = static_cast<uint8_t>(0x10U + i);
  const size_t nMy = mt::encodeFromRadioMyInfo(1, 0x20EDCF8FU, 1, pb, sizeof(pb), 5U, devId, "t-deck");
  TEST_ASSERT_TRUE(nMy > 30U);
  // Check nodedb_count (field 15, tag = (15<<3)|0 = 0x78) is encoded with value 5
  bool foundNodeDbCount = false;
  for (size_t i = 0; i + 1 < nMy; ++i) {
    if (pb[i] == 0x78U && pb[i + 1] == 5U) foundNodeDbCount = true;
  }
  TEST_ASSERT_TRUE(foundNodeDbCount);

  // Parse ToRadio.Heartbeat (field 7 length-delimited: tag = (7<<3)|2 = 0x3A, len=0)
  const uint8_t hbFrame[2] = {0x3A, 0x00};
  TEST_ASSERT_TRUE(mt::parseToRadio(hbFrame, sizeof(hbFrame), parsed));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::ToRadioKind::Heartbeat),
                          static_cast<uint8_t>(parsed.kind));

  const size_t nMeta =
      mt::encodeFromRadioMetadata(2, "2.7.26.offgrid", true, true, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nMeta > 16U);
  // Check DeviceMetadata.hw_model (field 9, tag = (9<<3)|0 = 0x48) = 50 (T_DECK)
  bool foundHwModel9 = false;
  for (size_t i = 0; i + 1 < nMeta; ++i) {
    if (pb[i] == 0x48U && pb[i + 1] == 50U) foundHwModel9 = true;
  }
  TEST_ASSERT_TRUE(foundHwModel9);

  const size_t nLoRaSlot = mt::encodeFromRadioLoRaConfig(3, RegionId::US, 11, 500, 8, 908.750f,
                                                         20, true, pb, sizeof(pb), 14U, false);
  TEST_ASSERT_TRUE(nLoRaSlot > 16U);
  // Check channel_num = 14 (field 11, tag = (11<<3)|0 = 0x58) and NO override_frequency
  bool foundChanNum14 = false;
  bool foundOverrideFreq14 = false;
  for (size_t i = 0; i + 1 < nLoRaSlot; ++i) {
    if (pb[i] == 0x58U && pb[i + 1] == 14U) foundChanNum14 = true;
    if (pb[i] == 0x75U) foundOverrideFreq14 = true;
  }
  TEST_ASSERT_TRUE(foundChanNum14);
  TEST_ASSERT_FALSE(foundOverrideFreq14);

  const size_t nLoRaOvr = mt::encodeFromRadioLoRaConfig(3, RegionId::US, 11, 500, 8, 908.750f,
                                                        20, true, pb, sizeof(pb), 0U, true);
  TEST_ASSERT_TRUE(nLoRaOvr > 16U);
  // Check LoRaConfig.override_frequency (field 14, wire type 5, tag = (14<<3)|5 = 0x75)
  for (size_t i = 0; i < nLoRaOvr; ++i) {
    if (pb[i] == 0x75U) foundOverrideFreq14 = true;
  }
  TEST_ASSERT_TRUE(foundOverrideFreq14);

  uint8_t secPub[32]{};
  for (uint8_t i = 0; i < 32; ++i) secPub[i] = static_cast<uint8_t>(0x30U + i);
  const size_t nSec = mt::encodeFromRadioSecurityConfig(4, secPub, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nSec > 34U);

  const size_t nQ = mt::encodeFromRadioQueueStatus(5, 0, 16, 16, 0x1234U, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nQ > 8U);

  const size_t nCh = mt::encodeFromRadioChannel(
      6, 0, 1, "LongTurbo", lily::core::meshtastic::kDefaultPsk, 16, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nCh > 20U);

  const size_t nChDis = mt::encodeFromRadioChannel(7, 1, 0, "", nullptr, 0, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nChDis >= 6U);

  const size_t nDone = mt::encodeFromRadioConfigComplete(8, mt::kSpecialNonceOnlyNodes, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nDone >= 6U);

  const size_t nPkt = mt::encodeFromRadioTextPacket(
      6, 0x11223344U, 0xFFFFFFFFU, 0, 999U, 1700000300U, 5.5f, -95, "Hi Meshtastic!", pb,
      sizeof(pb));
  TEST_ASSERT_TRUE(nPkt > 30U);

  // Build a ToRadio TextPacket protobuf and parse it back
  uint8_t toRadio[128]{};
  size_t trPos = 0;
  uint8_t dataBuf[48]{};
  size_t dPos = 0;
  lily::core::meshtastic::detail::pbWriteVarintField(dataBuf, sizeof(dataBuf), dPos, 1, 1U);  // TEXT
  lily::core::meshtastic::detail::pbWriteStringField(dataBuf, sizeof(dataBuf), dPos, 2, "Test DM");
  uint8_t pktBuf[80]{};
  size_t pPos = 0;
  lily::core::meshtastic::detail::pbWriteFixed32Field(pktBuf, sizeof(pktBuf), pPos, 2, 0xAABBCCDDU);
  lily::core::meshtastic::detail::pbWriteVarintField(pktBuf, sizeof(pktBuf), pPos, 3, 1U);
  lily::core::meshtastic::detail::pbWriteBytesField(pktBuf, sizeof(pktBuf), pPos, 4, dataBuf, dPos);
  lily::core::meshtastic::detail::pbWriteBytesField(toRadio, sizeof(toRadio), trPos, 1, pktBuf, pPos);

  TEST_ASSERT_TRUE(mt::parseToRadio(toRadio, trPos, parsed));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::ToRadioKind::TextPacket),
                          static_cast<uint8_t>(parsed.kind));
  TEST_ASSERT_EQUAL_UINT32(0xAABBCCDDU, parsed.toNode);
  TEST_ASSERT_EQUAL_UINT8(1, parsed.channelIdx);
  TEST_ASSERT_EQUAL_STRING("Test DM", parsed.text);

  // Meshtastic TCP framing roundtrip
  uint8_t wire[140]{};
  const size_t wLen = mt::MeshtasticTcpFramer::wrapOutbound(toRadio, trPos, wire, sizeof(wire));
  TEST_ASSERT_EQUAL_UINT32(trPos + 4, wLen);
  TEST_ASSERT_EQUAL_UINT8(mt::kStreamMagic0, wire[0]);
  TEST_ASSERT_EQUAL_UINT8(mt::kStreamMagic1, wire[1]);

  mt::MeshtasticTcpFramer framer;
  bool ready = false;
  for (size_t i = 0; i < wLen; ++i) {
    ready = framer.feedByte(wire[i]);
  }
  TEST_ASSERT_TRUE(ready);
  TEST_ASSERT_EQUAL_UINT32(trPos, framer.frameLen());
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(framer.frame(), toRadio, trPos));
}

void test_meshtastic_admin_qr_channel_and_lora_config() {
  namespace pbd = lily::core::meshtastic::detail;
  const uint8_t passkey[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};

  // 1. Parse ToRadio AdminPacket containing set_channel (SoCalMesh secondary channel + passkey)
  uint8_t setBuf[64]{};
  size_t sPos = 0;
  const uint8_t scPsk[16] = {0xAA, 0xBB, 0xCC, 0xDD, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
  pbd::pbWriteBytesField(setBuf, sizeof(setBuf), sPos, 2, scPsk, 16);
  pbd::pbWriteStringField(setBuf, sizeof(setBuf), sPos, 3, "SoCalMesh");

  uint8_t chBuf[80]{};
  size_t cPos = 0;
  pbd::pbWriteVarintField(chBuf, sizeof(chBuf), cPos, 1, 1U);  // index = 1
  pbd::pbWriteBytesField(chBuf, sizeof(chBuf), cPos, 2, setBuf, sPos);
  pbd::pbWriteVarintField(chBuf, sizeof(chBuf), cPos, 3, 2U);  // role = SECONDARY

  uint8_t adminBuf[120]{};
  size_t aPos = 0;
  pbd::pbWriteBytesField(adminBuf, sizeof(adminBuf), aPos, 33, chBuf, cPos);
  pbd::pbWriteBytesField(adminBuf, sizeof(adminBuf), aPos, 101, passkey, 8);

  uint8_t dataBuf[140]{};
  size_t dPos = 0;
  pbd::pbWriteVarintField(dataBuf, sizeof(dataBuf), dPos, 1,
                          static_cast<uint64_t>(lily::core::meshtastic::PortNum::Admin));
  pbd::pbWriteBytesField(dataBuf, sizeof(dataBuf), dPos, 2, adminBuf, aPos);
  pbd::pbWriteVarintField(dataBuf, sizeof(dataBuf), dPos, 3, 1U);  // want_response

  uint8_t pktBuf[180]{};
  size_t pPos = 0;
  pbd::pbWriteFixed32Field(pktBuf, sizeof(pktBuf), pPos, 1, 0x20EDCF8FU);
  pbd::pbWriteFixed32Field(pktBuf, sizeof(pktBuf), pPos, 2, 0x20EDCF8FU);
  pbd::pbWriteBytesField(pktBuf, sizeof(pktBuf), pPos, 4, dataBuf, dPos);
  pbd::pbWriteFixed32Field(pktBuf, sizeof(pktBuf), pPos, 6, 0xDEADBEEFU);
  pbd::pbWriteVarintField(pktBuf, sizeof(pktBuf), pPos, 10, 1U);  // want_ack

  uint8_t toRadio[200]{};
  size_t trPos = 0;
  pbd::pbWriteBytesField(toRadio, sizeof(toRadio), trPos, 1, pktBuf, pPos);

  mt::ToRadioParsed parsed{};
  TEST_ASSERT_TRUE(mt::parseToRadio(toRadio, trPos, parsed));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::ToRadioKind::AdminPacket),
                          static_cast<uint8_t>(parsed.kind));
  TEST_ASSERT_EQUAL_UINT32(0xDEADBEEFU, parsed.packetId);
  TEST_ASSERT_TRUE(parsed.wantAck);
  TEST_ASSERT_TRUE(parsed.wantResponse);
  TEST_ASSERT_EQUAL_UINT32(aPos, parsed.rawPayloadLen);

  mt::AdminParsed adm{};
  TEST_ASSERT_TRUE(mt::parseAdminMessage(parsed.rawPayload, parsed.rawPayloadLen, adm));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::AdminKind::SetChannel),
                          static_cast<uint8_t>(adm.kind));
  TEST_ASSERT_EQUAL_UINT8(1U, adm.channel.index);
  TEST_ASSERT_EQUAL_UINT8(2U, adm.channel.role);
  TEST_ASSERT_EQUAL_STRING("SoCalMesh", adm.channel.name);
  TEST_ASSERT_EQUAL_UINT32(16U, adm.channel.pskLen);
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(adm.channel.psk, scPsk, 16));
  TEST_ASSERT_EQUAL_UINT32(8U, adm.sessionPasskeyLen);
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(adm.sessionPasskey, passkey, 8));

  // 2. Parse AdminMessage set_config -> LoRaConfig (US, LongTurbo, slot 14)
  uint8_t loraBuf[48]{};
  size_t lPos = 0;
  pbd::pbWriteVarintField(loraBuf, sizeof(loraBuf), lPos, 1, 1U);   // use_preset = true
  pbd::pbWriteVarintField(loraBuf, sizeof(loraBuf), lPos, 2, 9U);   // LONG_TURBO
  pbd::pbWriteVarintField(loraBuf, sizeof(loraBuf), lPos, 7, 1U);   // US
  pbd::pbWriteVarintField(loraBuf, sizeof(loraBuf), lPos, 9, 1U);   // tx_enabled
  pbd::pbWriteVarintField(loraBuf, sizeof(loraBuf), lPos, 10, 22U);   // tx_power
  pbd::pbWriteVarintField(loraBuf, sizeof(loraBuf), lPos, 11, 14U);   // channel_num = 14
  pbd::pbWriteVarintField(loraBuf, sizeof(loraBuf), lPos, 105, 1U);   // config_ok_to_mqtt = true
  uint8_t cfgBuf[64]{};
  size_t cfgPos = 0;
  pbd::pbWriteBytesField(cfgBuf, sizeof(cfgBuf), cfgPos, 6, loraBuf, lPos);
  aPos = 0;
  pbd::pbWriteBytesField(adminBuf, sizeof(adminBuf), aPos, 34, cfgBuf, cfgPos);

  TEST_ASSERT_TRUE(mt::parseAdminMessage(adminBuf, aPos, adm));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::AdminKind::SetConfig),
                          static_cast<uint8_t>(adm.kind));
  TEST_ASSERT_TRUE(adm.lora.present);
  TEST_ASSERT_TRUE(adm.lora.usePreset);
  TEST_ASSERT_EQUAL_UINT32(9U, adm.lora.modemPreset);
  TEST_ASSERT_EQUAL_UINT32(1U, adm.lora.region);
  TEST_ASSERT_EQUAL_UINT32(14U, adm.lora.channelNum);
  TEST_ASSERT_TRUE(adm.lora.hasOkToMqtt);
  TEST_ASSERT_TRUE(adm.lora.okToMqtt);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ModemPresetId::MeshLongTurbo),
                          static_cast<uint8_t>(mt::meshtasticModemPresetToId(adm.lora.modemPreset)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(RegionId::US),
                          static_cast<uint8_t>(mt::meshtasticEnumToRegionId(adm.lora.region)));

  // 3. Parse get_config_request(SESSIONKEY=8), begin_edit_settings, commit_edit_settings
  aPos = 0;
  pbd::pbWriteVarintField(adminBuf, sizeof(adminBuf), aPos, 5, 8U);
  TEST_ASSERT_TRUE(mt::parseAdminMessage(adminBuf, aPos, adm));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::AdminKind::GetConfigRequest),
                          static_cast<uint8_t>(adm.kind));
  TEST_ASSERT_EQUAL_UINT32(8U, adm.requestArg);

  aPos = 0;
  pbd::pbWriteVarintField(adminBuf, sizeof(adminBuf), aPos, 64, 1U);
  TEST_ASSERT_TRUE(mt::parseAdminMessage(adminBuf, aPos, adm));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::AdminKind::BeginEditSettings),
                          static_cast<uint8_t>(adm.kind));

  aPos = 0;
  pbd::pbWriteVarintField(adminBuf, sizeof(adminBuf), aPos, 65, 1U);
  TEST_ASSERT_TRUE(mt::parseAdminMessage(adminBuf, aPos, adm));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::AdminKind::CommitEditSettings),
                          static_cast<uint8_t>(adm.kind));

  // 4. Encode Routing ACK & AdminResponse (session_passkey included)
  uint8_t out[256]{};
  const size_t nAck = mt::encodeFromRadioRoutingAck(9, 0x20EDCF8FU, 0x20EDCF8FU, 77U,
                                                    0xDEADBEEFU, 0U, out, sizeof(out));
  TEST_ASSERT_TRUE(nAck > 20U);

  uint8_t admResp[128]{};
  const size_t nSess =
      mt::encodeAdminConfigResponse(9U, nullptr, 0, passkey, 8, admResp, sizeof(admResp));
  TEST_ASSERT_TRUE(nSess > 12U);
  // session_passkey is field 101 wire type 2 -> varint tag = (101<<3)|2 = 810 = 0xAA 0x06
  bool foundPasskeyTag = false;
  for (size_t i = 0; i + 2 < nSess; ++i) {
    if (admResp[i] == 0xAAU && admResp[i + 1] == 0x06U && admResp[i + 2] == 8U) {
      foundPasskeyTag = true;
    }
  }
  TEST_ASSERT_TRUE(foundPasskeyTag);

  const size_t nWrap = mt::encodeFromRadioPacket(
      10, 0x20EDCF8FU, 0x20EDCF8FU, 0, 78U,
      static_cast<uint32_t>(lily::core::meshtastic::PortNum::Admin), admResp, nSess, 0xDEADBEEFU,
      out, sizeof(out));
  TEST_ASSERT_TRUE(nWrap > nSess + 15U);

  // 5. Verify encodeLoRaConfigInner emits field 105 (config_ok_to_mqtt) only when enabled
  // Tag for field 105 varint = (105 << 3) | 0 = 840 = 0xC8 0x06, followed by 0x01
  uint8_t loraOn[80]{};
  const size_t nOn = mt::encodeLoRaConfigInner(RegionId::US, 11, 500, 8, 908.75f, 22, true, 14,
                                               false, loraOn, sizeof(loraOn), true);
  uint8_t loraOff[80]{};
  const size_t nOff = mt::encodeLoRaConfigInner(RegionId::US, 11, 500, 8, 908.75f, 22, true, 14,
                                                false, loraOff, sizeof(loraOff), false);
  bool foundOn = false;
  for (size_t i = 0; i + 2 < nOn; ++i) {
    if (loraOn[i] == 0xC8U && loraOn[i + 1] == 0x06U && loraOn[i + 2] == 0x01U) foundOn = true;
  }
  bool foundOff = false;
  for (size_t i = 0; i + 2 < nOff; ++i) {
    if (loraOff[i] == 0xC8U && loraOff[i + 1] == 0x06U) foundOff = true;
  }
  TEST_ASSERT_TRUE(foundOn);
  TEST_ASSERT_FALSE(foundOff);
}

void test_companion_peer_ranking_favorite_sync_and_utf8_safety() {
  namespace pbd = lily::core::meshtastic::detail;
  using lily::core::MeshPeer;
  using lily::core::meshPeerDisplayRank;
  using lily::core::sanitizeUtf8Copy;

  // 1. Verify peer display/sync priority ordering: Pinned < Unread < DM < Named/PKI < Anonymous
  MeshPeer pinned{};
  pinned.pinned = true;
  snprintf(pinned.longName, sizeof(pinned.longName), "Secnet");

  MeshPeer unread{};
  unread.unread = 2;
  snprintf(unread.longName, sizeof(unread.longName), "Node 1111");

  MeshPeer dmHist{};
  snprintf(dmHist.longName, sizeof(dmHist.longName), "Node 2222");
  snprintf(dmHist.lastPreview, sizeof(dmHist.lastPreview), "Hey!");

  MeshPeer named{};
  snprintf(named.longName, sizeof(named.longName), "Flint-Solar");
  named.hasPubKey = true;

  MeshPeer anon{};
  snprintf(anon.longName, sizeof(anon.longName), "Node 3668");

  TEST_ASSERT_EQUAL_UINT8(0U, meshPeerDisplayRank(pinned));
  TEST_ASSERT_EQUAL_UINT8(1U, meshPeerDisplayRank(unread));
  TEST_ASSERT_EQUAL_UINT8(2U, meshPeerDisplayRank(dmHist));
  TEST_ASSERT_EQUAL_UINT8(3U, meshPeerDisplayRank(named));
  TEST_ASSERT_EQUAL_UINT8(4U, meshPeerDisplayRank(anon));

  // 2. Verify UTF-8 truncation strips broken trailing bytes while preserving valid emojis
  const char brokenEmoji[] = "cross purposes \xE2\x9C\x9D\xEF";  // valid 3B cross + truncated 0xEF
  char clean[32]{};
  sanitizeUtf8Copy(brokenEmoji, clean, sizeof(clean));
  TEST_ASSERT_EQUAL_STRING("cross purposes \xE2\x9C\x9D", clean);

  // Also ensure dstCap boundary never splits a 4-byte UTF-8 emoji
  char tight[7]{};  // 6 usable bytes: "Hi " (3B) + 4B rocket won't fit -> should stop at "Hi "
  sanitizeUtf8Copy("Hi \xF0\x9F\x9A\x80!", tight, sizeof(tight));
  TEST_ASSERT_EQUAL_STRING("Hi ", tight);

  // 3. Verify encodeFromRadioNodeInfo emits hops_away (field 9) even at 0 hops,
  //    is_favorite (field 10 = 0x50 0x01) only when favorite, and strips broken UTF-8.
  uint8_t favBuf[256]{};
  const size_t nFav = mt::encodeFromRadioNodeInfo(
      11, 0x2C910E98U, brokenEmoji, "SECN", nullptr, false, 0, 0, 0, 6.0f, 1798538788U, 0,
      favBuf, sizeof(favBuf), true);
  TEST_ASSERT_TRUE(nFav > 20U);

  uint8_t regBuf[256]{};
  const size_t nReg = mt::encodeFromRadioNodeInfo(
      12, 0x2C910E98U, "Secnet", "SECN", nullptr, false, 0, 0, 0, 6.0f, 1798538788U, 0,
      regBuf, sizeof(regBuf), false);
  TEST_ASSERT_TRUE(nReg > 20U);

  // Inspect NodeInfo inner fields (tag 0x48 0x00 = hops_away:0; tag 0x50 0x01 = is_favorite:true)
  auto hasPair = [](const uint8_t* b, size_t n, uint8_t a, uint8_t c) {
    for (size_t i = 0; i + 1 < n; ++i) {
      if (b[i] == a && b[i + 1] == c) return true;
    }
    return false;
  };
  TEST_ASSERT_TRUE(hasPair(favBuf, nFav, 0x48U, 0x00U));  // hops_away = 0
  TEST_ASSERT_TRUE(hasPair(favBuf, nFav, 0x50U, 0x01U));  // is_favorite = true
  TEST_ASSERT_TRUE(hasPair(regBuf, nReg, 0x48U, 0x00U));  // hops_away = 0
  TEST_ASSERT_FALSE(hasPair(regBuf, nReg, 0x50U, 0x01U)); // is_favorite omitted when false
  // Ensure broken trailing 0xEF was stripped from serialized NodeInfo
  for (size_t i = 0; i < nFav; ++i) {
    TEST_ASSERT_NOT_EQUAL_UINT8(0xEFU, favBuf[i]);
  }

  // 4. Verify AdminMessage set_favorite_node (39) & remove_favorite_node (40) parsing
  uint8_t admSet[16]{};
  size_t sPos = 0;
  pbd::pbWriteVarintField(admSet, sizeof(admSet), sPos, 39U, 0x2C910E98U);
  mt::AdminParsed adm{};
  TEST_ASSERT_TRUE(mt::parseAdminMessage(admSet, sPos, adm));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::AdminKind::SetFavoriteNode),
                          static_cast<uint8_t>(adm.kind));
  TEST_ASSERT_EQUAL_UINT32(0x2C910E98U, adm.targetNodeNum);

  uint8_t admRem[16]{};
  size_t rPos = 0;
  pbd::pbWriteVarintField(admRem, sizeof(admRem), rPos, 40U, 0x2C910E98U);
  TEST_ASSERT_TRUE(mt::parseAdminMessage(admRem, rPos, adm));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::AdminKind::RemoveFavoriteNode),
                          static_cast<uint8_t>(adm.kind));
  TEST_ASSERT_EQUAL_UINT32(0x2C910E98U, adm.targetNodeNum);

  // 5. Verify encodeFromRadioTextPacket emits pki_encrypted (17 = 0x88 0x01 0x01) +
  //    public_key (16 = 0x82 0x01 0x20 + 32B) for PKI DMs and stays within 256B BLE slot
  uint8_t pubKey[32]{};
  for (uint8_t i = 0; i < 32; ++i) pubKey[i] = static_cast<uint8_t>(0xA0U + i);
  uint8_t pkiDm[320]{};
  const size_t nPki = mt::encodeFromRadioTextPacket(
      20, 0x2C910E98U, 0x20EDCF8FU, 0, 0x55AA1234U, 1798540229U, 7.2f, -16,
      "Omarchy devsecai-lenovo \xC2\xB7 ok \xEF", pkiDm, sizeof(pkiDm), true, pubKey);
  TEST_ASSERT_TRUE(nPki > 60U);
  TEST_ASSERT_TRUE(nPki <= 256U);
  bool foundPkiFlag = false;
  bool foundPubKey = false;
  for (size_t i = 0; i + 2 < nPki; ++i) {
    if (pkiDm[i] == 0x88U && pkiDm[i + 1] == 0x01U && pkiDm[i + 2] == 0x01U) foundPkiFlag = true;
    if (pkiDm[i] == 0x82U && pkiDm[i + 1] == 0x01U && pkiDm[i + 2] == 0x20U) foundPubKey = true;
    TEST_ASSERT_NOT_EQUAL_UINT8(0xEFU, pkiDm[i]);
  }
  TEST_ASSERT_TRUE(foundPkiFlag);
  TEST_ASSERT_TRUE(foundPubKey);

  // Non-PKI channel text must NOT emit pki_encrypted
  uint8_t chTxt[256]{};
  const size_t nChTxt = mt::encodeFromRadioTextPacket(
      21, 0x2C910E98U, 0xFFFFFFFFU, 0, 0x55AA1235U, 1798540230U, 5.0f, -80, "Hello mesh",
      chTxt, sizeof(chTxt), false, nullptr);
  bool foundPkiOnChannel = false;
  for (size_t i = 0; i + 1 < nChTxt; ++i) {
    if (chTxt[i] == 0x88U && chTxt[i + 1] == 0x01U) foundPkiOnChannel = true;
  }
  TEST_ASSERT_FALSE(foundPkiOnChannel);

  // 6. Verify ToRadio Data.reply_id parsing & FromRadioTextPacket Data.reply_id encoding
  uint8_t dBuf[40]{};
  size_t dPos = 0;
  pbd::pbWriteVarintField(dBuf, sizeof(dBuf), dPos, 1, 1U);  // TextMessage
  pbd::pbWriteStringField(dBuf, sizeof(dBuf), dPos, 2, "Roger!");
  pbd::pbWriteFixed32Field(dBuf, sizeof(dBuf), dPos, 7, 0x98765432U);  // reply_id
  uint8_t pBuf[64]{};
  size_t pPos = 0;
  pbd::pbWriteFixed32Field(pBuf, sizeof(pBuf), pPos, 2, 0xFFFFFFFFU);
  pbd::pbWriteBytesField(pBuf, sizeof(pBuf), pPos, 4, dBuf, dPos);
  pbd::pbWriteFixed32Field(pBuf, sizeof(pBuf), pPos, 6, 0x11112222U);
  uint8_t trBuf[80]{};
  size_t trPos = 0;
  pbd::pbWriteBytesField(trBuf, sizeof(trBuf), trPos, 1, pBuf, pPos);

  mt::ToRadioParsed parsed{};
  TEST_ASSERT_TRUE(mt::parseToRadio(trBuf, trPos, parsed));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(mt::ToRadioKind::TextPacket),
                          static_cast<uint8_t>(parsed.kind));
  TEST_ASSERT_EQUAL_STRING("Roger!", parsed.text);
  TEST_ASSERT_EQUAL_UINT32(0x11112222U, parsed.packetId);
  TEST_ASSERT_EQUAL_UINT32(0x98765432U, parsed.replyId);

  uint8_t frReply[256]{};
  const size_t nFrReply = mt::encodeFromRadioTextPacket(
      22, 0x2C910E98U, 0xFFFFFFFFU, 0, 0x55AA1236U, 1798540231U, 6.0f, -75, "Roger!", frReply,
      sizeof(frReply), false, nullptr, 0x98765432U);
  // Data.reply_id tag = (7<<3)|5 = 0x3D followed by 0x32 0x54 0x76 0x98 (LE)
  bool foundReplyField = false;
  for (size_t i = 0; i + 4 < nFrReply; ++i) {
    if (frReply[i] == 0x3DU && frReply[i + 1] == 0x32U && frReply[i + 2] == 0x54U &&
        frReply[i + 3] == 0x76U && frReply[i + 4] == 0x98U) {
      foundReplyField = true;
    }
  }
  TEST_ASSERT_TRUE(foundReplyField);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_meshcore_companion_frames_and_tcp_framer);
  RUN_TEST(test_meshtastic_companion_protobuf_and_tcp_framer);
  RUN_TEST(test_meshtastic_admin_qr_channel_and_lora_config);
  RUN_TEST(test_companion_peer_ranking_favorite_sync_and_utf8_safety);
  return UNITY_END();
}
