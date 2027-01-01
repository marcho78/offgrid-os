#include <unity.h>
#include <cstdint>
#include <cstring>
#include "lily/core/rnode_protocol.hpp"

using namespace lily::core::rnode;

void test_kiss_escaping_and_packed_detect_handshake() {
  // Exact 4-frame detect() burst sent by markqvist/Reticulum RNodeInterface.py
  // Note shared FEND delimiters between consecutive commands!
  const uint8_t detectBurst[] = {
      kFend, kCmdDetect,    kDetectReq, kFend, kCmdFwVersion, 0x00, kFend,
      kCmdPlatform, 0x00,   kFend,      kCmdMcu, 0x00,        kFend,
  };

  KissStreamDecoder dec;
  uint8_t cmds[4]{};
  uint8_t payloads[4]{};
  size_t got = 0;

  for (uint8_t b : detectBurst) {
    if (dec.feedByte(b)) {
      TEST_ASSERT_LESS_THAN_UINT32(4, got);
      cmds[got] = dec.event().cmd;
      TEST_ASSERT_EQUAL_UINT32(1, dec.event().len);
      payloads[got] = dec.event().data[0];
      ++got;
    }
  }
  TEST_ASSERT_EQUAL_UINT32(4, got);
  TEST_ASSERT_EQUAL_HEX8(kCmdDetect, cmds[0]);
  TEST_ASSERT_EQUAL_HEX8(kDetectReq, payloads[0]);
  TEST_ASSERT_EQUAL_HEX8(kCmdFwVersion, cmds[1]);
  TEST_ASSERT_EQUAL_HEX8(kCmdPlatform, cmds[2]);
  TEST_ASSERT_EQUAL_HEX8(kCmdMcu, cmds[3]);

  // 915,000,000 Hz = 0x3689CAC0 (contains FEND byte 0xC0 -> MUST escape to DB DC!)
  uint8_t wire[32]{};
  const size_t n = encodeU32BeCmd(kCmdFrequency, 915000000U, wire, sizeof(wire));
  TEST_ASSERT_EQUAL_UINT32(8, n);  // FEND + CMD + 3 raw + 2 escaped + FEND
  TEST_ASSERT_EQUAL_HEX8(kFend, wire[0]);
  TEST_ASSERT_EQUAL_HEX8(kCmdFrequency, wire[1]);
  TEST_ASSERT_EQUAL_HEX8(0x36, wire[2]);
  TEST_ASSERT_EQUAL_HEX8(0x89, wire[3]);
  TEST_ASSERT_EQUAL_HEX8(0xCA, wire[4]);
  TEST_ASSERT_EQUAL_HEX8(kFesc, wire[5]);
  TEST_ASSERT_EQUAL_HEX8(kTfend, wire[6]);
  TEST_ASSERT_EQUAL_HEX8(kFend, wire[7]);

  dec.reset();
  bool complete = false;
  for (size_t i = 0; i < n; ++i) {
    if (dec.feedByte(wire[i])) {
      complete = true;
    }
  }
  TEST_ASSERT_TRUE(complete);
  TEST_ASSERT_EQUAL_HEX8(kCmdFrequency, dec.event().cmd);
  TEST_ASSERT_EQUAL_UINT32(4, dec.event().len);
  const uint32_t decodedFreq = (static_cast<uint32_t>(dec.event().data[0]) << 24) |
                               (static_cast<uint32_t>(dec.event().data[1]) << 16) |
                               (static_cast<uint32_t>(dec.event().data[2]) << 8) |
                               static_cast<uint32_t>(dec.event().data[3]);
  TEST_ASSERT_EQUAL_UINT32(915000000U, decodedFreq);
}

void test_bw_snap_preamble_and_signal_metrics() {
  TEST_ASSERT_EQUAL_UINT32(31250U, snapBandwidthHz(31250U));
  TEST_ASSERT_EQUAL_UINT32(62500U, snapBandwidthHz(62500U));
  TEST_ASSERT_EQUAL_UINT32(125000U, snapBandwidthHz(125000U));
  TEST_ASSERT_EQUAL_UINT32(250000U, snapBandwidthHz(250000U));
  TEST_ASSERT_EQUAL_UINT32(500000U, snapBandwidthHz(500000U));
  TEST_ASSERT_EQUAL_UINT32(7800U, snapBandwidthHz(7800U));

  // Minimum preamble is 18 symbols (SF8/125kHz -> symbol time 2.048ms -> ceil(24/2.048)=12 -> 18)
  TEST_ASSERT_EQUAL_UINT16(18U, computePreambleSymbols(125000U, 8U, 5U));
  // SF7/500kHz -> 21.875 kbps (<= 30kbps) -> target 24ms, symbol time 0.256ms -> ceil(24/0.256)=94
  TEST_ASSERT_EQUAL_UINT16(94U, computePreambleSymbols(500000U, 7U, 5U));
  // SF6/500kHz -> 37.5 kbps (> 30kbps fast-rate) -> target 6ms, symbol time 0.128ms -> ceil(6/0.128)=47
  TEST_ASSERT_EQUAL_UINT16(47U, computePreambleSymbols(500000U, 6U, 5U));

  // RSSI wire byte = rssi + 157
  TEST_ASSERT_EQUAL_UINT8(67U, encodeRssiByte(-90.0f));
  TEST_ASSERT_EQUAL_UINT8(0U, encodeRssiByte(-180.0f));

  // SNR wire byte = signed int8(snr * 4)
  TEST_ASSERT_EQUAL_INT8(36, static_cast<int8_t>(encodeSnrByte(9.0f)));
  TEST_ASSERT_EQUAL_INT8(-42, static_cast<int8_t>(encodeSnrByte(-10.5f)));

  // Version >= 1.52 required by RNodeInterface.py
  uint8_t verWire[16]{};
  const size_t vn = encodeFwVersion(verWire, sizeof(verWire));
  TEST_ASSERT_EQUAL_UINT32(5, vn);
  TEST_ASSERT_EQUAL_UINT8(kFwVersionMajor, verWire[2]);
  TEST_ASSERT_EQUAL_UINT8(kFwVersionMinor, verWire[3]);
  TEST_ASSERT_TRUE(verWire[2] > 1 || (verWire[2] == 1 && verWire[3] >= 52));
}

