#include "ShellWindow.h"

#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj_core.h>
#include <tlhelp32.h>

#include <algorithm>
#include <format>
#include <initializer_list>

#include "Log.h"
#include "Report.h"
#include "SingleInstance.h"
#include "Theme.h"
#include "resource.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")

// Set by the project file. 0 leaves out all hardware access.
#ifndef ALIENUNIFIED_LIVE_HARDWARE
#define ALIENUNIFIED_LIVE_HARDWARE 0
#endif
// 0 leaves out the code that can send to the lights.
#ifndef ALIENUNIFIED_LIVE_LIGHTING
#define ALIENUNIFIED_LIVE_LIGHTING 0
#endif
// 0 leaves out the code that can change the thermal mode.
#ifndef ALIENUNIFIED_LIVE_COOLING
#define ALIENUNIFIED_LIVE_COOLING 0
#endif

namespace {

// Layout, in pixels at 96 DPI.
constexpr int kDefaultWidth = 960, kDefaultHeight = 740;
constexpr int kMinWidth = 720, kMinHeight = 700;
constexpr int kBannerHeight = 76;
constexpr int kNavWidth = 168, kNavButtonHeight = 40;
constexpr int kGap = 8;
constexpr int kHeadingHeight = 76; // On pages with controls below the heading.
constexpr UINT kSnapshotMessage = WM_APP + 1;
constexpr int kPerformanceKeyId = 1;
constexpr UINT kSimulatePowerMessage = WM_APP + 2; // Only with simulated data. wParam: on battery.
constexpr UINT_PTR kPowerTimerId = 1;
constexpr UINT kPowerDelayMs = 1000; // A loose plug can send several changes at once.
constexpr UINT_PTR kLightsTimerId = 2;
constexpr UINT_PTR kTrayTimerId = 3;
constexpr UINT kTrayRetryMs = 3000; // At sign-in, the taskbar may not be ready yet.
constexpr UINT kTrayMessage = WM_APP + 3;
constexpr UINT kLightsWaitMs = 4000; // For the thermal mode, which normally takes about a second.

// Amber, so the status stands out from the rest of the window.
constexpr COLORREF kAmber = RGB(255, 193, 7);

struct PageInfo {
    const wchar_t* navigationText;
    const wchar_t* name;
    const wchar_t* description;
};

constexpr std::array<PageInfo, kPageCount> kPages{ {
    { L"&Dashboard", L"Dashboard", L"" },
    { L"&Lighting", L"Lighting", L"Select keys or chassis zones, choose a color, then apply it." },
    { L"&Cooling", L"Cooling", L"Choose how the laptop balances noise and performance." },
    { L"&Settings", L"Settings", L"Application settings and diagnostics." },
} };

UINT TaskbarCreatedMessage() { // Sent after Explorer restarts, when all icons are gone, and after a change of scale, when they are not.
    static const UINT message = RegisterWindowMessageW(L"TaskbarCreated");
    return message;
}

// By position only: ChildWindowFromPointEx finds nothing at a transparent spot of a layered window.
HWND ControlAt(HWND parent, POINT screen) {
    for (HWND child = GetWindow(parent, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        RECT area{};
        if (IsWindowVisible(child) && IsWindowEnabled(child) && !(GetWindowLongPtrW(child, GWL_EXSTYLE) & WS_EX_TRANSPARENT)
            && GetWindowRect(child, &area) && PtInRect(&area, screen))
            return ControlAt(child, screen);
    }
    return parent;
}

Canvas::Colors PanelColors() {
    return { Theme::Back(), Theme::Text(), Theme::Muted(), Theme::Dark() ? Theme::Field() : Theme::Back(), Theme::Dark() ? Theme::Border() : Theme::Text() };
}

bool HighContrast() {
    HIGHCONTRASTW info{ sizeof(info) };
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(info), &info, 0) && (info.dwFlags & HCF_HIGHCONTRASTON);
}

bool HasControls(Page page) { return page == Page::Settings || page == Page::Lighting || page == Page::Cooling; }

// Two programs controlling the same hardware would undo or mix up each other's commands.
std::wstring OtherProgram(std::initializer_list<const wchar_t*> names, const wchar_t* what) {
    const HANDLE processes = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (processes == INVALID_HANDLE_VALUE)
        return L"Windows did not list the running programs, so it is unknown whether another program is controlling the hardware. Try again.";
    std::wstring found;
    PROCESSENTRY32W entry{ sizeof(entry) };
    for (BOOL more = Process32FirstW(processes, &entry); more && found.empty(); more = Process32NextW(processes, &entry))
        for (const auto* name : names)
            if (!_wcsicmp(entry.szExeFile, name))
                found = std::format(L"{} is running and also controls the {}. Close it, then try again.", name, what);
    CloseHandle(processes);
    return found;
}

LightingSimulation LightingScenario(Simulation simulation) {
    switch (simulation) {
    case Simulation::PartialFailure: return LightingSimulation::NoChassis;
    case Simulation::AllFail: return LightingSimulation::DeviceFails;
    case Simulation::Unsupported: return LightingSimulation::NoDevices;
    default: return LightingSimulation::Normal; // Lighting needs no administrator rights.
    }
}

ThermalSimulation ThermalScenario(Simulation simulation) {
    switch (simulation) {
    case Simulation::PartialFailure: return ThermalSimulation::Normal;
    case Simulation::AllFail: return ThermalSimulation::CommandsIgnored;
    case Simulation::AccessDenied: return ThermalSimulation::AccessDenied;
    case Simulation::Unsupported: return ThermalSimulation::Unsupported;
    default: return ThermalSimulation::Normal;
    }
}

Canvas::Colors BannerColors(bool control) {
    if (Theme::Dark())
        return { Theme::Back(), control ? Theme::Accent() : kAmber, Theme::Text(), Theme::Back(), Theme::Back() };
    const COLORREF back = HighContrast() ? GetSysColor(COLOR_HIGHLIGHT) : kAmber, text = HighContrast() ? GetSysColor(COLOR_HIGHLIGHTTEXT) : RGB(0, 0, 0);
    return { back, text, text, back, text };
}

} // namespace

