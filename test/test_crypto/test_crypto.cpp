#include <unity.h>
#include <cstring>

#include "lily/core/crypto_primitives.hpp"
#include "lily/core/curve25519.hpp"

using namespace lily::core::crypto;

void test_sha256_and_hmac_rfc_vectors() {
  // FIPS 180-4 SHA-256("abc")
  uint8_t dig[32]{};
  sha256(reinterpret_cast<const uint8_t*>("abc"), 3, dig);
  uint8_t exp[32]{};
  TEST_ASSERT_EQUAL_UINT32(
      32, hexDecode("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", exp, 32));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(exp, dig, 32);

  // RFC 4231 Test Case 2: HMAC-SHA256("Jefe", "what do ya want for nothing?")
  const char* key = "Jefe";
  const char* msg = "what do ya want for nothing?";
  hmacSha256(reinterpret_cast<const uint8_t*>(key), 4, reinterpret_cast<const uint8_t*>(msg),
             std::strlen(msg), dig);
  TEST_ASSERT_EQUAL_UINT32(
      32, hexDecode("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", exp, 32));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(exp, dig, 32);

  // MeshCore #public hash == 0x11 and #test KDF == 9cd8fcf22a47333b591d96a2b848b73f
  uint8_t pubKey[16]{};
  TEST_ASSERT_EQUAL_UINT32(16, hexDecode("8b3387e9c5cdea6ac9e5edbaa115cd72", pubKey, 16));
  sha256(pubKey, 16, dig);
  TEST_ASSERT_EQUAL_HEX8(0x11, dig[0]);

  sha256(reinterpret_cast<const uint8_t*>("#test"), 5, dig);
  uint8_t expTest[16]{};
  TEST_ASSERT_EQUAL_UINT32(16, hexDecode("9cd8fcf22a47333b591d96a2b848b73f", expTest, 16));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expTest, dig, 16);
}

void test_sha512_fips_vector() {
  uint8_t dig[64]{};
  sha512(reinterpret_cast<const uint8_t*>("abc"), 3, dig);
  uint8_t exp[64]{};
  TEST_ASSERT_EQUAL_UINT32(
      64, hexDecode("ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                    "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
                    exp, 64));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(exp, dig, 64);
}

void test_aes_128_256_ecb_ctr_ccm() {
  // FIPS-197 Appendix B AES-128 ECB
  uint8_t key128[16], pt[16], ct[16], dec[16], expCt[16];
  hexDecode("2b7e151628aed2a6abf7158809cf4f3c", key128, 16);
  hexDecode("3243f6a8885a308d313198a2e0370734", pt, 16);
  hexDecode("3925841d02dc09fbdc118597196a0b32", expCt, 16);
  TEST_ASSERT_TRUE(aes128EcbEncrypt(key128, pt, ct, 16));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expCt, ct, 16);
  TEST_ASSERT_TRUE(aes128EcbDecrypt(key128, ct, dec, 16));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(pt, dec, 16);

  // FIPS-197 Appendix C.3 AES-256 ECB
  uint8_t key256[32];
  hexDecode("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", key256, 32);
  hexDecode("00112233445566778899aabbccddeeff", pt, 16);
  hexDecode("8ea2b7ca516745bfeafc49904b496089", expCt, 16);
  AesCipher aes;
  TEST_ASSERT_TRUE(aes.init(key256, 32));
  aes.encryptBlock(pt, ct);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expCt, ct, 16);
  aes.decryptBlock(ct, dec);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(pt, dec, 16);

  // AES-256-CTR multi-block roundtrip
  const char* msg = "Hello LilyOS SoCal Mesh 908.750 MHz LongTurbo!";
  const size_t len = std::strlen(msg);
  uint8_t nonce16[16]{1, 2, 3, 4, 0, 0, 0, 0, 0xaa, 0xbb, 0xcc, 0xdd, 0, 0, 0, 0};
  uint8_t ctrOut[64]{}, ctrBack[64]{};
  TEST_ASSERT_TRUE(
      aesCtrCrypt(key256, 32, nonce16, reinterpret_cast<const uint8_t*>(msg), ctrOut, len));
  TEST_ASSERT_TRUE(aesCtrCrypt(key256, 32, nonce16, ctrOut, ctrBack, len));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(msg, ctrBack, len);

  // AES-256-CCM roundtrip + tamper rejection
  uint8_t nonce13[13]{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0x00};
  uint8_t ccmCt[64]{}, ccmBack[64]{}, tag8[8]{};
  TEST_ASSERT_TRUE(
      aes256CcmEncrypt(key256, nonce13, reinterpret_cast<const uint8_t*>(msg), len, ccmCt, tag8));
  TEST_ASSERT_TRUE(aes256CcmDecrypt(key256, nonce13, ccmCt, len, tag8, ccmBack));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(msg, ccmBack, len);

  // Flip 1 bit in tag -> must reject
  tag8[3] ^= 0x01U;
  TEST_ASSERT_FALSE(aes256CcmDecrypt(key256, nonce13, ccmCt, len, tag8, ccmBack));
}

