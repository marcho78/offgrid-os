#include <unity.h>

#include <cstring>
#include "lily/core/crypto_primitives.hpp"
#include "lily/core/curve25519.hpp"
#include "lily/core/meshcore_codec.hpp"
#include "lily/core/repeater_engine.hpp"

using namespace lily::core;
using namespace lily::core::meshcore;

void setUp() {}
void tearDown() {}

void test_public_and_hashtag_kdf_and_hashes() {
  // #public fixed key -> hash byte 0x11
  TEST_ASSERT_EQUAL_HEX8(0x11, computeChannelHash(kPublicKey));

  // #test official MeshCore KDF vector: SHA-256("#test")[0..15] = 9cd8fcf22a47333b591d96a2b848b73f
  uint8_t testKey[16]{};
  char norm[24]{};
  TEST_ASSERT_TRUE(deriveHashtagKey("#Test", testKey, norm, sizeof(norm)));
  TEST_ASSERT_EQUAL_STRING("#test", norm);
  uint8_t expected[16]{};
  TEST_ASSERT_EQUAL_UINT(16, crypto::hexDecode("9cd8fcf22a47333b591d96a2b848b73f", expected, 16));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, testKey, 16);

  // Leading # optional and case-insensitive
  uint8_t testKey2[16]{};
  char norm2[24]{};
  TEST_ASSERT_TRUE(deriveHashtagKey("TEST", testKey2, norm2, sizeof(norm2)));
  TEST_ASSERT_EQUAL_STRING("#test", norm2);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(testKey, testKey2, 16);

  // Known hashtag hint matcher
  char suggested[24]{};
  TEST_ASSERT_TRUE(matchKnownHashtagHash(0x11, suggested, sizeof(suggested)));
  TEST_ASSERT_EQUAL_STRING("#public", suggested);

  const uint8_t testHash = computeChannelHash(testKey);
  TEST_ASSERT_TRUE(matchKnownHashtagHash(testHash, suggested, sizeof(suggested)));
  TEST_ASSERT_EQUAL_STRING("#test", suggested);
}

void test_frame_parsing_with_transport_codes_and_multibyte_paths() {
  // Build a v1.14+ TransportFlood packet with 2-byte hop hashes (2 hops -> 4 path bytes)
  uint8_t wire[32]{};
  // route=0 (TransportFlood), payloadType=5 (GrpTxt), ver=0 => (5 << 2) | 0 = 0x14
  wire[0] = static_cast<uint8_t>((static_cast<uint8_t>(PayloadType::GrpTxt) << 2) |
                                 static_cast<uint8_t>(RouteType::TransportFlood));
  // 4-byte transport codes
  wire[1] = 0x11;
  wire[2] = 0x22;
  wire[3] = 0x33;
  wire[4] = 0x44;
  // path_len: hashSizeCode=1 (2 bytes/hop -> 0x40) | hopCount=2 => 0x42
  wire[5] = 0x42;
  // 4 bytes of path (2 hops * 2 bytes)
  wire[6] = 0xAA;
  wire[7] = 0xBB;
  wire[8] = 0xCC;
  wire[9] = 0xDD;
  // 5 bytes of payload
  wire[10] = 0x01;
  wire[11] = 0x02;
  wire[12] = 0x03;
  wire[13] = 0x04;
  wire[14] = 0x05;

  FrameView fv{};
  TEST_ASSERT_TRUE(parseFrame(wire, 15, fv));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(RouteType::TransportFlood),
                          static_cast<uint8_t>(fv.routeType));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PayloadType::GrpTxt),
                          static_cast<uint8_t>(fv.payloadType));
  TEST_ASSERT_EQUAL_UINT8(2, fv.hopCount);
  TEST_ASSERT_EQUAL_UINT8(2, fv.pathHashSize);
  TEST_ASSERT_EQUAL_UINT(4, fv.pathByteLen);
  TEST_ASSERT_EQUAL_UINT(5, fv.payloadLen);
  TEST_ASSERT_EQUAL_HEX8(0x01, fv.payload[0]);
  TEST_ASSERT_EQUAL_HEX8(0x05, fv.payload[4]);

  // Truncated path rejected
  TEST_ASSERT_FALSE(parseFrame(wire, 9, fv));
}

