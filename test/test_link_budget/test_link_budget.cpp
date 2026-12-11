#include <unity.h>

#include "lily/core/link_budget.hpp"

using lily::core::LinkBudgetEstimate;
using lily::core::computeLinkBudget;

void test_balanced_sf9_bw125_matches_semtech_and_ui_concept() {
  // SF9, BW 125 kHz, CR 4/5, 20 dBm, preamble 8, 32-byte payload, CRC on
  const LinkBudgetEstimate est = computeLinkBudget(125000U, 9, 5, 20, 8, 32, true);
  TEST_ASSERT_FALSE(est.ldroRequired);
  // Bitrate = 9 * (125000 / 512) * (4 / 5) = 1757.8125 bps
  TEST_ASSERT_FLOAT_WITHIN(5.0f, 1757.8f, est.bitrateBps);
  // Tsym = 512 / 125000 = 4.096 ms; preamble = 12.25 * 4.096 = 50.176 ms
  // payloadSyms = 8 + ceil((256 - 36 + 28 + 16) / 36) * 5 = 8 + 8*5 = 48 syms -> total 60.25*4.096 = 246.78 ms
  TEST_ASSERT_FLOAT_WITHIN(3.0f, 246.8f, est.airtimeMs);
  // Sensitivity = -174 + 10*log10(125000) + 6 - 12.5 = -129.53 dBm
  TEST_ASSERT_FLOAT_WITHIN(0.2f, -129.5f, est.sensitivityDbm);
  // Link budget = 20 - (-129.53) = 149.53 dB
  TEST_ASSERT_FLOAT_WITHIN(0.2f, 149.5f, est.linkBudgetDb);
}

void test_long_range_sf12_bw125_enables_ldro_automatically() {
  // Tsym = 4096 / 125000 = 32.768 ms > 16 ms -> LDRO required
  const LinkBudgetEstimate est = computeLinkBudget(125000U, 12, 5, 20, 8, 32, true);
  TEST_ASSERT_TRUE(est.ldroRequired);
  // Bitrate = 12 * (125000 / 4096) * 0.8 = 292.97 bps
  TEST_ASSERT_FLOAT_WITHIN(2.0f, 293.0f, est.bitrateBps);
  // Airtime should exceed 1.4 seconds for 32-byte packet at SF12/BW125
  TEST_ASSERT_GREATER_THAN_FLOAT(1400.0f, est.airtimeMs);
  TEST_ASSERT_LESS_THAN_FLOAT(1900.0f, est.airtimeMs);
  // Sensitivity = -174 + 50.97 + 6 - 20 = -137.03 dBm
  TEST_ASSERT_FLOAT_WITHIN(0.2f, -137.0f, est.sensitivityDbm);
  TEST_ASSERT_FLOAT_WITHIN(0.2f, 157.0f, est.linkBudgetDb);
}

void test_meshtastic_longfast_and_shortfast_relations() {
  const LinkBudgetEstimate lf = computeLinkBudget(250000U, 11, 5, 22, 16, 32, true);
  const LinkBudgetEstimate sf = computeLinkBudget(250000U, 7, 5, 22, 16, 32, true);
  // LongFast: Tsym = 2048/250000 = 8.192 ms -> LDRO off
  TEST_ASSERT_FALSE(lf.ldroRequired);
  TEST_ASSERT_FLOAT_WITHIN(20.0f, 1074.0f, lf.bitrateBps);
  // ShortFast is ~10x faster with ~10 dB lower link budget
  TEST_ASSERT_GREATER_THAN_FLOAT(10000.0f, sf.bitrateBps);
  TEST_ASSERT_GREATER_THAN_FLOAT(sf.linkBudgetDb + 9.0f, lf.linkBudgetDb);
  TEST_ASSERT_LESS_THAN_FLOAT(lf.airtimeMs * 0.15f, sf.airtimeMs);
}

void test_meshcore_narrow_62_5_khz_sensitivity_bonus() {
  // Narrow 62.5 kHz has 3 dB better sensitivity than 125 kHz at same SF
  const LinkBudgetEstimate narrow = computeLinkBudget(62500U, 8, 8, 22, 16, 32, true);
  const LinkBudgetEstimate wide = computeLinkBudget(125000U, 8, 8, 22, 16, 32, true);
  TEST_ASSERT_FLOAT_WITHIN(0.15f, -3.01f, narrow.sensitivityDbm - wide.sensitivityDbm);
  TEST_ASSERT_FALSE(narrow.ldroRequired);  // 256 / 62500 = 4.096 ms < 16 ms
}

void test_invalid_inputs_are_safely_clamped() {
  const LinkBudgetEstimate est = computeLinkBudget(0U, 2, 1, 50, 0, 0, false);
  TEST_ASSERT_GREATER_THAN_FLOAT(0.0f, est.bitrateBps);
  TEST_ASSERT_GREATER_THAN_FLOAT(0.0f, est.airtimeMs);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_balanced_sf9_bw125_matches_semtech_and_ui_concept);
  RUN_TEST(test_long_range_sf12_bw125_enables_ldro_automatically);
  RUN_TEST(test_meshtastic_longfast_and_shortfast_relations);
  RUN_TEST(test_meshcore_narrow_62_5_khz_sensitivity_bonus);
  RUN_TEST(test_invalid_inputs_are_safely_clamped);
  return UNITY_END();
}
