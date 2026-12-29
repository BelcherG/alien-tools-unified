#pragma once
#include <functional>
#include <memory>

#include "PowerRecord.h"
#include "ThermalSession.h"

// The color that stands for a thermal mode on the power button.
struct ModeColor {
    COLORREF color;
    const wchar_t* name;
};
ModeColor ColorOfMode(int mode);

// The Cooling page. Cooling control is off until the user turns it on here, and no mode changes until they press Apply
// or Fn+F1, which turns Performance on and off.
class CoolingPage {
public:
    struct Actions {
        std::function<std::unique_ptr<ThermalController>()> create; // Empty if this build cannot change the mode.
        std::function<std::wstring()> blocked;                      // Why control cannot start now, or an empty string.
        std::function<std::wstring()> resumeBlocked;                // The same, for turning it on at startup.
        std::function<void()> controlChanged;                       // Cooling control went on or off.
        std::function<void()> restartAsAdministrator;
        std::wstring powerFile;                  // Where the measured power is kept; empty if it is not.
        std::function<void()> modeLightsChanged; // The user turned the mode lights on or off.
    };

    CoolingPage(HINSTANCE instance, Actions actions) : instance_(instance), actions_(std::move(actions)) {
        if (!actions_.powerFile.empty())
            power_.Load(actions_.powerFile);
    }
    CoolingPage(const CoolingPage&) = delete;
    CoolingPage& operator=(const CoolingPage&) = delete;

    bool Create(HWND parent);
    HWND Window() const { return window_; }
    void SetFont(HFONT font);
    void Refresh() { InvalidateRect(window_, nullptr, TRUE); } // System colors changed.
    void SetSnapshot(const HardwareSnapshot& snapshot);
    bool ControlActive() const { return session_.Active(); }
    void Resume(); // Turns control on if it was on when the application closed. Changes no mode.
    void TogglePerformance(); // Fn+F1.
    std::vector<int> AvailableModes() const; // Those that can be chosen now. Empty while control is off or busy.
    void ChooseMode(int mode); // As if the user chose it on the page.
    void SetOnBattery(bool onBattery); // While control is on: Cool on battery, then the earlier mode again.
    void SetKeyAvailable(bool available); // Whether Fn+F1 reaches this application.
    bool ShowModeOnLights() const;
    void SetShowModeOnLights(bool on); // Restores the saved choice. Ignored if this build has no cooling control.
    std::optional<int> DisplayedMode() const; // Empty if unknown.
    bool ModeSettled() const { return session_.Settled(onBattery_); } // False while the mode is about to change.
    void Stop(DWORD timeoutMs = 5000); // Returns to the earlier mode, unless the user chose to keep the new one.

private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    bool CreateControls();
    void Layout();
    void Update();
    void UpdatePower();
    void ToggleControl();
    void Apply();
    void StartControl();
    HWND Item(int id) const { return GetDlgItem(window_, id); }

    HINSTANCE instance_;
    Actions actions_;
    ThermalSession session_;
    HardwareSnapshot snapshot_;
    PowerRecord power_;
    std::vector<int> listed_;  // Modes in the list, in the same order.
    bool keyAvailable_ = false;
    bool onBattery_ = false;
    std::wstring lastOutcome_; // What happened when control was last stopped.
    HWND window_ = nullptr;
};
