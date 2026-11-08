#include "app/AppDraw.h"

#include "app/AppPrerequisites.h"
#include "app/AppRecordingHelpers.h"
#include "app/AppUtilities.h"
#include "obs/IRecorderEngine.h"

#include <commctrl.h>
#include <gdiplus.h>
#include <uxtheme.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <memory>
#include <sstream>
#include <unordered_map>
#include <utility>

#pragma comment(lib, "Gdiplus.lib")

VisualTheme gTheme;
void EnsureThemeResources()
{
    if (!gTheme.uiFont)
    {
        gTheme.uiFont = CreateFontW(-18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Segoe UI");
    }
    if (!gTheme.mutedHintFont)
    {
        gTheme.mutedHintFont =
            CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Segoe UI");
    }
    if (!gTheme.mutedItalicHintFont)
    {
        gTheme.mutedItalicHintFont =
            CreateFontW(-15, 0, 0, 0, FW_NORMAL, TRUE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Segoe UI");
    }
    if (!gTheme.statusIndicatorFont)
    {
        gTheme.statusIndicatorFont =
            CreateFontW(-17, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Segoe UI");
    }
    if (!gTheme.recordingsFont)
    {
        gTheme.recordingsFont =
            CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Segoe UI");
    }
    if (!gTheme.scissorsFont)
    {
        gTheme.scissorsFont =
            CreateFontW(-20, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Segoe UI Symbol");
    }
    if (!gTheme.headingFont)
    {
        gTheme.headingFont =
            CreateFontW(-27, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Segoe UI");
    }
    if (!gTheme.inputBrush)
    {
        gTheme.inputBrush = CreateSolidBrush(kColorInputBg);
    }
    if (!gTheme.youtubeInputBrush)
    {
        gTheme.youtubeInputBrush = CreateSolidBrush(kColorYouTubeInputBg);
    }
    if (!gTheme.buttonBrush)
    {
        gTheme.buttonBrush = CreateSolidBrush(kColorButtonBg);
    }
    if (!gTheme.panelSolidBrush)
    {
        gTheme.panelSolidBrush = CreateSolidBrush(kColorPanelBottom);
    }
    if (!gTheme.panelBorderBrush)
    {
        gTheme.panelBorderBrush = CreateSolidBrush(kColorPanelBorder);
    }
    if (!gTheme.tooltipBrush)
    {
        gTheme.tooltipBrush = CreateSolidBrush(kColorTooltipBg);
    }
    if (!gTheme.successPen)
    {
        gTheme.successPen = CreatePen(PS_SOLID, 2, kColorSuccess);
    }
    if (!gTheme.failurePen)
    {
        gTheme.failurePen = CreatePen(PS_SOLID, 2, kColorFailure);
    }
    if (!gTheme.listGridPen)
    {
        gTheme.listGridPen = CreatePen(PS_SOLID, 1, kColorListGrid);
    }
    if (!gTheme.mutedDotPen)
    {
        gTheme.mutedDotPen = CreatePen(PS_SOLID, 1, kThemeColors.mutedDot);
    }
    if (!gTheme.recordingDotPen)
    {
        gTheme.recordingDotPen = CreatePen(PS_SOLID, 1, kThemeColors.recordingDot);
    }
    if (!gTheme.successBrush)
    {
        gTheme.successBrush = CreateSolidBrush(kColorSuccess);
    }
    if (!gTheme.failureBrush)
    {
        gTheme.failureBrush = CreateSolidBrush(kColorFailure);
    }
    if (!gTheme.mutedDotBrush)
    {
        gTheme.mutedDotBrush = CreateSolidBrush(kThemeColors.controlTabBorder);
    }
    if (!gTheme.recordingDotBrush)
    {
        gTheme.recordingDotBrush = CreateSolidBrush(kThemeColors.recordingDot);
    }
}

void RebuildThemeColorResources()
{
    if (gTheme.inputBrush)
    {
        DeleteObject(gTheme.inputBrush);
        gTheme.inputBrush = nullptr;
    }
    if (gTheme.youtubeInputBrush)
    {
        DeleteObject(gTheme.youtubeInputBrush);
        gTheme.youtubeInputBrush = nullptr;
    }
    if (gTheme.buttonBrush)
    {
        DeleteObject(gTheme.buttonBrush);
        gTheme.buttonBrush = nullptr;
    }
    if (gTheme.panelSolidBrush)
    {
        DeleteObject(gTheme.panelSolidBrush);
        gTheme.panelSolidBrush = nullptr;
    }
    if (gTheme.panelBorderBrush)
    {
        DeleteObject(gTheme.panelBorderBrush);
        gTheme.panelBorderBrush = nullptr;
    }
    if (gTheme.tooltipBrush)
    {
        DeleteObject(gTheme.tooltipBrush);
        gTheme.tooltipBrush = nullptr;
    }
    if (gTheme.successPen)
    {
        DeleteObject(gTheme.successPen);
        gTheme.successPen = nullptr;
    }
    if (gTheme.failurePen)
    {
        DeleteObject(gTheme.failurePen);
        gTheme.failurePen = nullptr;
    }
    if (gTheme.listGridPen)
    {
        DeleteObject(gTheme.listGridPen);
        gTheme.listGridPen = nullptr;
    }
    if (gTheme.mutedDotPen)
    {
        DeleteObject(gTheme.mutedDotPen);
        gTheme.mutedDotPen = nullptr;
    }
    if (gTheme.recordingDotPen)
    {
        DeleteObject(gTheme.recordingDotPen);
        gTheme.recordingDotPen = nullptr;
    }
    if (gTheme.successBrush)
    {
        DeleteObject(gTheme.successBrush);
        gTheme.successBrush = nullptr;
    }
    if (gTheme.failureBrush)
    {
        DeleteObject(gTheme.failureBrush);
        gTheme.failureBrush = nullptr;
    }
    if (gTheme.mutedDotBrush)
    {
        DeleteObject(gTheme.mutedDotBrush);
        gTheme.mutedDotBrush = nullptr;
    }
    if (gTheme.recordingDotBrush)
    {
        DeleteObject(gTheme.recordingDotBrush);
        gTheme.recordingDotBrush = nullptr;
    }
    EnsureThemeResources();
}

void DestroyThemeResources()
{
    if (gTheme.uiFont)
    {
        DeleteObject(gTheme.uiFont);
        gTheme.uiFont = nullptr;
    }
    if (gTheme.mutedHintFont)
    {
        DeleteObject(gTheme.mutedHintFont);
        gTheme.mutedHintFont = nullptr;
    }
    if (gTheme.mutedItalicHintFont)
    {
        DeleteObject(gTheme.mutedItalicHintFont);
        gTheme.mutedItalicHintFont = nullptr;
    }
    if (gTheme.statusIndicatorFont)
    {
        DeleteObject(gTheme.statusIndicatorFont);
        gTheme.statusIndicatorFont = nullptr;
    }
    if (gTheme.recordingsFont)
    {
        DeleteObject(gTheme.recordingsFont);
        gTheme.recordingsFont = nullptr;
    }
    if (gTheme.scissorsFont)
    {
        DeleteObject(gTheme.scissorsFont);
        gTheme.scissorsFont = nullptr;
    }
    if (gTheme.headingFont)
    {
        DeleteObject(gTheme.headingFont);
        gTheme.headingFont = nullptr;
    }
    if (gTheme.inputBrush)
    {
        DeleteObject(gTheme.inputBrush);
        gTheme.inputBrush = nullptr;
    }
    if (gTheme.youtubeInputBrush)
    {
        DeleteObject(gTheme.youtubeInputBrush);
        gTheme.youtubeInputBrush = nullptr;
    }
    if (gTheme.buttonBrush)
    {
        DeleteObject(gTheme.buttonBrush);
        gTheme.buttonBrush = nullptr;
    }
    if (gTheme.panelSolidBrush)
    {
        DeleteObject(gTheme.panelSolidBrush);
        gTheme.panelSolidBrush = nullptr;
    }
    if (gTheme.panelBorderBrush)
    {
        DeleteObject(gTheme.panelBorderBrush);
        gTheme.panelBorderBrush = nullptr;
    }
    if (gTheme.tooltipBrush)
    {
        DeleteObject(gTheme.tooltipBrush);
        gTheme.tooltipBrush = nullptr;
    }
    if (gTheme.successPen)
    {
        DeleteObject(gTheme.successPen);
        gTheme.successPen = nullptr;
    }
    if (gTheme.failurePen)
    {
        DeleteObject(gTheme.failurePen);
        gTheme.failurePen = nullptr;
    }
    if (gTheme.listGridPen)
    {
        DeleteObject(gTheme.listGridPen);
        gTheme.listGridPen = nullptr;
    }
    if (gTheme.mutedDotPen)
    {
        DeleteObject(gTheme.mutedDotPen);
        gTheme.mutedDotPen = nullptr;
    }
    if (gTheme.recordingDotPen)
    {
        DeleteObject(gTheme.recordingDotPen);
        gTheme.recordingDotPen = nullptr;
    }
    if (gTheme.successBrush)
    {
        DeleteObject(gTheme.successBrush);
        gTheme.successBrush = nullptr;
    }
    if (gTheme.failureBrush)
    {
        DeleteObject(gTheme.failureBrush);
        gTheme.failureBrush = nullptr;
    }
    if (gTheme.mutedDotBrush)
    {
        DeleteObject(gTheme.mutedDotBrush);
        gTheme.mutedDotBrush = nullptr;
    }
    if (gTheme.recordingDotBrush)
    {
        DeleteObject(gTheme.recordingDotBrush);
        gTheme.recordingDotBrush = nullptr;
    }
}

struct AlertGdiplusLifetime
{
    ULONG_PTR token = 0;
    ~AlertGdiplusLifetime()
    {
        if (token)
            Gdiplus::GdiplusShutdown(token);
    }
} gAlertGdiplus;

bool EnsureUiDrawingGdiplus()
{
    if (gAlertGdiplus.token != 0)
    {
        return true;
    }
    Gdiplus::GdiplusStartupInput startupInput;
    return Gdiplus::GdiplusStartup(&gAlertGdiplus.token, &startupInput, nullptr) == Gdiplus::Ok;
}

COLORREF LerpColor(COLORREF a, COLORREF b, float t)
{
    t = (std::clamp)(t, 0.0f, 1.0f);
    const auto lerpChannel = [t](int from, int to) { return from + static_cast<int>((to - from) * t + 0.5f); };
    return RGB(lerpChannel(GetRValue(a), GetRValue(b)), lerpChannel(GetGValue(a), GetGValue(b)),
               lerpChannel(GetBValue(a), GetBValue(b)));
}

// Clears the square behind custom buttons using the same vertical gradient as the
// parent (window or panel), so the button background matches its surroundings.
void FillStyledButtonParentBackground(HDC hdc, HWND button, const RECT &buttonRc, HWND mainWindow)
{
    if (!hdc || !button)
    {
        return;
    }

    HWND parent = GetParent(button);
    RECT parentRc{};
    if (!parent || !GetClientRect(parent, &parentRc))
    {
        if (gTheme.panelSolidBrush)
        {
            FillRect(hdc, &buttonRc, gTheme.panelSolidBrush);
        }
        return;
    }

    const int parentHeight = parentRc.bottom - parentRc.top;
    if (parentHeight <= 0)
    {
        if (gTheme.panelSolidBrush)
        {
            FillRect(hdc, &buttonRc, gTheme.panelSolidBrush);
        }
        return;
    }

    POINT topLeft{buttonRc.left, buttonRc.top};
    MapWindowPoints(button, parent, &topLeft, 1);

    const bool isMainWindow = (mainWindow != nullptr && parent == mainWindow);
    const COLORREF topColor = isMainWindow ? kColorWindowTop : kColorPanelTop;
    const COLORREF bottomColor = isMainWindow ? kColorWindowBottom : kColorPanelBottom;

    const int savedDc = SaveDC(hdc);
    IntersectClipRect(hdc, buttonRc.left, buttonRc.top, buttonRc.right, buttonRc.bottom);

    const LONG gradientTop = buttonRc.top - topLeft.y;
    const LONG gradientBottom = gradientTop + parentHeight;
    TRIVERTEX vertices[2] = {
        {buttonRc.left, gradientTop, static_cast<COLOR16>(GetRValue(topColor) << 8),
         static_cast<COLOR16>(GetGValue(topColor) << 8), static_cast<COLOR16>(GetBValue(topColor) << 8), 0xFF00},
        {buttonRc.right, gradientBottom, static_cast<COLOR16>(GetRValue(bottomColor) << 8),
         static_cast<COLOR16>(GetGValue(bottomColor) << 8), static_cast<COLOR16>(GetBValue(bottomColor) << 8), 0xFF00},
    };
    GRADIENT_RECT gradientRect{0, 1};
    const BOOL filled = GradientFill(hdc, vertices, 2, &gradientRect, 1, GRADIENT_FILL_RECT_V);
    if (!filled)
    {
        const float t =
            static_cast<float>(topLeft.y + (buttonRc.bottom - buttonRc.top) / 2) / static_cast<float>(parentHeight);
        HBRUSH brush = CreateSolidBrush(LerpColor(topColor, bottomColor, t));
        if (brush)
        {
            FillRect(hdc, &buttonRc, brush);
            DeleteObject(brush);
        }
        else if (gTheme.panelSolidBrush)
        {
            FillRect(hdc, &buttonRc, gTheme.panelSolidBrush);
        }
    }

    RestoreDC(hdc, savedDc);
}
