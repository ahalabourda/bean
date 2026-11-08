#include "app/ui/Glyphs.h"
#include "app/ui/ThemeResources.h"
#include <gdiplus.h>
#include <algorithm>
void DrawCheckOrXGlyph(HDC dc, const RECT &bounds, bool valid)
{
    if (!dc)
    {
        return;
    }
    EnsureThemeResources();

    if (EnsureUiDrawingGdiplus())
    {
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        graphics.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
        if (graphics.GetLastStatus() == Gdiplus::Ok)
        {
            const Gdiplus::Color glyphColor(255, GetRValue(valid ? kColorSuccess : kColorFailure),
                                            GetGValue(valid ? kColorSuccess : kColorFailure),
                                            GetBValue(valid ? kColorSuccess : kColorFailure));
            Gdiplus::Pen glyphPen(glyphColor, 2.0f);
            glyphPen.SetStartCap(Gdiplus::LineCapRound);
            glyphPen.SetEndCap(Gdiplus::LineCapRound);
            glyphPen.SetLineJoin(Gdiplus::LineJoinRound);

            const Gdiplus::REAL left = static_cast<Gdiplus::REAL>(bounds.left) + 1.5f;
            const Gdiplus::REAL top = static_cast<Gdiplus::REAL>(bounds.top) + 1.5f;
            const Gdiplus::REAL right = static_cast<Gdiplus::REAL>(bounds.right) - 1.5f;
            const Gdiplus::REAL bottom = static_cast<Gdiplus::REAL>(bounds.bottom) - 1.5f;
            const Gdiplus::REAL centerY = (top + bottom) / 2.0f;

            if (valid)
            {
                const Gdiplus::PointF points[] = {
                    {left, centerY},
                    {left + (right - left) * 0.34f, bottom - 0.5f},
                    {right, top + 0.5f},
                };
                graphics.DrawLines(&glyphPen, points, 3);
            }
            else
            {
                graphics.DrawLine(&glyphPen, left, top, right, bottom);
                graphics.DrawLine(&glyphPen, left, bottom, right, top);
            }
            return;
        }
    }

    HPEN pen = valid ? gTheme.successPen : gTheme.failurePen;
    HGDIOBJ oldPen = pen ? SelectObject(dc, pen) : nullptr;
    const int half = (bounds.right - bounds.left) / 2;
    if (valid)
    {
        MoveToEx(dc, bounds.left + 1, bounds.top + half, nullptr);
        LineTo(dc, bounds.left + half - 1, bounds.bottom - 1);
        LineTo(dc, bounds.right - 1, bounds.top + 1);
    }
    else
    {
        MoveToEx(dc, bounds.left, bounds.top, nullptr);
        LineTo(dc, bounds.right, bounds.bottom);
        MoveToEx(dc, bounds.left, bounds.bottom, nullptr);
        LineTo(dc, bounds.right, bounds.top);
    }
    if (oldPen)
    {
        SelectObject(dc, oldPen);
    }
}

