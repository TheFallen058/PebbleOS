/* SPDX-License-Identifier: Apache-2.0 */

#include "health.h"

#include "window.h"

#include <inttypes.h>
#include <stdio.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/fatal.h>
#include <pbl/util/size.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/apps/system/settings/menu.h>
#include <pebble/apps/system/settings/option_menu.h>
#include <pebble/graphics/ui/value_picker_window.h>
#include <pebble/process_state/app_state/app_state.h>
#include <pebble/services/activity/activity.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/option_menu_window.h>

#define HEIGHT_MIN_CM 100
#define HEIGHT_MAX_CM 250
#define HEIGHT_MIN_IN 39
#define HEIGHT_MAX_IN 98
#define MM_PER_IN_X10 254
#define AGE_MIN_YEARS 10
#define AGE_MAX_YEARS 100

typedef struct SettingsHealthData {
  SettingsCallbacks callbacks;
  char height_subtitle[16];
  char age_subtitle[8];
} SettingsHealthData;

typedef struct SettingsHealthPicker {
  ValuePickerWindow picker_window;
  void (*save)(int32_t value);
} SettingsHealthPicker;

static const char *s_units_distance_labels[] = {
  pbl_i18n_noop("Kilometers"),
  pbl_i18n_noop("Miles"),
};

// Indexed by ActivityInsightsStyle
static const char *s_insights_style_labels[] = {
  pbl_i18n_noop("Standard"),
  pbl_i18n_noop("Playful"),
};
static_assert(PBL_ARRAY_SIZE(s_insights_style_labels) == ActivityInsightsStyleCount);

#ifdef CONFIG_SERVICE_HRM
static const HRMonitoringInterval s_hrm_intervals[] = {
  HRMonitoringInterval_5Min,  HRMonitoringInterval_10Min,    HRMonitoringInterval_30Min,
  HRMonitoringInterval_1Hour, HRMonitoringInterval_Disabled,
};

static const char *s_hrm_interval_labels[] = {
  pbl_i18n_noop("5 Minutes"), pbl_i18n_noop("10 Minutes"), pbl_i18n_noop("30 Minutes"),
  pbl_i18n_noop("1 Hour"),    pbl_i18n_noop("Disabled"),
};

static int prv_hrm_interval_to_index(HRMonitoringInterval interval) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_hrm_intervals); i++) {
    if (s_hrm_intervals[i] == interval) {
      return (int)i;
    }
  }
  return prv_hrm_interval_to_index(HRMonitoringInterval_10Min);
}

static const HRMonitoringInterval s_spo2_intervals[] = {
  HRMonitoringInterval_10Min,
  HRMonitoringInterval_30Min,
  HRMonitoringInterval_1Hour,
  HRMonitoringInterval_Disabled,
};

static const char *s_spo2_interval_labels[] = {
  pbl_i18n_noop("10 Minutes"),
  pbl_i18n_noop("30 Minutes"),
  pbl_i18n_noop("1 Hour"),
  pbl_i18n_noop("Disabled"),
};

static int prv_spo2_interval_to_index(HRMonitoringInterval interval) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_spo2_intervals); i++) {
    if (s_spo2_intervals[i] == interval) {
      return (int)i;
    }
  }
  return prv_spo2_interval_to_index(HRMonitoringInterval_10Min);
}
#endif

enum SettingsHealthItem {
  SettingsHealthTrackingEnabled,
  SettingsHealthUnitDistance,
  SettingsHealthInsightsStyle,
#ifdef CONFIG_TOUCH
  SettingsHealthHeight,
  SettingsHealthAge,
#endif
#ifdef CONFIG_SERVICE_HRM
  SettingsHealthHRMonitoringInterval,
  SettingsHealthHRActivityTracking,
  SettingsHealthSpO2Enabled,
  SettingsHealthSpO2MonitoringInterval,
#endif
  NumSettingsHealthItems
};

// Insights style option menu
/////////////////////////////

static void prv_insights_style_menu_select(OptionMenu *option_menu, int selection, void *context) {
  if (selection >= 0 && selection < ActivityInsightsStyleCount) {
    activity_prefs_set_insights_style((ActivityInsightsStyle)selection);
  }
  app_window_stack_remove(&option_menu->window, true /*animated*/);
}

