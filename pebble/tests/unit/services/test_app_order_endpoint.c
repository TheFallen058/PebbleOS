/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl_test.h>

#include <pbl/pp/endpoint.h>
#include <pbl/pp/send.h>
#include <pebble/services/process_management/app_order_storage.h>
#include <pebble/services/process_management/launcher_folder_storage.h>
#include "pbl/util/uuid.h"

#include "stubs_logging.h"

extern void app_order_protocol_msg_callback(struct pbl_pp_session *session, const uint8_t *data,
                                            size_t length);

enum {
  AppOrderCommandOrder = 0x01,
  AppOrderCommandFolders = 0x02,
  AppOrderResponseSuccess = 0x01,
  AppOrderResponseFailure = 0x02,
  AppOrderResponseInvalid = 0x03,
  AppOrderEndpointId = PBL_PP_ENDPOINT_APP_ORDER,
};

static uint8_t s_response;
static uint8_t s_response_count;
static uint8_t s_order_write_count;
static uint8_t s_order_uuid_count;
static uint8_t s_folder_write_count;
static size_t s_folder_size;
static bool s_folder_valid;
static bool s_folder_write_success;

// Fakes
////////////////////////////////////

int pbl_pp_send(struct pbl_pp_session *session, uint16_t endpoint_id, const uint8_t *data,
                            size_t length, uint32_t timeout_ms) {
  pbl_test_assert_eq(endpoint_id, AppOrderEndpointId);
  pbl_test_assert_eq(length, 1);
  s_response = data[0];
  s_response_count++;
  return 0;
}

void write_uuid_list_to_file(const Uuid *uuid_list, uint8_t count) {
  s_order_write_count++;
  s_order_uuid_count = count;
}

bool launcher_folder_config_is_valid(const void *data, size_t size) {
  s_folder_size = size;
  return s_folder_valid;
}

bool launcher_folder_storage_write(const void *data, size_t size) {
  s_folder_write_count++;
  pbl_test_assert_eq(size, s_folder_size);
  return s_folder_write_success;
}

PBL_TEST_SETUP(app_order_endpoint) {
  s_response = 0;
  s_response_count = 0;
  s_order_write_count = 0;
  s_order_uuid_count = 0;
  s_folder_write_count = 0;
  s_folder_size = 0;
  s_folder_valid = true;
  s_folder_write_success = true;
}

PBL_TEST_TEARDOWN(app_order_endpoint) {}

// Legacy flat order, unchanged
////////////////////////////////////

PBL_TEST(app_order_endpoint, writes_legacy_order) {
  uint8_t message[2 + (2 * UUID_SIZE)] = {AppOrderCommandOrder, 2};

  app_order_protocol_msg_callback(NULL, message, sizeof(message));

  pbl_test_assert_eq(s_order_write_count, 1);
  pbl_test_assert_eq(s_order_uuid_count, 2);
  pbl_test_assert_eq(s_response_count, 1);
  pbl_test_assert_eq(s_response, AppOrderResponseSuccess);
}

PBL_TEST(app_order_endpoint, writes_empty_legacy_order) {
  const uint8_t message[] = {AppOrderCommandOrder, 0};

  app_order_protocol_msg_callback(NULL, message, sizeof(message));

  pbl_test_assert_eq(s_order_write_count, 1);
  pbl_test_assert_eq(s_order_uuid_count, 0);
  pbl_test_assert_eq(s_response, AppOrderResponseSuccess);
}

PBL_TEST(app_order_endpoint, rejects_legacy_count_mismatch) {
  uint8_t message[2 + UUID_SIZE] = {AppOrderCommandOrder, 2};

  app_order_protocol_msg_callback(NULL, message, sizeof(message));

  pbl_test_assert_eq(s_order_write_count, 0);
  pbl_test_assert_eq(s_response_count, 1);
  pbl_test_assert_eq(s_response, AppOrderResponseInvalid);
}

PBL_TEST(app_order_endpoint, rejects_legacy_without_count) {
  const uint8_t message[] = {AppOrderCommandOrder};

  app_order_protocol_msg_callback(NULL, message, sizeof(message));

  pbl_test_assert_eq(s_order_write_count, 0);
  pbl_test_assert_eq(s_response, AppOrderResponseInvalid);
}

// Folder configuration
////////////////////////////////////

PBL_TEST(app_order_endpoint, writes_folder_config) {
  const uint8_t message[] = {AppOrderCommandFolders, LAUNCHER_FOLDER_STORAGE_VERSION, 0, 0, 0};

  app_order_protocol_msg_callback(NULL, message, sizeof(message));

  pbl_test_assert_eq(s_folder_size, sizeof(message) - 1);
  pbl_test_assert_eq(s_folder_write_count, 1);
  pbl_test_assert_eq(s_response, AppOrderResponseSuccess);
}

PBL_TEST(app_order_endpoint, rejects_invalid_folder_config) {
  const uint8_t message[] = {AppOrderCommandFolders, 0xff};
  s_folder_valid = false;

  app_order_protocol_msg_callback(NULL, message, sizeof(message));

  pbl_test_assert_eq(s_folder_write_count, 0);
  pbl_test_assert_eq(s_response, AppOrderResponseInvalid);
}

PBL_TEST(app_order_endpoint, reports_folder_write_failure) {
  const uint8_t message[] = {AppOrderCommandFolders, LAUNCHER_FOLDER_STORAGE_VERSION, 0, 0, 0};
  s_folder_write_success = false;

  app_order_protocol_msg_callback(NULL, message, sizeof(message));

  pbl_test_assert_eq(s_folder_write_count, 1);
  pbl_test_assert_eq(s_response, AppOrderResponseFailure);
}

PBL_TEST(app_order_endpoint, folder_message_does_not_touch_the_flat_order) {
  const uint8_t message[] = {AppOrderCommandFolders, LAUNCHER_FOLDER_STORAGE_VERSION, 0, 0, 0};

  app_order_protocol_msg_callback(NULL, message, sizeof(message));

  pbl_test_assert_eq(s_order_write_count, 0);
}

// Malformed input
////////////////////////////////////

PBL_TEST(app_order_endpoint, rejects_empty_message) {
  app_order_protocol_msg_callback(NULL, NULL, 0);

  pbl_test_assert_eq(s_response_count, 1);
  pbl_test_assert_eq(s_response, AppOrderResponseInvalid);
}

PBL_TEST(app_order_endpoint, rejects_unknown_command) {
  const uint8_t message[] = {0xff};

  app_order_protocol_msg_callback(NULL, message, sizeof(message));

  pbl_test_assert_eq(s_response_count, 1);
  pbl_test_assert_eq(s_response, AppOrderResponseFailure);
  pbl_test_assert_eq(s_order_write_count, 0);
  pbl_test_assert_eq(s_folder_write_count, 0);
}
