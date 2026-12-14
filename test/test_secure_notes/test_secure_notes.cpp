#include <cstring>
#include <unity.h>
#include "lily/core/meshcore_codec.hpp"
#include "lily/core/meshtastic_codec.hpp"
#include "lily/core/secure_note_codec.hpp"

using namespace lily::core;
using namespace lily::core::secnote;

namespace {

void fillDetBytes(uint8_t* dst, size_t len, uint8_t seed) {
  for (size_t i = 0; i < len; ++i) {
    dst[i] = static_cast<uint8_t>((seed * 37U + i * 19U + 11U) & 0xFFU);
  }
}

}  // namespace

void test_peer_e2ee_seal_open_and_signature_verification() {
  // Sender Ed25519 identity
  uint8_t senderSeed[32]{}, senderEdPub[32]{}, senderEdScalar[32]{};
  fillDetBytes(senderSeed, 32, 0x11);
  crypto::ed25519KeypairFromSeed(senderSeed, senderEdPub, senderEdScalar);

  // Recipient X25519 identity (Meshtastic-style) AND Ed25519-derived X25519 (MeshCore-style)
  uint8_t rxXPriv[32]{}, rxXPub[32]{};
  fillDetBytes(rxXPriv, 32, 0x22);
  crypto::x25519Clamp(rxXPriv);
  crypto::x25519PublicFromPrivate(rxXPub, rxXPriv);

  uint8_t salt[16]{}, ephPriv[32]{};
  fillDetBytes(salt, 16, 0x33);
  fillDetBytes(ephPriv, 32, 0x44);

  const char* body =
      "Rendezvous at Ridge Marker 4 at 06:00 local. "
      "Bring spare 18650 batteries, spare antenna, and water filter. "
      "Repeat: Ridge Marker 4 at 06:00 local — zero radio chatter until check-in.";

  SealParams p{};
  p.mode = KeyMode::PeerE2EE;
  p.noteId = 0xA1B2C3D4U;
  p.ttlSec = 3600U;
  p.burnAfterRead = true;
  p.signNote = true;
  p.recipientX25519Pub32 = rxXPub;
  p.passphrase = "alpha-77";
  p.senderEdSeed32 = senderSeed;
  p.senderEdPub32 = senderEdPub;
  p.salt16 = salt;
  p.ephPriv32 = ephPriv;
  p.title = "Field Rendezvous";
  p.senderName = "DevsecNode";
  p.body = body;

  uint8_t blob[kMaxEnvelopeBytes]{};
  const size_t blobLen = sealNote(p, blob, sizeof(blob));
  TEST_ASSERT_GREATER_THAN_UINT32(kHeaderSize + kTagSize, blobLen);

  EnvelopeHeader hdr{};
  TEST_ASSERT_TRUE(parseEnvelopeHeader(blob, blobLen, hdr));
  TEST_ASSERT_FALSE(hdr.isSealedDrop());
  TEST_ASSERT_TRUE(hdr.needsPassphrase());
  TEST_ASSERT_TRUE(hdr.isBurnAfterRead());
  TEST_ASSERT_TRUE(hdr.isSigned());
  TEST_ASSERT_TRUE(hdr.isCompressed());  // Repetitive prose should compress nicely
  TEST_ASSERT_EQUAL_UINT32(0xA1B2C3D4U, hdr.noteId);
  TEST_ASSERT_EQUAL_UINT32(3600U, hdr.ttlSec);

  // Correct key + passphrase succeeds and verifies Ed25519 signature
  OpenedNote opened{};
  TEST_ASSERT_TRUE(openNote(blob, blobLen, rxXPriv, nullptr, "alpha-77", opened));
  TEST_ASSERT_EQUAL_STRING("Field Rendezvous", opened.title);
  TEST_ASSERT_EQUAL_STRING("DevsecNode", opened.senderName);
  TEST_ASSERT_EQUAL_STRING(body, opened.body);
  TEST_ASSERT_TRUE(opened.signaturePresent);
  TEST_ASSERT_TRUE(opened.signatureValid);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(senderEdPub, opened.senderEdPub32, 32);

  // Abuse case 1: wrong passphrase must fail
  TEST_ASSERT_FALSE(openNote(blob, blobLen, rxXPriv, nullptr, "wrong-pass", opened));
  TEST_ASSERT_EQUAL_STRING("", opened.body);

  // Abuse case 2: missing passphrase must fail
  TEST_ASSERT_FALSE(openNote(blob, blobLen, rxXPriv, nullptr, "", opened));

  // Abuse case 3: wrong recipient private key must fail
  uint8_t attackerPriv[32]{};
  fillDetBytes(attackerPriv, 32, 0x99);
  crypto::x25519Clamp(attackerPriv);
  TEST_ASSERT_FALSE(openNote(blob, blobLen, attackerPriv, nullptr, "alpha-77", opened));

  // Abuse case 4: tampering with BurnAfterRead flag in header MUST fail AEAD!
  uint8_t tamperedFlag[kMaxEnvelopeBytes]{};
  std::memcpy(tamperedFlag, blob, blobLen);
  tamperedFlag[5] &= static_cast<uint8_t>(~kFlagBurnAfterRead);
  TEST_ASSERT_FALSE(openNote(tamperedFlag, blobLen, rxXPriv, nullptr, "alpha-77", opened));

  // Abuse case 5: tampering with TTL in header MUST fail AEAD!
  uint8_t tamperedTtl[kMaxEnvelopeBytes]{};
  std::memcpy(tamperedTtl, blob, blobLen);
  tamperedTtl[12] ^= 0xFFU;
  TEST_ASSERT_FALSE(openNote(tamperedTtl, blobLen, rxXPriv, nullptr, "alpha-77", opened));

  // Abuse case 6: flipping 1 bit in ciphertext MUST fail AEAD!
  uint8_t tamperedCipher[kMaxEnvelopeBytes]{};
  std::memcpy(tamperedCipher, blob, blobLen);
  tamperedCipher[kHeaderSize + 5] ^= 0x01U;
  TEST_ASSERT_FALSE(openNote(tamperedCipher, blobLen, rxXPriv, nullptr, "alpha-77", opened));
}

