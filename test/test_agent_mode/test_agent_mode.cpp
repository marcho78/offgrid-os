#include <cstring>
#include <unity.h>
#include "lily/core/agent_types.hpp"

using namespace lily::core::agent;

void test_agent_config_sanitize_and_masking() {
  auto cfg = defaultAgentConfig();
  TEST_ASSERT_FALSE(cfg.enabled);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(AgentProvider::Grok),
                          static_cast<uint8_t>(cfg.provider));
  TEST_ASSERT_EQUAL_STRING("https://api.x.ai/v1/chat/completions", resolveEndpointUrl(cfg));
  TEST_ASSERT_EQUAL_UINT16(200U, cfg.maxReplyChars);

  cfg.provider = AgentProvider::OpenAI;
  TEST_ASSERT_EQUAL_STRING("https://api.openai.com/v1/chat/completions", resolveEndpointUrl(cfg));

  cfg.maxReplyChars = 9999U;
  cfg.publicRandomPct = 180U;
  cfg.peerCooldownSec = 2U;
  std::strcpy(cfg.customUrl, "http://evil.example.com/v1");  // non-LAN plain HTTP rejected!
  cfg = sanitizeAgentConfig(cfg);
  TEST_ASSERT_EQUAL_UINT16(200U, cfg.maxReplyChars);
  TEST_ASSERT_EQUAL_UINT8(100U, cfg.publicRandomPct);
  TEST_ASSERT_EQUAL_UINT16(15U, cfg.peerCooldownSec);
  TEST_ASSERT_EQUAL_STRING("", cfg.customUrl);

  // LAN plain HTTP & public HTTPS allowed
  TEST_ASSERT_TRUE(isSafeEndpointUrl("https://api.x.ai/v1/chat/completions"));
  TEST_ASSERT_TRUE(isSafeEndpointUrl("http://192.168.1.50:11434/v1/chat/completions"));
  TEST_ASSERT_FALSE(isSafeEndpointUrl("file:///etc/passwd"));

  // API key masking never leaks middle secret
  char masked[32]{};
  maskApiKey("xai-1234567890abcdefghijklmnop9a2f", masked, sizeof(masked));
  TEST_ASSERT_EQUAL_STRING("xai-...9a2f", masked);
  maskApiKey("sk-proj-secretsecretsecret7788", masked, sizeof(masked));
  TEST_ASSERT_EQUAL_STRING("sk-...7788", masked);
  maskApiKey("short", masked, sizeof(masked));
  TEST_ASSERT_EQUAL_STRING("****", masked);
}

void test_trigger_classifier_and_anti_loop() {
  auto cfg = defaultAgentConfig();
  cfg.enabled = true;
  cfg.replyDms = true;
  cfg.replyMentions = true;
  cfg.replyPublicRandom = true;
  cfg.publicRandomPct = 20U;

  // DM triggers DirectMessage
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(TriggerKind::DirectMessage),
      static_cast<uint8_t>(classifyTrigger(false, "Hey are you around?", "DevsecAI", "DEVS", cfg, 95)));

  // Channel @mention triggers Mention even when rng >= publicRandomPct
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(TriggerKind::Mention),
      static_cast<uint8_t>(classifyTrigger(true, "yo @DevsecAI how is signal?", "DevsecAI", "DEVS", cfg, 99)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(TriggerKind::Mention),
      static_cast<uint8_t>(classifyTrigger(true, "ping @devs check", "DevsecAI", "DEVS", cfg, 99)));

  // Public random triggers only when rng < publicRandomPct
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(TriggerKind::PublicRandom),
      static_cast<uint8_t>(classifyTrigger(true, "Anyone on 927.875 tonight?", "DevsecAI", "DEVS", cfg, 10)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(TriggerKind::None),
      static_cast<uint8_t>(classifyTrigger(true, "Anyone on 927.875 tonight?", "DevsecAI", "DEVS", cfg, 25)));

  // Anti-loop: never reply to [Auto] or [AI] tagged messages
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(TriggerKind::None),
      static_cast<uint8_t>(classifyTrigger(false, "[Auto] Away right now", "DevsecAI", "DEVS", cfg, 0)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<uint8_t>(TriggerKind::None),
      static_cast<uint8_t>(classifyTrigger(true, "[AI] Hello!", "DevsecAI", "DEVS", cfg, 0)));
}

