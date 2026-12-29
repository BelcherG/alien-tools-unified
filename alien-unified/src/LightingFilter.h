#pragma once
#include <windows.h>

#include <span>

#include "LightMap.h"

// Decides whether a report may be sent to a lighting controller. Everything not known to be needed is refused:
// saving to the device, the power button, erasing flash, unknown effects, and lights that are not on the map.
// report is the full buffer, starting with the report ID.
bool IsAllowedLightingReport(LightDevice device, std::span<const BYTE> report);
