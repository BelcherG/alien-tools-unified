#pragma once
#include <windows.h>

#include <string>
#include <string_view>
#include <vector>

// The two lighting controllers of the Alienware m16 R1 AMD. No other device can be changed.
enum class LightDevice { Keyboard, Chassis };
inline constexpr int kLightDeviceCount = 2;
inline constexpr BYTE kPowerButtonLight = 4; // On the chassis. Only used to show the thermal mode; not on the map.

struct LightDeviceId {
    WORD vendor, product;
};
constexpr LightDeviceId DeviceId(LightDevice device) {
    return device == LightDevice::Keyboard ? LightDeviceId{ 0x0d62, 0xd2b0 } : LightDeviceId{ 0x187c, 0x0551 };
}
const wchar_t* DeviceName(LightDevice device);

// A key or chassis zone that the user can select. A wide key can have more than one light.
struct LightZone {
    LightDevice device = LightDevice::Keyboard;
    std::wstring name;
    std::vector<BYTE> lights;
    int column = 0, row = 0, width = 1; // Position on the map, in keys.
};

struct LightMap {
    int columns = 0, rows = 0;
    std::vector<LightZone> zones;
    std::vector<BYTE> unplacedKeys; // Keyboard lights without a known position. Included only in "All keyboard".

    bool Empty() const { return zones.empty(); }
};

// Reads the "Alienware m16R1" section of the upstream devices.csv. The power button is left out.
// Returns an empty map if the data is not as expected.
LightMap ParseLightMap(std::string_view csv);
LightMap LoadLightMap(HINSTANCE instance); // From the copy inside the executable.
