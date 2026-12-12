/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <fake_pfs.h>
#include <pbl_test.h>

#include <pbl/fs/fs.h>
#include <pebble/services/process_management/launcher_folder_storage.h>
#include "pbl/util/size.h"

#include <string.h>

// Stubs
////////////////////////////////////
#include "stubs_analytics.h"
#include "stubs_hexdump.h"
#include "stubs_logging.h"
#include "stubs_mutex.h"
#include "stubs_passert.h"
#include "stubs_pbl_malloc.h"
#include "stubs_pebble_tasks.h"
#include "stubs_prompt.h"
#include "stubs_rand_ptr.h"
#include "stubs_serial.h"
#include "stubs_sleep.h"
#include "stubs_task_wdt.h"

// Fakes
////////////////////////////////////
#include "fake_spi_flash.h"

#define FOLDER_FILE "lnc_fld"

static const Uuid s_uuid_a = {0x1e, 0xb1, 0xd3, 0x9b, 0x56, 0x98, 0x48, 0x44,
                              0xb3, 0x94, 0x1f, 0x87, 0xb6, 0xbe, 0xae, 0x67};
static const Uuid s_uuid_b = {0xb8, 0x26, 0x2e, 0x08, 0x57, 0xe9, 0x4e, 0x58,
                              0x88, 0x02, 0x45, 0xfd, 0xfe, 0xe0, 0xac, 0x77};
static const Uuid s_uuid_c = {0xaf, 0xcc, 0x68, 0x76, 0x8f, 0x84, 0x44, 0xe0,
                              0xbb, 0x8b, 0x02, 0x3f, 0xfb, 0x2d, 0x7c, 0x2c};

// Builder
////////////////////////////////////

typedef struct ConfigBuilder {
  //! Larger than the biggest valid configuration so the over-limit cases fit too.
  uint8_t bytes[2048];
  size_t size;
} ConfigBuilder;

static ConfigBuilder s_builder;

static LauncherFolderConfig *prv_config(void) {
  return (LauncherFolderConfig *)s_builder.bytes;
}

static void prv_builder_reset(void) {
  memset(&s_builder, 0, sizeof(s_builder));
  prv_config()->version = LAUNCHER_FOLDER_STORAGE_VERSION;
  s_builder.size = sizeof(LauncherFolderConfig);
}

static LauncherFolderRecord *prv_builder_add(LauncherFolderId folder_id, const char *name,
                                             const Uuid *members, uint8_t member_count) {
  LauncherFolderRecord *record = (LauncherFolderRecord *)&s_builder.bytes[s_builder.size];
  record->folder_id = folder_id;
  record->member_count = member_count;
  strncpy(record->name, name, sizeof(record->name) - 1);
  if (member_count) {
    memcpy((uint8_t *)record + sizeof(*record), members, member_count * sizeof(Uuid));
  }
  s_builder.size += sizeof(*record) + (member_count * sizeof(Uuid));
  prv_config()->folder_count++;
  prv_config()->data_size = s_builder.size - sizeof(LauncherFolderConfig);
  return record;
}

static void prv_write_file(const void *data, size_t size) {
  struct pbl_fs_file file;
  pbl_test_assert_eq(pbl_fs_open(&file, "/lnc_fld", PBL_FS_O_REPLACE | PBL_FS_O_CREATE), 0);
  pbl_test_assert_eq(pbl_fs_truncate(&file, size), 0);
  pbl_test_assert_eq(pbl_fs_write(&file, data, size), (int)size);
  pbl_test_assert_eq(pbl_fs_close(&file), 0);
  launcher_folder_storage_reset_for_tests();
}

// Setup
////////////////////////////////////

PBL_TEST_SETUP(launcher_folder_storage) {
  fake_spi_flash_init(0, 0x1000000);
  fake_pfs_mount();
  launcher_folder_storage_init();
  launcher_folder_storage_reset_for_tests();
  prv_builder_reset();
}

PBL_TEST_TEARDOWN(launcher_folder_storage) {}

// Layout
////////////////////////////////////

PBL_TEST(launcher_folder_storage, no_file_means_no_config) {
  pbl_test_assert(launcher_folder_storage_read() == NULL);
}

