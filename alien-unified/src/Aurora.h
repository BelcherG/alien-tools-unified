#pragma once
#include <windows.h>

#include <memory>

// The aurora behind the controls in dark mode, and the see-through card behind the open page.
//
// The pictures are made once; Windows' compositor (DirectComposition) draws them. They move in about 30 small steps a
// second: at the full rate of a 240 Hz display, the graphics card used about 8 W for it. While the application is not in
// focus, the aurora is taken out completely and nothing moves.
class Aurora {
public:
    explicit Aurora(HWND window);
    ~Aurora();
    Aurora(const Aurora&) = delete;
    Aurora& operator=(const Aurora&) = delete;

    void Show(bool background, bool aurora); // background: the card. Releases the graphics device when both are off.
    void Place(SIZE client, const RECT& card);
    bool OnTimer(UINT_PTR id); // Returns whether the timer was its own.

private:
    struct Scene;
    bool Build();
    void Update();
    void Move();

    HWND window_;
    std::unique_ptr<Scene> scene_;
    SIZE client_{};
    RECT card_{};
    bool background_ = false, aurora_ = false;
    bool failed_ = false; // Logged once; the window then has a plain background.
};
