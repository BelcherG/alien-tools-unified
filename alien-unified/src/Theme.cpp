#include "Theme.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

using Microsoft::WRL::ComPtr;

namespace Theme {
namespace {

constexpr COLORREF kBack = RGB(11, 15, 26), kText = RGB(233, 238, 248), kMuted = RGB(160, 171, 192), kField = RGB(27, 35, 54),
                   kBorder = RGB(82, 97, 132), kAccent = RGB(94, 234, 190), kButton = RGB(36, 46, 70), kButtonHot = RGB(50, 63, 95),
                   kButtonPressed = RGB(24, 31, 48), kSelected = RGB(22, 66, 74), kDisabledText = RGB(104, 114, 136), kDisabled = RGB(22, 28, 43);
constexpr wchar_t kShieldProperty[] = L"AlienToolsUnified.Shield";

bool g_dark = false;
ComPtr<ID2D1Factory> g_factory;
ComPtr<ID2D1DCRenderTarget> g_target;

bool HighContrast() {
    HIGHCONTRASTW info{ sizeof(info) };
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(info), &info, 0) && (info.dwFlags & HCF_HIGHCONTRASTON);
}

D2D1_COLOR_F ToD2D(COLORREF c) { return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f); }

bool IsClass(HWND window, const wchar_t* name) {
    wchar_t text[64]{};
    GetClassNameW(window, text, 64);
    return !_wcsicmp(text, name);
}

int Scale(HWND window, int value) { return MulDiv(value, static_cast<int>(GetDpiForWindow(window)), USER_DEFAULT_SCREEN_DPI); }

std::wstring TextOf(HWND window) {
    std::wstring text(256, L'\0');
    text.resize(GetWindowTextW(window, text.data(), 256));
    return text;
}

// Smooth shapes, in pixels. draw gets the target and a brush.
template <typename Draw> void Shapes(HDC dc, const RECT& area, Draw draw) {
    if (!g_target) {
        const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96);
        if (!g_factory || FAILED(g_factory->CreateDCRenderTarget(&properties, &g_target)))
            return;
    }
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(g_target->BindDC(dc, &area)) || FAILED(g_target->CreateSolidColorBrush(D2D1::ColorF(0), &brush)))
        return;
    g_target->BeginDraw();
    g_target->Clear(ToD2D(kBack));
    draw(g_target.Get(), brush.Get(), D2D1::SizeF(static_cast<float>(area.right - area.left), static_cast<float>(area.bottom - area.top)));
    if (g_target->EndDraw() == D2DERR_RECREATE_TARGET)
        g_target.Reset();
}

void DrawLabel(HDC dc, HWND control, RECT area, COLORREF color, UINT format, bool showPrefix) {
    const auto text = TextOf(control);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), -1, &area, format | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | (showPrefix ? 0 : DT_HIDEPREFIX));
}