ShellWindow::~ShellWindow() {
    if (window_)
        DestroyWindow(window_);
    if (font_)
        DeleteObject(font_);
}

bool ShellWindow::Create(HINSTANCE instance, int showCommand) {
    instance_ = instance;

    const HRESULT graphics = graphics_.Create();
    if (FAILED(graphics)) {
        Log::Error(std::format(L"Direct2D/DirectWrite initialization failed (0x{:08X}).", static_cast<unsigned>(graphics)));
        return false;
    }

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) || !Canvas::RegisterWindowClass(instance)) {
        Log::Error(std::format(L"Window class registration failed ({}).", GetLastError()));
        return false;
    }

    CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, L"AlienTools Unified",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        nullptr, nullptr, instance, this);
    if (!window_) {
        Log::Error(std::format(L"Main window creation failed ({}).", GetLastError()));
        return false;
    }

    // Size for the monitor Windows chose.
    dpi_ = GetDpiForWindow(window_);
    SetWindowPos(window_, nullptr, 0, 0, Scale(kDefaultWidth), Scale(kDefaultHeight),
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    aurora_ = std::make_unique<Aurora>(window_);
    Layout();
    SelectPage(Page::Dashboard);
    // Windows blocks messages from ordinary programs to one that runs as administrator. These two only show the window or the icon.
    for (const UINT message : { SingleInstance::ActivateMessage(), TaskbarCreatedMessage() })
        ChangeWindowMessageFilterEx(window_, message, MSGFLT_ALLOW, nullptr);
    AddTrayIcon();
    if (!hidden_) {
        Reveal(showCommand);
    }
    Log::Info(std::format(L"Main window ready at {} DPI.", dpi_));
    StartMonitoring();
    return true;
}