void DrawWarningGlyph(HDC dc, const RECT &bounds)
{
    if (!dc)
    {
        return;
    }
    EnsureThemeResources();

    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    const Gdiplus::REAL iconSize = static_cast<Gdiplus::REAL>((std::min)(width, height));
    const Gdiplus::REAL circleDiameter = iconSize - 1.5f;
    if (circleDiameter <= 0.0f)
    {
        return;
    }
    const Gdiplus::REAL centerX = static_cast<Gdiplus::REAL>(bounds.left) + static_cast<Gdiplus::REAL>(width) / 2.0f;
    const Gdiplus::REAL centerY = static_cast<Gdiplus::REAL>(bounds.top) + static_cast<Gdiplus::REAL>(height) / 2.0f;
    const Gdiplus::REAL circleLeft = centerX - circleDiameter / 2.0f;
    const Gdiplus::REAL circleTop = centerY - circleDiameter / 2.0f;

    if (EnsureUiDrawingGdiplus())
    {
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        graphics.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
        if (graphics.GetLastStatus() == Gdiplus::Ok)
        {
            const Gdiplus::Color warningColor(255, GetRValue(kColorWarning), GetGValue(kColorWarning),
                                              GetBValue(kColorWarning));
            const Gdiplus::Color glyphColor(255, GetRValue(kColorWindowTop), GetGValue(kColorWindowTop),
                                            GetBValue(kColorWindowTop));
            Gdiplus::SolidBrush warningBrush(warningColor);
            const Gdiplus::RectF circleRect(circleLeft, circleTop, circleDiameter, circleDiameter);
            graphics.FillEllipse(&warningBrush, circleRect);

            const Gdiplus::REAL scale = circleDiameter / 13.5f;
            Gdiplus::Pen glyphPen(glyphColor, (std::max)(1.4f, 1.8f * scale));
            glyphPen.SetStartCap(Gdiplus::LineCapRound);
            glyphPen.SetEndCap(Gdiplus::LineCapRound);
            graphics.DrawLine(&glyphPen, centerX, centerY - 4.2f * scale, centerX, centerY + 1.4f * scale);
            Gdiplus::SolidBrush glyphBrush(glyphColor);
            const Gdiplus::REAL dotDiameter = (std::max)(1.4f, 1.7f * scale);
            graphics.FillEllipse(&glyphBrush, centerX - dotDiameter / 2.0f, centerY + 3.6f * scale - dotDiameter / 2.0f,
                                 dotDiameter, dotDiameter);
            return;
        }
    }

    HPEN pen = CreatePen(PS_SOLID, 2, kColorWarning);
    HBRUSH brush = CreateSolidBrush(kColorWarning);
    HGDIOBJ oldPen = pen ? SelectObject(dc, pen) : nullptr;
    HGDIOBJ oldBrush = brush ? SelectObject(dc, brush) : nullptr;
    Ellipse(dc, bounds.left, bounds.top, bounds.right, bounds.bottom);
    if (oldBrush)
    {
        SelectObject(dc, oldBrush);
    }
    if (oldPen)
    {
        SelectObject(dc, oldPen);
    }
    if (brush)
    {
        DeleteObject(brush);
    }
    if (pen)
    {
        DeleteObject(pen);
    }
}

void DrawStatusDot(HDC dc, const RECT &bounds, COLORREF color)
{
    if (!dc)
    {
        return;
    }

    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    if (width <= 0 || height <= 0)
    {
        return;
    }

    if (EnsureUiDrawingGdiplus())
    {
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        graphics.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
        if (graphics.GetLastStatus() == Gdiplus::Ok)
        {
            const Gdiplus::Color dotColor(255, GetRValue(color), GetGValue(color), GetBValue(color));
            Gdiplus::SolidBrush dotBrush(dotColor);
            const Gdiplus::REAL diameter = static_cast<Gdiplus::REAL>((std::min)(width, height)) - 1.0f;
            const Gdiplus::REAL left = static_cast<Gdiplus::REAL>(bounds.left) + 0.5f;
            const Gdiplus::REAL top = static_cast<Gdiplus::REAL>(bounds.top) + 0.5f;
            graphics.FillEllipse(&dotBrush, left, top, diameter, diameter);
            return;
        }
    }

    EnsureThemeResources();
    HBRUSH brush = CreateSolidBrush(color);
    HGDIOBJ oldBrush = brush ? SelectObject(dc, brush) : nullptr;
    const int diameter = (std::min)(width, height);
    const int left = bounds.left + (width - diameter) / 2;
    const int top = bounds.top + (height - diameter) / 2;
    Ellipse(dc, left, top, left + diameter, top + diameter);
    if (oldBrush)
    {
        SelectObject(dc, oldBrush);
    }
    if (brush)
    {
        DeleteObject(brush);
    }
}

