#pragma once
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "LightMap.h"

struct LightColor {
    BYTE r = 0, g = 0, b = 0;
    bool operator==(const LightColor&) const = default;
};

// Effects that the controllers run by themselves.
enum class LightEffectType { Solid, Breathing, Pulse, Morph, Rainbow, Spectrum, SideWave, Bounce };
inline constexpr int kLightEffectCount = 8;

struct LightEffect {
    LightEffectType type = LightEffectType::Solid;
    LightColor first, second;
    int speed = 5; // 1 (slow) to 10 (fast).
    bool operator==(const LightEffect&) const = default;
};
const wchar_t* EffectName(LightEffectType type);
bool EffectSupported(LightEffectType type, LightDevice device);
int EffectColors(LightEffectType type); // How many of the two colors it uses.

// The only interface that can change lighting. Monitoring never sees it.
// One is created when the user enables lighting control, and only on the LightingSession thread. Calls may block.
class LightingController {
public:
    virtual ~LightingController() = default;

    // Finds and opens the controllers. Changes no lights. Returns false if there is nothing to control.
    virtual bool Open() = 0;
    virtual bool Available(LightDevice device) const = 0;

    // No call saves anything in the device. After a failure the device gets no more commands.
    // powerButton: for the chassis, colors the power button in the same update.
    virtual bool SetColor(LightDevice device, std::span<const BYTE> lights, LightColor color, std::optional<LightColor> powerButton = {}) = 0;
    // A chassis effect applies to the given zones, a keyboard effect always to the whole keyboard.
    // SetColor ends an effect: for the given chassis zones, or for the whole keyboard.
    virtual bool SetEffect(LightDevice device, std::span<const BYTE> lights, const LightEffect& effect, std::optional<LightColor> powerButton = {}) = 0;
    virtual bool SetBrightness(LightDevice device, int percent) = 0;

    virtual std::wstring Error() const = 0; // Of the last call that returned false.
};

enum class LightingSimulation { Normal, NoChassis, DeviceFails, NoDevices };

std::unique_ptr<LightingController> CreateSimulatedLighting(LightingSimulation scenario);
std::unique_ptr<LightingController> CreateLiveLighting(); // Not in builds with LiveLighting=0.
