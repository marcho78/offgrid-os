#include <cstring>
#include <unity.h>
#include "lily/core/repeater_engine.hpp"

using namespace lily::core;
namespace rep = lily::core::repeater;
namespace mc = lily::core::meshcore;
namespace mt = lily::core::meshtastic;

void test_meshcore_flood_relay_1byte_and_2byte_path_hashes() {
  uint8_t myPub[32]{};
  myPub[0] = 0xAA;
  myPub[1] = 0xBB;
  myPub[2] = 0xCC;

  // 1-byte hash Flood GRP_TXT with 1 existing hop (0x11)
  const uint8_t pkt1[] = {
      static_cast<uint8_t>((static_cast<uint8_t>(mc::PayloadType::GrpTxt) << 2) |
                           static_cast<uint8_t>(mc::RouteType::Flood)),
      0x01,  // hashSize=1 (bits 7..6=0), hopCount=1
      0x11,  // hop 0
      0x55, 0xDE, 0xAD, 0xBE, 0xEF,
  };
  uint8_t out[255]{};
  size_t outLen = 0;
  uint64_t key1 = 0;
  const auto d1 = rep::prepareMeshCoreRelay(pkt1, sizeof(pkt1), myPub, -4.0f, 16, out, sizeof(out),
                                            outLen, key1);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(rep::RelayDecision::RelayFlood),
                          static_cast<uint8_t>(d1));
  TEST_ASSERT_EQUAL_UINT32(sizeof(pkt1) + 1U, outLen);
  TEST_ASSERT_EQUAL_UINT8(0x02, out[1]);
  TEST_ASSERT_EQUAL_UINT8(0x11, out[2]);
  TEST_ASSERT_EQUAL_UINT8(0xAA, out[3]);
  TEST_ASSERT_EQUAL_UINT8(0x55, out[4]);

  // Same payload arriving via a DIFFERENT path produces identical dedup key
  const uint8_t pkt1Alt[] = {
      pkt1[0],
      0x02,
      0x22, 0x33,
      0x55, 0xDE, 0xAD, 0xBE, 0xEF,
  };
  size_t altLen = 0;
  uint64_t keyAlt = 0;
  const auto dAlt = rep::prepareMeshCoreRelay(pkt1Alt, sizeof(pkt1Alt), myPub, -2.0f, 16, out,
                                              sizeof(out), altLen, keyAlt);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(rep::RelayDecision::RelayFlood),
                          static_cast<uint8_t>(dAlt));
  TEST_ASSERT_EQUAL_UINT64(key1, keyAlt);

  // 2-byte hash Flood GRP_TXT
  const uint8_t pkt2[] = {
      pkt1[0],
      0x41,
      0x11, 0x22,
      0x77, 0x01, 0x02, 0x03,
  };
  uint64_t key2 = 0;
  const auto d2 = rep::prepareMeshCoreRelay(pkt2, sizeof(pkt2), myPub, -6.0f, 16, out, sizeof(out),
                                            outLen, key2);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(rep::RelayDecision::RelayFlood),
                          static_cast<uint8_t>(d2));
  TEST_ASSERT_EQUAL_UINT32(sizeof(pkt2) + 2U, outLen);
  TEST_ASSERT_EQUAL_UINT8(0x42, out[1]);
  TEST_ASSERT_EQUAL_UINT8(0xAA, out[4]);
  TEST_ASSERT_EQUAL_UINT8(0xBB, out[5]);
  TEST_ASSERT_EQUAL_UINT8(0x77, out[6]);

  // Max hops enforced
  const auto dMax = rep::prepareMeshCoreRelay(pkt1, sizeof(pkt1), myPub, -4.0f, 1, out, sizeof(out),
                                              outLen, key1);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(rep::RelayDecision::MaxHops),
                          static_cast<uint8_t>(dMax));
}

