#include <unity.h>
#include <cstring>

#include "lily/core/meshtastic_codec.hpp"
#include "lily/core/meshtastic_url.hpp"

using namespace lily::core;
using namespace lily::core::meshtastic;

void test_meshtastic_channel_hashes_and_psk_expansion() {
  const uint8_t aq = 0x01;
  uint8_t key[32]{};
  uint8_t keyLen = 0;
  expandPsk(&aq, 1, key, keyLen);
  TEST_ASSERT_EQUAL_UINT8(16, keyLen);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(kDefaultPsk, key, 16);

  // Official Meshtastic channel hashes with default AQ== key
  TEST_ASSERT_EQUAL_HEX8(0x08, computeChannelHash("LongFast", key, keyLen));
  TEST_ASSERT_EQUAL_HEX8(0x76, computeChannelHash("LongTurbo", key, keyLen));
  TEST_ASSERT_EQUAL_HEX8(0x70, computeChannelHash("ShortFast", key, keyLen));

  // Shorthand 0x02 bumps last byte from 0x01 -> 0x02
  const uint8_t sh2 = 0x02;
  expandPsk(&sh2, 1, key, keyLen);
  TEST_ASSERT_EQUAL_UINT8(16, keyLen);
  TEST_ASSERT_EQUAL_HEX8(0x02, key[15]);
}

void test_meshtastic_channel_text_nodeinfo_ack_roundtrip() {
  MeshChannel ch{};
  ch.id = 0;
  ch.protocol = MeshProtocol::Meshtastic;
  std::strcpy(ch.name, "LongTurbo");
  const uint8_t aq = 0x01;
  expandPsk(&aq, 1, ch.psk, ch.pskLen);
  ch.hashByte = computeChannelHash(ch.name, ch.psk, ch.pskLen);
  TEST_ASSERT_EQUAL_HEX8(0x76, ch.hashByte);

  // 1. Text Message roundtrip
  uint8_t wire[255]{};
  const size_t n =
      encodeTextPacket(0xAABBCCDD, kBroadcastAddr, 0x12345678, ch, "Hello SoCal Mesh!", true, wire,
                       sizeof(wire));
  TEST_ASSERT_TRUE(n > kHeaderSize);

  DecodedPacket dec{};
  TEST_ASSERT_TRUE(decodePacket(wire, n, 0x11223344, nullptr, nullptr, 0, &ch, 1, dec));
  TEST_ASSERT_TRUE(dec.decrypted);
  TEST_ASSERT_FALSE(dec.pkiEncrypted);
  TEST_ASSERT_EQUAL_UINT32(0xAABBCCDD, dec.header.from);
  TEST_ASSERT_EQUAL_UINT32(kBroadcastAddr, dec.header.to);
  TEST_ASSERT_EQUAL_UINT32(0x12345678, dec.header.id);
  TEST_ASSERT_TRUE(dec.header.wantAck);
  TEST_ASSERT_EQUAL_UINT8(3, dec.header.hopLimit);
  TEST_ASSERT_EQUAL_UINT8(3, dec.header.hopStart);
  TEST_ASSERT_EQUAL(PortNum::TextMessage, dec.port);
  TEST_ASSERT_EQUAL_STRING("Hello SoCal Mesh!", dec.text);
  TEST_ASSERT_EQUAL_UINT32(kBitfieldOkToMqtt, dec.bitfield);

  // 1b. Text Message with OK to MQTT disabled (bitfield == 0)
  const size_t nNoMqtt =
      encodeTextPacket(0xAABBCCDD, kBroadcastAddr, 0x1234567A, ch, "LoRa only", false, wire,
                       sizeof(wire), 0U);
  TEST_ASSERT_TRUE(nNoMqtt > kHeaderSize);
  TEST_ASSERT_TRUE(decodePacket(wire, nNoMqtt, 0x11223344, nullptr, nullptr, 0, &ch, 1, dec));
  TEST_ASSERT_EQUAL_STRING("LoRa only", dec.text);
  TEST_ASSERT_EQUAL_UINT32(0U, dec.bitfield);

  // 1c. Text Message threaded reply (Data.reply_id = field 7, fixed32)
  const size_t nReply = encodeTextPacket(0xAABBCCDD, kBroadcastAddr, 0x1234567B, ch,
                                         "Copy that!", true, wire, sizeof(wire),
                                         kBitfieldOkToMqtt, 0xDEADBEEFU);
  TEST_ASSERT_TRUE(nReply > kHeaderSize);
  TEST_ASSERT_TRUE(decodePacket(wire, nReply, 0x11223344, nullptr, nullptr, 0, &ch, 1, dec));
  TEST_ASSERT_EQUAL_STRING("Copy that!", dec.text);
  TEST_ASSERT_EQUAL_UINT32(0xDEADBEEFU, dec.replyId);

  // 2. NodeInfo roundtrip (with X25519 public key)
  uint8_t priv[32]{0x11, 0x22, 0x33}, pub[32]{};
  crypto::x25519PublicFromPrivate(pub, priv);
  const size_t nNode = encodeNodeInfoPacket(0xAABBCCDD, 0x12345679, ch, "LilyOS TDeck", "LILY", pub,
                                            wire, sizeof(wire));
  TEST_ASSERT_TRUE(nNode > kHeaderSize);
  TEST_ASSERT_TRUE(decodePacket(wire, nNode, 0x11223344, nullptr, nullptr, 0, &ch, 1, dec));
  TEST_ASSERT_EQUAL(PortNum::NodeInfo, dec.port);
  TEST_ASSERT_EQUAL_STRING("!aabbccdd", dec.userId);
  TEST_ASSERT_EQUAL_STRING("LilyOS TDeck", dec.longName);
  TEST_ASSERT_EQUAL_STRING("LILY", dec.shortName);
  TEST_ASSERT_TRUE(dec.hasPublicKey);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(pub, dec.publicKey, 32);
  TEST_ASSERT_EQUAL_UINT32(kBitfieldOkToMqtt, dec.bitfield);

  // 3. Routing ACK roundtrip
  const size_t nAck =
      encodeAckPacket(0x11223344, 0xAABBCCDD, 0x99887766, 0x12345678, ch, wire, sizeof(wire));
  TEST_ASSERT_TRUE(nAck > kHeaderSize);
  TEST_ASSERT_TRUE(decodePacket(wire, nAck, 0xAABBCCDD, nullptr, nullptr, 0, &ch, 1, dec));
  TEST_ASSERT_EQUAL(PortNum::Routing, dec.port);
  TEST_ASSERT_EQUAL_UINT32(0x12345678, dec.requestId);
  TEST_ASSERT_EQUAL_UINT32(0, dec.routingError);
  TEST_ASSERT_EQUAL_UINT32(kBitfieldOkToMqtt, dec.bitfield);
}

