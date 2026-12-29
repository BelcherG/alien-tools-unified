#include "CoolingPage.h"

#include <windowsx.h>
#include <commctrl.h>

#include <algorithm>
#include <format>

#include "Log.h"
#include "Report.h"
#include "resource.h"

namespace {

constexpr wchar_t kClass[] = L"AlienToolsUnified.CoolingPage";
constexpr UINT kStateMessage = WM_APP + 1;
constexpr wchar_t kPowerNote[] = L"Windows cannot read the CPU's own limit. Run something heavy in each mode to measure what it allows. Measured while this page is open and the laptop is plugged in.";

} // namespace

ModeColor ColorOfMode(int mode) {
    switch (mode) {
    case 0x96: case 0xa3: case 0xa5: return { RGB(0, 0, 255), L"blue" };       // Quiet, Low Power
    case 0xa2: return { RGB(0, 255, 255), L"cyan" };                           // Cool
    case 0x97: case 0xa0: return { RGB(0, 255, 0), L"green" };                 // Balanced
    case 0x98: case 0xa1: return { RGB(255, 160, 0), L"yellow" };              // Balanced Performance
    case 0x99: case 0xa4: return { RGB(255, 0, 0), L"red" };                   // Performance
    default: return { RGB(255, 255, 255), L"white" };                          // Manual or unknown
    }
}

bool CoolingPage::Create(HWND parent) {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = kClass;
    if (!RegisterClassExW(&wc))
        return false;
    // WS_EX_CONTROLPARENT: Tab moves through the controls inside.
    CreateWindowExW(WS_EX_CONTROLPARENT, kClass, L"Cooling controls", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0, parent, nullptr, instance_, this);
    return window_ != nullptr;
}

LRESULT CALLBACK CoolingPage::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* self = static_cast<CoolingPage*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<CoolingPage*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->Handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CoolingPage::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE:
        return CreateControls() ? 0 : -1;
    case WM_SIZE:
        Layout();
        return 0;
    case kStateMessage:
        if (const auto mode = session_.State().mode)
            snapshot_.thermalMode = mode; // Newer than the last poll.
        session_.FollowPower(onBattery_);
        Update();
        actions_.modeLightsChanged();
        return 0;
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wParam), GetSysColor(COLOR_WINDOWTEXT));
        SetBkColor(reinterpret_cast<HDC>(wParam), GetSysColor(COLOR_WINDOW));
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
    case WM_COMMAND:
        if (HIWORD(wParam) != BN_CLICKED)
            break;
        switch (LOWORD(wParam)) {
        case IDC_COOLING_ENABLE: ToggleControl(); return 0;
        case IDC_COOLING_APPLY: Apply(); return 0;
        case IDC_COOLING_ADMIN: actions_.restartAsAdministrator(); return 0;
        case IDC_COOLING_LIGHTS:
            Log::Info(ShowModeOnLights() ? L"Lights show the thermal mode: on." : L"Lights show the thermal mode: off.");
            Update();
            actions_.modeLightsChanged();
            return 0;
        }
        break;
    case WM_NCDESTROY: {
        const HWND window = window_;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        window_ = nullptr;
        return DefWindowProcW(window, message, wParam, lParam);
    }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