void test_official_full_path_loop_detection() {
  uint8_t myPub[32]{};
  myPub[0] = 0xAA;
  myPub[1] = 0xBB;

  // 1-byte hash appears once earlier in path (not last hop):
  // Moderate allows 1 occurrence (<2), Strict rejects (>=1).
  const uint8_t pktOnce[] = {
      static_cast<uint8_t>((static_cast<uint8_t>(mc::PayloadType::GrpTxt) << 2) |
                           static_cast<uint8_t>(mc::RouteType::Flood)),
      0x02,
      0xAA, 0x22,
      0x55, 0x01, 0x02,
  };
  uint8_t out[255]{};
  size_t outLen = 0;
  uint64_t key = 0;
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(rep::RelayDecision::RelayFlood),
      static_cast<uint8_t>(rep::prepareMeshCoreRelay(pktOnce, sizeof(pktOnce), myPub, -2.0f, 16,
                                                     out, sizeof(out), outLen, key, 2U)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(rep::RelayDecision::Looped),
      static_cast<uint8_t>(rep::prepareMeshCoreRelay(pktOnce, sizeof(pktOnce), myPub, -2.0f, 16,
                                                     out, sizeof(out), outLen, key, 3U)));

  // 2-byte hash appears once earlier in path -> Moderate ALREADY rejects (>=1)
  const uint8_t pkt2Once[] = {
      pktOnce[0],
      0x42,
      0xAA, 0xBB, 0x11, 0x22,
      0x55, 0x01, 0x02,
  };
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(rep::RelayDecision::Looped),
      static_cast<uint8_t>(rep::prepareMeshCoreRelay(pkt2Once, sizeof(pkt2Once), myPub, -2.0f, 16,
                                                     out, sizeof(out), outLen, key, 2U)));
}

void test_meshcore_direct_relay_and_own_advert_ignored() {
  uint8_t myPub[32]{};
  myPub[0] = 0xAA;
  myPub[1] = 0xBB;

  const uint8_t directForUs[] = {
      static_cast<uint8_t>((static_cast<uint8_t>(mc::PayloadType::TxtMsg) << 2) |
                           static_cast<uint8_t>(mc::RouteType::Direct)),
      0x02,
      0xAA, 0x44,
      0x99, 0x88, 0x77,
  };
  uint8_t out[255]{};
  size_t outLen = 0;
  uint64_t key = 0;
  const auto d1 = rep::prepareMeshCoreRelay(directForUs, sizeof(directForUs), myPub, 5.0f, 16, out,
                                            sizeof(out), outLen, key);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(rep::RelayDecision::RelayDirect),
                          static_cast<uint8_t>(d1));
  TEST_ASSERT_EQUAL_UINT32(sizeof(directForUs) - 1U, outLen);
  TEST_ASSERT_EQUAL_UINT8(0x01, out[1]);
  TEST_ASSERT_EQUAL_UINT8(0x44, out[2]);
  TEST_ASSERT_EQUAL_UINT8(0x99, out[3]);

  uint8_t directOther[sizeof(directForUs)];
  std::memcpy(directOther, directForUs, sizeof(directForUs));
  directOther[2] = 0x33;
  const auto d2 = rep::prepareMeshCoreRelay(directOther, sizeof(directOther), myPub, 5.0f, 16, out,
                                            sizeof(out), outLen, key);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(rep::RelayDecision::Ignore),
                          static_cast<uint8_t>(d2));

  uint8_t ownAdv[40]{};
  ownAdv[0] = static_cast<uint8_t>((static_cast<uint8_t>(mc::PayloadType::Advert) << 2) |
                                   static_cast<uint8_t>(mc::RouteType::Flood));
  ownAdv[1] = 0x00;
  std::memcpy(ownAdv + 2, myPub, 32);
  const auto dOwn = rep::prepareMeshCoreRelay(ownAdv, sizeof(ownAdv), myPub, 5.0f, 16, out,
                                              sizeof(out), outLen, key);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(rep::RelayDecision::Ignore),
                          static_cast<uint8_t>(dOwn));
}