void test_meshtastic_2_5_pki_dm_roundtrip_and_tamper_rejection() {
  uint8_t alicePriv[32]{}, alicePub[32]{}, bobPriv[32]{}, bobPub[32]{};
  crypto::hexDecode("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", alicePriv, 32);
  crypto::hexDecode("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", bobPriv, 32);
  crypto::x25519PublicFromPrivate(alicePub, alicePriv);
  crypto::x25519PublicFromPrivate(bobPub, bobPriv);

  MeshPeer bobKnowsAlice{};
  bobKnowsAlice.protocol = MeshProtocol::Meshtastic;
  bobKnowsAlice.nodeId = 0x10101010;
  std::memcpy(bobKnowsAlice.pubKey, alicePub, 32);
  bobKnowsAlice.hasPubKey = true;

  uint8_t wire[255]{};
  const size_t n = encodePkiTextPacket(0x10101010, 0x20202020, 0x55667788, 0xDEADBEEF, alicePriv,
                                       bobPub, "Private PKI DM!", true, wire, sizeof(wire));
  TEST_ASSERT_TRUE(n > kHeaderSize + kPkiOverhead);
  TEST_ASSERT_EQUAL_HEX8(0x00, wire[13]);  // channel == 0 signals PKI

  DecodedPacket dec{};
  TEST_ASSERT_TRUE(
      decodePacket(wire, n, 0x20202020, bobPriv, &bobKnowsAlice, 1, nullptr, 0, dec));
  TEST_ASSERT_TRUE(dec.decrypted);
  TEST_ASSERT_TRUE(dec.pkiEncrypted);
  TEST_ASSERT_EQUAL(PortNum::TextMessage, dec.port);
  TEST_ASSERT_EQUAL_STRING("Private PKI DM!", dec.text);
  TEST_ASSERT_EQUAL_UINT32(kBitfieldOkToMqtt, dec.bitfield);
  TEST_ASSERT_EQUAL_UINT32(0U, dec.replyId);

  // PKI DM with native Meshtastic reply_id
  const size_t nPkiReply =
      encodePkiTextPacket(0x10101010, 0x20202020, 0x55667789, 0xCAFEBABE, alicePriv, bobPub,
                          "Got it!", true, wire, sizeof(wire), kBitfieldOkToMqtt, 0x55667788U);
  TEST_ASSERT_TRUE(nPkiReply > kHeaderSize + kPkiOverhead);
  TEST_ASSERT_TRUE(
      decodePacket(wire, nPkiReply, 0x20202020, bobPriv, &bobKnowsAlice, 1, nullptr, 0, dec));
  TEST_ASSERT_TRUE(dec.pkiEncrypted);
  TEST_ASSERT_EQUAL_STRING("Got it!", dec.text);
  TEST_ASSERT_EQUAL_UINT32(0x55667788U, dec.replyId);

  // Tampering with ciphertext must fail AES-256-CCM auth tag verification
  wire[kHeaderSize + 1] ^= 0x04U;
  TEST_ASSERT_FALSE(
      decodePacket(wire, n, 0x20202020, bobPriv, &bobKnowsAlice, 1, nullptr, 0, dec));
}

