#include <unity.h>
#include <cstddef>
#include <cstring>

#include "lily/core/mesh_types.hpp"
#include "lily/core/meshtastic_codec.hpp"
#include "lily/core/mqtt_protocol.hpp"

using namespace lily::core;
using namespace lily::core::mqtt;

void test_mqtt_config_sanitize_and_topics() {
  const MqttConfig def = defaultMqttConfig();
  TEST_ASSERT_FALSE(def.enabled);
  TEST_ASSERT_FALSE(def.tlsEnabled);
  TEST_ASSERT_TRUE(def.subscribeEnabled);
  TEST_ASSERT_TRUE(def.uplinkEnabled);
  TEST_ASSERT_FALSE(def.gatewayUplink);
  TEST_ASSERT_EQUAL_UINT16(1883, def.port);
  TEST_ASSERT_EQUAL_STRING("mqtt.socalmesh.org", def.host);
  TEST_ASSERT_EQUAL_STRING("msh/US/CA/socalmesh", def.rootTopic);

  MqttConfig dirty = def;
  dirty.port = 0;
  dirty.tlsEnabled = true;
  std::strcpy(dirty.host, "  broker.example.com  ");
  std::strcpy(dirty.rootTopic, "/msh/US/CA/socalmesh/");
  const MqttConfig clean = sanitizeMqttConfig(dirty);
  TEST_ASSERT_EQUAL_UINT16(8883, clean.port);
  TEST_ASSERT_EQUAL_STRING("broker.example.com", clean.host);
  TEST_ASSERT_EQUAL_STRING("msh/US/CA/socalmesh", clean.rootTopic);

  char topic[96]{};
  formatSubscribeTopic(clean.rootTopic, "SoCalMesh", topic, sizeof(topic));
  TEST_ASSERT_EQUAL_STRING("msh/US/CA/socalmesh/2/e/SoCalMesh/+", topic);
  formatPublishTopic(clean.rootTopic, "LongTurbo", "!20edcf8f", topic, sizeof(topic));
  TEST_ASSERT_EQUAL_STRING("msh/US/CA/socalmesh/2/e/LongTurbo/!20edcf8f", topic);

  // Unknown schema version resets cleanly to defaults
  MqttConfig bad = def;
  bad.schemaVersion = 99;
  bad.enabled = true;
  const MqttConfig reset = sanitizeMqttConfig(bad);
  TEST_ASSERT_FALSE(reset.enabled);
  TEST_ASSERT_EQUAL_UINT16(kMqttConfigSchemaVersion, reset.schemaVersion);
}

