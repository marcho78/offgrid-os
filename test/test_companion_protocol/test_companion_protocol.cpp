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

  const size_t nPkts = mc::encodeStatsPackets(42, 7, 5, 2, 40, 2, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(26, nPkts);
  TEST_ASSERT_EQUAL_UINT8(mc::kStatsTypePackets, buf[1]);
  TEST_ASSERT_EQUAL_UINT32(42U, cdetail::readLe32(buf + 2));
  TEST_ASSERT_EQUAL_UINT32(7U, cdetail::readLe32(buf + 6));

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

  const size_t nLoRa = mt::encodeFromRadioLoRaConfig(3, RegionId::US, 11, 500, 8, 908.750f,
                                                     20, true, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nLoRa > 16U);
  // Check LoRaConfig.override_frequency (field 14, wire type 5, tag = (14<<3)|5 = 0x75)
  bool foundOverrideFreq14 = false;
  for (size_t i = 0; i < nLoRa; ++i) {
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

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_meshcore_companion_frames_and_tcp_framer);
  RUN_TEST(test_meshtastic_companion_protobuf_and_tcp_framer);
  return UNITY_END();
}