void test_meshtastic_wrong_key_and_corrupt_packets_rejected() {
  MeshChannel ch1{}, ch2{};
  ch1.protocol = MeshProtocol::Meshtastic;
  ch2.protocol = MeshProtocol::Meshtastic;
  std::strcpy(ch1.name, "Secret");
  std::strcpy(ch2.name, "Secret");
  ch1.pskLen = 16;
  ch2.pskLen = 16;
  std::memset(ch1.psk, 0xAA, 16);
  std::memset(ch2.psk, 0xBB, 16);
  // Deliberately force identical channel hash to verify protobuf validation rejects wrong-key garbage
  ch1.hashByte = 0x42;
  ch2.hashByte = 0x42;

  uint8_t wire[255]{};
  const size_t n =
      encodeTextPacket(0x01020304, kBroadcastAddr, 0x05060708, ch1, "Encrypted payload", false, wire,
                       sizeof(wire));
  TEST_ASSERT_TRUE(n > kHeaderSize);

  DecodedPacket dec{};
  TEST_ASSERT_FALSE(decodePacket(wire, n, 0x99999999, nullptr, nullptr, 0, &ch2, 1, dec));
  TEST_ASSERT_FALSE(decodePacket(wire, 10, 0x99999999, nullptr, nullptr, 0, &ch1, 1, dec));
}

void test_meshtastic_position_roundtrip() {
  MeshChannel ch{};
  ch.id = 0;
  ch.protocol = MeshProtocol::Meshtastic;
  std::strcpy(ch.name, "LongTurbo");
  const uint8_t aq = 0x01;
  expandPsk(&aq, 1, ch.psk, ch.pskLen);
  ch.hashByte = computeChannelHash(ch.name, ch.psk, ch.pskLen);

  uint8_t wire[255]{};
  const size_t n = encodePositionPacket(0x11223344, 0x55667788, ch, 340522300, -1182436800, 95,
                                        1797013447U, wire, sizeof(wire));
  TEST_ASSERT_GREATER_THAN_UINT(kHeaderSize, n);

  DecodedPacket dec{};
  TEST_ASSERT_TRUE(decodePacket(wire, n, 0x99999999, nullptr, nullptr, 0, &ch, 1, dec));
  TEST_ASSERT_EQUAL(PortNum::Position, dec.port);
  TEST_ASSERT_TRUE(dec.hasPosition);
  TEST_ASSERT_EQUAL_INT32(340522300, dec.latE7);
  TEST_ASSERT_EQUAL_INT32(-1182436800, dec.lonE7);
  TEST_ASSERT_EQUAL_INT32(95, dec.altMeters);
  TEST_ASSERT_EQUAL_UINT32(1797013447U, dec.posTimeSec);
  TEST_ASSERT_EQUAL_UINT32(kBitfieldOkToMqtt, dec.bitfield);
}

void test_meshtastic_default_preset_hash_fallback() {
  // Sender transmits on "LongFast" (0x08) with default AQ== key, while receiver only has "LongTurbo" (0x76)
  MeshChannel senderCh{};
  senderCh.id = 0;
  senderCh.protocol = MeshProtocol::Meshtastic;
  std::strcpy(senderCh.name, "LongFast");
  const uint8_t aq = 0x01;
  expandPsk(&aq, 1, senderCh.psk, senderCh.pskLen);
  senderCh.hashByte = computeChannelHash(senderCh.name, senderCh.psk, senderCh.pskLen);

  MeshChannel receiverCh{};
  receiverCh.id = 0;
  receiverCh.protocol = MeshProtocol::Meshtastic;
  std::strcpy(receiverCh.name, "LongTurbo");
  expandPsk(&aq, 1, receiverCh.psk, receiverCh.pskLen);
  receiverCh.hashByte = computeChannelHash(receiverCh.name, receiverCh.psk, receiverCh.pskLen);
  TEST_ASSERT_NOT_EQUAL(senderCh.hashByte, receiverCh.hashByte);

  uint8_t wire[255]{};
  const size_t wlen = encodeTextPacket(0x11223344U, kBroadcastAddr, 0xABCDEF01U, senderCh,
                                       "SoCalMesh test", false, wire, sizeof(wire));
  TEST_ASSERT_GREATER_THAN(kHeaderSize, wlen);

  DecodedPacket dec{};
  TEST_ASSERT_TRUE(decodePacket(wire, wlen, 0x55667788U, nullptr, nullptr, 0, &receiverCh, 1, dec));
  TEST_ASSERT_TRUE(dec.decrypted);
  TEST_ASSERT_EQUAL(PortNum::TextMessage, dec.port);
  TEST_ASSERT_EQUAL_STRING("SoCalMesh test", dec.text);
}

