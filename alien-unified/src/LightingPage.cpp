#include "LightingPage.h"

#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>

#include <algorithm>
#include <format>

#include "Log.h"
#include "resource.h"

namespace {

constexpr wchar_t kClass[] = L"AlienToolsUnified.LightingPage";
constexpr UINT kStateMessage = WM_APP + 1;

} // namespace

LightingPage::LightingPage(const GraphicsFactories& factories, HINSTANCE instance, Actions actions)
    : instance_(instance), actions_(std::move(actions)), map_(factories, LoadLightMap(instance)) {
    std::fill(std::begin(customColors_), std::end(customColors_), RGB(255, 255, 255));
    const LightMap map = LoadLightMap(instance);
    settings_ = LoadLighting(actions_.settingsFile, map);
    for (const auto& zone : map.zones)
        if (zone.device == LightDevice::Keyboard && zone.name == L"F1")
            for (const BYTE light : zone.lights)
                f1_.lights.push_back({ zone.device, light });
}

bool LightingPage::Create(HWND parent) {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = kClass;
    if (!RegisterClassExW(&wc) || !LightMapView::RegisterWindowClass(instance_))
        return false;
    // WS_EX_CONTROLPARENT: Tab moves through the controls inside.
    CreateWindowExW(WS_EX_CONTROLPARENT, kClass, L"Lighting controls", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0, parent, nullptr, instance_, this);
    return window_ != nullptr;
}

