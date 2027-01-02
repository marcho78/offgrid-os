#include <unity.h>
#include <cstring>
#include "lily/core/reticulum_codec.hpp"

using namespace lily::core;
using namespace lily::core::reticulum;

namespace {

size_t hexToBytes(const char* hex, uint8_t* out, size_t maxOut) {
  return crypto::hexDecode(hex, out, maxOut);
}

void makeTestIdentities(ReticulumIdentity& alice, ReticulumIdentity& bob) {
  uint8_t alicePrv[64], bobPrv[64];
  for (size_t i = 0; i < 64; ++i) {
    alicePrv[i] = static_cast<uint8_t>(0x11U + (i % 200U));
    bobPrv[i] = static_cast<uint8_t>(0x55U + (i % 180U));
  }
  deriveReticulumIdentity(alicePrv, alicePrv + 32, alice);
  deriveReticulumIdentity(bobPrv, bobPrv + 32, bob);
}

}  // namespace

void test_identity_matches_official_rns_1_6_2() {
  ReticulumIdentity alice{}, bob{};
  makeTestIdentities(alice, bob);

  uint8_t expAlicePub[64], expAliceId[16], expAliceDest[16];
  uint8_t expBobPub[64], expBobId[16], expBobDest[16];
  TEST_ASSERT_EQUAL_UINT(
      64, hexToBytes("4d27bcee3135c4944b28d27dd809b07be10c35160d20131caa7e85575498d07c"
                     "6c28fd058c18c88c6cce2af981d2d11c851b123ed5b69b7876773ed099ea3f83",
                     expAlicePub, 64));
  TEST_ASSERT_EQUAL_UINT(16, hexToBytes("7dd878baa805b7b2f74d70d83913b97d", expAliceId, 16));
  TEST_ASSERT_EQUAL_UINT(16, hexToBytes("243f53656fcdbb0f07b143659db01fe0", expAliceDest, 16));

  TEST_ASSERT_EQUAL_UINT(
      64, hexToBytes("5c914f0f2835f62117ad4a3fe4e44319a61205f5b0461b41da5595f7bb48ef28"
                     "67dd304ec7431917b953824feb33875749ad7495c5037426ea3f6ed3e019f68f",
                     expBobPub, 64));
  TEST_ASSERT_EQUAL_UINT(16, hexToBytes("b9afd6581eb88b410f1a11763ec0f995", expBobId, 16));
  TEST_ASSERT_EQUAL_UINT(16, hexToBytes("8141f13843ddb7ac7ad493bd389c33aa", expBobDest, 16));

  TEST_ASSERT_EQUAL_UINT8_ARRAY(expAlicePub, alice.x25519Pub, 32);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expAlicePub + 32, alice.ed25519Pub, 32);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expAliceId, alice.identityHash, 16);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expAliceDest, alice.lxmfDestHash, 16);

  TEST_ASSERT_EQUAL_UINT8_ARRAY(expBobPub, bob.x25519Pub, 32);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expBobPub + 32, bob.ed25519Pub, 32);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expBobId, bob.identityHash, 16);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expBobDest, bob.lxmfDestHash, 16);
}

void test_decode_official_rns_announce_with_ratchet() {
  uint8_t raw[300]{};
  const size_t len = hexToBytes(
      "2100243f53656fcdbb0f07b143659db01fe0004d27bcee3135c4944b28d27dd809b07be10c35160d20131caa7e85"
      "575498d07c6c28fd058c18c88c6cce2af981d2d11c851b123ed5b69b7876773ed099ea3f836ec60bc318e2c0f0d9"
      "080120b2a13f006b382a3c704774ce26d4cab7ef64f40eb3f90f4be9f55d6d786f9942a978f6606f74e1703a9609"
      "c1cd59728d9a046df424e59bcd696aa51d9bd78afe39dc3aece7ab43c4d5625de99fded61ff006c4bb019c5cd67c"
      "5112e1fff1bd4655489588c516d00092c40c436f6c756d626150686f6e65c0",
      raw, sizeof(raw));
  TEST_ASSERT_GREATER_THAN_UINT(150, len);

  PacketView pkt{};
  TEST_ASSERT_TRUE(parsePacket(raw, len, pkt));
  TEST_ASSERT_EQUAL_UINT8(kPktAnnounce, pkt.packetType);
  TEST_ASSERT_EQUAL_UINT8(1, pkt.contextFlag);

  uint8_t expHash[32];
  TEST_ASSERT_EQUAL_UINT(
      32, hexToBytes("6d79ec2e7f28281ed67e9de089d81dc5449947346caeac9ac8295ddbb57488ea", expHash,
                     32));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expHash, pkt.packetHash, 32);

  AnnounceView ann{};
  TEST_ASSERT_TRUE(parseAndVerifyAnnounce(pkt, ann));
  TEST_ASSERT_TRUE(ann.signatureValid);
  TEST_ASSERT_TRUE(ann.hasRatchet);
  TEST_ASSERT_TRUE(ann.isLxmfDelivery);
  TEST_ASSERT_EQUAL_STRING("ColumbaPhone", ann.displayName);

  // Tamper one byte -> signature check must fail!
  raw[len - 3] ^= 0x01U;
  TEST_ASSERT_TRUE(parsePacket(raw, len, pkt));
  TEST_ASSERT_FALSE(parseAndVerifyAnnounce(pkt, ann));
}

