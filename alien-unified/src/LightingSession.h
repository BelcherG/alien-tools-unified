#pragma once
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "LightingController.h"

using LightKey = std::pair<LightDevice, BYTE>;

struct LightingState {
    enum class Status { Off, Working, Ready, Failed };
    Status status = Status::Off;
    std::wstring message;
    bool available[kLightDeviceCount]{};
    std::map<BYTE, LightEffect> zoneEffects; // Chassis zones with an effect from this session.
    std::optional<LightEffect> keyboardEffect;
    std::optional<int> brightness;
    unsigned keyboardChanges = 0; // Color and effect commands, without those over an effect.
    bool applied = false; // The last command, or all first commands, succeeded.
    std::map<LightKey, LightColor> colors; // Applied in this session. Lights not listed are unknown: they cannot be read.
};

struct LightingCommand {
    std::vector<LightKey> lights; // For color and effect.
    std::optional<LightColor> color;
    std::optional<int> brightness; // Percent, for all available devices.
    std::optional<LightEffect> effect;
    bool overEffect = false; // Color keys without ending the keyboard effect. The state does not show them.
};

// Lighting control from the moment the user enables it until they stop it. Runs the controller on its own thread.
class LightingSession {
public:
    LightingSession() = default;
    ~LightingSession() { Stop(); }
    LightingSession(const LightingSession&) = delete;
    LightingSession& operator=(const LightingSession&) = delete;

    // Opens the controllers, then runs the first commands, if any. Otherwise it changes no lights.
    // Posts message to window after every change of state.
    bool Start(std::function<std::unique_ptr<LightingController>()> create, HWND window, UINT message, std::vector<LightingCommand> first = {});
    void Stop(); // Lights keep their colors. Waits a few seconds at most; commands not started are dropped.
    bool Active() const { return thread_ != nullptr; }

    // Ignored unless the state is Ready. Returns whether the command was accepted.
    bool Send(LightingCommand command);
    LightingState State() const;

private:
    struct Shared;
    static DWORD WINAPI Run(void* parameter);

    std::shared_ptr<Shared> shared_;
    HANDLE thread_ = nullptr;
};
