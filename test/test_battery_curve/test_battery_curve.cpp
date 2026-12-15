#include <unity.h>
#include "lily/core/battery_curve.hpp"

using namespace lily::core;

void setUp() {}
void tearDown() {}

void test_battery_lut_extremes_and_midpoint() {
  TEST_ASSERT_EQUAL_UINT8(0, batteryPercentFromMillivolts(0));
  TEST_ASSERT_EQUAL_UINT8(0, batteryPercentFromMillivolts(3200));
  TEST_ASSERT_TRUE(batteryPercentFromMillivolts(4080) >= 97);  // Under-load full T-Deck cell
  TEST_ASSERT_EQUAL_UINT8(100, batteryPercentFromMillivolts(4100));
  TEST_ASSERT_EQUAL_UINT8(100, batteryPercentFromMillivolts(4200));
  TEST_ASSERT_EQUAL_UINT8(100, batteryPercentFromMillivolts(4500));

  const uint8_t mid = batteryPercentFromMillivolts(3800);
  TEST_ASSERT_TRUE(mid >= 40 && mid <= 65);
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

void test_trimmed_mean16_rejects_high_and_low_outliers() {
  // 12 readings around 1900 mV + 2 low spikes + 2 high spikes (well within 4 dropped per side)
  const uint16_t samples[16] = {
      1100, 1250, 1898, 1900, 1901, 1899, 1902, 1900,
      1900, 1898, 1901, 1899, 1900, 1902, 2400, 2900,
  };
  const uint16_t mean = trimmedMean16(samples);
  TEST_ASSERT_UINT16_WITHIN(2, 1900, mean);
}

void test_battery_estimator_rejects_tx_sag_and_noise_chatter() {
  BatteryEstimator est;
  // Seed clean unplugged Li-Po at 3800 mV (~52%)
  for (int i = 0; i < 7; ++i) {
    est.update(3800);
  }
  const auto baseline = est.current();
  TEST_ASSERT_TRUE(baseline.valid);
  TEST_ASSERT_FALSE(baseline.charging);
  TEST_ASSERT_UINT16_WITHIN(5, 3800, baseline.millivolts);
  const uint8_t basePct = baseline.percent;

  // Inject single & double Wi-Fi/LoRa TX load sag spikes (-180 mV) + impossible 0 mV glitch
  est.update(0);     // impossible glitch ignored
  est.update(3620);  // -180 mV sag
  est.update(3640);  // -160 mV sag
  est.update(3796);  // normal
  est.update(3804);  // normal
  est.update(3802);  // normal

  const auto afterNoise = est.current();
  // Percentage must NOT jump around during transient spikes!
  TEST_ASSERT_EQUAL_UINT8(basePct, afterNoise.percent);
  TEST_ASSERT_UINT16_WITHIN(10, 3800, afterNoise.millivolts);

  // Small +/-8 mV ripple around 3800 mV must not chatter percentage
  for (int i = 0; i < 10; ++i) {
    const uint16_t v = (i % 2 == 0) ? 3792 : 3808;
    const auto s = est.update(v);
    TEST_ASSERT_EQUAL_UINT8(basePct, s.percent);
  }
}

void test_battery_estimator_tracks_real_discharge_and_usb_plug_unplug() {
  BatteryEstimator est;
  for (int i = 0; i < 7; ++i) {
    est.update(3860);
  }
  const uint8_t startPct = est.current().percent;

  // Real steady discharge down to 3720 mV (~35%)
  for (int i = 0; i < 35; ++i) {
    est.update(3720);
  }
  TEST_ASSERT_TRUE(est.current().percent < startPct);
  TEST_ASSERT_UINT8_WITHIN(2, batteryPercentFromMillivolts(3720), est.current().percent);
  TEST_ASSERT_FALSE(est.current().charging);

  // Plug in USB: rail jumps to 4320 mV; after 4 samples median flips & fast-track snaps immediately!
  for (int i = 0; i < 4; ++i) {
    est.update(4320);
  }
  TEST_ASSERT_TRUE(est.current().charging);
  TEST_ASSERT_EQUAL_UINT8(100, est.current().percent);
  TEST_ASSERT_UINT16_WITHIN(20, 4320, est.current().millivolts);

  // Charging hysteresis: dipping slightly to 4215 mV stays charging until <= 4200 mV
  for (int i = 0; i < 20; ++i) {
    est.update(4215);
  }
  TEST_ASSERT_TRUE(est.current().charging);

  // Unplug USB back to 3840 mV: fast-track snaps cleanly back to battery without lingering at 100%
  for (int i = 0; i < 4; ++i) {
    est.update(3840);
  }
  TEST_ASSERT_FALSE(est.current().charging);
  TEST_ASSERT_UINT8_WITHIN(2, batteryPercentFromMillivolts(3840), est.current().percent);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_battery_lut_extremes_and_midpoint);
  RUN_TEST(test_battery_lut_is_strictly_monotonic);
  RUN_TEST(test_median_filter_rejects_adc_spikes);
  RUN_TEST(test_charging_heuristic_detects_high_bus_voltage);
  RUN_TEST(test_trimmed_mean16_rejects_high_and_low_outliers);
  RUN_TEST(test_battery_estimator_rejects_tx_sag_and_noise_chatter);
  RUN_TEST(test_battery_estimator_tracks_real_discharge_and_usb_plug_unplug);
  return UNITY_END();
}
