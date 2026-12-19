// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "LogitechLightspeedReceiverWatcher.h"
#include <windows.h>

std::unique_ptr<LightspeedNotificationSource> OpenLightspeedNotifications(const std::string& path);

// Takes ownership of an overlapped handle serving seven-byte short reports.
std::unique_ptr<LightspeedNotificationSource> MakeLightspeedReader(HANDLE input);
