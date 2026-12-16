/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl_test.h>
#include <pebble/services/activity/health_util.h>
#include <pebble/shell/prefs.h>

static UnitsDistance s_units_distance = UnitsDistance_Miles;

UnitsDistance shell_prefs_get_units_distance(void) {
  return s_units_distance;
}

PBL_TEST_SETUP(health_util) {
  s_units_distance = UnitsDistance_Miles;
}

PBL_TEST(health_util, pace) {
  pbl_test_assert_eq(health_util_get_pace(29, 4800), 10);   // rounds up
  pbl_test_assert_eq(health_util_get_pace(10, 800), 20);    // less than a mile
  pbl_test_assert_eq(health_util_get_pace(820, 262400), 5); // many miles / long distance
}

PBL_TEST(health_util, metric_weight_round_trip) {
  s_units_distance = UnitsDistance_KM;
  pbl_test_assert_eq(health_util_weight_dag_to_tenths(7730), 773);
  pbl_test_assert_eq(health_util_weight_tenths_to_dag(773), 7730);

  char value[16];
  health_util_format_weight(value, sizeof(value), 7730);
  pbl_test_assert_str_eq(value, "77.3");
}

PBL_TEST(health_util, imperial_weight_round_trip) {
  s_units_distance = UnitsDistance_Miles;
  const int32_t pounds_tenths = health_util_weight_dag_to_tenths(7730);
  pbl_test_assert_eq(pounds_tenths, 1704);
  pbl_test_assert_eq(health_util_weight_tenths_to_dag(pounds_tenths), 7729);
}
