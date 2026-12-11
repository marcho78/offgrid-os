#include <unity.h>
#include "lily/core/event_bus.hpp"
#include "lily/core/result.hpp"

using namespace lily::core;

void setUp() {}
void tearDown() {}

struct Capture {
  int count = 0;
  EventType lastType = EventType::Toast;
  uint8_t lastChar = 0;
  TrackballAction lastAction = TrackballAction::Click;
};

static void onEvent(const OsEvent& ev, void* ctx) {
  auto* cap = static_cast<Capture*>(ctx);
  cap->count++;
  cap->lastType = ev.type;
  if (ev.type == EventType::Key) {
    cap->lastChar = ev.data.key.ascii;
  } else if (ev.type == EventType::Trackball) {
    cap->lastAction = ev.data.trackball.action;
  }
}

void test_result_helpers_work() {
  auto okRes = Result<int>::success(42);
  TEST_ASSERT_TRUE(okRes.ok());
  TEST_ASSERT_EQUAL_INT(42, okRes.value);
  TEST_ASSERT_EQUAL(Error::Ok, okRes.error);

  auto errRes = Result<int>::fail(Error::BusBusy);
  TEST_ASSERT_FALSE(errRes.ok());
  TEST_ASSERT_EQUAL(Error::BusBusy, errRes.error);
  TEST_ASSERT_NOT_NULL(errorToString(Error::BusBusy));
}

void test_publish_and_dispatch_delivers_fifo() {
  EventBus<8, 4> bus;
  Capture cap;
  auto sub = bus.subscribe(onEvent, &cap);
  TEST_ASSERT_TRUE(sub.ok());

  OsEvent ev1{};
  ev1.type = EventType::Key;
  ev1.data.key.ascii = 'A';
  OsEvent ev2{};
  ev2.type = EventType::Trackball;
  ev2.data.trackball.action = TrackballAction::Hold;

  TEST_ASSERT_EQUAL(Error::Ok, bus.publish(ev1));
  TEST_ASSERT_EQUAL(Error::Ok, bus.publish(ev2));
  TEST_ASSERT_EQUAL_UINT32(2, bus.pending());

  TEST_ASSERT_EQUAL_UINT32(2, bus.dispatchAll());
  TEST_ASSERT_EQUAL_UINT32(0, bus.pending());
  TEST_ASSERT_EQUAL_INT(2, cap.count);
  TEST_ASSERT_EQUAL(EventType::Trackball, cap.lastType);
  TEST_ASSERT_EQUAL(TrackballAction::Hold, cap.lastAction);
}

void test_type_filtered_subscription_only_receives_matching_events() {
  EventBus<8, 4> bus;
  Capture keyCap;
  auto sub = bus.subscribe(EventType::Key, onEvent, &keyCap);
  TEST_ASSERT_TRUE(sub.ok());

  OsEvent tb{};
  tb.type = EventType::Trackball;
  OsEvent key{};
  key.type = EventType::Key;
  key.data.key.ascii = 'k';

  bus.publish(tb);
  bus.publish(key);
  bus.dispatchAll();

  TEST_ASSERT_EQUAL_INT(1, keyCap.count);
  TEST_ASSERT_EQUAL_UINT8('k', keyCap.lastChar);
}

void test_unsubscribe_stops_delivery() {
  EventBus<8, 4> bus;
  Capture cap;
  auto sub = bus.subscribe(onEvent, &cap);
  TEST_ASSERT_TRUE(sub.ok());
  TEST_ASSERT_EQUAL(Error::Ok, bus.unsubscribe(sub.value));
  TEST_ASSERT_EQUAL(Error::NotFound, bus.unsubscribe(sub.value));

  OsEvent ev{};
  ev.type = EventType::SendPositionRequest;
  bus.publish(ev);
  bus.dispatchAll();
  TEST_ASSERT_EQUAL_INT(0, cap.count);
}

void test_queue_overflow_rejects_and_increments_dropped_count() {
  EventBus<2, 2> bus;
  OsEvent ev{};
  ev.type = EventType::Toast;

  TEST_ASSERT_EQUAL(Error::Ok, bus.publish(ev));
  TEST_ASSERT_EQUAL(Error::Ok, bus.publish(ev));
  TEST_ASSERT_EQUAL(Error::OutOfMemory, bus.publish(ev));
  TEST_ASSERT_EQUAL_UINT32(1, bus.droppedCount());
  TEST_ASSERT_EQUAL_UINT32(2, bus.pending());
}

void test_subscriber_limit_returns_out_of_memory() {
  EventBus<4, 1> bus;
  Capture cap;
  TEST_ASSERT_TRUE(bus.subscribe(onEvent, &cap).ok());
  auto second = bus.subscribe(onEvent, &cap);
  TEST_ASSERT_FALSE(second.ok());
  TEST_ASSERT_EQUAL(Error::OutOfMemory, second.error);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_result_helpers_work);
  RUN_TEST(test_publish_and_dispatch_delivers_fifo);
  RUN_TEST(test_type_filtered_subscription_only_receives_matching_events);
  RUN_TEST(test_unsubscribe_stops_delivery);
  RUN_TEST(test_queue_overflow_rejects_and_increments_dropped_count);
  RUN_TEST(test_subscriber_limit_returns_out_of_memory);
  return UNITY_END();
}