void test_meshtastic_traceroute_roundtrip() {
  MeshChannel ch{};
  ch.id = 0;
  ch.protocol = MeshProtocol::Meshtastic;
  std::strcpy(ch.name, "LongFast");
  const uint8_t aq = 0x01;
  expandPsk(&aq, 1, ch.psk, ch.pskLen);
  ch.hashByte = computeChannelHash(ch.name, ch.psk, ch.pskLen);

  // 1. Outgoing Traceroute request (empty RouteDiscovery, wantResponse=true, hopLimit=5)
  uint8_t wire[255]{};
  const size_t nReq = encodeTraceroutePacket(0x11223344U, 0xAABBCCDDU, 0x55AA1234U, 0U, ch,
                                             nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0, true,
                                             wire, sizeof(wire), 5U);
  TEST_ASSERT_GREATER_THAN_UINT(kHeaderSize, nReq);
  DecodedPacket reqDec{};
  TEST_ASSERT_TRUE(decodePacket(wire, nReq, 0xAABBCCDDU, nullptr, nullptr, 0, &ch, 1, reqDec));
  TEST_ASSERT_EQUAL(PortNum::Traceroute, reqDec.port);
  TEST_ASSERT_TRUE(reqDec.wantResponse);
  TEST_ASSERT_EQUAL_UINT8(5, reqDec.header.hopLimit);
  TEST_ASSERT_EQUAL_UINT8(0, reqDec.routeTowardsCount);

  // 2. Traceroute response with intermediate hops & per-hop SNR (Q4)
  const uint32_t fwdHops[2] = {0xDEAD0001U, 0xDEAD0002U};
  const int8_t fwdSnr[3] = {16, -12, 8};  // +4.0 dB, -3.0 dB, +2.0 dB
  const uint32_t backHops[1] = {0xDEAD0002U};
  const int8_t backSnr[2] = {-8, 12};     // -2.0 dB, +3.0 dB
  const size_t nRep = encodeTraceroutePacket(0xAABBCCDDU, 0x11223344U, 0x55AA9999U, 0x55AA1234U, ch,
                                             fwdHops, 2, fwdSnr, 3, backHops, 1, backSnr, 2, false,
                                             wire, sizeof(wire), 5U);
  TEST_ASSERT_GREATER_THAN_UINT(kHeaderSize, nRep);
  DecodedPacket repDec{};
  TEST_ASSERT_TRUE(decodePacket(wire, nRep, 0x11223344U, nullptr, nullptr, 0, &ch, 1, repDec));
  TEST_ASSERT_EQUAL(PortNum::Traceroute, repDec.port);
  TEST_ASSERT_FALSE(repDec.wantResponse);
  TEST_ASSERT_EQUAL_UINT32(0x55AA1234U, repDec.requestId);
  TEST_ASSERT_EQUAL_UINT8(2, repDec.routeTowardsCount);
  TEST_ASSERT_EQUAL_UINT32(0xDEAD0001U, repDec.routeTowards[0]);
  TEST_ASSERT_EQUAL_UINT32(0xDEAD0002U, repDec.routeTowards[1]);
  TEST_ASSERT_EQUAL_UINT8(3, repDec.snrTowardsCount);
  TEST_ASSERT_EQUAL_INT8(16, repDec.snrTowards[0]);
  TEST_ASSERT_EQUAL_INT8(-12, repDec.snrTowards[1]);
  TEST_ASSERT_EQUAL_INT8(8, repDec.snrTowards[2]);
  TEST_ASSERT_EQUAL_UINT8(1, repDec.routeBackCount);
  TEST_ASSERT_EQUAL_UINT32(0xDEAD0002U, repDec.routeBack[0]);
  TEST_ASSERT_EQUAL_UINT8(2, repDec.snrBackCount);
  TEST_ASSERT_EQUAL_INT8(-8, repDec.snrBack[0]);
  TEST_ASSERT_EQUAL_INT8(12, repDec.snrBack[1]);
}

