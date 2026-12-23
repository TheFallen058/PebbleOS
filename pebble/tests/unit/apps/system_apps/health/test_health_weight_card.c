/* SPDX-FileCopyrightText: 2026 Aliaksandr Karnilovich */
/* SPDX-License-Identifier: Apache-2.0 */

#include "apps/normal/system/health/data.h"
#include "apps/normal/system/health/weight_detail_card.h"
#include "apps/normal/system/health/weight_entry_ui.h"
#include "apps/normal/system/health/weight_entry_window.h"
#include "apps/normal/system/health/weight_summary_card.h"
#include "test_health_app_includes.h"

#include <pbl/kernel/time.h>

#include <fake_pfs.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/shell/prefs.h>

static GTextContext s_ctx;
static FrameBuffer s_fb;

GContext *graphics_context_get_current_context(void) {
  return &s_ctx.gcontext;
}

void health_weight_entry_window_push(uint16_t initial_weight_dag,
                                     WeightEntrySavedCallback saved_callback, void *context) {
}

bool clock_is_24h_style(void) {
  return true;
}

PBL_TEST_SETUP(health_weight_card) {
  shell_prefs_set_units_distance(UnitsDistance_Miles);
  pbl_realtime_set(1704557975);

  framebuffer_init(&s_fb, &(GSize){PBL_DISPLAY_WIDTH, PBL_DISPLAY_HEIGHT});
  framebuffer_clear(&s_fb);
  graphics_text_context_init(&s_ctx, &s_fb, GContextInitializationMode_App);
  s_app_state_get_graphics_context = &s_ctx.gcontext;

  fake_spi_flash_init(0, 0x1000000);
  fake_pfs_mount();
  load_resource_fixture_in_flash(RESOURCES_FIXTURE_PATH, SYSTEM_RESOURCES_FIXTURE_NAME, false);
  resource_init();

  ContentIndicatorsBuffer *buffer = content_indicator_get_current_buffer();
  content_indicator_init_buffer(buffer);
}

PBL_TEST_TEARDOWN(health_weight_card) {
}

PBL_TEST(health_weight_card, dragging_upper_value_down_increases_weight) {
  pbl_test_assert_eq(health_weight_entry_value_from_drag(773, 18), 774);
}

PBL_TEST(health_weight_card, dragging_lower_value_up_decreases_weight) {
  pbl_test_assert_eq(health_weight_entry_value_from_drag(773, -18), 772);
}

static void prv_render_summary(HealthData *health_data) {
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

static void prv_render_detail(HealthData *health_data) {
  Window *window = health_weight_detail_card_create(health_data);
  window_set_on_screen(window, true, true);
  window_render(window, &s_ctx.gcontext);
  window_set_on_screen(window, false, false);
  health_weight_detail_card_destroy(window);
}

PBL_TEST(health_weight_card, profile_only) {
  prv_render_summary(&(HealthData){.profile_weight_dag = 7730});
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_weight_card, latest_entry) {
  HealthData health_data = {
    .profile_weight_dag = 7730,
    .weight_samples = {{.utc_sec = 1704557975, .weight_dag = 7710}},
    .weight_sample_count = 1,
  };
  prv_render_summary(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_weight_card, entry_metric) {
  health_weight_entry_ui_draw(&s_ctx.gcontext, &s_ctx.gcontext.dest_bitmap.bounds, 773, 300, 2000,
                              "ADD WEIGHT", "kg", FONT_KEY_BITHAM_34_MEDIUM_NUMBERS);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_weight_card, entry_imperial) {
  health_weight_entry_ui_draw(&s_ctx.gcontext, &s_ctx.gcontext.dest_bitmap.bounds, 1704, 661, 4409,
                              "ADD WEIGHT", "lb", FONT_KEY_BITHAM_34_MEDIUM_NUMBERS);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_weight_card, detail_empty) {
  prv_render_detail(&(HealthData){.profile_weight_dag = 7730});
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(health_weight_card, history) {
  HealthData health_data = {
    .profile_weight_dag = 7730,
    .weight_samples = {
      {.utc_sec = 1704557975, .weight_dag = 7700},
      {.utc_sec = 1704385175, .weight_dag = 7685},
      {.utc_sec = 1704212375, .weight_dag = 7690},
      {.utc_sec = 1703953175, .weight_dag = 7680},
      {.utc_sec = 1703693975, .weight_dag = 7720},
      {.utc_sec = 1702829975, .weight_dag = 7710},
      {.utc_sec = 1702052375, .weight_dag = 7740},
    },
    .weight_sample_count = 7,
  };
  prv_render_detail(&health_data);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.gcontext.dest_bitmap, TEST_PBI_FILE));
}