LRESULT CALLBACK ShellWindow::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* self = static_cast<ShellWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<ShellWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->Handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT ShellWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == SingleInstance::ActivateMessage()) {
        Log::Info(L"Activated by a second launch.");
        Activate();
        return 0;
    }
    if (message == TaskbarCreatedMessage()) {
        if (tray_.cbSize)
            Shell_NotifyIconW(NIM_DELETE, &tray_);
        tray_.cbSize = 0;
        AddTrayIcon();
        return 0;
    }

    if (LRESULT result = 0; Theme::Handle(window_, message, wParam, lParam, result))
        return result;

    switch (message) {
    case WM_SYSCOMMAND: // The close button and Alt+F4. WM_CLOSE by itself, from Exit or another program, ends the application.
        if ((wParam & 0xFFF0) == SC_CLOSE && tray_.cbSize) {
            Hide();
            return 0;
        }
        break;
    case kTrayMessage:
        if (!IsWindowEnabled(window_)) { // A dialog is open.
            if (LOWORD(lParam) == NIN_SELECT || LOWORD(lParam) == WM_CONTEXTMENU)
                SetForegroundWindow(GetLastActivePopup(window_));
            return 0;
        }
        switch (LOWORD(lParam)) {
        case NIN_SELECT:
        case NIN_KEYSELECT: Activate(); break;
        case WM_CONTEXTMENU: ShowTrayMenu({ GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam) }); break;
        }
        return 0;
    case WM_HOTKEY:
        if (wParam == kPerformanceKeyId)
            cooling_->TogglePerformance();
        return 0;
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMPOWERSTATUSCHANGE || wParam == PBT_APMRESUMEAUTOMATIC)
            SetTimer(window_, kPowerTimerId, kPowerDelayMs, nullptr);
        return TRUE;
    case WM_TIMER:
        if (wParam == kPowerTimerId) {
            KillTimer(window_, kPowerTimerId);
            UpdatePowerSource();
        } else if (wParam == kLightsTimerId) {
            Log::Info(L"The thermal mode is not known yet. The lights no longer wait for it.");
            ReleaseLights();
        } else if (wParam == kTrayTimerId) {
            AddTrayIcon();
        } else if (aurora_) {
            aurora_->OnTimer(wParam);
        }
        return 0;
    case kSimulatePowerMessage:
        if (simulation_) {
            simulatedBattery_ = wParam != 0;
            UpdatePowerSource();
        }
        return 0;
    case kSnapshotMessage:
        ShowSnapshot();
        return 0;
    case WM_CREATE:
        dpi_ = GetDpiForWindow(window_);
        return CreateChildren() ? 0 : -1;
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED)
            Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize = { Scale(kMinWidth), Scale(kMinHeight) };
        return 0;
    }
    case WM_DPICHANGED: {
        dpi_ = HIWORD(wParam);
        Log::Info(std::format(L"DPI changed to {}.", dpi_));
        ApplyFont();
        const auto* area = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window_, nullptr, area->left, area->top, area->right - area->left, area->bottom - area->top,
            SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        return 0;
    }
    case WM_SYSCOLORCHANGE:
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        ApplyColors();
        break;
    case WM_ACTIVATEAPP:
        inFocus_ = wParam != 0;
        UpdateAurora();
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: { // Clicks on a transparent spot of a control, such as between the letters of a check box, arrive here.
        POINT at{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        ClientToScreen(window_, &at);
        const HWND target = ControlAt(window_, at);
        ScreenToClient(target, &at);
        if (target != window_ && Theme::Dark())
            SendMessageW(target, WM_LBUTTONDOWN, wParam, MAKELPARAM(at.x, at.y));
        return 0;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        if (HIWORD(wParam) != BN_CLICKED)
            break;
        if (id >= IDC_NAV_FIRST && id < IDC_NAV_FIRST + kPageCount) {
            const auto page = static_cast<Page>(id - IDC_NAV_FIRST);
            if (page != page_)
                SelectPage(page);
            return 0;
        }
        if (id == IDC_SETTINGS_OPENLOGS) {
            OpenLogFolder();
            return 0;
        }
        if (id == IDC_SETTINGS_STARTUP || id == IDC_SETTINGS_UPDATE) {
            ChangeStartup(id == IDC_SETTINGS_UPDATE || !startupState_.on);
            return 0;
        }
        if (id == IDC_SETTINGS_DARK || id == IDC_SETTINGS_AURORA) {
            ChangeAppearance(id);
            return 0;
        }
        if (id == IDM_TRAY_OPEN) {
            Activate();
            return 0;
        }
        if (id == IDM_TRAY_EXIT) {
            Log::Info(L"Exit chosen in the notification area.");
            DestroyWindow(window_);
            return 0;
        }
        if (const auto modes = cooling_->AvailableModes(); id >= IDM_TRAY_MODE && id < IDM_TRAY_MODE + static_cast<int>(modes.size())) {
            Log::Info(L"Mode chosen in the notification area.");
            cooling_->ChooseMode(modes[id - IDM_TRAY_MODE]);
            return 0;
        }
        if (id == IDC_SETTINGS_EXPORT) {
            ExportReport();
            return 0;
        }
        break;
    }
    case WM_ENDSESSION:
        if (wParam) {
            Log::Info(L"Windows session is ending.");
            cooling_->Stop(3000); // Windows allows about 5 seconds.
        }
        return 0;
    case WM_DESTROY:
        if (tray_.cbSize)
            Shell_NotifyIconW(NIM_DELETE, &tray_);
        tray_.cbSize = 0;
        cooling_->Stop();
        lighting_->Stop();
        monitor_.Stop();
        PostQuitMessage(0);
        return 0;
    case WM_NCDESTROY: {
        const HWND window = window_;
        aurora_.reset();
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        window_ = nullptr;
        return DefWindowProcW(window, message, wParam, lParam);
    }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

bool ShellWindow::CreateChildren() {
    banner_ = std::make_unique<Canvas>(graphics_,
        CanvasContent{}, Canvas::Colors{});
    Theme::Initialize(graphics_.d2d.Get());
    if (const auto& logs = Log::Directory(); !logs.empty()) {
        appearanceFile_ = logs.substr(0, logs.find_last_of(L'\\')) + (simulation_ ? L"\\appearance-simulated.ini" : L"\\appearance.ini");
        appearance_.Load(appearanceFile_);
    }
    Theme::SetDark(appearance_.dark);
    if (!banner_->Create(window_))
        return false;
    ShowWindow(banner_->Window(), SW_SHOWNA);

    for (int i = 0; i < kPageCount; ++i) {
        // Push-button style radio buttons: one selection, arrow keys, and screen reader support built in.
        const DWORD style = WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE | (i == 0 ? WS_GROUP | WS_TABSTOP : 0);
        navigation_[i] = CreateWindowExW(0, WC_BUTTONW, kPages[i].navigationText, style, 0, 0, 0, 0, window_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_NAV_FIRST + i)), instance_, nullptr);

        std::vector<TextLine> lines{ { kPages[i].name, 24.0f, true }, { kPages[i].description, 14.0f, false } };
        panels_[i] = std::make_unique<Canvas>(graphics_, CanvasContent{ std::move(lines) }, PanelColors());
        if (!navigation_[i] || !panels_[i]->Create(window_))
            return false;
    }

    if (!CreateLightingPage() || !CreateCoolingPage() || !CreateSettingsControls())
        return false;
    ShowControlStatus();
    ApplyFont();
    cooling_->SetShowModeOnLights(lighting_->ModeLights());
    UpdatePowerSource(); // Before control starts, so that the rear lights do not flash on battery.
    if (restoreLighting_ && lighting_->SavedCooling())
        cooling_->Resume();
    if (restoreLighting_ && cooling_->ShowModeOnLights()) {
        resumeLighting_ = lightsWaiting_ = true; // Until the mode has been read, so that the first update includes its color.
        SetTimer(window_, kLightsTimerId, kLightsWaitMs, nullptr);
    } else if (restoreLighting_) {
        lighting_->Resume();
    }
    return true;
}

