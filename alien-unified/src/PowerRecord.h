#pragma once
#include <map>
#include <string_view>

#include "HardwareReader.h"

// What was measured in one thermal mode, in watts. 0 means nothing yet.
struct ModePower {
    int cpu = 0, gpu = 0;                     // Highest average over kWindow readings.
    int gpuLimitLow = 0, gpuLimitHigh = 0;    // The driver can move the limit within a mode.
    bool operator==(const ModePower&) const = default;
};

// Learns what each thermal mode allows. The firmware does not tell, so this is measured while the user works.
class PowerRecord {
public:
    static constexpr int kWindow = 5; // Readings, 2 seconds apart: short peaks above the lasting limit do not count.

    // Ignores repeats, readings on battery and those just after a change of mode. Returns whether the record changed.
    bool Add(const HardwareSnapshot& snapshot);
    const std::map<int, ModePower>& Modes() const { return modes_; }

    std::string Format() const;
    void Parse(std::string_view text); // Ignores damaged lines.
    void Load(const std::wstring& file);
    bool Save(const std::wstring& file) const;

private:
    std::map<int, ModePower> modes_;
    std::optional<int> mode_; // Of the readings in the window.
    unsigned lastPoll_ = 0;
    std::vector<PowerReading> window_;
};
