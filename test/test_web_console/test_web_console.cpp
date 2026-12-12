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
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_web_config_sanitization_and_pin);
  RUN_TEST(test_json_escape_and_flat_parser);
  return UNITY_END();
}
