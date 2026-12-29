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

    // Shows the thermal mode on the power button and on F1. An empty color gives the light back its earlier color. If
    // that is unknown, F1 gets the color chosen on this page, and the power button stays as it is. Sends only what is
    // new, and only while lighting control is on. Over a keyboard effect, F1 is colored without ending the effect.
    void ShowMode(std::optional<LightColor> powerButton, std::optional<LightColor> f1);

private:
    struct Indicator {
        std::vector<LightKey> lights;
        bool mustReturn; // Use the chosen color if the earlier one is unknown.
        std::optional<LightColor> wanted, shown, before;
        unsigned shownAt = 0; // Number of keyboard changes when it was shown over an effect.
    };
    void StartControl();
    void Remember();
    void Save();
    void UpdateIndicators();
    bool UpdateIndicator(Indicator& indicator);
    bool UpdateOverEffect(Indicator& indicator, const LightingState& state);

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
    Indicator powerButton_{ { { LightDevice::Chassis, kPowerButtonLight } }, false };
    Indicator f1_{ {}, true };
    COLORREF color_ = RGB(0, 120, 255), secondColor_ = RGB(255, 0, 128);
    COLORREF customColors_[16]{};
    HWND window_ = nullptr;
};