bool CoolingPage::CreateControls() {
    const auto add = [&](const wchar_t* type, const wchar_t* text, DWORD style, int id) {
        return CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr) != nullptr;
    };
    const DWORD button = WS_TABSTOP | BS_PUSHBUTTON, checkbox = WS_TABSTOP | BS_AUTOCHECKBOX | BS_MULTILINE;
    if (!(add(WC_BUTTONW, L"", button, IDC_COOLING_ENABLE)
        && add(WC_STATICW, L"", SS_LEFT | SS_NOPREFIX, IDC_COOLING_STATUS)
        && add(WC_STATICW, L"", SS_LEFT | SS_NOPREFIX, IDC_COOLING_READINGS)
        && add(WC_STATICW, L"Thermal &mode:", SS_LEFT | SS_CENTERIMAGE, IDC_COOLING_MODELABEL)
        && add(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, IDC_COOLING_MODE)
        && add(WC_BUTTONW, L"&Apply mode", button, IDC_COOLING_APPLY)
        && add(WC_BUTTONW, L"&Keep this mode after closing", checkbox, IDC_COOLING_KEEP)
        && add(WC_BUTTONW, L"Show the mode as the color of the po&wer button", checkbox, IDC_COOLING_LIGHTS)
        && add(WC_STATICW, L"", SS_LEFT | SS_NOPREFIX, IDC_COOLING_LIGHTSNOTE)
        && add(WC_LISTVIEWW, L"Power by thermal mode", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_NOSORTHEADER, IDC_COOLING_POWER)
        && add(WC_STATICW, kPowerNote, SS_LEFT | SS_NOPREFIX, IDC_COOLING_POWERNOTE)
        && add(WC_BUTTONW, L"&Restart as administrator", button, IDC_COOLING_ADMIN)))
        return false;
    ListView_SetExtendedListViewStyle(Item(IDC_COOLING_POWER), LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    const wchar_t* titles[] = { L"Thermal mode", L"CPU, highest", L"GPU, highest", L"GPU limit" };
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW column{ LVCF_TEXT | LVCF_SUBITEM };
        column.pszText = const_cast<wchar_t*>(titles[i]);
        column.iSubItem = i;
        ListView_InsertColumn(Item(IDC_COOLING_POWER), i, &column);
    }
    Button_SetElevationRequiredState(Item(IDC_COOLING_ADMIN), TRUE);
    Update();
    return true;
}