void DrawUpdateAlertGlyph(HDC dc, const RECT &bounds)
{
    if (!dc)
    {
        return;
    }
    EnsureThemeResources();

    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    const Gdiplus::REAL iconSize = static_cast<Gdiplus::REAL>((std::min)(width, height));
    const Gdiplus::REAL circleDiameter = iconSize - 2.5f;
    if (circleDiameter <= 0.0f)
    {
        return;
    }
    const Gdiplus::REAL centerX = static_cast<Gdiplus::REAL>(bounds.left + width / 2.0f);
    const Gdiplus::REAL centerY = static_cast<Gdiplus::REAL>(bounds.top + height / 2.0f);
    const Gdiplus::REAL circleLeft = centerX - circleDiameter / 2.0f;
    const Gdiplus::REAL circleTop = centerY - circleDiameter / 2.0f;

    if (EnsureUiDrawingGdiplus())
    {
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        graphics.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);

        const Gdiplus::Color warningColor(255, GetRValue(kThemeColors.accent), GetGValue(kThemeColors.accent),
                                          GetBValue(kThemeColors.accent));
        const Gdiplus::Color glyphColor(255, GetRValue(kColorWindowTop), GetGValue(kColorWindowTop),
                                        GetBValue(kColorWindowTop));
        Gdiplus::SolidBrush warningBrush(warningColor);
        Gdiplus::Pen warningPen(warningColor, 1.25f);
        const Gdiplus::RectF circleRect(circleLeft, circleTop, circleDiameter, circleDiameter);
        graphics.FillEllipse(&warningBrush, circleRect);
        graphics.DrawEllipse(&warningPen, circleRect);

        const Gdiplus::REAL scale = circleDiameter / 13.5f;
        Gdiplus::Pen glyphPen(glyphColor, 2.2f);
        glyphPen.SetStartCap(Gdiplus::LineCapRound);
        glyphPen.SetEndCap(Gdiplus::LineCapRound);
        glyphPen.SetLineJoin(Gdiplus::LineJoinRound);
        graphics.DrawLine(&glyphPen, centerX, centerY - 4.5f * scale, centerX, centerY + 1.8f * scale);
        Gdiplus::SolidBrush glyphBrush(glyphColor);
        const Gdiplus::REAL dotDiameter = 1.8f * scale;
        graphics.FillEllipse(&glyphBrush, centerX - dotDiameter / 2.0f, centerY + 4.0f * scale - dotDiameter / 2.0f,
                             dotDiameter, dotDiameter);
        return;
    }

    const int diameter = (std::max)(1, (std::min)(width, height) - 2);
    const int left = bounds.left + (width - diameter) / 2;
    const int top = bounds.top + (height - diameter) / 2;
    const int right = left + diameter;
    const int bottom = top + diameter;
    HPEN borderPen = CreatePen(PS_SOLID, 1, kThemeColors.accent);
    HBRUSH fillBrush = CreateSolidBrush(kThemeColors.accent);
    HGDIOBJ oldPen = borderPen ? SelectObject(dc, borderPen) : nullptr;
    HGDIOBJ oldBrush = fillBrush ? SelectObject(dc, fillBrush) : nullptr;
    Ellipse(dc, left, top, right, bottom);
    if (oldBrush)
    {
        SelectObject(dc, oldBrush);
    }
    if (oldPen)
    {
        SelectObject(dc, oldPen);
    }
    if (fillBrush)
    {
        DeleteObject(fillBrush);
    }
    if (borderPen)
    {
        DeleteObject(borderPen);
    }

    const int centerXInt = (left + right) / 2;
    HPEN exclamationPen = CreatePen(PS_SOLID, 2, kColorWindowTop);
    HGDIOBJ oldExclamationPen = exclamationPen ? SelectObject(dc, exclamationPen) : nullptr;
    MoveToEx(dc, centerXInt, top + 3, nullptr);
    LineTo(dc, centerXInt, bottom - 5);
    if (oldExclamationPen)
    {
        SelectObject(dc, oldExclamationPen);
    }
    if (exclamationPen)
    {
        DeleteObject(exclamationPen);
    }
    HBRUSH dotBrush = CreateSolidBrush(kColorWindowTop);
    HGDIOBJ oldDotBrush = dotBrush ? SelectObject(dc, dotBrush) : nullptr;
    Ellipse(dc, centerXInt - 1, bottom - 4, centerXInt + 2, bottom - 1);
    if (oldDotBrush)
    {
        SelectObject(dc, oldDotBrush);
    }
    if (dotBrush)
    {
        DeleteObject(dotBrush);
    }
}
