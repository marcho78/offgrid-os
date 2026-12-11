#include <unity.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include "lily/core/gps_types.hpp"
#include "lily/core/nmea_parser.hpp"

using namespace lily::core;
using namespace lily::core::gnss;

void setUp() {}
void tearDown() {}

static void makeNmea(const char* body, char* out, size_t cap) {
  uint8_t x = 0;
  for (const char* p = body; *p != '\0'; ++p) x ^= static_cast<uint8_t>(*p);
  snprintf(out, cap, "$%s*%02X\r\n", body, x);
}

void test_nmea_checksum_and_rmc_gga_parse() {
  NmeaParser parser;
  char line[128];

  // Bad checksum must be rejected
  TEST_ASSERT_FALSE(parser.feedLine(
      "$GNRMC,182407.00,A,3746.75800,N,12225.15800,W,0.12,180.0,111226,,,A*00"));

  // Valid RMC: 37°46.7580' N = 37.779300, 122°25.1580' W = -122.419300, 2026-12-11 18:24:07 UTC
  makeNmea("GNRMC,182407.00,A,3746.75800,N,12225.15800,W,2.50,90.5,111226,,,A", line, sizeof(line));
  TEST_ASSERT_TRUE(parser.feedLine(line));

  makeNmea("GNGGA,182407.00,3746.75800,N,12225.15800,W,1,12,0.82,52.4,M,-29.8,M,,", line,
           sizeof(line));
  TEST_ASSERT_TRUE(parser.feedLine(line));

  const GpsSnapshot& snap = parser.snapshot();
  TEST_ASSERT_TRUE(snap.hasFix);
  TEST_ASSERT_EQUAL_INT32_MESSAGE(377793000, snap.latE7, "Latitude E7");
  TEST_ASSERT_EQUAL_INT32_MESSAGE(-1224193000, snap.lonE7, "Longitude E7");
  TEST_ASSERT_FLOAT_WITHIN(0.2f, 52.4f, snap.altitudeM);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 0.82f, snap.hdop);
  TEST_ASSERT_EQUAL_UINT8(12, snap.satsUsed);
  TEST_ASSERT_TRUE(snap.hasTime);
  TEST_ASSERT_EQUAL_UINT8(18, snap.utcHour);
  TEST_ASSERT_EQUAL_UINT8(24, snap.utcMin);
  TEST_ASSERT_EQUAL_UINT8(7, snap.utcSec);
  TEST_ASSERT_EQUAL_UINT16(2026, snap.utcYear);
  TEST_ASSERT_EQUAL_UINT8(12, snap.utcMonth);
  TEST_ASSERT_EQUAL_UINT8(11, snap.utcDay);
  // 2026-12-11 18:24:07 UTC == 1797013447
  TEST_ASSERT_EQUAL_UINT32(1797013447U, snap.epochSec);
}

void test_multiconstellation_gsa_and_gsv_skyplot_tracking() {
  NmeaParser parser;
  char line[128];

  // GSA for GPS (systemId=1) using PRNs 10 and 24 -> 3D fix
  makeNmea("GNGSA,A,3,10,24,,,,,,,,,,,1.4,0.8,1.1,1", line, sizeof(line));
  TEST_ASSERT_TRUE(parser.feedLine(line));

  // GSA for Galileo (systemId=3) using PRN 5
  makeNmea("GNGSA,A,3,05,,,,,,,,,,,,1.4,0.8,1.1,3", line, sizeof(line));
  TEST_ASSERT_TRUE(parser.feedLine(line));

  // GPGSV: 3 GPS sats (10 used, 24 used, 31 tracked-only)
  makeNmea("GPGSV,1,1,03,10,60,045,42,24,35,210,38,31,15,120,25", line, sizeof(line));
  TEST_ASSERT_TRUE(parser.feedLine(line));

  // GAGSV: 1 Galileo sat (05 used)
  makeNmea("GAGSV,1,1,01,05,70,315,40", line, sizeof(line));
  TEST_ASSERT_TRUE(parser.feedLine(line));

  // GLGSV: 1 GLONASS sat (65 tracked)
  makeNmea("GLGSV,1,1,01,65,40,180,31", line, sizeof(line));
  TEST_ASSERT_TRUE(parser.feedLine(line));

  // GBGSV: 1 BeiDou sat (12 tracked)
  makeNmea("GBGSV,1,1,01,12,25,270,29", line, sizeof(line));
  TEST_ASSERT_TRUE(parser.feedLine(line));

  const GpsSnapshot& s = parser.snapshot();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(GpsFixMode::Fix3D),
                          static_cast<uint8_t>(s.fixMode));
  TEST_ASSERT_EQUAL_UINT8(6, s.satCount);
  TEST_ASSERT_EQUAL_UINT8(3, s.countInView(GnssConstellation::Gps));
  TEST_ASSERT_EQUAL_UINT8(2, s.countUsed(GnssConstellation::Gps));
  TEST_ASSERT_EQUAL_UINT8(1, s.countUsed(GnssConstellation::Galileo));
  TEST_ASSERT_EQUAL_UINT8(1, s.countInView(GnssConstellation::Glonass));
  TEST_ASSERT_EQUAL_UINT8(1, s.countInView(GnssConstellation::BeiDou));

  // Verify usedInFix flags on GPS PRNs
  bool saw10 = false, saw31 = false;
  for (size_t i = 0; i < s.satCount; ++i) {
    if (s.sats[i].constellation == GnssConstellation::Gps && s.sats[i].prn == 10) {
      TEST_ASSERT_TRUE(s.sats[i].usedInFix);
      saw10 = true;
    }
    if (s.sats[i].constellation == GnssConstellation::Gps && s.sats[i].prn == 31) {
      TEST_ASSERT_FALSE(s.sats[i].usedInFix);
      saw31 = true;
    }
  }
  TEST_ASSERT_TRUE(saw10);
  TEST_ASSERT_TRUE(saw31);
}