LRESULT DrawButton(const NMCUSTOMDRAW& draw) {
    if (draw.dwDrawStage != CDDS_PREPAINT)
        return CDRF_DODEFAULT;
    const HWND button = draw.hdr.hwndFrom;
    const LONG_PTR style = GetWindowLongPtrW(button, GWL_STYLE);
    const auto type = style & BS_TYPEMASK;
    const bool disabled = !IsWindowEnabled(button), hot = draw.uItemState & CDIS_HOT, pressed = draw.uItemState & CDIS_SELECTED;
    const bool checked = SendMessageW(button, BM_GETCHECK, 0, 0) == BST_CHECKED, showPrefix = draw.uItemState & CDIS_SHOWKEYBOARDCUES;
    const bool focus = GetFocus() == button && !(SendMessageW(button, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
    RECT area{};
    GetClientRect(button, &area);
    const float unit = Scale(button, 96) / 96.0f;
    const COLORREF text = disabled ? kDisabledText : kText;

    if ((type == BS_CHECKBOX || type == BS_AUTOCHECKBOX) && !(style & BS_PUSHLIKE)) {
        const int box = Scale(button, 18);
        Shapes(draw.hdc, area, [&](ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, D2D1_SIZE_F size) {
            const float top = std::floor((size.height - box) / 2);
            const auto shape = D2D1::RoundedRect({ 1.5f, top + 0.5f, box + 0.5f, top + box - 0.5f }, 5 * unit, 5 * unit);
            brush->SetColor(ToD2D(checked ? disabled ? kBorder : kAccent : pressed ? kButtonPressed : hot ? kButtonHot : kField));
            target->FillRoundedRectangle(shape, brush);
            brush->SetColor(ToD2D(focus ? kText : checked && !disabled ? kAccent : kBorder));
            target->DrawRoundedRectangle(shape, brush, focus ? 2.0f : 1.0f);
            if (checked) {
                brush->SetColor(ToD2D(kBack));
                target->DrawLine({ 1 + box * 0.26f, top + box * 0.52f }, { 1 + box * 0.43f, top + box * 0.69f }, brush, 2 * unit);
                target->DrawLine({ 1 + box * 0.43f, top + box * 0.69f }, { 1 + box * 0.76f, top + box * 0.32f }, brush, 2 * unit);
            }
        });
        area.left += box + Scale(button, 9);
        DrawLabel(draw.hdc, button, area, text, DT_LEFT, showPrefix);
        return CDRF_SKIPDEFAULT;
    }

    const bool page = style & BS_PUSHLIKE; // Navigation: text on the left, the open page marked.
    Shapes(draw.hdc, area, [&](ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, D2D1_SIZE_F size) {
        const auto shape = D2D1::RoundedRect({ 1, 1, size.width - 1, size.height - 1 }, 8 * unit, 8 * unit);
        brush->SetColor(ToD2D(disabled ? kDisabled : page && checked ? kSelected : pressed ? kButtonPressed : hot ? kButtonHot : page ? kDisabled : kButton));
        target->FillRoundedRectangle(shape, brush);
        brush->SetColor(ToD2D(focus ? kText : page && checked ? RGB(48, 128, 124) : disabled || page ? kField : kBorder));
        target->DrawRoundedRectangle(shape, brush, focus ? 2.0f : 1.0f);
        if (page && checked) {
            brush->SetColor(ToD2D(kAccent));
            target->FillRoundedRectangle(D2D1::RoundedRect({ 7 * unit, size.height * 0.28f, 10 * unit, size.height * 0.72f }, 1.5f * unit, 1.5f * unit), brush);
        }
    });
    InflateRect(&area, -Scale(button, 6), 0);
    if (page)
        area.left += Scale(button, 14);
    if (GetPropW(button, kShieldProperty)) {
        const int size = Scale(button, 16);
        HICON shield = nullptr;
        if (SUCCEEDED(LoadIconWithScaleDown(nullptr, IDI_SHIELD, size, size, &shield))) {
            DrawIconEx(draw.hdc, area.left + Scale(button, 4), (area.bottom - size) / 2, shield, size, size, 0, nullptr, DI_NORMAL);
            DestroyIcon(shield);
        }
        area.left += size + Scale(button, 6);
    }
    DrawLabel(draw.hdc, button, area, text, page ? DT_LEFT : DT_CENTER, showPrefix);
    return CDRF_SKIPDEFAULT;
}

LRESULT DrawSlider(const NMCUSTOMDRAW& draw) {
    const HWND slider = draw.hdr.hwndFrom;
    if (draw.dwDrawStage == CDDS_PREPAINT)
        return CDRF_NOTIFYITEMDRAW;
    if (draw.dwDrawStage != CDDS_ITEMPREPAINT)
        return CDRF_DODEFAULT;
    const bool disabled = !IsWindowEnabled(slider);
    RECT thumb{};
    SendMessageW(slider, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
    if (draw.dwItemSpec == TBCD_CHANNEL) {
        RECT area = draw.rc;
        const int middle = (area.top + area.bottom) / 2, half = Scale(slider, 2);
        area.top = middle - half;
        area.bottom = middle + half;
        const float filled = static_cast<float>((thumb.left + thumb.right) / 2 - area.left);
        Shapes(draw.hdc, area, [&](ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, D2D1_SIZE_F size) {
            const float radius = size.height / 2;
            brush->SetColor(ToD2D(kBorder));
            target->FillRoundedRectangle(D2D1::RoundedRect({ 0, 0, size.width, size.height }, radius, radius), brush);
            brush->SetColor(ToD2D(disabled ? kBorder : kAccent));
            target->FillRoundedRectangle(D2D1::RoundedRect({ 0, 0, filled, size.height }, radius, radius), brush);
        });
        return CDRF_SKIPDEFAULT;
    }
    if (draw.dwItemSpec == TBCD_THUMB) {
        const int size = (std::min)(static_cast<int>(thumb.bottom - thumb.top), Scale(slider, 18));
        const int x = (thumb.left + thumb.right - size) / 2, y = (thumb.top + thumb.bottom - size) / 2;
        // No wider than the control's own thumb: it repaints only that when the thumb moves.
        const HRGN clip = CreateRectRgnIndirect(&thumb);
        const int saved = SaveDC(draw.hdc);
        ExtSelectClipRgn(draw.hdc, clip, RGN_AND);
        const RECT area{ thumb.left, y, thumb.right, y + size };
        const float line = static_cast<float>(size) / 2, half = static_cast<float>(Scale(slider, 2));
        Shapes(draw.hdc, area, [&](ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, D2D1_SIZE_F box) {
            const float center = static_cast<float>(x - area.left) + line, radius = (std::min)(line, box.width / 2) - 1;
            brush->SetColor(ToD2D(disabled ? kBorder : kAccent)); // The channel behind it.
            target->FillRectangle({ 0, line - half, center, line + half }, brush);
            brush->SetColor(ToD2D(kBorder));
            target->FillRectangle({ center, line - half, box.width, line + half }, brush);
            const auto shape = D2D1::RoundedRect({ center - radius, 1, center + radius, box.height - 1 }, radius, radius);
            brush->SetColor(ToD2D(disabled ? kDisabledText : kText));
            target->FillRoundedRectangle(shape, brush);
            brush->SetColor(ToD2D(GetFocus() == slider ? kAccent : kBack));
            target->DrawRoundedRectangle(shape, brush, 2.0f);
        });
        RestoreDC(draw.hdc, saved);
        DeleteObject(clip);
        return CDRF_SKIPDEFAULT;
    }
    return CDRF_SKIPDEFAULT; // Tick marks.
}

// Windows sends no drawing message for group boxes.
LRESULT CALLBACK GroupBox(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (g_dark && message == WM_ERASEBKGND)
        return 1;
    // The frame is under its controls, so it gets the clicks on their transparent spots. The main window finds the control.
    if (g_dark && message == WM_NCHITTEST)
        return HTCLIENT;
    if (g_dark && (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK)) {
        POINT at{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
        MapWindowPoints(window, GetParent(window), &at, 1);
        return SendMessageW(GetParent(window), WM_LBUTTONDOWN, wParam, MAKELPARAM(at.x, at.y));
    }
    if (g_dark && message == WM_PAINT) {
        PAINTSTRUCT ps{};
        const HDC dc = BeginPaint(window, &ps);
        RECT area{};
        GetClientRect(window, &area);
        const HGDIOBJ font = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(window, WM_GETFONT, 0, 0)));
        const auto text = TextOf(window);
        SIZE size{};
        GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
        Shapes(dc, area, [&](ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, D2D1_SIZE_F box) {
            const float radius = static_cast<float>(Scale(window, 8));
            brush->SetColor(ToD2D(kBorder));
            target->DrawRoundedRectangle(D2D1::RoundedRect({ 0.5f, size.cy / 2 + 0.5f, box.width - 0.5f, box.height - 0.5f }, radius, radius), brush);
        });
        RECT label{ Scale(window, 12), 0, Scale(window, 20) + size.cx, size.cy };
        FillRect(dc, &label, BackBrush());
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, kAccent);
        DrawTextW(dc, text.c_str(), -1, &label, DT_CENTER | DT_SINGLELINE);
        SelectObject(dc, font);
        EndPaint(window, &ps);
        return 0;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

// The closed drop-down list, in the colors of the other controls.
LRESULT CALLBACK Combo(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (!g_dark)
        return DefSubclassProc(window, message, wParam, lParam);
    if (message == WM_ERASEBKGND)
        return 1;
    if (message == WM_PAINT) {
        PAINTSTRUCT ps{};
        const HDC dc = BeginPaint(window, &ps);
        RECT area{};
        GetClientRect(window, &area);
        const bool focus = GetFocus() == window;
        const float unit = Scale(window, 96) / 96.0f;
        Shapes(dc, area, [&](ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, D2D1_SIZE_F size) {
            const auto shape = D2D1::RoundedRect({ 1, 1, size.width - 1, size.height - 1 }, 6 * unit, 6 * unit);
            brush->SetColor(ToD2D(kField));
            target->FillRoundedRectangle(shape, brush);
            brush->SetColor(ToD2D(focus ? kText : kBorder));
            target->DrawRoundedRectangle(shape, brush, focus ? 2.0f : 1.0f);
            const float x = size.width - 16 * unit, y = size.height / 2 - 2 * unit;
            brush->SetColor(ToD2D(kMuted));
            target->DrawLine({ x - 4 * unit, y }, { x, y + 4 * unit }, brush, 1.5f * unit);
            target->DrawLine({ x, y + 4 * unit }, { x + 4 * unit, y }, brush, 1.5f * unit);
        });
        const HGDIOBJ font = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(window, WM_GETFONT, 0, 0)));
        area.left += Scale(window, 10);
        area.right -= Scale(window, 28);
        const auto text = TextOf(window); // Of a list without a text field: the selected entry.
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, IsWindowEnabled(window) ? kText : kDisabledText);
        DrawTextW(dc, text.c_str(), -1, &area, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, font);
        EndPaint(window, &ps);
        return 0;
    }
    const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS || message == CB_SETCURSEL || message == WM_COMMAND || message == WM_LBUTTONDOWN
        || message == WM_LBUTTONUP || message == WM_KEYDOWN || message == WM_MOUSEWHEEL || message == WM_CAPTURECHANGED)
        InvalidateRect(window, nullptr, FALSE); // Windows can draw its own version directly after these.
    return result;
}