PBL_TEST(launcher_folder_storage, round_trip) {
  const Uuid games[] = {s_uuid_a, s_uuid_b};
  prv_builder_add(3, "Games", games, PBL_ARRAY_SIZE(games));
  prv_builder_add(7, "Navigation", &s_uuid_c, 1);

  pbl_test_assert(launcher_folder_storage_write(s_builder.bytes, s_builder.size));

  LauncherFolderConfig *config = launcher_folder_storage_read();
  pbl_test_assert(config != NULL);
  pbl_test_assert_eq(config->version, LAUNCHER_FOLDER_STORAGE_VERSION);
  pbl_test_assert_eq(config->folder_count, 2);

  const LauncherFolderRecord *games_record = launcher_folder_config_find(config, 3);
  pbl_test_assert(games_record != NULL);
  pbl_test_assert_str_eq(games_record->name, "Games");
  pbl_test_assert_eq(games_record->member_count, 2);

  const LauncherFolderRecord *nav_record = launcher_folder_config_find(config, 7);
  pbl_test_assert(nav_record != NULL);
  pbl_test_assert_str_eq(nav_record->name, "Navigation");

  pbl_test_assert(launcher_folder_config_find(config, 4) == NULL);
  pbl_test_assert(launcher_folder_config_find(config, LAUNCHER_FOLDER_ID_ROOT) == NULL);

  app_free(config);
}

PBL_TEST(launcher_folder_storage, membership_lookup) {
  const Uuid games[] = {s_uuid_a, s_uuid_b};
  prv_builder_add(3, "Games", games, PBL_ARRAY_SIZE(games));
  pbl_test_assert(launcher_folder_storage_write(s_builder.bytes, s_builder.size));

  LauncherFolderConfig *config = launcher_folder_storage_read();
  pbl_test_assert(config != NULL);
  pbl_test_assert_eq(launcher_folder_config_get_folder_for_app(config, &s_uuid_a), 3);
  pbl_test_assert_eq(launcher_folder_config_get_folder_for_app(config, &s_uuid_b), 3);
  // An app that is in no folder stays in the launcher root.
  pbl_test_assert_eq(launcher_folder_config_get_folder_for_app(config, &s_uuid_c),
                    LAUNCHER_FOLDER_ID_ROOT);
  pbl_test_assert_eq(launcher_folder_config_get_folder_for_app(NULL, &s_uuid_a),
                    LAUNCHER_FOLDER_ID_ROOT);

  app_free(config);
}

PBL_TEST(launcher_folder_storage, empty_config_removes_stored_one) {
  prv_builder_add(3, "Games", &s_uuid_a, 1);
  pbl_test_assert(launcher_folder_storage_write(s_builder.bytes, s_builder.size));
  LauncherFolderConfig *config = launcher_folder_storage_read();
  pbl_test_assert(config != NULL);
  app_free(config);

  prv_builder_reset();
  pbl_test_assert(launcher_folder_storage_write(s_builder.bytes, s_builder.size));
  pbl_test_assert(launcher_folder_storage_read() == NULL);
}

PBL_TEST(launcher_folder_storage, folder_with_no_members_is_kept) {
  // The phone keeps empty folders so a temporarily uninstalled app does not lose its grouping;
  // the launcher is what hides them.
  prv_builder_add(3, "Games", NULL, 0);
  pbl_test_assert(launcher_folder_storage_write(s_builder.bytes, s_builder.size));

  LauncherFolderConfig *config = launcher_folder_storage_read();
  pbl_test_assert(config != NULL);
  pbl_test_assert_eq(config->folder_count, 1);
  pbl_test_assert_eq(launcher_folder_config_find(config, 3)->member_count, 0);
  app_free(config);
}

// Validation
////////////////////////////////////

PBL_TEST(launcher_folder_storage, rejects_short_blob) {
  pbl_test_assert(!launcher_folder_config_is_valid(NULL, 0));
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, 1));
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, sizeof(LauncherFolderConfig) - 1));
}

PBL_TEST(launcher_folder_storage, rejects_unsupported_version) {
  prv_builder_add(3, "Games", &s_uuid_a, 1);
  prv_config()->version = LAUNCHER_FOLDER_STORAGE_VERSION + 1;
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
  pbl_test_assert(!launcher_folder_storage_write(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_truncated_payload) {
  prv_builder_add(3, "Games", &s_uuid_a, 1);
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size - 1));
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, sizeof(LauncherFolderConfig)));
}

PBL_TEST(launcher_folder_storage, rejects_data_size_mismatch) {
  prv_builder_add(3, "Games", &s_uuid_a, 1);
  prv_config()->data_size += 1;
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_trailing_bytes) {
  prv_builder_add(3, "Games", &s_uuid_a, 1);
  prv_config()->data_size += 4;
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size + 4));
}

