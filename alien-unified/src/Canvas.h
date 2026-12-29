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

// A labelled value, drawn in a bordered box.
struct Tile {
    std::wstring label;
    std::wstring value;
};

struct CanvasContent {
    std::vector<TextLine> lines;
    std::vector<Tile> tiles;      // Below the lines, in as many columns as fit.
    std::vector<TextLine> details; // Below the tiles.
};

// Child window that draws text and value tiles on a solid background with Direct2D.
// Sizes are in device-independent pixels, so content follows the monitor's DPI.
class Canvas {
public:
    struct Colors {
        COLORREF background;
        COLORREF text;  // Headings and values.
        COLORREF muted; // Everything else.
        COLORREF tile;
        COLORREF border;
    };

    Canvas(const GraphicsFactories& factories, CanvasContent content, Colors colors);
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    bool Create(HWND parent);
    HWND Window() const { return window_; }
    void SetColors(Colors colors);
    void SetContent(CanvasContent content);

    static bool RegisterWindowClass(HINSTANCE instance);

private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);

    void Paint();
    HRESULT Draw(HDC dc);
    HRESULT EnsureTarget();
    HRESULT DrawTextIn(const std::wstring& text, float size, bool bold, D2D1_RECT_F area, ID2D1Brush* brush, float& height);
    void PaintFallback(HDC dc) const;
    std::wstring PlainText() const;

    const GraphicsFactories& factories_;
    CanvasContent content_;
    Colors colors_;
    HWND window_ = nullptr;
    bool failureLogged_ = false;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> target_;
};
