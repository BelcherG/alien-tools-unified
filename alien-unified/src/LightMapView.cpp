#include "LightMapView.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <format>

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kClass[] = L"AlienToolsUnified.LightMap";
constexpr float kGap = 2.0f, kSectionGap = 10.0f, kMaxKey = 46.0f;

D2D1_COLOR_F ToD2D(COLORREF c) { return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f); }

// Short names so they fit on a key.
std::wstring KeyLabel(const std::wstring& name) {
    constexpr std::pair<const wchar_t*, const wchar_t*> kShort[] = { { L"Left Windows", L"Win" }, { L"Right Alt", L"Alt" }, { L"Right Ctrl", L"Ctrl" },
        { L"Right shift", L"Shift" }, { L"Backspace", L"Back" }, { L"Caps Lock", L"Caps" }, { L"Vol down", L"Vol-" }, { L"Vol up", L"Vol+" },
        { L"Mic Mute", L"Mic" }, { L"Delete", L"Del" }, { L"Win lock", L"Lock" }, { L"Left", L"\u2190" }, { L"Up", L"\u2191" },
        { L"Right", L"\u2192" }, { L"Down", L"\u2193" } };
    for (const auto& [full, text] : kShort)
        if (name == full)
            return text;
    return name;
}

} // namespace

LightMapView::LightMapView(const GraphicsFactories& factories, LightMap map)
    : factories_(factories), map_(std::move(map)), selected_(map_.zones.size()) {}

bool LightMapView::RegisterWindowClass(HINSTANCE instance) {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    return RegisterClassExW(&wc) != 0;
}

bool LightMapView::Create(HWND parent, int id, std::function<void()> selectionChanged) {
    selectionChanged_ = std::move(selectionChanged);
    CreateWindowExW(0, kClass, L"Lighting map", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_TABSTOP | WS_GROUP, 0, 0, 0, 0, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(parent, GWLP_HINSTANCE)), this);
    return window_ != nullptr;
}

bool LightMapView::Selected(LightDevice device) const {
    for (size_t i = 0; i < map_.zones.size(); ++i)
        if (selected_[i] && map_.zones[i].device == device)
            return true;
    return false;
}

void LightMapView::SetState(const LightingState& state) {
    if (state.colors == colors_ && state.zoneEffects == zoneEffects_)
        return;
    colors_ = state.colors;
    zoneEffects_ = state.zoneEffects;
    InvalidateRect(window_, nullptr, FALSE);
}

void LightMapView::SelectAll(LightDevice device) {
    for (size_t i = 0; i < map_.zones.size(); ++i)
        if (map_.zones[i].device == device)
            selected_[i] = true;
    unplacedSelected_ |= device == LightDevice::Keyboard;
    Changed();
}

void LightMapView::ClearSelection() {
    std::fill(selected_.begin(), selected_.end(), false);
    unplacedSelected_ = false;
    Changed();
}

std::vector<LightKey> LightMapView::SelectedLights() const {
    std::vector<LightKey> lights;
    for (size_t i = 0; i < map_.zones.size(); ++i)
        if (selected_[i])
            for (const BYTE id : map_.zones[i].lights)
                lights.push_back({ map_.zones[i].device, id });
    if (unplacedSelected_)
        for (const BYTE id : map_.unplacedKeys)
            lights.push_back({ LightDevice::Keyboard, id });
    return lights;
}

std::wstring LightMapView::SelectionText() const {
    int keys = 0, zones = 0;
    const LightZone* only = nullptr;
    for (size_t i = 0; i < map_.zones.size(); ++i)
        if (selected_[i]) {
            ++(map_.zones[i].device == LightDevice::Keyboard ? keys : zones);
            only = &map_.zones[i];
        }
    if (!only)
        return L"Nothing selected";
    if (keys + zones == 1)
        return L"Selected: " + only->name;
    return std::format(L"Selected: {} {}, {} {}", keys, keys == 1 ? L"key" : L"keys", zones, zones == 1 ? L"zone" : L"zones");
}

void LightMapView::Toggle(size_t zone) {
    selected_[zone] = !selected_[zone];
    if (!selected_[zone] && map_.zones[zone].device == LightDevice::Keyboard)
        unplacedSelected_ = false; // No longer "All keyboard".
    Changed();
}

