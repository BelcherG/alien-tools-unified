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

Canvas::Canvas(const GraphicsFactories& factories, std::vector<TextLine> lines, Colors colors)
    : factories_(factories), lines_(std::move(lines)), colors_(colors) {}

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

std::wstring Canvas::PlainText() const {
    std::wstring text;
    for (const auto& line : lines_) {
        if (!text.empty())
            text += L"\r\n";
        text += line.text;
    }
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
    case WM_SIZE:
        if (target_ && FAILED(target_->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)))))
            target_.Reset();
        return 0;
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
    RECT client{};
    GetClientRect(window_, &client);
    const float dpi = static_cast<float>(GetDpiForWindow(window_));
    return factories_.d2d->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), dpi, dpi),
        D2D1::HwndRenderTargetProperties(window_, D2D1::SizeU(client.right, client.bottom)),
        target_.ReleaseAndGetAddressOf());
}

HRESULT Canvas::Draw() {
    HRESULT result = EnsureTarget();
    if (FAILED(result))
        return result;

    ComPtr<ID2D1SolidColorBrush> brush;
    result = target_->CreateSolidColorBrush(ToD2D(colors_.text), &brush);
    if (FAILED(result))
        return result;

    target_->BeginDraw();
    target_->Clear(ToD2D(colors_.background));
    const D2D1_SIZE_F size = target_->GetSize();
    const float width = max(size.width - 2 * kMarginX, 1.0f);
    float y = kMarginY;
    for (const auto& line : lines_) {
        ComPtr<IDWriteTextFormat> format;
        ComPtr<IDWriteTextLayout> layout;
        DWRITE_TEXT_METRICS metrics{};
        result = factories_.dwrite->CreateTextFormat(L"Segoe UI", nullptr,
            line.bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, line.size, L"", &format);
        if (SUCCEEDED(result))
            result = factories_.dwrite->CreateTextLayout(line.text.c_str(), static_cast<UINT32>(line.text.size()),
                format.Get(), width, size.height, &layout);
        if (SUCCEEDED(result))
            result = layout->GetMetrics(&metrics);
        if (FAILED(result))
            break;
        target_->DrawTextLayout(D2D1::Point2F(kMarginX, y), layout.Get(), brush.Get());
        y += metrics.height + kLineGap;
    }
    const HRESULT ended = target_->EndDraw();
    return FAILED(ended) ? ended : result;
}

void Canvas::Paint() {
    PAINTSTRUCT ps{};
    const HDC dc = BeginPaint(window_, &ps);
    HRESULT result = Draw();
    if (result == D2DERR_RECREATE_TARGET) { // The display device was lost: retry once.
        target_.Reset();
        result = Draw();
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
