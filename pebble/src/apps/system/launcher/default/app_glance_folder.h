/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/apps/system/launcher/default/app_glance.h>
#include <pebble/services/process_management/launcher_folder_storage.h>
#include <pebble/ui/kino/reel.h>

//! Glance for a launcher folder row. Folders have no UUID and no app glance slices, so unlike
//! app glances this one is not cached per app by \ref LauncherAppGlanceService. The launcher
//! menu layer keeps a single instance and retargets it at the folder it is about to draw.
//! @param fallback_icon Used if the folder icon resource cannot be loaded; owned by the caller.
LauncherAppGlance *launcher_app_glance_folder_create(const KinoReel *fallback_icon);

//! Points the glance at the folder that is about to be drawn.
//! @param member_count Number of installed apps currently shown inside the folder.
void launcher_app_glance_folder_set_folder(LauncherAppGlance *glance,
                                           const LauncherFolderRecord *folder,
                                           uint16_t member_count);