void test_decode_official_rns_token_and_stamped_lxmf_packet() {
  ReticulumIdentity alice{}, bob{};
  makeTestIdentities(alice, bob);

  // 1. Official RNS Identity.encrypt token
  uint8_t tok[160]{};
  const size_t tokLen = hexToBytes(
      "b6cb39f9cc43927f78597de7aa70f7d6c151e60da48484c8ce50f9be58d992160a4e3e3546197192de454869e885"
      "d1567052dc0fe6d98435549e705acba34a813f8130156a03b0d63d1ae513e9bf6dfe0849ce486593e000bf390923"
      "7bb3d7cc4882c67a3c771fa4069f07870e1a6017",
      tok, sizeof(tok));
  uint8_t plain[128]{};
  size_t plainLen = 0;
  TEST_ASSERT_TRUE(
      identityDecrypt(bob.identityHash, bob.x25519Priv, tok, tokLen, plain, sizeof(plain), plainLen));
  TEST_ASSERT_EQUAL_UINT(22, plainLen);
  TEST_ASSERT_EQUAL_MEMORY("Hello Reticulum Token!", plain, 22);

  // 2. Official LXMF 1.3.2 opportunistic packet WITH 5-element PoW stamp array
  uint8_t raw[320]{};
  const size_t rawLen = hexToBytes(
      "00008141f13843ddb7ac7ad493bd389c33aa0067f5be967f3d60ca124e82681d3a7b8c9979bf7b0495a7131a207f"
      "54066f753da7b80986c8f36b2a0e134cf5a327aa9a601ff772b4d311f1c099390fac8ee3b8267a50b546e6331c43"
      "784eda6630f908891774d73b10032fe05ffcf1212795776d942a31ce3e6a4dacae436d7115b15f78ce43eb19fc5d"
      "ff561304723d263872397ae6273631536b89bee6d0ea89f42e6dc05b013e8e501a8d74b2d8c9d510f850085d1127"
      "7aa46fdfd4e496a3bbb4e08406ab2283b620e61ea84c3be921b9349f15e7e143dccd960ee3e605bdd5d2dba52e130"
      "bff6ed6571ac16e2a8d156194",
      raw, sizeof(raw));

  PacketView pkt{};
  TEST_ASSERT_TRUE(parsePacket(raw, rawLen, pkt));
  uint8_t expPktHash[32];
  TEST_ASSERT_EQUAL_UINT(
      32, hexToBytes("c2812dc603df48d18ffe229cd39b05da12ce3929eaf38b580971f1bf341ed564", expPktHash,
                     32));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expPktHash, pkt.packetHash, 32);

  uint8_t dec[320]{};
  size_t decLen = 0;
  TEST_ASSERT_TRUE(identityDecrypt(bob.identityHash, bob.x25519Priv, pkt.data, pkt.dataLen, dec,
                                   sizeof(dec), decLen));

  LxmfParsed lx{};
  TEST_ASSERT_TRUE(parseLxmfPlaintext(bob.lxmfDestHash, dec, decLen, false, alice.ed25519Pub, lx));
  TEST_ASSERT_TRUE(lx.hasStamp);
  TEST_ASSERT_TRUE(lx.signatureChecked);
  TEST_ASSERT_TRUE(lx.signatureValid);
  TEST_ASSERT_EQUAL_UINT32(1735700000U, lx.timestampSec);
  TEST_ASSERT_EQUAL_STRING("Test", lx.title);
  TEST_ASSERT_EQUAL_STRING("Hello from real RNS 1.6.2!", lx.text);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(alice.lxmfDestHash, lx.sourceHash, 16);
}

void test_decode_official_link_request_and_build_proof() {
  ReticulumIdentity alice{}, bob{};
  makeTestIdentities(alice, bob);

  uint8_t raw[128]{};
  const size_t rawLen = hexToBytes(
      "02008141f13843ddb7ac7ad493bd389c33aa004d27bcee3135c4944b28d27dd809b07be10c35160d20131caa7e85"
      "575498d07c6c28fd058c18c88c6cce2af981d2d11c851b123ed5b69b7876773ed099ea3f832001f4",
      raw, sizeof(raw));

  PacketView pkt{};
  TEST_ASSERT_TRUE(parsePacket(raw, rawLen, pkt));
  TEST_ASSERT_EQUAL_UINT8(kPktLinkRequest, pkt.packetType);

  LinkRequestView req{};
  TEST_ASSERT_TRUE(parseLinkRequest(raw, rawLen, pkt, req));
  uint8_t expLinkId[16];
  TEST_ASSERT_EQUAL_UINT(16, hexToBytes("e548f9d839f237a60d9528c725e91d4c", expLinkId, 16));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expLinkId, req.linkId, 16);
  TEST_ASSERT_EQUAL_UINT32(500U, req.mtu);
  TEST_ASSERT_EQUAL_UINT8(kLinkModeAes256Cbc, req.mode);

  uint8_t ephPriv[32];
  for (size_t i = 0; i < 32; ++i) ephPriv[i] = static_cast<uint8_t>(0x77U + i);
  uint8_t derived[64]{};
  size_t derivedLen = 0;
  uint8_t proofRaw[256]{};
  const size_t proofLen = buildLinkProofAndDeriveKey(bob, req, ephPriv, derived, derivedLen,
                                                     proofRaw, sizeof(proofRaw));
  TEST_ASSERT_EQUAL_UINT(64, derivedLen);
  TEST_ASSERT_EQUAL_UINT(kHeader1Len + 64 + 32 + 3, proofLen);

  PacketView proofPkt{};
  TEST_ASSERT_TRUE(parsePacket(proofRaw, proofLen, proofPkt));
  TEST_ASSERT_EQUAL_UINT8(kPktProof, proofPkt.packetType);
  TEST_ASSERT_EQUAL_UINT8(kDestLink, proofPkt.destType);
  TEST_ASSERT_EQUAL_UINT8(kCtxLrProof, proofPkt.context);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(req.linkId, proofPkt.destHash, 16);
}

