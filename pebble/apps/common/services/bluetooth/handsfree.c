/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include <pbl/bluetooth/bond.h>
#include <pbl/bluetooth/handsfree.h>
#include <pbl/bluetooth/link.h>
#include <pbl/bluetooth/pairing_confirm.h>
#include <pbl/bluetooth/phonebook.h>
#include <pbl/drivers/audio.h>
#include <pbl/drivers/power/charger.h>
#include <pbl/kernel/mutex.h>
#include <pbl/kernel/work.h>
#include <pbl/logging/logging.h>

#include <host/ble_br_gap.h>
#include <host/ble_hs.h>
#include <pebble/services/bluetooth/bt_settings.h>
#include <pebble/services/bluetooth/handsfree.h>
#include <pebble/services/phone_call.h>
#include <pebble/services/phone_call_util.h>

PBL_LOG_MODULE_DECLARE(service_bluetooth, CONFIG_SERVICE_BLUETOOTH_LOG_LEVEL);

#define CLASS_OF_DEVICE \
  (BLE_BR_GAP_COD_SERVICE_AUDIO | BLE_BR_GAP_COD_MAJOR_AUDIO_VIDEO | BLE_BR_GAP_COD_MINOR_HANDSFREE)

/* A phone brings the audio of a call by itself well within this of the call changing. */
#define PHONE_AUDIO_MS 1500

/* How long the phone has to connect, and then to bring the audio of its assistant. */
#define AUDIO_WAIT_MS 10000

/* How long the phone stays connected once nothing here needs it, to be told of the end. */
#define RELEASE_MS 2000

/* What the audio path asks for: the speaker is right next to the microphone. */
static struct pbl_bt_handsfree_config s_config = {
  .mic_gain_mdb = 36000,
  .speaker_headroom_mdb = 6000,
  .volume_step_mdb = 1000,
#ifdef CONFIG_BT_HANDSFREE_AEC
  .aec_delay_ms = 20U,
  .aec_span_ms = 10U,
#endif
};

static bool s_initialized;
static PBL_MUTEX_DEFINE(s_lock);
/* s_lock guards the two. */
static bool s_enabled;
static bool s_running;
static atomic_bool s_connected;
/* Set once a call is answered or the assistant started here, until that ends. */
static atomic_bool s_audio_wanted;
/* The assistant is to be started once the phone is connected. */
static atomic_bool s_assistant_pending;
/* A call was answered here without hands-free: the phone may still tell that it rings. */
static atomic_bool s_taking_call;
/* As bt_handsfree_get_last_error() tells it. */
static atomic_int s_last_error;
/* Only the host thread touches what follows. */
static enum pbl_bt_handsfree_call s_call;
/* The phone the user asked to pair with, and the connection they are asked to confirm. */
static bool s_pairing;
static uint8_t s_pair_addr[PBL_BT_LINK_ADDR_LEN];
static uint16_t s_pair_conn_handle = BLE_HS_CONN_HANDLE_NONE;
#ifdef CONFIG_CHARGER_HIGH_LOAD
static bool s_high_load;
#endif

static void prv_take_audio(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_take_audio_work, prv_take_audio);
static void prv_audio_timeout(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_audio_timeout_work, prv_audio_timeout);
static void prv_release(struct pbl_work *work);
static PBL_DELAYED_WORK_DEFINE(s_release_work, prv_release);

static void prv_put_phone_event(PhoneEventType type, const char *number, const char *name) {
  PebblePhoneEvent event = {
    .type = type,
    .source = PhoneCallSource_Handsfree,
  };

  if (type == PhoneEventType_Incoming || type == PhoneEventType_CallerID) {
    event.caller = phone_call_util_create_caller(number, name);
  }

  phone_call_service_put_event(&event);
}

/* The speaker draws more than the default battery discharge limit allows. */
static void prv_high_load(bool on) {
#ifdef CONFIG_CHARGER_HIGH_LOAD
  if (on == s_high_load) {
    return;
  }

  s_high_load = on;
  if (on) {
    (void)pbl_charger_high_load_request(CHARGER);
  } else {
    (void)pbl_charger_high_load_release(CHARGER);
  }
#endif
}

