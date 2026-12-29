#include <cstring>
#include <unity.h>
#include "lily/core/web_console_types.hpp"

using namespace lily::core::web;

void test_web_config_sanitization_and_pin() {
  auto cfg = defaultWebConsoleConfig();
  TEST_ASSERT_TRUE(cfg.enabled);
  TEST_ASSERT_FALSE(cfg.pinEnabled);
  TEST_ASSERT_EQUAL_STRING("2468", cfg.pin);
  TEST_ASSERT_EQUAL_STRING("offgrid", cfg.hostname);
  TEST_ASSERT_TRUE(isValidPin("1234"));
  TEST_ASSERT_TRUE(isValidPin("987654"));
  TEST_ASSERT_FALSE(isValidPin("123"));
  TEST_ASSERT_FALSE(isValidPin("1234567"));
  TEST_ASSERT_FALSE(isValidPin("12a4"));

  std::strcpy(cfg.pin, "bad!");
  std::strcpy(cfg.hostname, "My OffGrid-Node!!");
  std::strcpy(cfg.apPass, "short");
  cfg = sanitizeWebConsoleConfig(cfg);
  TEST_ASSERT_EQUAL_STRING("2468", cfg.pin);
  TEST_ASSERT_EQUAL_STRING("myoffgrid-node", cfg.hostname);
  TEST_ASSERT_EQUAL_STRING("offgrid88", cfg.apPass);

  // Open SoftAP (empty password) is valid
  cfg.apPass[0] = '\0';
  cfg = sanitizeWebConsoleConfig(cfg);
  TEST_ASSERT_EQUAL_STRING("", cfg.apPass);

  TEST_ASSERT_TRUE(verifyConstantTime("2468", "2468"));
  TEST_ASSERT_FALSE(verifyConstantTime("2468", "2469"));
  TEST_ASSERT_FALSE(verifyConstantTime("2468", "24680"));
  TEST_ASSERT_FALSE(verifyConstantTime("", ""));
}

void test_json_escape_and_flat_parser() {
  char esc[64]{};
  jsonEscape("Hi \"Off Grid\"\n\\dev", esc, sizeof(esc));
  TEST_ASSERT_EQUAL_STRING("Hi \\\"Off Grid\\\"\\n\\\\dev", esc);

  const char* body =
      R"({"nodeName":"Devsec \"T-Deck\"","brightness":85,"silent":true,"freqMhz":908.75,"nested":{"a":1},"pin":"13579"})";
  const size_t len = std::strlen(body);

  char strOut[48]{};
  TEST_ASSERT_TRUE(jsonGetString(body, len, "nodeName", strOut, sizeof(strOut)));
  TEST_ASSERT_EQUAL_STRING("Devsec \"T-Deck\"", strOut);

  int64_t bri = 0;
  TEST_ASSERT_TRUE(jsonGetInt(body, len, "brightness", bri));
  TEST_ASSERT_EQUAL_INT64(85, bri);

  bool silent = false;
  TEST_ASSERT_TRUE(jsonGetBool(body, len, "silent", silent));
  TEST_ASSERT_TRUE(silent);

  double freq = 0.0;
  TEST_ASSERT_TRUE(jsonGetDouble(body, len, "freqMhz", freq));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 908.75f, static_cast<float>(freq));

  TEST_ASSERT_TRUE(jsonGetString(body, len, "pin", strOut, sizeof(strOut)));
  TEST_ASSERT_EQUAL_STRING("13579", strOut);

  TEST_ASSERT_FALSE(jsonHasKey(body, len, "missing"));

  // Cookie & safe SD path helpers
  char tok[48]{};
  TEST_ASSERT_TRUE(extractCookieToken("theme=dark; offgrid_sid=abc123def456; foo=bar", tok,
                                      sizeof(tok)));
  TEST_ASSERT_EQUAL_STRING("abc123def456", tok);

  TEST_ASSERT_TRUE(isSafeSdPath("/apps/snake/main.lua"));
  TEST_ASSERT_FALSE(isSafeSdPath("/apps/../secrets"));
  TEST_ASSERT_FALSE(isSafeSdPath("relative/path"));

  TEST_ASSERT_TRUE(isSafeSlug("dark"));
  TEST_ASSERT_TRUE(isSafeSlug("my_app-01"));
  TEST_ASSERT_FALSE(isSafeSlug(""));
  TEST_ASSERT_FALSE(isSafeSlug("../dark"));
  TEST_ASSERT_FALSE(isSafeSlug("a/b"));

  const char* subPtr = nullptr;
  size_t subLen = 0;
  TEST_ASSERT_TRUE(jsonGetObject(body, len, "nested", subPtr, subLen));
  int64_t aVal = 0;
  TEST_ASSERT_TRUE(jsonGetInt(subPtr, subLen, "a", aVal));
  TEST_ASSERT_EQUAL_INT64(1, aVal);

  // Verify jsonEscape drops broken trailing UTF-8 bytes while preserving valid multi-byte UTF-8
  char escUtf8[64]{};
  jsonEscape("cross \xE2\x9C\x9D\xEF", escUtf8, sizeof(escUtf8));
  TEST_ASSERT_EQUAL_STRING("cross \xE2\x9C\x9D", escUtf8);
  jsonEscape("ok \xF0\x9F\x9A\x80!", escUtf8, sizeof(escUtf8));
  TEST_ASSERT_EQUAL_STRING("ok \xF0\x9F\x9A\x80!", escUtf8);
}

