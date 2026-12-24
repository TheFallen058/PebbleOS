/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/**
 * @defgroup services_bluetooth_handsfree Hands-free calls
 * @ingroup services_bluetooth
 * @brief The calls of the phone over Bluetooth Classic, with their audio on the device.
 *
 * The phone gets its Classic link key from the pairing over Low Energy, and connects its
 * hands-free service by itself. A phone paired before, without that key, gets one with
 * bt_handsfree_pair(). Its calls are then told to the phone call service
 * (@ref services_phone_call) from the @c PhoneCallSource_Handsfree source, which it prefers to
 * the other sources.
 *
 * The audio of a call is only taken once the call was answered here: the audio of any other
 * call is given back to the phone. So is any audio without a call, but that of the voice
 * assistant of the phone once it was started here.
 *
 * The phone can only connect while the calls are turned on, which they are not by default: the
 * device does not listen over Classic otherwise.
 * @{
 */

/** @brief Initialize the service, once the Bluetooth stack is initialized and before it starts. */
void bt_handsfree_init(void);

/**
 * @brief Take connections over Classic, if the calls are turned on. Call it each time the
 *        Bluetooth stack has started.
 */
void bt_handsfree_handle_start(void);

/** @brief End the connections over Classic. Call it before the Bluetooth stack stops. */
void bt_handsfree_handle_stop(void);

/**
 * @brief Remove what is kept of a phone whose bond was deleted, and disconnect from it.
 *
 * @param addr Identity address of the phone, 6 bytes, the least significant first.
 */
void bt_handsfree_handle_bond_deleted(const uint8_t *addr);

/**
 * @brief Tell whether the calls are turned on.
 *
 * @return True if the phone can connect over Classic while the Bluetooth stack runs.
 */
bool bt_handsfree_is_enabled(void);

/**
 * @brief Turn the calls on or off, which is kept across resets.
 *
 * Turned off, the phone is disconnected over Classic, and cannot connect.
 *
 * @param enabled Whether the phone can connect over Classic.
 */
void bt_handsfree_set_enabled(bool enabled);

/**
 * @brief Tell whether the hands-free service of the phone is connected.
 *
 * @return True if the calls of the phone are told by this service.
 */
bool bt_handsfree_is_connected(void);

/**
 * @brief Pair with the bonded phone over Classic as well, which leaves its bond over Low Energy
 *        as it is.
 *
 * The user confirms it on both devices. The hands-free service is connected after it.
 *
 * @return 0 if the phone is being connected to, @c -EAGAIN with the calls turned off,
 *         @c -EALREADY if the hands-free service is connected, @c -ENOENT without a phone to pair
 *         with, or another negative errno.
 */
int bt_handsfree_pair(void);

/**
 * @brief Tell how connecting the hands-free service went last.
 *
 * @return 0 if nothing failed, @c -EINPROGRESS while pairing, @c -ENOENT without a phone to
 *         pair with, or the code of the Bluetooth host for the failure.
 */
int bt_handsfree_get_last_error(void);

/**
 * @brief Answer the incoming call, and take its audio.
 *
 * @return 0 if the phone was told, or a negative errno.
 */
int bt_handsfree_answer(void);

/**
 * @brief Reject the incoming call, or end the one in course.
 *
 * @return 0 if the phone was told, or a negative errno.
 */
int bt_handsfree_hangup(void);

/**
 * @brief Start the voice assistant of the phone, with its audio on the device, or stop it if it
 *        was started here.
 *
 * @return 0 if the phone was told, @c -EBUSY during a call, or another negative errno.
 */
int bt_handsfree_toggle_assistant(void);

/** @brief What the voice assistant of the phone, started here, is at. */
enum bt_handsfree_assistant {
  /** It was not started here, or it ended. */
  BT_HANDSFREE_ASSISTANT_OFF,
  /** The phone was told, and has not brought its audio yet. */
  BT_HANDSFREE_ASSISTANT_STARTING,
  /** Its audio is on the device. */
  BT_HANDSFREE_ASSISTANT_ON,
};

/**
 * @brief Tell what the voice assistant started here is at.
 *
 * @return @c BT_HANDSFREE_ASSISTANT_OFF also during a call.
 */
enum bt_handsfree_assistant bt_handsfree_get_assistant(void);

/** @} */
