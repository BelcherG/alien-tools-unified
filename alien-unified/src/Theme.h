#pragma once
#include <windows.h>
#include <d2d1.h>

// Colors and drawing of the standard Windows controls. Light mode and high contrast leave everything to Windows.
//
// In dark mode, the direct children of the main window are layered, and Back() is their transparent color: the aurora
// and the cards, which are drawn behind them, show through wherever a window paints that color.
namespace Theme {

void Initialize(ID2D1Factory* factory);
bool SetDark(bool wanted); // Never dark in high contrast. Returns whether the mode changed.
bool Dark();

COLORREF Back();
COLORREF Text();
COLORREF Muted();     // Less important text.
COLORREF Field();     // Tiles, keys, lists.
COLORREF Border();
COLORREF Accent();
HBRUSH BackBrush();

void ApplyToWindow(HWND top); // The main window with everything in it. Again after each change of mode.

// Messages that a window with controls has to answer: backgrounds, text colors and drawing. Returns whether it was handled.
bool Handle(HWND window, UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result);

void RoundBox(HDC dc, const RECT& area, COLORREF fill, COLORREF border, float radius, float width = 1.0f);
void ShowShield(HWND button); // The button asks for administrator rights.

} // namespace Theme
