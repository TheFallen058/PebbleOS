/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>
#include <string.h>

#include <pbl/bluetooth/bond.h>
#include <pbl/bluetooth/handsfree.h>
#include <pbl/bluetooth/link.h>
#include <pbl/bluetooth/pairing_confirm.h>
#include <pbl/bluetooth/phonebook.h>
#include <pbl/drivers/audio.h>
#include <pbl/drivers/power/charger.h>

#include <fake_work.h>
#include <host/ble_br_gap.h>
#include <pbl_test.h>
#include <pebble/services/bluetooth/bt_settings.h>
#include <pebble/services/bluetooth/handsfree.h>
#include <pebble/services/phone_call.h>
#include <pebble/services/phone_call_util.h>

static const uint8_t s_phone[6] = {1, 2, 3, 4, 5, 6};

// Devices: only their addresses matter.
static const int s_mic;
static const int s_speaker;
static const int s_charger;
const struct pbl_audio *const MIC = (const struct pbl_audio *)&s_mic;
const struct pbl_audio *const SPEAKER = (const struct pbl_audio *)&s_speaker;
const struct pbl_charger *const CHARGER = (const struct pbl_charger *)&s_charger;

#define MIC_DEFAULT_GAIN_MDB 24000

static int s_caps_ret;
static int32_t s_mic_gain = -1;

int pbl_audio_get_caps(const struct pbl_audio *audio, enum pbl_audio_dir dir,
                       struct pbl_audio_caps *caps) {
  pbl_test_assert_ptr_eq(audio, MIC);
  pbl_test_assert_eq(dir, PBL_AUDIO_CAPTURE);
  if (s_caps_ret != 0) {
    return s_caps_ret;
  }
  *caps = (struct pbl_audio_caps){.gain_default_mdb = MIC_DEFAULT_GAIN_MDB};
  return 0;
}

int pbl_audio_set_gain(const struct pbl_audio *audio, enum pbl_audio_dir dir, int32_t gain_mdb) {
  pbl_test_assert_ptr_eq(audio, MIC);
  pbl_test_assert_eq(dir, PBL_AUDIO_CAPTURE);
  s_mic_gain = gain_mdb;
  return 0;
}

static int s_high_load_requests;
static int s_high_load_releases;

int pbl_charger_high_load_request(const struct pbl_charger *charger) {
  pbl_test_assert_ptr_eq(charger, CHARGER);
  s_high_load_requests++;
  return 0;
}

int pbl_charger_high_load_release(const struct pbl_charger *charger) {
  pbl_test_assert_ptr_eq(charger, CHARGER);
  s_high_load_releases++;
  return 0;
}

// Classic link
////////////////////////////////////////////////////////////////

static uint32_t s_class_of_device;
static int s_class_of_device_ret;
static ble_br_gap_event_fn *s_br_gap_fn;
static struct pbl_bt_link_listener *s_link_listener;
static int s_link_starts;
static int s_link_start_ret;
static int s_link_status_ret;
static int s_link_stops;
static const uint8_t *s_disconnected_addr;
static const uint8_t *s_confirmed_addr;
static int s_confirm_count;
static bool s_confirm_accept;

int ble_br_gap_set_class_of_device(uint32_t cod) {
  s_class_of_device = cod;
  return s_class_of_device_ret;
}

int ble_br_gap_user_confirm(const uint8_t *addr, bool accept) {
  s_confirmed_addr = addr;
  s_confirm_accept = accept;
  s_confirm_count++;
  return 0;
}

void pbl_bt_link_init(ble_br_gap_event_fn *gap_event_fn, void *arg) {
  s_br_gap_fn = gap_event_fn;
}

void pbl_bt_link_listener_register(struct pbl_bt_link_listener *listener) {
  s_link_listener = listener;
}

#define CLASSIC_HANDLE 0x80

static ble_addr_t s_bond;
static bool s_bonded;
static bool s_pairable;
static int s_link_keys_deleted;
static int s_link_connects;
static int s_link_connect_ret;
static int s_pair_requests;
static char s_pair_token[8];
static int s_pair_completions;
static bool s_pair_success;

int ble_br_gap_call(ble_br_gap_call_fn *fn, void *arg) {
  return fn(arg);
}

int ble_br_gap_set_pairable(bool pairable) {
  s_pairable = pairable;
  return 0;
}

int ble_br_gap_delete_link_key(const uint8_t *addr) {
  pbl_test_assert_mem_eq(addr, s_phone, sizeof(s_phone));
  s_link_keys_deleted++;
  return 0;
}

void pbl_bt_foreach_bond(pbl_bt_bond_cb_t func, void *user_data) {
  const struct pbl_bt_bond_info info = {.addr = s_bond};

  if (s_bonded) {
    func(&info, user_data);
  }
}

int pbl_bt_link_connect(const uint8_t *addr) {
  pbl_test_assert_mem_eq(addr, s_phone, sizeof(s_phone));
  // Pairing has to be allowed by the time the link is up.
  pbl_test_assert(s_pairable);
  s_link_connects++;
  return s_link_connect_ret;
}

int pbl_bt_link_get_status(const uint8_t *addr, struct pbl_bt_link_status *status) {
  *status = (struct pbl_bt_link_status){.up = true, .conn_handle = CLASSIC_HANDLE};
  return s_link_status_ret;
}

void pbl_bt_pairing_notify_request(uint16_t conn_handle, const char *device_name,
                                   const char *confirmation_token) {
  pbl_test_assert_eq(conn_handle, CLASSIC_HANDLE);
  strncpy(s_pair_token, confirmation_token, sizeof(s_pair_token) - 1);
  s_pair_requests++;
}

void pbl_bt_pairing_notify_completed(uint16_t conn_handle, bool success) {
  pbl_test_assert_eq(conn_handle, CLASSIC_HANDLE);
  s_pair_completions++;
  s_pair_success = success;
}

