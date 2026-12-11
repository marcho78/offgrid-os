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

  // Encode a FromRadio TextPacket and verify non-empty protobuf + TCP wrap/unwrap
  uint8_t pb[256]{};
  const size_t nMy = mt::encodeFromRadioMyInfo(1, 0x20EDCF8FU, 1, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nMy > 8U);

  const size_t nMeta =
      mt::encodeFromRadioMetadata(2, "2.5.0.lilyos", true, true, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nMeta > 16U);

  const size_t nLoRa = mt::encodeFromRadioLoRaConfig(3, RegionId::US, 9, 250, 5, 906.875f,
                                                     20, true, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nLoRa > 16U);

  const size_t nCh = mt::encodeFromRadioChannel(
      4, 0, 1, "LongFast", lily::core::meshtastic::kDefaultPsk, 16, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nCh > 20U);

  const size_t nDone = mt::encodeFromRadioConfigComplete(5, 42U, pb, sizeof(pb));
  TEST_ASSERT_TRUE(nDone >= 4U);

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