void test_grp_txt_encrypt_decrypt_and_mac_tamper_rejection() {
  MeshChannel channels[2]{};
  channels[0].id = 1;
  channels[0].protocol = MeshProtocol::MeshCore;
  std::strcpy(channels[0].name, "#public");
  std::memcpy(channels[0].psk, kPublicKey, 16);
  channels[0].pskLen = 16;
  channels[0].hashByte = computeChannelHash(kPublicKey);

  channels[1].id = 2;
  channels[1].protocol = MeshProtocol::MeshCore;
  deriveHashtagKey("#socal", channels[1].psk, channels[1].name, sizeof(channels[1].name));
  channels[1].pskLen = 16;
  channels[1].hashByte = computeChannelHash(channels[1].psk);

  uint8_t wire[255]{};
  const size_t wireLen = encodeGrpTxtPacket(channels[1], 1733900123U, "LilyNode",
                                            "Hello SoCal MeshCore!", wire, sizeof(wire));
  TEST_ASSERT_GREATER_THAN_UINT(20, wireLen);

  DecodedPacket dec{};
  TEST_ASSERT_TRUE(decodePacket(wire, wireLen, nullptr, nullptr, nullptr, 0, channels, 2, dec));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PayloadType::GrpTxt),
                          static_cast<uint8_t>(dec.payloadType));
  TEST_ASSERT_TRUE(dec.decrypted);
  TEST_ASSERT_EQUAL_UINT8(2, dec.matchedChannelId);
  TEST_ASSERT_EQUAL_UINT32(1733900123U, dec.timestampSec);
  TEST_ASSERT_EQUAL_STRING("LilyNode", dec.senderName);
  TEST_ASSERT_EQUAL_STRING("Hello SoCal MeshCore!", dec.text);

  // Tamper ciphertext byte -> HMAC-SHA256 2-byte MAC must reject!
  wire[wireLen - 1] ^= 0x01;
  DecodedPacket bad{};
  TEST_ASSERT_FALSE(decodePacket(wire, wireLen, nullptr, nullptr, nullptr, 0, channels, 2, bad));

  // Restore ciphertext, tamper MAC byte -> must reject!
  wire[wireLen - 1] ^= 0x01;
  wire[3] ^= 0x80;
  TEST_ASSERT_FALSE(decodePacket(wire, wireLen, nullptr, nullptr, nullptr, 0, channels, 2, bad));
}

void test_advert_ed25519_sign_verify_roles_and_tamper_rejection() {
  uint8_t seed[32];
  for (size_t i = 0; i < 32; ++i) seed[i] = static_cast<uint8_t>(0x30 + i);
  uint8_t pub[32]{};
  uint8_t scalar[32]{};
  crypto::ed25519KeypairFromSeed(seed, pub, scalar);

  uint8_t wire[255]{};
  const size_t n = encodeAdvertPacket(seed, pub, 1733900555U, NodeRole::RoomServer,
                                      "SoCal-Room", true, 340522300, -1182436800, wire,
                                      sizeof(wire));
  TEST_ASSERT_GREATER_THAN_UINT(110, n);

  DecodedPacket dec{};
  TEST_ASSERT_TRUE(decodePacket(wire, n, nullptr, nullptr, nullptr, 0, nullptr, 0, dec));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PayloadType::Advert),
                          static_cast<uint8_t>(dec.payloadType));
  TEST_ASSERT_TRUE(dec.signatureValid);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(pub, dec.advertPubKey, 32);
  TEST_ASSERT_EQUAL_UINT32(1733900555U, dec.timestampSec);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(NodeRole::RoomServer),
                          static_cast<uint8_t>(dec.advertRole));
  TEST_ASSERT_EQUAL_STRING("SoCal-Room", dec.advertName);
  TEST_ASSERT_TRUE(dec.hasPosition);
  TEST_ASSERT_INT32_WITHIN(10, 340522300, dec.latE7);
  TEST_ASSERT_INT32_WITHIN(10, -1182436800, dec.lonE7);

  // Tamper node name -> Ed25519 signature verification must reject!
  wire[n - 1] ^= 0x01;
  DecodedPacket bad{};
  TEST_ASSERT_FALSE(decodePacket(wire, n, nullptr, nullptr, nullptr, 0, nullptr, 0, bad));
}