int pbl_bt_link_start(void) {
  s_link_starts++;
  return s_link_start_ret;
}

int pbl_bt_link_stop(void) {
  s_link_stops++;
  return 0;
}

int pbl_bt_link_disconnect(const uint8_t *addr) {
  s_disconnected_addr = addr;
  return 0;
}

// Hands-free profile and phonebook
////////////////////////////////////////////////////////////////

static struct pbl_bt_handsfree_config s_hf_config;
static pbl_bt_handsfree_event_fn *s_hf_fn;
static int s_hf_init_ret;
static int s_answer_ret;
static int s_answer_count;
static int s_hangup_ret;
static int s_hangup_count;
static int s_assistant_ret;
static int s_assistant_count;
static bool s_assistant_on;
static int s_set_audio_count;
static bool s_set_audio_on;
static const uint8_t *s_set_audio_addr;
static int s_status_ret;
static struct pbl_bt_handsfree_status s_status;
static int s_phonebook_init_count;
static int s_phonebook_init_ret;
static const uint8_t *s_phonebook_cleared;

int pbl_bt_handsfree_init(const struct pbl_bt_handsfree_config *config,
                          pbl_bt_handsfree_event_fn *fn, void *arg) {
  s_hf_config = *config;
  s_hf_fn = fn;
  return s_hf_init_ret;
}

int pbl_bt_handsfree_answer(const uint8_t *addr) {
  s_answer_count++;
  return s_answer_ret;
}

int pbl_bt_handsfree_hangup(const uint8_t *addr) {
  s_hangup_count++;
  return s_hangup_ret;
}

int pbl_bt_handsfree_set_assistant(const uint8_t *addr, bool on) {
  s_assistant_count++;
  s_assistant_on = on;
  return s_assistant_ret;
}

int pbl_bt_handsfree_set_audio(const uint8_t *addr, bool on) {
  s_set_audio_count++;
  s_set_audio_on = on;
  s_set_audio_addr = addr;
  return 0;
}

int pbl_bt_handsfree_get_status(const uint8_t *addr, struct pbl_bt_handsfree_status *status) {
  if (s_status_ret != 0) {
    return s_status_ret;
  }
  *status = s_status;
  return 0;
}

int pbl_bt_phonebook_init(pbl_bt_phonebook_event_fn *fn, void *arg) {
  s_phonebook_init_count++;
  return s_phonebook_init_ret;
}

int pbl_bt_phonebook_clear(const uint8_t *addr) {
  s_phonebook_cleared = addr;
  return 0;
}

// Settings
////////////////////////////////////////////////////////////////

static bool s_saved_enabled;
static int s_saved_count;

bool bt_settings_get_handsfree(void) {
  return s_saved_enabled;
}

void bt_settings_set_handsfree(bool enable) {
  s_saved_enabled = enable;
  s_saved_count++;
}

// Phone events
////////////////////////////////////////////////////////////////

#define MAX_EVENTS 8

static struct {
  PhoneEventType type;
  char number[32];
  char name[32];
} s_events[MAX_EVENTS];
static int s_event_count;
static PebblePhoneCaller s_caller;

PebblePhoneCaller *phone_call_util_create_caller(const char *number, const char *name) {
  pbl_test_assert_lt(s_event_count, MAX_EVENTS);
  strncpy(s_events[s_event_count].number, number ? number : "", 31);
  strncpy(s_events[s_event_count].name, name ? name : "", 31);
  return &s_caller;
}

void phone_call_service_put_event(const PebblePhoneEvent *event) {
  pbl_test_assert_eq(event->source, PhoneCallSource_Handsfree);
  pbl_test_assert_lt(s_event_count, MAX_EVENTS);
  if (event->type == PhoneEventType_Incoming || event->type == PhoneEventType_CallerID) {
    pbl_test_assert_ptr_eq(event->caller, &s_caller);
  } else {
    pbl_test_assert(event->caller == nullptr);
  }
  s_events[s_event_count++].type = event->type;
}

// Helpers
////////////////////////////////////////////////////////////////

static void prv_hf_event(struct pbl_bt_handsfree_event event) {
  event.addr = s_phone;
  pbl_test_assert(s_hf_fn != nullptr);
  s_hf_fn(&event, nullptr);
}

static void prv_simple(enum pbl_bt_handsfree_event_type type) {
  prv_hf_event((struct pbl_bt_handsfree_event){.type = type});
}

static void prv_call(enum pbl_bt_handsfree_call state, const char *number) {
  s_status.call = state;
  prv_hf_event((struct pbl_bt_handsfree_event){
    .type = PBL_BT_HANDSFREE_EVENT_CALL,
    .call = {.state = state, .number = number},
  });
}

static void prv_audio_connected(void) {
  prv_hf_event((struct pbl_bt_handsfree_event){
    .type = PBL_BT_HANDSFREE_EVENT_AUDIO_CONNECTED,
    .audio = {.wideband = true},
  });
}

static void prv_link_event(enum pbl_bt_link_event_type type) {
  const struct pbl_bt_link_event event = {.type = type};

  pbl_test_assert(s_link_listener != nullptr);
  s_link_listener->fn(&event, nullptr);
}

static void prv_reset_counters(void) {
  s_link_starts = 0;
  s_link_stops = 0;
  s_saved_count = 0;
  s_event_count = 0;
  memset(s_events, 0, sizeof(s_events));
  s_set_audio_count = 0;
  s_answer_count = 0;
  s_assistant_count = 0;
  s_hangup_count = 0;
  s_high_load_requests = 0;
  s_high_load_releases = 0;
  s_mic_gain = -1;
}

static void prv_cancel_work(void) {
  struct pbl_delayed_work *work;

  while ((work = fake_work_get_next()) != nullptr) {
    (void)pbl_delayed_work_cancel(work);
  }
}