void test_mirror_rle_encoder() {
  // Solid + striped 16x8 RGB565 test frame compresses well with OGF1 RLE
  uint16_t px[16 * 8]{};
  for (size_t i = 0; i < 64; ++i) px[i] = 0x1234U;
  for (size_t i = 64; i < 128; ++i) px[i] = 0xF800U;
  uint8_t out[8 + sizeof(px) + 16]{};
  const size_t n = encodeMirrorFrameRgb565(px, 16, 8, out, sizeof(out));
  TEST_ASSERT_EQUAL_UINT32(8U + 6U, n);
  TEST_ASSERT_EQUAL_UINT8('O', out[0]);
  TEST_ASSERT_EQUAL_UINT8('G', out[1]);
  TEST_ASSERT_EQUAL_UINT8('F', out[2]);
  TEST_ASSERT_EQUAL_UINT8('1', out[3]);
  TEST_ASSERT_EQUAL_UINT8(64U, out[8]);
  TEST_ASSERT_EQUAL_UINT8(0x34U, out[9]);
  TEST_ASSERT_EQUAL_UINT8(0x12U, out[10]);

  // High-entropy unique pixels cleanly fall back to OGF0 raw RGB565
  for (size_t i = 0; i < 128; ++i) px[i] = static_cast<uint16_t>(i * 513U + 7U);
  const size_t nRaw = encodeMirrorFrameRgb565(px, 16, 8, out, sizeof(out));
  TEST_ASSERT_EQUAL_UINT32(8U + 256U, nRaw);
  TEST_ASSERT_EQUAL_UINT8('0', out[3]);

  // Wrap-safe inactivity timeout check: activity slightly newer than tick timestamp must NEVER underflow
  TEST_ASSERT_FALSE(isMirrorSessionIdle(10000U, 10002U, 20000U));
  TEST_ASSERT_FALSE(isMirrorSessionIdle(10000U, 10250U, 20000U));
  TEST_ASSERT_FALSE(isMirrorSessionIdle(29999U, 10000U, 20000U));
  TEST_ASSERT_TRUE(isMirrorSessionIdle(30000U, 10000U, 20000U));
  // 32-bit millis() wraparound (49.7 days)
  TEST_ASSERT_FALSE(isMirrorSessionIdle(0x00000010U, 0xFFFFFFF0U, 20000U));
  TEST_ASSERT_TRUE(isMirrorSessionIdle(0x00004E20U, 0xFFFFFFF0U, 20000U));
}

