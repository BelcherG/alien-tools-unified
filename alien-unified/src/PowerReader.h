#pragma once
#include <memory>

#include "HardwareReader.h"

// Reads power use from Windows and the NVIDIA driver. It has no way to change a limit.
// Watching the graphics card can keep it from sleeping, so this is used only while the readings are shown.
class PowerReader {
public:
    virtual ~PowerReader() = default;
    virtual PowerReading Read() = 0;
};

std::unique_ptr<PowerReader> CreateLivePowerReader();
