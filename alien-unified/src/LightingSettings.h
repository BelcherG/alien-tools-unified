#pragma once
#include "LightingSession.h"

// The last lighting the user applied. Kept in a text file so that it can be applied again at the next start;
// nothing is stored in the devices.
struct LightingSettings {
    bool control = false;    // The user turned lighting control on and has not turned it off.
    bool modeLights = false; // Show the thermal mode on the power button and F1.
    std::optional<int> brightness;
    std::map<LightKey, LightColor> colors;
    std::map<BYTE, LightEffect> zoneEffects;
    std::optional<LightEffect> keyboardEffect;
    bool operator==(const LightingSettings&) const = default;
};

std::string FormatLighting(const LightingSettings& settings);
// Ignores lines that are damaged or name lights that are not on the map.
LightingSettings ParseLighting(std::string_view text, const LightMap& map);
// Takes over what is known about the devices that are available. Leaves out the power button.
void UpdateLighting(LightingSettings& settings, const LightingState& state);
std::vector<LightingCommand> RestoreCommands(const LightingSettings& settings);

LightingSettings LoadLighting(const std::wstring& file, const LightMap& map); // Defaults if there is no file.
bool SaveLighting(const std::wstring& file, const LightingSettings& settings);