void test_roundtrip_announce_lxmf_and_proof() {
  ReticulumIdentity alice{}, bob{};
  makeTestIdentities(alice, bob);

  // 1. Alice builds announce -> Bob validates
  const uint8_t rand5[5] = {1, 2, 3, 4, 5};
  uint8_t annRaw[300]{};
  const size_t annLen =
      buildLxmfAnnounce(alice, "Marcho T-Deck", rand5, 1735700123ULL, annRaw, sizeof(annRaw));
  TEST_ASSERT_GREATER_THAN_UINT(150, annLen);

  PacketView annPkt{};
  TEST_ASSERT_TRUE(parsePacket(annRaw, annLen, annPkt));
  AnnounceView ann{};
  TEST_ASSERT_TRUE(parseAndVerifyAnnounce(annPkt, ann));
  TEST_ASSERT_TRUE(ann.signatureValid);
  TEST_ASSERT_TRUE(ann.isLxmfDelivery);
  TEST_ASSERT_EQUAL_STRING("Marcho T-Deck", ann.displayName);

  // 2. Bob sends opportunistic LXMF -> Alice decrypts, verifies, and proves
  uint8_t ephPriv[32], iv[16];
  for (size_t i = 0; i < 32; ++i) ephPriv[i] = static_cast<uint8_t>(0xA1U + i);
  for (size_t i = 0; i < 16; ++i) iv[i] = static_cast<uint8_t>(0x33U + i);

  uint8_t pktRaw[kMtu]{};
  uint8_t pktHash[32]{};
  const size_t pktLen = buildLxmfOpportunisticPacket(
      bob, ann.destHash, ann.identityHash, ann.x25519Pub, 1735700200U, "",
      "Hello standalone T-Deck over Reticulum!", ephPriv, iv, pktRaw, sizeof(pktRaw), pktHash);
  TEST_ASSERT_GREATER_THAN_UINT(160, pktLen);
  TEST_ASSERT_LESS_OR_EQUAL_UINT(kMtu, pktLen);

  PacketView rxPkt{};
  TEST_ASSERT_TRUE(parsePacket(pktRaw, pktLen, rxPkt));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(pktHash, rxPkt.packetHash, 32);

  uint8_t dec[kMtu]{};
  size_t decLen = 0;
  TEST_ASSERT_TRUE(identityDecrypt(alice.identityHash, alice.x25519Priv, rxPkt.data, rxPkt.dataLen,
                                   dec, sizeof(dec), decLen));

  LxmfParsed lx{};
  TEST_ASSERT_TRUE(
      parseLxmfPlaintext(alice.lxmfDestHash, dec, decLen, false, bob.ed25519Pub, lx));
  TEST_ASSERT_TRUE(lx.signatureChecked);
  TEST_ASSERT_TRUE(lx.signatureValid);
  TEST_ASSERT_EQUAL_STRING("Hello standalone T-Deck over Reticulum!", lx.text);

  // 3. Alice sends implicit Delivery Proof -> Bob verifies
  uint8_t proofRaw[128]{};
  const size_t proofLen =
      buildSinglePacketProof(alice, rxPkt.packetHash, proofRaw, sizeof(proofRaw), true);
  TEST_ASSERT_EQUAL_UINT(kHeader1Len + 64, proofLen);

  PacketView proofPkt{};
  TEST_ASSERT_TRUE(parsePacket(proofRaw, proofLen, proofPkt));
  TEST_ASSERT_TRUE(verifyPacketProof(alice.ed25519Pub, pktHash, proofPkt));
  TEST_ASSERT_FALSE(verifyPacketProof(bob.ed25519Pub, pktHash, proofPkt));
}

void test_hdlc_framing_and_transport_header2_relay() {
  // 1. HDLC encode/decode with embedded FLAG (0x7E) & ESC (0x7D) + back-to-back frames
  const uint8_t msg1[] = {0x01, 0x7E, 0x7D, 0x5E, 0x5D, 0xAA, 0x7E};
  const uint8_t msg2[] = {0xDE, 0xAD, 0xBE, 0xEF};
  uint8_t wire1[32]{}, wire2[32]{};
  const size_t w1 = hdlcEncodeFrame(msg1, sizeof(msg1), wire1, sizeof(wire1));
  const size_t w2 = hdlcEncodeFrame(msg2, sizeof(msg2), wire2, sizeof(wire2));
  TEST_ASSERT_EQUAL_UINT(12, w1);  // 2 flags + 7 bytes + 3 escapes
  TEST_ASSERT_EQUAL_UINT(6, w2);

  HdlcStreamDecoder dec;
  // Leading noise before first FLAG must be ignored
  TEST_ASSERT_FALSE(dec.feedByte(0x11));
  TEST_ASSERT_FALSE(dec.feedByte(0x22));
  size_t got = 0;
  for (size_t i = 0; i < w1; ++i) {
    if (dec.feedByte(wire1[i])) {
      ++got;
      TEST_ASSERT_EQUAL_UINT(sizeof(msg1), dec.frameLen());
      TEST_ASSERT_EQUAL_UINT8_ARRAY(msg1, dec.frame(), sizeof(msg1));
    }
  }
  for (size_t i = 0; i < w2; ++i) {
    if (dec.feedByte(wire2[i])) {
      ++got;
      TEST_ASSERT_EQUAL_UINT(sizeof(msg2), dec.frameLen());
      TEST_ASSERT_EQUAL_UINT8_ARRAY(msg2, dec.frame(), sizeof(msg2));
    }
  }
  TEST_ASSERT_EQUAL_UINT(2, got);

  // 2. HEADER_1 <-> HEADER_2 transport wrapping & announce relay preserve packetHash!
  ReticulumIdentity alice{}, bob{};
  makeTestIdentities(alice, bob);
  const uint8_t rand5[5] = {5, 4, 3, 2, 1};
  uint8_t ann1[300]{};
  const size_t ann1Len =
      buildLxmfAnnounce(alice, "Alice", rand5, 1735705000ULL, ann1, sizeof(ann1));
  PacketView pv1{};
  TEST_ASSERT_TRUE(parsePacket(ann1, ann1Len, pv1));

  uint8_t relayed[320]{};
  const size_t relLen = buildRelayedAnnounce(pv1, bob.identityHash, relayed, sizeof(relayed));
  TEST_ASSERT_EQUAL_UINT(ann1Len + kTruncHashLen, relLen);
  PacketView pv2{};
  TEST_ASSERT_TRUE(parsePacket(relayed, relLen, pv2));
  TEST_ASSERT_EQUAL_UINT8(kHeader2, pv2.headerType);
  TEST_ASSERT_TRUE(pv2.hasTransportId);
  TEST_ASSERT_EQUAL_UINT8(1, pv2.hops);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(bob.identityHash, pv2.transportId, kTruncHashLen);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(pv1.packetHash, pv2.packetHash, kFullHashLen);

  AnnounceView av{};
  TEST_ASSERT_TRUE(parseAndVerifyAnnounce(pv2, av));
  TEST_ASSERT_EQUAL_STRING("Alice", av.displayName);
  TEST_ASSERT_EQUAL_UINT8(1, av.hops);

  // 3. HEADER_1 -> HEADER_2 outbound wrap -> final-hop strip back to HEADER_1
  uint8_t h2[320]{};
  const size_t h2Len = wrapHeader1ToHeader2(ann1, ann1Len, bob.identityHash, 0, h2, sizeof(h2));
  TEST_ASSERT_EQUAL_UINT(ann1Len + kTruncHashLen, h2Len);
  PacketView pvh2{};
  TEST_ASSERT_TRUE(parsePacket(h2, h2Len, pvh2));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(pv1.packetHash, pvh2.packetHash, kFullHashLen);

  uint8_t fwd[320]{};
  const size_t fwdLen = buildForwardedTransportPacket(pvh2, nullptr, fwd, sizeof(fwd));
  TEST_ASSERT_EQUAL_UINT(ann1Len, fwdLen);
  PacketView pvFwd{};
  TEST_ASSERT_TRUE(parsePacket(fwd, fwdLen, pvFwd));
  TEST_ASSERT_EQUAL_UINT8(kHeader1, pvFwd.headerType);
  TEST_ASSERT_EQUAL_UINT8(1, pvFwd.hops);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(pv1.packetHash, pvFwd.packetHash, kFullHashLen);
}

