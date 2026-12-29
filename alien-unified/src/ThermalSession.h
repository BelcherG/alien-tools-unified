#pragma once
#include <windows.h>

#include <functional>

#include "ThermalController.h"

struct ThermalState {
    enum class Status { Off, Working, Ready, Failed };
    Status status = Status::Off;
    std::wstring message;
    std::vector<int> modes;
    std::optional<int> mode; // As last read by this session.
};

// Cooling control from the moment the user enables it until they stop it. Runs the controller on its own thread.
// Reads before every command, sends it once, and reports what the firmware says afterwards.
class ThermalSession {
public:
    ThermalSession() = default;
    ~ThermalSession() { Stop(false); }
    ThermalSession(const ThermalSession&) = delete;
    ThermalSession& operator=(const ThermalSession&) = delete;

    // Reads the current mode; changes nothing. Posts message to window after every change of state.
    bool Start(std::function<std::unique_ptr<ThermalController>()> create, HWND window, UINT message);

    // Unless keep is set, returns to the mode from before the session, if this session changed it and nothing
    // else has changed it since. Returns what happened, or an empty string if there was nothing to do.
    std::wstring Stop(bool keep, DWORD timeoutMs = 5000);
    bool Active() const { return thread_ != nullptr; }

    // Ignored unless the state is Ready. Returns whether the command was accepted.
    bool SetMode(int mode);
    // For the performance key: turns the strongest mode on, or returns to the mode from before.
    bool TogglePerformance();
    // On battery: changes to Cool. On mains power again: returns to the mode from before, unless another one was chosen
    // in the meantime. Call it again after every change of state, because it waits until the state is Ready.
    void FollowPower(bool onBattery);
    // No mode change is running, or still to come because of the power source.
    bool Settled(bool onBattery) const;
    ThermalState State() const;

private:
    struct Shared;
    static DWORD WINAPI Run(void* parameter);

    std::shared_ptr<Shared> shared_;
    HANDLE thread_ = nullptr;
    std::optional<int> beforePerformance_;
    bool onBattery_ = false; // As last handled.
    std::optional<int> beforeBattery_;
};
