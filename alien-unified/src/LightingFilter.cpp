#include "LightingFilter.h"

#include <algorithm>
#include <bitset>
#include <initializer_list>

namespace {

constexpr size_t kChassisReport = 34, kKeyboardReport = 64;
constexpr int kChassisLights = 3; // 0, 1 and 2. The power button is separate.

bool StartsWith(std::span<const BYTE> report, std::initializer_list<BYTE> bytes) {
    return std::equal(bytes.begin(), bytes.end(), report.begin());
}
bool ZeroFrom(std::span<const BYTE> report, size_t position) {
    return std::all_of(report.begin() + position, report.end(), [](BYTE b) { return b == 0; });
}

// Keyboard lights in devices.csv for the m16 R1. A test compares this with the map.
bool IsKey(int id) {
    constexpr struct { int first, last; } kKeys[] = { { 0, 32 }, { 34, 35 }, { 40, 40 }, { 42, 53 }, { 55, 55 }, { 60, 72 },
        { 74, 74 }, { 80, 81 }, { 83, 92 }, { 94, 94 }, { 100, 104 }, { 106, 107 }, { 109, 109 }, { 111, 112 }, { 114, 114 }, { 133, 135 } };
    return std::any_of(std::begin(kKeys), std::end(kKeys), [&](const auto& range) { return id >= range.first && id <= range.last; });
}

// A count, then that many different chassis lights, then zeros.
bool ChassisLights(std::span<const BYTE> report, size_t countAt) {
    const size_t count = report[countAt];
    if (count < 1 || count > kChassisLights)
        return false;
    std::bitset<kChassisLights> seen;
    for (size_t i = 0; i < count; ++i) {
        const BYTE id = report[countAt + 1 + i];
        if (id >= kChassisLights || seen[id])
            return false;
        seen.set(id);
    }
    return ZeroFrom(report, countAt + 1 + count);
}

// Up to three steps of 8 bytes: 1 pulse (tempo 250) or 2 morph (tempo 15), duration in ms, tempo, color.
bool EffectSteps(std::span<const BYTE> r) {
    size_t at = 3;
    for (; at < 27 && r[at]; at += 8) {
        const int duration = r[at + 1] << 8 | r[at + 2];
        if (r[at] > 2 || duration < 500 || duration > 5000 || r[at + 3] != 0 || r[at + 4] != (r[at] == 1 ? 0xfa : 0x0f))
            return false;
    }
    return at > 3 && ZeroFrom(r, at);
}

bool Chassis(std::span<const BYTE> r) {
    if (r.size() != kChassisReport || !StartsWith(r, { 0x00, 0x03 }))
        return false;
    switch (r[2]) {
    case 0x21: // Animation control: 1 start, 3 play, 4 clear. Only on 0xFFFF, the slot that is not saved.
        return r[3] == 0 && (r[4] == 1 || r[4] == 3 || r[4] == 4) && r[5] == 0xff && r[6] == 0xff && ZeroFrom(r, 7);
    case 0x23: // Zone for the effect steps that follow, repeated.
        return StartsWith(r.subspan(3), { 1, 0, 1 }) && r[6] < kChassisLights && ZeroFrom(r, 7);
    case 0x24:
        return EffectSteps(r);
    case 0x26: // Dimming, 0 to 100 percent.
        return r[3] <= 100 && r[4] == 0 && ChassisLights(r, 5);
    case 0x27: // One color for some lights.
        return r[6] == 0 && (ChassisLights(r, 7) || (r[7] == 1 && r[8] == kPowerButtonLight && ZeroFrom(r, 9)));
    }
    return false;
}

bool KeyColors(std::span<const BYTE> r) {
    size_t at = 4;
    for (; at + 4 <= r.size() && r[at]; at += 4) // Light ID + 1, red, green, blue.
        if (!IsKey(r[at] - 1))
            return false;
    return at > 4 && r[3] == 0 && ZeroFrom(r, at);
}

// Effect number, speed, fixed bytes, color mode, two colors. Number 1 with 0xFE turns the effect off.
bool KeyboardEffect(std::span<const BYTE> r) {
    if (!StartsWith(r.subspan(4), { 0, 0, 1, 1, 1 }))
        return false;
    if (r[2] == 1)
        return r[3] == 0xfe && ZeroFrom(r, 9);
    if (r[3] < 1 || r[3] > 10)
        return false;
    if (r[9] == 1 && (r[2] == 3 || r[2] == 14)) // Rainbow and Spectrum, exactly as Alienware Command Center sends them.
        return ZeroFrom(r.first(16), 10) && r[16] == (r[2] == 3 ? 5 : 1) && ZeroFrom(r, 17);
    if (r[2] == 9) // Morph has two colors.
        return r[9] == 1 && ZeroFrom(r, 16);
    return (r[2] == 2 || r[2] == 3 || r[2] == 8 || r[2] == 10) && r[9] == 0 && ZeroFrom(r, 16);
}

bool Keyboard(std::span<const BYTE> r) {
    if (r.size() != kKeyboardReport || r[0] != 0xcc)
        return false;
    switch (r[1]) {
    case 0x93: // Status query.
    case 0x94: // Start of a change.
        return ZeroFrom(r, 2);
    case 0x8c:
        return r[2] == 0x02 ? KeyColors(r) : r[2] == 0x13 && ZeroFrom(r, 3); // Colors, or end of colors.
    case 0x8b: // Show the change.
        return r[2] == 0x01 && r[3] == 0xff && ZeroFrom(r, 4);
    case 0x80:
        return KeyboardEffect(r);
    case 0x83: // Brightness.
        return r[2] == 0x38 && r[3] == 0x9c && ZeroFrom(r, 5);
    }
    return false;
}

} // namespace

bool IsAllowedLightingReport(LightDevice device, std::span<const BYTE> report) {
    return device == LightDevice::Keyboard ? Keyboard(report) : Chassis(report);
}
