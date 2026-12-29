#include "ShellWindow.h"

#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <format>

#include "Log.h"
#include "SingleInstance.h"
#include "resource.h"

#pragma comment(lib, "comctl32.lib")

namespace {

// Layout, in pixels at 96 DPI.
constexpr int kDefaultWidth = 960, kDefaultHeight = 600;
constexpr int kMinWidth = 640, kMinHeight = 420;
constexpr int kBannerHeight = 76;
constexpr int kNavWidth = 168, kNavButtonHeight = 40;
constexpr int kGap = 8;
constexpr int kSettingsTop = 100;

// Amber, so the status stands out from the rest of the window.
constexpr Canvas::Colors kBannerColors{ RGB(255, 193, 7), RGB(0, 0, 0) };

struct PageInfo {
    const wchar_t* navigationText;
    const wchar_t* name;
    const wchar_t* description;
};

constexpr std::array<PageInfo, kPageCount> kPages{ {
    { L"&Dashboard", L"Dashboard", L"Temperatures, fan speeds, thermal profile and lighting profile will appear here." },
    { L"&Lighting", L"Lighting", L"Keyboard and chassis lighting will appear here." },
    { L"&Cooling", L"Cooling", L"Fan monitoring, fan curves and thermal profiles will appear here." },
    { L"&Profiles", L"Profiles", L"Saved profiles and application-based switching will appear here." },
    { L"&Settings", L"Settings", L"Application settings and diagnostics." },
} };

Canvas::Colors PanelColors() { return { GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOWTEXT) }; }

bool HighContrast() {
    HIGHCONTRASTW info{ sizeof(info) };
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(info), &info, 0) && (info.dwFlags & HCF_HIGHCONTRASTON);
}

Canvas::Colors BannerColors() {
    return HighContrast() ? Canvas::Colors{ GetSysColor(COLOR_HIGHLIGHT), GetSysColor(COLOR_HIGHLIGHTTEXT) } : kBannerColors;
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
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) || !Canvas::RegisterWindowClass(instance)) {
        Log::Error(std::format(L"Window class registration failed ({}).", GetLastError()));
        return false;
    }

    CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, L"AlienTools Unified - Monitor Only",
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
    Layout();
    SelectPage(Page::Dashboard);
    ShowWindow(window_, showCommand);
    UpdateWindow(window_);
    Log::Info(std::format(L"Main window ready at {} DPI.", dpi_));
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

    switch (message) {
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
    case WM_CTLCOLORSTATIC: // Statics, group boxes and radio buttons use the window background.
        SetTextColor(reinterpret_cast<HDC>(wParam), GetSysColor(COLOR_WINDOWTEXT));
        SetBkColor(reinterpret_cast<HDC>(wParam), GetSysColor(COLOR_WINDOW));
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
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
        break;
    }
    case WM_ENDSESSION:
        if (wParam)
            Log::Info(L"Windows session is ending.");
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_NCDESTROY: {
        const HWND window = window_;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        window_ = nullptr;
        return DefWindowProcW(window, message, wParam, lParam);
    }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

bool ShellWindow::CreateChildren() {
    banner_ = std::make_unique<Canvas>(graphics_,
        std::vector<TextLine>{
            { L"MONITOR ONLY", 22.0f, true },
            { L"This application is not controlling your fans, power settings or lighting.", 14.0f, false },
        },
        BannerColors());
    if (!banner_->Create(window_))
        return false;
    ShowWindow(banner_->Window(), SW_SHOWNA);

    for (int i = 0; i < kPageCount; ++i) {
        // Push-button style radio buttons: one selection, arrow keys, and screen reader support built in.
        const DWORD style = WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE | (i == 0 ? WS_GROUP | WS_TABSTOP : 0);
        navigation_[i] = CreateWindowExW(0, WC_BUTTONW, kPages[i].navigationText, style, 0, 0, 0, 0, window_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_NAV_FIRST + i)), instance_, nullptr);

        std::vector<TextLine> lines{ { kPages[i].name, 24.0f, true }, { kPages[i].description, 14.0f, false } };
        if (static_cast<Page>(i) != Page::Settings)
            lines.push_back({ L"Not available yet. No hardware is being read.", 14.0f, false });
        panels_[i] = std::make_unique<Canvas>(graphics_, std::move(lines), PanelColors());
        if (!navigation_[i] || !panels_[i]->Create(window_))
            return false;
    }

    if (!CreateSettingsControls())
        return false;
    ApplyFont();
    return true;
}

bool ShellWindow::CreateSettingsControls() {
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
    return logGroup_ && logStatus_ && openLogs_;
}

void ShellWindow::ApplyFont() {
    NONCLIENTMETRICSW metrics{ sizeof(metrics) };
    if (!SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi_))
        return;
    const HFONT font = CreateFontIndirectW(&metrics.lfMessageFont);
    if (!font)
        return;
    for (const HWND control : navigation_)
        SetWindowFont(control, font, TRUE);
    for (const HWND control : { logGroup_, logStatus_, openLogs_ })
        SetWindowFont(control, font, TRUE);
    if (font_)
        DeleteObject(font_);
    font_ = font;
}

void ShellWindow::ApplyColors() {
    banner_->SetColors(BannerColors());
    for (const auto& panel : panels_)
        panel->SetColors(PanelColors());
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
    const int button = Scale(kNavButtonHeight);
    for (int i = 0; i < kPageCount; ++i)
        place(navigation_[i], gap, banner + gap + i * (button + gap / 2), nav - 2 * gap, button);

    // The settings page has a short heading with its form below; other pages fill the area.
    const int panelHeight = client.bottom - banner;
    for (int i = 0; i < kPageCount; ++i)
        place(panels_[i]->Window(), nav, banner, client.right - nav,
            static_cast<Page>(i) == Page::Settings ? Scale(kSettingsTop) : panelHeight);

    const int left = nav + Scale(20), top = banner + Scale(kSettingsTop), width = client.right - left - Scale(20);
    place(logGroup_, left, top, width, Scale(138));
    place(logStatus_, left + 2 * gap, top + Scale(26), width - 4 * gap, Scale(60));
    place(openLogs_, left + 2 * gap, top + Scale(94), Scale(140), Scale(30));
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

void ShellWindow::SelectPage(Page page) {
    page_ = page;
    const int selected = static_cast<int>(page);
    CheckRadioButton(window_, IDC_NAV_FIRST, IDC_NAV_FIRST + kPageCount - 1, IDC_NAV_FIRST + selected);
    for (int i = 0; i < kPageCount; ++i)
        ShowWindow(panels_[i]->Window(), i == selected ? SW_SHOWNA : SW_HIDE);
    for (const HWND control : { logGroup_, logStatus_, openLogs_ })
        ShowWindow(control, page == Page::Settings ? SW_SHOWNA : SW_HIDE);
    Log::Info(std::format(L"Page: {}.", kPages[selected].name));
}

void ShellWindow::Activate() {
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