// The column titles ask their list, not the page, how to be drawn.
LRESULT CALLBACK List(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (g_dark && message == WM_NOTIFY && reinterpret_cast<NMHDR*>(lParam)->code == NM_CUSTOMDRAW
        && reinterpret_cast<NMHDR*>(lParam)->hwndFrom == ListView_GetHeader(window)) {
        const auto& draw = *reinterpret_cast<const NMCUSTOMDRAW*>(lParam);
        if (draw.dwDrawStage == CDDS_PREPAINT) {
            return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
        }
        if (draw.dwDrawStage == CDDS_POSTPAINT) { // The part after the last column.
            RECT area{}, last{};
            GetClientRect(draw.hdr.hwndFrom, &area);
            if (Header_GetItemRect(draw.hdr.hwndFrom, Header_GetItemCount(draw.hdr.hwndFrom) - 1, &last))
                area.left = last.right;
            SetDCBrushColor(draw.hdc, kButton);
            FillRect(draw.hdc, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            return CDRF_DODEFAULT;
        }
        if (draw.dwDrawStage == CDDS_ITEMPREPAINT) {
            wchar_t text[64]{};
            HDITEMW item{ HDI_TEXT };
            item.pszText = text;
            item.cchTextMax = 64;
            Header_GetItem(draw.hdr.hwndFrom, draw.dwItemSpec, &item);
            RECT area = draw.rc;
            SetDCBrushColor(draw.hdc, kButton);
            FillRect(draw.hdc, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            area.left += Scale(window, 6);
            SetBkMode(draw.hdc, TRANSPARENT);
            SetTextColor(draw.hdc, kMuted);
            DrawTextW(draw.hdc, text, -1, &area, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            return CDRF_SKIPDEFAULT;
        }
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

BOOL CALLBACK ApplyToControl(HWND control, LPARAM) {
    if (IsClass(control, WC_COMBOBOXW)) {
        SetWindowSubclass(control, Combo, 1, 0);
        SetWindowTheme(control, g_dark ? L"DarkMode_CFD" : nullptr, nullptr);
    } else if (IsClass(control, WC_EDITW)) {
        SetWindowTheme(control, g_dark ? L"DarkMode_Explorer" : nullptr, nullptr); // For the scroll bar.
        const auto style = GetWindowLongPtrW(control, GWL_EXSTYLE);
        SetWindowLongPtrW(control, GWL_EXSTYLE, g_dark ? style & ~WS_EX_CLIENTEDGE : style | WS_EX_CLIENTEDGE);
        SetWindowPos(control, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    } else if (IsClass(control, WC_LISTVIEWW)) {
        SetWindowSubclass(control, List, 1, 0);
        SetWindowTheme(control, g_dark ? L"DarkMode_Explorer" : nullptr, nullptr);
        ListView_SetBkColor(control, g_dark ? kField : GetSysColor(COLOR_WINDOW));
        ListView_SetTextBkColor(control, g_dark ? kField : GetSysColor(COLOR_WINDOW));
        ListView_SetTextColor(control, g_dark ? kText : GetSysColor(COLOR_WINDOWTEXT));
    } else if (IsClass(control, WC_BUTTONW) && (GetWindowLongPtrW(control, GWL_STYLE) & BS_TYPEMASK) == BS_GROUPBOX) {
        SetWindowSubclass(control, GroupBox, 1, 0);
    }
    return TRUE;
}

} // namespace

void Initialize(ID2D1Factory* factory) { g_factory = factory; }

bool SetDark(bool wanted) {
    const bool dark = wanted && !HighContrast();
    return std::exchange(g_dark, dark) != dark;
}

bool Dark() { return g_dark; }
COLORREF Back() { return g_dark ? kBack : GetSysColor(COLOR_WINDOW); }
COLORREF Text() { return g_dark ? kText : GetSysColor(COLOR_WINDOWTEXT); }
COLORREF Muted() { return g_dark ? kMuted : GetSysColor(COLOR_WINDOWTEXT); }
COLORREF Field() { return g_dark ? kField : GetSysColor(COLOR_BTNFACE); }
COLORREF Border() { return g_dark ? kBorder : GetSysColor(COLOR_GRAYTEXT); }
COLORREF Accent() { return g_dark ? kAccent : GetSysColor(COLOR_HIGHLIGHT); }
HBRUSH BackBrush() {
    static const HBRUSH dark = CreateSolidBrush(kBack);
    return g_dark ? dark : GetSysColorBrush(COLOR_WINDOW);
}

void ApplyToWindow(HWND top) {
    const BOOL dark = g_dark;
    DwmSetWindowAttribute(top, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    const COLORREF caption = g_dark ? kBack : DWMWA_COLOR_DEFAULT; // Windows 11; ignored before.
    DwmSetWindowAttribute(top, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    const HWND focus = GetFocus();
    for (HWND child = GetWindow(top, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        const auto style = GetWindowLongPtrW(child, GWL_EXSTYLE);
        if (g_dark == ((style & WS_EX_LAYERED) != 0))
            continue;
        // Windows shows nothing of a child that becomes layered while it is visible in a window that is not.
        const bool visible = GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE;
        if (visible)
            ShowWindow(child, SW_HIDE);
        SetWindowLongPtrW(child, GWL_EXSTYLE, g_dark ? style | WS_EX_LAYERED : style & ~WS_EX_LAYERED);
        if (g_dark)
            SetLayeredWindowAttributes(child, kBack, 255, LWA_COLORKEY);
        if (visible)
            ShowWindow(child, SW_SHOWNA);
    }
    if (focus && GetFocus() != focus && IsChild(top, focus))
        SetFocus(focus); // Hiding a control takes the focus from it.
    EnumChildWindows(top, ApplyToControl, 0);
    RedrawWindow(top, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

bool Handle(HWND window, UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result) {
    const HDC dc = reinterpret_cast<HDC>(wParam);
    switch (message) {
    case WM_ERASEBKGND: {
        RECT area{};
        GetClientRect(window, &area);
        FillRect(dc, &area, BackBrush());
        result = 1;
        return true;
    }
    case WM_CTLCOLORLISTBOX:
        if (!g_dark)
            return false;
        [[fallthrough]];
    case WM_CTLCOLORSTATIC: { // Also group boxes, radio buttons and read-only text fields.
        const bool field = g_dark && (message == WM_CTLCOLORLISTBOX || IsClass(reinterpret_cast<HWND>(lParam), WC_EDITW));
        static const HBRUSH fieldBrush = CreateSolidBrush(kField);
        SetTextColor(dc, Text());
        SetBkColor(dc, field ? kField : Back());
        result = reinterpret_cast<LRESULT>(field ? fieldBrush : BackBrush());
        return true;
    }
    case WM_HSCROLL:
        if (g_dark && lParam) // The colored part of the channel changes too.
            InvalidateRect(reinterpret_cast<HWND>(lParam), nullptr, FALSE);
        return false;
    case WM_NOTIFY: {
        const auto& draw = *reinterpret_cast<const NMCUSTOMDRAW*>(lParam);
        if (!g_dark || draw.hdr.code != NM_CUSTOMDRAW)
            return false;
        if (IsClass(draw.hdr.hwndFrom, WC_BUTTONW))
            result = DrawButton(draw);
        else if (IsClass(draw.hdr.hwndFrom, TRACKBAR_CLASSW))
            result = DrawSlider(draw);
        else
            return false;
        return true;
    }
    }
    return false;
}

void RoundBox(HDC dc, const RECT& area, COLORREF fill, COLORREF border, float radius, float width) {
    Shapes(dc, area, [&](ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, D2D1_SIZE_F size) {
        const auto shape = D2D1::RoundedRect({ width / 2, width / 2, size.width - width / 2, size.height - width / 2 }, radius, radius);
        brush->SetColor(ToD2D(fill));
        target->FillRoundedRectangle(shape, brush);
        brush->SetColor(ToD2D(border));
        target->DrawRoundedRectangle(shape, brush, width);
    });
}

void ShowShield(HWND button) {
    SendMessageW(button, BCM_SETSHIELD, 0, TRUE);
    SetPropW(button, kShieldProperty, reinterpret_cast<HANDLE>(1));
}

} // namespace Theme
