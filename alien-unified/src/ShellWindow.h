#pragma once
#include <windows.h>

#include <array>
#include <memory>
#include <optional>

#include "Canvas.h"

enum class Page : int { Dashboard, Lighting, Cooling, Profiles, Settings, Count };
inline constexpr int kPageCount = static_cast<int>(Page::Count);

// Main window: status banner, navigation, and one panel per page.
// It holds no hardware or engine objects.
class ShellWindow {
public:
    static constexpr wchar_t kClassName[] = L"AlienToolsUnified.Shell";

    ShellWindow() = default;
    ~ShellWindow();
    ShellWindow(const ShellWindow&) = delete;
    ShellWindow& operator=(const ShellWindow&) = delete;

    bool Create(HINSTANCE instance, int showCommand);
    HWND Window() const { return window_; }

private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);

    bool CreateChildren();
    bool CreateSettingsControls();
    void ApplyFont();
    void ApplyColors();
    void Layout();
    void SelectPage(Page page);
    void Activate();
    void OpenLogFolder();
    int Scale(int value) const { return MulDiv(value, static_cast<int>(dpi_), USER_DEFAULT_SCREEN_DPI); }

    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    UINT dpi_ = USER_DEFAULT_SCREEN_DPI;
    HFONT font_ = nullptr;
    Page page_ = Page::Dashboard;

    GraphicsFactories graphics_;
    std::unique_ptr<Canvas> banner_;
    std::array<HWND, kPageCount> navigation_{};
    std::array<std::unique_ptr<Canvas>, kPageCount> panels_;

    // Settings form: standard Windows controls.
    HWND logGroup_ = nullptr;
    HWND logStatus_ = nullptr;
    HWND openLogs_ = nullptr;
};
