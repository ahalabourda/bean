#include "app/AppChatPreview.h"

#include "app/AppChatPrivacy.h"
#include "app/AppPlatformUi.h"
#include "app/AppUtilities.h"

#include <algorithm>
#include <chrono>
#include <gdiplus.h>
#include <memory>
#include <filesystem>

bool EnsureChatPreviewFrameBitmap(AppContext* ctx, HDC referenceDc, int width, int height)
{
    if (!ctx || !referenceDc || width <= 0 || height <= 0) {
        return false;
    }
    if (ctx->chatPrivacy.previewFrameBitmap
        && ctx->chatPrivacy.previewFrameWidth == width
        && ctx->chatPrivacy.previewFrameHeight == height) {
        return true;
    }

    if (ctx->chatPrivacy.previewFrameBitmap) {
        DeleteObject(ctx->chatPrivacy.previewFrameBitmap);
        ctx->chatPrivacy.previewFrameBitmap = nullptr;
    }
    ctx->chatPrivacy.previewFrameWidth = 0;
    ctx->chatPrivacy.previewFrameHeight = 0;
    ctx->chatPrivacy.previewFrameValid = false;

    ctx->chatPrivacy.previewFrameBitmap = CreateCompatibleBitmap(referenceDc, width, height);
    if (!ctx->chatPrivacy.previewFrameBitmap) {
        return false;
    }
    ctx->chatPrivacy.previewFrameWidth = width;
    ctx->chatPrivacy.previewFrameHeight = height;
    return true;
}