void test_meshtastic_relay_hop_limit_and_relay_node() {
  uint8_t pkt[24]{};
  pkt[0] = 0xFF; pkt[1] = 0xFF; pkt[2] = 0xFF; pkt[3] = 0xFF;
  pkt[4] = 0x44; pkt[5] = 0x33; pkt[6] = 0x22; pkt[7] = 0x11;
  pkt[8] = 0xDD; pkt[9] = 0xCC; pkt[10] = 0xBB; pkt[11] = 0xAA;
  pkt[12] = 0x63;
  pkt[13] = 0x08;
  pkt[14] = 0x00;
  pkt[15] = 0x44;
  pkt[16] = 0x01; pkt[17] = 0x02;

  uint8_t out[255]{};
  size_t outLen = 0;
  uint64_t key = 0;
  const auto d = rep::prepareMeshtasticRelay(pkt, sizeof(pkt), 0xDEADBEEF, out, sizeof(out), outLen,
                                             key);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(rep::RelayDecision::RelayFlood),
                          static_cast<uint8_t>(d));
  TEST_ASSERT_EQUAL_UINT32(sizeof(pkt), outLen);
  TEST_ASSERT_EQUAL_UINT8(0x62, out[12]);
  TEST_ASSERT_EQUAL_UINT8(0xEF, out[15]);

  pkt[12] = 0x60;
  const auto d0 = rep::prepareMeshtasticRelay(pkt, sizeof(pkt), 0xDEADBEEF, out, sizeof(out),
                                              outLen, key);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(rep::RelayDecision::MaxHops),
                          static_cast<uint8_t>(d0));

  pkt[12] = 0x63;
  pkt[0] = 0xEF; pkt[1] = 0xBE; pkt[2] = 0xAD; pkt[3] = 0xDE;
  const auto dMe = rep::prepareMeshtasticRelay(pkt, sizeof(pkt), 0xDEADBEEF, out, sizeof(out),
                                               outLen, key);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(rep::RelayDecision::Ignore),
                          static_cast<uint8_t>(dMe));
}