PBL_TEST(launcher_folder_storage, rejects_member_count_past_end) {
  LauncherFolderRecord *record = prv_builder_add(3, "Games", &s_uuid_a, 1);
  record->member_count = 5;
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_root_folder_id) {
  prv_builder_add(LAUNCHER_FOLDER_ID_ROOT, "Games", &s_uuid_a, 1);
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_duplicate_folder_id) {
  prv_builder_add(3, "Games", &s_uuid_a, 1);
  prv_builder_add(3, "Navigation", &s_uuid_b, 1);
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_empty_name) {
  prv_builder_add(3, "", &s_uuid_a, 1);
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_unterminated_name) {
  LauncherFolderRecord *record = prv_builder_add(3, "Games", &s_uuid_a, 1);
  memset(record->name, 'x', sizeof(record->name));
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, accepts_longest_name) {
  char name[LAUNCHER_FOLDER_NAME_BUFFER_SIZE];
  memset(name, 'x', sizeof(name));
  name[LAUNCHER_FOLDER_NAME_MAX_LENGTH] = '\0';
  prv_builder_add(3, name, &s_uuid_a, 1);
  pbl_test_assert(launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_invalid_utf8_name) {
  LauncherFolderRecord *record = prv_builder_add(3, "Games", &s_uuid_a, 1);
  record->name[0] = (char)0xc3;
  record->name[1] = (char)0x28;
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, accepts_multibyte_name) {
  prv_builder_add(3, "Jeux \xf0\x9f\x8e\xae", &s_uuid_a, 1);
  pbl_test_assert(launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_app_twice_in_one_folder) {
  const Uuid members[] = {s_uuid_a, s_uuid_a};
  prv_builder_add(3, "Games", members, PBL_ARRAY_SIZE(members));
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_app_in_two_folders) {
  prv_builder_add(3, "Games", &s_uuid_a, 1);
  prv_builder_add(4, "Navigation", &s_uuid_a, 1);
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_invalid_member_uuid) {
  const Uuid system_uuid = UUID_SYSTEM;
  prv_builder_add(3, "Games", &system_uuid, 1);
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_too_many_folders) {
  char name[8];
  for (int i = 0; i < LAUNCHER_FOLDER_MAX_COUNT + 1; i++) {
    snprintf(name, sizeof(name), "F%d", i);
    prv_builder_add(i + 1, name, NULL, 0);
  }
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

PBL_TEST(launcher_folder_storage, rejects_too_many_members) {
  Uuid members[LAUNCHER_FOLDER_MAX_MEMBERS_TOTAL + 1];
  for (unsigned int i = 0; i < PBL_ARRAY_SIZE(members); i++) {
    members[i] = s_uuid_a;
    members[i].byte0 = (uint8_t)i;
    members[i].byte1 = (uint8_t)(i >> 8);
  }
  prv_builder_add(3, "Games", members, PBL_ARRAY_SIZE(members));
  pbl_test_assert(!launcher_folder_config_is_valid(s_builder.bytes, s_builder.size));
}

// Corrupt storage
////////////////////////////////////

PBL_TEST(launcher_folder_storage, corrupt_file_is_discarded) {
  prv_builder_add(3, "Games", &s_uuid_a, 1);
  prv_config()->version = LAUNCHER_FOLDER_STORAGE_VERSION + 1;
  prv_write_file(s_builder.bytes, s_builder.size);

  pbl_test_assert(launcher_folder_storage_read() == NULL);
  // The bad file is dropped so the launcher does not re-read it on every open.
  launcher_folder_storage_reset_for_tests();
  pbl_test_assert(launcher_folder_storage_read() == NULL);
}

PBL_TEST(launcher_folder_storage, truncated_file_is_discarded) {
  prv_builder_add(3, "Games", &s_uuid_a, 1);
  prv_write_file(s_builder.bytes, s_builder.size - sizeof(Uuid));

  pbl_test_assert(launcher_folder_storage_read() == NULL);
}

PBL_TEST(launcher_folder_storage, garbage_file_is_discarded) {
  uint8_t garbage[64];
  memset(garbage, 0xa5, sizeof(garbage));
  prv_write_file(garbage, sizeof(garbage));

  pbl_test_assert(launcher_folder_storage_read() == NULL);
}