void test_txt_msg_x25519_dm_and_ack_roundtrip() {
  uint8_t aliceSeed[32], bobSeed[32];
  for (size_t i = 0; i < 32; ++i) {
    aliceSeed[i] = static_cast<uint8_t>(0x11 + i);
    bobSeed[i] = static_cast<uint8_t>(0xA0 + i);
  }
  uint8_t alicePub[32]{}, aliceScalar[32]{};
  uint8_t bobPub[32]{}, bobScalar[32]{};
  crypto::ed25519KeypairFromSeed(aliceSeed, alicePub, aliceScalar);
  crypto::ed25519KeypairFromSeed(bobSeed, bobPub, bobScalar);

  MeshPeer bobPeers[1]{};
  bobPeers[0].protocol = MeshProtocol::MeshCore;
  bobPeers[0].nodeId = pubKeyToNodeId(alicePub);
  std::memcpy(bobPeers[0].pubKey, alicePub, 32);
  bobPeers[0].hasPubKey = true;
  bobPeers[0].pubHash = alicePub[0];
  std::strcpy(bobPeers[0].longName, "Alice");

  uint8_t wire[255]{};
  uint32_t expectedAck = 0;
  const size_t n = encodeTxtMsgPacket(aliceScalar, alicePub, bobPub, 1733900999U, 0,
                                      "Meet at ridge!", wire, sizeof(wire), &expectedAck);
  TEST_ASSERT_GREATER_THAN_UINT(20, n);
  TEST_ASSERT_NOT_EQUAL_UINT32(0, expectedAck);

  DecodedPacket dec{};
  TEST_ASSERT_TRUE(decodePacket(wire, n, bobScalar, bobPub, bobPeers, 1, nullptr, 0, dec));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PayloadType::TxtMsg),
                          static_cast<uint8_t>(dec.payloadType));
  TEST_ASSERT_TRUE(dec.decrypted);
  TEST_ASSERT_EQUAL_UINT32(bobPeers[0].nodeId, dec.senderNodeId);
  TEST_ASSERT_EQUAL_UINT32(1733900999U, dec.timestampSec);
  TEST_ASSERT_EQUAL_STRING("Meet at ridge!", dec.text);
  TEST_ASSERT_EQUAL_UINT32(expectedAck, dec.expectedAckHash);

  // Encode & decode ACK packet
  uint8_t ackWire[32]{};
  const size_t ackLen = encodeAckPacket(dec.expectedAckHash, ackWire, sizeof(ackWire));
  TEST_ASSERT_EQUAL_UINT(6, ackLen);
  DecodedPacket ackDec{};
  TEST_ASSERT_TRUE(decodePacket(ackWire, ackLen, aliceScalar, alicePub, nullptr, 0, nullptr, 0,
                                ackDec));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PayloadType::Ack),
                          static_cast<uint8_t>(ackDec.payloadType));
  TEST_ASSERT_EQUAL_UINT32(expectedAck, ackDec.ackHash);
}

