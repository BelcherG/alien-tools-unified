#include "Canvas.h"

#include <format>

#include "Log.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kCanvasClass[] = L"AlienToolsUnified.Canvas";
constexpr float kMarginX = 20.0f;
constexpr float kMarginY = 12.0f;
constexpr float kLineGap = 6.0f;
constexpr float kTileGap = 10.0f, kTileMinWidth = 160.0f, kTileHeight = 76.0f;

D2D1_COLOR_F ToD2D(COLORREF color) {
    return D2D1::ColorF(GetRValue(color) / 255.0f, GetGValue(color) / 255.0f, GetBValue(color) / 255.0f);
}

} // namespace

HRESULT GraphicsFactories::Create() {
    const HRESULT result = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.ReleaseAndGetAddressOf());
    if (FAILED(result))
        return result;
    return DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(dwrite.ReleaseAndGetAddressOf()));
}

Canvas::Canvas(const GraphicsFactories& factories, CanvasContent content, Colors colors)
    : factories_(factories), content_(std::move(content)), colors_(colors) {}

bool Canvas::RegisterWindowClass(HINSTANCE instance) {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kCanvasClass;
    return RegisterClassExW(&wc) != 0;
}

bool Canvas::Create(HWND parent) {
    // The window text repeats the drawn text so screen readers can read it.
    CreateWindowExW(0, kCanvasClass, PlainText().c_str(), WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0, parent, nullptr,
        reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(parent, GWLP_HINSTANCE)), this);
    return window_ != nullptr;
}

void Canvas::SetColors(Colors colors) {
    colors_ = colors;
    InvalidateRect(window_, nullptr, FALSE);
}

void Canvas::SetContent(CanvasContent content) {
    const std::wstring before = PlainText();
    content_ = std::move(content);
    const std::wstring after = PlainText();
    if (after == before)
        return;
    SetWindowTextW(window_, after.c_str());
    InvalidateRect(window_, nullptr, FALSE);
}

std::wstring Canvas::PlainText() const {
    std::wstring text;
    const auto add = [&](const std::wstring& line) { text += (text.empty() ? L"" : L"\r\n") + line; };
    for (const auto& line : content_.lines)
        add(line.text);
    for (const auto& tile : content_.tiles)
        add(tile.label + L": " + tile.value);
    for (const auto& line : content_.details)
        add(line.text);
    return text;
}

LRESULT CALLBACK Canvas::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* self = static_cast<Canvas*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<Canvas*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->Handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Canvas::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_PAINT:
        Paint();
        return 0;
    case WM_ERASEBKGND:
        return 1; // Paint covers the whole client area.
    case WM_DPICHANGED_AFTERPARENT:
        target_.Reset(); // Recreated with the new DPI.
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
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

HRESULT Canvas::EnsureTarget() {
    if (target_)
        return S_OK;
    const float dpi = static_cast<float>(GetDpiForWindow(window_));
    // Draws through GDI, because a window with a transparent color cannot be drawn to directly.
    const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), dpi, dpi);
    return factories_.d2d->CreateDCRenderTarget(&properties, target_.ReleaseAndGetAddressOf());
}

HRESULT Canvas::DrawTextIn(const std::wstring& text, float size, bool bold, D2D1_RECT_F area, ID2D1Brush* brush, float& height) {
    ComPtr<IDWriteTextFormat> format;
    ComPtr<IDWriteTextLayout> layout;
    DWRITE_TEXT_METRICS metrics{};
    HRESULT result = factories_.dwrite->CreateTextFormat(L"Segoe UI", nullptr,
        bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &format);
    if (SUCCEEDED(result))
        result = factories_.dwrite->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format.Get(),
            max(area.right - area.left, 1.0f), max(area.bottom - area.top, 1.0f), &layout);
    if (SUCCEEDED(result))
        result = layout->GetMetrics(&metrics);
    if (SUCCEEDED(result))
        target_->DrawTextLayout(D2D1::Point2F(area.left, area.top), layout.Get(), brush);
    height = metrics.height;
    return result;
}

