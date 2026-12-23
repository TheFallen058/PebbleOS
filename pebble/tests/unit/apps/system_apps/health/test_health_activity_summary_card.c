/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "fake_pfs.h"
#include "test_health_app_includes.h"

#include <pbl/kernel/time.h>
#include <pbl/util/units.h>

#include <apps/normal/system/health/activity_detail_card.h>
#include <apps/normal/system/health/activity_summary_card.h>
#include <apps/normal/system/health/data.h>
#include <apps/normal/system/health/detail_card.h>
#include <apps/normal/system/health/weight_detail_card.h>
#include <apps/normal/system/health/weight_entry_ui.h>
#include <apps/normal/system/health/weight_entry_window.h>
#include <apps/normal/system/health/weight_summary_card.h>
#include <pebble/applib/graphics/context.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/framebuffer.h>
#include <pebble/shell/prefs.h>

// Setup and Teardown
////////////////////////////////////

static GTextContext s_ctx;
static FrameBuffer s_fb;

GContext *graphics_context_get_current_context(void) {
  return &s_ctx.gcontext;
}

void health_weight_entry_window_push(uint16_t initial_weight_dag,
                                     WeightEntrySavedCallback saved_callback, void *context) {
}

// Override fake_clock's PBL_WEAK default so the split layout's bin time renders
// in a stable 24h format.
bool clock_is_24h_style(void) {
  return true;
}

PBL_TEST_SETUP(health_activity_summary_card) {
  shell_prefs_set_units_distance(UnitsDistance_Miles);
  // Pin RTC to 2024-01-06 16:19:35 UTC (Saturday 16:19 -> bin minute 975 = 16:15).
  pbl_realtime_set(1704557975);

  // Setup graphics context
  framebuffer_init(&s_fb, &(GSize){PBL_DISPLAY_WIDTH, PBL_DISPLAY_HEIGHT});
  framebuffer_clear(&s_fb);
  graphics_text_context_init(&s_ctx, &s_fb, GContextInitializationMode_App);
  s_app_state_get_graphics_context = &s_ctx.gcontext;

  // Setup resources
  fake_spi_flash_init(0 /* offset */, 0x1000000 /* length */);
  fake_pfs_mount();
  pbl_fs_format("/");
  load_resource_fixture_in_flash(RESOURCES_FIXTURE_PATH, SYSTEM_RESOURCES_FIXTURE_NAME,
                                 false /* is_next */);
  resource_init();

  // Setup content indicator
  ContentIndicatorsBuffer *buffer = content_indicator_get_current_buffer();
  content_indicator_init_buffer(buffer);
}

PBL_TEST_TEARDOWN(health_activity_summary_card) {
}

// Helpers
//////////////////////

static void prv_create_card_and_render(HealthData *health_data) {
  Window window;
  window_init(&window, WINDOW_NAME("Health"));
  Layer *window_layer = window_get_root_layer(&window);
  Layer *card_layer = health_activity_summary_card_create(health_data);
  layer_set_frame(card_layer, &window_layer->bounds);
  layer_add_child(window_layer, card_layer);
  window_set_background_color(&window, health_activity_summary_card_get_bg_color(card_layer));
  window_set_on_screen(&window, true, true);
  window_render(&window, &s_ctx.gcontext);
}

static void prv_create_weight_summary_and_render(HealthData *health_data) {
  Window window;
  window_init(&window, WINDOW_NAME("Weight Summary"));
  Layer *window_layer = window_get_root_layer(&window);
  Layer *card_layer = health_weight_summary_card_create(health_data);
  layer_set_frame(card_layer, &window_layer->bounds);
  layer_add_child(window_layer, card_layer);
  window_set_background_color(&window, health_weight_summary_card_get_bg_color(card_layer));
  window_set_on_screen(&window, true, true);
  window_render(&window, &s_ctx.gcontext);
  health_weight_summary_card_destroy(card_layer);
  window_deinit(&window);
}

static void prv_create_weight_detail_and_render(HealthData *health_data) {
  Window *window = health_weight_detail_card_create(health_data);
  window_set_on_screen(window, true, true);
  window_render(window, &s_ctx.gcontext);
  window_set_on_screen(window, false, false);
  health_weight_detail_card_destroy(window);
}

static void prv_render_weight_period(uint8_t older_days, uint8_t newer_days) {
  const time_t now = pbl_realtime();
  HealthData health_data = {
    .profile_weight_dag = 7730,
    .weight_samples = {
      {.utc_sec = now - newer_days * PBL_SEC_PER_DAY, .weight_dag = 7700},
      {.utc_sec = now - older_days * PBL_SEC_PER_DAY, .weight_dag = 7740},
    },
    .weight_sample_count = 2,
  };
  prv_create_weight_detail_and_render(&health_data);
}

// Tests
//////////////////////