void LightMapView::Changed() {
    // The window text tells screen readers what the picture shows.
    if (!map_.Empty()) {
        const auto& zone = map_.zones[focus_];
        SetWindowTextW(window_, std::format(L"Lighting map. {}, {}. {}", zone.name, selected_[focus_] ? L"selected" : L"not selected", SelectionText()).c_str());
        NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, window_, OBJID_CLIENT, CHILDID_SELF);
    }
    InvalidateRect(window_, nullptr, FALSE);
    if (selectionChanged_)
        selectionChanged_();
}

void LightMapView::MoveFocus(WPARAM key) {
    const auto& zones = map_.zones;
    const auto& from = zones[focus_];
    if (key == VK_LEFT || key == VK_RIGHT) {
        focus_ = key == VK_LEFT ? (focus_ ? focus_ - 1 : 0) : (std::min)(focus_ + 1, zones.size() - 1);
        Changed();
        return;
    }
    const int step = key == VK_UP ? -1 : 1;
    const int columns = map_.columns;
    // Chassis zones are three wide boxes; compare by position across the whole width.
    const auto center = [&](const LightZone& z) {
        return z.device == LightDevice::Chassis ? (z.column + 0.5f) * columns / 3 : z.column + z.width / 2.0f;
    };
    size_t best = focus_;
    float distance = 1e9f;
    for (size_t i = 0; i < zones.size(); ++i)
        if (zones[i].row == from.row + step && std::abs(center(zones[i]) - center(from)) < distance) {
            distance = std::abs(center(zones[i]) - center(from));
            best = i;
        }
    focus_ = best;
    Changed();
}

std::optional<LightColor> LightMapView::ColorOf(const LightZone& zone) const {
    const auto found = colors_.find({ zone.device, zone.lights.front() });
    return found == colors_.end() ? std::nullopt : std::optional(found->second);
}

D2D1_RECT_F LightMapView::ZoneRect(const LightZone& zone, D2D1_SIZE_F size) const {
    const float columns = static_cast<float>(map_.columns), rows = static_cast<float>(map_.rows + 1);
    const float key = (std::min)({ (size.width - 2) / columns, (size.height - kSectionGap - 2) / rows, kMaxKey });
    const float cell = (std::min)((size.width - 2) / columns, key * 1.35f); // Keys may be wider than high.
    const float top = 1 + zone.row * key + (zone.device == LightDevice::Chassis ? kSectionGap : 0);
    const float width = zone.device == LightDevice::Chassis ? cell * columns / 3 : cell * zone.width;
    const float left = 1 + (zone.device == LightDevice::Chassis ? zone.column * width : zone.column * cell);
    return { left + kGap / 2, top + kGap / 2, left + width - kGap / 2, top + key - kGap / 2 };
}

LRESULT CALLBACK LightMapView::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* self = static_cast<LightMapView*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<LightMapView*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->Handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT LightMapView::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const HDC dc = BeginPaint(window_, &ps);
        HRESULT result = Draw();
        if (result == D2DERR_RECREATE_TARGET) {
            target_.Reset();
            result = Draw();
        }
        if (FAILED(result)) {
            target_.Reset();
            RECT client{};
            GetClientRect(window_, &client);
            FillRect(dc, &client, GetSysColorBrush(COLOR_WINDOW));
            DrawTextW(dc, L"The lighting map could not be drawn.", -1, &client, DT_WORDBREAK);
        }
        EndPaint(window_, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (target_ && FAILED(target_->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)))))
            target_.Reset();
        return 0;
    case WM_DPICHANGED_AFTERPARENT:
        target_.Reset();
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
    case WM_KEYDOWN:
        if (map_.Empty())
            break;
        if (wParam == VK_SPACE) {
            if (!(lParam & (1 << 30))) // Not a repeat.
                Toggle(focus_);
            return 0;
        }
        if (wParam == VK_LEFT || wParam == VK_RIGHT || wParam == VK_UP || wParam == VK_DOWN) {
            MoveFocus(wParam);
            return 0;
        }
        break;
    case WM_LBUTTONDOWN: {
        ::SetFocus(window_);
        RECT client{};
        GetClientRect(window_, &client);
        const float scale = 96.0f / GetDpiForWindow(window_);
        const float x = GET_X_LPARAM(lParam) * scale, y = GET_Y_LPARAM(lParam) * scale;
        for (size_t i = 0; i < map_.zones.size(); ++i) {
            const auto r = ZoneRect(map_.zones[i], { client.right * scale, client.bottom * scale });
            if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) {
                focus_ = i;
                Toggle(i);
                break;
            }
        }
        return 0;
    }
    case WM_NCDESTROY: {
        const HWND window = window_;
        target_.Reset();
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        window_ = nullptr;
        return DefWindowProcW(window, message, wParam, lParam);
    }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