void test_meshtastic_channel_url_roundtrip_and_add_mode() {
  MeshChannel chs[2]{};
  chs[0].id = 0;
  chs[0].protocol = MeshProtocol::Meshtastic;
  chs[0].isDefault = true;
  std::strcpy(chs[0].name, "LongTurbo");
  const uint8_t aq = 0x01;
  expandPsk(&aq, 1, chs[0].psk, chs[0].pskLen);
  chs[0].hashByte = computeChannelHash(chs[0].name, chs[0].psk, chs[0].pskLen);

  chs[1].id = 2;
  chs[1].protocol = MeshProtocol::Meshtastic;
  std::strcpy(chs[1].name, "FamilyNet");
  for (size_t i = 0; i < 32; ++i) chs[1].psk[i] = static_cast<uint8_t>(0x40 + i);
  chs[1].pskLen = 32;
  chs[1].hashByte = computeChannelHash(chs[1].name, chs[1].psk, chs[1].pskLen);

  RadioConfig rc = defaultRadioConfig();
  applyPresetToConfig(rc, ModemPresetId::MeshLongTurbo);
  rc.region = RegionId::US;
  rc.channelSlot = 11;
  rc.freqKhz = computeMeshtasticSlotFreqKhz(rc.region, rc.bwHz, rc.channelSlot, "LongTurbo");
  rc.txPowerDbm = 22;

  char url[512]{};
  const size_t n = encodeChannelUrl(chs, 2, rc, false, url, sizeof(url));
  TEST_ASSERT_GREATER_THAN_UINT(32, n);
  TEST_ASSERT_TRUE(std::strncmp(url, "https://meshtastic.org/e/#", 26) == 0);

  ChannelUrlDecoded dec{};
  TEST_ASSERT_TRUE(decodeChannelUrl(url, dec));
  TEST_ASSERT_FALSE(dec.addMode);
  TEST_ASSERT_EQUAL_UINT(2, dec.channelCount);
  TEST_ASSERT_EQUAL_UINT(16, dec.channels[0].pskLen);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(kDefaultPsk, dec.channels[0].psk, 16);
  TEST_ASSERT_EQUAL_STRING("FamilyNet", dec.channels[1].name);
  TEST_ASSERT_EQUAL_UINT(32, dec.channels[1].pskLen);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(chs[1].psk, dec.channels[1].psk, 32);
  TEST_ASSERT_TRUE(dec.hasLora);
  TEST_ASSERT_EQUAL(RegionId::US, dec.region);
  TEST_ASSERT_EQUAL_UINT16(11, dec.channelNum);

  RadioConfig applied = defaultRadioConfig();
  applyUrlLoraToRadioConfig(dec, applied);
  TEST_ASSERT_EQUAL(ModemPresetId::MeshLongTurbo, applied.preset);
  TEST_ASSERT_EQUAL_UINT16(11, applied.channelSlot);
  TEST_ASSERT_EQUAL_UINT32(rc.freqKhz, applied.freqKhz);

  // Add-only URL (?add=true#)
  char addUrl[512]{};
  TEST_ASSERT_GREATER_THAN_UINT(36, encodeChannelUrl(chs, 2, rc, true, addUrl, sizeof(addUrl)));
  TEST_ASSERT_TRUE(std::strncmp(addUrl, "https://meshtastic.org/e/?add=true#", 35) == 0);
  ChannelUrlDecoded decAdd{};
  TEST_ASSERT_TRUE(decodeChannelUrl(addUrl, decAdd));
  TEST_ASSERT_TRUE(decAdd.addMode);
  TEST_ASSERT_EQUAL_UINT(2, decAdd.channelCount);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_meshtastic_channel_hashes_and_psk_expansion);
  RUN_TEST(test_meshtastic_channel_text_nodeinfo_ack_roundtrip);
  RUN_TEST(test_meshtastic_2_5_pki_dm_roundtrip_and_tamper_rejection);
  RUN_TEST(test_meshtastic_wrong_key_and_corrupt_packets_rejected);
  RUN_TEST(test_meshtastic_position_roundtrip);
  RUN_TEST(test_meshtastic_default_preset_hash_fallback);
  RUN_TEST(test_meshtastic_traceroute_roundtrip);
  RUN_TEST(test_meshtastic_channel_url_roundtrip_and_add_mode);
  return UNITY_END();
}