static void prv_insights_style_menu_push(SettingsHealthData *data) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_insights_style_menu_select,
  };
  const char *title = pbl_i18n_noop("Insights Style");
  settings_option_menu_push(title, OptionMenuContentType_SingleLine,
                            activity_prefs_get_insights_style(), &callbacks,
                            PBL_ARRAY_SIZE(s_insights_style_labels), true /* icons_enabled */,
                            s_insights_style_labels, data);
}

#ifdef CONFIG_SERVICE_HRM
// HRM Interval option menu
/////////////////////////////

static void prv_hrm_interval_menu_select(OptionMenu *option_menu, int selection, void *context) {
  if (selection >= 0 && (size_t)selection < PBL_ARRAY_SIZE(s_hrm_intervals)) {
    activity_prefs_set_hrm_measurement_interval(s_hrm_intervals[selection]);
  }
  app_window_stack_remove(&option_menu->window, true /*animated*/);
}

static void prv_hrm_interval_menu_push(SettingsHealthData *data) {
  const int index = prv_hrm_interval_to_index(activity_prefs_get_hrm_measurement_interval());
  const OptionMenuCallbacks callbacks = {
    .select = prv_hrm_interval_menu_select,
  };
  const char *title = pbl_i18n_noop("HR Monitoring");
  settings_option_menu_push(title, OptionMenuContentType_SingleLine, index, &callbacks,
                            PBL_ARRAY_SIZE(s_hrm_interval_labels), true /* icons_enabled */,
                            s_hrm_interval_labels, data);
}

// SpO2 Interval option menu
/////////////////////////////

static void prv_spo2_interval_menu_select(OptionMenu *option_menu, int selection, void *context) {
  if (selection >= 0 && (size_t)selection < PBL_ARRAY_SIZE(s_spo2_intervals)) {
    activity_prefs_set_spo2_measurement_interval(s_spo2_intervals[selection]);
  }
  app_window_stack_remove(&option_menu->window, true /*animated*/);
}

static void prv_spo2_interval_menu_push(SettingsHealthData *data) {
  const int index = prv_spo2_interval_to_index(activity_prefs_get_spo2_measurement_interval());
  const OptionMenuCallbacks callbacks = {
    .select = prv_spo2_interval_menu_select,
  };
  const char *title = pbl_i18n_noop("SpO2 Monitoring");
  settings_option_menu_push(title, OptionMenuContentType_SingleLine, index, &callbacks,
                            PBL_ARRAY_SIZE(s_spo2_interval_labels), true /* icons_enabled */,
                            s_spo2_interval_labels, data);
}
#endif

#ifdef CONFIG_TOUCH
// Height / Age value pickers
/////////////////////////////

static bool prv_height_is_imperial(void) {
  return shell_prefs_get_units_distance() == UnitsDistance_Miles;
}

static int32_t prv_height_value(void) {
  const int32_t height_mm = activity_prefs_get_height_mm();
  return prv_height_is_imperial() ? (height_mm * 10 + MM_PER_IN_X10 / 2) / MM_PER_IN_X10
                                  : (height_mm + 5) / 10;
}

static void prv_save_height(int32_t value) {
  activity_prefs_set_height_mm(prv_height_is_imperial() ? (value * MM_PER_IN_X10 + 5) / 10
                                                        : value * 10);
}

static void prv_save_age(int32_t value) {
  activity_prefs_set_age_years(value);
}

static void prv_picker_selected(ValuePickerWindow *picker_window, void *context) {
  SettingsHealthPicker *picker = context;
  picker->save(value_picker_window_get_value(picker_window));
  settings_menu_reload_data(SettingsMenuItemHealth);
  settings_menu_mark_dirty(SettingsMenuItemHealth);
  app_window_stack_remove(&picker_window->window, true /* animated */);
}

static void prv_picker_unload(ValuePickerWindow *picker_window, void *context) {
  pbl_i18n_free_all(context);
  app_free(context);
}