static void prv_init(bool enabled) {
  s_saved_enabled = enabled;
  bt_handsfree_init();
  prv_reset_counters();
}

// Running, with the phone connected.
static void prv_init_connected(void) {
  prv_init(true);
  bt_handsfree_handle_start();
  prv_simple(PBL_BT_HANDSFREE_EVENT_SERVICE_CONNECTED);
  prv_cancel_work();
}

// Fires the work that waits this long, which has to be there, and drops what is due before it.
static void prv_fire_work(uint32_t timeout_ms) {
  struct pbl_delayed_work *work;

  while ((work = fake_work_get_next()) != nullptr && fake_work_timeout_ms(work) != timeout_ms) {
    (void)pbl_delayed_work_cancel(work);
  }
  pbl_test_assert(work != nullptr);
  fake_work_fire(work);
}

#define AUDIO_WAIT_MS 10000
#define RELEASE_MS    2000
#define TAKE_AUDIO_MS 1500

PBL_TEST_SETUP(bt_handsfree) {
  s_caps_ret = 0;
  s_class_of_device_ret = 0;
  s_link_start_ret = 0;
  s_link_status_ret = 0;
  s_disconnected_addr = nullptr;
  s_confirm_count = 0;
  s_bonded = true;
  s_bond.type = BLE_ADDR_PUBLIC;
  memcpy(s_bond.val, s_phone, sizeof(s_phone));
  s_pairable = false;
  s_link_keys_deleted = 0;
  s_link_connects = 0;
  s_link_connect_ret = 0;
  s_pair_requests = 0;
  s_pair_completions = 0;
  s_hf_init_ret = 0;
  s_answer_ret = 0;
  s_assistant_ret = 0;
  s_hangup_ret = 0;
  s_status_ret = 0;
  s_status = (struct pbl_bt_handsfree_status){};
  s_phonebook_init_count = 0;
  s_phonebook_init_ret = 0;
  s_phonebook_cleared = nullptr;
  prv_reset_counters();
}

PBL_TEST_TEARDOWN(bt_handsfree) {
  // Leave no call, no audio and a stopped stack for the next test.
  if (s_hf_fn != nullptr) {
    prv_simple(PBL_BT_HANDSFREE_EVENT_AUDIO_DISCONNECTED);
    prv_simple(PBL_BT_HANDSFREE_EVENT_SERVICE_DISCONNECTED);
  }
  bt_handsfree_handle_stop();
  prv_cancel_work();
}

#define ASSERT_EVENTS(...)                                                     \
  do {                                                                         \
    const PhoneEventType expected[] = {__VA_ARGS__};                           \
    pbl_test_assert_eq(s_event_count, sizeof(expected) / sizeof(expected[0])); \
    for (int i = 0; i < s_event_count; i++) {                                  \
      pbl_test_assert_eq(s_events[i].type, expected[i]);                       \
    }                                                                          \
  } while (0)

// Named to run before any init succeeds: one cannot be undone.
PBL_TEST(bt_handsfree, a_before_init_nothing_happens) {
  bt_handsfree_handle_start();
  bt_handsfree_set_enabled(true);
  bt_handsfree_handle_bond_deleted(s_phone);
  bt_handsfree_handle_stop();

  pbl_test_assert_eq(s_link_starts, 0);
  pbl_test_assert_eq(s_link_stops, 0);
  pbl_test_assert_eq(s_saved_count, 0);
  pbl_test_assert(s_disconnected_addr == nullptr);
  pbl_test_assert(!bt_handsfree_is_enabled());
}

PBL_TEST(bt_handsfree, a_failed_init_leaves_calls_off) {
  s_hf_init_ret = -ENOMEM;
  s_saved_enabled = true;
  bt_handsfree_init();

  pbl_test_assert(!bt_handsfree_is_enabled());
  // No contacts without calls.
  pbl_test_assert_eq(s_phonebook_init_count, 0);
  bt_handsfree_handle_start();
  pbl_test_assert_eq(s_link_starts, 0);
}

PBL_TEST(bt_handsfree, init) {
  s_saved_enabled = true;
  bt_handsfree_init();

  pbl_test_assert_eq(s_class_of_device, BLE_BR_GAP_COD_SERVICE_AUDIO |
                                            BLE_BR_GAP_COD_MAJOR_AUDIO_VIDEO |
                                            BLE_BR_GAP_COD_MINOR_HANDSFREE);
  pbl_test_assert(s_br_gap_fn != nullptr);
  pbl_test_assert(s_link_listener != nullptr);
  pbl_test_assert_ptr_eq(s_hf_config.mic, MIC);
  pbl_test_assert_ptr_eq(s_hf_config.speaker, SPEAKER);
  pbl_test_assert_eq(s_hf_config.mic_gain_mdb, 36000);
  pbl_test_assert_eq(s_hf_config.speaker_headroom_mdb, 6000);
  pbl_test_assert_eq(s_hf_config.volume_step_mdb, 1000);
  pbl_test_assert_eq(s_hf_config.aec_delay_ms, 20);
  pbl_test_assert_eq(s_hf_config.aec_span_ms, 10);
  pbl_test_assert_eq(s_phonebook_init_count, 1);
  // As saved.
  pbl_test_assert(bt_handsfree_is_enabled());

  s_saved_enabled = false;
  bt_handsfree_init();
  pbl_test_assert(!bt_handsfree_is_enabled());
}

PBL_TEST(bt_handsfree, calls_without_contacts) {
  s_phonebook_init_ret = -ENOMEM;
  prv_init(true);
  pbl_test_assert(bt_handsfree_is_enabled());
}