static void prv_release_later(void) {
  (void)pbl_delayed_work_reschedule(&pbl_sys_workq, &s_release_work, PBL_MSEC(RELEASE_MS));
}

/* A phone makes a connected hands-free device the one for all its calls: do not stay connected. */
static void prv_release(struct pbl_work *work) {
  struct pbl_bt_handsfree_status status;

  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  /* A call that rings may still be answered here. */
  if (s_running && s_enabled && !atomic_load(&s_audio_wanted) &&
      atomic_load(&s_last_error) != -EINPROGRESS &&
      (pbl_bt_handsfree_get_status(nullptr, &status) != 0 ||
       status.call != PBL_BT_HANDSFREE_CALL_INCOMING)) {
    (void)pbl_bt_link_stop();
  }
  pbl_mutex_unlock(&s_lock);
}

static void prv_audio_unwanted(void) {
  atomic_store(&s_audio_wanted, false);
  atomic_store(&s_assistant_pending, false);
  atomic_store(&s_taking_call, false);
  prv_release_later();
}

/* A phone that brought the audio while the call rang had it refused, and may not bring it again. */
static void prv_take_audio(struct pbl_work *work) {
  struct pbl_bt_handsfree_status status;

  if (!atomic_load(&s_audio_wanted) || pbl_bt_handsfree_get_status(nullptr, &status) != 0 ||
      status.call != PBL_BT_HANDSFREE_CALL_ACTIVE || status.audio) {
    return;
  }

  (void)pbl_bt_handsfree_set_audio(nullptr, true);
}

/* The phone did not connect or bring the audio: what it brings later is something else. */
static void prv_audio_timeout(struct pbl_work *work) {
  struct pbl_bt_handsfree_status status;

  if (pbl_bt_handsfree_get_status(nullptr, &status) == 0 &&
      status.call == PBL_BT_HANDSFREE_CALL_IDLE && !status.audio) {
    prv_audio_unwanted();
  }
}

static int prv_start_assistant(void) {
  const int ret = pbl_bt_handsfree_set_assistant(nullptr, true);

  if (ret == 0) {
    (void)pbl_delayed_work_reschedule(&pbl_sys_workq, &s_audio_timeout_work,
                                      PBL_MSEC(AUDIO_WAIT_MS));
  } else {
    PBL_LOG_ERR("Could not start the assistant (%d)", ret);
    prv_audio_unwanted();
  }

  return ret;
}

/* Without a call, the audio wanted is that of the assistant. */
static void prv_assistant_ended(void) {
  if (s_call == PBL_BT_HANDSFREE_CALL_IDLE) {
    prv_audio_unwanted();
  }
}

static void prv_handle_call(const struct pbl_bt_handsfree_event *event) {
  const enum pbl_bt_handsfree_call previous = s_call;

  s_call = event->call.state;
  PBL_LOG_DBG("Call state %d", (int)s_call);

  switch (s_call) {
    case PBL_BT_HANDSFREE_CALL_INCOMING:
      /* The microphone does not stay open from the assistant to a call not answered yet. */
      if (!atomic_load(&s_taking_call) && atomic_exchange(&s_audio_wanted, false) &&
          previous == PBL_BT_HANDSFREE_CALL_IDLE) {
        (void)pbl_bt_handsfree_set_audio(nullptr, false);
      }
      /* The call in course ended with another one waiting. */
      if (previous == PBL_BT_HANDSFREE_CALL_ACTIVE) {
        prv_put_phone_event(PhoneEventType_End, nullptr, nullptr);
      }
      prv_put_phone_event(PhoneEventType_Incoming, event->call.number, nullptr);
      break;
    case PBL_BT_HANDSFREE_CALL_ACTIVE:
      atomic_store(&s_taking_call, false);
      prv_put_phone_event(PhoneEventType_Start, nullptr, nullptr);
      if (atomic_load(&s_audio_wanted)) {
        (void)pbl_delayed_work_reschedule(&pbl_sys_workq, &s_take_audio_work,
                                          PBL_MSEC(PHONE_AUDIO_MS));
      }
      break;
    case PBL_BT_HANDSFREE_CALL_IDLE:
      prv_audio_unwanted();
      if (previous == PBL_BT_HANDSFREE_CALL_INCOMING) {
        prv_put_phone_event(PhoneEventType_Hide, nullptr, nullptr);
      } else if (previous == PBL_BT_HANDSFREE_CALL_ACTIVE) {
        prv_put_phone_event(PhoneEventType_End, nullptr, nullptr);
      }
      break;
    default:
      break;
  }

  prv_release_later();
}