void test_mqtt_311_framing_and_stream_parser() {
  uint8_t buf[256]{};
  const size_t nConn = encodeConnect("offgrid-20edcf8f", "meshdev", "large4cats", 60, buf, sizeof(buf));
  TEST_ASSERT_GREATER_THAN_UINT(20U, nConn);
  TEST_ASSERT_EQUAL_HEX8(0x10U, buf[0]);  // CONNECT

  const size_t nSub =
      encodeSubscribe(7U, "msh/US/CA/socalmesh/2/e/LongTurbo/+", 0U, buf, sizeof(buf));
  TEST_ASSERT_GREATER_THAN_UINT(10U, nSub);
  TEST_ASSERT_EQUAL_HEX8(0x82U, buf[0]);  // SUBSCRIBE with required 0010 flags

  // Stream CONNACK + SUBACK + PINGRESP + oversized packet skip + QoS 1 PUBLISH
  MqttStreamParser parser;
  ParsedMqttPacket pkt{};

  const uint8_t connAck[4] = {0x20, 0x02, 0x00, 0x00};
  bool got = false;
  for (uint8_t b : connAck) got = parser.feedByte(b, pkt);
  TEST_ASSERT_TRUE(got);
  TEST_ASSERT_EQUAL(PacketType::ConnAck, pkt.type);
  TEST_ASSERT_EQUAL_UINT8(0U, pkt.connAckCode);

  const uint8_t subAck[5] = {0x90, 0x03, 0x00, 0x07, 0x00};
  for (uint8_t b : subAck) got = parser.feedByte(b, pkt);
  TEST_ASSERT_TRUE(got);
  TEST_ASSERT_EQUAL(PacketType::SubAck, pkt.type);
  TEST_ASSERT_EQUAL_UINT16(7U, pkt.packetId);

  const uint8_t pingResp[2] = {0xD0, 0x00};
  for (uint8_t b : pingResp) got = parser.feedByte(b, pkt);
  TEST_ASSERT_TRUE(got);
  TEST_ASSERT_EQUAL(PacketType::PingResp, pkt.type);

  // Oversized PUBLISH (remLen = 1500 > kBufCap 1024): must skip without desyncing parser
  const uint8_t overHdr[3] = {0x30, static_cast<uint8_t>((1500 & 0x7F) | 0x80),
                              static_cast<uint8_t>(1500 >> 7)};
  for (uint8_t b : overHdr) TEST_ASSERT_FALSE(parser.feedByte(b, pkt));
  for (int i = 0; i < 1500; ++i) TEST_ASSERT_FALSE(parser.feedByte(0x41, pkt));

  // Next QoS 1 PUBLISH immediately after oversized packet must parse cleanly
  const uint8_t qos1Pub[] = {0x32, 0x0B, 0x00, 0x03, 'a', '/', 'b', 0x00, 0x2A, 'H', 'i', '!', '!'};
  got = false;
  for (uint8_t b : qos1Pub) got = parser.feedByte(b, pkt);
  TEST_ASSERT_TRUE(got);
  TEST_ASSERT_EQUAL(PacketType::Publish, pkt.type);
  TEST_ASSERT_EQUAL_UINT8(1U, pkt.qos);
  TEST_ASSERT_EQUAL_UINT16(0x002AU, pkt.packetId);
  TEST_ASSERT_EQUAL_STRING("a/b", pkt.topic);
  TEST_ASSERT_EQUAL_UINT32(4U, pkt.payloadLen);
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(pkt.payload, "Hi!!", 4));
}