void DrawChatPrivacyPreview(const DRAWITEMSTRUCT* drawInfo, AppContext* ctx)
{
    if (!drawInfo || !ctx) {
        return;
    }

    RECT rc = drawInfo->rcItem;
    const int surfaceWidth = rc.right - rc.left;
    const int surfaceHeight = rc.bottom - rc.top;
    if (surfaceWidth <= 0 || surfaceHeight <= 0) {
        return;
    }

    HDC paintDc = drawInfo->hDC;
    HDC bufferedDc = CreateCompatibleDC(drawInfo->hDC);
    HBITMAP bufferedBitmap = nullptr;
    HGDIOBJ oldBufferedBitmap = nullptr;
    bool useBackBuffer = false;
    if (bufferedDc) {
        bufferedBitmap = CreateCompatibleBitmap(drawInfo->hDC, surfaceWidth, surfaceHeight);
        if (bufferedBitmap) {
            oldBufferedBitmap = SelectObject(bufferedDc, bufferedBitmap);
            // Keep existing absolute-coordinate drawing math intact.
            SetWindowOrgEx(bufferedDc, rc.left, rc.top, nullptr);
            paintDc = bufferedDc;
            useBackBuffer = true;
        }
    }
    auto presentAndCleanup = [&]() {
        if (useBackBuffer) {
            BitBlt(drawInfo->hDC, rc.left, rc.top, surfaceWidth, surfaceHeight, bufferedDc, rc.left, rc.top, SRCCOPY);
        }
        if (oldBufferedBitmap) {
            SelectObject(bufferedDc, oldBufferedBitmap);
        }
        if (bufferedBitmap) {
            DeleteObject(bufferedBitmap);
        }
        if (bufferedDc) {
            DeleteDC(bufferedDc);
        }
    };

    HBRUSH backgroundBrush = CreateSolidBrush(kColorInputBg);
    if (backgroundBrush) {
        FillRect(paintDc, &rc, backgroundBrush);
        DeleteObject(backgroundBrush);
    }

    HPEN borderPen = CreatePen(PS_SOLID, 1, kColorInputBorder);
    HGDIOBJ oldPen = nullptr;
    HGDIOBJ oldBrush = nullptr;
    if (borderPen) {
        oldPen = SelectObject(paintDc, borderPen);
    }
    oldBrush = SelectObject(paintDc, GetStockObject(NULL_BRUSH));
    Rectangle(paintDc, rc.left, rc.top, rc.right, rc.bottom);
    if (oldBrush) {
        SelectObject(paintDc, oldBrush);
    }
    if (oldPen) {
        SelectObject(paintDc, oldPen);
    }
    if (borderPen) {
        DeleteObject(borderPen);
    }

    RECT content = rc;
    InflateRect(&content, -8, -8);
    const int contentWidth = content.right - content.left;
    const int contentHeight = content.bottom - content.top;
    if (contentWidth <= 0 || contentHeight <= 0) {
        presentAndCleanup();
        return;
    }

    const bool previewPausedDuringRecording = ctx->isRecording;
    if (previewPausedDuringRecording) {
        if (ctx->chatPrivacy.previewFrameBitmap) {
            DeleteObject(ctx->chatPrivacy.previewFrameBitmap);
            ctx->chatPrivacy.previewFrameBitmap = nullptr;
        }
        ctx->chatPrivacy.previewFrameWidth = 0;
        ctx->chatPrivacy.previewFrameHeight = 0;
        ctx->chatPrivacy.previewFrameValid = false;
        ctx->chatPrivacy.previewLastCaptureAt.reset();
    }

    int sourceWidth = ctx->chatPrivacy.previewSourceWidth > 0 ? ctx->chatPrivacy.previewSourceWidth : 1920;
    int sourceHeight = ctx->chatPrivacy.previewSourceHeight > 0 ? ctx->chatPrivacy.previewSourceHeight : 1080;
    if (!previewPausedDuringRecording) {
        if (const WowWindowUiInfo wow = FindWowWindowForUi(); wow.window) {
            RECT wowRect{};
            if (GetClientRect(wow.window, &wowRect)) {
                const int wowWidth = static_cast<int>(wowRect.right - wowRect.left);
                const int wowHeight = static_cast<int>(wowRect.bottom - wowRect.top);
                sourceWidth = (std::max)(1, wowWidth);
                sourceHeight = (std::max)(1, wowHeight);
                ctx->chatPrivacy.previewSourceWidth = sourceWidth;
                ctx->chatPrivacy.previewSourceHeight = sourceHeight;
            }

            const int safeSourceWidth = (std::max)(1, sourceWidth);
            const int safeSourceHeight = (std::max)(1, sourceHeight);
            int previewWidth = contentWidth;
            int previewHeight = (std::max)(1, static_cast<int>((static_cast<long long>(previewWidth) * safeSourceHeight) / safeSourceWidth));
            if (previewHeight > contentHeight) {
                previewHeight = contentHeight;
                previewWidth = (std::max)(1, static_cast<int>((static_cast<long long>(previewHeight) * safeSourceWidth) / safeSourceHeight));
            }
            RECT previewRect{
                content.left + (contentWidth - previewWidth) / 2,
                content.top + (contentHeight - previewHeight) / 2,
                content.left + (contentWidth - previewWidth) / 2 + previewWidth,
                content.top + (contentHeight - previewHeight) / 2 + previewHeight};

            const auto now = std::chrono::steady_clock::now();
            const bool shouldCapture = !ctx->chatPrivacy.previewFrameValid
                || !ctx->chatPrivacy.previewLastCaptureAt.has_value()
                || (now - *ctx->chatPrivacy.previewLastCaptureAt) >= kChatPreviewCaptureInterval;
            if (shouldCapture && !IsIconic(wow.window)
                && EnsureChatPreviewFrameBitmap(ctx, paintDc, previewWidth, previewHeight)) {
                HDC frameDc = CreateCompatibleDC(paintDc);
                HGDIOBJ oldBitmap = nullptr;
                if (frameDc) {
                    oldBitmap = SelectObject(frameDc, ctx->chatPrivacy.previewFrameBitmap);
                    HDC scratchDc = CreateCompatibleDC(paintDc);
                    HBITMAP scratchBitmap = nullptr;
                    HGDIOBJ oldScratchBitmap = nullptr;
                    if (scratchDc) {
                        scratchBitmap = CreateCompatibleBitmap(paintDc, sourceWidth, sourceHeight);
                        if (scratchBitmap) {
                            oldScratchBitmap = SelectObject(scratchDc, scratchBitmap);
                            constexpr UINT kPrintWindowRenderFullContent = 0x00000002;
                            const BOOL printed = PrintWindow(wow.window, scratchDc, PW_CLIENTONLY | kPrintWindowRenderFullContent);
                            if (printed) {
                                SetStretchBltMode(frameDc, COLORONCOLOR);
                                const BOOL copied = StretchBlt(
                                    frameDc,
                                    0,
                                    0,
                                    previewWidth,
                                    previewHeight,
                                    scratchDc,
                                    0,
                                    0,
                                    sourceWidth,
                                    sourceHeight,
                                    SRCCOPY);
                                if (copied) {
                                    ctx->chatPrivacy.previewFrameValid = true;
                                    ctx->chatPrivacy.previewLastCaptureAt = now;
                                }
                            }
                        }
                    }
                    if (oldScratchBitmap) {
                        SelectObject(scratchDc, oldScratchBitmap);
                    }
                    if (scratchBitmap) {
                        DeleteObject(scratchBitmap);
                    }
                    if (scratchDc) {
                        DeleteDC(scratchDc);
                    }
                }
                if (oldBitmap) {
                    SelectObject(frameDc, oldBitmap);
                }
                if (frameDc) {
                    DeleteDC(frameDc);
                }
            }
        }
    }

    bool drewPreview = false;
    const int safeSourceWidth = (std::max)(1, sourceWidth);
    const int safeSourceHeight = (std::max)(1, sourceHeight);
    int previewWidth = contentWidth;
    int previewHeight = (std::max)(1, static_cast<int>((static_cast<long long>(previewWidth) * safeSourceHeight) / safeSourceWidth));
    if (previewHeight > contentHeight) {
        previewHeight = contentHeight;
        previewWidth = (std::max)(1, static_cast<int>((static_cast<long long>(previewHeight) * safeSourceWidth) / safeSourceHeight));
    }
    RECT previewRect{
        content.left + (contentWidth - previewWidth) / 2,
        content.top + (contentHeight - previewHeight) / 2,
        content.left + (contentWidth - previewWidth) / 2 + previewWidth,
        content.top + (contentHeight - previewHeight) / 2 + previewHeight};

    if (previewPausedDuringRecording) {
        HBRUSH pausedBrush = CreateSolidBrush(kThemeColors.controlDisabledBackground);
        if (pausedBrush) {
            FillRect(paintDc, &previewRect, pausedBrush);
            DeleteObject(pausedBrush);
        }
        SetBkMode(paintDc, TRANSPARENT);
        SetTextColor(paintDc, kColorTextMuted);
        DrawTextW(paintDc, L"Preview paused during recording", -1, &previewRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        presentAndCleanup();
        return;
    }

    if (ctx->chatPrivacy.previewFrameValid && ctx->chatPrivacy.previewFrameBitmap) {
        HDC frameDc = CreateCompatibleDC(paintDc);
        HGDIOBJ oldBitmap = nullptr;
        if (frameDc) {
            oldBitmap = SelectObject(frameDc, ctx->chatPrivacy.previewFrameBitmap);
            drewPreview = (BitBlt(
                paintDc,
                previewRect.left,
                previewRect.top,
                previewWidth,
                previewHeight,
                frameDc,
                0,
                0,
                SRCCOPY) != 0);
        }
        if (oldBitmap) {
            SelectObject(frameDc, oldBitmap);
        }
        if (frameDc) {
            DeleteDC(frameDc);
        }
    }

    if (!drewPreview) {
        HBRUSH fallbackBrush = CreateSolidBrush(kThemeColors.controlDisabledBackground);
        if (fallbackBrush) {
            FillRect(paintDc, &previewRect, fallbackBrush);
            DeleteObject(fallbackBrush);
        }
        SetBkMode(paintDc, TRANSPARENT);
        SetTextColor(paintDc, kColorTextMuted);
        DrawTextW(paintDc, L"WoW preview unavailable", -1, &previewRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    const bool blockerEnabled = ctx->chatPrivacy.blockerEnabledCheck
        ? (SendMessageW(ctx->chatPrivacy.blockerEnabledCheck, BM_GETCHECK, 0, 0) == BST_CHECKED)
        : ctx->services.settings.chatBlockerEnabled;
    const int blockerWidth = (std::max)(0, ctx->chatPrivacy.blockerWidthEdit ? ReadIntControl(ctx->chatPrivacy.blockerWidthEdit, ctx->services.settings.chatBlockerWidth) : ctx->services.settings.chatBlockerWidth);
    const int blockerHeight = (std::max)(0, ctx->chatPrivacy.blockerHeightEdit ? ReadIntControl(ctx->chatPrivacy.blockerHeightEdit, ctx->services.settings.chatBlockerHeight) : ctx->services.settings.chatBlockerHeight);
    if (!blockerEnabled || blockerWidth <= 0 || blockerHeight <= 0) {
        presentAndCleanup();
        return;
    }

    const int scaledWidth = (std::max)(1, blockerWidth * previewWidth / safeSourceWidth);
    const int scaledHeight = (std::max)(1, blockerHeight * previewHeight / safeSourceHeight);
    int comboIndex = 0;
    if (ctx->chatPrivacy.blockerAnchorCombo) {
        comboIndex = static_cast<int>(SendMessageW(ctx->chatPrivacy.blockerAnchorCombo, CB_GETCURSEL, 0, 0));
    }
    const auto anchor = ChatBlockerAnchorFromComboIndex(comboIndex);

    RECT blockerRect{};
    switch (anchor) {
    case bean::core::AppSettings::ChatBlockerAnchor::BottomRight:
        blockerRect.right = previewRect.right;
        blockerRect.left = blockerRect.right - scaledWidth;
        blockerRect.bottom = previewRect.bottom;
        blockerRect.top = blockerRect.bottom - scaledHeight;
        break;
    case bean::core::AppSettings::ChatBlockerAnchor::TopLeft:
        blockerRect.left = previewRect.left;
        blockerRect.right = blockerRect.left + scaledWidth;
        blockerRect.top = previewRect.top;
        blockerRect.bottom = blockerRect.top + scaledHeight;
        break;
    case bean::core::AppSettings::ChatBlockerAnchor::TopRight:
        blockerRect.right = previewRect.right;
        blockerRect.left = blockerRect.right - scaledWidth;
        blockerRect.top = previewRect.top;
        blockerRect.bottom = blockerRect.top + scaledHeight;
        break;
    case bean::core::AppSettings::ChatBlockerAnchor::BottomLeft:
    default:
        blockerRect.left = previewRect.left;
        blockerRect.right = blockerRect.left + scaledWidth;
        blockerRect.bottom = previewRect.bottom;
        blockerRect.top = blockerRect.bottom - scaledHeight;
        break;
    }

    blockerRect.left = (std::max)(previewRect.left, blockerRect.left);
    blockerRect.top = (std::max)(previewRect.top, blockerRect.top);
    blockerRect.right = (std::min)(previewRect.right, blockerRect.right);
    blockerRect.bottom = (std::min)(previewRect.bottom, blockerRect.bottom);

    if (blockerRect.right <= blockerRect.left || blockerRect.bottom <= blockerRect.top) {
        presentAndCleanup();
        return;
    }

    const bool useCustomBlockerImage = ctx->chatPrivacy.blockerImageCustomRadio
        ? (SendMessageW(ctx->chatPrivacy.blockerImageCustomRadio, BM_GETCHECK, 0, 0) == BST_CHECKED)
        : ctx->services.settings.chatBlockerUseCustomImage;

    bool drewCustomImage = false;
    if (useCustomBlockerImage) {
        std::filesystem::path customImagePath = ResolveSelectedChatBlockerImagePath(ctx);
        if (customImagePath.empty() && !ctx->services.settings.chatBlockerCustomImagePath.empty()) {
            customImagePath = ctx->services.settings.chatBlockerCustomImagePath;
        }
        drewCustomImage = DrawChatBlockerImageOverlay(paintDc, blockerRect, customImagePath);
    }

    if (!drewCustomImage) {
        HBRUSH blockerBrush = CreateSolidBrush(RGB(0, 0, 0));
        if (blockerBrush) {
            FillRect(paintDc, &blockerRect, blockerBrush);
            DeleteObject(blockerBrush);
        }
    }

    presentAndCleanup();
}