static void prv_handle_audio_disconnected(void) {
  struct pbl_audio_caps caps;

  prv_high_load(false);

  /* The other users of the microphone leave its gain alone. */
  if (pbl_audio_get_caps(MIC, PBL_AUDIO_CAPTURE, &caps) == 0) {
    (void)pbl_audio_set_gain(MIC, PBL_AUDIO_CAPTURE, caps.gain_default_mdb);
  }
}

/* Runs on the host thread. */
static void prv_handsfree_event(const struct pbl_bt_handsfree_event *event, void *arg) {
  switch (event->type) {
    case PBL_BT_HANDSFREE_EVENT_SERVICE_CONNECTED:
      PBL_LOG_INFO("Hands-free connected");
      atomic_store(&s_connected, true);
      atomic_store(&s_last_error, 0);
      if (atomic_exchange(&s_assistant_pending, false)) {
        (void)prv_start_assistant();
      }
      prv_release_later();
      break;
    case PBL_BT_HANDSFREE_EVENT_SERVICE_FAILED:
      PBL_LOG_WRN("Hands-free connection failed (%d)", event->status);
      atomic_store(&s_last_error, event->status);
      break;
    case PBL_BT_HANDSFREE_EVENT_SERVICE_DISCONNECTED:
      PBL_LOG_INFO("Hands-free disconnected");
      atomic_store(&s_connected, false);
      prv_audio_unwanted();
      if (s_call != PBL_BT_HANDSFREE_CALL_IDLE) {
        /* The call goes on at the phone, which the event that follows does not tell. */
        s_call = PBL_BT_HANDSFREE_CALL_IDLE;
        prv_put_phone_event(PhoneEventType_Disconnect, nullptr, nullptr);
      }
      break;
    case PBL_BT_HANDSFREE_EVENT_CALL:
      if (event->call.state != s_call) {
        prv_handle_call(event);
      }
      break;
    case PBL_BT_HANDSFREE_EVENT_CALLER:
      if (!event->caller.repeated) {
        prv_put_phone_event(PhoneEventType_CallerID, event->caller.number, event->caller.name);
      }
      break;
    case PBL_BT_HANDSFREE_EVENT_CALLER_NAME:
      prv_put_phone_event(PhoneEventType_CallerID, event->caller.number, event->caller.name);
      break;
    case PBL_BT_HANDSFREE_EVENT_AUDIO_CONNECTED:
      if (!atomic_load(&s_audio_wanted)) {
        PBL_LOG_DBG("Audio brought by the phone, refused");
        (void)pbl_bt_handsfree_set_audio(event->addr, false);
        break;
      }
      PBL_LOG_INFO("Call audio connected, wideband %d", (int)event->audio.wideband);
      prv_high_load(true);
      break;
    case PBL_BT_HANDSFREE_EVENT_AUDIO_FAILED:
      PBL_LOG_WRN("Call audio failed (%d), streams %d", event->audio_failed.status,
                  (int)event->audio_failed.streams);
      prv_assistant_ended();
      break;
    case PBL_BT_HANDSFREE_EVENT_AUDIO_DISCONNECTED:
      PBL_LOG_INFO("Call audio disconnected");
      prv_handle_audio_disconnected();
      prv_assistant_ended();
      break;
    case PBL_BT_HANDSFREE_EVENT_COMMAND:
      if (event->command.result != PBL_BT_HANDSFREE_RESULT_ACCEPTED) {
        PBL_LOG_WRN("Command failed (%d)", (int)event->command.result);
        prv_assistant_ended();
      }
      break;
    default:
      break;
  }
}