LRESULT CALLBACK LightingPage::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* self = static_cast<LightingPage*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<LightingPage*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->Handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT LightingPage::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE:
        return CreateControls() ? 0 : -1;
    case WM_SIZE:
        Layout();
        return 0;
    case kStateMessage:
        Update();
        Remember();
        UpdateIndicators();
        return 0;
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wParam), GetSysColor(COLOR_WINDOWTEXT));
        SetBkColor(reinterpret_cast<HDC>(wParam), GetSysColor(COLOR_WINDOW));
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
    case WM_DRAWITEM:
        DrawSwatch(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_HSCROLL:
        Update(); // Shows the new speed or brightness; nothing is sent.
        return 0;
    case WM_COMMAND:
        if (LOWORD(wParam) == IDC_LIGHTING_EFFECT) {
            if (HIWORD(wParam) == CBN_SELCHANGE)
                Update();
            return 0;
        }
        if (HIWORD(wParam) != BN_CLICKED)
            break;
        switch (LOWORD(wParam)) {
        case IDC_LIGHTING_ENABLE: ToggleControl(); return 0;
        case IDC_LIGHTING_KEYBOARD: map_.SelectAll(LightDevice::Keyboard); return 0;
        case IDC_LIGHTING_CHASSIS: map_.SelectAll(LightDevice::Chassis); return 0;
        case IDC_LIGHTING_CLEAR: map_.ClearSelection(); return 0;
        case IDC_LIGHTING_COLOR: PickColor(color_); return 0;
        case IDC_LIGHTING_COLOR2: PickColor(secondColor_); return 0;
        case IDC_LIGHTING_APPLY: Apply(false); return 0;
        case IDC_LIGHTING_SETBRIGHT: Apply(true); return 0;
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

bool LightingPage::CreateControls() {
    const auto add = [&](const wchar_t* type, const wchar_t* text, DWORD style, int id) {
        return CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr) != nullptr;
    };
    const DWORD button = WS_TABSTOP | BS_PUSHBUTTON;
    const bool ok = add(WC_BUTTONW, L"", button, IDC_LIGHTING_ENABLE)
        && add(WC_STATICW, L"", SS_LEFT | SS_NOPREFIX, IDC_LIGHTING_STATUS)
        && map_.Create(window_, IDC_LIGHTING_MAP, [this] { Update(); })
        && add(WC_BUTTONW, L"All &keyboard", button, IDC_LIGHTING_KEYBOARD)
        && add(WC_BUTTONW, L"All c&hassis", button, IDC_LIGHTING_CHASSIS)
        && add(WC_BUTTONW, L"Clear selectio&n", button, IDC_LIGHTING_CLEAR)
        && add(WC_COMBOBOXW, L"Effect", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, IDC_LIGHTING_EFFECT)
        && add(WC_BUTTONW, L"Colo&r...", button, IDC_LIGHTING_COLOR)
        && add(WC_STATICW, L"", SS_OWNERDRAW, IDC_LIGHTING_SWATCH)
        && add(WC_BUTTONW, L"Color &2...", button, IDC_LIGHTING_COLOR2)
        && add(WC_STATICW, L"", SS_OWNERDRAW, IDC_LIGHTING_SWATCH2)
        && add(WC_STATICW, L"", SS_LEFT | SS_CENTERIMAGE, IDC_LIGHTING_SPEEDTEXT)
        && add(TRACKBAR_CLASSW, L"Effect speed", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, IDC_LIGHTING_SPEED)
        && add(WC_BUTTONW, L"", button, IDC_LIGHTING_APPLY)
        && add(TRACKBAR_CLASSW, L"Brightness", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, IDC_LIGHTING_BRIGHTNESS)
        && add(WC_BUTTONW, L"", button, IDC_LIGHTING_SETBRIGHT);
    if (!ok)
        return false;
    for (int i = 0; i < kLightEffectCount; ++i) {
        const auto type = static_cast<LightEffectType>(i);
        const wchar_t* only = !EffectSupported(type, LightDevice::Chassis) ? L" (keyboard)" : !EffectSupported(type, LightDevice::Keyboard) ? L" (chassis)" : L"";
        ComboBox_AddString(Item(IDC_LIGHTING_EFFECT), (std::wstring(EffectName(type)) + only).c_str());
    }
    ComboBox_SetCurSel(Item(IDC_LIGHTING_EFFECT), 0);
    SendMessageW(Item(IDC_LIGHTING_SPEED), TBM_SETRANGE, TRUE, MAKELPARAM(1, 10));
    SendMessageW(Item(IDC_LIGHTING_SPEED), TBM_SETPAGESIZE, 0, 1);
    SendMessageW(Item(IDC_LIGHTING_SPEED), TBM_SETPOS, TRUE, 5);
    SendMessageW(Item(IDC_LIGHTING_BRIGHTNESS), TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(Item(IDC_LIGHTING_BRIGHTNESS), TBM_SETPAGESIZE, 0, 10);
    SendMessageW(Item(IDC_LIGHTING_BRIGHTNESS), TBM_SETPOS, TRUE, settings_.brightness.value_or(100));
    Update();
    return true;
}

void LightingPage::SetFont(HFONT font) {
    for (HWND child = GetWindow(window_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        SetWindowFont(child, font, TRUE);
    Layout(); // The DPI may have changed too.
}

void LightingPage::Layout() {
    if (!Item(IDC_LIGHTING_SETBRIGHT))
        return;
    RECT client{};
    GetClientRect(window_, &client);
    const int dpi = static_cast<int>(GetDpiForWindow(window_));
    const auto scale = [dpi](int value) { return MulDiv(value, dpi, USER_DEFAULT_SCREEN_DPI); };
    const int left = scale(20), width = (std::max)(static_cast<int>(client.right) - 2 * left, 0), gap = scale(8), row = scale(30);
    const auto place = [&](int id, int x, int y, int w, int h) {
        SetWindowPos(Item(id), nullptr, left + x, y, (std::max)(w, 0), (std::max)(h, 0), SWP_NOZORDER | SWP_NOACTIVATE);
    };
    const int column = (width - 2 * gap) / 3;
    const int enable = scale(170);
    place(IDC_LIGHTING_ENABLE, 0, 0, enable, row);
    place(IDC_LIGHTING_STATUS, enable + gap, 0, width - enable - gap, scale(36));

    const int mapTop = scale(42), rows = 4 * row + 3 * gap;
    place(IDC_LIGHTING_MAP, 0, mapTop, width, client.bottom - mapTop - rows - gap);
    int y = client.bottom - rows;
    place(IDC_LIGHTING_KEYBOARD, 0, y, column, row);
    place(IDC_LIGHTING_CHASSIS, column + gap, y, column, row);
    place(IDC_LIGHTING_CLEAR, 2 * (column + gap), y, column, row);
    y += row + gap;
    const int half = (column - gap / 2) / 2;
    place(IDC_LIGHTING_EFFECT, 0, y + scale(2), column, scale(300)); // The height includes the open list.
    place(IDC_LIGHTING_COLOR, column + gap, y, half, row);
    place(IDC_LIGHTING_SWATCH, column + gap + half + gap / 2, y, half, row);
    place(IDC_LIGHTING_COLOR2, 2 * (column + gap), y, half, row);
    place(IDC_LIGHTING_SWATCH2, 2 * (column + gap) + half + gap / 2, y, half, row);
    y += row + gap;
    const int speedText = scale(70);
    place(IDC_LIGHTING_SPEEDTEXT, 0, y, speedText, row);
    place(IDC_LIGHTING_SPEED, speedText, y, 2 * column + gap - speedText, row);
    place(IDC_LIGHTING_APPLY, 2 * (column + gap), y, column, row);
    y += row + gap;
    place(IDC_LIGHTING_BRIGHTNESS, 0, y, 2 * column + gap, row);
    place(IDC_LIGHTING_SETBRIGHT, 2 * (column + gap), y, column, row);
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

void LightingPage::Update() {
    if (!Item(IDC_LIGHTING_SETBRIGHT))
        return;
    const auto setText = [&](int id, const std::wstring& text) { // Avoids flicker and repeated screen reader events.
        wchar_t old[512]{};
        GetWindowTextW(Item(id), old, 512);
        if (text != old)
            SetWindowTextW(Item(id), text.c_str());
    };
    const LightingState state = session_.State();
    const bool ready = state.status == LightingState::Status::Ready;
    const auto selection = map_.SelectedLights();
    const auto sendable = [&](const LightKey& light) { return state.available[static_cast<int>(light.first)]; };
    const LightEffectType effect = Effect();
    const bool solid = effect == LightEffectType::Solid;
    const bool keys = map_.Selected(LightDevice::Keyboard), zones = map_.Selected(LightDevice::Chassis);
    const bool supported = (!keys || EffectSupported(effect, LightDevice::Keyboard)) && (!zones || EffectSupported(effect, LightDevice::Chassis));
    std::wstring note = map_.SelectionText() + L".";
    if (!supported)
        note += std::format(L" {}: {} only.", EffectName(effect), EffectSupported(effect, LightDevice::Chassis) ? L"chassis" : L"keyboard");
    else if (!solid && keys)
        note += L" Uses all keys.";
    else if (state.keyboardEffect)
        note += std::format(L" Keyboard effect: {}.", EffectName(state.keyboardEffect->type));

    setText(IDC_LIGHTING_ENABLE, session_.Active() ? L"S&top lighting control" : L"&Enable lighting control");
    EnableWindow(Item(IDC_LIGHTING_ENABLE), actions_.create != nullptr && !map_.Empty());
    setText(IDC_LIGHTING_STATUS, (session_.Active() ? state.message
        : !notStarted_.empty() ? L"Your last lighting was not applied. " + notStarted_
        : actions_.create ? RestoreCommands(settings_).empty() ? L"Off. No light can be changed. Current colors are unknown: the lights cannot be read."
                                                               : L"Off. No light can be changed. Enabling applies your last lighting."
                          : L"Preview only. This build cannot control lighting.") + L"\n" + note);
    // A focused button that becomes disabled would leave the keyboard user nowhere.
    const auto enable = [&](int id, bool on) {
        if (!on && GetFocus() == Item(id) && !session_.Active())
            ::SetFocus(Item(IDC_LIGHTING_ENABLE));
        EnableWindow(Item(id), on);
    };
    enable(IDC_LIGHTING_APPLY, ready && supported && std::any_of(selection.begin(), selection.end(), sendable));
    enable(IDC_LIGHTING_SETBRIGHT, ready);
    setText(IDC_LIGHTING_SETBRIGHT, std::format(L"Apply &brightness ({}%)", SendMessageW(Item(IDC_LIGHTING_BRIGHTNESS), TBM_GETPOS, 0, 0)));
    setText(IDC_LIGHTING_APPLY, solid ? L"&Apply color" : L"&Apply effect");
    enable(IDC_LIGHTING_COLOR, EffectColors(effect) >= 1);
    enable(IDC_LIGHTING_COLOR2, EffectColors(effect) >= 2);
    enable(IDC_LIGHTING_SPEED, !solid);
    setText(IDC_LIGHTING_SPEEDTEXT, std::format(L"Speed: {}", SendMessageW(Item(IDC_LIGHTING_SPEED), TBM_GETPOS, 0, 0)));
    const auto swatch = [&](int id, COLORREF color, bool used) {
        setText(id, used ? std::format(L"#{:02X}{:02X}{:02X}", GetRValue(color), GetGValue(color), GetBValue(color)) : L"Not used");
        InvalidateRect(Item(id), nullptr, TRUE);
    };
    swatch(IDC_LIGHTING_SWATCH, color_, EffectColors(effect) >= 1);
    swatch(IDC_LIGHTING_SWATCH2, secondColor_, EffectColors(effect) >= 2);
    map_.SetState(state);
}

void LightingPage::ToggleControl() {
    if (session_.Active()) {
        session_.Stop();
        Log::Info(L"Lighting control stopped by the user.");
        settings_.control = false;
        Save();
    } else {
        if (const auto reason = actions_.blocked(); !reason.empty()) {
            Log::Warning(L"Lighting control not started: " + reason);
            MessageBoxW(window_, reason.c_str(), L"AlienTools Unified", MB_OK | MB_ICONWARNING);
            return;
        }
        Log::Info(L"Lighting control enabled by the user.");
        settings_.control = true;
        Save();
        StartControl();
    }
    Update();
    actions_.controlChanged();
}

void LightingPage::StartControl() {
    notStarted_.clear();
    for (auto* indicator : { &powerButton_, &f1_ }) {
        indicator->shown.reset();
        indicator->before.reset();
    }
    session_.Start(actions_.create, window_, kStateMessage, RestoreCommands(settings_));
}

void LightingPage::Enable() {
    if (!session_.Active() && actions_.create && !map_.Empty())
        ToggleControl();
}

void LightingPage::Resume() {
    if (!settings_.control || !actions_.create || map_.Empty())
        return;
    if (auto reason = actions_.blocked(); !reason.empty()) {
        Log::Warning(L"The last lighting was not applied: " + reason);
        notStarted_ = std::move(reason);
    } else {
        Log::Info(L"Lighting control was on when the application closed. Applying the last lighting.");
        StartControl();
        actions_.controlChanged();
    }
    Update();
}

void LightingPage::SetModeLights(bool on) {
    settings_.modeLights = on;
    Save();
}

void LightingPage::Remember() {
    const auto state = session_.State();
    if (state.status != LightingState::Status::Ready || !state.applied)
        return;
    LightingSettings next = settings_;
    UpdateLighting(next, state);
    // While F1 shows Performance, its own color is the one to remember.
    if (!f1_.lights.empty() && f1_.shown && f1_.before) {
        const auto found = next.colors.find(f1_.lights.front());
        if (found != next.colors.end() && found->second == *f1_.shown)
            for (const auto& light : f1_.lights)
                next.colors[light] = *f1_.before;
    }
    if (next == settings_)
        return;
    settings_ = std::move(next);
    Save();
}

void LightingPage::Save() {
    if (!actions_.settingsFile.empty() && !SaveLighting(actions_.settingsFile, settings_))
        Log::Warning(std::format(L"The lighting settings could not be saved ({}).", GetLastError()));
}

LightEffectType LightingPage::Effect() const {
    return static_cast<LightEffectType>((std::max)(ComboBox_GetCurSel(Item(IDC_LIGHTING_EFFECT)), 0));
}

void LightingPage::PickColor(COLORREF& color) {
    CHOOSECOLORW dialog{ sizeof(dialog) };
    dialog.hwndOwner = GetAncestor(window_, GA_ROOT);
    dialog.rgbResult = color;
    dialog.lpCustColors = customColors_;
    dialog.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&dialog))
        return;
    color = dialog.rgbResult;
    Update();
}

void LightingPage::Apply(bool brightness) {
    Update();
    if (!IsWindowEnabled(Item(brightness ? IDC_LIGHTING_SETBRIGHT : IDC_LIGHTING_APPLY)))
        return; // Programs such as screen readers can press a disabled button.
    LightingCommand command;
    if (brightness) {
        command.brightness = static_cast<int>(SendMessageW(Item(IDC_LIGHTING_BRIGHTNESS), TBM_GETPOS, 0, 0));
    } else {
        const auto state = session_.State();
        for (const auto& light : map_.SelectedLights())
            if (state.available[static_cast<int>(light.first)])
                command.lights.push_back(light);
        const auto convert = [](COLORREF c) { return LightColor{ GetRValue(c), GetGValue(c), GetBValue(c) }; };
        if (const auto effect = Effect(); effect == LightEffectType::Solid)
            command.color = convert(color_);
        else
            command.effect = LightEffect{ effect, convert(color_), convert(secondColor_), static_cast<int>(SendMessageW(Item(IDC_LIGHTING_SPEED), TBM_GETPOS, 0, 0)) };
    }
    session_.Send(std::move(command));
    Update();
}

void LightingPage::ShowMode(std::optional<LightColor> powerButton, std::optional<LightColor> f1) {
    powerButton_.wanted = powerButton;
    f1_.wanted = f1;
    UpdateIndicators();
}

void LightingPage::UpdateIndicators() {
    if (!UpdateIndicator(powerButton_)) // One command at a time; the next state change continues with the other.
        UpdateIndicator(f1_);
}

// Returns whether a command was sent.
bool LightingPage::UpdateIndicator(Indicator& indicator) {
    const auto state = session_.State();
    if (indicator.lights.empty() || state.status != LightingState::Status::Ready)
        return false;
    const LightDevice device = indicator.lights.front().first;
    if (!state.available[static_cast<int>(device)])
        return false;
    if (device == LightDevice::Keyboard && state.keyboardEffect)
        return UpdateOverEffect(indicator, state);
    const auto known = state.colors.find(indicator.lights.front());
    const auto current = known != state.colors.end() ? std::optional<LightColor>(known->second) : std::nullopt;
    if (!indicator.shown || (current && current != indicator.shown))
        indicator.before = current; // Also if the user gave the light another color in the meantime.

    std::optional<LightColor> color;
    if (indicator.wanted) {
        // An unknown color after sending means that it failed or was replaced by an effect. It is not repeated.
        if (indicator.shown == indicator.wanted && (!current || current == indicator.wanted))
            return false;
        if (indicator.mustReturn && !indicator.before)
            indicator.before = LightColor{ GetRValue(color_), GetGValue(color_), GetBValue(color_) };
        color = indicator.shown = indicator.wanted;
    } else {
        if (indicator.shown && current == indicator.shown)
            color = indicator.before;
        indicator.shown.reset();
    }
    if (!color || current == color)
        return false;
    LightingCommand command;
    command.lights = indicator.lights;
    command.color = color;
    session_.Send(std::move(command));
    Update();
    return true;
}

bool LightingPage::UpdateOverEffect(Indicator& indicator, const LightingState& state) {
    LightingCommand command;
    command.lights = indicator.lights;
    if (indicator.wanted) {
        if (indicator.shown == indicator.wanted && indicator.shownAt == state.keyboardChanges)
            return false;
        command.color = indicator.wanted;
        command.overEffect = true;
        indicator.shownAt = state.keyboardChanges;
    } else {
        if (!indicator.shown)
            return false;
        command.effect = state.keyboardEffect; // Starts the effect again, which covers this key too.
    }
    indicator.shown = indicator.wanted;
    session_.Send(std::move(command));
    Update();
    return true;
}

void LightingPage::DrawSwatch(const DRAWITEMSTRUCT& item) const {
    const bool second = item.CtlID == IDC_LIGHTING_SWATCH2;
    const bool used = EffectColors(Effect()) >= (second ? 2 : 1);
    const COLORREF color = used ? (second ? secondColor_ : color_) : GetSysColor(COLOR_WINDOW);
    const HBRUSH brush = CreateSolidBrush(color);
    FillRect(item.hDC, &item.rcItem, brush);
    DeleteObject(brush);
    FrameRect(item.hDC, &item.rcItem, GetSysColorBrush(COLOR_WINDOWTEXT));
    const int luminance = (299 * GetRValue(color) + 587 * GetGValue(color) + 114 * GetBValue(color)) / 1000;
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, !used ? GetSysColor(COLOR_GRAYTEXT) : luminance > 140 ? RGB(0, 0, 0) : RGB(255, 255, 255));
    wchar_t text[16]{};
    GetWindowTextW(item.hwndItem, text, 16);
    RECT area = item.rcItem;
    DrawTextW(item.hDC, text, -1, &area, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}