HRESULT LightMapView::Draw() {
    HRESULT result = S_OK;
    if (!target_) {
        RECT client{};
        GetClientRect(window_, &client);
        const float dpi = static_cast<float>(GetDpiForWindow(window_));
        result = factories_.d2d->CreateHwndRenderTarget(
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), dpi, dpi),
            D2D1::HwndRenderTargetProperties(window_, D2D1::SizeU(client.right, client.bottom)), &target_);
    }
    ComPtr<ID2D1SolidColorBrush> brush;
    if (SUCCEEDED(result))
        result = target_->CreateSolidColorBrush(ToD2D(0), &brush);
    if (FAILED(result))
        return result;

    const D2D1_SIZE_F size = target_->GetSize();
    ComPtr<IDWriteTextFormat> format;
    float fontSize = 12;
    if (!map_.Empty()) {
        const auto key = ZoneRect(map_.zones.front(), size); // A key of normal width.
        fontSize = std::clamp((std::min)((key.bottom - key.top) * 0.42f, (key.right - key.left) * 0.34f), 8.0f, 14.0f);
    }
    result = factories_.dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, fontSize, L"", &format);
    if (FAILED(result))
        return result;
    format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    const COLORREF text = GetSysColor(COLOR_WINDOWTEXT), highlight = GetSysColor(COLOR_HIGHLIGHT);
    const bool focused = GetFocus() == window_;
    target_->BeginDraw();
    target_->Clear(ToD2D(GetSysColor(COLOR_WINDOW)));
    for (size_t i = 0; i < map_.zones.size(); ++i) {
        const auto& zone = map_.zones[i];
        const D2D1_RECT_F r = ZoneRect(zone, size);
        const auto color = ColorOf(zone);
        const COLORREF fill = color ? RGB(color->r, color->g, color->b) : GetSysColor(COLOR_BTNFACE);
        const auto box = D2D1::RoundedRect(r, 3, 3);
        brush->SetColor(ToD2D(fill));
        target_->FillRoundedRectangle(box, brush.Get());
        // Selection: a thick border, inset so it stays visible on any color.
        const float border = selected_[i] ? 3.0f : 1.0f;
        brush->SetColor(ToD2D(selected_[i] ? highlight : GetSysColor(COLOR_GRAYTEXT)));
        const float inset = border / 2;
        target_->DrawRoundedRectangle(D2D1::RoundedRect({ r.left + inset, r.top + inset, r.right - inset, r.bottom - inset }, 3, 3), brush.Get(), border);
        if (selected_[i]) { // A second line keeps the border visible when the light has the highlight color.
            brush->SetColor(ToD2D(GetSysColor(COLOR_WINDOW)));
            target_->DrawRoundedRectangle(D2D1::RoundedRect({ r.left + 3.75f, r.top + 3.75f, r.right - 3.75f, r.bottom - 3.75f }, 2, 2), brush.Get(), 1.5f);
        }
        const double luminance = color ? 0.299 * color->r + 0.587 * color->g + 0.114 * color->b : 0;
        const COLORREF label = color ? (luminance > 140 ? RGB(0, 0, 0) : RGB(255, 255, 255)) : GetSysColor(COLOR_BTNTEXT);
        if (focused && i == focus_) {
            brush->SetColor(ToD2D(label));
            target_->DrawRectangle({ r.left + 5.5f, r.top + 5.5f, r.right - 5.5f, r.bottom - 5.5f }, brush.Get(), 1.0f);
        }
        std::wstring name = KeyLabel(zone.name);
        if (zone.device == LightDevice::Chassis)
            if (const auto effect = zoneEffects_.find(zone.lights.front()); effect != zoneEffects_.end())
                name += std::format(L" ({})", EffectName(effect->second.type));
        brush->SetColor(ToD2D(label));
        target_->DrawTextW(name.c_str(), static_cast<UINT32>(name.size()), format.Get(), r, brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    if (map_.Empty()) {
        constexpr std::wstring_view kMissing = L"The light map is missing from this build.";
        brush->SetColor(ToD2D(text));
        target_->DrawTextW(kMissing.data(), static_cast<UINT32>(kMissing.size()), format.Get(), { 0, 0, size.width, 30 }, brush.Get());
    }
    return target_->EndDraw();
}
