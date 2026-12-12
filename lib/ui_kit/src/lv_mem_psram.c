#include "lvgl.h"

#if LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM

#include <esp_heap_caps.h>
#include <stdlib.h>

void lv_mem_init(void) {}

void lv_mem_deinit(void) {}

lv_mem_pool_t lv_mem_add_pool(void* mem, size_t bytes) {
  LV_UNUSED(mem);
  LV_UNUSED(bytes);
  return NULL;
}

void lv_mem_remove_pool(lv_mem_pool_t pool) {
  LV_UNUSED(pool);
}

void* lv_malloc_core(size_t size) {
  // Route LVGL widgets, styles, labels, and layouts to 8 MB Octal PSRAM so internal DRAM
  // stays abundant for Wi-Fi, BLE, lwIP, mDNS, DMA draw buffers, and FreeRTOS locks.
  void* ptr = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (ptr != NULL) {
    return ptr;
  }
  return heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void* lv_realloc_core(void* p, size_t new_size) {
  if (p == NULL) {
    return lv_malloc_core(new_size);
  }
  void* ptr = heap_caps_realloc(p, new_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (ptr != NULL) {
    return ptr;
  }
  return heap_caps_realloc(p, new_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void lv_free_core(void* p) {
  if (p != NULL) {
    heap_caps_free(p);
  }
}

void lv_mem_monitor_core(lv_mem_monitor_t* mon_p) {
  if (mon_p == NULL) return;
  const size_t total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  const size_t freeBytes = heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  mon_p->total_size = total;
  mon_p->free_size = freeBytes;
  mon_p->free_biggest_size = largest;
  mon_p->used_pct = (total > 0) ? (uint8_t)(((total - freeBytes) * 100U) / total) : 0U;
  mon_p->frag_pct =
      (freeBytes > 0) ? (uint8_t)(((freeBytes - largest) * 100U) / freeBytes) : 0U;
}

lv_result_t lv_mem_test_core(void) {
  return LV_RESULT_OK;
}

#endif /* LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM */
