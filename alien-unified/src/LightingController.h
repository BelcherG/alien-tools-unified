#pragma once
#include <memory>
#include <span>
#include <string>

#include "LightMap.h"

struct LightColor {
    BYTE r = 0, g = 0, b = 0;
    bool operator==(const LightColor&) const = default;
};

// The only interface that can change lighting. Monitoring never sees it.
// One is created when the user enables lighting control, and only on the LightingSession thread. Calls may block.
class LightingController {
public:
    virtual ~LightingController() = default;

    // Finds and opens the controllers. Changes no lights. Returns false if there is nothing to control.
    virtual bool Open() = 0;
    virtual bool Available(LightDevice device) const = 0;

    // Neither call saves anything in the device. After a failure the device gets no more commands.
    virtual bool SetColor(LightDevice device, std::span<const BYTE> lights, LightColor color) = 0;
    virtual bool SetBrightness(LightDevice device, int percent) = 0;

    virtual std::wstring Error() const = 0; // Of the last call that returned false.
};

enum class LightingSimulation { Normal, NoChassis, DeviceFails, NoDevices };

std::unique_ptr<LightingController> CreateSimulatedLighting(LightingSimulation scenario);
std::unique_ptr<LightingController> CreateLiveLighting(); // Only in builds with LiveLighting=1.
