/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <pbl_test.h>
#include <pebble/applib/app.h>
#include <pebble/applib/app_exit_reason.h>
#include <pebble/applib/app_timer.h>
#include <pebble/process_management/pebble_process_md.h>
#include <pebble/services/bluetooth/handsfree.h>
#include <pebble/ui/dialogs/private.h>
#include <pebble/ui/dialogs/simple_dialog.h>

const PebbleProcessMd *phone_assistant_get_app_info(void);

// Service
////////////////////////////////////////////////////////////////

static enum bt_handsfree_assistant s_assistant;
static int s_toggle_ret;
static int s_toggle_count;

enum bt_handsfree_assistant bt_handsfree_get_assistant(void) {
  return s_assistant;
}

int bt_handsfree_toggle_assistant(void) {
  s_toggle_count++;
  if (s_toggle_ret != 0) {
    return s_toggle_ret;
  }
  s_assistant = s_assistant == BT_HANDSFREE_ASSISTANT_OFF ? BT_HANDSFREE_ASSISTANT_STARTING
                                                          : BT_HANDSFREE_ASSISTANT_OFF;
  return 0;
}

// Dialogs: the last text, and how many are open
////////////////////////////////////////////////////////////////

static int s_dialog_count;
static uint32_t s_timeout;
static bool s_highlighted;
static char s_text[DIALOG_MAX_MESSAGE_LEN];
static SimpleDialog s_dialogs[2];
static int s_created;
static Dialog *s_listening;

SimpleDialog *simple_dialog_create(const char *dialog_name) {
  pbl_test_assert(s_created < 2);
  return &s_dialogs[s_created++];
}

void dialog_set_text(Dialog *dialog, const char *text) {
  strncpy(s_text, text, sizeof(s_text) - 1);
}

void dialog_set_timeout(Dialog *dialog, uint32_t timeout) {
  s_timeout = timeout;
}

void dialog_set_background_color(Dialog *dialog, GColor background_color) {
  s_highlighted = true;
}

void dialog_set_callbacks(Dialog *dialog, const DialogCallbacks *callbacks, void *context) {
  dialog->callbacks = *callbacks;
  dialog->callback_context = context;
}

void app_simple_dialog_push(SimpleDialog *simple_dialog) {
  s_dialog_count++;
  if (simple_dialog->dialog.callbacks.unload != nullptr) {
    s_listening = &simple_dialog->dialog;
  }
}

void dialog_pop(Dialog *dialog) {
  pbl_test_assert_ptr_eq(dialog, s_listening);
  s_dialog_count--;
  s_listening = nullptr;
  dialog->callbacks.unload(dialog->callback_context);
}

// App
////////////////////////////////////////////////////////////////

static AppTimerCallback s_timer_callback;
static void *s_timer_context;

AppTimer *app_timer_register(uint32_t timeout_ms, AppTimerCallback callback, void *context) {
  pbl_test_assert(s_timer_callback == nullptr);
  s_timer_callback = callback;
  s_timer_context = context;
  return (AppTimer *)&s_timer_callback;
}

void app_timer_cancel(AppTimer *timer) {
  pbl_test_assert(s_timer_callback != nullptr);
  s_timer_callback = nullptr;
}

static void prv_fire_timer(void) {
  const AppTimerCallback callback = s_timer_callback;

  pbl_test_assert(callback != nullptr);
  s_timer_callback = nullptr;
  callback(s_timer_context);
}

void app_exit_reason_set(AppExitReason exit_reason) {
}

static void (*s_scenario)(void);

void app_event_loop(void) {
  s_scenario();
  // The user presses a button.
  if (s_listening != nullptr) {
    dialog_pop(s_listening);
  }
}

static void prv_run(void (*scenario)(void)) {
  s_scenario = scenario;
  phone_assistant_get_app_info()->main_func();
  pbl_test_assert(s_timer_callback == nullptr);
  pbl_test_assert_eq(s_assistant, BT_HANDSFREE_ASSISTANT_OFF);
}

PBL_TEST_SETUP(phone_assistant) {
  s_assistant = BT_HANDSFREE_ASSISTANT_OFF;
  s_toggle_ret = 0;
  s_toggle_count = 0;
  s_dialog_count = 0;
  s_created = 0;
  s_highlighted = false;
  s_listening = nullptr;
  s_timer_callback = nullptr;
  memset(s_dialogs, 0, sizeof(s_dialogs));
  memset(s_text, 0, sizeof(s_text));
}

// Tests
////////////////////////////////////////////////////////////////

static void prv_listen(void) {
  pbl_test_assert(strcmp(s_text, "Starting") == 0);
  pbl_test_assert_eq(s_timeout, DIALOG_TIMEOUT_INFINITE);
  prv_fire_timer();
  pbl_test_assert(strcmp(s_text, "Starting") == 0);
  pbl_test_assert(!s_highlighted);

  s_assistant = BT_HANDSFREE_ASSISTANT_ON;
  prv_fire_timer();
  prv_fire_timer();
  pbl_test_assert(strcmp(s_text, "Listening") == 0);
  pbl_test_assert(s_highlighted);
}

PBL_TEST(phone_assistant, closing_it_stops_the_assistant) {
  prv_run(prv_listen);
  pbl_test_assert_eq(s_toggle_count, 2);
}

static void prv_listen_until_it_ends(void) {
  prv_listen();
  s_assistant = BT_HANDSFREE_ASSISTANT_OFF;
  prv_fire_timer();
  pbl_test_assert_eq(s_dialog_count, 0);
}

PBL_TEST(phone_assistant, closes_when_the_assistant_ends) {
  prv_run(prv_listen_until_it_ends);
  // It is not started again.
  pbl_test_assert_eq(s_toggle_count, 1);
}

static void prv_does_not_start(void) {
  s_assistant = BT_HANDSFREE_ASSISTANT_OFF;
  prv_fire_timer();
  // Only the failure is left, which closes by itself.
  pbl_test_assert_eq(s_dialog_count, 1);
  pbl_test_assert(strcmp(s_text, "Assistant did not start") == 0);
  pbl_test_assert(s_timeout != DIALOG_TIMEOUT_INFINITE);
}

PBL_TEST(phone_assistant, tells_that_it_did_not_start) {
  prv_run(prv_does_not_start);
  pbl_test_assert_eq(s_toggle_count, 1);
}

static void prv_not_connected(void) {
  pbl_test_assert_eq(s_dialog_count, 1);
  pbl_test_assert(strcmp(s_text, "Not connected for calls") == 0);
}

PBL_TEST(phone_assistant, tells_that_the_phone_is_not_connected) {
  s_toggle_ret = -ENOTCONN;
  prv_run(prv_not_connected);
  pbl_test_assert_eq(s_toggle_count, 1);
}

static void prv_already_on(void) {
  prv_fire_timer();
  pbl_test_assert(strcmp(s_text, "Listening") == 0);
  pbl_test_assert_eq(s_toggle_count, 0);
}

PBL_TEST(phone_assistant, takes_over_one_started_before) {
  s_assistant = BT_HANDSFREE_ASSISTANT_ON;
  prv_run(prv_already_on);
  pbl_test_assert_eq(s_toggle_count, 1);
}
