#pragma once
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <vector>

inline constexpr int kManualMode = 0x00;
inline constexpr int kCoolMode = 0xa2;

constexpr bool IsBalancedMode(int mode) { return mode == 0xa0 || mode == 0x97; }
constexpr bool IsPerformanceMode(int mode) { return mode == 0xa4 || mode == 0x99; } // The strongest one.
// The modes the user wants: Cool, Balanced and Performance. The firmware keeps running the fans in all of them. Quiet and
// Balanced Performance also work on the m16 R1 AMD but are left out. Manual and G-Mode (AB) must never be added.
constexpr bool IsOfferedMode(int mode) { return mode == kCoolMode || IsBalancedMode(mode) || IsPerformanceMode(mode); }

// Changes the thermal mode. Separate from HardwareReader, and created only when the user enables cooling control.
// Each call sends at most one command. ThermalSession decides what to send and checks the result.
// Used from one worker thread; calls may block.
class ThermalController {
public:
    virtual ~ThermalController() = default;

    virtual bool Open() = 0; // Lists the modes; changes nothing.
    virtual std::vector<int> Modes() const = 0; // The offered modes this computer supports.

    // Empty if the value could not be read. That never means "off".
    virtual std::optional<int> Mode() = 0;

    virtual bool SetMode(int mode) = 0;
    virtual std::wstring Error() const = 0;
};

enum class ThermalSimulation { Normal, CommandsIgnored, AccessDenied, Unsupported };
std::unique_ptr<ThermalController> CreateSimulatedThermal(ThermalSimulation scenario);
extern std::atomic<int> g_simulatedThermalMode; // Shared with the simulated reader.

std::unique_ptr<ThermalController> CreateLiveThermal(); // Only in builds with LiveCooling=1.
