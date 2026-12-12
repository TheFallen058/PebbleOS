/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/bluetooth/responsiveness.h>
#include <pbl/logging/logging.h>
#include <pbl/pp/endpoint.h>
#include <pbl/pp/protocol.h>
#include <pbl/pp/send.h>
#include <pbl/pp/session.h>
#include <pbl/util/math.h>
#include <pbl/util/units.h>

#include <pebble/services/music_ams.h>
#include <pebble/services/music_endpoint.h>
#include <pebble/services/music_endpoint_types.h>
#include <pebble/services/music_internal.h>

#include <string.h>

PBL_LOG_MODULE_DECLARE(service_music, CONFIG_SERVICE_MUSIC_LOG_LEVEL);

static struct pbl_bt_responsiveness_req s_low_latency_req;

static bool s_connected;
static bool s_progress_reporting_supported = true;

static void prv_send_music_data_to_handset(const uint8_t *data, size_t length) {
  struct pbl_pp_session *session = pbl_pp_session_get_system();
  if (!session) {
    PBL_LOG_ERR("No system session");
    return;
  }
  pbl_pp_send(session, PBL_PP_ENDPOINT_MUSIC, data, length, PBL_PP_DEFAULT_TIMEOUT_MS);
}

static void prv_send_music_command_to_handset(MusicEndpointCmdID cmd) {
  const uint8_t command = cmd;
  prv_send_music_data_to_handset(&command, sizeof(command));
}

static const uint8_t *prv_read_ptr_and_length_from_buffer(const uint8_t *iter,
                                                          const uint8_t *iter_end,
                                                          const char **out_str,
                                                          size_t *out_length) {
  if (!out_str || !out_length) {
    return nullptr;
  }

  *out_length = *iter;
  *out_str = (const char *)iter + 1;

  iter += 1 + *out_length;
  if (iter > iter_end) {
    PBL_LOG_WRN("Invalid music message");
    return nullptr;
  }
  return iter;
}

static void prv_update_now_playing_info(struct pbl_pp_session *session, const uint8_t *msg,
                                        size_t length) {
  // Read all the lengths from the message so we know how to break it up.
  const uint8_t *read_iter = msg;
  const char *artist_ptr;
  size_t artist_length;

  read_iter =
      prv_read_ptr_and_length_from_buffer(read_iter, msg + length, &artist_ptr, &artist_length);
  if (!read_iter) {
    return;
  }

  const char *album_ptr;
  size_t album_length;
  read_iter =
      prv_read_ptr_and_length_from_buffer(read_iter, msg + length, &album_ptr, &album_length);
  if (!read_iter) {
    return;
  }

  const char *title_ptr;
  size_t title_length;
  read_iter =
      prv_read_ptr_and_length_from_buffer(read_iter, msg + length, &title_ptr, &title_length);
  if (!read_iter) {
    return;
  }

  music_update_now_playing(title_ptr, title_length, artist_ptr, artist_length, album_ptr,
                           album_length);

  if (pbl_pp_session_has_capability(session, PBL_PP_CAP_EXTENDED_MUSIC)) {
    if (read_iter + sizeof(uint32_t) <= msg + length) {
      uint32_t track_duration_ms = *(uint32_t *)read_iter;
      music_update_track_duration(track_duration_ms);
    }
    // TODO: Do something with this info
    // read_iter += 4;
    // if (read_iter + sizeof(uint16_t) <= msg + length) {
    //   uint16_t num_tracks = *(uint16_t *)read_iter;
    // }

    // TODO: Do something with this info
    // read_iter += 2;
    // if (read_iter + sizeof(uint16_t) <= msg + length) {
    //   uint16_t idx_curr_track = *(uint16_t *)read_iter;
    // }
  }
}

static void prv_update_play_state_info(struct pbl_pp_session *session, const uint8_t *msg,
                                       size_t length) {
  if (length < sizeof(MusicEndpointPlayStateInfo)) {
    return;
  }
  MusicEndpointPlayStateInfo *play_state_info = (MusicEndpointPlayStateInfo *)msg;
  MusicPlayerStateUpdate player_state_update;

  switch (play_state_info->play_state) {
    case MusicEndpointPlaybackStatePaused:
      player_state_update.playback_state = MusicPlayStatePaused;
      break;
    case MusicEndpointPlaybackStatePlaying:
      player_state_update.playback_state = MusicPlayStatePlaying;
      break;
    case MusicEndpointPlaybackStateRewinding:
      player_state_update.playback_state = MusicPlayStateRewinding;
      break;
    case MusicEndpointPlaybackStateForwarding:
      player_state_update.playback_state = MusicPlayStateForwarding;
      break;
    case MusicEndpointPlaybackStateUnknown:
      player_state_update.playback_state = MusicPlayStateUnknown;
      break;
    default:
      player_state_update.playback_state = MusicPlayStateInvalid;
  }
  player_state_update.playback_rate_percent = play_state_info->play_rate;
  const uint8_t skip_seeks =
      (length > sizeof(MusicEndpointPlayStateInfo)) ? msg[sizeof(MusicEndpointPlayStateInfo)] : 0;
  player_state_update.skip_seeks_within_track = (skip_seeks & MusicEndpointSkipSeeksWithinTrack);
  s_progress_reporting_supported = (play_state_info->track_pos_ms >= 0);
  player_state_update.elapsed_time_ms = PBL_MAX(play_state_info->track_pos_ms, 0);
  // TODO: Do something with this info
  // play_state_info->play_shuffle_mode;
  // play_state_info->play_repeat_mode;

  music_update_player_playback_state(&player_state_update);
}