bool ShellWindow::CreateLightingPage() {
    LightingPage::Actions actions;
    actions.blocked = [] { return std::wstring(); };
    actions.controlChanged = [this] { ShowControlStatus(); };
    if (simulation_) {
        actions.create = [scenario = LightingScenario(*simulation_)] { return CreateSimulatedLighting(scenario); };
    } else {
#if ALIENUNIFIED_LIVE_LIGHTING
        actions.create = [] { return CreateLiveLighting(); };
        actions.blocked = [] { return OtherProgram({ L"alienrgb-gui.exe", L"AWCC.exe" }, L"lighting"); };
#endif
    }
    if (const auto& logs = Log::Directory(); !logs.empty()) // Simulated lighting must not replace the real settings.
        actions.settingsFile = logs.substr(0, logs.find_last_of(L'\\')) + (simulation_ ? L"\\lighting-simulated.txt" : L"\\lighting.txt");
    lighting_ = std::make_unique<LightingPage>(graphics_, instance_, std::move(actions));
    return lighting_->Create(window_);
}

bool ShellWindow::CreateCoolingPage() {
    CoolingPage::Actions actions;
    actions.blocked = actions.resumeBlocked = [] { return std::wstring(); };
    actions.controlChanged = [this] {
        lighting_->SaveCooling(cooling_->ControlActive()); // Not called when the application closes.
        ShowControlStatus();
        UpdatePerformanceKey();
    };
    actions.restartAsAdministrator = [this] { RestartAsAdministrator(); };
    actions.modeLightsChanged = [this] {
        if (const bool on = cooling_->ShowModeOnLights(); lighting_->ModeLights() != on) {
            lighting_->SetModeLights(on);
            if (on)
                lighting_->Enable();
        }
        ShowModeOnLights();
    };
    if (simulation_) {
        actions.create = [scenario = ThermalScenario(*simulation_)] { return CreateSimulatedThermal(scenario); };
    } else {
#if ALIENUNIFIED_LIVE_COOLING
        actions.create = [] { return CreateLiveThermal(); };
        actions.blocked = [] { return OtherProgram({ L"alienrgb-gui.exe", L"alienfan-gui.exe", L"AWCC.exe" }, L"cooling"); };
        actions.resumeBlocked = [blocked = actions.blocked] {
            return IsUserAnAdmin() ? blocked() : std::wstring(L"Cooling control needs administrator rights. It turns on by itself after restarting as administrator.");
        };
#endif
    }
    if (const auto& logs = Log::Directory(); !logs.empty() && !simulation_)
        actions.powerFile = logs.substr(0, logs.find_last_of(L'\\')) + L"\\power.txt";
    cooling_ = std::make_unique<CoolingPage>(instance_, std::move(actions));
    return cooling_->Create(window_);
}

void ShellWindow::UpdatePowerSource() {
    bool onBattery = simulatedBattery_;
    if (!simulation_) {
        SYSTEM_POWER_STATUS status{};
        if (!GetSystemPowerStatus(&status) || status.ACLineStatus > 1)
            return; // Unknown: leave everything as it is.
        onBattery = status.ACLineStatus == 0;
    }
    if (onBattery == onBattery_)
        return;
    onBattery_ = onBattery;
    Log::Info(onBattery ? L"Power: on battery." : L"Power: plugged in.");
    cooling_->SetOnBattery(onBattery);
    if (cooling_->ShowModeOnLights() && !cooling_->ModeSettled()) {
        lightsWaiting_ = true;
        lighting_->Hold(true);
        SetTimer(window_, kLightsTimerId, kLightsWaitMs, nullptr);
    }
    lighting_->SetOnBattery(onBattery);
}

// Fn+F1 on this keyboard sends F17 and does nothing by itself. It is taken only while cooling control is on.
void ShellWindow::UpdatePerformanceKey() {
    const bool wanted = cooling_->ControlActive();
    if (wanted && !performanceKey_) {
        performanceKey_ = RegisterHotKey(window_, kPerformanceKeyId, MOD_NOREPEAT, VK_F17) != FALSE;
        if (!performanceKey_)
            Log::Warning(std::format(L"The performance key is not available ({}).", GetLastError()));
    } else if (!wanted && performanceKey_) {
        UnregisterHotKey(window_, kPerformanceKeyId);
        performanceKey_ = false;
    }
    cooling_->SetKeyAvailable(performanceKey_);
}

// Only after the user asked for it on the Cooling page.
void ShellWindow::ShowModeOnLights() {
    const auto mode = cooling_->DisplayedMode();
    modeSeen_ |= mode.has_value();
    std::optional<LightColor> powerButton;
    if (cooling_->ShowModeOnLights() && modeSeen_) { // White if the mode can no longer be read.
        const COLORREF c = ColorOfMode(mode.value_or(-1)).color;
        powerButton = LightColor{ GetRValue(c), GetGValue(c), GetBValue(c) };
    }
    lighting_->ShowOnPowerButton(powerButton);
    UpdateTrayIcon();
    if (lightsWaiting_ && cooling_->ModeSettled() && (modeSeen_ || monitor_.Latest().status != MonitorStatus::Connecting))
        ReleaseLights();
}

void ShellWindow::ReleaseLights() {
    KillTimer(window_, kLightsTimerId);
    lightsWaiting_ = false;
    if (std::exchange(resumeLighting_, false))
        lighting_->Resume();
    lighting_->Hold(false);
}

