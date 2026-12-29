#pragma once
#include <windows.h>
#include <shellapi.h>

#include <array>
#include <memory>
#include <optional>

#include "Appearance.h"
#include "Aurora.h"
#include "Canvas.h"
#include "CoolingPage.h"
#include "LightingPage.h"
#include "Monitor.h"
#include "Startup.h"

enum class Page : int { Dashboard, Lighting, Cooling, Settings, Count };
inline constexpr int kPageCount = static_cast<int>(Page::Count);

// Main window: status banner, navigation, and one panel per page.
// Monitoring reaches it only as snapshots, which cannot change anything. Lighting control belongs to LightingPage, cooling control to CoolingPage.
class ShellWindow {
public:
    static constexpr wchar_t kClassName[] = L"AlienToolsUnified.Shell";

    // simulation: show made-up readings instead of using the hardware.
    // restoreLighting: apply the last lighting at startup, if the user left lighting control on.
    // hidden: start with only the icon in the notification area.
    ShellWindow(std::optional<Simulation> simulation, bool restoreLighting, bool hidden)
        : simulation_(simulation), restoreLighting_(restoreLighting), hidden_(hidden), hintShown_(hidden) {}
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
    bool CreateLightingPage();
    bool CreateCoolingPage();
    void RestartAsAdministrator();
    void ShowModeOnLights();
    void ReleaseLights();
    void UpdatePowerSource();
    void UpdatePerformanceKey();
    void ShowControlStatus();
    void AddTrayIcon();
    void UpdateTrayIcon();
    void ShowTrayMenu(POINT at);
    void Hide();
    void Reveal(int showCommand);
    void UpdateNeeds();
    void ShowStartup();
    void ChangeStartup(bool on);
    void StartMonitoring();
    void ShowSnapshot();
    void ShowReport(const HardwareSnapshot& snapshot);
    void ExportReport();
    void ApplyFont();
    void ApplyColors();
    void ApplyTheme();
    void ChangeAppearance(int id);
    void UpdateAurora();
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
    std::unique_ptr<LightingPage> lighting_;
    std::unique_ptr<CoolingPage> cooling_;
    bool performanceKey_ = false; // Fn+F1 is registered.
    bool onBattery_ = false;
    bool simulatedBattery_ = false;
    bool lightsWaiting_ = false; // For the thermal mode, so that the rear lights and the power button change together.
    bool resumeLighting_ = false; // Still to be done, when the wait is over.
    bool modeSeen_ = false; // The thermal mode has been read at least once.

    // Settings form: standard Windows controls.
    HWND startupGroup_ = nullptr;
    HWND startup_ = nullptr;
    HWND startupNote_ = nullptr;
    HWND startupUpdate_ = nullptr;
    HWND appearanceGroup_ = nullptr;
    HWND dark_ = nullptr;
    HWND auroraBox_ = nullptr;
    HWND logGroup_ = nullptr;
    HWND logStatus_ = nullptr;
    HWND openLogs_ = nullptr;
    HWND diagnosticsGroup_ = nullptr;
    HWND report_ = nullptr;
    HWND exportReport_ = nullptr;
    std::array<HWND, 13> SettingsControls() const {
        return { startupGroup_, startup_, startupNote_, startupUpdate_, appearanceGroup_, dark_, auroraBox_, logGroup_, logStatus_, openLogs_, diagnosticsGroup_, report_, exportReport_ };
    }

    std::optional<Simulation> simulation_;
    bool restoreLighting_;
    bool hidden_;    // Only the icon in the notification area is visible.
    bool hintShown_; // That closing the window does not end the application.
    NOTIFYICONDATAW tray_{}; // cbSize is 0 while there is no icon.
    Startup::State startupState_;
    Appearance appearance_;
    std::wstring appearanceFile_;
    std::unique_ptr<Aurora> aurora_;
    bool shown_ = false; // At least once.
    bool inFocus_ = false; // One of the application's windows is active.
    Monitor monitor_;
};