static void prv_update_volume_info(struct pbl_pp_session *session, const uint8_t *msg,
                                   size_t length) {
  if (length < sizeof(uint8_t)) {
    return;
  }
  music_update_player_volume_percent((uint8_t)*msg);
}

static void prv_update_player_info(struct pbl_pp_session *session, const uint8_t *msg,
                                   size_t length) {
  // Read all the lengths from the message so we know how to break it up.
  const uint8_t *read_iter = msg;

  const char *player_package_ptr;
  size_t player_package_length;
  read_iter = prv_read_ptr_and_length_from_buffer(read_iter, msg + length, &player_package_ptr,
                                                  &player_package_length);
  if (!read_iter) {
    return;
  }

  const char *player_name_ptr;
  size_t player_name_length;
  read_iter = prv_read_ptr_and_length_from_buffer(read_iter, msg + length, &player_name_ptr,
                                                  &player_name_length);
  if (!read_iter) {
    return;
  }
  // Not doing anything with player package name
  music_update_player_name(player_name_ptr, player_name_length);
}

static void prv_update_output_routes(const uint8_t *msg, size_t length) {
  const uint8_t generation = length > 1 ? msg[1] : 0;
  if (length < 3 || msg[0] > MusicEndpointOutputRouteStatusError) {
    music_update_output_routes(MusicOutputRouteStatusError, generation, NULL, 0);
    return;
  }

  const MusicOutputRouteStatus status = (MusicOutputRouteStatus)msg[0];
  const uint8_t route_count = msg[2];
  if (status != MusicOutputRouteStatusAvailable) {
    music_update_output_routes(status, generation, NULL, 0);
    return;
  }
  if (route_count > MUSIC_OUTPUT_ROUTE_MAX_COUNT) {
    music_update_output_routes(MusicOutputRouteStatusError, generation, NULL, 0);
    return;
  }

  MusicOutputRoute routes[MUSIC_OUTPUT_ROUTE_MAX_COUNT] = {};
  const uint8_t *iter = msg + 3;
  const uint8_t *end = msg + length;
  for (uint8_t i = 0; i < route_count; i++) {
    if ((size_t)(end - iter) < 3) {
      music_update_output_routes(MusicOutputRouteStatusError, generation, NULL, 0);
      return;
    }
    routes[i].id = *iter++;
    routes[i].selected = (*iter++ & MusicEndpointOutputRouteSelected);
    const uint8_t name_length = *iter++;
    if ((size_t)(end - iter) < name_length) {
      music_update_output_routes(MusicOutputRouteStatusError, generation, NULL, 0);
      return;
    }
    size_t copy_length = PBL_MIN(name_length, MUSIC_BUFFER_LENGTH - 1);
    while (copy_length > 0 && copy_length < name_length && (iter[copy_length] & 0xc0) == 0x80) {
      copy_length--;
    }
    memcpy(routes[i].name, iter, copy_length);
    routes[i].name[copy_length] = '\0';
    iter += name_length;
  }
  music_update_output_routes(status, generation, routes, route_count);
}

void music_protocol_msg_callback(struct pbl_pp_session *session, const uint8_t *msg,
                                 size_t length) {
  if (!s_connected || length == 0) {
    return;
  }
  const uint8_t cmd = *(msg++);
  --length;

  switch (cmd) {
    case MusicEndpointCmdIDNowPlayingInfoResponse:
      prv_update_now_playing_info(session, msg, length);
      break;
    case MusicEndpointCmdIDPlayStateInfoResponse:
      prv_update_play_state_info(session, msg, length);
      break;
    case MusicEndpointCmdIDVolumeInfoResponse:
      prv_update_volume_info(session, msg, length);
      break;
    case MusicEndpointCmdIDPlayerInfoResponse:
      prv_update_player_info(session, msg, length);
      break;
    case MusicEndpointCmdIDOutputRoutesResponse:
      prv_update_output_routes(msg, length);
      break;
    default:
      PBL_LOG_DBG("Invalid command 0x%" PRIx8, cmd);
  }
}

PBL_PP_ENDPOINT_DEFINE_MAIN(PBL_PP_ENDPOINT_MUSIC, music_protocol_msg_callback);

////////////////////////////////////////////////////////////////////////////////////////////////////
// MusicServerImplementation