void ShellWindow::RestartAsAdministrator() {
    if (simulation_) {
        MessageBoxW(window_, L"With simulated data, the application is not restarted.", L"AlienTools Unified", MB_OK | MB_ICONINFORMATION);
        return;
    }
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    const std::wstring arguments = std::format(L"--wait-for={}", GetCurrentProcessId()); // Only one copy may run.
    SHELLEXECUTEINFOW info{ sizeof(info) };
    info.hwnd = window_;
    info.lpVerb = L"runas"; // Windows asks the user.
    info.lpFile = path.c_str();
    info.lpParameters = arguments.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&info)) {
        Log::Info(L"Restarting as administrator.");
        PostMessageW(window_, WM_CLOSE, 0, 0);
    } else {
        Log::Warning(std::format(L"Not restarted as administrator ({}).", GetLastError()));
    }
}

// The banner and title always say what the application controls.
void ShellWindow::ShowControlStatus() {
    const bool lighting = lighting_->ControlActive(), cooling = cooling_->ControlActive();
    banner_->SetContent({ {
        { lighting && cooling ? L"LIGHTING AND COOLING CONTROL ON" : lighting ? L"LIGHTING CONTROL ON" : cooling ? L"COOLING CONTROL ON" : L"MONITOR ONLY", 22.0f, true },
        { simulation_ ? L"SIMULATED DATA. These values do not come from this computer."
            : cooling ? L"The thermal mode changes when you press Apply or Fn+F1, and to Cool on battery. The laptop runs its own fans."
            : lighting ? L"Lighting changes when you press Apply. The rear lights are off on battery. Fans are not controlled."
                       : L"This application is not controlling your fans, power settings or lighting." },
    } });
    banner_->SetColors(BannerColors(lighting || cooling));
    SetWindowTextW(window_, std::format(L"AlienTools Unified - {}{}", lighting && cooling ? L"Lighting and Cooling Control On"
        : lighting ? L"Lighting Control On" : cooling ? L"Cooling Control On" : L"Monitor Only",
        simulation_ ? L" (simulated data)" : L"").c_str());
}

void ShellWindow::AddTrayIcon() {
    KillTimer(window_, kTrayTimerId);
    if (tray_.cbSize)
        return;
    NOTIFYICONDATAW icon{ sizeof(icon) };
    icon.hWnd = window_;
    icon.uID = 1;
    icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    icon.uCallbackMessage = kTrayMessage;
    if (!tray_.hIcon && FAILED(LoadIconMetric(instance_, MAKEINTRESOURCEW(IDI_APP), LIM_SMALL, &tray_.hIcon)))
        tray_.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_APP));
    icon.hIcon = tray_.hIcon;
    wcscpy_s(icon.szTip, L"AlienTools Unified");
    if (!Shell_NotifyIconW(NIM_ADD, &icon)) {
        if (!hidden_)
            Log::Warning(L"The icon in the notification area could not be added yet.");
        SetTimer(window_, kTrayTimerId, kTrayRetryMs, nullptr);
        return;
    }
    icon.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &icon);
    tray_ = icon;
    UpdateTrayIcon();
}

void ShellWindow::UpdateTrayIcon() {
    const auto mode = cooling_->DisplayedMode();
    const std::wstring tip = L"AlienTools Unified" + (mode ? L" - " + ThermalModeName(*mode) : std::wstring()) + (onBattery_ ? L" (on battery)" : L"");
    if (!tray_.cbSize || tip == tray_.szTip)
        return;
    wcsncpy_s(tray_.szTip, tip.c_str(), _TRUNCATE);
    tray_.uFlags = NIF_TIP | NIF_SHOWTIP;
    Shell_NotifyIconW(NIM_MODIFY, &tray_);
}