void test_air_single_and_508_byte_split_packet_roundtrip() {
  // 1. Single packet (100 bytes <= 254)
  uint8_t small[100]{};
  for (size_t i = 0; i < sizeof(small); ++i) small[i] = static_cast<uint8_t>(i ^ 0x5AU);

  AirSplitFrames split{};
  TEST_ASSERT_TRUE(buildAirFrames(small, sizeof(small), 0x0A, false, split));
  TEST_ASSERT_EQUAL_UINT8(1, split.partCount);
  TEST_ASSERT_EQUAL_UINT8(101, split.part1Len);
  TEST_ASSERT_EQUAL_HEX8(0xA0, split.part1[0]);  // seq=0xA, split=0

  AirReassembler reasm;
  TEST_ASSERT_TRUE(reasm.feedAirPacket(split.part1, split.part1Len, -84.0f, 8.5f, false));
  TEST_ASSERT_EQUAL_UINT32(sizeof(small), reasm.payloadLen());
  TEST_ASSERT_EQUAL_MEMORY(small, reasm.payload(), sizeof(small));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, -84.0f, reasm.rssiDbm());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 8.5f, reasm.snrDb());

  // 2. Full 508-byte Reticulum MTU -> splits into 255 + 255 air frames with matching seq & FLAG_SPLIT
  uint8_t big[kMtu]{};
  for (size_t i = 0; i < sizeof(big); ++i) big[i] = static_cast<uint8_t>((i * 7U + 3U) & 0xFFU);

  TEST_ASSERT_TRUE(buildAirFrames(big, sizeof(big), 0x07, false, split));
  TEST_ASSERT_EQUAL_UINT8(2, split.partCount);
  TEST_ASSERT_EQUAL_UINT8(255, split.part1Len);
  TEST_ASSERT_EQUAL_UINT8(255, split.part2Len);
  TEST_ASSERT_EQUAL_HEX8(0x71, split.part1[0]);  // seq=0x7, FLAG_SPLIT=1
  TEST_ASSERT_EQUAL_HEX8(0x71, split.part2[0]);

  TEST_ASSERT_FALSE(reasm.feedAirPacket(split.part1, split.part1Len, -92.0f, 6.0f, false));
  TEST_ASSERT_TRUE(reasm.feedAirPacket(split.part2, split.part2Len, -88.0f, 4.0f, false));
  TEST_ASSERT_EQUAL_UINT32(kMtu, reasm.payloadLen());
  TEST_ASSERT_EQUAL_MEMORY(big, reasm.payload(), kMtu);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, -90.0f, reasm.rssiDbm());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 5.0f, reasm.snrDb());

  // 3. Mismatched split seq recovers cleanly without corrupting buffer
  AirSplitFrames split2{};
  TEST_ASSERT_TRUE(buildAirFrames(big, 300, 0x03, false, split2));
  TEST_ASSERT_FALSE(reasm.feedAirPacket(split.part1, split.part1Len, -95.0f, 2.0f, false));
  TEST_ASSERT_FALSE(reasm.feedAirPacket(split2.part1, split2.part1Len, -80.0f, 9.0f, false));
  TEST_ASSERT_TRUE(reasm.feedAirPacket(split2.part2, split2.part2Len, -82.0f, 7.0f, false));
  TEST_ASSERT_EQUAL_UINT32(300, reasm.payloadLen());
  TEST_ASSERT_EQUAL_MEMORY(big, reasm.payload(), 300);

  // 4. Promiscuous mode passes raw bytes untouched
  const uint8_t rawFrame[] = {0xDE, 0xAD, 0xBE, 0xEF};
  TEST_ASSERT_TRUE(buildAirFrames(rawFrame, sizeof(rawFrame), 0x01, true, split));
  TEST_ASSERT_EQUAL_UINT8(1, split.partCount);
  TEST_ASSERT_EQUAL_UINT8(4, split.part1Len);
  TEST_ASSERT_TRUE(reasm.feedAirPacket(split.part1, split.part1Len, -70.0f, 10.0f, true));
  TEST_ASSERT_EQUAL_UINT32(4, reasm.payloadLen());
  TEST_ASSERT_EQUAL_MEMORY(rawFrame, reasm.payload(), 4);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_kiss_escaping_and_packed_detect_handshake);
  RUN_TEST(test_bw_snap_preamble_and_signal_metrics);
  RUN_TEST(test_air_single_and_508_byte_split_packet_roundtrip);
  return UNITY_END();
}