static void test_gateway_path_request_stamp_and_link_mtu_clamp() {
  ReticulumIdentity alice{}, gw{};
  makeTestIdentities(alice, gw);

  // 1. Stamped 64-byte RNS 1.6.2 PATH_REQUEST build + parse + PR stamp validation
  const uint8_t tag[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  uint8_t stamp[kDestStampLen]{};
  TEST_ASSERT_TRUE(minePrStamp15_8(alice.lxmfDestHash, tag, stamp));

  uint8_t prRaw[128]{};
  const size_t prLen =
      buildPathRequest(alice.lxmfDestHash, gw.identityHash, tag, stamp, prRaw, sizeof(prRaw));
  TEST_ASSERT_EQUAL_UINT(kHeader1Len + 64U, prLen);

  PacketView prView{};
  TEST_ASSERT_TRUE(parsePacket(prRaw, prLen, prView));
  uint8_t parsedTarget[kTruncHashLen]{};
  TEST_ASSERT_TRUE(parsePathRequest(prView, parsedTarget));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(alice.lxmfDestHash, parsedTarget, kTruncHashLen);
  TEST_ASSERT_TRUE(isPathRequestFor(prView, alice.lxmfDestHash));
  TEST_ASSERT_EQUAL_UINT8(kExtPayloadMarker, prView.data[48]);
  TEST_ASSERT_EQUAL_UINT8(0x00U, prView.data[49]);

  // Verify hash meets 15.8-bit PR target
  uint8_t prHash[32]{};
  lily::core::crypto::Sha256 sha;
  sha.update(alice.lxmfDestHash, kTruncHashLen);
  sha.update(tag, kTruncHashLen);
  sha.update(stamp, kDestStampLen);
  sha.finalize(prHash);
  TEST_ASSERT_TRUE(hashMeetsPrStamp15_8(prHash));

  // 2. Gateway PATH_RESPONSE announce relay sets context=0x0B while keeping signature valid
  const uint8_t rand5[5] = {9, 8, 7, 6, 5};
  uint8_t annRaw[300]{};
  const size_t annLen =
      buildLxmfAnnounce(alice, "Alice", rand5, 1735705000ULL, annRaw, sizeof(annRaw));
  PacketView annView{};
  TEST_ASSERT_TRUE(parsePacket(annRaw, annLen, annView));
  uint8_t prAnn[320]{};
  const size_t prAnnLen =
      buildRelayedAnnounce(annView, gw.identityHash, prAnn, sizeof(prAnn), true);
  PacketView prAnnView{};
  TEST_ASSERT_TRUE(parsePacket(prAnn, prAnnLen, prAnnView));
  TEST_ASSERT_EQUAL_UINT8(kCtxPathResponse, prAnnView.context);
  AnnounceView av{};
  TEST_ASSERT_TRUE(parseAndVerifyAnnounce(prAnnView, av));
  TEST_ASSERT_EQUAL_STRING("Alice", av.displayName);

  // 3. LINKREQUEST MTU clamping across TCP->LoRa boundary preserves exact linkId
  uint8_t lrRaw[128]{};
  uint8_t lrPayload[kLinkEcPubSize + 3U]{};
  for (size_t i = 0; i < kLinkEcPubSize; ++i) lrPayload[i] = static_cast<uint8_t>(0x30U + i);
  // Request huge TCP MTU (e.g. 262144 bytes) in trailing 3 signalling bytes
  lrPayload[64] = 0x24U;
  lrPayload[65] = 0x00U;
  lrPayload[66] = 0x00U;
  const uint8_t lrFlags = packFlags(kHeader1, 0U, 0U, kDestSingle, kPktLinkRequest);
  const size_t lrLen = buildPacketHeader1(lrFlags, 0U, alice.lxmfDestHash, kCtxNone, lrPayload,
                                          sizeof(lrPayload), lrRaw, sizeof(lrRaw));
  uint8_t lrH2[160]{};
  const size_t lrH2Len = wrapHeader1ToHeader2(lrRaw, lrLen, gw.identityHash, 1U, lrH2, sizeof(lrH2));
  PacketView lrH2View{};
  TEST_ASSERT_TRUE(parsePacket(lrH2, lrH2Len, lrH2View));
  LinkRequestView reqBefore{};
  TEST_ASSERT_TRUE(parseLinkRequest(lrH2, lrH2Len, lrH2View, reqBefore));

  uint8_t lrClamped[128]{};
  const size_t lrClampedLen =
      buildForwardedTransportPacket(lrH2View, nullptr, lrClamped, sizeof(lrClamped), true);
  PacketView lrClampedView{};
  TEST_ASSERT_TRUE(parsePacket(lrClamped, lrClampedLen, lrClampedView));
  TEST_ASSERT_EQUAL_UINT(kLinkEcPubSize, lrClampedView.dataLen);
  LinkRequestView reqAfter{};
  TEST_ASSERT_TRUE(parseLinkRequest(lrClamped, lrClampedLen, lrClampedView, reqAfter));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(reqBefore.linkId, reqAfter.linkId, kTruncHashLen);
  TEST_ASSERT_EQUAL_UINT32(kMtu, reqAfter.mtu);

  // 4. buildIncrementedHopPacket bumps hops by 1 without touching payload
  uint8_t bumped[128]{};
  const size_t bumpedLen = buildIncrementedHopPacket(prRaw, prLen, bumped, sizeof(bumped));
  TEST_ASSERT_EQUAL_UINT(prLen, bumpedLen);
  TEST_ASSERT_EQUAL_UINT8(1U, bumped[1]);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(prRaw + 2, bumped + 2, prLen - 2U);
}

static void test_peer_route_lora_to_tcp_transition_policy() {
  // Already on TCP -> stays TCP
  TEST_ASSERT_TRUE(shouldSwitchPeerRouteToTcp(true, 1000U, 1005U, false));
  // Recent direct LoRa (<= 30s) -> stay sticky on LoRa against unsolicited TCP echoes
  TEST_ASSERT_FALSE(shouldSwitchPeerRouteToTcp(false, 1000U, 1010U, false));
  TEST_ASSERT_FALSE(shouldSwitchPeerRouteToTcp(false, 1000U, 1030U, false));
  // Explicit gateway PATH_RESPONSE overrides stickiness immediately
  TEST_ASSERT_TRUE(shouldSwitchPeerRouteToTcp(false, 1000U, 1005U, true));
  // Stale LoRa (> 30s) -> peer moved to TCP Hub, switch cleanly to TCP
  TEST_ASSERT_TRUE(shouldSwitchPeerRouteToTcp(false, 1000U, 1031U, false));
  // Clock jump backward (e.g. NTP sync) -> allow update safely
  TEST_ASSERT_TRUE(shouldSwitchPeerRouteToTcp(false, 2000U, 1000U, false));

  // Internet loopback echo guard: identical randomHash or older/equal announce timestamp
  // must NEVER overwrite a local LoRa peer even 30 minutes later!
  const uint8_t loraRand[10] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x67, 0x00, 0x01, 0x00};
  const uint8_t olderRand[10] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x00, 0x67, 0x00, 0x00, 0xFF};
  const uint8_t newerRand[10] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x00, 0x67, 0x00, 0x01, 0x20};
  TEST_ASSERT_TRUE(isStaleOrEchoTcpAnnounce(loraRand, true, loraRand));
  TEST_ASSERT_TRUE(isStaleOrEchoTcpAnnounce(loraRand, true, olderRand));
  TEST_ASSERT_FALSE(isStaleOrEchoTcpAnnounce(loraRand, true, newerRand));
  TEST_ASSERT_FALSE(shouldSwitchPeerRouteToTcp(false, 1000U, 3000U, false, 30U, loraRand, true, loraRand));
  TEST_ASSERT_FALSE(shouldSwitchPeerRouteToTcp(false, 1000U, 3000U, false, 30U, loraRand, true, olderRand));
  TEST_ASSERT_TRUE(shouldSwitchPeerRouteToTcp(false, 1000U, 3000U, false, 30U, loraRand, true, newerRand));
}

