#include "app/AppDraw.h"
#include "app/AppUtilities.h"
#include "obs/IRecorderEngine.h"
#include <gdiplus.h>
#include <commctrl.h>
#include <algorithm>
#include <sstream>
namespace
{
HWND gHoveredHelpIcon = nullptr;
const wchar_t *GetHelpTooltipTextForControl(const AppContext *ctx, HWND control)
{
    if (!ctx || !control)
    {
        return nullptr;
    }
    if (control == ctx->configuration.outputStatus && ctx->configuration.outputFolderWillBeCreatedOnRecordStart)
    {
        return L"Folder does not exist but will be created upon recording start.";
    }
    if (control == ctx->configuration.postRunDelayHelpIcon)
    {
        return L"After your keystone ends, Bean keeps recording for this many seconds to capture wrap-up moments.";
    }
    if (control == ctx->configuration.presetHelpIcon)
    {
        static thread_local std::wstring presetTooltip;
        std::wostringstream tooltip;
        tooltip << L"Technical details:\n"
                << L"Ultra = " << bean::obs::ResolveConstantQualityValueForPreset("ultra") << L" (CQP/CRF/ICQ)\n"
                << L"High = " << bean::obs::ResolveConstantQualityValueForPreset("high") << L" (CQP/CRF/ICQ)\n"
                << L"Medium = " << bean::obs::ResolveConstantQualityValueForPreset("medium") << L" (CQP/CRF/ICQ)\n"
                << L"Low = " << bean::obs::ResolveConstantQualityValueForPreset("low") << L" (CQP/CRF/ICQ)\n"
                << L"Minimum = " << bean::obs::ResolveConstantQualityValueForPreset("minimum") << L" (CQP/CRF/ICQ)\n\n"
                << L"x264 preset: Ultra = medium, High/Medium = veryfast, Low/Minimum = superfast.";
        presetTooltip = tooltip.str();
        return presetTooltip.c_str();
    }
    if (control == ctx->advancedLoggingHelpIcon)
    {
        return L"If changed in-game, Bean can only detect the change after /reload, relog, or closing WoW.";
    }
    if (control == ctx->diskSpaceHelpIcon)
    {
        static thread_local std::wstring diskSpaceTooltip;
        std::wostringstream tooltip;
        tooltip << L"Bean estimates how much disk a typical 35-minute recording uses at your current quality and "
                   L"resolution, "
                << L"then warns when the recordings drive has less than three times that amount free.";
        if (ctx->diskSpaceEstimatedRecordingBytes > 0)
        {
            tooltip << L"\n\nCurrent estimate: " << FormatBytes(ctx->diskSpaceEstimatedRecordingBytes)
                    << L" per recording.\nWarning below: " << FormatBytes(ctx->diskSpaceWarningThresholdBytes)
                    << L" free.";
        }
        diskSpaceTooltip = tooltip.str();
        return diskSpaceTooltip.c_str();
    }
    return nullptr;
}

void ShowConfigurationTooltip(AppContext *ctx, HWND anchor, const wchar_t *text)
{
    if (!ctx || !anchor || !text || !ctx->configuration.configurationTooltip ||
        !IsWindow(ctx->configuration.configurationTooltip))
    {
        return;
    }
    HWND tooltipParent = GetParent(ctx->configuration.configurationTooltip);
    if (!tooltipParent)
    {
        return;
    }

    SetWindowTextW(ctx->configuration.configurationTooltip, text);
    HDC dc = GetDC(ctx->configuration.configurationTooltip);
    if (!dc)
    {
        return;
    }

    HGDIOBJ oldFont = nullptr;
    if (gTheme.uiFont)
    {
        oldFont = SelectObject(dc, gTheme.uiFont);
    }
    RECT textRect{0, 0, 320, 0};
    DrawTextW(dc, text, -1, &textRect, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    if (oldFont)
    {
        SelectObject(dc, oldFont);
    }
    ReleaseDC(ctx->configuration.configurationTooltip, dc);

    RECT anchorRect{};
    if (!GetWindowRect(anchor, &anchorRect))
    {
        return;
    }
    MapWindowPoints(HWND_DESKTOP, tooltipParent, reinterpret_cast<POINT *>(&anchorRect), 2);
    const int width = (std::max)(180, static_cast<int>(textRect.right - textRect.left) + 20);
    const int height = (std::max)(32, static_cast<int>(textRect.bottom - textRect.top) + 14);
    RECT panelRect{};
    GetClientRect(tooltipParent, &panelRect);
    int x = anchorRect.right + 10;
    if (x + width > panelRect.right - 6)
    {
        x = anchorRect.left - width - 10;
    }
    x = (std::max)(6, x);
    const int y = anchor == ctx->configuration.outputStatus ? anchorRect.bottom + 6 : anchorRect.top - 2;
    SetWindowPos(ctx->configuration.configurationTooltip, HWND_TOP, x, y, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(ctx->configuration.configurationTooltip, nullptr, TRUE);
}

} // namespace
void DrawHelpIcon(const DRAWITEMSTRUCT *drawInfo)
{
    if (!drawInfo)
    {
        return;
    }
    RECT rc = drawInfo->rcItem;
    // Owner-draw controls do not have true alpha transparency. Repaint the
    // parent panel's gradient underneath the icon so the area outside the
    // circle still matches the current background.
    FillStyledButtonParentBackground(drawInfo->hDC, drawInfo->hwndItem, rc, nullptr);

    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0)
    {
        return;
    }

    const Gdiplus::REAL iconSize = static_cast<Gdiplus::REAL>((std::min)(width, height));
    const Gdiplus::REAL circleDiameter = iconSize - 2.5f;
    if (circleDiameter <= 0.0f)
    {
        return;
    }
    const Gdiplus::REAL centerX = static_cast<Gdiplus::REAL>(rc.left + width / 2.0f);
    const Gdiplus::REAL centerY = static_cast<Gdiplus::REAL>(rc.top + height / 2.0f);
    const Gdiplus::REAL circleLeft = centerX - circleDiameter / 2.0f;
    const Gdiplus::REAL circleTop = centerY - circleDiameter / 2.0f;

    if (EnsureUiDrawingGdiplus())
    {
        Gdiplus::Graphics graphics(drawInfo->hDC);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        graphics.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
        if (graphics.GetLastStatus() == Gdiplus::Ok)
        {
            const auto toGdiPlusColor = [](COLORREF color) {
                return Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color));
            };

            const Gdiplus::RectF circleRect(circleLeft, circleTop, circleDiameter, circleDiameter);
            Gdiplus::SolidBrush circleBrush(toGdiPlusColor(kThemeColors.controlTabBackground));
            Gdiplus::Pen borderPen(toGdiPlusColor(kThemeColors.controlHoverBorder), 1.25f);
            graphics.FillEllipse(&circleBrush, circleRect);
            graphics.DrawEllipse(&borderPen, circleRect);

            // A vector glyph keeps the question mark compact and centered at
            // this size, instead of allowing a font's descender to cross the
            // circle border.
            const Gdiplus::REAL scale = circleDiameter / 13.5f;
            Gdiplus::GraphicsPath questionPath;
            questionPath.StartFigure();
            questionPath.AddBezier(Gdiplus::PointF(centerX - 2.3f * scale, centerY - 2.0f * scale),
                                   Gdiplus::PointF(centerX - 2.3f * scale, centerY - 3.8f * scale),
                                   Gdiplus::PointF(centerX - 1.3f * scale, centerY - 4.6f * scale),
                                   Gdiplus::PointF(centerX, centerY - 4.6f * scale));
            questionPath.AddBezier(Gdiplus::PointF(centerX, centerY - 4.6f * scale),
                                   Gdiplus::PointF(centerX + 1.8f * scale, centerY - 4.6f * scale),
                                   Gdiplus::PointF(centerX + 2.6f * scale, centerY - 3.5f * scale),
                                   Gdiplus::PointF(centerX + 2.6f * scale, centerY - 2.0f * scale));
            questionPath.AddBezier(Gdiplus::PointF(centerX + 2.6f * scale, centerY - 2.0f * scale),
                                   Gdiplus::PointF(centerX + 2.6f * scale, centerY - 0.2f * scale),
                                   Gdiplus::PointF(centerX + 0.2f * scale, centerY),
                                   Gdiplus::PointF(centerX, centerY + 1.7f * scale));

            Gdiplus::Pen questionPen(toGdiPlusColor(kColorTooltipText), 1.65f);
            questionPen.SetStartCap(Gdiplus::LineCapRound);
            questionPen.SetEndCap(Gdiplus::LineCapRound);
            questionPen.SetLineJoin(Gdiplus::LineJoinRound);
            graphics.DrawPath(&questionPen, &questionPath);

            Gdiplus::SolidBrush dotBrush(toGdiPlusColor(kColorTooltipText));
            const Gdiplus::REAL dotDiameter = 1.8f * scale;
            graphics.FillEllipse(&dotBrush, centerX - dotDiameter / 2.0f, centerY + 4.0f * scale - dotDiameter / 2.0f,
                                 dotDiameter, dotDiameter);
            return;
        }
    }

    // GDI+ is available on supported Windows systems, but keep a safe
    // fallback for startup failures.
    const int diameter = (std::max)(10, (std::min)(14, (std::min)(width, height) - 2));
    const int left = rc.left + (width - diameter) / 2;
    const int top = rc.top + (height - diameter) / 2;
    const int right = left + diameter;
    const int bottom = top + diameter;
    HPEN borderPen = CreatePen(PS_SOLID, 1, kThemeColors.controlHoverBorder);
    HBRUSH fillBrush = CreateSolidBrush(kThemeColors.controlTabBackground);
    HGDIOBJ oldPen = borderPen ? SelectObject(drawInfo->hDC, borderPen) : nullptr;
    HGDIOBJ oldBrush = fillBrush ? SelectObject(drawInfo->hDC, fillBrush) : nullptr;
    Ellipse(drawInfo->hDC, left, top, right, bottom);
    if (oldBrush)
        SelectObject(drawInfo->hDC, oldBrush);
    if (oldPen)
        SelectObject(drawInfo->hDC, oldPen);
    if (fillBrush)
        DeleteObject(fillBrush);
    if (borderPen)
        DeleteObject(borderPen);

    RECT textRect{left, top, right, bottom};
    SetBkMode(drawInfo->hDC, TRANSPARENT);
    SetTextColor(drawInfo->hDC, kColorTooltipText);
    DrawTextW(drawInfo->hDC, L"?", 1, &textRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

void DrawConfigurationTooltip(const DRAWITEMSTRUCT *drawInfo)
{
    if (!drawInfo)
    {
        return;
    }
    RECT rc = drawInfo->rcItem;
    HBRUSH bgBrush = gTheme.tooltipBrush ? gTheme.tooltipBrush : reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    FillRect(drawInfo->hDC, &rc, bgBrush);
    HPEN borderPen = CreatePen(PS_SOLID, 1, kThemeColors.controlTabBorder);
    HGDIOBJ oldPen = borderPen ? SelectObject(drawInfo->hDC, borderPen) : nullptr;
    HGDIOBJ oldBrush = SelectObject(drawInfo->hDC, GetStockObject(HOLLOW_BRUSH));
    Rectangle(drawInfo->hDC, rc.left, rc.top, rc.right, rc.bottom);
    if (oldBrush)
        SelectObject(drawInfo->hDC, oldBrush);
    if (oldPen)
        SelectObject(drawInfo->hDC, oldPen);
    if (borderPen)
        DeleteObject(borderPen);
    wchar_t textBuffer[512] = {};
    GetWindowTextW(drawInfo->hwndItem, textBuffer, static_cast<int>(std::size(textBuffer)));
    RECT textRect = rc;
    textRect.left += 10;
    textRect.right -= 10;
    textRect.top += 7;
    textRect.bottom -= 7;
    SetBkMode(drawInfo->hDC, TRANSPARENT);
    SetTextColor(drawInfo->hDC, kColorTooltipText);
    if (gTheme.uiFont)
    {
        SelectObject(drawInfo->hDC, gTheme.uiFont);
    }
    DrawTextW(drawInfo->hDC, textBuffer, -1, &textRect, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
}

void HideConfigurationTooltip(AppContext *ctx)
{
    if (!ctx || !ctx->configuration.configurationTooltip || !IsWindow(ctx->configuration.configurationTooltip))
    {
        return;
    }
    ShowWindow(ctx->configuration.configurationTooltip, SW_HIDE);
}

LRESULT CALLBACK HoverTooltipSubclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR subclassId,
                                          DWORD_PTR refData)
{
    auto *ctx = reinterpret_cast<AppContext *>(refData);
    if (!ctx)
    {
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }
    const bool isTooltipCapableControl = hwnd == ctx->configuration.presetHelpIcon ||
                                         hwnd == ctx->configuration.postRunDelayHelpIcon ||
                                         hwnd == ctx->advancedLoggingHelpIcon || hwnd == ctx->diskSpaceHelpIcon ||
                                         hwnd == ctx->configuration.outputStatus;
    if (!isTooltipCapableControl)
    {
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

    switch (message)
    {
    case WM_MOUSEMOVE: {
        const bool isHelpIcon = hwnd == ctx->configuration.presetHelpIcon ||
                                hwnd == ctx->configuration.postRunDelayHelpIcon ||
                                hwnd == ctx->advancedLoggingHelpIcon || hwnd == ctx->diskSpaceHelpIcon;
        if (isHelpIcon && gHoveredHelpIcon != hwnd)
        {
            gHoveredHelpIcon = hwnd;
        }
        if (ctx->configuration.configurationTooltip && IsWindow(ctx->configuration.configurationTooltip))
        {
            if (const wchar_t *text = GetHelpTooltipTextForControl(ctx, hwnd))
            {
                ShowConfigurationTooltip(ctx, hwnd, text);
            }
            else
            {
                HideConfigurationTooltip(ctx);
            }
        }
        TRACKMOUSEEVENT track{};
        track.cbSize = sizeof(track);
        track.dwFlags = TME_LEAVE;
        track.hwndTrack = hwnd;
        TrackMouseEvent(&track);
        break;
    }
    case WM_MOUSELEAVE:
        if (gHoveredHelpIcon == hwnd)
        {
            gHoveredHelpIcon = nullptr;
        }
        HideConfigurationTooltip(ctx);
        break;
    case WM_NCDESTROY:
        if (hwnd == ctx->configuration.presetHelpIcon || hwnd == ctx->configuration.postRunDelayHelpIcon ||
            hwnd == ctx->advancedLoggingHelpIcon || hwnd == ctx->diskSpaceHelpIcon)
        {
            gHoveredHelpIcon = nullptr;
        }
        RemoveWindowSubclass(hwnd, HoverTooltipSubclassProc, subclassId);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

void ConfigureConfigurationTooltips(AppContext *ctx)
{
    if (!ctx || !ctx->mainWindow)
    {
        return;
    }
    ctx->configuration.configurationTooltip =
        CreateWindowExW(0, L"STATIC", nullptr, WS_CHILD | SS_OWNERDRAW, CW_USEDEFAULT, CW_USEDEFAULT, 260, 44,
                        ctx->mainWindow, reinterpret_cast<HMENU>(IDC_CONFIGURATION_TOOLTIP), nullptr, nullptr);
    if (!ctx->configuration.configurationTooltip)
    {
        return;
    }
    if (gTheme.uiFont)
    {
        SendMessageW(ctx->configuration.configurationTooltip, WM_SETFONT, reinterpret_cast<WPARAM>(gTheme.uiFont),
                     TRUE);
    }
    ShowWindow(ctx->configuration.configurationTooltip, SW_HIDE);
}