void ShellWindow::ShowTrayMenu(POINT at) {
    const HMENU menu = CreatePopupMenu();
    if (!menu)
        return;
    AppendMenuW(menu, MF_STRING, IDM_TRAY_OPEN, L"&Open");
    SetMenuDefaultItem(menu, IDM_TRAY_OPEN, FALSE);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (const auto modes = cooling_->AvailableModes(); !modes.empty()) {
        const auto current = cooling_->DisplayedMode();
        for (size_t i = 0; i < modes.size(); ++i) {
            const UINT id = IDM_TRAY_MODE + static_cast<UINT>(i);
            AppendMenuW(menu, MF_STRING, id, ThermalModeName(modes[i]).c_str());
            if (modes[i] == current)
                CheckMenuRadioItem(menu, id, id, id, MF_BYCOMMAND);
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT, L"E&xit");
    SetForegroundWindow(window_); // Otherwise the menu stays open when the user clicks elsewhere.
    TrackPopupMenuEx(menu, TPM_RIGHTBUTTON | (GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN), at.x, at.y, window_, nullptr);
    PostMessageW(window_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void ShellWindow::Hide() {
    ShowWindow(window_, SW_HIDE);
    hidden_ = true;
    UpdateAurora();
    UpdateNeeds();
    Log::Info(L"Window closed; still running in the notification area.");
    if (std::exchange(hintShown_, true))
        return;
    NOTIFYICONDATAW hint = tray_;
    hint.uFlags = NIF_INFO;
    hint.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    wcscpy_s(hint.szInfoTitle, L"AlienTools Unified is still running");
    wcscpy_s(hint.szInfo, L"To close it, right-click its icon here and choose Exit.");
    Shell_NotifyIconW(NIM_MODIFY, &hint);
}

// A hidden window shows no readings, so the hardware is read less often. Watching the graphics card could keep it awake.
void ShellWindow::UpdateNeeds() { monitor_.SetNeeds(!hidden_ && page_ == Page::Cooling, hidden_); }

void ShellWindow::ShowStartup() {
    if (!simulation_)
        startupState_ = Startup::Read();
    const auto& state = startupState_;
    const auto folder = Startup::CopyFolder();
    Button_SetCheck(startup_, state.on ? BST_CHECKED : BST_UNCHECKED);
    const bool outdated = state.on && !state.copyIsSame;
    if (!outdated && GetFocus() == startupUpdate_) // A disabled button would leave the keyboard user nowhere.
        ::SetFocus(startup_);
    EnableWindow(startupUpdate_, outdated);
    SetWindowTextW(startupNote_, (state.on && !state.copyExists ? L"The copy that Windows should start is missing. Press Update installed copy."
        : outdated ? L"Windows starts the copy in " + folder + L". It is a different version from this one."
        : state.on ? L"When you sign in, Windows starts the copy in " + folder + L", with only its icon showing."
        : state.installed ? std::wstring(L"Off. Windows asks for permission when you turn it on.")
        : state.copyExists ? L"Off. The copy in " + folder + L" is still there, because it was in use. You can delete it."
        : L"Off. Turning it on puts a copy in " + folder + L", where other programs cannot change it. Windows asks for permission.").c_str());
}

void ShellWindow::ChangeStartup(bool on) {
    if (simulation_) {
        startupState_ = { on, on, on, false };
    } else if (const auto error = Startup::Change(window_, on); !error.empty()) {
        MessageBoxW(window_, error.c_str(), L"AlienTools Unified", MB_OK | MB_ICONWARNING);
    }
    ShowStartup();
}

bool ShellWindow::CreateSettingsControls() {
    startupGroup_ = CreateWindowExW(WS_EX_TRANSPARENT, WC_BUTTONW, L"Startup", WS_CHILD | BS_GROUPBOX | WS_GROUP,
        0, 0, 0, 0, window_, nullptr, instance_, nullptr);
    startup_ = CreateWindowExW(0, WC_BUTTONW, L"Start with &Windows, as administrator", WS_CHILD | WS_TABSTOP | BS_CHECKBOX,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS_STARTUP)), instance_, nullptr);
    startupUpdate_ = CreateWindowExW(0, WC_BUTTONW, L"&Update installed copy", WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS_UPDATE)), instance_, nullptr);
    startupNote_ = CreateWindowExW(0, WC_STATICW, L"", WS_CHILD | SS_LEFT | SS_NOPREFIX,
        0, 0, 0, 0, window_, nullptr, instance_, nullptr);
    appearanceGroup_ = CreateWindowExW(WS_EX_TRANSPARENT, WC_BUTTONW, L"Appearance", WS_CHILD | BS_GROUPBOX | WS_GROUP,
        0, 0, 0, 0, window_, nullptr, instance_, nullptr);
    dark_ = CreateWindowExW(0, WC_BUTTONW, L"Dar&k mode", WS_CHILD | WS_TABSTOP | BS_CHECKBOX,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS_DARK)), instance_, nullptr);
    auroraBox_ = CreateWindowExW(0, WC_BUTTONW, L"&Aurora background while the app is in focus", WS_CHILD | WS_TABSTOP | BS_CHECKBOX,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS_AURORA)), instance_, nullptr);

    const auto status = Log::IsOpen()
        ? L"Logging to: " + Log::Directory() + L"\\alien-unified.log"
        : std::wstring(L"The log file could not be opened. Diagnostic logging is off.");
    // Transparent: a group box does not paint its interior, so the parent has to erase it.
    logGroup_ = CreateWindowExW(WS_EX_TRANSPARENT, WC_BUTTONW, L"Diagnostic log", WS_CHILD | BS_GROUPBOX | WS_GROUP,
        0, 0, 0, 0, window_, nullptr, instance_, nullptr);
    // SS_EDITCONTROL also breaks inside long words, so a long path wraps instead of being cut off.
    logStatus_ = CreateWindowExW(0, WC_STATICW, status.c_str(), WS_CHILD | SS_LEFT | SS_NOPREFIX | SS_EDITCONTROL,
        0, 0, 0, 0, window_, nullptr, instance_, nullptr);
    openLogs_ = CreateWindowExW(0, WC_BUTTONW, L"&Open log folder", WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS_OPENLOGS)), instance_, nullptr);
    if (openLogs_)
        EnableWindow(openLogs_, Log::IsOpen());

    diagnosticsGroup_ = CreateWindowExW(WS_EX_TRANSPARENT, WC_BUTTONW, L"Hardware diagnostics", WS_CHILD | BS_GROUPBOX | WS_GROUP,
        0, 0, 0, 0, window_, nullptr, instance_, nullptr);
    report_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_EDITW, L"", WS_CHILD | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS_REPORT)), instance_, nullptr);
    exportReport_ = CreateWindowExW(0, WC_BUTTONW, L"&Export report...", WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS_EXPORT)), instance_, nullptr);
    const auto controls = SettingsControls();
    return std::all_of(controls.begin(), controls.end(), [](HWND control) { return control != nullptr; });
}