PBL_TEST(bt_handsfree, calls_without_a_class_of_device) {
  s_class_of_device_ret = BLE_HS_EINVAL;
  prv_init(true);
  pbl_test_assert(bt_handsfree_is_enabled());
}

PBL_TEST(bt_handsfree, start_and_stop_with_calls_on) {
  prv_init(true);

  // The phone is only connected to when it is needed.
  bt_handsfree_handle_start();
  pbl_test_assert_eq(s_link_starts, 0);
  bt_handsfree_handle_stop();
  pbl_test_assert_eq(s_link_stops, 1);
}

PBL_TEST(bt_handsfree, start_and_stop_with_calls_off) {
  prv_init(false);

  bt_handsfree_handle_start();
  bt_handsfree_handle_stop();
  pbl_test_assert_eq(s_link_starts, 0);
  pbl_test_assert_eq(s_link_stops, 0);
}

PBL_TEST(bt_handsfree, link_that_fails_to_start) {
  s_link_start_ret = -EIO;
  prv_init(true);

  bt_handsfree_handle_start();
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), -EIO);
  pbl_test_assert_eq(s_link_starts, 1);
  pbl_test_assert_eq(bt_handsfree_get_assistant(), BT_HANDSFREE_ASSISTANT_OFF);
}

PBL_TEST(bt_handsfree, turning_calls_on_and_off_while_running) {
  prv_init(false);
  bt_handsfree_handle_start();

  bt_handsfree_set_enabled(true);
  pbl_test_assert(bt_handsfree_is_enabled());
  pbl_test_assert(s_saved_enabled);
  pbl_test_assert_eq(s_link_starts, 0);

  // No change, nothing to do.
  bt_handsfree_set_enabled(true);
  pbl_test_assert_eq(s_saved_count, 1);

  bt_handsfree_set_enabled(false);
  pbl_test_assert(!bt_handsfree_is_enabled());
  pbl_test_assert(!s_saved_enabled);
  pbl_test_assert_eq(s_link_stops, 1);
}

PBL_TEST(bt_handsfree, turning_calls_on_while_stopped_is_saved) {
  prv_init(false);

  bt_handsfree_set_enabled(true);
  pbl_test_assert(s_saved_enabled);
  pbl_test_assert_eq(s_link_starts, 0);

  bt_handsfree_set_enabled(false);
  pbl_test_assert_eq(s_link_stops, 0);
}

PBL_TEST(bt_handsfree, bond_deleted_forgets_the_phone) {
  prv_init(true);

  bt_handsfree_handle_bond_deleted(s_phone);
  pbl_test_assert_ptr_eq(s_disconnected_addr, s_phone);
  pbl_test_assert_ptr_eq(s_phonebook_cleared, s_phone);
}

PBL_TEST(bt_handsfree, service_connection) {
  prv_init(true);

  pbl_test_assert(!bt_handsfree_is_connected());
  prv_simple(PBL_BT_HANDSFREE_EVENT_SERVICE_CONNECTED);
  pbl_test_assert(bt_handsfree_is_connected());

  // A failure to connect changes nothing.
  prv_hf_event((struct pbl_bt_handsfree_event){
    .type = PBL_BT_HANDSFREE_EVENT_SERVICE_FAILED,
    .status = BLE_HS_ETIMEOUT,
  });
  pbl_test_assert(bt_handsfree_is_connected());

  prv_simple(PBL_BT_HANDSFREE_EVENT_SERVICE_DISCONNECTED);
  pbl_test_assert(!bt_handsfree_is_connected());
  // Without a call, nothing to tell.
  pbl_test_assert_eq(s_event_count, 0);
}

PBL_TEST(bt_handsfree, incoming_call_and_caller) {
  prv_init(true);

  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "+34600000000");
  ASSERT_EVENTS(PhoneEventType_Incoming);
  pbl_test_assert_str_eq(s_events[0].number, "+34600000000");
  pbl_test_assert_str_eq(s_events[0].name, "");

  // The same state again is not news.
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "+34600000000");
  pbl_test_assert_eq(s_event_count, 1);

  prv_hf_event((struct pbl_bt_handsfree_event){
    .type = PBL_BT_HANDSFREE_EVENT_CALLER,
    .caller = {.number = "+34600000000", .name = "Alice"},
  });
  ASSERT_EVENTS(PhoneEventType_Incoming, PhoneEventType_CallerID);
  pbl_test_assert_str_eq(s_events[1].name, "Alice");

  // Repeated with each ring: told once.
  prv_hf_event((struct pbl_bt_handsfree_event){
    .type = PBL_BT_HANDSFREE_EVENT_CALLER,
    .caller = {.number = "+34600000000", .name = "Alice", .repeated = true},
  });
  pbl_test_assert_eq(s_event_count, 2);

  // A name found later, e.g. in the contacts.
  prv_hf_event((struct pbl_bt_handsfree_event){
    .type = PBL_BT_HANDSFREE_EVENT_CALLER_NAME,
    .caller = {.number = "+34600000000", .name = "Alice B."},
  });
  ASSERT_EVENTS(PhoneEventType_Incoming, PhoneEventType_CallerID, PhoneEventType_CallerID);
  pbl_test_assert_str_eq(s_events[2].name, "Alice B.");
}

PBL_TEST(bt_handsfree, unanswered_call_is_hidden) {
  prv_init(true);

  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");
  prv_call(PBL_BT_HANDSFREE_CALL_IDLE, nullptr);
  ASSERT_EVENTS(PhoneEventType_Incoming, PhoneEventType_Hide);
}

PBL_TEST(bt_handsfree, outgoing_call_is_not_shown) {
  prv_init(true);

  prv_call(PBL_BT_HANDSFREE_CALL_OUTGOING, "123");
  pbl_test_assert_eq(s_event_count, 0);
  // Nor its end.
  prv_call(PBL_BT_HANDSFREE_CALL_IDLE, nullptr);
  pbl_test_assert_eq(s_event_count, 0);
}