/* Runs on the host thread. */
static void prv_link_event(const struct pbl_bt_link_event *event, void *arg) {
  switch (event->type) {
    case PBL_BT_LINK_EVENT_UP:
      PBL_LOG_INFO("Classic connected");
      break;
    case PBL_BT_LINK_EVENT_DOWN:
      PBL_LOG_INFO("Classic disconnected, reason 0x%03x", (unsigned int)event->down.reason);
      break;
    case PBL_BT_LINK_EVENT_UNTRUSTED:
      PBL_LOG_WRN("The phone has no Classic key for the device");
      break;
    default:
      break;
  }
}

static struct pbl_bt_link_listener s_link_listener = {.fn = prv_link_event};

static bool prv_is_pairing_with(const uint8_t *addr) {
  return s_pairing && memcmp(s_pair_addr, addr, sizeof(s_pair_addr)) == 0;
}

static void prv_pair_end(int status) {
  PBL_LOG_INFO("Classic pairing ended (%d)", status);
  s_pairing = false;
  (void)ble_br_gap_set_pairable(false);
  atomic_store(&s_last_error, status);
  prv_release_later();
  if (s_pair_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
    pbl_bt_pairing_notify_completed(s_pair_conn_handle, status == 0);
    s_pair_conn_handle = BLE_HS_CONN_HANDLE_NONE;
  }
}

static void prv_pair_confirm(const struct ble_br_gap_event *event) {
  struct pbl_bt_link_status status;
  char token[sizeof("000000")];

  /* Only the phone the user asked for: any other one pairs over Low Energy. */
  if (!prv_is_pairing_with(event->user_confirm.addr) ||
      pbl_bt_link_get_status(event->user_confirm.addr, &status) != 0 || !status.up) {
    (void)ble_br_gap_user_confirm(event->user_confirm.addr, false);
    return;
  }

  s_pair_conn_handle = status.conn_handle;
  snprintf(token, sizeof(token), "%06" PRIu32, event->user_confirm.numeric_value % 1000000U);
  pbl_bt_pairing_notify_request(s_pair_conn_handle, nullptr, token);
}

/* Runs on the host thread. The device is never discoverable over Classic. */
static void prv_br_gap_event(const struct ble_br_gap_event *event, void *arg) {
  switch (event->type) {
    case BLE_BR_GAP_EVENT_USER_CONFIRM:
      prv_pair_confirm(event);
      break;
    case BLE_BR_GAP_EVENT_PAIRING_COMPLETE:
      if (prv_is_pairing_with(event->pairing_complete.addr)) {
        prv_pair_end(event->pairing_complete.status);
      }
      break;
    /* What ends it before it gets that far. */
    case BLE_BR_GAP_EVENT_CONNECT:
      if (event->connect.status != 0 && prv_is_pairing_with(event->connect.addr)) {
        prv_pair_end(event->connect.status);
      }
      break;
    case BLE_BR_GAP_EVENT_DISCONNECT:
      if (prv_is_pairing_with(event->disconnect.addr)) {
        prv_pair_end(event->disconnect.reason);
      }
      break;
    default:
      break;
  }
}

void bt_handsfree_init(void) {
  int ret;

  if (ble_br_gap_set_class_of_device(CLASS_OF_DEVICE) != 0) {
    PBL_LOG_ERR("Could not set the class of device");
  }

  pbl_bt_link_init(prv_br_gap_event, nullptr);
  pbl_bt_link_listener_register(&s_link_listener);

  s_config.mic = MIC;
  s_config.speaker = SPEAKER;
  ret = pbl_bt_handsfree_init(&s_config, prv_handsfree_event, nullptr);
  if (ret != 0) {
    PBL_LOG_ERR("No hands-free calls (%d)", ret);
    return;
  }

#ifdef CONFIG_BT_PHONEBOOK
  ret = pbl_bt_phonebook_init(nullptr, nullptr);
  if (ret != 0) {
    PBL_LOG_WRN("No copy of the contacts (%d)", ret);
  }
#endif

  s_enabled = bt_settings_get_handsfree();
  s_initialized = true;
}

