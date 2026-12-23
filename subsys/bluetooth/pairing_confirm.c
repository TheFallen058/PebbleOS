/* SPDX-FileCopyrightText: 2025 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <stdint.h>

#include <pbl/bluetooth/pairing_confirm.h>
#include <pbl/logging/logging.h>

#include <host/ble_br_gap.h>
#include <host/ble_hs.h>
#include <host/ble_sm.h>

PBL_LOG_MODULE_DECLARE(bt, CONFIG_BT_LOG_LEVEL);

PBL_ITERABLE_SECTION_DECLARE(const struct pbl_bt_pairing_listener, bt_pairing);

void pbl_bt_pairing_notify_request(uint16_t conn_handle, const char *device_name,
                                   const char *confirmation_token) {
  PBL_ITERABLE_SECTION_FOREACH(const struct pbl_bt_pairing_listener, bt_pairing, listener) {
    if (listener->request != nullptr) {
      listener->request(conn_handle, device_name, confirmation_token);
    }
  }
}

void pbl_bt_pairing_notify_completed(uint16_t conn_handle, bool success) {
  PBL_ITERABLE_SECTION_FOREACH(const struct pbl_bt_pairing_listener, bt_pairing, listener) {
    if (listener->completed != nullptr) {
      listener->completed(conn_handle, success);
    }
  }
}

void pbl_bt_pairing_confirm(uint16_t conn_handle, bool is_confirmed) {
#ifdef CONFIG_NIMBLE_BLE_BREDR
  struct ble_br_gap_conn_desc desc;

  /* The handles of the two transports are the controller's, and never the same. */
  if (ble_br_gap_conn_find(conn_handle, &desc) == 0) {
    (void)ble_br_gap_user_confirm(desc.addr, is_confirmed);
    return;
  }
#endif

  struct ble_sm_io key = {
    .action = BLE_SM_IOACT_NUMCMP,
    .numcmp_accept = is_confirmed,
  };
  int rc = ble_sm_inject_io(conn_handle, &key);

  PBL_LOG_DBG("ble_sm_inject_io rc=0x%04x", (uint16_t)rc);
}