PBL_TEST(bt_handsfree, call_answered_here) {
  struct pbl_delayed_work *work;

  prv_init(true);
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");

  pbl_test_assert_eq(bt_handsfree_answer(), 0);
  pbl_test_assert_eq(s_answer_count, 1);

  prv_call(PBL_BT_HANDSFREE_CALL_ACTIVE, nullptr);
  ASSERT_EVENTS(PhoneEventType_Incoming, PhoneEventType_Start);

  // The phone brings the audio, which is taken, with the speaker's high load.
  prv_audio_connected();
  pbl_test_assert_eq(s_set_audio_count, 0);
  pbl_test_assert_eq(s_high_load_requests, 1);
  // Once.
  prv_audio_connected();
  pbl_test_assert_eq(s_high_load_requests, 1);

  // Later, the audio is asked for if the phone has not brought it.
  work = fake_work_get_next();
  pbl_test_assert(work != nullptr);
  pbl_test_assert_eq(fake_work_timeout_ms(work), 1500);
  s_status.audio = true;
  fake_work_fire(work);
  pbl_test_assert_eq(s_set_audio_count, 0);

  prv_simple(PBL_BT_HANDSFREE_EVENT_AUDIO_DISCONNECTED);
  pbl_test_assert_eq(s_high_load_releases, 1);
  // The microphone is left at its default gain for its other users.
  pbl_test_assert_eq(s_mic_gain, MIC_DEFAULT_GAIN_MDB);

  pbl_test_assert_eq(bt_handsfree_hangup(), 0);
  pbl_test_assert_eq(s_hangup_count, 1);
  prv_call(PBL_BT_HANDSFREE_CALL_IDLE, nullptr);
  ASSERT_EVENTS(PhoneEventType_Incoming, PhoneEventType_Start, PhoneEventType_End);
}

PBL_TEST(bt_handsfree, audio_refused_while_ringing_is_asked_for) {
  struct pbl_delayed_work *work;

  prv_init(true);
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");

  // In-band ringing: not answered here yet.
  prv_audio_connected();
  pbl_test_assert_eq(s_set_audio_count, 1);
  pbl_test_assert(!s_set_audio_on);
  pbl_test_assert_ptr_eq(s_set_audio_addr, s_phone);
  pbl_test_assert_eq(s_high_load_requests, 0);

  pbl_test_assert_eq(bt_handsfree_answer(), 0);
  prv_call(PBL_BT_HANDSFREE_CALL_ACTIVE, nullptr);

  work = fake_work_get_next();
  pbl_test_assert(work != nullptr);
  s_status.audio = false;
  fake_work_fire(work);
  pbl_test_assert_eq(s_set_audio_count, 2);
  pbl_test_assert(s_set_audio_on);
}

PBL_TEST(bt_handsfree, no_audio_asked_for_a_call_gone) {
  struct pbl_delayed_work *work;

  prv_init(true);
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");
  pbl_test_assert_eq(bt_handsfree_answer(), 0);
  prv_call(PBL_BT_HANDSFREE_CALL_ACTIVE, nullptr);
  work = fake_work_get_next();
  pbl_test_assert(work != nullptr);

  // Ended before the delay.
  prv_call(PBL_BT_HANDSFREE_CALL_IDLE, nullptr);
  fake_work_fire(work);
  pbl_test_assert_eq(s_set_audio_count, 0);
}

PBL_TEST(bt_handsfree, no_audio_asked_without_a_status) {
  struct pbl_delayed_work *work;

  prv_init(true);
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");
  pbl_test_assert_eq(bt_handsfree_answer(), 0);
  prv_call(PBL_BT_HANDSFREE_CALL_ACTIVE, nullptr);
  work = fake_work_get_next();
  pbl_test_assert(work != nullptr);

  s_status_ret = -ENOTCONN;
  fake_work_fire(work);
  pbl_test_assert_eq(s_set_audio_count, 0);

  // Nor for a call the phone no longer has active, the next one answered here too.
  s_status_ret = 0;
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "456");
  pbl_test_assert_eq(bt_handsfree_answer(), 0);
  prv_call(PBL_BT_HANDSFREE_CALL_ACTIVE, nullptr);
  work = fake_work_get_next();
  pbl_test_assert(work != nullptr);
  s_status.call = PBL_BT_HANDSFREE_CALL_IDLE;
  fake_work_fire(work);
  pbl_test_assert_eq(s_set_audio_count, 0);
}

PBL_TEST(bt_handsfree, call_answered_at_the_phone_keeps_its_audio) {
  prv_init(true);
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");
  prv_call(PBL_BT_HANDSFREE_CALL_ACTIVE, nullptr);
  ASSERT_EVENTS(PhoneEventType_Incoming, PhoneEventType_Start);

  prv_audio_connected();
  pbl_test_assert_eq(s_set_audio_count, 1);
  pbl_test_assert(!s_set_audio_on);
  // Nor does the phone stay connected for it.
  prv_fire_work(RELEASE_MS);
  pbl_test_assert(fake_work_get_next() == nullptr);
}

PBL_TEST(bt_handsfree, failed_answer) {
  prv_init(true);
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");

  s_answer_ret = -ENOTCONN;
  pbl_test_assert_eq(bt_handsfree_answer(), -ENOTCONN);

  // Not answered here: its audio stays at the phone.
  prv_audio_connected();
  pbl_test_assert_eq(s_set_audio_count, 1);
  pbl_test_assert(!s_set_audio_on);
}

PBL_TEST(bt_handsfree, failed_hangup) {
  prv_init(true);

  s_hangup_ret = -ENOTCONN;
  pbl_test_assert_eq(bt_handsfree_hangup(), -ENOTCONN);
}

