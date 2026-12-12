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
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_web_config_sanitization_and_pin);
  RUN_TEST(test_json_escape_and_flat_parser);
  RUN_TEST(test_mirror_rle_encoder);
  return UNITY_END();
}