void test_openai_and_grok_json_request_and_response_parser() {
  auto cfg = defaultAgentConfig();
  cfg.provider = AgentProvider::Grok;
  cfg.maxReplyChars = 200U;

  ContextTurn hist[2]{};
  hist[0].fromSelf = false;
  std::strcpy(hist[0].sender, "Alex");
  std::strcpy(hist[0].text, "Hey you copy?");
  hist[1].fromSelf = true;
  std::strcpy(hist[1].text, "Loud and clear!");

  char reqBuf[2048]{};
  const size_t rLen = buildChatCompletionRequest(cfg, "DevsecAI", "#public", TriggerKind::Mention,
                                                 hist, 2, "Alex", "What's your antenna?", reqBuf,
                                                 sizeof(reqBuf));
  TEST_ASSERT_GREATER_THAN_UINT32(100U, rLen);
  TEST_ASSERT_NOT_NULL(std::strstr(reqBuf, "\"model\":\"grok-3-mini\""));
  TEST_ASSERT_NOT_NULL(std::strstr(reqBuf, "do NOT pad replies to fill the limit"));
  TEST_ASSERT_NOT_NULL(std::strstr(reqBuf, "NEVER exceed 200 characters max"));
  TEST_ASSERT_NOT_NULL(std::strstr(reqBuf, "Alex: What's your antenna?"));

  // Grok-3-mini response WITH reasoning_content BEFORE content (must extract content, not reasoning!)
  const char* grokResp =
      R"({"id":"cmpl-1","choices":[{"index":0,"message":{"role":"assistant","reasoning_content":"think step 1","content":"Running a 915MHz whip on the T-Deck Plus \u2014 signal\u2019s solid here!"}}]})";
  char content[600]{};
  TEST_ASSERT_TRUE(extractAssistantContent(grokResp, std::strlen(grokResp), content, sizeof(content)));
  TEST_ASSERT_EQUAL_STRING("Running a 915MHz whip on the T-Deck Plus - signal's solid here!", content);

  // Error extraction
  const char* errResp = R"({"error":{"message":"Incorrect API key provided","type":"invalid_request_error"}})";
  char errOut[128]{};
  TEST_ASSERT_TRUE(extractApiErrorMessage(errResp, std::strlen(errResp), errOut, sizeof(errOut)));
  TEST_ASSERT_EQUAL_STRING("Incorrect API key provided", errOut);

  // Minimal key-test ping request
  char keyReq[256]{};
  const size_t kLen = buildKeyTestRequest("gpt-4o-mini", keyReq, sizeof(keyReq));
  TEST_ASSERT_GREATER_THAN_UINT32(40U, kLen);
  TEST_ASSERT_NOT_NULL(std::strstr(keyReq, "\"model\":\"gpt-4o-mini\""));
  TEST_ASSERT_NOT_NULL(std::strstr(keyReq, "\"max_tokens\":64"));
}