void test_meshcore_ed25519_key_conversion_and_sealed_drop() {
  // MeshCore peer publishes Ed25519 pubkey; sender converts to X25519, receiver decrypts via alt scalar
  uint8_t peerSeed[32]{}, peerEdPub[32]{}, peerEdScalar[32]{}, peerXPub[32]{};
  fillDetBytes(peerSeed, 32, 0x55);
  crypto::ed25519KeypairFromSeed(peerSeed, peerEdPub, peerEdScalar);
  crypto::ed25519PubToX25519(peerXPub, peerEdPub);

  uint8_t dummyPrimaryPriv[32]{};
  fillDetBytes(dummyPrimaryPriv, 32, 0x66);
  crypto::x25519Clamp(dummyPrimaryPriv);

  uint8_t salt[16]{}, ephPriv[32]{};
  fillDetBytes(salt, 16, 0x77);
  fillDetBytes(ephPriv, 32, 0x88);

  SealParams mc{};
  mc.mode = KeyMode::PeerE2EE;
  mc.noteId = 0x11223344U;
  mc.ttlSec = 300U;
  mc.burnAfterRead = false;
  mc.signNote = false;
  mc.recipientX25519Pub32 = peerXPub;
  mc.salt16 = salt;
  mc.ephPriv32 = ephPriv;
  mc.title = "MC Drop";
  mc.senderName = "TDeck";
  mc.body = "Short MeshCore E2EE note.";

  uint8_t blob[kMaxEnvelopeBytes]{};
  const size_t blobLen = sealNote(mc, blob, sizeof(blob));
  TEST_ASSERT_GREATER_THAN_UINT32(kHeaderSize + kTagSize, blobLen);

  // Receiver passes both Meshtastic X25519 priv AND MeshCore Ed25519 scalar -> auto-decrypts!
  OpenedNote out{};
  TEST_ASSERT_TRUE(openNote(blob, blobLen, dummyPrimaryPriv, peerEdScalar, nullptr, out));
  TEST_ASSERT_EQUAL_STRING("MC Drop", out.title);
  TEST_ASSERT_EQUAL_STRING("Short MeshCore E2EE note.", out.body);
  TEST_ASSERT_FALSE(out.header.isBurnAfterRead());

  // SealedDrop mode (passphrase-only broadcast, no recipient public key needed)
  SealParams drop{};
  drop.mode = KeyMode::SealedDrop;
  drop.noteId = 0xCAFEBABEU;
  drop.ttlSec = 86400U;
  drop.burnAfterRead = true;
  drop.signNote = false;
  drop.passphrase = "offgrid-42";
  drop.salt16 = salt;
  drop.ephPriv32 = ephPriv;
  drop.title = "Dead Drop";
  drop.senderName = "Ghost";
  drop.body = "Supply cache under the north oak tree.";

  const size_t dropLen = sealNote(drop, blob, sizeof(blob));
  TEST_ASSERT_GREATER_THAN_UINT32(kHeaderSize + kTagSize, dropLen);

  TEST_ASSERT_FALSE(openNote(blob, dropLen, nullptr, nullptr, "wrong", out));
  TEST_ASSERT_TRUE(openNote(blob, dropLen, nullptr, nullptr, "offgrid-42", out));
  TEST_ASSERT_TRUE(out.header.isSealedDrop());
  TEST_ASSERT_TRUE(out.header.isBurnAfterRead());
  TEST_ASSERT_EQUAL_STRING("Dead Drop", out.title);
  TEST_ASSERT_EQUAL_STRING("Supply cache under the north oak tree.", out.body);

  // Armored OGSN1:<base64> roundtrip
  char armor[3200]{};
  const size_t armorLen = encodeArmoredBlob(blob, dropLen, armor, sizeof(armor));
  TEST_ASSERT_GREATER_THAN_UINT32(20U, armorLen);
  TEST_ASSERT_EQUAL_INT(0, std::strncmp(armor, "OGSN1:", 6));

  uint8_t decodedBlob[kMaxEnvelopeBytes]{};
  const size_t decLen = decodeArmoredBlob(armor, decodedBlob, sizeof(decodedBlob));
  TEST_ASSERT_EQUAL_UINT32(dropLen, decLen);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(blob, decodedBlob, dropLen);
}

