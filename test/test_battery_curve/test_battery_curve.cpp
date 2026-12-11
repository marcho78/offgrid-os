#include <unity.h>
#include "lily/core/battery_curve.hpp"

using namespace lily::core;

void setUp() {}
void tearDown() {}

void test_battery_lut_extremes_and_midpoint() {
  TEST_ASSERT_EQUAL_UINT8(0, batteryPercentFromMillivolts(0));
  TEST_ASSERT_EQUAL_UINT8(0, batteryPercentFromMillivolts(3200));
  TEST_ASSERT_EQUAL_UINT8(100, batteryPercentFromMillivolts(4200));
  TEST_ASSERT_EQUAL_UINT8(100, batteryPercentFromMillivolts(4500));

  const uint8_t mid = batteryPercentFromMillivolts(3800);
  TEST_ASSERT_TRUE(mid >= 40 && mid <= 60);
}

void test_battery_lut_is_strictly_monotonic() {
  uint8_t prev = 0;
  for (uint16_t mv = 3100; mv <= 4300; mv += 10) {
    const uint8_t pct = batteryPercentFromMillivolts(mv);
    TEST_ASSERT_TRUE(pct >= prev);
    TEST_ASSERT_TRUE(pct <= 100);
    prev = pct;
  }
}

void test_median_filter_rejects_adc_spikes() {
  MedianFilter<uint16_t, 5> filter;
  TEST_ASSERT_EQUAL_UINT16(3900, filter.push(3900));
  filter.push(3910);
  filter.push(1200);  // wild spike
  filter.push(3905);
  const uint16_t med = filter.push(3908);
  TEST_ASSERT_EQUAL_UINT16(3905, med);
}

void test_charging_heuristic_detects_high_bus_voltage() {
  TEST_ASSERT_FALSE(isLikelyCharging(3950));
  TEST_ASSERT_FALSE(isLikelyCharging(4150));
  TEST_ASSERT_TRUE(isLikelyCharging(4250));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_battery_lut_extremes_and_midpoint);
  RUN_TEST(test_battery_lut_is_strictly_monotonic);
  RUN_TEST(test_median_filter_rejects_adc_spikes);
  RUN_TEST(test_charging_heuristic_detects_high_bus_voltage);
  return UNITY_END();
}
