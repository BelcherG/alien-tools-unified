#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <string>
#include <vector>

// Direct2D and DirectWrite factories shared by all canvases. UI thread only.
struct GraphicsFactories {
    Microsoft::WRL::ComPtr<ID2D1Factory> d2d;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite;

    HRESULT Create();
};

struct TextLine {
    std::wstring text;
    float size = 14.0f; // Device-independent pixels.
    bool bold = false;
};

// Child window that draws text on a solid background with Direct2D.
// Sizes are in device-independent pixels, so content follows the monitor's DPI.
class Canvas {
public:
    struct Colors {
        COLORREF background;
        COLORREF text;
    };

    Canvas(const GraphicsFactories& factories, std::vector<TextLine> lines, Colors colors);
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    bool Create(HWND parent);
    HWND Window() const { return window_; }
    void SetColors(Colors colors);

    static bool RegisterWindowClass(HINSTANCE instance);

private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);

    void Paint();
    HRESULT Draw();
    HRESULT EnsureTarget();
    void PaintFallback(HDC dc) const;
    std::wstring PlainText() const;

    const GraphicsFactories& factories_;
    std::vector<TextLine> lines_;
    Colors colors_;
    HWND window_ = nullptr;
    bool failureLogged_ = false;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> target_;
};
