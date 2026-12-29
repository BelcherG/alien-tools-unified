#pragma once
#include <set>

#include "LightingSession.h"

inline constexpr BYTE kRearLights[] = { 0, 1, 2 }; // On the chassis: all zones except the power button.

// The last lighting the user applied, and which control was on. Kept in a text file so that it can be applied again
// at the next start; nothing is stored in the devices.
struct LightingSettings {
    bool control = false;    // The user turned lighting control on and has not turned it off.
    bool cooling = false;    // The same for cooling control. The thermal mode itself is not saved.
    bool modeLights = false; // Show the thermal mode on the power button.
    std::optional<int> brightness;
    std::map<LightKey, LightColor> colors;
    std::map<BYTE, LightEffect> zoneEffects;
    std::optional<LightEffect> keyboardEffect;
    bool operator==(const LightingSettings&) const = default;
};

std::string FormatLighting(const LightingSettings& settings);
// Ignores lines that are damaged or name lights that are not on the map.
LightingSettings ParseLighting(std::string_view text, const LightMap& map);
// Takes over what is known about the devices that are available. Leaves out the power button. Rear lights in hidden were
// turned off by the application, so what they showed before is kept; one that shows something else again is taken out.
void UpdateLighting(LightingSettings& settings, const LightingState& state, std::set<BYTE>* hidden = nullptr);
std::vector<LightingCommand> RestoreCommands(const LightingSettings& settings);
std::vector<LightingCommand> RearCommands(const LightingSettings& settings); // Only those for the rear lights.
LightingCommand RearOffCommand();

LightingSettings LoadLighting(const std::wstring& file, const LightMap& map); // Defaults if there is no file.
bool SaveLighting(const std::wstring& file, const LightingSettings& settings);