HRESULT Canvas::Draw(HDC dc) {
    HRESULT result = EnsureTarget();
    RECT client{};
    GetClientRect(window_, &client);
    if (SUCCEEDED(result))
        result = target_->BindDC(dc, &client);
    if (FAILED(result))
        return result;

    ComPtr<ID2D1SolidColorBrush> brush, muted, tileFill, border;
    result = target_->CreateSolidColorBrush(ToD2D(colors_.text), &brush);
    if (SUCCEEDED(result))
        result = target_->CreateSolidColorBrush(ToD2D(colors_.muted), &muted);
    if (SUCCEEDED(result))
        result = target_->CreateSolidColorBrush(ToD2D(colors_.tile), &tileFill);
    if (SUCCEEDED(result))
        result = target_->CreateSolidColorBrush(ToD2D(colors_.border), &border);
    if (FAILED(result))
        return result;

    target_->BeginDraw();
    target_->Clear(ToD2D(colors_.background));
    const D2D1_SIZE_F size = target_->GetSize();
    const float right = max(size.width - kMarginX, kMarginX + 1.0f);
    float y = kMarginY;
    const auto drawLines = [&](const std::vector<TextLine>& lines) {
        for (const auto& line : lines) {
            float height = 0;
            if (SUCCEEDED(result))
                result = DrawTextIn(line.text, line.size, line.bold, { kMarginX, y, right, size.height }, line.bold ? brush.Get() : muted.Get(), height);
            y += height + kLineGap;
        }
    };

    drawLines(content_.lines);
    if (const int count = static_cast<int>(content_.tiles.size())) {
        const float width = right - kMarginX;
        const int columns = min(count, max(1, static_cast<int>((width + kTileGap) / (kTileMinWidth + kTileGap))));
        const float tileWidth = (width - kTileGap * (columns - 1)) / columns;
        y += kLineGap;
        for (int i = 0; i < count; ++i) {
            const auto& tile = content_.tiles[i];
            const float left = kMarginX + (i % columns) * (tileWidth + kTileGap);
            const float top = y + (i / columns) * (kTileHeight + kTileGap);
            const D2D1_RECT_F box{ left, top, left + tileWidth, top + kTileHeight };
            target_->FillRoundedRectangle(D2D1::RoundedRect(box, 8.0f, 8.0f), tileFill.Get());
            target_->DrawRoundedRectangle(D2D1::RoundedRect(box, 8.0f, 8.0f), border.Get());
            float height = 0;
            if (SUCCEEDED(result))
                result = DrawTextIn(tile.label, 13.0f, false, { left + 12, top + 9, box.right - 6, box.bottom }, muted.Get(), height);
            if (SUCCEEDED(result))
                result = DrawTextIn(tile.value, 26.0f, true, { left + 12, top + 30, box.right - 6, box.bottom }, brush.Get(), height);
        }
        y += ((count + columns - 1) / columns) * (kTileHeight + kTileGap) + kLineGap;
    }
    drawLines(content_.details);
    const HRESULT ended = target_->EndDraw();
    return FAILED(ended) ? ended : result;
}

void Canvas::Paint() {
    PAINTSTRUCT ps{};
    const HDC dc = BeginPaint(window_, &ps);
    HRESULT result = Draw(dc);
    if (result == D2DERR_RECREATE_TARGET) { // The display device was lost: retry once.
        target_.Reset();
        result = Draw(dc);
    }
    if (FAILED(result)) {
        target_.Reset();
        if (!failureLogged_) {
            failureLogged_ = true;
            Log::Error(std::format(L"Direct2D drawing failed (0x{:08X}); using basic text.", static_cast<unsigned>(result)));
        }
        PaintFallback(dc);
    }
    EndPaint(window_, &ps);
}

// Keeps the text, above all the Monitor Only status, visible without Direct2D.
void Canvas::PaintFallback(HDC dc) const {
    RECT client{};
    GetClientRect(window_, &client);
    const HBRUSH background = CreateSolidBrush(colors_.background);
    FillRect(dc, &client, background);
    DeleteObject(background);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, colors_.text);
    InflateRect(&client, -8, -8);
    DrawTextW(dc, PlainText().c_str(), -1, &client, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
}
