#include <unity.h>
#include "lily/core/screen_stack.hpp"

using namespace lily::core;

void setUp() {}
void tearDown() {}

void test_initial_stack_starts_on_home() {
  ScreenStack<8> stack;
  TEST_ASSERT_EQUAL_UINT32(1, stack.depth());
  TEST_ASSERT_EQUAL(ScreenId::Home, stack.current());
  TEST_ASSERT_TRUE(stack.isHome());
  TEST_ASSERT_EQUAL_UINT16(0, stack.currentFocusIndex());
}

void test_push_saves_parent_focus_and_pop_restores_it() {
  ScreenStack<8> stack;
  stack.setCurrentFocusIndex(4);  // e.g. Apps tile focused on Home

  TEST_ASSERT_EQUAL(Error::Ok, stack.push(ScreenId::Apps));
  TEST_ASSERT_EQUAL_UINT32(2, stack.depth());
  TEST_ASSERT_EQUAL(ScreenId::Apps, stack.current());
  TEST_ASSERT_EQUAL_UINT16(0, stack.currentFocusIndex());

  stack.setCurrentFocusIndex(2);
  TEST_ASSERT_EQUAL(Error::Ok, stack.push(ScreenId::Settings));
  TEST_ASSERT_EQUAL_UINT32(3, stack.depth());

  auto popped = stack.pop();
  TEST_ASSERT_TRUE(popped.ok());
  TEST_ASSERT_EQUAL(ScreenId::Apps, popped.value);
  TEST_ASSERT_EQUAL_UINT16(2, stack.currentFocusIndex());

  auto popped2 = stack.pop();
  TEST_ASSERT_TRUE(popped2.ok());
  TEST_ASSERT_EQUAL(ScreenId::Home, popped2.value);
  TEST_ASSERT_EQUAL_UINT16(4, stack.currentFocusIndex());
  TEST_ASSERT_TRUE(stack.isHome());
}

void test_pop_on_home_returns_not_found() {
  ScreenStack<4> stack;
  auto res = stack.pop();
  TEST_ASSERT_FALSE(res.ok());
  TEST_ASSERT_EQUAL(Error::NotFound, res.error);
  TEST_ASSERT_EQUAL(ScreenId::Home, stack.current());
}

void test_push_duplicate_top_is_noop() {
  ScreenStack<4> stack;
  TEST_ASSERT_EQUAL(Error::Ok, stack.push(ScreenId::Radio));
  TEST_ASSERT_EQUAL(Error::Ok, stack.push(ScreenId::Radio));
  TEST_ASSERT_EQUAL_UINT32(2, stack.depth());
}

void test_push_respects_capacity_and_go_home_clears_stack() {
  ScreenStack<3> stack;
  TEST_ASSERT_EQUAL(Error::Ok, stack.push(ScreenId::Messages));
  TEST_ASSERT_EQUAL(Error::Ok, stack.push(ScreenId::Conversation));
  TEST_ASSERT_EQUAL(Error::OutOfMemory, stack.push(ScreenId::Gps));

  stack.goHome();
  TEST_ASSERT_EQUAL_UINT32(1, stack.depth());
  TEST_ASSERT_EQUAL(ScreenId::Home, stack.current());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_initial_stack_starts_on_home);
  RUN_TEST(test_push_saves_parent_focus_and_pop_restores_it);
  RUN_TEST(test_pop_on_home_returns_not_found);
  RUN_TEST(test_push_duplicate_top_is_noop);
  RUN_TEST(test_push_respects_capacity_and_go_home_clears_stack);
  return UNITY_END();
}