static void test_rns_hub_backoff_and_public_failover() {
  // Polite exponential backoff: 5s -> 10s -> 20s -> 40s -> 60s cap; healthy session resets to 5s
  TEST_ASSERT_EQUAL_UINT32(10000U, nextRnsHubBackoffMs(5000U, false));
  TEST_ASSERT_EQUAL_UINT32(20000U, nextRnsHubBackoffMs(10000U, false));
  TEST_ASSERT_EQUAL_UINT32(40000U, nextRnsHubBackoffMs(20000U, false));
  TEST_ASSERT_EQUAL_UINT32(60000U, nextRnsHubBackoffMs(40000U, false));
  TEST_ASSERT_EQUAL_UINT32(60000U, nextRnsHubBackoffMs(60000U, false));
  TEST_ASSERT_EQUAL_UINT32(5000U, nextRnsHubBackoffMs(60000U, true));

  // Public preset rotates after 2 consecutive rapid drops/failures: rmap.world -> rns.beleth.net -> intr.cx
  bool rotated = false;
  TEST_ASSERT_EQUAL_STRING(
      "rmap.world", selectRnsHubHostAfterFailure("rmap.world", 4242U, "rmap.world", 1U, rotated));
  TEST_ASSERT_FALSE(rotated);
  TEST_ASSERT_EQUAL_STRING(
      "rns.beleth.net", selectRnsHubHostAfterFailure("rmap.world", 4242U, "rmap.world", 2U, rotated));
  TEST_ASSERT_TRUE(rotated);
  TEST_ASSERT_EQUAL_STRING(
      "intr.cx", selectRnsHubHostAfterFailure("rmap.world", 4242U, "rns.beleth.net", 2U, rotated));
  TEST_ASSERT_TRUE(rotated);

  // Custom private host or non-4242 port NEVER auto-rotates
  TEST_ASSERT_EQUAL_STRING(
      "192.168.1.50", selectRnsHubHostAfterFailure("192.168.1.50", 4242U, "192.168.1.50", 5U, rotated));
  TEST_ASSERT_FALSE(rotated);
  TEST_ASSERT_EQUAL_STRING(
      "rmap.world", selectRnsHubHostAfterFailure("rmap.world", 5555U, "rmap.world", 5U, rotated));
  TEST_ASSERT_FALSE(rotated);
}

