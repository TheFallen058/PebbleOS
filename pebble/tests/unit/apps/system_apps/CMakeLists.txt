# SPDX-FileCopyrightText: 2026 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0

add_subdirectory(health)
add_subdirectory(launcher)
add_subdirectory(music)
add_subdirectory(notifications)
add_subdirectory(timeline)
add_subdirectory(weather)
add_subdirectory(workout)

pebble_unit_test(test_phone_assistant
  SOURCES
    pebble/apps/normal/system/phone_assistant.c
)
