#pragma once
#include <functional>
#include <vector>

#include "Canvas.h"
#include "LightingSession.h"

// Child window that draws the keyboard and chassis zones and lets the user select them.
// Mouse: click. Keyboard: arrow keys move, Space selects.
class LightMapView {
public:
    LightMapView(const GraphicsFactories& factories, LightMap map);
    LightMapView(const LightMapView&) = delete;
    LightMapView& operator=(const LightMapView&) = delete;

    static bool RegisterWindowClass(HINSTANCE instance);
    bool Create(HWND parent, int id, std::function<void()> selectionChanged);
    HWND Window() const { return window_; }

    void SetState(const LightingState& state); // Colors and effects known to be applied.
    bool Selected(LightDevice device) const;
    void SelectAll(LightDevice device);                    // Adds to the selection.
    void ClearSelection();
    std::vector<LightKey> SelectedLights() const;
    std::wstring SelectionText() const;
    bool Empty() const { return map_.Empty(); }

private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    HRESULT Draw(HDC dc);
    D2D1_RECT_F ZoneRect(const LightZone& zone, D2D1_SIZE_F size) const;
    void Toggle(size_t zone);
    void MoveFocus(WPARAM key);
    void Changed();
    std::optional<LightColor> ColorOf(const LightZone& zone) const;

    const GraphicsFactories& factories_;
    LightMap map_;
    std::vector<bool> selected_;
    bool unplacedSelected_ = false; // Keys without a position, through "All keyboard".
    size_t focus_ = 0;
    std::map<LightKey, LightColor> colors_;
    std::map<BYTE, LightEffect> zoneEffects_;
    std::function<void()> selectionChanged_;
    HWND window_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> target_;
};