static void test_gateway_lora_to_tcp_forwarding_with_stale_lora_peer() {
  // Gateway ON, LoRa relay OFF: even if peer has a stale historical viaTcp=false record
  // (e.g. mobile client previously heard over RNode LoRa, now on internet TCP hub),
  // explicitly addressed HEADER_2 packets from LoRa MUST forward up to TCP instead of dropping!
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayLoRaForwardAction::ForwardTcp),
      static_cast<uint8_t>(decideGatewayForwardFromLoRa(false, true, true, false, 1000U, 20000U)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayLoRaForwardAction::ForwardTcp),
      static_cast<uint8_t>(decideGatewayForwardFromLoRa(false, true, false, false, 0U, 20000U)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayLoRaForwardAction::ForwardTcp),
      static_cast<uint8_t>(decideGatewayForwardFromLoRa(false, true, true, true, 19900U, 20000U)));

  // Both LoRa relay AND Gateway ON: fresh LoRa peer stays on LoRa, stale LoRa peer falls back to TCP
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayLoRaForwardAction::ForwardLoRa),
      static_cast<uint8_t>(decideGatewayForwardFromLoRa(true, true, true, false, 19500U, 20000U, 1800U)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayLoRaForwardAction::ForwardTcp),
      static_cast<uint8_t>(decideGatewayForwardFromLoRa(true, true, true, false, 1000U, 20000U, 1800U)));

  // Pure LoRa relay (Gateway OFF): known LoRa peer relays over LoRa, TCP/unknown drops
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayLoRaForwardAction::ForwardLoRa),
      static_cast<uint8_t>(decideGatewayForwardFromLoRa(true, false, true, false, 1000U, 20000U)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayLoRaForwardAction::Drop),
      static_cast<uint8_t>(decideGatewayForwardFromLoRa(true, false, false, false, 0U, 20000U)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayLoRaForwardAction::Drop),
      static_cast<uint8_t>(decideGatewayForwardFromLoRa(false, false, true, false, 19500U, 20000U)));
}

static void test_gateway_tcp_path_request_cache_and_lora_fallback() {
  // Unknown / internet peer -> ALWAYS Ignore (zero LoRa flood)
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayTcpPrAction::Ignore),
      static_cast<uint8_t>(decideGatewayTcpPathRequest(false, false, 10000U, 0U, 0U)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayTcpPrAction::Ignore),
      static_cast<uint8_t>(decideGatewayTcpPathRequest(false, true, 10000U, 0U, 0U)));

  // Known local LoRa peer with cached announce -> answer immediately over TCP (0 LoRa airtime)
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayTcpPrAction::AnswerFromCache),
      static_cast<uint8_t>(decideGatewayTcpPathRequest(true, true, 10000U, 0U, 0U)));

  // Duplicate PR within 3s of cached TCP answer -> Ignore (avoid LoRa noise)
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayTcpPrAction::Ignore),
      static_cast<uint8_t>(decideGatewayTcpPathRequest(true, true, 11500U, 10000U, 0U)));

  // Hub retries PR 5s after cached answer (e.g. stale random_blob rejected) -> single LoRa fallback
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayTcpPrAction::ForwardToLoRa),
      static_cast<uint8_t>(decideGatewayTcpPathRequest(true, true, 15000U, 10000U, 0U)));

  // Second PR within 60s LoRa cooldown -> Ignore
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayTcpPrAction::Ignore),
      static_cast<uint8_t>(decideGatewayTcpPathRequest(true, true, 20000U, 10000U, 15000U)));

  // After cache retry window (15s) expires, cached TCP answer works again
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayTcpPrAction::AnswerFromCache),
      static_cast<uint8_t>(decideGatewayTcpPathRequest(true, true, 26000U, 10000U, 15000U)));

  // Cold boot (known recent local LoRa peer without cached announce yet) -> single LoRa fallback
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayTcpPrAction::ForwardToLoRa),
      static_cast<uint8_t>(decideGatewayTcpPathRequest(true, false, 10000U, 0U, 0U)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayTcpPrAction::Ignore),
      static_cast<uint8_t>(decideGatewayTcpPathRequest(true, false, 40000U, 0U, 10000U)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(GatewayTcpPrAction::ForwardToLoRa),
      static_cast<uint8_t>(decideGatewayTcpPathRequest(true, false, 71000U, 0U, 10000U)));
}

