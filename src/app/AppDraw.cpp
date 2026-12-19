#include "app/ui/Glyphs.h"
#include "app/ui/BeanComboBox.h"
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


namespace {

HWND gHoveredStyledButton = nullptr;
HWND gHoveredModernToggle = nullptr;
bool IsStatusTabValid(const AppContext* ctx)
{
    return ctx
        && ctx->wowWindowDetected
        && ctx->obsInstallDetected
        && ctx->ffmpegDetected
        && !ctx->warcraftRecorderDetected
        && ctx->advancedCombatLoggingEnabled;
}

bool IsConfigurationTabValid(const AppContext* ctx)
{
    return ctx && (ctx->configuration.outputAvailable || ctx->configuration.outputFolderWillBeCreatedOnRecordStart) && ctx->configuration.wowLogAvailable;
}

std::string BuildSpecIconKey(const std::string& className, const std::string& specName)
{
    std::string classPart;
    classPart.reserve(className.size());
    for (unsigned char ch : className) {
        if (std::isalnum(ch)) {
            classPart.push_back(static_cast<char>(std::tolower(ch)));
        }
    }

    std::string specPart;
    specPart.reserve(specName.size());
    for (unsigned char ch : specName) {
        if (std::isalnum(ch)) {
            specPart.push_back(static_cast<char>(std::tolower(ch)));
        }
    }

    if (classPart.empty() || specPart.empty()) {
        return {};
    }
    return classPart + "-" + specPart;
}

BOOL CALLBACK ApplyUiFontEnumProc(HWND child, LPARAM)
{
    if (gTheme.uiFont) {
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(gTheme.uiFont), TRUE);
    }
    return TRUE;
}

BOOL CALLBACK ApplyRecordingsFontEnumProc(HWND child, LPARAM)
{
    if (gTheme.recordingsFont) {
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(gTheme.recordingsFont), TRUE);
    }
    return TRUE;
}

