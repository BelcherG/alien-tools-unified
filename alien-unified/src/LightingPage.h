#pragma once
#include <functional>
#include <memory>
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

private:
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
    COLORREF color_ = RGB(0, 120, 255), secondColor_ = RGB(255, 0, 128);
    COLORREF customColors_[16]{};
    HWND window_ = nullptr;
};