void test_meshtastic_service_envelope_roundtrip_over_mqtt() {
  // Build a real encrypted Meshtastic SoCalMesh channel message
  MeshChannel ch{};
  ch.id = 2;
  ch.protocol = MeshProtocol::Meshtastic;
  std::strcpy(ch.name, "SoCalMesh");
  const uint8_t aq = 0x01;
  meshtastic::expandPsk(&aq, 1, ch.psk, ch.pskLen);
  ch.hashByte = meshtastic::computeChannelHash(ch.name, ch.psk, ch.pskLen);

  uint8_t loraWire[255]{};
  const size_t wLen = meshtastic::encodeTextPacket(
      0x20EDCF8FU, meshtastic::kBroadcastAddr, 0xCAFEBABEU, ch, "Testing SoCalMesh MQTT!", true,
      loraWire, sizeof(loraWire), meshtastic::kBitfieldOkToMqtt);
  TEST_ASSERT_GREATER_THAN_UINT(meshtastic::kHeaderSize, wLen);

  // Wrap in Meshtastic ServiceEnvelope protobuf
  uint8_t envBuf[384]{};
  const size_t envLen = encodeServiceEnvelopeFromLoRaWire(
      loraWire, wLen, "SoCalMesh", "!20edcf8f", envBuf, sizeof(envBuf));
  TEST_ASSERT_GREATER_THAN_UINT(20U, envLen);

  // Wrap in MQTT PUBLISH packet and feed byte-by-byte through MqttStreamParser
  uint8_t pubBuf[512]{};
  const size_t pubLen = encodePublish("msh/US/CA/socalmesh/2/e/SoCalMesh/!20edcf8f", envBuf, envLen,
                                      false, pubBuf, sizeof(pubBuf));
  TEST_ASSERT_GREATER_THAN_UINT(envLen + 10U, pubLen);

  MqttStreamParser parser;
  ParsedMqttPacket mqttPkt{};
  bool got = false;
  for (size_t i = 0; i < pubLen; ++i) {
    got = parser.feedByte(pubBuf[i], mqttPkt);
  }
  TEST_ASSERT_TRUE(got);
  TEST_ASSERT_EQUAL(PacketType::Publish, mqttPkt.type);
  TEST_ASSERT_EQUAL_STRING("msh/US/CA/socalmesh/2/e/SoCalMesh/!20edcf8f", mqttPkt.topic);

  // Decode ServiceEnvelope and decrypt inner Meshtastic payload
  ServiceEnvelopeParsed env{};
  TEST_ASSERT_TRUE(parseServiceEnvelope(mqttPkt.payload, mqttPkt.payloadLen, env));
  TEST_ASSERT_TRUE(env.valid);
  TEST_ASSERT_EQUAL_UINT32(0x20EDCF8FU, env.from);
  TEST_ASSERT_EQUAL_UINT32(meshtastic::kBroadcastAddr, env.to);
  TEST_ASSERT_EQUAL_UINT32(0xCAFEBABEU, env.id);
  TEST_ASSERT_EQUAL_UINT8(ch.hashByte, env.channelHash);
  TEST_ASSERT_EQUAL_UINT8(3U, env.hopLimit);
  TEST_ASSERT_EQUAL_UINT8(3U, env.hopStart);
  TEST_ASSERT_TRUE(env.wantAck);
  TEST_ASSERT_TRUE(env.hasEncrypted);
  TEST_ASSERT_EQUAL_STRING("SoCalMesh", env.channelId);
  TEST_ASSERT_EQUAL_STRING("!20edcf8f", env.gatewayId);

  // Reconstruct header + ciphertext and decrypt via meshtastic::decodePacket
  uint8_t rxWire[255]{};
  meshtastic::PacketHeader hdr{};
  hdr.from = env.from;
  hdr.to = env.to;
  hdr.id = env.id;
  hdr.channelHash = env.channelHash;
  hdr.hopLimit = env.hopLimit;
  hdr.hopStart = env.hopStart;
  hdr.wantAck = env.wantAck;
  hdr.viaMqtt = true;
  meshtastic::encodeHeader(hdr, rxWire);
  std::memcpy(rxWire + meshtastic::kHeaderSize, env.encrypted, env.encryptedLen);

  meshtastic::DecodedPacket dec{};
  TEST_ASSERT_TRUE(meshtastic::decodePacket(rxWire, meshtastic::kHeaderSize + env.encryptedLen,
                                            0x11223344U, nullptr, nullptr, 0, &ch, 1, dec));
  TEST_ASSERT_EQUAL(meshtastic::PortNum::TextMessage, dec.port);
  TEST_ASSERT_EQUAL_STRING("Testing SoCalMesh MQTT!", dec.text);
  TEST_ASSERT_EQUAL_UINT32(meshtastic::kBitfieldOkToMqtt, dec.bitfield);
  TEST_ASSERT_TRUE(dec.header.viaMqtt);
}

void test_mesh_message_via_mqtt_uses_padding_slot() {
  // Confirm viaMqtt sits inside the 1-byte padding before peerNodeId (preserves /mesh/messages.bin)
  TEST_ASSERT_EQUAL_UINT32(7U, offsetof(MeshMessage, viaMqtt));
  TEST_ASSERT_EQUAL_UINT32(8U, offsetof(MeshMessage, peerNodeId));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_mqtt_config_sanitize_and_topics);
  RUN_TEST(test_mqtt_311_framing_and_stream_parser);
  RUN_TEST(test_meshtastic_service_envelope_roundtrip_over_mqtt);
  RUN_TEST(test_mesh_message_via_mqtt_uses_padding_slot);
  return UNITY_END();
}
