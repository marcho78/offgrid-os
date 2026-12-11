#include <unity.h>
#include <cmath>
#include <cstring>
#include "lily/core/map_math.hpp"

using namespace lily::core::map;

void test_web_mercator_roundtrip_and_tiles() {
  // Los Angeles: 34.0522 N, 118.2437 W
  const double lat = 34.0522;
  const double lon = -118.2437;
  const WorldPx px = latLonToWorldPx(lat, lon, 12);
  const LatLon rt = worldPxToLatLon(px.x, px.y, 12);
  TEST_ASSERT_TRUE(std::fabs(rt.latDeg - lat) < 0.0005);
  TEST_ASSERT_TRUE(std::fabs(rt.lonDeg - lon) < 0.0005);

  // Known Z12 tile for downtown LA: x=702, y=1635
  const TileCoord tc = latLonToTile(lat, lon, 12);
  TEST_ASSERT_EQUAL_UINT8(12, tc.z);
  TEST_ASSERT_EQUAL_INT32(702, tc.x);
  TEST_ASSERT_EQUAL_INT32(1635, tc.y);

  // Null Island (0, 0) at Z1 -> x=1, y=1
  const TileCoord nullTile = latLonToTile(0.0, 0.0, 1);
  TEST_ASSERT_EQUAL_INT32(1, nullTile.x);
  TEST_ASSERT_EQUAL_INT32(1, nullTile.y);

  // Antimeridian X wrap
  TEST_ASSERT_EQUAL_INT32(15, wrapTileX(-1, 4));
  TEST_ASSERT_EQUAL_INT32(0, wrapTileX(16, 4));
}

void test_haversine_distance_and_bearing() {
  // LA (34.0522, -118.2437) to San Diego (32.7157, -117.1611): ~179.5 km SE (~145 deg)
  const double d = distanceMeters(34.0522, -118.2437, 32.7157, -117.1611);
  TEST_ASSERT_TRUE(std::fabs(d - 179500.0) < 3000.0);

  const double b = bearingDeg(34.0522, -118.2437, 32.7157, -117.1611);
  TEST_ASSERT_TRUE(std::fabs(b - 145.5) < 3.0);
  TEST_ASSERT_EQUAL_STRING("SE", bearingToCardinal(b));
  TEST_ASSERT_EQUAL_STRING("N", bearingToCardinal(355.0));
  TEST_ASSERT_EQUAL_STRING("W", bearingToCardinal(270.0));

  char buf[24];
  formatDistance(450.0, false, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("450 m", buf);
  formatDistance(4250.0, false, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("4.2 km", buf);
  formatDistance(1609.344, true, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("1.0 mi", buf);
}

void test_scale_bar_metric_and_imperial() {
  const ScaleBarInfo met = computeScaleBar(34.05, 13, 80, false);
  TEST_ASSERT_TRUE(met.widthPx >= 16 && met.widthPx <= 80);
  TEST_ASSERT_TRUE(std::strlen(met.label) > 0);
  TEST_ASSERT_EQUAL_STRING("1 km", met.label);

  const ScaleBarInfo imp = computeScaleBar(34.05, 13, 80, true);
  TEST_ASSERT_TRUE(imp.widthPx >= 16 && imp.widthPx <= 80);
  TEST_ASSERT_EQUAL_STRING("0.5 mi", imp.label);
}

void test_tile_cache_lru_eviction_and_hit_promotion() {
  TileCacheLru<3> lru;
  const TileKey k0{0, 12, 10, 20};
  const TileKey k1{0, 12, 11, 20};
  const TileKey k2{0, 12, 12, 20};
  const TileKey k3{0, 12, 13, 20};

  TEST_ASSERT_EQUAL_UINT32(0, lru.allocate(k0, true));
  TEST_ASSERT_EQUAL_UINT32(1, lru.allocate(k1, true));
  TEST_ASSERT_EQUAL_UINT32(2, lru.allocate(k2, false));

  // Touch k0 so k1 becomes the least-recently-used slot
  bool hasPx = false;
  TEST_ASSERT_EQUAL_INT(0, lru.find(k0, hasPx));
  TEST_ASSERT_TRUE(hasPx);
  TEST_ASSERT_EQUAL_INT(2, lru.find(k2, hasPx));
  TEST_ASSERT_FALSE(hasPx);

  // Allocating k3 must evict k1 (slot 1)
  TEST_ASSERT_EQUAL_UINT32(1, lru.allocate(k3, true));
  TEST_ASSERT_EQUAL_INT(-1, lru.find(k1, hasPx));
  TEST_ASSERT_EQUAL_INT(1, lru.find(k3, hasPx));
  TEST_ASSERT_EQUAL_INT(0, lru.find(k0, hasPx));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_web_mercator_roundtrip_and_tiles);
  RUN_TEST(test_haversine_distance_and_bearing);
  RUN_TEST(test_scale_bar_metric_and_imperial);
  RUN_TEST(test_tile_cache_lru_eviction_and_hit_promotion);
  return UNITY_END();
}