static void test_keepalive_auto_announce_and_lxmf_stamp() {
  // 1. Link KEEPALIVE echo (RNS/Link.py:1252-1257: 0xFF -> 0xFE, 20 bytes)
  uint8_t linkId[kTruncHashLen]{};
  for (size_t i = 0; i < sizeof(linkId); ++i) linkId[i] = static_cast<uint8_t>(0x30U + i);
  uint8_t kaRaw[32]{};
  const size_t kaLen = buildLinkKeepaliveEcho(linkId, kaRaw, sizeof(kaRaw));
  TEST_ASSERT_EQUAL_UINT32(20U, static_cast<uint32_t>(kaLen));
  PacketView kaPv{};
  TEST_ASSERT_TRUE(parsePacket(kaRaw, kaLen, kaPv));
  TEST_ASSERT_EQUAL_UINT8(kPktData, kaPv.packetType);
  TEST_ASSERT_EQUAL_UINT8(kDestLink, kaPv.destType);
  TEST_ASSERT_EQUAL_UINT8(kCtxKeepalive, kaPv.context);
  TEST_ASSERT_EQUAL_UINT32(1U, static_cast<uint32_t>(kaPv.dataLen));
  TEST_ASSERT_EQUAL_UINT8(kKeepaliveReply, kaPv.data[0]);
  TEST_ASSERT_EQUAL_MEMORY(linkId, kaPv.destHash, kTruncHashLen);

  // 2. Polite auto-announce interval sanitizer (0=Off default)
  TEST_ASSERT_EQUAL_UINT16(0U, sanitizeRnsAutoAnnounceMin(0U));
  TEST_ASSERT_EQUAL_UINT16(30U, sanitizeRnsAutoAnnounceMin(15U));
  TEST_ASSERT_EQUAL_UINT16(30U, sanitizeRnsAutoAnnounceMin(30U));
  TEST_ASSERT_EQUAL_UINT16(60U, sanitizeRnsAutoAnnounceMin(60U));
  TEST_ASSERT_EQUAL_UINT16(180U, sanitizeRnsAutoAnnounceMin(180U));
  TEST_ASSERT_EQUAL_UINT16(360U, sanitizeRnsAutoAnnounceMin(999U));

  // 3. LXMF 0.5+ app_data display_name + stamp_cost extraction (including nil display_name)
  const uint8_t appNamedCost[] = {0x92U, 0xC4U, 0x05U, 'A', 'l', 'i', 'c', 'e', 0x0CU};
  char parsedName[28]{};
  uint8_t parsedCost = 0U;
  mp::extractLxmfAppData(appNamedCost, sizeof(appNamedCost), parsedName, parsedCost);
  TEST_ASSERT_EQUAL_STRING("Alice", parsedName);
  TEST_ASSERT_EQUAL_UINT8(12U, parsedCost);

  const uint8_t appNilNameCost[] = {0x92U, 0xC0U, 0x0EU};
  mp::extractLxmfAppData(appNilNameCost, sizeof(appNilNameCost), parsedName, parsedCost);
  TEST_ASSERT_EQUAL_STRING("", parsedName);
  TEST_ASSERT_EQUAL_UINT8(14U, parsedCost);

  // 4. Outbound LXMF 0-round stamp mining, verification, and full packet roundtrip
  uint8_t aliceSeed[32]{}, bobSeed[32]{}, aliceX[32]{}, bobX[32]{};
  for (size_t i = 0; i < 32; ++i) {
    aliceSeed[i] = static_cast<uint8_t>(0x11U + i);
    bobSeed[i] = static_cast<uint8_t>(0x55U + i);
    aliceX[i] = static_cast<uint8_t>(0x22U + i);
    bobX[i] = static_cast<uint8_t>(0x66U + i);
  }
  ReticulumIdentity alice{}, bob{};
  deriveReticulumIdentity(aliceX, aliceSeed, alice);
  deriveReticulumIdentity(bobX, bobSeed, bob);

  uint8_t ephPriv[32]{}, iv[16]{};
  for (size_t i = 0; i < 32; ++i) ephPriv[i] = static_cast<uint8_t>(0x90U + i);
  for (size_t i = 0; i < 16; ++i) iv[i] = static_cast<uint8_t>(0xA0U + i);

  uint8_t pkt[kMtu]{};
  uint8_t pktHash[32]{};
  const size_t pktLen = buildLxmfOpportunisticPacket(
      alice, bob.lxmfDestHash, bob.identityHash, bob.x25519Pub, 1798872000U, "",
      "Stamped hello to strict peer", ephPriv, iv, pkt, sizeof(pkt), pktHash, 8U);
  TEST_ASSERT_GREATER_THAN_UINT32(100U, static_cast<uint32_t>(pktLen));

  PacketView pv{};
  TEST_ASSERT_TRUE(parsePacket(pkt, pktLen, pv));
  uint8_t plain[kMtu]{};
  size_t plainLen = 0U;
  TEST_ASSERT_TRUE(
      identityDecrypt(bob.identityHash, bob.x25519Priv, pv.data, pv.dataLen, plain, sizeof(plain), plainLen));
  LxmfParsed lx{};
  TEST_ASSERT_TRUE(parseLxmfPlaintext(bob.lxmfDestHash, plain, plainLen, false, alice.ed25519Pub, lx));
  TEST_ASSERT_TRUE(lx.hasStamp);
  TEST_ASSERT_TRUE(lx.signatureChecked);
  TEST_ASSERT_TRUE(lx.signatureValid);
  TEST_ASSERT_EQUAL_STRING("Stamped hello to strict peer", lx.text);

  // Verify the trailing 32-byte stamp embedded in fixarray(5) meets cost 8 (0-round workblock)
  TEST_ASSERT_GREATER_THAN_UINT32(34U, static_cast<uint32_t>(plainLen));
  const uint8_t* embeddedStamp = plain + (plainLen - kLxmfStampLen);
  TEST_ASSERT_TRUE(verifyLxmfStamp0Round(lx.messageHash, embeddedStamp, 8U));
}

static void test_tunnel_synthesize_packet_matches_rns_1_6_2() {
  uint8_t xPriv[32]{}, edSeed[32]{}, ifHash[32]{}, rand16[kTruncHashLen]{};
  for (size_t i = 0; i < 32; ++i) {
    xPriv[i] = static_cast<uint8_t>(0x10U + i);
    edSeed[i] = static_cast<uint8_t>(0x40U + i);
    ifHash[i] = static_cast<uint8_t>(0x70U + i);
  }
  for (size_t i = 0; i < kTruncHashLen; ++i) rand16[i] = static_cast<uint8_t>(0xA0U + i);
  ReticulumIdentity id{};
  deriveReticulumIdentity(xPriv, edSeed, id);

  uint8_t pkt[256]{};
  const size_t pktLen = buildTunnelSynthesizePacket(id, ifHash, rand16, pkt, sizeof(pkt));
  TEST_ASSERT_EQUAL_UINT32(195U, static_cast<uint32_t>(pktLen));

  uint8_t tunnelId[32]{};
  TEST_ASSERT_TRUE(verifyTunnelSynthesizePacket(pkt, pktLen, tunnelId));

  // Verify tunnelId = SHA256(x25519Pub || ed25519Pub || interfaceHash)
  uint8_t idMat[96]{};
  std::memcpy(idMat, id.x25519Pub, 32U);
  std::memcpy(idMat + 32U, id.ed25519Pub, 32U);
  std::memcpy(idMat + 64U, ifHash, 32U);
  uint8_t expectedTid[32]{};
  crypto::sha256(idMat, sizeof(idMat), expectedTid);
  TEST_ASSERT_EQUAL_MEMORY(expectedTid, tunnelId, 32U);

  // Tampering with signature must fail verification
  pkt[pktLen - 1U] ^= 0x01U;
  TEST_ASSERT_FALSE(verifyTunnelSynthesizePacket(pkt, pktLen, nullptr));
}