static void prv_picker_push(const char *title, const char *unit, int32_t value, int32_t min_value,
                            int32_t max_value, void (*save)(int32_t value)) {
  SettingsHealthPicker *picker = app_zalloc_check(sizeof(*picker));
  picker->save = save;
  const ValuePickerContent content = {
    .title = pbl_i18n_get(title, picker),
    .unit = unit ? pbl_i18n_get(unit, picker) : NULL,
    .value = value,
    .min_value = min_value,
    .max_value = max_value,
    .step = 1,
  };
  value_picker_window_init(&picker->picker_window, &content, NULL,
                           (ValuePickerWindowCallbacks){
                             .selected = prv_picker_selected,
                             .unload = prv_picker_unload,
                           },
                           picker);
  app_window_stack_push(&picker->picker_window.window, true /* animated */);
}

static void prv_height_picker_push(void) {
  if (prv_height_is_imperial()) {
    prv_picker_push(pbl_i18n_noop("Height"), pbl_i18n_noop("in"), prv_height_value(), HEIGHT_MIN_IN,
                    HEIGHT_MAX_IN, prv_save_height);
  } else {
    prv_picker_push(pbl_i18n_noop("Height"), pbl_i18n_noop("cm"), prv_height_value(), HEIGHT_MIN_CM,
                    HEIGHT_MAX_CM, prv_save_height);
  }
}

static void prv_age_picker_push(void) {
  prv_picker_push(pbl_i18n_noop("Age"), NULL, activity_prefs_get_age_years(), AGE_MIN_YEARS,
                  AGE_MAX_YEARS, prv_save_age);
}
#endif

// Menu Callbacks
/////////////////////////////

static void prv_deinit_cb(SettingsCallbacks *context) {
  SettingsHealthData *data = (SettingsHealthData *)context;

  pbl_i18n_free_all(data);
  app_free(data);
}

static void prv_draw_row_cb(SettingsCallbacks *context, GContext *ctx, const Layer *cell_layer,
                            uint16_t row, bool selected) {
  SettingsHealthData *data = (SettingsHealthData *)context;

  const char *title = nullptr;
  const char *subtitle = nullptr;

  switch (row) {
    case SettingsHealthTrackingEnabled: {
      title = pbl_i18n_noop("Health Tracking");
      subtitle = activity_prefs_tracking_is_enabled() ? pbl_i18n_noop("On") : pbl_i18n_noop("Off");
      break;
    }
    case SettingsHealthUnitDistance: {
      title = pbl_i18n_noop("Distance Unit");
      UnitsDistance unit = shell_prefs_get_units_distance();
      if (unit >= UnitsDistanceCount) {
        subtitle = pbl_i18n_noop("Unknown");
      } else {
        subtitle = s_units_distance_labels[unit];
      }
      break;
    }
    case SettingsHealthInsightsStyle: {
      title = pbl_i18n_noop("Insights Style");
      subtitle = s_insights_style_labels[activity_prefs_get_insights_style()];
      break;
    }
#ifdef CONFIG_TOUCH
    case SettingsHealthHeight: {
      const int32_t height = prv_height_value();
      if (prv_height_is_imperial()) {
        snprintf(data->height_subtitle, sizeof(data->height_subtitle), "%" PRId32 "'%" PRId32 "\"",
                 height / 12, height % 12);
      } else {
        snprintf(data->height_subtitle, sizeof(data->height_subtitle), "%" PRId32 " %s", height,
                 pbl_i18n_get("cm", data));
      }
      menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get("Height", data), data->height_subtitle,
                           NULL);
      return;
    }
    case SettingsHealthAge: {
      snprintf(data->age_subtitle, sizeof(data->age_subtitle), "%u",
               (unsigned int)activity_prefs_get_age_years());
      menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get("Age", data), data->age_subtitle, NULL);
      return;
    }
