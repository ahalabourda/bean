#pragma once
#include <windows.h>
void DrawCheckOrXGlyph(HDC dc, const RECT &bounds, bool valid);
void DrawWarningGlyph(HDC dc, const RECT &bounds);
void DrawStatusDot(HDC dc, const RECT &bounds, COLORREF color);
void DrawUpdateAlertGlyph(HDC dc, const RECT &bounds);