void CoolingPage::SetFont(HFONT font) {
    for (HWND child = GetWindow(window_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        SetWindowFont(child, font, TRUE);
    Layout(); // The DPI may have changed too.
}

void CoolingPage::Layout() {
    if (!Item(IDC_COOLING_ADMIN))
        return;
    RECT client{};
    GetClientRect(window_, &client);
    const int dpi = static_cast<int>(GetDpiForWindow(window_));
    const auto scale = [dpi](int value) { return MulDiv(value, dpi, USER_DEFAULT_SCREEN_DPI); };
    const int left = scale(20), width = (std::max)(static_cast<int>(client.right) - 2 * left, 0), gap = scale(8), row = scale(30);
    const auto place = [&](int id, int x, int y, int w, int h) {
        SetWindowPos(Item(id), nullptr, left + x, y, (std::max)(w, 0), (std::max)(h, 0), SWP_NOZORDER | SWP_NOACTIVATE);
    };
    const int button = scale(190), label = scale(100);
    int y = 0;
    place(IDC_COOLING_ENABLE, 0, y, button, row);
    place(IDC_COOLING_STATUS, button + gap, y, width - button - gap, scale(54));
    y += scale(62);
    place(IDC_COOLING_READINGS, 0, y, width, scale(92));
    y += scale(100);
    place(IDC_COOLING_MODELABEL, 0, y, label, row);
    place(IDC_COOLING_MODE, label, y + scale(2), scale(220), scale(300)); // The height includes the open list.
    place(IDC_COOLING_APPLY, label + scale(220) + gap, y, scale(130), row);
    y += row + gap;
    place(IDC_COOLING_KEEP, 0, y, width, scale(24));
    y += scale(24) + gap;
    place(IDC_COOLING_LIGHTS, 0, y, width, scale(24));
    y += scale(26);
    place(IDC_COOLING_LIGHTSNOTE, scale(18), y, width - scale(18), scale(36));
    y += scale(36) + gap;
    place(IDC_COOLING_ADMIN, 0, y, scale(210), row); // Shown instead of the list.
    const int note = scale(36), list = static_cast<int>(client.bottom) - y - note - 2 * gap;
    place(IDC_COOLING_POWER, 0, y, (std::min)(width, scale(520)), (std::min)(list, scale(142)));
    place(IDC_COOLING_POWERNOTE, 0, y + (std::min)(list, scale(142)) + gap, width, note);
    for (int i = 0; i < 4; ++i)
        ListView_SetColumnWidth(Item(IDC_COOLING_POWER), i, scale(i ? 105 : 160));
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

bool CoolingPage::ShowModeOnLights() const { return Button_GetCheck(Item(IDC_COOLING_LIGHTS)) == BST_CHECKED; }

void CoolingPage::SetShowModeOnLights(bool on) {
    if (actions_.create)
        Button_SetCheck(Item(IDC_COOLING_LIGHTS), on ? BST_CHECKED : BST_UNCHECKED);
    Update();
}

void CoolingPage::TogglePerformance() {
    Log::Info(L"Performance key pressed.");
    session_.TogglePerformance();
    Update();
}

std::vector<int> CoolingPage::AvailableModes() const {
    const auto state = session_.State();
    return state.status == ThermalState::Status::Ready ? state.modes : std::vector<int>();
}

void CoolingPage::ChooseMode(int mode) {
    session_.SetMode(mode);
    Update();
}

void CoolingPage::SetOnBattery(bool onBattery) {
    onBattery_ = onBattery;
    session_.FollowPower(onBattery);
    Update();
}

void CoolingPage::SetKeyAvailable(bool available) {
    keyAvailable_ = available;
    Update();
}

std::optional<int> CoolingPage::DisplayedMode() const {
    return snapshot_.thermalMode ? snapshot_.thermalMode : session_.State().mode;
}

void CoolingPage::SetSnapshot(const HardwareSnapshot& snapshot) {
    snapshot_ = snapshot;
    if (power_.Add(snapshot) && !actions_.powerFile.empty() && !power_.Save(actions_.powerFile))
        Log::Warning(std::format(L"The measured power could not be saved ({}).", GetLastError()));
    Update();
}

void CoolingPage::Update() {
    if (!Item(IDC_COOLING_ADMIN))
        return;
    const auto setText = [&](int id, const std::wstring& text) { // Avoids flicker and repeated screen reader events.
        wchar_t old[512]{};
        GetWindowTextW(Item(id), old, 512);
        if (text != old)
            SetWindowTextW(Item(id), text.c_str());
    };
    const ThermalState state = session_.State();
    const bool ready = state.status == ThermalState::Status::Ready;
    const auto mode = DisplayedMode();

    setText(IDC_COOLING_ENABLE, session_.Active() ? L"S&top cooling control" : L"&Enable cooling control");
    EnableWindow(Item(IDC_COOLING_ENABLE), actions_.create != nullptr);
    setText(IDC_COOLING_STATUS, session_.Active() ? state.message
        : !actions_.create ? L"Shows readings only. This build cannot change the thermal mode."
        : (lastOutcome_.empty() ? L"" : lastOutcome_ + L"\n") + L"Off. The thermal mode cannot be changed.");

    const auto value = [](const std::optional<int>& v, const wchar_t* unit) { return v ? std::format(L"{}{}", *v, unit) : std::wstring(L"--"); };
    std::wstring temperatures, fans;
    for (const auto& t : snapshot_.temperatures)
        temperatures += (temperatures.empty() ? L"" : L", ") + t.name + L" " + value(t.celsius, L" \u00B0C");
    for (const auto& f : snapshot_.fans)
        fans += (fans.empty() ? L"" : L", ") + f.name + L": " + FanSpeedText(f);
    setText(IDC_COOLING_READINGS, L"Current mode: " + (mode ? ThermalModeName(*mode) : std::wstring(L"unknown")) + (onBattery_ ? L" (on battery)" : L"")
        + (!session_.Active() ? L".  Fn+F1 works while cooling control is on.\n" : keyAvailable_ ? L".  Fn+F1 turns Performance on and off.\n"
            : L".  Fn+F1 is used by another program.\n")
        + L"Temperatures: " + (temperatures.empty() ? L"not available" : temperatures) + L"\nFans: " + (fans.empty() ? L"not available" : fans)
        + (snapshot_.power ? L"\nPower: " + PowerText(*snapshot_.power) : std::wstring()));

    std::vector<int> modes = state.modes;
    if (modes.empty())
        std::copy_if(snapshot_.thermalModes.begin(), snapshot_.thermalModes.end(), std::back_inserter(modes), IsOfferedMode);
    const HWND list = Item(IDC_COOLING_MODE);
    if (modes != listed_) {
        listed_ = modes;
        ComboBox_ResetContent(list);
        for (const int m : listed_)
            ComboBox_AddString(list, ThermalModeName(m).c_str());
    }
    if (ComboBox_GetCurSel(list) < 0 && mode) // Start at the current mode; later the choice is the user's.
        ComboBox_SetCurSel(list, static_cast<int>(std::find(listed_.begin(), listed_.end(), *mode) - listed_.begin()));

    // A focused button that becomes disabled would leave the keyboard user nowhere.
    if (GetFocus() == Item(IDC_COOLING_APPLY) && !session_.Active())
        ::SetFocus(Item(IDC_COOLING_ENABLE));
    EnableWindow(Item(IDC_COOLING_APPLY), ready);
    EnableWindow(Item(IDC_COOLING_KEEP), actions_.create != nullptr);
    EnableWindow(Item(IDC_COOLING_LIGHTS), actions_.create != nullptr);
    setText(IDC_COOLING_LIGHTSNOTE, (ShowModeOnLights() && mode ? std::format(L"Power button: {} for {}. ", ColorOfMode(*mode).name, ThermalModeName(*mode)) : std::wstring())
        + L"Works while lighting control is on; turning this on enables it.");
    const bool needsAdministrator = snapshot_.status == MonitorStatus::NeedsAdministrator;
    EnableWindow(Item(IDC_COOLING_ADMIN), needsAdministrator);
    ShowWindow(Item(IDC_COOLING_ADMIN), needsAdministrator ? SW_SHOWNA : SW_HIDE);
    for (const int id : { IDC_COOLING_POWER, IDC_COOLING_POWERNOTE })
        ShowWindow(Item(id), needsAdministrator ? SW_HIDE : SW_SHOWNA);
    UpdatePower();
}

void CoolingPage::UpdatePower() {
    const HWND list = Item(IDC_COOLING_POWER);
    if (ListView_GetItemCount(list) != static_cast<int>(listed_.size()))
        ListView_DeleteAllItems(list);
    const auto watts = [](int value) { return value ? std::format(L"{} W", value) : std::wstring(L"--"); };
    for (int row = 0; row < static_cast<int>(listed_.size()); ++row) {
        const auto found = power_.Modes().find(listed_[row]);
        const ModePower m = found != power_.Modes().end() ? found->second : ModePower{};
        std::wstring texts[] = { ThermalModeName(listed_[row]), watts(m.cpu), watts(m.gpu),
            m.gpuLimitLow == m.gpuLimitHigh ? watts(m.gpuLimitHigh) : std::format(L"{} to {} W", m.gpuLimitLow, m.gpuLimitHigh) };
        if (row >= ListView_GetItemCount(list)) {
            LVITEMW item{ LVIF_TEXT, row };
            item.pszText = texts[0].data();
            ListView_InsertItem(list, &item);
        }
        for (int i = 0; i < 4; ++i) {
            wchar_t old[64]{};
            ListView_GetItemText(list, row, i, old, 64);
            if (texts[i] != old) // Avoids flicker.
                ListView_SetItemText(list, row, i, texts[i].data());
        }
    }
}

void CoolingPage::ToggleControl() {
    if (session_.Active()) {
        Log::Info(L"Cooling control stopped by the user.");
        Stop();
    } else {
        if (!actions_.create)
            return;
        if (const auto reason = actions_.blocked(); !reason.empty()) {
            Log::Warning(L"Cooling control not started: " + reason);
            MessageBoxW(window_, reason.c_str(), L"AlienTools Unified", MB_OK | MB_ICONWARNING);
            return;
        }
        Log::Info(L"Cooling control enabled by the user.");
        StartControl();
        return;
    }
    Update();
    actions_.controlChanged();
}

void CoolingPage::StartControl() {
    lastOutcome_.clear();
    session_.Start(actions_.create, window_, kStateMessage);
    Update();
    actions_.controlChanged();
}

void CoolingPage::Resume() {
    if (!actions_.create)
        return;
    if (auto reason = actions_.resumeBlocked(); !reason.empty()) {
        Log::Warning(L"Cooling control was not turned on again: " + reason);
        lastOutcome_ = std::move(reason);
        Update();
        return;
    }
    Log::Info(L"Cooling control was on when the application closed. Turning it on again.");
    StartControl();
}

void CoolingPage::Stop(DWORD timeoutMs) {
    lastOutcome_ = session_.Stop(Button_GetCheck(Item(IDC_COOLING_KEEP)) == BST_CHECKED, timeoutMs);
}

void CoolingPage::Apply() {
    Update();
    const int selected = ComboBox_GetCurSel(Item(IDC_COOLING_MODE));
    if (!IsWindowEnabled(Item(IDC_COOLING_APPLY)) || selected < 0 || selected >= static_cast<int>(listed_.size()))
        return; // Programs such as screen readers can press a disabled button.
    session_.SetMode(listed_[selected]);
    Update();
}
