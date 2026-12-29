#pragma once
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <vector>

inline constexpr int kManualMode = 0x00, kGMode = 0xab;

// Modes in which the firmware keeps running the fans. Manual and G-Mode are not in this group.
constexpr bool IsAutomaticMode(int mode) { return (mode >= 0x96 && mode <= 0x99) || (mode >= 0xa0 && mode <= 0xa5); }
constexpr bool IsBalancedMode(int mode) { return mode == 0xa0 || mode == 0x97; }

// Changes the thermal mode. Separate from HardwareReader, and created only when the user enables cooling control.
// Each call sends at most one command. ThermalSession decides what to send and checks the result.
// Used from one worker thread; calls may block.
class ThermalController {
public:
    virtual ~ThermalController() = default;

    virtual bool Open() = 0; // Lists the modes; changes nothing.
    virtual std::vector<int> Modes() const = 0; // Automatic modes this computer supports.

    // Empty if the value could not be read. That never means "off".
    virtual std::optional<int> Mode() = 0;
    // The power part of G-Mode. Only read: the user switches G-Mode with the key on the keyboard. The firmware
    // has a toggle but no "off" command, so a wrong status could turn it on by mistake.
    virtual std::optional<bool> GameShift() = 0;

    virtual bool SetMode(int mode) = 0;
    virtual std::wstring Error() const = 0;
};

enum class ThermalSimulation { Normal, GModeOn, CommandsIgnored, AccessDenied, Unsupported };
std::unique_ptr<ThermalController> CreateSimulatedThermal(ThermalSimulation scenario);
extern std::atomic<int> g_simulatedThermalMode; // Shared with the simulated reader.

std::unique_ptr<ThermalController> CreateLiveThermal(); // Only in builds with LiveCooling=1.