static void test_gateway_tcp_path_auto_probe_and_nexthop_update() {
  const uint32_t nowSec = 1800000000U;
  // 1. Fresh TCP peer (<120s) forwards immediately without holding/probing
  TEST_ASSERT_FALSE(shouldProbeTcpPathBeforeGatewayForward(true, true, nowSec - 60U, nowSec,
                                                           50000U, 0U, false));
  // 2. Unknown peer (e.g. gateway rebooted) probes TCP path first
  TEST_ASSERT_TRUE(shouldProbeTcpPathBeforeGatewayForward(false, false, 0U, nowSec,
                                                          50000U, 0U, false));
  // 3. Stale TCP peer (>120s, e.g. Columba closed and reopened) probes TCP path first
  TEST_ASSERT_TRUE(shouldProbeTcpPathBeforeGatewayForward(true, true, nowSec - 180U, nowSec,
                                                          50000U, 0U, false));
  // 4. Stale LoRa peer moving to TCP probes TCP path first
  TEST_ASSERT_TRUE(shouldProbeTcpPathBeforeGatewayForward(true, false, nowSec - 30U, nowSec,
                                                          50000U, 0U, false));
  // 5. Same destination within 15s cooldown skips duplicate probe, different destination still probes
  TEST_ASSERT_FALSE(shouldProbeTcpPathBeforeGatewayForward(false, false, 0U, nowSec,
                                                           60000U, 50000U, true));
  TEST_ASSERT_TRUE(shouldProbeTcpPathBeforeGatewayForward(false, false, 0U, nowSec,
                                                          60000U, 50000U, false));
  TEST_ASSERT_TRUE(shouldProbeTcpPathBeforeGatewayForward(false, false, 0U, nowSec,
                                                          66000U, 50000U, true));

  // 6. Verify updateForwardedPacketNextHop upgrades HEADER_1->HEADER_2 & patches HEADER_2
  //    while preserving hops and canonical packetHash.
  uint8_t dst[kTruncHashLen]{}, hopA[kTruncHashLen]{}, hopB[kTruncHashLen]{};
  for (size_t i = 0; i < kTruncHashLen; ++i) {
    dst[i] = static_cast<uint8_t>(0x10U + i);
    hopA[i] = static_cast<uint8_t>(0xA0U + i);
    hopB[i] = static_cast<uint8_t>(0xB0U + i);
  }
  const uint8_t payload[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  uint8_t buf[kMtu]{};
  const uint8_t flags = packFlags(kHeader1, 0U, kTransportBroadcast, kDestSingle, kPktData);
  size_t len = buildPacketHeader1(flags, 2U, dst, kCtxNone, payload, sizeof(payload), buf,
                                  sizeof(buf));
  TEST_ASSERT_GREATER_THAN_UINT32(0U, static_cast<uint32_t>(len));
  PacketView pvBefore{};
  TEST_ASSERT_TRUE(parsePacket(buf, len, pvBefore));

  TEST_ASSERT_TRUE(updateForwardedPacketNextHop(buf, len, sizeof(buf), hopA));
  PacketView pvH2A{};
  TEST_ASSERT_TRUE(parsePacket(buf, len, pvH2A));
  TEST_ASSERT_TRUE(pvH2A.hasTransportId);
  TEST_ASSERT_EQUAL_UINT8(2U, pvH2A.hops);
  TEST_ASSERT_EQUAL_MEMORY(hopA, pvH2A.transportId, kTruncHashLen);
  TEST_ASSERT_EQUAL_MEMORY(pvBefore.packetHash, pvH2A.packetHash, kFullHashLen);

  TEST_ASSERT_TRUE(updateForwardedPacketNextHop(buf, len, sizeof(buf), hopB));
  PacketView pvH2B{};
  TEST_ASSERT_TRUE(parsePacket(buf, len, pvH2B));
  TEST_ASSERT_EQUAL_UINT8(2U, pvH2B.hops);
  TEST_ASSERT_EQUAL_MEMORY(hopB, pvH2B.transportId, kTruncHashLen);
  TEST_ASSERT_EQUAL_MEMORY(pvBefore.packetHash, pvH2B.packetHash, kFullHashLen);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_identity_matches_official_rns_1_6_2);
  RUN_TEST(test_decode_official_rns_announce_with_ratchet);
  RUN_TEST(test_decode_official_rns_token_and_stamped_lxmf_packet);
  RUN_TEST(test_decode_official_link_request_and_build_proof);
  RUN_TEST(test_roundtrip_announce_lxmf_and_proof);
  RUN_TEST(test_hdlc_framing_and_transport_header2_relay);
  RUN_TEST(test_gateway_path_request_stamp_and_link_mtu_clamp);
  RUN_TEST(test_peer_route_lora_to_tcp_transition_policy);
  RUN_TEST(test_rns_hub_backoff_and_public_failover);
  RUN_TEST(test_gateway_lora_to_tcp_forwarding_with_stale_lora_peer);
  RUN_TEST(test_gateway_tcp_path_request_cache_and_lora_fallback);
  RUN_TEST(test_keepalive_auto_announce_and_lxmf_stamp);
  RUN_TEST(test_tunnel_synthesize_packet_matches_rns_1_6_2);
  RUN_TEST(test_gateway_tcp_path_auto_probe_and_nexthop_update);
  return UNITY_END();
}