static MusicEndpointCmdID prv_pp_command_for_music_command(MusicCommand command) {
  switch (command) {
    case MusicCommandPlay:
      return MusicEndpointCmdIDPlay;
    case MusicCommandPause:
      return MusicEndpointCmdIDPause;
    case MusicCommandTogglePlayPause:
      return MusicEndpointCmdIDTogglePlayPause;
    case MusicCommandNextTrack:
      return MusicEndpointCmdIDNextTrack;
    case MusicCommandPreviousTrack:
      return MusicEndpointCmdIDPreviousTrack;
    case MusicCommandVolumeUp:
      return MusicEndpointCmdIDVolumeUp;
    case MusicCommandVolumeDown:
      return MusicEndpointCmdIDVolumeDown;

    case MusicCommandAdvanceRepeatMode:
    case MusicCommandAdvanceShuffleMode:
    case MusicCommandSkipForward:
    case MusicCommandSkipBackward:
    default:
      return MusicEndpointCmdIDInvalid;
  }
}

static bool prv_music_is_command_supported(MusicCommand command) {
  return (prv_pp_command_for_music_command(command) != MusicEndpointCmdIDInvalid);
}

static void prv_music_command_send(MusicCommand command) {
  const MusicEndpointCmdID pp_command = prv_pp_command_for_music_command(command);
  if (pp_command == MusicEndpointCmdIDInvalid) {
    return;
  }

  prv_send_music_command_to_handset(pp_command);
}

static MusicServerCapability prv_music_get_capability_bitset(void) {
  MusicServerCapability capabilities = MusicServerCapabilityNone;
  if (pbl_pp_session_has_capability(pbl_pp_session_get_system(), PBL_PP_CAP_EXTENDED_MUSIC)) {
    if (s_progress_reporting_supported) {
      capabilities |= (MusicServerCapabilityPlaybackStateReporting |
                       MusicServerCapabilityProgressReporting |
                       MusicServerCapabilityVolumeReporting);
    } else {
      capabilities |= (MusicServerCapabilityPlaybackStateReporting |
                       MusicServerCapabilityVolumeReporting);
    }
  }
  if (pbl_pp_session_has_capability(pbl_pp_session_get_system(),
                                    PBL_PP_CAP_MUSIC_OUTPUT_ROUTING)) {
    capabilities |= MusicServerCapabilityOutputRouting;
  }
  return capabilities;
}

static bool prv_music_needs_user_to_start_playback_on_phone(void) {
  return false; // On Android, we can initiate playback from Pebble.
}

static void prv_music_request_low_latency_for_period(uint32_t period_ms) {
  pbl_pp_session_set_responsiveness(pbl_pp_session_get_system(), &s_low_latency_req,
                                    PBL_BT_RESPONSE_TIME_MIN, period_ms / PBL_MSEC_PER_SEC);
}

static void prv_music_request_output_routes(void) {
  prv_send_music_command_to_handset(MusicEndpointCmdIDGetOutputRoutes);
}

static void prv_music_select_output_route(uint8_t generation, uint8_t route_id) {
  const uint8_t msg[] = {
    MusicEndpointCmdIDSelectOutputRoute,
    generation,
    route_id,
  };
  prv_send_music_data_to_handset(msg, sizeof(msg));
}

static const MusicServerImplementation s_pp_music_implementation = {
  .debug_name = "PP",
  .is_command_supported = &prv_music_is_command_supported,
  .command_send = &prv_music_command_send,
  .needs_user_to_start_playback_on_phone = prv_music_needs_user_to_start_playback_on_phone,
  .get_capability_bitset = prv_music_get_capability_bitset,
  .request_low_latency_for_period = prv_music_request_low_latency_for_period,
  .request_output_routes = prv_music_request_output_routes,
  .select_output_route = prv_music_select_output_route,
};

////////////////////////////////////////////////////////////////////////////////////////////////////

static void prv_set_connected(bool connected) {
  if (s_connected == connected) {
    return; // Expected to happen because this is called with `false` for any OS
  }
  if (music_set_connected_server(&s_pp_music_implementation, connected)) {
    s_connected = connected;
  } else {
    s_connected = false;
  }
  if (s_connected) {
    // Request initial state:
    prv_send_music_command_to_handset(MusicEndpointCmdIDGetAllInfo);
  }
}

void music_endpoint_handle_mobile_app_info_event(const PebbleRemoteAppInfoEvent *app_info_event) {
  // iOS publishes the Apple Media Service over GATT and the watch reads that
  // directly, so the protocol is not wanted there. Neither is it wanted where
  // the app did not say what it runs on, which could be an older iOS one.
  // Everything else — a desktop, or Android — has nothing but this endpoint.
  switch (app_info_event->os) {
    case PBL_PP_REMOTE_OS_ANDROID:
    case PBL_PP_REMOTE_OS_OSX:
    case PBL_PP_REMOTE_OS_LINUX:
    case PBL_PP_REMOTE_OS_WINDOWS:
      break;
    default:
      return;
  }

  ams_music_disconnect();
  prv_set_connected(true);
}

void music_endpoint_handle_mobile_app_event(const PebbleCommSessionEvent *app_event) {
  if (!app_event->is_open && app_event->is_system) {
    // Pebble mobile app went away, communicate the disconnection to the upper layers:
    prv_set_connected(false);
  }
}