#endif
#ifdef CONFIG_SERVICE_HRM
    case SettingsHealthHRMonitoringInterval: {
      title = pbl_i18n_noop("HR Monitoring");
      HRMonitoringInterval interval = activity_prefs_get_hrm_measurement_interval();
      int idx = prv_hrm_interval_to_index(interval);
      subtitle = s_hrm_interval_labels[idx];
      break;
    }
    case SettingsHealthHRActivityTracking: {
      title = pbl_i18n_noop("HR During Activity");
      subtitle = activity_prefs_hrm_activity_tracking_is_enabled() ? pbl_i18n_noop("On")
                                                                   : pbl_i18n_noop("Off");
      break;
    }
    case SettingsHealthSpO2Enabled: {
      title = pbl_i18n_noop("SpO2");
      subtitle = activity_prefs_spo2_is_enabled() ? pbl_i18n_noop("On") : pbl_i18n_noop("Off");
      break;
    }
    case SettingsHealthSpO2MonitoringInterval: {
      title = pbl_i18n_noop("SpO2 Monitoring");
      HRMonitoringInterval interval = activity_prefs_get_spo2_measurement_interval();
      int idx = prv_spo2_interval_to_index(interval);
      subtitle = s_spo2_interval_labels[idx];
      break;
    }
#endif
    default:
      pbl_panic();
  }
  menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get(title, data), pbl_i18n_get(subtitle, data),
                       nullptr);
}

static void prv_select_click_cb(SettingsCallbacks *context, uint16_t row) {
  switch (row) {
    case SettingsHealthTrackingEnabled: {
      bool new_value = !activity_prefs_tracking_is_enabled();
      activity_prefs_tracking_set_enabled(new_value);
      if (new_value) {
        activity_start_tracking(false);
      } else {
        activity_stop_tracking();
      }
      break;
    }
    case SettingsHealthUnitDistance: {
      UnitsDistance unit = shell_prefs_get_units_distance();
      unit = (unit + 1) % UnitsDistanceCount;
      shell_prefs_set_units_distance(unit);
      break;
    }
    case SettingsHealthInsightsStyle:
      prv_insights_style_menu_push((SettingsHealthData *)context);
      break;
#ifdef CONFIG_TOUCH
    case SettingsHealthHeight:
      prv_height_picker_push();
      return;
    case SettingsHealthAge:
      prv_age_picker_push();
      return;
#endif
#ifdef CONFIG_SERVICE_HRM
    case SettingsHealthHRMonitoringInterval:
      prv_hrm_interval_menu_push((SettingsHealthData *)context);
      break;
    case SettingsHealthHRActivityTracking:
      activity_prefs_set_hrm_activity_tracking_enabled(
          !activity_prefs_hrm_activity_tracking_is_enabled());
      break;
    case SettingsHealthSpO2Enabled:
      activity_prefs_set_spo2_enabled(!activity_prefs_spo2_is_enabled());
      break;
    case SettingsHealthSpO2MonitoringInterval:
      prv_spo2_interval_menu_push((SettingsHealthData *)context);
      break;
#endif
    default:
      pbl_panic();
  }
  settings_menu_reload_data(SettingsMenuItemHealth);
  settings_menu_mark_dirty(SettingsMenuItemHealth);
}

static uint16_t prv_num_rows_cb(SettingsCallbacks *context) {
  if (!activity_prefs_tracking_is_enabled()) {
    return 1; // Only show the Health Tracking toggle
  }
  return NumSettingsHealthItems;
}

static void prv_appear_cb(SettingsCallbacks *context) {
}

static void prv_hide_cb(SettingsCallbacks *context) {
}

static Window *prv_init(void) {
  SettingsHealthData *data = app_malloc_check(sizeof(*data));
  *data = (SettingsHealthData){};

  data->callbacks = (SettingsCallbacks){
    .deinit = prv_deinit_cb,
    .draw_row = prv_draw_row_cb,
    .select_click = prv_select_click_cb,
    .num_rows = prv_num_rows_cb,
    .appear = prv_appear_cb,
    .hide = prv_hide_cb,
  };

  return settings_window_create(SettingsMenuItemHealth, &data->callbacks);
}

const SettingsModuleMetadata *settings_health_get_info(void) {
  static const SettingsModuleMetadata s_module_info = {
    .name = pbl_i18n_noop("Health"),
    .init = prv_init,
  };

  return &s_module_info;
}