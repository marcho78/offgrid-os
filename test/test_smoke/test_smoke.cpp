#include <unity.h>

void setUp() {}
void tearDown() {}

void test_native_harness_boots() {
  TEST_ASSERT_TRUE(true);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_native_harness_boots);
  return UNITY_END();
}
