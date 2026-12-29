#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "LightingSettings.h"
#include "LightMapView.h"

// The Lighting page. Lighting control is off until the user turns it on here. From then on, starting the application
// applies the last lighting again, until the user turns control off. Otherwise nothing is sent until they press Apply.
class LightingPage {
public:
    // create makes the controller; empty if this build cannot control lighting. blocked returns why control
    // cannot start now, or an empty string. controlChanged runs when lighting control goes on or off.
    struct Actions {
        std::function<std::unique_ptr<LightingController>()> create;
        std::function<std::wstring()> blocked;
        std::function<void()> controlChanged;
        std::wstring settingsFile; // For the last lighting. Empty: not remembered.
    };

    LightingPage(const GraphicsFactories& factories, HINSTANCE instance, Actions actions);
    LightingPage(const LightingPage&) = delete;
    LightingPage& operator=(const LightingPage&) = delete;

    bool Create(HWND parent);
    HWND Window() const { return window_; }
    void SetFont(HFONT font);
    void Refresh() { InvalidateRect(window_, nullptr, TRUE); } // System colors changed.
    bool ControlActive() const { return session_.Active(); }
    void Stop() { session_.Stop(); }
    void Enable(); // As if the user pressed the button. Does nothing if control is on.
    void Resume(); // Turns control on and applies the last lighting, if control was on when the application closed.
    bool ModeLights() const { return settings_.modeLights; }
    void SetModeLights(bool on);
    bool SavedCooling() const { return settings_.cooling; } // Kept in the same file.
    void SaveCooling(bool on);

    // Shows a color on the power button; empty leaves it as it is. Sends only what is new, and only while lighting
    // control is on. The keyboard is not used for this: coloring one key freezes a running keyboard effect.
    void ShowOnPowerButton(std::optional<LightColor> color);
    // While held, nothing is sent for the power button or a change of power source. Afterwards both go out as one update.
    void Hold(bool hold);

    // On battery the rear lights are off, while lighting control is on. On mains power they show the last lighting again.
    void SetOnBattery(bool onBattery);

private:
    void StartControl();
    void Remember();
    void Save();
    void UpdatePowerButton();
    void SendPending();
    void AddPowerButton(LightingCommand& command);

    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    bool CreateControls();
    void Layout();
    void Update();
    void ToggleControl();
    void PickColor(COLORREF& color);
    LightEffectType Effect() const;
    void Apply(bool brightness);
    void DrawSwatch(const DRAWITEMSTRUCT& item) const;
    HWND Item(int id) const { return GetDlgItem(window_, id); }

    HINSTANCE instance_;
    Actions actions_;
    LightMapView map_;
    LightingSession session_;
    LightingSettings settings_;
    std::wstring notStarted_; // Why control could not start by itself.
    std::optional<LightColor> powerButtonWanted_, powerButtonSent_;
    bool onBattery_ = false;
    bool held_ = false;
    std::vector<LightingCommand> pending_; // For the rear lights. Sent one at a time.
    std::set<BYTE> hidden_;                // Rear lights that this application turned off.
    COLORREF color_ = RGB(0, 120, 255), secondColor_ = RGB(255, 0, 128);
    COLORREF customColors_[16]{};
    HWND window_ = nullptr;
};
