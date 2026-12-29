#include "LightingController.h"

namespace {

struct EffectInfo {
    const wchar_t* name;
    bool keyboard, chassis;
    int colors;
};

// In the order of LightEffectType.
constexpr EffectInfo kEffects[kLightEffectCount] = {
    { L"Solid color", true, true, 1 },
    { L"Breathing", true, true, 1 },
    { L"Pulse", true, true, 1 },
    { L"Morph", true, true, 2 },
    { L"Rainbow", true, true, 0 },
    { L"Spectrum", false, true, 0 },
    { L"Side Wave", true, false, 1 },
    { L"Dual Wave", true, false, 2 },
    { L"Bounce", true, false, 1 },
    { L"Laser", true, false, 1 },
};

const EffectInfo& Info(LightEffectType type) { return kEffects[static_cast<int>(type)]; }

} // namespace

const wchar_t* EffectName(LightEffectType type) { return Info(type).name; }
bool EffectSupported(LightEffectType type, LightDevice device) {
    return device == LightDevice::Keyboard ? Info(type).keyboard : Info(type).chassis;
}
int EffectColors(LightEffectType type) { return Info(type).colors; }