void test_chunk_reassembly_ack_bitmap_and_transports() {
  uint8_t salt[16]{}, ephPriv[32]{};
  fillDetBytes(salt, 16, 0xA1);
  fillDetBytes(ephPriv, 32, 0xB2);

  // Construct a ~640-byte pseudo-random printable payload that spans >= 4 128B LoRa chunks
  char bigBody[650]{};
  uint32_t rng = 0x13579BDFU;
  for (size_t i = 0; i < 640; ++i) {
    rng = rng * 1664525U + 1013904223U;
    bigBody[i] = static_cast<char>(33 + ((rng >> 16) % 90));
  }
  bigBody[640] = '\0';

  SealParams p{};
  p.mode = KeyMode::SealedDrop;
  p.noteId = 0x55667788U;
  p.ttlSec = 3600U;
  p.burnAfterRead = true;
  p.signNote = false;
  p.passphrase = "chunk-test";
  p.salt16 = salt;
  p.ephPriv32 = ephPriv;
  p.title = "Multi-Chunk";
  p.senderName = "Alpha";
  p.body = bigBody;

  uint8_t blob[kMaxEnvelopeBytes]{};
  const size_t blobLen = sealNote(p, blob, sizeof(blob));
  const uint8_t nChunks = computeChunkCount(blobLen);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT8(4U, nChunks);
  TEST_ASSERT_LESS_OR_EQUAL_UINT8(kMaxChunks, nChunks);

  // Reassemble chunks delivered out-of-order across Meshtastic PrivateApp & MeshCore GrpData!
  uint8_t reassembled[kMaxEnvelopeBytes]{};
  size_t reassembledLen = 0U;
  uint16_t rxMask = 0U;

  MeshChannel mtCh{};
  mtCh.id = 0;
  mtCh.protocol = MeshProtocol::Meshtastic;
  std::strcpy(mtCh.name, "LongFast");
  const uint8_t aq = 0x01;
  meshtastic::expandPsk(&aq, 1, mtCh.psk, mtCh.pskLen);
  mtCh.hashByte = meshtastic::computeChannelHash(mtCh.name, mtCh.psk, mtCh.pskLen);

  for (int i = nChunks - 1; i >= 0; --i) {
    uint8_t chunkFrame[kChunkFrameMax]{};
    const size_t cLen =
        encodeChunkFrame(p.noteId, static_cast<uint8_t>(i), nChunks, true, blob, blobLen,
                         chunkFrame, sizeof(chunkFrame));
    TEST_ASSERT_GREATER_THAN_UINT32(kChunkHeaderSize, cLen);

    // Wrap even chunks in Meshtastic PRIVATE_APP (256), odd chunks in MeshCore GrpData (0x06)
    const uint8_t* receivedWire = nullptr;
    size_t receivedWireLen = 0U;
    meshtastic::DecodedPacket mtDec{};
    meshcore::FrameView mcFv{};
    uint8_t airBuf[255]{};

    if ((i & 1) == 0) {
      const size_t airLen = meshtastic::encodePrivateAppPacket(
          0x12345678U, meshtastic::kBroadcastAddr, 0x9000U + static_cast<uint32_t>(i), mtCh,
          chunkFrame, cLen, airBuf, sizeof(airBuf));
      TEST_ASSERT_GREATER_THAN_UINT32(meshtastic::kHeaderSize, airLen);
      TEST_ASSERT_TRUE(meshtastic::decodePacket(airBuf, airLen, 0x87654321U, nullptr, nullptr, 0,
                                                &mtCh, 1, mtDec));
      TEST_ASSERT_EQUAL_UINT32(static_cast<uint32_t>(meshtastic::PortNum::PrivateApp),
                               static_cast<uint32_t>(mtDec.port));
      receivedWire = mtDec.rawPayload;
      receivedWireLen = mtDec.rawPayloadLen;
    } else {
      const size_t airLen =
          meshcore::encodeGrpDataPacket(chunkFrame, cLen, airBuf, sizeof(airBuf));
      TEST_ASSERT_EQUAL_UINT32(2U + cLen, airLen);
      TEST_ASSERT_TRUE(meshcore::parseFrame(airBuf, airLen, mcFv));
      TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(meshcore::PayloadType::GrpData),
                              static_cast<uint8_t>(mcFv.payloadType));
      receivedWire = mcFv.payload;
      receivedWireLen = mcFv.payloadLen;
    }

    ChunkView cv{};
    TEST_ASSERT_TRUE(decodeChunkOrAckFrame(receivedWire, receivedWireLen, cv));
    TEST_ASSERT_FALSE(cv.isAck);
    TEST_ASSERT_EQUAL_UINT32(p.noteId, cv.noteId);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(i), cv.chunkIdx);
    const size_t off = static_cast<size_t>(cv.chunkIdx) * kChunkDataMax;
    std::memcpy(reassembled + off, cv.data, cv.dataLen);
    if (off + cv.dataLen > reassembledLen) reassembledLen = off + cv.dataLen;
    rxMask |= static_cast<uint16_t>(1U << cv.chunkIdx);
  }

  TEST_ASSERT_EQUAL_UINT16(fullChunkMask(nChunks), rxMask);
  TEST_ASSERT_EQUAL_UINT32(blobLen, reassembledLen);

  // Verify selective ACK round-trip
  uint8_t ackBuf[kAckFrameSize]{};
  TEST_ASSERT_EQUAL_UINT32(kAckFrameSize,
                           encodeAckFrame(p.noteId, nChunks, rxMask, ackBuf, sizeof(ackBuf)));
  ChunkView ackView{};
  TEST_ASSERT_TRUE(decodeChunkOrAckFrame(ackBuf, sizeof(ackBuf), ackView));
  TEST_ASSERT_TRUE(ackView.isAck);
  TEST_ASSERT_EQUAL_UINT32(p.noteId, ackView.noteId);
  TEST_ASSERT_EQUAL_UINT16(rxMask, ackView.ackBitmask);

  // Verify decrypted note matches original byte-for-byte
  OpenedNote opened{};
  TEST_ASSERT_TRUE(openNote(reassembled, reassembledLen, nullptr, nullptr, "chunk-test", opened));
  TEST_ASSERT_EQUAL_STRING("Multi-Chunk", opened.title);
  TEST_ASSERT_EQUAL_STRING(bigBody, opened.body);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_peer_e2ee_seal_open_and_signature_verification);
  RUN_TEST(test_meshcore_ed25519_key_conversion_and_sealed_drop);
  RUN_TEST(test_chunk_reassembly_ack_bitmap_and_transports);
  return UNITY_END();
}