void test_mac_verified_hashtag_discovery_and_collision_rejection() {
  // Genuine #losangeles GRP_TXT packet must be cryptographically identified via HMAC
  MeshChannel ch{};
  ch.protocol = MeshProtocol::MeshCore;
  ch.pskLen = 16;
  TEST_ASSERT_TRUE(deriveHashtagKey("#losangeles", ch.psk, ch.name, sizeof(ch.name)));
  ch.hashByte = computeChannelHash(ch.psk);
  uint8_t wire[255]{};
  const size_t n =
      encodeGrpTxtPacket(ch, 1733901111U, "Alice", "Hello LA mesh!", wire, sizeof(wire));
  TEST_ASSERT_GREATER_THAN_UINT(20, n);

  FrameView fv{};
  TEST_ASSERT_TRUE(parseFrame(wire, n, fv));
  char matched[24]{};
  TEST_ASSERT_TRUE(matchKnownHashtagPacket(fv.payload, fv.payloadLen, matched, sizeof(matched)));
  TEST_ASSERT_EQUAL_STRING("#losangeles", matched);

  // Tamper 1 MAC byte (simulates a private channel colliding on the same 1-byte hash!) -> MUST reject
  uint8_t forged[255]{};
  std::memcpy(forged, wire, n);
  FrameView ffv{};
  TEST_ASSERT_TRUE(parseFrame(forged, n, ffv));
  const size_t macOffset = static_cast<size_t>(ffv.payload - forged) + 1U;
  forged[macOffset] ^= 0xFFU;
  TEST_ASSERT_TRUE(parseFrame(forged, n, ffv));
  TEST_ASSERT_FALSE(matchKnownHashtagPacket(ffv.payload, ffv.payloadLen, matched, sizeof(matched)));
}

void test_meshcore_trace_packet_roundtrip_with_repeater_snr() {
  uint8_t repPub[32]{};
  repPub[0] = 0xEE;
  uint8_t pathHashes[1] = {0xEE};
  uint8_t reqWire[64]{};
  const size_t reqLen = encodeTracePacket(0xCAFEBABEU, 0x12345678U, pathHashes, 1, reqWire, sizeof(reqWire));
  TEST_ASSERT_EQUAL_UINT(12, reqLen);

  // Repeater appends its RX SNR (+6.5 dB -> Q4 = 26) and increments hop count
  uint8_t repWire[64]{};
  size_t repLen = 0;
  uint64_t dedupKey = 0;
  const auto decision = repeater::prepareMeshCoreRelay(
      reqWire, reqLen, repPub, 6.5f, 16, repWire, sizeof(repWire), repLen, dedupKey);
  TEST_ASSERT_EQUAL(repeater::RelayDecision::RelayDirect, decision);
  TEST_ASSERT_EQUAL_UINT(13, repLen);

  uint32_t outTag = 0, outAuth = 0;
  uint8_t outHashes[8]{};
  size_t outHashCount = 0;
  int8_t outSnr[8]{};
  size_t outSnrCount = 0;
  TEST_ASSERT_TRUE(decodeTracePacket(repWire, repLen, outTag, outAuth, outHashes, outHashCount,
                                     outSnr, outSnrCount));
  TEST_ASSERT_EQUAL_UINT32(0xCAFEBABEU, outTag);
  TEST_ASSERT_EQUAL_UINT32(0x12345678U, outAuth);
  TEST_ASSERT_EQUAL_UINT(1, outHashCount);
  TEST_ASSERT_EQUAL_HEX8(0xEE, outHashes[0]);
  TEST_ASSERT_EQUAL_UINT(1, outSnrCount);
  TEST_ASSERT_EQUAL_INT8(26, outSnr[0]);  // 26 / 4.0 = +6.5 dB
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(test_public_and_hashtag_kdf_and_hashes);
  RUN_TEST(test_frame_parsing_with_transport_codes_and_multibyte_paths);
  RUN_TEST(test_grp_txt_encrypt_decrypt_and_mac_tamper_rejection);
  RUN_TEST(test_advert_ed25519_sign_verify_roles_and_tamper_rejection);
  RUN_TEST(test_txt_msg_x25519_dm_and_ack_roundtrip);
  RUN_TEST(test_mac_verified_hashtag_discovery_and_collision_rejection);
  RUN_TEST(test_meshcore_trace_packet_roundtrip_with_repeater_snr);
  return UNITY_END();
}
