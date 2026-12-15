#include <unity.h>
#include "lily/core/input_processors.hpp"

using namespace lily::core;

void setUp() {}
void tearDown() {}

void test_trackball_speed_scales_pulse_threshold() {
  TrackballProcessor slow;
  slow.configure(1, false, 500);
  // Speed 1 needs 3 pulses per step
  TEST_ASSERT_EQUAL_UINT8(0, slow.feedDirection(TrackballAction::Down, 1, 100).steps);
  TEST_ASSERT_EQUAL_UINT8(0, slow.feedDirection(TrackballAction::Down, 1, 300).steps);
  auto out = slow.feedDirection(TrackballAction::Down, 1, 500);
  TEST_ASSERT_EQUAL_UINT8(1, out.steps);
  TEST_ASSERT_EQUAL(TrackballAction::Down, out.action);

  TrackballProcessor fast;
  fast.configure(5, false, 500);
  // Speed 5 emits on every pulse
  auto fastOut = fast.feedDirection(TrackballAction::Right, 1, 100);
  TEST_ASSERT_EQUAL_UINT8(1, fastOut.steps);
  TEST_ASSERT_EQUAL(TrackballAction::Right, fastOut.action);
}

void test_trackball_acceleration_boosts_rapid_rolls() {
  TrackballProcessor tb;
  tb.configure(5, true, 500);
  // Rapid pulses in the same direction within accel window
  tb.feedDirection(TrackballAction::Up, 1, 100);
  tb.feedDirection(TrackballAction::Up, 1, 120);
  tb.feedDirection(TrackballAction::Up, 1, 140);
  auto boosted = tb.feedDirection(TrackballAction::Up, 1, 155);
  TEST_ASSERT_TRUE(boosted.steps >= 2);

  // Disabled acceleration stays at 1 step
  TrackballProcessor noAccel;
  noAccel.configure(5, false, 500);
  noAccel.feedDirection(TrackballAction::Up, 1, 100);
  noAccel.feedDirection(TrackballAction::Up, 1, 120);
  noAccel.feedDirection(TrackballAction::Up, 1, 140);
  auto linear = noAccel.feedDirection(TrackballAction::Up, 1, 155);
  TEST_ASSERT_EQUAL_UINT8(1, linear.steps);
}

void test_trackball_click_vs_hold_detection() {
  TrackballProcessor tb;
  tb.configure(3, true, 500);

  // Short click (released at 200 ms < 500 ms)
  TEST_ASSERT_FALSE(tb.updateButton(true, 1000).hasEvent);
  TEST_ASSERT_FALSE(tb.updateButton(true, 1150).hasEvent);
  auto click = tb.updateButton(false, 1200);
  TEST_ASSERT_TRUE(click.hasEvent);
  TEST_ASSERT_EQUAL(TrackballAction::Click, click.action);

  // Hold (held >= 500 ms triggers Hold once; release triggers nothing)
  TEST_ASSERT_FALSE(tb.updateButton(true, 2000).hasEvent);
  auto hold = tb.updateButton(true, 2500);
  TEST_ASSERT_TRUE(hold.hasEvent);
  TEST_ASSERT_EQUAL(TrackballAction::Hold, hold.action);
  // Still held: no duplicate hold
  TEST_ASSERT_FALSE(tb.updateButton(true, 2800).hasEvent);
  // Released after hold: must NOT emit a spurious click
  TEST_ASSERT_FALSE(tb.updateButton(false, 2900).hasEvent);
}

void test_text_input_auto_capitalizes_sentence_starts() {
  TextInputProcessor tip;
  tip.configure(true, true);

  auto a1 = tip.processChar('h', 100, /*atStartOfText=*/true);
  TEST_ASSERT_EQUAL_UINT8(1, a1.count);
  TEST_ASSERT_EQUAL_CHAR('H', a1.chars[0]);

  auto a2 = tip.processChar('i', 200, false);
  TEST_ASSERT_EQUAL_CHAR('i', a2.chars[0]);

  tip.processChar('.', 300, false);
  tip.processChar(' ', 400, false);

  auto a3 = tip.processChar('g', 500, false);
  TEST_ASSERT_EQUAL_CHAR('G', a3.chars[0]);
}

void test_text_input_double_space_inserts_period_and_capitalizes_next() {
  TextInputProcessor tip;
  tip.configure(true, true);

  tip.processChar('o', 100, true);
  tip.processChar('k', 200, false);
  auto sp1 = tip.processChar(' ', 300, false);
  TEST_ASSERT_EQUAL_UINT8(0, sp1.backspaces);
  TEST_ASSERT_EQUAL_UINT8(1, sp1.count);
  TEST_ASSERT_EQUAL_CHAR(' ', sp1.chars[0]);

  auto sp2 = tip.processChar(' ', 450, false);
  TEST_ASSERT_EQUAL_UINT8(1, sp2.backspaces);
  TEST_ASSERT_EQUAL_UINT8(2, sp2.count);
  TEST_ASSERT_EQUAL_CHAR('.', sp2.chars[0]);
  TEST_ASSERT_EQUAL_CHAR(' ', sp2.chars[1]);

  // Next letter after double-space period should auto-capitalize
  auto next = tip.processChar('y', 600, false);
  TEST_ASSERT_EQUAL_CHAR('Y', next.chars[0]);
}

void test_backlight_timer_respects_timeout_and_never_mode() {
  BacklightTimer timer;
  timer.setTimeoutSec(15);
  timer.onActivity(1000);
  TEST_ASSERT_TRUE(timer.isActive(1000));
  TEST_ASSERT_TRUE(timer.isActive(985));   // Activity later in same loop tick must not underflow
  TEST_ASSERT_TRUE(timer.isActive(15999));
  TEST_ASSERT_FALSE(timer.isActive(16000));

  // Timeout 0 means Never turn off
  timer.setTimeoutSec(0);
  TEST_ASSERT_TRUE(timer.isActive(999999));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_trackball_speed_scales_pulse_threshold);
  RUN_TEST(test_trackball_acceleration_boosts_rapid_rolls);
  RUN_TEST(test_trackball_click_vs_hold_detection);
  RUN_TEST(test_text_input_auto_capitalizes_sentence_starts);
  RUN_TEST(test_text_input_double_space_inserts_period_and_capitalizes_next);
  RUN_TEST(test_backlight_timer_respects_timeout_and_never_mode);
  return UNITY_END();
}