/* Connects to the phone, which has AUDIO_WAIT_MS for it. The audio wanted is to be set before. */
static int prv_connect(void) {
  struct pbl_bt_link_status status;
  int ret = -ENOTCONN;

  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  if (s_running && s_enabled) {
    ret = pbl_bt_link_start();
    if (ret != 0) {
      PBL_LOG_ERR("Classic link failed to start (%d)", ret);
    } else if (pbl_bt_link_get_status(nullptr, &status) != 0) {
      /* No phone has a Classic key. */
      ret = -ENOTCONN;
    }
  }
  pbl_mutex_unlock(&s_lock);

  if (ret == 0) {
    (void)pbl_delayed_work_reschedule(&pbl_sys_workq, &s_audio_timeout_work,
                                      PBL_MSEC(AUDIO_WAIT_MS));
  } else {
    prv_audio_unwanted();
  }

  return ret;
}

void bt_handsfree_handle_start(void) {
  if (!s_initialized) {
    return;
  }

  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  s_running = true;
  pbl_mutex_unlock(&s_lock);
}

void bt_handsfree_handle_stop(void) {
  if (!s_initialized) {
    return;
  }

  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  s_running = false;
  if (s_enabled) {
    (void)pbl_bt_link_stop();
  }
  pbl_mutex_unlock(&s_lock);
}

bool bt_handsfree_is_enabled(void) {
  bool enabled;

  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  enabled = s_enabled;
  pbl_mutex_unlock(&s_lock);

  return enabled;
}

void bt_handsfree_set_enabled(bool enabled) {
  if (!s_initialized) {
    return;
  }

  pbl_mutex_lock(&s_lock, PBL_FOREVER);
  if (enabled != s_enabled) {
    s_enabled = enabled;
    bt_settings_set_handsfree(enabled);
    if (s_running && !enabled) {
      (void)pbl_bt_link_stop();
    }
  }
  pbl_mutex_unlock(&s_lock);
}

void bt_handsfree_handle_bond_deleted(const uint8_t *addr) {
  if (!s_initialized) {
    return;
  }

  (void)pbl_bt_link_disconnect(addr);
#ifdef CONFIG_BT_PHONEBOOK
  (void)pbl_bt_phonebook_clear(addr);
#endif
}

bool bt_handsfree_is_connected(void) {
  return atomic_load(&s_connected);
}

int bt_handsfree_get_last_error(void) {
  return atomic_load(&s_last_error);
}

static void prv_find_phone(const struct pbl_bt_bond_info *info, void *user_data) {
  /* Only a public address is that of the phone over Classic too. */
  if (info->addr.type == BLE_ADDR_PUBLIC) {
    *(ble_addr_t *)user_data = info->addr;
  }
}

static int prv_pair_call(void *arg) {
  const ble_addr_t *phone = arg;
  int ret;

  /* A key the phone does not have would be tried instead of pairing. */
  (void)ble_br_gap_delete_link_key(phone->val);
  if (ble_br_gap_set_pairable(true) != 0) {
    return -EIO;
  }

  memcpy(s_pair_addr, phone->val, sizeof(s_pair_addr));
  s_pairing = true;
  atomic_store(&s_last_error, -EINPROGRESS);

  /* The hands-free service secures the link, which pairs without a key. */
  ret = pbl_bt_link_connect(s_pair_addr);
  if (ret != 0) {
    prv_pair_end(BLE_HS_EUNKNOWN);
  }

  return ret;
}