void test_coord_formatting_fuzzing_and_skyplot_projection() {
  char buf[32];
  formatCoordinate(377793000, true, CoordFormat::Decimal, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("37.7793° N", buf);

  formatCoordinate(-1224193000, false, CoordFormat::Decimal, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("122.4193° W", buf);

  formatCoordinate(377793000, true, CoordFormat::Dms, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("37°46'45\" N", buf);

  formatCoordinate(377793000, true, CoordFormat::Ddm, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("37°46.76' N", buf);

  // Altitude Metric vs Imperial
  formatAltitude(52.0f, false, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("52 m", buf);
  formatAltitude(52.0f, true, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("171 ft", buf);

  // Privacy fuzzing (~1 km grid)
  TEST_ASSERT_EQUAL_INT32(340522345, applyLocationPrecision(340522345, true));
  const int32_t fuzzed = applyLocationPrecision(340522345, false);
  TEST_ASSERT_NOT_EQUAL_INT32(340522345, fuzzed);
  TEST_ASSERT_INT32_WITHIN(100000, 340522345, fuzzed);

  // Local clock formatting with PST offset (-480 min)
  formatLocalClock(18, 24, -480, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("10:24", buf);
  formatLocalClock(2, 15, -480, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("18:15", buf);

  // Polar Sky Plot projection on 144x144 (cx=72, cy=72, radius=56)
  int32_t x = 0, y = 0;
  projectSkyPlot(90, 0, 72, 72, 56, x, y);
  TEST_ASSERT_EQUAL_INT32(72, x);
  TEST_ASSERT_EQUAL_INT32(72, y);

  projectSkyPlot(0, 0, 72, 72, 56, x, y);  // Horizon North -> top
  TEST_ASSERT_EQUAL_INT32(72, x);
  TEST_ASSERT_EQUAL_INT32(16, y);

  projectSkyPlot(0, 90, 72, 72, 56, x, y);  // Horizon East -> right
  TEST_ASSERT_EQUAL_INT32(128, x);
  TEST_ASSERT_EQUAL_INT32(72, y);
}

void test_ubx_cfg_valset_and_pmreq_frames() {
  uint8_t frame[64]{};
  const size_t n = buildUbxConfigFrame(0x0F, 1000U, frame, sizeof(frame));
  // Sync 0xB5 0x62, class 0x06, id 0x8A, payload = 4 hdr + 4*(4+1) + (4+2) = 30 B, total = 38 B
  TEST_ASSERT_EQUAL_UINT(38, n);
  TEST_ASSERT_EQUAL_HEX8(0xB5, frame[0]);
  TEST_ASSERT_EQUAL_HEX8(0x62, frame[1]);
  TEST_ASSERT_EQUAL_HEX8(0x06, frame[2]);
  TEST_ASSERT_EQUAL_HEX8(0x8A, frame[3]);
  TEST_ASSERT_TRUE(verifyUbxChecksum(frame, n));

  uint8_t sleepFrame[32]{};
  const size_t sn = buildUbxSleepFrame(sleepFrame, sizeof(sleepFrame));
  TEST_ASSERT_EQUAL_UINT(24, sn);
  TEST_ASSERT_EQUAL_HEX8(0x02, sleepFrame[2]);
  TEST_ASSERT_EQUAL_HEX8(0x41, sleepFrame[3]);
  TEST_ASSERT_TRUE(verifyUbxChecksum(sleepFrame, sn));
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(test_nmea_checksum_and_rmc_gga_parse);
  RUN_TEST(test_multiconstellation_gsa_and_gsv_skyplot_tracking);
  RUN_TEST(test_coord_formatting_fuzzing_and_skyplot_projection);
  RUN_TEST(test_ubx_cfg_valset_and_pmreq_frames);
  return UNITY_END();
}