void test_repeater_server_login_status_and_cli_wire_formats() {
  // Derive two real Ed25519/X25519 keypairs (client & repeater)
  uint8_t cliSeed[32]{};
  uint8_t repSeed[32]{};
  for (uint8_t i = 0; i < 32; ++i) {
    cliSeed[i] = static_cast<uint8_t>(0x10U + i);
    repSeed[i] = static_cast<uint8_t>(0x50U + i);
  }
  uint8_t cliPub[32]{}, cliScalar[32]{}, repPub[32]{}, repScalar[32]{};
  crypto::ed25519KeypairFromSeed(cliSeed, cliPub, cliScalar);
  crypto::ed25519KeypairFromSeed(repSeed, repPub, repScalar);

  // Client constructs ANON_REQ login with password "password"
  uint8_t repX25519[32]{}, cliSecret[32]{};
  crypto::ed25519PubToX25519(repX25519, repPub);
  crypto::x25519(cliSecret, cliScalar, repX25519);

  uint8_t loginPlain[16]{};
  rep::writeLe32(loginPlain, 1735000100U);
  std::memcpy(loginPlain + 4, "password", 8);

  uint8_t anonPayload[128]{};
  anonPayload[0] = repPub[0];
  std::memcpy(anonPayload + 1, cliPub, 32);
  const size_t encLen = mc::detail::encryptThenMac(cliSecret, 32, loginPlain, 12, anonPayload + 33,
                                                   sizeof(anonPayload) - 33);
  TEST_ASSERT_TRUE(encLen > 0);

  // Repeater decrypts ANON_REQ
  uint8_t rxSenderPub[32]{}, repSecret[32]{}, decPlain[64]{};
  const size_t decLen = rep::decryptMeshCoreAnonReq(anonPayload, 33 + encLen, repScalar, repPub,
                                                    rxSenderPub, repSecret, decPlain,
                                                    sizeof(decPlain));
  TEST_ASSERT_TRUE(decLen >= 12);
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(cliPub, rxSenderPub, 32));
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(cliSecret, repSecret, 32));
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(decPlain + 4, "password", 8));

  // Repeater encodes RESP_SERVER_LOGIN_OK (13B) and WireRepeaterStatus (60B = 4B ts + 56B struct)
  uint8_t loginOk[16]{};
  const size_t nOk = rep::encodeRepeaterLoginOkPayload(1735000101U, true, rep::kPermAclAdmin,
                                                       0x12345678U, loginOk, sizeof(loginOk));
  TEST_ASSERT_EQUAL_UINT32(13, nOk);
  TEST_ASSERT_EQUAL_UINT8(rep::kRespServerLoginOk, loginOk[4]);
  TEST_ASSERT_EQUAL_UINT8(1, loginOk[6]);
  TEST_ASSERT_EQUAL_UINT8(rep::kPermAclAdmin, loginOk[7]);
  TEST_ASSERT_EQUAL_UINT8(rep::kFirmwareVerLevel, loginOk[12]);

  rep::WireRepeaterStatus st{};
  st.battMilliVolts = 4080;
  st.noiseFloorDbm = -121;
  st.lastRssiDbm = -95;
  st.packetsRecv = 42;
  st.packetsSent = 17;
  st.lastSnrQ4 = 36;
  uint8_t statBuf[80]{};
  const size_t nSt = rep::encodeRepeaterStatusPayload(1735000105U, st, statBuf, sizeof(statBuf));
  TEST_ASSERT_EQUAL_UINT32(60, nSt);

  // Encrypt RESPONSE wire packet & verify client can decrypt it back
  uint8_t wire[160]{};
  const size_t wLen = rep::encodeRepeaterDatagram(mc::PayloadType::Response, cliPub[0], repPub[0],
                                                  repSecret, statBuf, nSt, wire, sizeof(wire));
  TEST_ASSERT_TRUE(wLen > 64);
  uint8_t cliDec[96]{};
  const size_t cliDecLen =
      rep::decryptMeshCorePeerPayload(wire + 2, wLen - 2, cliSecret, cliDec, sizeof(cliDec));
  TEST_ASSERT_TRUE(cliDecLen >= 60);
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(statBuf, cliDec, 60));
}

void test_dedup_duty_cycle_and_snr_backoff() {
  rep::DedupCache<8> cache;
  TEST_ASSERT_FALSE(cache.checkAndInsert(101ULL));
  TEST_ASSERT_TRUE(cache.checkAndInsert(101ULL));
  TEST_ASSERT_FALSE(cache.checkAndInsert(102ULL));

  rep::AirtimeDutyTracker duty;
  duty.reset(0);
  TEST_ASSERT_TRUE(duty.canTransmit(0, 500, 10));
  duty.recordTx(0, 5800);
  TEST_ASSERT_FALSE(duty.canTransmit(1000, 500, 10));
  TEST_ASSERT_TRUE(duty.canTransmit(65000, 500, 10));

  const uint32_t weakDelay = rep::computeRelayBackoffMs(-9.0f, 150, false, 64);
  const uint32_t strongDelay = rep::computeRelayBackoffMs(10.0f, 150, false, 64);
  const uint32_t directDelay = rep::computeRelayBackoffMs(10.0f, 150, true, 64);
  TEST_ASSERT_TRUE(weakDelay < strongDelay);
  TEST_ASSERT_TRUE(directDelay < weakDelay);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_meshcore_flood_relay_1byte_and_2byte_path_hashes);
  RUN_TEST(test_official_full_path_loop_detection);
  RUN_TEST(test_meshcore_direct_relay_and_own_advert_ignored);
  RUN_TEST(test_meshtastic_relay_hop_limit_and_relay_node);
  RUN_TEST(test_repeater_server_login_status_and_cli_wire_formats);
  RUN_TEST(test_dedup_duty_cycle_and_snr_backoff);
  return UNITY_END();
}