void ShellWindow::ApplyFont() {
    NONCLIENTMETRICSW metrics{ sizeof(metrics) };
    if (!SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi_))
        return;
    if (Theme::Dark()) // ClearType's colored edges do not suit a transparent background.
        metrics.lfMessageFont.lfQuality = ANTIALIASED_QUALITY;
    const HFONT font = CreateFontIndirectW(&metrics.lfMessageFont);
    if (!font)
        return;
    for (const HWND control : navigation_)
        SetWindowFont(control, font, TRUE);
    for (const HWND control : SettingsControls())
        SetWindowFont(control, font, TRUE);
    lighting_->SetFont(font);
    cooling_->SetFont(font);
    if (font_)
        DeleteObject(font_);
    font_ = font;
}

// The card and the aurora are only there while the window is, and the aurora moves only while the application is in focus.
void ShellWindow::UpdateAurora() {
    if (aurora_)
        aurora_->Show(Theme::Dark() && !hidden_, appearance_.aurora && inFocus_);
}

void ShellWindow::ApplyTheme() {
    if (!shown_)
        return; // Reveal does it.
    Button_SetCheck(dark_, appearance_.dark ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(auroraBox_, appearance_.aurora ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(auroraBox_, Theme::Dark());
    ApplyFont();
    Theme::ApplyToWindow(window_);
    UpdateAurora();
}

void ShellWindow::ChangeAppearance(int id) {
    (id == IDC_SETTINGS_DARK ? appearance_.dark : appearance_.aurora) ^= true;
    if (!appearanceFile_.empty() && !appearance_.Save(appearanceFile_))
        Log::Warning(std::format(L"The appearance could not be saved ({}).", GetLastError()));
    ApplyColors();
    ApplyTheme();
}

void ShellWindow::ApplyColors() {
    if (Theme::SetDark(appearance_.dark)) // Also when high contrast is turned on or off.
        ApplyTheme();
    banner_->SetColors(BannerColors(lighting_->ControlActive() || cooling_->ControlActive()));
    for (const auto& panel : panels_)
        panel->SetColors(PanelColors());
    lighting_->Refresh();
    cooling_->Refresh();
    InvalidateRect(window_, nullptr, TRUE);
}

void ShellWindow::Layout() {
    if (!openLogs_) // WM_SIZE can arrive before the controls exist.
        return;
    RECT client{};
    GetClientRect(window_, &client);
    const int gap = Scale(kGap), banner = Scale(kBannerHeight), nav = Scale(kNavWidth);
    const auto place = [](HWND window, int x, int y, int width, int height) {
        SetWindowPos(window, nullptr, x, y, (std::max)(width, 0), (std::max)(height, 0), SWP_NOZORDER | SWP_NOACTIVATE);
    };

    place(banner_->Window(), 0, 0, client.right, banner);
    if (aurora_)
        aurora_->Place({ client.right, client.bottom }, { nav, banner, client.right - gap, client.bottom - gap });
    const int button = Scale(kNavButtonHeight);
    for (int i = 0; i < kPageCount; ++i)
        place(navigation_[i], gap, banner + gap + i * (button + gap / 2), nav - 2 * gap, button);

    // Pages with controls have a short heading; other pages fill the area.
    const int panelHeight = client.bottom - banner;
    for (int i = 0; i < kPageCount; ++i)
        place(panels_[i]->Window(), nav, banner, client.right - nav,
            HasControls(static_cast<Page>(i)) ? Scale(kHeadingHeight) : panelHeight - gap);
    place(cooling_->Window(), nav, banner + Scale(kHeadingHeight), client.right - nav, panelHeight - Scale(kHeadingHeight) - 2 * gap);
    place(lighting_->Window(), nav, banner + Scale(kHeadingHeight), client.right - nav, panelHeight - Scale(kHeadingHeight) - 2 * gap);

    const int left = nav + Scale(20), startup = banner + Scale(kHeadingHeight), width = client.right - left - Scale(20);
    const int update = Scale(170);
    place(startupGroup_, left, startup, width, Scale(100));
    place(startup_, left + 2 * gap, startup + Scale(24), width - 5 * gap - update, Scale(24));
    place(startupUpdate_, left + width - 2 * gap - update, startup + Scale(20), update, Scale(30));
    place(startupNote_, left + 2 * gap, startup + Scale(56), width - 4 * gap, Scale(38));
    const int look = startup + Scale(100) + gap;
    place(appearanceGroup_, left, look, width, Scale(58));
    place(dark_, left + 2 * gap, look + Scale(24), Scale(130), Scale(24));
    place(auroraBox_, left + 2 * gap + Scale(140), look + Scale(24), width - 4 * gap - Scale(140), Scale(24));
    const int top = look + Scale(58) + gap;
    place(logGroup_, left, top, width, Scale(108));
    place(logStatus_, left + 2 * gap, top + Scale(26), width - 4 * gap, Scale(38));
    place(openLogs_, left + 2 * gap, top + Scale(68), Scale(140), Scale(30));
    const int diagnostics = top + Scale(108) + gap, diagnosticsHeight = client.bottom - diagnostics - 2 * gap;
    place(diagnosticsGroup_, left, diagnostics, width, diagnosticsHeight);
    place(report_, left + 2 * gap, diagnostics + Scale(24), width - 4 * gap, diagnosticsHeight - Scale(24 + 46));
    place(exportReport_, left + 2 * gap, diagnostics + diagnosticsHeight - Scale(40), Scale(140), Scale(30));
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

void ShellWindow::SelectPage(Page page) {
    page_ = page;
    UpdateNeeds();
    const int selected = static_cast<int>(page);
    CheckRadioButton(window_, IDC_NAV_FIRST, IDC_NAV_FIRST + kPageCount - 1, IDC_NAV_FIRST + selected);
    for (int i = 0; i < kPageCount; ++i)
        ShowWindow(panels_[i]->Window(), i == selected ? SW_SHOWNA : SW_HIDE);
    for (const HWND control : SettingsControls())
        ShowWindow(control, page == Page::Settings ? SW_SHOWNA : SW_HIDE);
    ShowWindow(lighting_->Window(), page == Page::Lighting ? SW_SHOWNA : SW_HIDE);
    ShowWindow(cooling_->Window(), page == Page::Cooling ? SW_SHOWNA : SW_HIDE);
    if (page == Page::Settings) {
        ShowStartup();
        ShowReport(monitor_.Latest());
    }
    Log::Info(std::format(L"Page: {}.", kPages[selected].name));
}

void ShellWindow::StartMonitoring() {
    const auto simulation = simulation_;
    const auto createReader = [simulation]() -> std::unique_ptr<HardwareReader> {
        if (simulation)
            return CreateSimulatedReader(*simulation);
#if ALIENUNIFIED_LIVE_HARDWARE
        return CreateLiveReader();
#else
        return CreateDisabledReader();
#endif
    };
    monitor_.Start(createReader, window_, kSnapshotMessage);
    ShowSnapshot();
}

void ShellWindow::ShowSnapshot() {
    const HardwareSnapshot snapshot = monitor_.Latest();
    panels_[static_cast<int>(Page::Dashboard)]->SetContent(DashboardContent(snapshot));
    cooling_->SetSnapshot(snapshot);
    ShowModeOnLights();
    if (page_ == Page::Settings) // Turning redraw back on would also make a hidden control visible.
        ShowReport(snapshot);
}

// Replaces the text but keeps the reader's scroll position and selection.
void ShellWindow::ShowReport(const HardwareSnapshot& snapshot) {
    DWORD start = 0, end = 0;
    SendMessageW(report_, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
    const auto line = Edit_GetFirstVisibleLine(report_);
    SetWindowRedraw(report_, FALSE);
    SetWindowTextW(report_, BuildReport(snapshot, lighting_->ControlActive(), cooling_->ControlActive()).c_str());
    Edit_SetSel(report_, start, end);
    Edit_Scroll(report_, line - Edit_GetFirstVisibleLine(report_), 0);
    SetWindowRedraw(report_, TRUE);
    InvalidateRect(report_, nullptr, TRUE);
}

void ShellWindow::ExportReport() {
    const std::wstring report = BuildReport(monitor_.Latest(), lighting_->ControlActive(), cooling_->ControlActive()); // As it was when the button was pressed.
    SYSTEMTIME now{};
    GetLocalTime(&now);
    const auto name = std::format(L"alien-unified-diagnostics-{:04}{:02}{:02}-{:02}{:02}{:02}.txt",
        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    std::wstring path(1024, L'\0');
    name.copy(path.data(), name.size());

    OPENFILENAMEW dialog{ sizeof(dialog) };
    dialog.hwndOwner = window_;
    dialog.lpstrFilter = L"Text files (*.txt)\0*.txt\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = path.data();
    dialog.nMaxFile = static_cast<DWORD>(path.size());
    dialog.lpstrTitle = L"Export diagnostic report";
    dialog.lpstrDefExt = L"txt";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (!GetSaveFileNameW(&dialog)) {
        if (const DWORD error = CommDlgExtendedError())
            Log::Error(std::format(L"The save dialog failed (0x{:X}).", error));
        return;
    }
    if (const DWORD error = SaveReport(path.c_str(), report)) {
        Log::Error(std::format(L"The diagnostic report could not be saved ({}).", error));
        MessageBoxW(window_, std::format(L"The report could not be saved (error {}). Try another folder.", error).c_str(),
            L"AlienTools Unified", MB_OK | MB_ICONERROR);
        return;
    }
    Log::Info(L"Diagnostic report exported.");
}

// Controls made transparent while the window has never been shown stay invisible. So that happens after showing it the
// first time, with the window kept off the screen until everything is drawn.
void ShellWindow::Reveal(int showCommand) {
    const auto cloak = [this](BOOL on) { DwmSetWindowAttribute(window_, DWMWA_CLOAK, &on, sizeof(on)); };
    cloak(TRUE);
    ShowWindow(window_, showCommand);
    if (!std::exchange(shown_, true))
        ApplyTheme();
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    DwmFlush();
    cloak(FALSE);
}

void ShellWindow::Activate() {
    if (std::exchange(hidden_, false)) {
        UpdateAurora();
        Reveal(SW_SHOW);
        UpdateNeeds();
    }
    if (IsIconic(window_))
        ShowWindow(window_, SW_RESTORE);
    SetForegroundWindow(window_);
}

void ShellWindow::OpenLogFolder() {
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(window_, L"open", Log::Directory().c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32)
        Log::Warning(std::format(L"Could not open the log folder ({}).", result));
}