PBL_TEST(health_activity_summary_card, render_no_data) {
  prv_create_card_and_render(&(HealthData){});
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_profile_only) {
  HealthData health_data = {
    .profile_weight_dag = 7730,
  };
  prv_create_weight_summary_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_profile_metric) {
  shell_prefs_set_units_distance(UnitsDistance_KM);
  HealthData health_data = {
    .profile_weight_dag = 7730,
  };
  prv_create_weight_summary_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_entry_metric) {
  health_weight_entry_ui_draw(&s_ctx.gcontext, &s_ctx.gcontext.dest_bitmap.bounds, 773, 300, 2000,
                              "ADD WEIGHT", "kg", FONT_KEY_BITHAM_34_MEDIUM_NUMBERS);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_entry_imperial) {
  health_weight_entry_ui_draw(&s_ctx.gcontext, &s_ctx.gcontext.dest_bitmap.bounds, 1704, 661, 4409,
                              "ADD WEIGHT", "lb", FONT_KEY_BITHAM_34_MEDIUM_NUMBERS);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_latest_entry) {
  HealthData health_data = {
    .profile_weight_dag = 7730,
    .weight_samples = {{.utc_sec = 1704557975, .weight_dag = 7710}},
    .weight_sample_count = 1,
  };
  prv_create_weight_summary_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_summary_one_day_ago) {
  HealthData health_data = {
    .profile_weight_dag = 7730,
    .weight_samples = {{.utc_sec = 1704557975 - PBL_SEC_PER_DAY, .weight_dag = 7710}},
    .weight_sample_count = 1,
  };
  prv_create_weight_summary_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_summary_five_days_ago) {
  HealthData health_data = {
    .profile_weight_dag = 7730,
    .weight_samples = {{.utc_sec = 1704557975 - 5 * PBL_SEC_PER_DAY, .weight_dag = 7710}},
    .weight_sample_count = 1,
  };
  prv_create_weight_summary_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_one_entry) {
  HealthData health_data = {
    .profile_weight_dag = 7730,
    .weight_samples = {{.utc_sec = 1704557975, .weight_dag = 7710}},
    .weight_sample_count = 1,
  };
  prv_create_weight_detail_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_two_entries) {
  HealthData health_data = {
    .profile_weight_dag = 7730,
    .weight_samples = {
      {.utc_sec = 1704557975, .weight_dag = 7700},
      {.utc_sec = 1703953175, .weight_dag = 7660},
    },
    .weight_sample_count = 2,
  };
  prv_create_weight_detail_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_detail_empty) {
  HealthData health_data = {
    .profile_weight_dag = 7730,
  };
  prv_create_weight_detail_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_history) {
  shell_prefs_set_units_distance(UnitsDistance_KM);
  HealthData health_data = {
    .profile_weight_dag = 7620,
    .weight_samples = {
      {.utc_sec = 1790119380, .weight_dag = 7620},
      {.utc_sec = 1789892100, .weight_dag = 7590},
      {.utc_sec = 1789767600, .weight_dag = 7680},
      {.utc_sec = 1789455900, .weight_dag = 7640},
    },
    .weight_sample_count = 4,
  };
  prv_create_weight_detail_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_period_yesterday_today) {
  prv_render_weight_period(1, 0);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_period_five_days_today) {
  prv_render_weight_period(5, 0);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_period_five_and_four_days) {
  prv_render_weight_period(5, 4);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_period_twenty_days_today) {
  prv_render_weight_period(20, 0);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_period_fifty_days_today) {
  prv_render_weight_period(50, 0);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_period_fifty_and_four_days) {
  prv_render_weight_period(50, 4);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, weight_no_recent_entries) {
  prv_render_weight_period(60, 50);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, no_current_steps) {
  HealthData health_data = {
    .step_data = {},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 750,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_behind_typical1) {
  HealthData health_data = {
    .step_data = {170},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 340,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_behind_typical2) {
  HealthData health_data = {
    .step_data = {320},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 340,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_behind_typical3) {
  HealthData health_data = {
    .step_data = {460},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 555,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_behind_typical4) {
  HealthData health_data = {
    .step_data = {699},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 840,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_behind_typical5) {
  HealthData health_data = {
    .step_data = {837},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 914,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_equals_typical) {
  HealthData health_data = {
    .step_data = {837},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 837,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_above_typical1) {
  HealthData health_data = {
    .step_data = {340},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 170,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_above_typical2) {
  HealthData health_data = {
    .step_data = {400},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 379,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_above_typical3) {
  HealthData health_data = {
    .step_data = {780},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 480,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_above_typical4) {
  HealthData health_data = {
    .step_data = {866},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 700,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_above_typical5) {
  HealthData health_data = {
    .step_data = {970},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 900,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_activity_summary_card, render_current_above_expected) {
  HealthData health_data = {
    .step_data = {2000},
    .step_averages = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
                      10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 50}, // 1000
    .current_step_average = 800,
    .step_average_last_updated_time = 975,
  };

  prv_create_card_and_render(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}