PBL_TEST(bt_handsfree, waiting_call_after_the_active_one_ends) {
  prv_init(true);
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");
  prv_call(PBL_BT_HANDSFREE_CALL_ACTIVE, nullptr);

  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "456");
  ASSERT_EVENTS(PhoneEventType_Incoming, PhoneEventType_Start, PhoneEventType_End,
                PhoneEventType_Incoming);
  pbl_test_assert_str_eq(s_events[3].number, "456");
}

PBL_TEST(bt_handsfree, service_lost_during_a_call) {
  prv_init(true);
  prv_simple(PBL_BT_HANDSFREE_EVENT_SERVICE_CONNECTED);
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");
  pbl_test_assert_eq(bt_handsfree_answer(), 0);

  prv_simple(PBL_BT_HANDSFREE_EVENT_SERVICE_DISCONNECTED);
  ASSERT_EVENTS(PhoneEventType_Incoming, PhoneEventType_Disconnect);
  pbl_test_assert(!bt_handsfree_is_connected());

  // The idle state that follows tells nothing more, and the answer no longer holds.
  prv_call(PBL_BT_HANDSFREE_CALL_IDLE, nullptr);
  pbl_test_assert_eq(s_event_count, 2);
  prv_audio_connected();
  pbl_test_assert_eq(s_set_audio_count, 1);
  pbl_test_assert(!s_set_audio_on);
}

// Audio the phone brings now is given back to it.
static void prv_assert_audio_refused(void) {
  s_set_audio_count = 0;
  prv_audio_connected();
  pbl_test_assert_eq(s_set_audio_count, 1);
  pbl_test_assert(!s_set_audio_on);
}

PBL_TEST(bt_handsfree, assistant_until_the_phone_ends_it) {
  prv_init_connected();
  pbl_test_assert_eq(bt_handsfree_get_assistant(), BT_HANDSFREE_ASSISTANT_OFF);
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), 0);
  pbl_test_assert(s_assistant_on);
  pbl_test_assert_eq(bt_handsfree_get_assistant(), BT_HANDSFREE_ASSISTANT_STARTING);

  prv_audio_connected();
  pbl_test_assert_eq(s_set_audio_count, 0);
  pbl_test_assert_eq(s_high_load_requests, 1);

  // The audio came in time: it goes on.
  s_status.audio = true;
  pbl_test_assert_eq(bt_handsfree_get_assistant(), BT_HANDSFREE_ASSISTANT_ON);
  prv_fire_work(AUDIO_WAIT_MS);
  prv_audio_connected();
  pbl_test_assert_eq(s_set_audio_count, 0);

  prv_simple(PBL_BT_HANDSFREE_EVENT_AUDIO_DISCONNECTED);
  pbl_test_assert_eq(bt_handsfree_get_assistant(), BT_HANDSFREE_ASSISTANT_OFF);
  prv_assert_audio_refused();
  // Not a call.
  pbl_test_assert_eq(s_event_count, 0);
}

PBL_TEST(bt_handsfree, assistant_stopped_here) {
  prv_init_connected();
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), 0);
  prv_audio_connected();

  // The microphone is closed even if the phone cannot be told.
  s_assistant_ret = -EBUSY;
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), -EBUSY);
  pbl_test_assert(!s_assistant_on);
  pbl_test_assert_eq(s_set_audio_count, 1);
  pbl_test_assert(!s_set_audio_on);
  prv_assert_audio_refused();
}

PBL_TEST(bt_handsfree, assistant_that_does_not_start) {
  prv_init_connected();

  // Not told.
  s_assistant_ret = -EIO;
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), -EIO);
  prv_assert_audio_refused();
  s_assistant_ret = 0;

  // Refused by the phone.
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), 0);
  prv_hf_event((struct pbl_bt_handsfree_event){
    .type = PBL_BT_HANDSFREE_EVENT_COMMAND,
    .command = {.result = PBL_BT_HANDSFREE_RESULT_REJECTED},
  });
  prv_assert_audio_refused();

  // Accepted, without audio.
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), 0);
  prv_hf_event((struct pbl_bt_handsfree_event){
    .type = PBL_BT_HANDSFREE_EVENT_COMMAND,
    .command = {.result = PBL_BT_HANDSFREE_RESULT_ACCEPTED},
  });
  prv_fire_work(AUDIO_WAIT_MS);
  prv_assert_audio_refused();

  // Audio that fails.
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), 0);
  prv_simple(PBL_BT_HANDSFREE_EVENT_AUDIO_FAILED);
  prv_assert_audio_refused();
}

PBL_TEST(bt_handsfree, call_takes_over_from_the_assistant) {
  prv_init_connected();
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), 0);
  prv_audio_connected();

  // The caller does not hear the microphone before the call is answered.
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");
  pbl_test_assert_eq(s_set_audio_count, 1);
  pbl_test_assert(!s_set_audio_on);
  prv_assert_audio_refused();

  // Nor is the assistant started during a call.
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), -EBUSY);
  pbl_test_assert_eq(s_assistant_count, 1);
}

PBL_TEST(bt_handsfree, phone_is_connected_only_for_the_assistant) {
  prv_init(true);
  bt_handsfree_handle_start();

  // Told once the phone is connected.
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), 0);
  pbl_test_assert_eq(s_link_starts, 1);
  pbl_test_assert_eq(s_assistant_count, 0);
  pbl_test_assert_eq(bt_handsfree_get_assistant(), BT_HANDSFREE_ASSISTANT_STARTING);
  prv_simple(PBL_BT_HANDSFREE_EVENT_SERVICE_CONNECTED);
  pbl_test_assert_eq(s_assistant_count, 1);
  pbl_test_assert(s_assistant_on);

  // It stays connected meanwhile, and not after it.
  prv_audio_connected();
  prv_fire_work(RELEASE_MS);
  pbl_test_assert_eq(s_link_stops, 0);
  prv_simple(PBL_BT_HANDSFREE_EVENT_AUDIO_DISCONNECTED);
  pbl_test_assert_eq(s_link_stops, 0);
  prv_fire_work(RELEASE_MS);
  pbl_test_assert_eq(s_link_stops, 1);
}