void test_lora_reply_splitter_up_to_200_chars() {
  // Short reply -> single chunk
  const auto s1 = splitReplyForLora("Hey! Away from my desk, will ping you back in 20 min.", 200, false);
  TEST_ASSERT_EQUAL_UINT8(1U, s1.count);
  TEST_ASSERT_EQUAL_STRING("Hey! Away from my desk, will ping you back in 20 min.", s1.chunks[0]);

  // Optional [Auto] tag
  const auto sTag = splitReplyForLora("Got it!", 200, true);
  TEST_ASSERT_EQUAL_UINT8(1U, sTag.count);
  TEST_ASSERT_EQUAL_STRING("[Auto] Got it!", sTag.chunks[0]);

  // Over-limit reply -> clamped cleanly to <= 200 chars total and split into <= 2 LoRa chunks <= 154 chars each
  const char* longReply =
      "Good catch! The repeater on Mount Wilson is coming in about minus 88 dBm from my valley spot tonight. "
      "I switched over to MeshCore on 927.875 MHz with SF7 and bandwidth 62.5 kHz and packets have been rock solid. "
      "If you want to run a range test later this evening just drop a ping on public or send a quick direct message.";
  const auto sLong = splitReplyForLora(longReply, 200, false);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT8(1U, sLong.count);
  TEST_ASSERT_LESS_OR_EQUAL_UINT8(2U, sLong.count);
  size_t totalChars = 0;
  for (uint8_t i = 0; i < sLong.count; ++i) {
    const size_t l = std::strlen(sLong.chunks[i]);
    TEST_ASSERT_GREATER_THAN_UINT32(0U, l);
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(kLoraChunkMaxChars, l);
    totalChars += l;
  }
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(200U, totalChars);
}

void test_log_settings_date_math_and_summary_prompt() {
  auto ls = defaultAgentLogSettings();
  TEST_ASSERT_TRUE(ls.persistToSd);
  TEST_ASSERT_EQUAL_UINT16(7U, ls.retentionDays);
  TEST_ASSERT_EQUAL_UINT16(500U, ls.maxFileKb);
  TEST_ASSERT_FALSE(ls.clearOnDisarm);

  ls.retentionDays = 999U;
  ls.maxFileKb = 10U;
  ls = sanitizeLogSettings(ls);
  TEST_ASSERT_EQUAL_UINT16(365U, ls.retentionDays);
  TEST_ASSERT_EQUAL_UINT16(100U, ls.maxFileKb);

  // 2026-12-15 06:15:00 UTC == 2026-12-14 22:15 PST (UTC-8 = -480 min)
  const uint32_t utcTs = 1797315300U;
  char day[11]{};
  char hm[6]{};
  TEST_ASSERT_TRUE(formatLocalDateTime(utcTs, -480, day, hm));
  TEST_ASSERT_EQUAL_STRING("2026-12-14", day);
  TEST_ASSERT_EQUAL_STRING("22:15", hm);
  TEST_ASSERT_TRUE(isValidDayKey(day));
  TEST_ASSERT_FALSE(isValidDayKey("2026/12/14"));

  char yday[11]{};
  TEST_ASSERT_TRUE(shiftDayKey(utcTs, -480, -1, yday));
  TEST_ASSERT_EQUAL_STRING("2026-12-13", yday);

  // Multi-line summary extraction preserves newlines when keepNewlines=true
  const char* sumResp =
      R"({"choices":[{"message":{"content":"- DMs: None\n- #public: Discussed 21700 battery heat durability."}}]})";
  char out[256]{};
  TEST_ASSERT_TRUE(extractAssistantContent(sumResp, std::strlen(sumResp), out, sizeof(out), true));
  TEST_ASSERT_NOT_NULL(std::strchr(out, '\n'));

  auto cfg = defaultAgentConfig();
  char req[2048]{};
  const size_t n = buildSummaryRequest(cfg, "DevsecAI", "Day 2026-12-14",
                                       "[22:15 #public] Alice: Battery tips? -> Agent: 21700s run cooler.\n",
                                       req, sizeof(req));
  TEST_ASSERT_GREATER_THAN_UINT32(120U, n);
  TEST_ASSERT_NOT_NULL(std::strstr(req, "Day 2026-12-14"));
  TEST_ASSERT_NOT_NULL(std::strstr(req, "21700s run cooler."));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_agent_config_sanitize_and_masking);
  RUN_TEST(test_trigger_classifier_and_anti_loop);
  RUN_TEST(test_openai_and_grok_json_request_and_response_parser);
  RUN_TEST(test_lora_reply_splitter_up_to_200_chars);
  RUN_TEST(test_log_settings_date_math_and_summary_prompt);
  return UNITY_END();
}