void test_ota_esp32s3_header_and_sha256_validation() {
  uint8_t hdr[kOtaHeaderProbeBytes]{};
  hdr[0] = kEspImageMagic;
  hdr[1] = 6U;  // 6 segments
  hdr[12] = static_cast<uint8_t>(kEspChipIdEsp32S3 & 0xFFU);
  hdr[13] = static_cast<uint8_t>((kEspChipIdEsp32S3 >> 8) & 0xFFU);
  hdr[32] = 0x32U;
  hdr[33] = 0x54U;
  hdr[34] = 0xCDU;
  hdr[35] = 0xABU;
  std::memcpy(hdr + 48, "0.8.1", 5);
  std::memcpy(hdr + 144, "v6.1.1", 6);

  const auto okProbe = probeEsp32S3FirmwareHeader(hdr, sizeof(hdr));
  TEST_ASSERT_TRUE(okProbe.valid);
  TEST_ASSERT_EQUAL_UINT16(kEspChipIdEsp32S3, okProbe.chipId);
  TEST_ASSERT_EQUAL_STRING("0.8.1", okProbe.appVersion);
  TEST_ASSERT_EQUAL_STRING("v6.1.1", okProbe.idfVersion);

  // Truncated header rejected
  TEST_ASSERT_FALSE(probeEsp32S3FirmwareHeader(hdr, 128).valid);

  // Wrong magic (e.g. JSON or PNG file) rejected
  uint8_t badMagic[kOtaHeaderProbeBytes]{};
  std::memcpy(badMagic, hdr, sizeof(hdr));
  badMagic[0] = '{';
  TEST_ASSERT_FALSE(probeEsp32S3FirmwareHeader(badMagic, sizeof(badMagic)).valid);

  // Wrong target chip (e.g. ESP32-C3 = 0x0005 or ESP32 = 0x0000) rejected
  uint8_t badChip[kOtaHeaderProbeBytes]{};
  std::memcpy(badChip, hdr, sizeof(hdr));
  badChip[12] = 0x05U;
  badChip[13] = 0x00U;
  TEST_ASSERT_FALSE(probeEsp32S3FirmwareHeader(badChip, sizeof(badChip)).valid);

  // Missing app descriptor magic (e.g. bootloader or partition table binary) rejected
  uint8_t badDesc[kOtaHeaderProbeBytes]{};
  std::memcpy(badDesc, hdr, sizeof(hdr));
  badDesc[32] = 0x00U;
  TEST_ASSERT_FALSE(probeEsp32S3FirmwareHeader(badDesc, sizeof(badDesc)).valid);

  // SHA-256 hex validation & constant-time case-insensitive match
  const char* shaLower = "3f176258874a41aa01f469aa7b6f8084d10bdd00481227442a009a7a511c01c8";
  const char* shaUpper = "3F176258874A41AA01F469AA7B6F8084D10BDD00481227442A009A7A511C01C8";
  const char* shaDiff  = "3f176258874a41aa01f469aa7b6f8084d10bdd00481227442a009a7a511c01c9";
  TEST_ASSERT_TRUE(isValidSha256Hex(shaLower));
  TEST_ASSERT_TRUE(isValidSha256Hex(shaUpper));
  TEST_ASSERT_FALSE(isValidSha256Hex("deadbeef"));
  TEST_ASSERT_FALSE(isValidSha256Hex("zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz"));
  TEST_ASSERT_TRUE(sha256HexEqualCaseInsensitive(shaLower, shaUpper));
  TEST_ASSERT_FALSE(sha256HexEqualCaseInsensitive(shaLower, shaDiff));

  // Safe SD OTA .bin path validation
  TEST_ASSERT_TRUE(isSafeOtaBinPath("/firmware/offgrid-0.9.0.bin"));
  TEST_ASSERT_TRUE(isSafeOtaBinPath("/FIRMWARE.BIN"));
  TEST_ASSERT_FALSE(isSafeOtaBinPath("/firmware/../evil.bin"));
  TEST_ASSERT_FALSE(isSafeOtaBinPath("/firmware/readme.txt"));
  TEST_ASSERT_FALSE(isSafeOtaBinPath("relative.bin"));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_web_config_sanitization_and_pin);
  RUN_TEST(test_json_escape_and_flat_parser);
  RUN_TEST(test_mirror_rle_encoder);
  RUN_TEST(test_ota_esp32s3_header_and_sha256_validation);
  return UNITY_END();
}