void test_x25519_rfc7748_and_ed25519_rfc8032() {
  // RFC 7748 Section 6.1 X25519 Alice/Bob Diffie-Hellman vector
  uint8_t aPriv[32], aPub[32], bPriv[32], bPub[32], sharedAB[32], sharedBA[32], expShared[32];
  hexDecode("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", aPriv, 32);
  hexDecode("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", bPriv, 32);
  hexDecode("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", expShared, 32);

  x25519PublicFromPrivate(aPub, aPriv);
  x25519PublicFromPrivate(bPub, bPriv);
  x25519(sharedAB, aPriv, bPub);
  x25519(sharedBA, bPriv, aPub);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expShared, sharedAB, 32);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expShared, sharedBA, 32);

  // RFC 8032 Section 7.1 Test 1 (empty message)
  uint8_t seed[32], pub[32], expPub[32], sig[64], expSig[64];
  hexDecode("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60", seed, 32);
  hexDecode("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", expPub, 32);
  hexDecode("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
            "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b",
            expSig, 64);

  uint8_t scalarA[32]{};
  ed25519KeypairFromSeed(seed, pub, scalarA);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expPub, pub, 32);

  ed25519Sign(seed, pub, nullptr, 0, sig);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expSig, sig, 64);
  TEST_ASSERT_TRUE(ed25519Verify(pub, nullptr, 0, sig));

  // Tampered signature must fail
  sig[10] ^= 0x80U;
  TEST_ASSERT_FALSE(ed25519Verify(pub, nullptr, 0, sig));

  // Ed25519->X25519 conversion consistency (MeshCore DM shared secret compatibility)
  uint8_t seedB[32]{0x42, 0x13, 0x37};
  uint8_t pubB[32]{}, scalarB[32]{}, xPubA[32]{}, xPubB[32]{}, mcSh1[32]{}, mcSh2[32]{};
  ed25519KeypairFromSeed(seedB, pubB, scalarB);
  ed25519PubToX25519(xPubA, pub);
  ed25519PubToX25519(xPubB, pubB);
  x25519(mcSh1, scalarA, xPubB);
  x25519(mcSh2, scalarB, xPubA);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(mcSh1, mcSh2, 32);
}

void test_base64_and_hex_roundtrip() {
  uint8_t decoded[32]{};
  size_t dlen = 0;
  // Meshtastic AQ== -> 1 byte 0x01
  TEST_ASSERT_TRUE(base64Decode("AQ==", decoded, sizeof(decoded), dlen));
  TEST_ASSERT_EQUAL_UINT32(1, dlen);
  TEST_ASSERT_EQUAL_HEX8(0x01, decoded[0]);

  // MeshCore #public base64 -> 8b3387e9c5cdea6ac9e5edbaa115cd72
  TEST_ASSERT_TRUE(base64Decode("izOH6cXN6mrJ5e26oRXNcg==", decoded, sizeof(decoded), dlen));
  TEST_ASSERT_EQUAL_UINT32(16, dlen);
  char hexOut[40]{};
  hexEncode(decoded, dlen, hexOut, sizeof(hexOut));
  TEST_ASSERT_EQUAL_STRING("8b3387e9c5cdea6ac9e5edbaa115cd72", hexOut);

  char b64Out[40]{};
  base64Encode(decoded, dlen, b64Out, sizeof(b64Out));
  TEST_ASSERT_EQUAL_STRING("izOH6cXN6mrJ5e26oRXNcg==", b64Out);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_sha256_and_hmac_rfc_vectors);
  RUN_TEST(test_sha512_fips_vector);
  RUN_TEST(test_aes_128_256_ecb_ctr_ccm);
  RUN_TEST(test_x25519_rfc7748_and_ed25519_rfc8032);
  RUN_TEST(test_base64_and_hex_roundtrip);
  return UNITY_END();
}
