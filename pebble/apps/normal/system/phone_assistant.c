/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

//! The Quick Launch action that talks to the voice assistant of the phone: it is started with the
//! app, and stopped with it.

#include <errno.h>

#include <pbl/i18n/i18n.h>

#include <pebble/applib/app.h>
#include <pebble/applib/app_exit_reason.h>
#include <pebble/applib/app_timer.h>
#include <pebble/process_management/pebble_process_md.h>
#include <pebble/services/bluetooth/handsfree.h>
#include <pebble/ui/dialogs/dialog.h>
#include <pebble/ui/dialogs/private.h>
#include <pebble/ui/dialogs/simple_dialog.h>
#include <resource/resource_ids.auto.h>

#define POLL_MS    250
#define FAILURE_MS 4000

typedef struct {
  SimpleDialog *dialog;
  AppTimer *timer;
  enum bt_handsfree_assistant state;
} PhoneAssistantData;

static void prv_poll(void *context);

//! Any button closes the dialog, and the app with it.
static void prv_dialog_unload(void *context) {
  PhoneAssistantData *data = context;

  data->dialog = nullptr;
  if (data->timer != nullptr) {
    app_timer_cancel(data->timer);
    data->timer = nullptr;
  }
}

static Dialog *prv_push_dialog(const char *message, uint32_t icon, uint32_t timeout_ms,
                               PhoneAssistantData *data) {
  SimpleDialog *simple_dialog = simple_dialog_create("Phone Assistant");
  Dialog *dialog;

  if (simple_dialog == nullptr) {
    return nullptr;
  }

  dialog = simple_dialog_get_dialog(simple_dialog);
  dialog_set_text(dialog, pbl_i18n_get(message, dialog));
  pbl_i18n_free_all(dialog);
  dialog_set_icon(dialog, icon);
  dialog_set_timeout(dialog, timeout_ms);
  if (data != nullptr) {
    data->dialog = simple_dialog;
    dialog_set_callbacks(dialog, &(DialogCallbacks){.unload = prv_dialog_unload}, data);
  }
  app_simple_dialog_push(simple_dialog);

  return dialog;
}

static void prv_push_failure(const char *message) {
  (void)prv_push_dialog(message, RESOURCE_ID_GENERIC_WARNING_LARGE, FAILURE_MS, nullptr);
}

static void prv_poll(void *context) {
  PhoneAssistantData *data = context;
  const enum bt_handsfree_assistant previous = data->state;
  Dialog *dialog = simple_dialog_get_dialog(data->dialog);

  data->timer = nullptr;
  data->state = bt_handsfree_get_assistant();

  if (data->state == BT_HANDSFREE_ASSISTANT_OFF) {
    if (previous != BT_HANDSFREE_ASSISTANT_ON) {
      /// The voice assistant of the phone was asked to start, and did not.
      prv_push_failure(pbl_i18n_noop("Assistant did not start"));
    }
    dialog_pop(dialog);
    return;
  }

  if (data->state == BT_HANDSFREE_ASSISTANT_ON && previous != BT_HANDSFREE_ASSISTANT_ON) {
    /// The voice assistant of the phone hears what is said to the watch.
    dialog_set_text(dialog, pbl_i18n_get("Listening", dialog));
    pbl_i18n_free_all(dialog);
    dialog_set_background_color(dialog, GColorMediumAquamarine);
  }
  data->timer = app_timer_register(POLL_MS, prv_poll, data);
}

static void prv_main(void) {
  PhoneAssistantData data = {};
  int ret = 0;

  app_exit_reason_set(APP_EXIT_ACTION_PERFORMED_SUCCESSFULLY);

  /* It may have been started from the settings. */
  if (bt_handsfree_get_assistant() == BT_HANDSFREE_ASSISTANT_OFF) {
    ret = bt_handsfree_toggle_assistant();
  }

  if (ret == 0) {
    /// The voice assistant of the phone was asked to start.
    if (prv_push_dialog(pbl_i18n_noop("Starting"), RESOURCE_ID_VOICE_MICROPHONE_LARGE,
                        DIALOG_TIMEOUT_INFINITE, &data) != nullptr) {
      data.timer = app_timer_register(POLL_MS, prv_poll, &data);
    }
  } else if (ret == -ENOTCONN) {
    /// The phone is not connected as it has to be for its calls and its voice assistant.
    prv_push_failure(pbl_i18n_noop("Not connected for calls"));
  } else {
    prv_push_failure(pbl_i18n_noop("Assistant did not start"));
  }

  app_event_loop();

  /* The microphone does not stay open behind the user's back. */
  if (bt_handsfree_get_assistant() != BT_HANDSFREE_ASSISTANT_OFF) {
    (void)bt_handsfree_toggle_assistant();
  }
}

const PebbleProcessMd *phone_assistant_get_app_info(void) {
  static const PebbleProcessMdSystem s_app_info = {
    .common =
        {
          .main_func = &prv_main,
          .uuid =
              {0x6d, 0x1f, 0x0b, 0x52, 0x9c, 0x3e, 0x4a, 0x87, 0xb4, 0x15, 0xe2, 0x70, 0x5a, 0xc8,
               0x93, 0x2d},
          .visibility = ProcessVisibilityQuickLaunch,
        },
    /// The Quick Launch action that talks to the voice assistant of the phone.
    .name = pbl_i18n_noop("Phone Assistant"),
  };
  return &s_app_info.common;
}