PBL_TEST(bt_handsfree, assistant_given_up_while_connecting) {
  prv_init(true);
  bt_handsfree_handle_start();

  // Stopped here: the phone has nothing to be told, also if it connects after all.
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), 0);
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), 0);
  prv_simple(PBL_BT_HANDSFREE_EVENT_SERVICE_CONNECTED);
  pbl_test_assert_eq(s_assistant_count, 0);
  prv_fire_work(RELEASE_MS);
  pbl_test_assert_eq(s_link_stops, 1);
  prv_simple(PBL_BT_HANDSFREE_EVENT_SERVICE_DISCONNECTED);

  // The phone does not connect in time.
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), 0);
  prv_fire_work(AUDIO_WAIT_MS);
  pbl_test_assert_eq(bt_handsfree_get_assistant(), BT_HANDSFREE_ASSISTANT_OFF);
  prv_fire_work(RELEASE_MS);
  pbl_test_assert_eq(s_link_stops, 2);
}

PBL_TEST(bt_handsfree, ringing_call_keeps_the_phone_connected) {
  prv_init_connected();

  // It may still be answered here.
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");
  prv_fire_work(RELEASE_MS);
  pbl_test_assert_eq(s_link_stops, 0);

  // Answered at the phone: it is not of here.
  prv_call(PBL_BT_HANDSFREE_CALL_ACTIVE, nullptr);
  prv_fire_work(RELEASE_MS);
  pbl_test_assert_eq(s_link_stops, 1);
}

PBL_TEST(bt_handsfree, call_answered_here_through_another_source) {
  prv_init(true);
  bt_handsfree_handle_start();

  bt_handsfree_take_call();
  pbl_test_assert_eq(s_link_starts, 1);
  prv_simple(PBL_BT_HANDSFREE_EVENT_SERVICE_CONNECTED);

  // The phone may not have answered yet: the audio is still for here.
  prv_call(PBL_BT_HANDSFREE_CALL_INCOMING, "123");
  prv_call(PBL_BT_HANDSFREE_CALL_ACTIVE, nullptr);
  prv_fire_work(TAKE_AUDIO_MS);
  pbl_test_assert_eq(s_set_audio_count, 1);
  pbl_test_assert(s_set_audio_on);
  prv_audio_connected();
  pbl_test_assert_eq(s_set_audio_count, 1);
  pbl_test_assert_eq(s_assistant_count, 0);
  prv_fire_work(RELEASE_MS);
  pbl_test_assert_eq(s_link_stops, 0);

  prv_call(PBL_BT_HANDSFREE_CALL_IDLE, nullptr);
  prv_fire_work(RELEASE_MS);
  pbl_test_assert_eq(s_link_stops, 1);
}

PBL_TEST(bt_handsfree, call_is_left_to_the_phone_with_calls_off) {
  prv_init(false);
  bt_handsfree_handle_start();
  bt_handsfree_take_call();
  pbl_test_assert_eq(s_link_starts, 0);
  prv_assert_audio_refused();
}

PBL_TEST(bt_handsfree, no_assistant_without_a_phone) {
  prv_init(true);
  s_status_ret = -ENOENT;
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), -ENOTCONN);
  pbl_test_assert_eq(s_assistant_count, 0);

  // Bluetooth stopped, or a phone without a Classic key.
  s_status_ret = 0;
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), -ENOTCONN);
  bt_handsfree_handle_start();
  s_link_status_ret = -ENOENT;
  pbl_test_assert_eq(bt_handsfree_toggle_assistant(), -ENOTCONN);
  pbl_test_assert_eq(bt_handsfree_get_assistant(), BT_HANDSFREE_ASSISTANT_OFF);
}

PBL_TEST(bt_handsfree, audio_disconnected_without_caps) {
  prv_init(true);

  s_caps_ret = -ENODEV;
  prv_simple(PBL_BT_HANDSFREE_EVENT_AUDIO_DISCONNECTED);
  pbl_test_assert_eq(s_mic_gain, -1);
  // Never requested: nothing to release.
  pbl_test_assert_eq(s_high_load_releases, 0);
}

PBL_TEST(bt_handsfree, other_events_change_nothing) {
  prv_init(true);

  prv_hf_event((struct pbl_bt_handsfree_event){
    .type = PBL_BT_HANDSFREE_EVENT_AUDIO_FAILED,
    .audio_failed = {.status = BLE_HS_ETIMEOUT, .streams = true},
  });
  prv_simple(PBL_BT_HANDSFREE_EVENT_RING);
  prv_simple(PBL_BT_HANDSFREE_EVENT_VOLUME);

  pbl_test_assert_eq(s_event_count, 0);
  pbl_test_assert_eq(s_set_audio_count, 0);
  pbl_test_assert(!bt_handsfree_is_connected());
}

PBL_TEST(bt_handsfree, link_events_change_nothing) {
  prv_init(true);

  prv_link_event(PBL_BT_LINK_EVENT_UP);
  prv_link_event(PBL_BT_LINK_EVENT_DOWN);
  prv_link_event(PBL_BT_LINK_EVENT_UNTRUSTED);
  prv_link_event(PBL_BT_LINK_EVENT_MODE);

  pbl_test_assert_eq(s_link_starts, 0);
  pbl_test_assert_eq(s_link_stops, 0);
  pbl_test_assert(s_disconnected_addr == nullptr);
}

