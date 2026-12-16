/* SPDX-FileCopyrightText: 2026 Aliaksandr Karnilovich */
/* SPDX-License-Identifier: Apache-2.0 */

#include "weight_entry_ui.h"

#include "pbl/util/math.h"

#include <inttypes.h>
#include <stdio.h>

#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/applib/graphics/gtypes.h>
#include <pebble/applib/graphics/text.h>
#include <pebble/applib/platform.h>
#include <pebble/applib/ui/action_bar_layer.h>
#include <pebble/graphics/draw/graphics.h>
#include <pebble/graphics/fonts/fonts.h>
#include <pebble/graphics/ui/action_bar_layer.h>

#define HEALTH_Y_OFFSET        ((PBL_DISPLAY_HEIGHT - LEGACY_2X_DISP_ROWS) / 2)
#define ENTRY_BACKGROUND_COLOR PBL_IF_COLOR_ELSE(GColorCeleste, GColorWhite)
#define ENTRY_ACCENT_COLOR     PBL_IF_COLOR_ELSE(GColorTiffanyBlue, GColorBlack)
#define ENTRY_VALUE_COLOR      PBL_IF_COLOR_ELSE(GColorDarkGreen, GColorBlack)
#define ENTRY_METADATA_COLOR   PBL_IF_COLOR_ELSE(GColorMidnightGreen, GColorBlack)
#define ENTRY_NEIGHBOR_COLOR   PBL_IF_COLOR_ELSE(GColorCadetBlue, GColorDarkGray)

#if PBL_DISPLAY_HEIGHT <= LEGACY_2X_DISP_ROWS
#define ENTRY_TITLE_Y   4
#define ENTRY_TOP_Y     32
#define ENTRY_CURRENT_Y 68
#define ENTRY_BOTTOM_Y  120
#else
#define ENTRY_TITLE_Y   (16 + HEALTH_Y_OFFSET / 3)
#define ENTRY_TOP_Y     (30 + HEALTH_Y_OFFSET)
#define ENTRY_CURRENT_Y (72 + HEALTH_Y_OFFSET)
#define ENTRY_BOTTOM_Y  (124 + HEALTH_Y_OFFSET)
#endif

#define TOUCH_PIXELS_PER_STEP 18

static void prv_format_value(char *buffer, size_t buffer_size, int32_t value_tenths) {
  snprintf(buffer, buffer_size, "%" PRId32 ".%" PRId32, value_tenths / 10, value_tenths % 10);
}

int32_t health_weight_entry_value_from_drag(int32_t start_value, int16_t delta_y) {
  const int16_t half_step = TOUCH_PIXELS_PER_STEP / 2;
  const int32_t steps = delta_y >= 0 ? (delta_y + half_step) / TOUCH_PIXELS_PER_STEP
                                     : (delta_y - half_step) / TOUCH_PIXELS_PER_STEP;
  return start_value + steps;
}

static void prv_draw_current_value(GContext *ctx, const GRect *content_bounds, int32_t value_tenths,
                                   const char *unit, const char *value_font_key, int16_t y) {
  char value[16];
  prv_format_value(value, sizeof(value), value_tenths);
  GFont value_font = fonts_get_system_font(value_font_key);
  GFont unit_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  const GRect measure_frame = GRect(0, 0, content_bounds->size.w, 48);
  const int16_t value_width =
      app_graphics_text_layout_get_content_size(
          value, value_font, measure_frame, GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft)
          .w;
  const int16_t unit_width =
      app_graphics_text_layout_get_content_size(
          unit, unit_font, measure_frame, GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft)
          .w;
  const int16_t spacing = 4;
  const int16_t group_width = value_width + spacing + unit_width;
  const int16_t value_x = content_bounds->origin.x + (content_bounds->size.w - group_width) / 2;
  graphics_context_set_text_color(ctx, ENTRY_VALUE_COLOR);
  graphics_draw_text(ctx, value, value_font, GRect(value_x, y, value_width, 48),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  graphics_context_set_text_color(ctx, ENTRY_METADATA_COLOR);
  graphics_draw_text(ctx, unit, unit_font,
                     GRect(value_x + value_width + spacing, y + 16, unit_width, 24),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
}

void health_weight_entry_ui_draw(GContext *ctx, const GRect *bounds, int32_t value_tenths,
                                 int32_t min_tenths, int32_t max_tenths, const char *title,
                                 const char *unit, const char *value_font_key) {
  graphics_context_set_fill_color(ctx, ENTRY_BACKGROUND_COLOR);
  graphics_fill_rect(ctx, bounds);

  const GRect content_bounds = GRect(0, 0, bounds->size.w - ACTION_BAR_WIDTH, bounds->size.h);
  GRect frame = GRect(0, ENTRY_TITLE_Y, content_bounds.size.w, 30);
  graphics_context_set_text_color(ctx, ENTRY_METADATA_COLOR);
  graphics_draw_text(ctx, title, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), frame,
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);

  char neighbor[16];
  frame.origin.y = ENTRY_TOP_Y;
  frame.size.h = 34;
  graphics_context_set_text_color(ctx, ENTRY_NEIGHBOR_COLOR);
  prv_format_value(neighbor, sizeof(neighbor), PBL_MIN(max_tenths, value_tenths + 1));
  graphics_draw_text(ctx, neighbor, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), frame,
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);

  const int16_t current_y = ENTRY_CURRENT_Y;
  const int16_t horizontal_inset = PBL_IF_ROUND_ELSE(22, 9);
  GRect selection_frame =
      GRect(horizontal_inset, current_y - 4, content_bounds.size.w - 2 * horizontal_inset, 54);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_round_rect(ctx, &selection_frame, 10, GCornersAll);
  graphics_context_set_stroke_color(ctx, ENTRY_ACCENT_COLOR);
  graphics_context_set_stroke_width(ctx, 3);
  graphics_draw_round_rect(ctx, &selection_frame, 10);
  prv_draw_current_value(ctx, &content_bounds, value_tenths, unit, value_font_key, current_y);

  frame.origin.y = ENTRY_BOTTOM_Y;
  graphics_context_set_text_color(ctx, ENTRY_NEIGHBOR_COLOR);
  prv_format_value(neighbor, sizeof(neighbor), PBL_MAX(min_tenths, value_tenths - 1));
  graphics_draw_text(ctx, neighbor, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), frame,
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
}