LRESULT CALLBACK StyledButtonHoverSubclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR)
{
    switch (message) {
    case WM_MOUSEMOVE: {
        if (gHoveredStyledButton != hwnd) {
            HWND previous = gHoveredStyledButton;
            gHoveredStyledButton = hwnd;
            if (previous && IsWindow(previous)) {
                InvalidateRect(previous, nullptr, TRUE);
            }
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        TRACKMOUSEEVENT track{};
        track.cbSize = sizeof(track);
        track.dwFlags = TME_LEAVE;
        track.hwndTrack = hwnd;
        TrackMouseEvent(&track);
        break;
    }
    case WM_MOUSELEAVE:
        if (gHoveredStyledButton == hwnd) {
            gHoveredStyledButton = nullptr;
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        break;
    case WM_NCDESTROY:
        if (gHoveredStyledButton == hwnd) {
            gHoveredStyledButton = nullptr;
        }
        RemoveWindowSubclass(hwnd, StyledButtonHoverSubclassProc, 1);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

void EnableOwnerDrawButton(HWND parent, int controlId)
{
    if (!parent) {
        return;
    }
    HWND button = GetDlgItem(parent, controlId);
    if (!button) {
        return;
    }
    LONG_PTR style = GetWindowLongPtrW(button, GWL_STYLE);
    if ((style & BS_OWNERDRAW) == 0) {
        SetWindowLongPtrW(button, GWL_STYLE, style | BS_OWNERDRAW);
        SetWindowPos(button, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    SetWindowSubclass(button, StyledButtonHoverSubclassProc, 1, 0);
}

void DrawModernRadioGlyph(
    HDC dc,
    const RECT& glyph,
    COLORREF borderColor,
    COLORREF fillColor,
    bool checked)
{
    const int glyphWidth = glyph.right - glyph.left;
    const int glyphHeight = glyph.bottom - glyph.top;
    if (glyphWidth <= 0 || glyphHeight <= 0) {
        return;
    }

    if (EnsureUiDrawingGdiplus()) {
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        graphics.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
        if (graphics.GetLastStatus() == Gdiplus::Ok) {
            const auto toGdiPlusColor = [](COLORREF color) {
                return Gdiplus::Color(
                    255,
                    GetRValue(color),
                    GetGValue(color),
                    GetBValue(color));
            };
            const Gdiplus::RectF outerRect(
                static_cast<Gdiplus::REAL>(glyph.left) + 0.5f,
                static_cast<Gdiplus::REAL>(glyph.top) + 0.5f,
                static_cast<Gdiplus::REAL>(glyphWidth - 1),
                static_cast<Gdiplus::REAL>(glyphHeight - 1));
            const Gdiplus::Color outerColor = toGdiPlusColor(fillColor);
            const Gdiplus::Color ringColor = toGdiPlusColor(borderColor);
            Gdiplus::SolidBrush outerBrush(outerColor);
            Gdiplus::Pen ringPen(ringColor, 1.0f);
            graphics.FillEllipse(&outerBrush, outerRect);
            graphics.DrawEllipse(&ringPen, outerRect);

            if (checked) {
                constexpr Gdiplus::REAL dotDiameter = 6.0f;
                const Gdiplus::RectF dotRect(
                    static_cast<Gdiplus::REAL>(glyph.left) + (glyphWidth - dotDiameter) / 2.0f,
                    static_cast<Gdiplus::REAL>(glyph.top) + (glyphHeight - dotDiameter) / 2.0f,
                    dotDiameter,
                    dotDiameter);
                Gdiplus::SolidBrush dotBrush(toGdiPlusColor(kColorButtonText));
                graphics.FillEllipse(&dotBrush, dotRect);
            }
            return;
        }
    }

    HPEN borderPen = CreatePen(PS_SOLID, 1, borderColor);
    HBRUSH fillBrush = CreateSolidBrush(fillColor);
    HGDIOBJ oldPen = borderPen ? SelectObject(dc, borderPen) : nullptr;
    HGDIOBJ oldBrush = fillBrush ? SelectObject(dc, fillBrush) : nullptr;
    Ellipse(dc, glyph.left, glyph.top, glyph.right, glyph.bottom);
    if (oldBrush) {
        SelectObject(dc, oldBrush);
    }
    if (oldPen) {
        SelectObject(dc, oldPen);
    }
    if (fillBrush) {
        DeleteObject(fillBrush);
    }
    if (borderPen) {
        DeleteObject(borderPen);
    }
    if (checked) {
        const int dotSize = 6;
        const int dotCenterX = (glyph.left + glyph.right) / 2;
        const int dotCenterY = (glyph.top + glyph.bottom) / 2;
        HBRUSH dotBrush = CreateSolidBrush(kColorButtonText);
        if (dotBrush) {
            HGDIOBJ oldDotBrush = SelectObject(dc, dotBrush);
            HPEN dotPen = CreatePen(PS_SOLID, 1, kColorButtonText);
            HGDIOBJ oldDotPen = dotPen ? SelectObject(dc, dotPen) : nullptr;
            Ellipse(
                dc,
                dotCenterX - dotSize / 2,
                dotCenterY - dotSize / 2,
                dotCenterX + dotSize / 2,
                dotCenterY + dotSize / 2);
            if (oldDotPen) {
                SelectObject(dc, oldDotPen);
            }
            if (dotPen) {
                DeleteObject(dotPen);
            }
            SelectObject(dc, oldDotBrush);
            DeleteObject(dotBrush);
        }
    }
}

void DrawModernCheckboxCheckmark(HDC dc, const RECT& glyph, int centerY)
{
    if (EnsureUiDrawingGdiplus()) {
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        graphics.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
        if (graphics.GetLastStatus() == Gdiplus::Ok) {
            Gdiplus::Pen checkPen(
                Gdiplus::Color(
                    255,
                    GetRValue(kColorButtonText),
                    GetGValue(kColorButtonText),
                    GetBValue(kColorButtonText)),
                1.8f);
            checkPen.SetStartCap(Gdiplus::LineCapRound);
            checkPen.SetEndCap(Gdiplus::LineCapRound);
            checkPen.SetLineJoin(Gdiplus::LineJoinRound);
            const Gdiplus::PointF points[] = {
                {static_cast<Gdiplus::REAL>(glyph.left + 3), static_cast<Gdiplus::REAL>(centerY)},
                {static_cast<Gdiplus::REAL>(glyph.left + 6), static_cast<Gdiplus::REAL>(glyph.bottom - 3)},
                {static_cast<Gdiplus::REAL>(glyph.right - 3), static_cast<Gdiplus::REAL>(glyph.top + 3)},
            };
            graphics.DrawLines(&checkPen, points, 3);
            return;
        }
    }

    HPEN checkPen = CreatePen(PS_SOLID, 2, kColorButtonText);
    HGDIOBJ oldCheckPen = checkPen ? SelectObject(dc, checkPen) : nullptr;
    MoveToEx(dc, glyph.left + 3, centerY, nullptr);
    LineTo(dc, glyph.left + 6, glyph.bottom - 3);
    LineTo(dc, glyph.right - 3, glyph.top + 3);
    if (oldCheckPen) {
        SelectObject(dc, oldCheckPen);
    }
    if (checkPen) {
        DeleteObject(checkPen);
    }
}

void DrawModernToggleContent(HWND hwnd, HDC dc, const AppContext* ctx)
{
    if (!hwnd || !dc) {
        return;
    }

    RECT rc{};
    GetClientRect(hwnd, &rc);
    FillStyledButtonParentBackground(dc, hwnd, rc, ctx ? ctx->mainWindow : nullptr);

    const int controlId = GetDlgCtrlID(hwnd);
    const bool isRadio = controlId == IDC_AUDIO_SCOPE_CHECK
        || controlId == IDC_AUDIO_SCOPE_WOW_DISCORD_RADIO
        || controlId == IDC_AUDIO_SCOPE_ALL_RADIO
        || controlId == IDC_CHAT_BLOCKER_IMAGE_BLANK_RADIO
        || controlId == IDC_CHAT_BLOCKER_IMAGE_CUSTOM_RADIO;
    const bool checked = SendMessageW(hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const bool pressed = (SendMessageW(hwnd, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
    const bool enabled = IsWindowEnabled(hwnd) != FALSE;
    const bool hovered = gHoveredModernToggle == hwnd;
    const bool focused = GetFocus() == hwnd;

    const COLORREF borderColor = !enabled
        ? kThemeColors.controlDisabledBorder
        : (focused ? kThemeColors.accentBright : (hovered ? kThemeColors.controlHoverBorder : kColorInputBorder));
    const COLORREF fillColor = !enabled
        ? kThemeColors.controlDisabledBackground
        : (checked ? (pressed ? kThemeColors.controlPressedBackground : kThemeColors.accent)
                   : (pressed ? kThemeColors.controlHoverBackground : kColorInputBg));
    const COLORREF textColor = !enabled ? kThemeColors.controlDisabledText : kColorTextPrimary;

    const int centerY = (rc.top + rc.bottom) / 2;
    const int glyphSize = isRadio ? 16 : 15;
    const int glyphLeft = 7;
    const int glyphTop = centerY - glyphSize / 2;
    RECT glyph{glyphLeft, glyphTop, glyphLeft + glyphSize, glyphTop + glyphSize};

    if (isRadio) {
        DrawModernRadioGlyph(dc, glyph, borderColor, fillColor, checked);
    } else {
        HPEN borderPen = CreatePen(PS_SOLID, focused ? 2 : 1, borderColor);
        HBRUSH fillBrush = CreateSolidBrush(fillColor);
        HGDIOBJ oldPen = borderPen ? SelectObject(dc, borderPen) : nullptr;
        HGDIOBJ oldBrush = fillBrush ? SelectObject(dc, fillBrush) : nullptr;
        Rectangle(dc, glyph.left, glyph.top, glyph.right, glyph.bottom);
        if (oldBrush) {
            SelectObject(dc, oldBrush);
        }
        if (oldPen) {
            SelectObject(dc, oldPen);
        }
        if (fillBrush) {
            DeleteObject(fillBrush);
        }
        if (borderPen) {
            DeleteObject(borderPen);
        }
        if (checked) {
            DrawModernCheckboxCheckmark(dc, glyph, centerY);
        }
    }

    wchar_t textBuffer[256] = {};
    GetWindowTextW(hwnd, textBuffer, static_cast<int>(std::size(textBuffer)));
    RECT textRect = rc;
    textRect.left = glyph.right + 7;
    textRect.right -= 4;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, textColor);
    HGDIOBJ oldFont = gTheme.uiFont ? SelectObject(dc, gTheme.uiFont) : nullptr;
    DrawTextW(dc, textBuffer, -1, &textRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (oldFont) {
        SelectObject(dc, oldFont);
    }

}

void DrawModernToggle(HWND hwnd, HDC dc, const AppContext* ctx)
{
    if (!hwnd || !dc) {
        return;
    }

    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;
    if (width <= 0 || height <= 0) {
        return;
    }

    HDC bufferDc = CreateCompatibleDC(dc);
    HBITMAP bufferBitmap = bufferDc ? CreateCompatibleBitmap(dc, width, height) : nullptr;
    if (!bufferDc || !bufferBitmap) {
        if (bufferDc) {
            DeleteDC(bufferDc);
        }
        DrawModernToggleContent(hwnd, dc, ctx);
        return;
    }

    HGDIOBJ oldBitmap = SelectObject(bufferDc, bufferBitmap);
    DrawModernToggleContent(hwnd, bufferDc, ctx);
    BitBlt(dc, 0, 0, width, height, bufferDc, 0, 0, SRCCOPY);
    if (oldBitmap) {
        SelectObject(bufferDc, oldBitmap);
    }
    DeleteObject(bufferBitmap);
    DeleteDC(bufferDc);
}

LRESULT CALLBACK ModernToggleSubclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR refData)
{
    auto* ctx = reinterpret_cast<AppContext*>(refData);
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        DrawModernToggle(hwnd, dc, ctx);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        DrawModernToggle(hwnd, reinterpret_cast<HDC>(wParam), ctx);
        return 0;
    case WM_MOUSEMOVE: {
        RECT clientRect{};
        GetClientRect(hwnd, &clientRect);
        const POINT point{
            static_cast<LONG>(static_cast<short>(LOWORD(lParam))),
            static_cast<LONG>(static_cast<short>(HIWORD(lParam)))};
        const bool inside = PtInRect(&clientRect, point) != FALSE;
        const bool hoverChanged = inside
            ? gHoveredModernToggle != hwnd
            : gHoveredModernToggle == hwnd;
        if (inside && gHoveredModernToggle != hwnd) {
            HWND previous = gHoveredModernToggle;
            gHoveredModernToggle = hwnd;
            if (previous && IsWindow(previous)) {
                InvalidateRect(previous, nullptr, FALSE);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (!inside && gHoveredModernToggle == hwnd) {
            gHoveredModernToggle = nullptr;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        TRACKMOUSEEVENT track{};
        track.cbSize = sizeof(track);
        track.dwFlags = TME_LEAVE;
        track.hwndTrack = hwnd;
        TrackMouseEvent(&track);
        LRESULT result = DefSubclassProc(hwnd, message, wParam, lParam);
        if (hoverChanged) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        UpdateWindow(hwnd);
        return result;
    }
    case WM_MOUSELEAVE:
        if (gHoveredModernToggle == hwnd) {
            gHoveredModernToggle = nullptr;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        {
            LRESULT result = DefSubclassProc(hwnd, message, wParam, lParam);
            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);
            return result;
        }
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_ENABLE:
    case BM_SETCHECK:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_CAPTURECHANGED: {
        LRESULT result = DefSubclassProc(hwnd, message, wParam, lParam);
        InvalidateRect(hwnd, nullptr, FALSE);
        UpdateWindow(hwnd);
        return result;
    }
    case WM_NCDESTROY:
        if (gHoveredModernToggle == hwnd) {
            gHoveredModernToggle = nullptr;
        }
        RemoveWindowSubclass(hwnd, ModernToggleSubclassProc, 1);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}


} // namespace






void DestroyParticipantSpecIcons(AppContext* ctx)
{
    if (!ctx) {
        return;
    }
    if (ctx->recordings.participantSpecIcons) {
        ImageList_Destroy(ctx->recordings.participantSpecIcons);
        ctx->recordings.participantSpecIcons = nullptr;
    }
    ctx->recordings.participantSpecIconIndexByKey.clear();
}

void EnsureParticipantSpecIconList(AppContext* ctx)
{
    if (!ctx || ctx->recordings.participantSpecIcons) {
        return;
    }
    ctx->recordings.participantSpecIcons = ImageList_Create(kSpecIconCanvasSizePx, kSpecIconCanvasSizePx, ILC_COLOR32 | ILC_MASK, 8, 8);
}

int ResolveParticipantSpecIconIndex(
    AppContext* ctx,
    const std::optional<std::string>& className,
    const std::optional<std::string>& specName)
{
    if (!ctx || !className.has_value() || className->empty() || !specName.has_value() || specName->empty()) {
        return I_IMAGENONE;
    }
    EnsureParticipantSpecIconList(ctx);
    if (!ctx->recordings.participantSpecIcons) {
        return I_IMAGENONE;
    }

    const std::string key = BuildSpecIconKey(*className, *specName);
    if (key.empty()) {
        return I_IMAGENONE;
    }

    const auto cached = ctx->recordings.participantSpecIconIndexByKey.find(key);
    if (cached != ctx->recordings.participantSpecIconIndexByKey.end()) {
        return cached->second;
    }

    const auto imagePath = SpecIconPathFromExe(*className, *specName);
    HBITMAP bitmap = LoadPngBitmapForImageList(imagePath, kSpecIconSizePx, kSpecIconCanvasSizePx, kSpecIconVerticalOffsetPx);
    if (!bitmap) {
        return I_IMAGENONE;
    }
    const int imageIndex = ImageList_Add(ctx->recordings.participantSpecIcons, bitmap, nullptr);
    DeleteObject(bitmap);
    if (imageIndex < 0) {
        return I_IMAGENONE;
    }
    ctx->recordings.participantSpecIconIndexByKey[key] = imageIndex;
    return imageIndex;
}

void ApplyUiFonts(HWND root)
{
    if (!root || !gTheme.uiFont) {
        return;
    }
    EnumChildWindows(root, ApplyUiFontEnumProc, 0);
}

void ApplyRecordingsFonts(AppContext* ctx)
{
    if (!ctx || !ctx->recordings.panel || !gTheme.recordingsFont) {
        return;
    }
    SendMessageW(ctx->recordings.panel, WM_SETFONT, reinterpret_cast<WPARAM>(gTheme.recordingsFont), TRUE);
    EnumChildWindows(ctx->recordings.panel, ApplyRecordingsFontEnumProc, 0);
}

bool IsStyledButtonId(int controlId)
{
    switch (controlId) {
    case IDC_TAB_STATUS:
    case IDC_TAB_CONFIGURATION:
    case IDC_TAB_CHAT_PRIVACY:
    case IDC_TAB_RECORDINGS:
    case IDC_TAB_YOUTUBE:
    case IDC_TAB_CLIPS:
    case IDC_TAB_KEYBINDS:
    case IDC_TAB_ABOUT:
    case IDC_OUTPUT_BROWSE:
    case IDC_LOG_BROWSE:
    case IDC_RECORD_START:
    case IDC_RECORD_STOP:
    case IDC_STATUS_OPEN_LOG_FOLDER:
    case IDC_STATUS_COPY_LOG_TEXT:
    case IDC_CHAT_BLOCKER_IMAGE_IMPORT_BUTTON:
    case IDC_CHAT_BLOCKER_IMAGE_OPEN_FOLDER_BUTTON:
    case IDC_RECORDINGS_REFRESH:
    case IDC_RECORDINGS_OPEN_FOLDER:
    case IDC_RECORDINGS_OPEN_DB_FOLDER:
    case IDC_YOUTUBE_REFRESH:
    case IDC_YOUTUBE_LINK_BUTTON:
    case IDC_YOUTUBE_UNLINK_BUTTON:
    case IDC_YOUTUBE_UNLINK_YES_BUTTON:
    case IDC_YOUTUBE_UNLINK_NO_BUTTON:
    case IDC_YOUTUBE_ACCOUNT_LINK:
    case IDC_YOUTUBE_UPLOAD_BUTTON:
    case IDC_ABOUT_WEBSITE_BUTTON:
    case IDC_ABOUT_EMAIL_BUTTON:
    case IDC_ABOUT_DISCORD_BUTTON:
    case IDC_ABOUT_CHECK_UPDATES_BUTTON:
    case IDC_CLIPS_REFRESH:
    case IDC_CLIPS_PLAY_PAUSE:
    case IDC_CLIPS_SET_START:
    case IDC_CLIPS_SET_END:
    case IDC_CLIPS_EXPORT:
    case IDC_CLIPS_EXPORT_PRECISE:
    case IDC_CLIPS_OPEN_FOLDER:
    case IDC_KEYBINDS_CREATE_CLIP_REBIND:
    case IDC_KEYBINDS_MANUAL_START_REBIND:
    case IDC_KEYBINDS_MANUAL_STOP_REBIND:
    case IDC_KEYBINDS_CREATE_CLIP_UNBIND:
    case IDC_KEYBINDS_MANUAL_START_UNBIND:
    case IDC_KEYBINDS_MANUAL_STOP_UNBIND:
    case IDC_KEYBINDS_CREATE_CLIP_RESET:
    case IDC_KEYBINDS_MANUAL_START_RESET:
    case IDC_KEYBINDS_MANUAL_STOP_RESET:
        return true;
    default:
        return false;
    }
}

bool IsStyledComboId(int controlId)
{
    switch (controlId) {
    case IDC_ENCODER_COMBO:
    case IDC_PRESET_COMBO:
    case IDC_CONTAINER_COMBO:
    case IDC_MICROPHONE_COMBO:
    case IDC_RECORDING_RESOLUTION_COMBO:
    case IDC_CHAT_BLOCKER_IMAGE_COMBO:
    case IDC_CHAT_BLOCKER_ANCHOR_COMBO:
    case IDC_CUSTOMIZE_THEME_COMBO:
    case IDC_YOUTUBE_PRIVACY_COMBO:
    case IDC_CLIPS_SOURCE_COMBO:
    case IDC_RECORDINGS_FILTER_TIMED_COMBO:
        return true;
    default:
        return false;
    }
}

bool IsStatusLightId(int controlId)
{
    return controlId == IDC_MONITOR_ICON
        || controlId == IDC_RECORD_ICON
        || controlId == IDC_WOW_WINDOW_ICON
        || controlId == IDC_OBS_INSTALL_ICON
        || controlId == IDC_FFMPEG_ICON
        || controlId == IDC_WARCRAFT_RECORDER_ICON
        || controlId == IDC_ADVANCED_LOGGING_ICON
        || controlId == IDC_DISK_SPACE_ICON;
}

bool IsOwnerDrawStaticId(int controlId)
{
    return IsStatusLightId(controlId)
        || controlId == IDC_LENGTH_VALUE
        || controlId == IDC_YOUTUBE_LINK_STATUS
        || controlId == IDC_YOUTUBE_UPLOAD_STATUS
        || controlId == IDC_CONFIGURATION_TOOLTIP
        || controlId == IDC_PRESET_HELP
        || controlId == IDC_POST_RUN_DELAY_HELP
        || controlId == IDC_ADVANCED_LOGGING_HELP
        || controlId == IDC_DISK_SPACE_HELP
        || controlId == IDC_CHAT_PREVIEW
        || controlId == IDC_CLIPS_TIMELINE
        || controlId == IDC_CLIPS_VOLUME_SLIDER;
}

void ConfigureStyledButtons(AppContext* ctx)
{
    if (!ctx) {
        return;
    }
    const std::array<int, 8> mainButtons = {IDC_TAB_STATUS, IDC_TAB_CONFIGURATION, IDC_TAB_CHAT_PRIVACY, IDC_TAB_RECORDINGS, IDC_TAB_YOUTUBE, IDC_TAB_CLIPS, IDC_TAB_KEYBINDS, IDC_TAB_ABOUT};
    for (const int id : mainButtons) {
        EnableOwnerDrawButton(ctx->mainWindow, id);
    }
    const std::array<int, 4> statusButtons = {
        IDC_RECORD_START,
        IDC_RECORD_STOP,
        IDC_STATUS_COPY_LOG_TEXT,
        IDC_STATUS_OPEN_LOG_FOLDER};
    for (const int id : statusButtons) {
        EnableOwnerDrawButton(ctx->statusPanel, id);
    }
    const std::array<int, 2> recorderButtons = {IDC_OUTPUT_BROWSE, IDC_LOG_BROWSE};
    for (const int id : recorderButtons) {
        EnableOwnerDrawButton(ctx->recorderPanel, id);
    }
    const std::array<int, 2> chatPrivacyButtons = {
        IDC_CHAT_BLOCKER_IMAGE_IMPORT_BUTTON, IDC_CHAT_BLOCKER_IMAGE_OPEN_FOLDER_BUTTON};
    for (const int id : chatPrivacyButtons) {
        EnableOwnerDrawButton(ctx->chatPrivacy.privacyPanel, id);
    }
    const std::array<int, 3> recordingsButtons = {
        IDC_RECORDINGS_REFRESH, IDC_RECORDINGS_OPEN_FOLDER, IDC_RECORDINGS_OPEN_DB_FOLDER};
    for (const int id : recordingsButtons) {
        EnableOwnerDrawButton(ctx->recordings.panel, id);
    }
    const std::array<int, 7> youtubeButtons = {
        IDC_YOUTUBE_REFRESH, IDC_YOUTUBE_LINK_BUTTON, IDC_YOUTUBE_UNLINK_BUTTON,
        IDC_YOUTUBE_UNLINK_YES_BUTTON, IDC_YOUTUBE_UNLINK_NO_BUTTON, IDC_YOUTUBE_ACCOUNT_LINK,
        IDC_YOUTUBE_UPLOAD_BUTTON};
    for (const int id : youtubeButtons) {
        EnableOwnerDrawButton(ctx->youtube.panel, id);
    }
    const std::array<int, 7> clipsButtons = {
        IDC_CLIPS_REFRESH, IDC_CLIPS_PLAY_PAUSE, IDC_CLIPS_SET_START, IDC_CLIPS_SET_END,
        IDC_CLIPS_EXPORT, IDC_CLIPS_EXPORT_PRECISE, IDC_CLIPS_OPEN_FOLDER};
    for (const int id : clipsButtons) {
        EnableOwnerDrawButton(ctx->clips.panel, id);
    }
    const std::array<int, 9> keybindButtons = {
        IDC_KEYBINDS_CREATE_CLIP_REBIND, IDC_KEYBINDS_MANUAL_START_REBIND, IDC_KEYBINDS_MANUAL_STOP_REBIND,
        IDC_KEYBINDS_CREATE_CLIP_UNBIND, IDC_KEYBINDS_MANUAL_START_UNBIND, IDC_KEYBINDS_MANUAL_STOP_UNBIND,
        IDC_KEYBINDS_CREATE_CLIP_RESET, IDC_KEYBINDS_MANUAL_START_RESET, IDC_KEYBINDS_MANUAL_STOP_RESET};
    for (const int id : keybindButtons) {
        EnableOwnerDrawButton(ctx->keybinds.keybindsPanel, id);
    }
    const std::array<int, 4> aboutButtons = {
        IDC_ABOUT_WEBSITE_BUTTON, IDC_ABOUT_EMAIL_BUTTON, IDC_ABOUT_DISCORD_BUTTON, IDC_ABOUT_CHECK_UPDATES_BUTTON};
    for (const int id : aboutButtons) {
        EnableOwnerDrawButton(ctx->aboutPanel, id);
    }
}

int ComboPopupRowsForId(int controlId)
{
    int rowLimit = 8;
    switch (controlId) {
    case IDC_ENCODER_COMBO:
    case IDC_PRESET_COMBO:
    case IDC_MICROPHONE_COMBO:
    case IDC_RECORDING_RESOLUTION_COMBO:
        rowLimit = 5;
        break;
    case IDC_CONTAINER_COMBO:
        rowLimit = 2;
        break;
    case IDC_CHAT_BLOCKER_ANCHOR_COMBO:
        rowLimit = 4;
        break;
    case IDC_CHAT_BLOCKER_IMAGE_COMBO:
        rowLimit = 6;
        break;
    case IDC_YOUTUBE_PRIVACY_COMBO:
    case IDC_RECORDINGS_FILTER_TIMED_COMBO:
        rowLimit = 3;
        break;
    case IDC_CUSTOMIZE_THEME_COMBO:
        rowLimit = static_cast<int>(kThemeDefinitions.size());
        break;
    case IDC_CLIPS_SOURCE_COMBO:
    default:
        break;
    }
    return rowLimit;
}

void ConfigureModernControls(AppContext* ctx)
{
    if (!ctx) {
        return;
    }

    const std::array<std::pair<HWND, int>, 12> toggleControls = {{
        {ctx->recorderPanel, IDC_AUDIO_SCOPE_CHECK},
        {ctx->recorderPanel, IDC_AUDIO_SCOPE_WOW_DISCORD_RADIO},
        {ctx->recorderPanel, IDC_AUDIO_SCOPE_ALL_RADIO},
        {ctx->recorderPanel, IDC_MICROPHONE_CHECK},
        {ctx->recorderPanel, IDC_MICROPHONE_NOISE_SUPPRESSION_CHECK},
        {ctx->chatPrivacy.privacyPanel, IDC_CHAT_BLOCKER_ENABLED_CHECK},
        {ctx->chatPrivacy.privacyPanel, IDC_CHAT_BLOCKER_IMAGE_BLANK_RADIO},
        {ctx->chatPrivacy.privacyPanel, IDC_CHAT_BLOCKER_IMAGE_CUSTOM_RADIO},
        {ctx->recordings.panel, IDC_RECORDINGS_FILTER_TYPE_MANUAL},
        {ctx->recordings.panel, IDC_RECORDINGS_FILTER_TYPE_MYTHIC},
        {ctx->recordings.panel, IDC_RECORDINGS_FILTER_TYPE_RAID},
        {ctx->recordings.panel, IDC_RECORDINGS_FILTER_TYPE_PVP},
    }};
    for (const auto& [parent, controlId] : toggleControls) {
        if (parent) {
            HWND control = GetDlgItem(parent, controlId);
            if (control) {
                SetWindowSubclass(control, ModernToggleSubclassProc, 1, reinterpret_cast<DWORD_PTR>(ctx));
            }
        }
    }

    const std::array<std::pair<HWND, int>, 11> comboControls = {{
        {ctx->recorderPanel, IDC_ENCODER_COMBO},
        {ctx->recorderPanel, IDC_PRESET_COMBO},
        {ctx->recorderPanel, IDC_CONTAINER_COMBO},
        {ctx->recorderPanel, IDC_MICROPHONE_COMBO},
        {ctx->recorderPanel, IDC_RECORDING_RESOLUTION_COMBO},
        {ctx->chatPrivacy.privacyPanel, IDC_CHAT_BLOCKER_IMAGE_COMBO},
        {ctx->chatPrivacy.privacyPanel, IDC_CHAT_BLOCKER_ANCHOR_COMBO},
        {ctx->keybinds.keybindsPanel, IDC_CUSTOMIZE_THEME_COMBO},
        {ctx->youtube.panel, IDC_YOUTUBE_PRIVACY_COMBO},
        {ctx->clips.panel, IDC_CLIPS_SOURCE_COMBO},
        {ctx->recordings.panel, IDC_RECORDINGS_FILTER_TIMED_COMBO},
    }};
    for (const auto& [parent, controlId] : comboControls) {
        if (!parent) {
            continue;
        }
        HWND combo = GetDlgItem(parent, controlId);
        if (!combo) {
            continue;
        }
        LONG_PTR style = GetWindowLongPtrW(combo, GWL_STYLE);
        style = (style & ~WS_BORDER) | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS;
        SetWindowLongPtrW(combo, GWL_STYLE, style);
        SetWindowPos(combo, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        SendMessageW(combo, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), 24);
        SendMessageW(combo, CB_SETITEMHEIGHT, 0, 28);
        SetWindowTheme(combo, L"", L"");
        AttachBeanComboBox(combo, ComboPopupRowsForId(controlId));
    }
}

void DrawStyledButton(const DRAWITEMSTRUCT* drawInfo, const AppContext* ctx)
{
    if (!drawInfo) {
        return;
    }
    RECT rc = drawInfo->rcItem;
    const bool isDisabled = (drawInfo->itemState & ODS_DISABLED) != 0;
    const bool isPressed = (drawInfo->itemState & ODS_SELECTED) != 0;
    const bool isHovered = !isDisabled && (drawInfo->hwndItem == gHoveredStyledButton);
    const bool isTab = drawInfo->CtlID == IDC_TAB_STATUS || drawInfo->CtlID == IDC_TAB_CONFIGURATION || drawInfo->CtlID == IDC_TAB_CHAT_PRIVACY
        || drawInfo->CtlID == IDC_TAB_RECORDINGS || drawInfo->CtlID == IDC_TAB_YOUTUBE || drawInfo->CtlID == IDC_TAB_CLIPS || drawInfo->CtlID == IDC_TAB_KEYBINDS || drawInfo->CtlID == IDC_TAB_ABOUT;
    const bool isLinkDisplay = drawInfo->CtlID == IDC_YOUTUBE_ACCOUNT_LINK;
    const bool isStatusTab = drawInfo->CtlID == IDC_TAB_STATUS;
    const bool isConfigurationTab = drawInfo->CtlID == IDC_TAB_CONFIGURATION;
    const bool showValidityIndicator = isStatusTab || isConfigurationTab;
    const bool showAboutUpdateIndicator = drawInfo->CtlID == IDC_TAB_ABOUT && ctx && ctx->aboutUpdateAvailable;
    const bool showTabIndicator = showValidityIndicator || showAboutUpdateIndicator;
    const bool isActiveTab = ctx
        && ((drawInfo->CtlID == IDC_TAB_STATUS && ctx->activeTab == AppContext::MainTab::Status)
            || (drawInfo->CtlID == IDC_TAB_CONFIGURATION && ctx->activeTab == AppContext::MainTab::Configuration)
            || (drawInfo->CtlID == IDC_TAB_CHAT_PRIVACY && ctx->activeTab == AppContext::MainTab::ChatPrivacy)
            || (drawInfo->CtlID == IDC_TAB_RECORDINGS && ctx->activeTab == AppContext::MainTab::Recordings)
            || (drawInfo->CtlID == IDC_TAB_YOUTUBE && ctx->activeTab == AppContext::MainTab::YouTube)
            || (drawInfo->CtlID == IDC_TAB_CLIPS && ctx->activeTab == AppContext::MainTab::Clips)
            || (drawInfo->CtlID == IDC_TAB_KEYBINDS && ctx->activeTab == AppContext::MainTab::Keybinds)
            || (drawInfo->CtlID == IDC_TAB_ABOUT && ctx->activeTab == AppContext::MainTab::About));
    COLORREF fill = isLinkDisplay ? kColorInputBg : kThemeColors.buttonBackground;
    COLORREF border = isLinkDisplay ? kColorInputBorder : kThemeColors.controlHoverBorder;
    COLORREF text = isTab ? (isActiveTab ? kColorButtonText : kColorTextMuted) : kColorButtonText;
    // The active tab is disabled only to prevent a redundant click; it should
    // still receive the active visual treatment below.
    if (isDisabled && !isActiveTab) {
        if (isLinkDisplay) { fill = kColorInputBg; border = kColorInputBorder; text = kColorTextMuted; }
        else { fill = kThemeColors.controlDisabledBackground; border = kThemeColors.controlDisabledBorder; text = kThemeColors.controlDisabledText; }
    } else if (isPressed) { fill = kThemeColors.controlPressedBackground; border = kThemeColors.controlPressedBorder; }
    else if (isActiveTab) {
        // Let the selected tab stand out through clean, high-contrast text.
        fill = kThemeColors.controlActiveBackground;
        border = kThemeColors.controlActiveBorder;
    }
    else if (isHovered && isTab) { fill = kThemeColors.controlHoverBackground; border = kThemeColors.controlHoverBorder; }
    else if (isHovered) { fill = kThemeColors.controlHoverBackground; border = kThemeColors.controlHoverBorder; }
    else if (isTab) { fill = kThemeColors.controlTabBackground; border = kThemeColors.controlTabBorder; }

    SetBkMode(drawInfo->hDC, TRANSPARENT);
    FillStyledButtonParentBackground(drawInfo->hDC, drawInfo->hwndItem, rc, ctx ? ctx->mainWindow : nullptr);
    HPEN borderPen = CreatePen(PS_SOLID, isActiveTab ? 2 : 1, border);
    HBRUSH fillBrush = CreateSolidBrush(fill);
    HGDIOBJ oldPen = borderPen ? SelectObject(drawInfo->hDC, borderPen) : nullptr;
    HGDIOBJ oldBrush = fillBrush ? SelectObject(drawInfo->hDC, fillBrush) : nullptr;
    const int borderInset = isTab && isActiveTab ? 2 : 1;
    Rectangle(drawInfo->hDC, rc.left + borderInset, rc.top + borderInset, rc.right - borderInset, rc.bottom - borderInset);
    if (oldBrush) SelectObject(drawInfo->hDC, oldBrush);
    if (oldPen) SelectObject(drawInfo->hDC, oldPen);
    if (fillBrush) DeleteObject(fillBrush);
    if (borderPen) DeleteObject(borderPen);

    wchar_t textBuffer[256] = {};
    GetWindowTextW(drawInfo->hwndItem, textBuffer, static_cast<int>(std::size(textBuffer)));
    RECT textRect = rc;
    if (isPressed) {
        OffsetRect(&textRect, 0, 1);
    }
    SetTextColor(drawInfo->hDC, text);
    if (isLinkDisplay) {
        const int centerY = (rc.top + rc.bottom) / 2;
        const int indicatorLeft = rc.left + 12;
        const int indicatorSize = 11;
        const int half = indicatorSize / 2;
        RECT glyphBounds{};
        glyphBounds.left = indicatorLeft;
        glyphBounds.top = centerY - half;
        glyphBounds.right = indicatorLeft + indicatorSize;
        glyphBounds.bottom = glyphBounds.top + indicatorSize;
        DrawCheckOrXGlyph(drawInfo->hDC, glyphBounds, ctx && ctx->youtube.linked);
        textRect.left += 34;
        textRect.right -= 8;
        DrawTextW(drawInfo->hDC, textBuffer, -1, &textRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        if (isTab) {
            textRect.left += 12;
            textRect.right -= showTabIndicator ? 28 : 10;
            DrawTextW(drawInfo->hDC, textBuffer, -1, &textRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (showValidityIndicator && ctx) {
                const bool isValid = isStatusTab ? IsStatusTabValid(ctx) : IsConfigurationTabValid(ctx);
                RECT iconRect = rc;
                iconRect.left = iconRect.right - 20;
                iconRect.right -= 8;
                const int height = iconRect.bottom - iconRect.top;
                const int targetSize = 11;
                const int yInset = (std::max)(0, (height - targetSize) / 2);
                iconRect.top += yInset;
                iconRect.bottom = iconRect.top + targetSize;
                if (isStatusTab && isValid && ctx->diskSpaceLow) {
                    DrawWarningGlyph(drawInfo->hDC, iconRect);
                } else {
                    DrawCheckOrXGlyph(drawInfo->hDC, iconRect, isValid);
                }
            }
            if (showAboutUpdateIndicator) {
                RECT iconRect = rc;
                iconRect.right -= 8;
                const int targetSize = 18;
                iconRect.left = iconRect.right - targetSize;
                const int height = iconRect.bottom - iconRect.top;
                const int yInset = (std::max)(0, (height - targetSize) / 2);
                iconRect.top += yInset;
                iconRect.bottom = iconRect.top + targetSize;
                DrawUpdateAlertGlyph(drawInfo->hDC, iconRect);
            }
        } else {
            DrawTextW(drawInfo->hDC, textBuffer, -1, &textRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
    }
}

void DrawStatusLight(const DRAWITEMSTRUCT* drawInfo, const AppContext* ctx)
{
    if (!drawInfo || !ctx) {
        return;
    }
    EnsureThemeResources();
    RECT rc = drawInfo->rcItem;
    const bool isPrerequisiteIcon = drawInfo->CtlID == IDC_WOW_WINDOW_ICON
        || drawInfo->CtlID == IDC_OBS_INSTALL_ICON
        || drawInfo->CtlID == IDC_FFMPEG_ICON
        || drawInfo->CtlID == IDC_WARCRAFT_RECORDER_ICON
        || drawInfo->CtlID == IDC_ADVANCED_LOGGING_ICON
        || drawInfo->CtlID == IDC_DISK_SPACE_ICON;
    if (isPrerequisiteIcon) {
        if (gTheme.inputBrush) {
            FillRect(drawInfo->hDC, &rc, gTheme.inputBrush);
        }
        bool isValid = false;
        bool isWarning = false;
        if (drawInfo->CtlID == IDC_DISK_SPACE_ICON) {
            isValid = !ctx->diskSpaceQueryFailed && !ctx->diskSpaceLow;
            isWarning = ctx->diskSpaceLow;
        } else {
            for (const auto& row : kPrerequisiteRows) {
                if (row.iconId == drawInfo->CtlID) {
                    isValid = PrerequisiteRowIsHealthy(ctx, row);
                    break;
                }
            }
        }
        const int centerX = (rc.left + rc.right) / 2;
        const int centerY = (rc.top + rc.bottom) / 2;
        const int indicatorSize = 11;
        const int half = indicatorSize / 2;
        RECT glyphBounds{};
        glyphBounds.left = centerX - half;
        glyphBounds.top = centerY - half;
        glyphBounds.right = centerX + half;
        glyphBounds.bottom = centerY + half;
        if (isWarning) {
            DrawWarningGlyph(drawInfo->hDC, glyphBounds);
        } else {
            DrawCheckOrXGlyph(drawInfo->hDC, glyphBounds, isValid);
        }
        return;
    }

    FillStyledButtonParentBackground(drawInfo->hDC, drawInfo->hwndItem, rc, ctx->mainWindow);
    const bool active = (drawInfo->CtlID == IDC_MONITOR_ICON) ? ctx->isMonitoring : ctx->isRecording;
    const bool isMonitor = drawInfo->CtlID == IDC_MONITOR_ICON;
    COLORREF color = kThemeColors.mutedDot;
    if (active && isMonitor) {
        color = kColorSuccess;
    } else if (active) {
        color = kThemeColors.recordingDot;
    }
    DrawStatusDot(drawInfo->hDC, rc, color);
}

void DrawLengthValue(const DRAWITEMSTRUCT* drawInfo)
{
    if (!drawInfo) {
        return;
    }
    RECT rc = drawInfo->rcItem;
    FillStyledButtonParentBackground(drawInfo->hDC, drawInfo->hwndItem, rc, nullptr);
    wchar_t textBuffer[64] = {};
    GetWindowTextW(drawInfo->hwndItem, textBuffer, static_cast<int>(std::size(textBuffer)));
    SetBkMode(drawInfo->hDC, TRANSPARENT);
    SetTextColor(drawInfo->hDC, kColorTextPrimary);
    DrawTextW(drawInfo->hDC, textBuffer, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

void DrawYouTubeLinkStatus(const DRAWITEMSTRUCT* drawInfo, const AppContext* ctx)
{
    if (!drawInfo || !ctx) {
        return;
    }
    RECT rc = drawInfo->rcItem;
    if (gTheme.panelSolidBrush) {
        FillRect(drawInfo->hDC, &rc, gTheme.panelSolidBrush);
    }
    const int centerX = (rc.left + rc.right) / 2;
    const int centerY = (rc.top + rc.bottom) / 2;
    const int indicatorSize = 11;
    const int half = indicatorSize / 2;
    RECT glyphBounds{};
    glyphBounds.left = centerX - half;
    glyphBounds.top = centerY - half;
    glyphBounds.right = centerX + half;
    glyphBounds.bottom = centerY + half;
    DrawCheckOrXGlyph(drawInfo->hDC, glyphBounds, ctx->youtube.linked);
}

void DrawYouTubeUploadStatus(const DRAWITEMSTRUCT* drawInfo, AppContext* ctx)
{
    if (!drawInfo || !ctx) {
        return;
    }
    RECT rc = drawInfo->rcItem;
    if (gTheme.panelSolidBrush) {
        FillRect(drawInfo->hDC, &rc, gTheme.panelSolidBrush);
    }

    const int textLength = GetWindowTextLengthW(drawInfo->hwndItem);
    std::wstring statusText(static_cast<size_t>((std::max)(0, textLength)), L'\0');
    if (textLength > 0) {
        GetWindowTextW(drawInfo->hwndItem, statusText.data(), textLength + 1);
    }
    HFONT normalFont = gTheme.uiFont;
    const HGDIOBJ oldFont = normalFont ? SelectObject(drawInfo->hDC, normalFont) : nullptr;
    SetBkMode(drawInfo->hDC, TRANSPARENT);
    SetTextColor(drawInfo->hDC, kColorTextPrimary);
    RECT statusRect = rc;
    DrawTextW(drawInfo->hDC, statusText.c_str(), -1, &statusRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    ctx->youtube.uploadLinkBounds = {};
    if (!ctx->youtube.lastVideoUrl.empty()) {
        SIZE statusSize{};
        SIZE linkSize{};
        GetTextExtentPoint32W(drawInfo->hDC, statusText.c_str(), static_cast<int>(statusText.size()), &statusSize);
        GetTextExtentPoint32W(drawInfo->hDC, L" ", 1, &linkSize);
        const int linkX = rc.left + statusSize.cx + linkSize.cx;
        RECT linkRect{linkX, rc.top, rc.right, rc.bottom};
        LOGFONTW logFont{};
        HFONT linkFont = nullptr;
        if (gTheme.uiFont && GetObjectW(gTheme.uiFont, sizeof(logFont), &logFont) == sizeof(logFont)) {
            logFont.lfUnderline = TRUE;
            linkFont = CreateFontIndirectW(&logFont);
        }
        if (linkFont) {
            SelectObject(drawInfo->hDC, linkFont);
        }
        SetTextColor(drawInfo->hDC, kThemeColors.accentBright);
        SIZE linkTextSize{};
        GetTextExtentPoint32W(drawInfo->hDC, L"View.", 5, &linkTextSize);
        DrawTextW(drawInfo->hDC, L"View.", -1, &linkRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        RECT clientRect{};
        GetClientRect(drawInfo->hwndItem, &clientRect);
        ctx->youtube.uploadLinkBounds = {
            linkX - rc.left,
            clientRect.top,
            linkX - rc.left + linkTextSize.cx,
            clientRect.bottom};
        if (linkFont) {
            SelectObject(drawInfo->hDC, normalFont ? normalFont : oldFont);
            DeleteObject(linkFont);
        }
    }
    if (oldFont) {
        SelectObject(drawInfo->hDC, oldFont);
    }
}