PBL_TEST(bt_handsfree, classic_pairing_is_refused) {
  struct ble_br_gap_event event = {.type = BLE_BR_GAP_EVENT_USER_CONFIRM};

  prv_init(true);
  memcpy(event.user_confirm.addr, s_phone, sizeof(s_phone));

  s_br_gap_fn(&event, nullptr);
  pbl_test_assert_eq(s_confirm_count, 1);
  pbl_test_assert(!s_confirm_accept);
  pbl_test_assert_mem_eq(s_confirmed_addr, s_phone, sizeof(s_phone));

  // Other events are left to the link.
  event.type = BLE_BR_GAP_EVENT_CONNECT;
  s_br_gap_fn(&event, nullptr);
  pbl_test_assert_eq(s_confirm_count, 1);
}

static void prv_pair_confirm_event(const uint8_t *addr) {
  struct ble_br_gap_event event = {.type = BLE_BR_GAP_EVENT_USER_CONFIRM};

  memcpy(event.user_confirm.addr, addr, sizeof(event.user_confirm.addr));
  event.user_confirm.numeric_value = 1234;
  s_br_gap_fn(&event, nullptr);
}

static void prv_pair_complete_event(int status) {
  struct ble_br_gap_event event = {.type = BLE_BR_GAP_EVENT_PAIRING_COMPLETE};

  event.pairing_complete.status = status;
  memcpy(event.pairing_complete.addr, s_phone, sizeof(s_phone));
  s_br_gap_fn(&event, nullptr);
}

PBL_TEST(bt_handsfree, pairing_the_bonded_phone) {
  static const uint8_t other[6] = {9, 9, 9, 9, 9, 9};

  prv_init(true);
  pbl_test_assert_eq(bt_handsfree_pair(), 0);
  pbl_test_assert_eq(s_link_keys_deleted, 1);
  pbl_test_assert_eq(s_link_connects, 1);
  pbl_test_assert_eq(bt_handsfree_get_last_error(), -EINPROGRESS);

  // Another device does not get in meanwhile.
  prv_pair_confirm_event(other);
  pbl_test_assert_eq(s_confirm_count, 1);
  pbl_test_assert(!s_confirm_accept);
  pbl_test_assert_eq(s_pair_requests, 0);

  // The user is asked, and nothing answered for them.
  prv_pair_confirm_event(s_phone);
  pbl_test_assert_eq(s_pair_requests, 1);
  pbl_test_assert_str_eq(s_pair_token, "001234");
  pbl_test_assert_eq(s_confirm_count, 1);

  prv_pair_complete_event(0);
  pbl_test_assert_eq(s_pair_completions, 1);
  pbl_test_assert(s_pair_success);
  pbl_test_assert(!s_pairable);
  pbl_test_assert_eq(bt_handsfree_get_last_error(), 0);

  // Once: the phone is refused as any other from then on.
  prv_pair_confirm_event(s_phone);
  pbl_test_assert_eq(s_confirm_count, 2);
  pbl_test_assert_eq(s_pair_requests, 1);
}

PBL_TEST(bt_handsfree, pairing_that_fails) {
  struct ble_br_gap_event event = {};

  prv_init(true);

  // Refused on either device.
  pbl_test_assert_eq(bt_handsfree_pair(), 0);
  prv_pair_confirm_event(s_phone);
  prv_pair_complete_event(BLE_HS_EAUTHEN);
  pbl_test_assert_eq(s_pair_completions, 1);
  pbl_test_assert(!s_pair_success);
  pbl_test_assert(!s_pairable);
  pbl_test_assert_eq(bt_handsfree_get_last_error(), BLE_HS_EAUTHEN);

  // The phone does not answer: nothing was shown.
  pbl_test_assert_eq(bt_handsfree_pair(), 0);
  event.type = BLE_BR_GAP_EVENT_CONNECT;
  event.connect.status = BLE_HS_ETIMEOUT;
  memcpy(event.connect.addr, s_phone, sizeof(s_phone));
  s_br_gap_fn(&event, nullptr);
  pbl_test_assert_eq(s_pair_completions, 1);
  pbl_test_assert(!s_pairable);
  pbl_test_assert_eq(bt_handsfree_get_last_error(), BLE_HS_ETIMEOUT);

  // The link goes while the user is asked.
  pbl_test_assert_eq(bt_handsfree_pair(), 0);
  prv_pair_confirm_event(s_phone);
  event = (struct ble_br_gap_event){.type = BLE_BR_GAP_EVENT_DISCONNECT};
  event.disconnect.reason = BLE_HS_ENOTCONN;
  memcpy(event.disconnect.addr, s_phone, sizeof(s_phone));
  s_br_gap_fn(&event, nullptr);
  pbl_test_assert_eq(s_pair_completions, 2);
  pbl_test_assert(!s_pairable);

  // Nor can it be started.
  s_link_connect_ret = -EIO;
  pbl_test_assert_eq(bt_handsfree_pair(), -EIO);
  pbl_test_assert(!s_pairable);
}

PBL_TEST(bt_handsfree, pairing_with_nothing_to_pair) {
  prv_init(false);
  pbl_test_assert_eq(bt_handsfree_pair(), -EAGAIN);

  prv_init(true);
  s_bonded = false;
  pbl_test_assert_eq(bt_handsfree_pair(), -ENOENT);
  pbl_test_assert_eq(bt_handsfree_get_last_error(), -ENOENT);

  // An address of Low Energy only.
  s_bonded = true;
  s_bond.type = BLE_ADDR_RANDOM;
  pbl_test_assert_eq(bt_handsfree_pair(), -ENOENT);

  prv_simple(PBL_BT_HANDSFREE_EVENT_SERVICE_CONNECTED);
  pbl_test_assert_eq(bt_handsfree_pair(), -EALREADY);
  pbl_test_assert_eq(s_link_connects, 0);
  pbl_test_assert(!s_pairable);
}