int bt_handsfree_pair(void) {
  ble_addr_t phone = {.type = BLE_ADDR_RANDOM};

  if (!bt_handsfree_is_enabled()) {
    return -EAGAIN;
  }
  if (bt_handsfree_is_connected()) {
    return -EALREADY;
  }

  pbl_bt_foreach_bond(prv_find_phone, &phone);
  if (phone.type != BLE_ADDR_PUBLIC) {
    atomic_store(&s_last_error, -ENOENT);
    return -ENOENT;
  }

  return ble_br_gap_call(prv_pair_call, &phone);
}

int bt_handsfree_answer(void) {
  int ret;

  atomic_store(&s_audio_wanted, true);
  ret = pbl_bt_handsfree_answer(nullptr);
  if (ret != 0) {
    atomic_store(&s_audio_wanted, false);
    PBL_LOG_ERR("Could not answer the call (%d)", ret);
  }

  return ret;
}

void bt_handsfree_take_call(void) {
  if (!bt_handsfree_is_enabled()) {
    return;
  }

  atomic_store(&s_assistant_pending, false);
  atomic_store(&s_taking_call, true);
  atomic_store(&s_audio_wanted, true);
  (void)prv_connect();
}

int bt_handsfree_hangup(void) {
  const int ret = pbl_bt_handsfree_hangup(nullptr);

  if (ret != 0) {
    PBL_LOG_ERR("Could not end the call (%d)", ret);
  }

  return ret;
}

enum bt_handsfree_assistant bt_handsfree_get_assistant(void) {
  struct pbl_bt_handsfree_status status;

  if (!atomic_load(&s_audio_wanted) || pbl_bt_handsfree_get_status(nullptr, &status) != 0 ||
      status.call != PBL_BT_HANDSFREE_CALL_IDLE) {
    return BT_HANDSFREE_ASSISTANT_OFF;
  }

  return status.audio ? BT_HANDSFREE_ASSISTANT_ON : BT_HANDSFREE_ASSISTANT_STARTING;
}

int bt_handsfree_toggle_assistant(void) {
  struct pbl_bt_handsfree_status status;
  bool told;
  int ret;

  if (pbl_bt_handsfree_get_status(nullptr, &status) != 0) {
    return -ENOTCONN;
  }
  if (status.call != PBL_BT_HANDSFREE_CALL_IDLE) {
    return -EBUSY;
  }

  if (atomic_load(&s_audio_wanted)) {
    told = !atomic_load(&s_assistant_pending);
    prv_audio_unwanted();
    ret = told ? pbl_bt_handsfree_set_assistant(nullptr, false) : 0;
    /* Whatever the phone makes of it, the microphone is closed. */
    (void)pbl_bt_handsfree_set_audio(nullptr, false);
    if (ret != 0) {
      PBL_LOG_ERR("Could not stop the assistant (%d)", ret);
    }
    return ret;
  }

  atomic_store(&s_assistant_pending, true);
  atomic_store(&s_audio_wanted, true);
  ret = prv_connect();
  /* Still connected from before: there is no connection to wait for. */
  if (ret == 0 && bt_handsfree_is_connected() && atomic_exchange(&s_assistant_pending, false)) {
    ret = prv_start_assistant();
  }

  return ret;
}

#ifdef CONFIG_SHELL
#include <pbl/shell/shell.h>

static int prv_cmd_calls(const struct pbl_shell *sh, size_t argc, char **argv) {
  if (argc > 1) {
    if (strcmp(argv[1], "on") == 0) {
      bt_handsfree_set_enabled(true);
    } else if (strcmp(argv[1], "off") == 0) {
      bt_handsfree_set_enabled(false);
    } else {
      pbl_shell_error(sh, "invalid mode '%s'", argv[1]);
      return -EINVAL;
    }
  }

  pbl_shell_print(sh, "Calls %s, hands-free %s", bt_handsfree_is_enabled() ? "on" : "off",
                  bt_handsfree_is_connected() ? "connected" : "not connected");
  return 0;
}

PBL_SHELL_SUBCMD_ADD(sub_pebble_bt, calls, nullptr, "Hands-free calls [on|off]", prv_cmd_calls, 1,
                     1);
#endif
