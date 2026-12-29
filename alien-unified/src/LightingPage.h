#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "LightMapView.h"

// The Lighting page. Lighting control is off until the user turns it on here, and nothing is sent until they press Apply.
class LightingPage {
public:
    // create makes the controller; empty if this build cannot control lighting. blocked returns why control
    // cannot start now, or an empty string. controlChanged runs when lighting control goes on or off.
    struct Actions {
        std::function<std::unique_ptr<LightingController>()> create;
        std::function<std::wstring()> blocked;
        std::function<void()> controlChanged;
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

    // Shows the thermal mode on the power button and on F1. An empty color gives the light back its earlier color, if
    // that is known. Sends only what is new, and only while lighting control is on. F1 is changed only if its earlier
    // color is known, so that it can return, and not while a keyboard effect from this session is running.
    void ShowMode(std::optional<LightColor> powerButton, std::optional<LightColor> f1);

private:
    struct Indicator {
        std::vector<LightKey> lights;
        bool mustReturn; // Leave the light alone unless its earlier color is known.
        std::optional<LightColor> wanted, shown, before;
    };
    void UpdateIndicators();
    bool UpdateIndicator(Indicator& indicator);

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
    Indicator powerButton_{ { { LightDevice::Chassis, kPowerButtonLight } }, false };
    Indicator f1_{ {}, true };
    COLORREF color_ = RGB(0, 120, 255), secondColor_ = RGB(255, 0, 128);
    COLORREF customColors_[16]{};
    HWND window_ = nullptr;
};
