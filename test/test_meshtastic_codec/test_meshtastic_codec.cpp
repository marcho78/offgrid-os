#include <unity.h>
#include <cstring>

#include "lily/core/meshtastic_codec.hpp"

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

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_meshtastic_channel_hashes_and_psk_expansion);
  RUN_TEST(test_meshtastic_channel_text_nodeinfo_ack_roundtrip);
  RUN_TEST(test_meshtastic_2_5_pki_dm_roundtrip_and_tamper_rejection);
  RUN_TEST(test_meshtastic_wrong_key_and_corrupt_packets_rejected);
  RUN_TEST(test_meshtastic_position_roundtrip);
  RUN_TEST(test_meshtastic_default_preset_hash_fallback);
  return UNITY_END();
}
