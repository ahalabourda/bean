#include "app/ui/BeanComboBox.h"
#include "app/ui/ThemeResources.h"
#include <commctrl.h>
#include <algorithm>
#include <array>
#include <cwctype>
#include <memory>
#include <string>
#include <vector>
namespace
{
constexpr int kCustomComboPopupScrollbarWidth = 14;
constexpr int kCustomComboPopupRowHeight = 28;
constexpr UINT kCustomComboPopupDragTimerId = 1;
constexpr DWORD kCustomComboPopupTypeAheadTimeoutMs = 1000;
HWND gHoveredModernCombo = nullptr;
constexpr UINT kRefreshModernComboMessage = WM_APP + 120;
void DrawModernComboChrome(HWND hwnd, HDC dc)
{
    if (!hwnd || !dc)
    {
        return;
    }

    RECT rc{};
    GetClientRect(hwnd, &rc);
    if (rc.right <= rc.left || rc.bottom <= rc.top)
    {
        return;
    }
    const bool enabled = IsWindowEnabled(hwnd) != FALSE;
    const bool hovered = gHoveredModernCombo == hwnd;
    const bool focused = GetFocus() == hwnd;
    const int arrowWidth = 27;
    RECT arrowRect{(std::max)(rc.left, rc.right - arrowWidth), rc.top + 1, rc.right - 1, rc.bottom - 1};

    HBRUSH arrowBrush = CreateSolidBrush(enabled ? kColorInputBg : kThemeColors.controlDisabledBackground);
    if (arrowBrush)
    {
        FillRect(dc, &arrowRect, arrowBrush);
        DeleteObject(arrowBrush);
    }

    const COLORREF borderColor = !enabled ? kThemeColors.controlDisabledBorder
                                          : (focused ? kThemeColors.accentBright
                                                     : (hovered ? kThemeColors.controlHoverBorder : kColorInputBorder));
    const int borderThickness = 1;
    HBRUSH borderBrush = CreateSolidBrush(borderColor);
    if (borderBrush)
    {
        RECT topBorder{rc.left, rc.top, rc.right, rc.top + borderThickness};
        RECT bottomBorder{rc.left, rc.bottom - borderThickness, rc.right, rc.bottom};
        RECT leftBorder{rc.left, rc.top + borderThickness, rc.left + borderThickness, rc.bottom - borderThickness};
        RECT rightBorder{rc.right - borderThickness, rc.top + borderThickness, rc.right, rc.bottom - borderThickness};
        FillRect(dc, &topBorder, borderBrush);
        FillRect(dc, &bottomBorder, borderBrush);
        FillRect(dc, &leftBorder, borderBrush);
        FillRect(dc, &rightBorder, borderBrush);
        DeleteObject(borderBrush);
    }

    const int centerX = (arrowRect.left + arrowRect.right) / 2;
    const int centerY = (arrowRect.top + arrowRect.bottom) / 2;
    HPEN arrowPen = CreatePen(PS_SOLID, 2, enabled ? kThemeColors.accentBright : kThemeColors.controlDisabledText);
    HGDIOBJ oldArrowPen = arrowPen ? SelectObject(dc, arrowPen) : nullptr;
    MoveToEx(dc, centerX - 5, centerY - 2, nullptr);
    LineTo(dc, centerX, centerY + 3);
    LineTo(dc, centerX + 5, centerY - 2);
    if (oldArrowPen)
    {
        SelectObject(dc, oldArrowPen);
    }
    if (arrowPen)
    {
        DeleteObject(arrowPen);
    }
}

void DrawModernCombo(HWND hwnd, HDC dc)
{
    if (!hwnd || !dc)
    {
        return;
    }

    RECT rc{};
    GetClientRect(hwnd, &rc);
    DRAWITEMSTRUCT drawInfo{};
    drawInfo.CtlType = ODT_COMBOBOX;
    drawInfo.hDC = dc;
    drawInfo.hwndItem = hwnd;
    drawInfo.itemID = static_cast<UINT>(SendMessageW(hwnd, CB_GETCURSEL, 0, 0));
    drawInfo.itemState = ODS_COMBOBOXEDIT;
    drawInfo.rcItem = rc;
    DrawStyledComboItem(&drawInfo);
    DrawModernComboChrome(hwnd, dc);
}

void RefreshModernCombo(HWND hwnd)
{
    if (!hwnd)
    {
        return;
    }
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW);
}

enum class CustomComboPopupCloseReason
{
    Commit,
    Cancel,
    Dismiss,
    Destroy,
};

struct CustomComboPopupState
{
    HWND popup = nullptr;
    HWND combo = nullptr;
    int originalIndex = -1;
    int highlightedIndex = -1;
    int scrollOffset = 0;
    int visibleRowLimit = 8;
    bool draggingScrollbar = false;
    bool releasingCapture = false;
    bool closing = false;
    int scrollbarDragOffset = 0;
    std::wstring typeAhead;
    DWORD typeAheadTick = 0;
};

std::unique_ptr<CustomComboPopupState> gCustomComboPopup;

CustomComboPopupState *GetCustomComboPopupState(HWND popup)
{
    if (!popup || !gCustomComboPopup || gCustomComboPopup->popup != popup)
    {
        return nullptr;
    }
    return gCustomComboPopup.get();
}

HWND GetCustomComboForPopup(HWND popup)
{
    const CustomComboPopupState *state = GetCustomComboPopupState(popup);
    return state ? state->combo : nullptr;
}

bool IsCustomComboControl(HWND combo)
{
    return combo && GetPropW(combo, L"Bean.Combo.Rows") != nullptr;
}

int CustomComboPopupRowLimit(HWND combo, int itemCount)
{
    const auto limit = static_cast<int>(reinterpret_cast<INT_PTR>(GetPropW(combo, L"Bean.Combo.Rows")));
    return (std::max)(1, (std::min)(limit, (std::max)(1, itemCount)));
}

struct CustomComboPopupMetrics
{
    RECT clientRect{};
    int itemCount = 0;
    int visibleRows = 0;
    int maxOffset = 0;
    int contentRight = 0;
    int thumbHeight = 0;
    int travel = 0;
    int thumbTop = 0;
    bool hasScrollbar = false;
};

bool GetCustomComboPopupMetrics(HWND popup, CustomComboPopupMetrics &metrics)
{
    const CustomComboPopupState *state = GetCustomComboPopupState(popup);
    if (!state || !state->combo || !GetClientRect(popup, &metrics.clientRect))
    {
        return false;
    }
    metrics.itemCount = (std::max)(0, static_cast<int>(SendMessageW(state->combo, CB_GETCOUNT, 0, 0)));
    const int contentHeight = (std::max)(1, static_cast<int>(metrics.clientRect.bottom) - 2);
    metrics.visibleRows =
        (std::max)(1, (std::min)(state->visibleRowLimit,
                                 (contentHeight + kCustomComboPopupRowHeight - 1) / kCustomComboPopupRowHeight));
    metrics.maxOffset = (std::max)(0, metrics.itemCount - metrics.visibleRows);
    metrics.hasScrollbar = metrics.maxOffset > 0;
    metrics.contentRight =
        metrics.hasScrollbar
            ? (std::max)(1, static_cast<int>(metrics.clientRect.right) - kCustomComboPopupScrollbarWidth)
            : static_cast<int>(metrics.clientRect.right);
    if (!metrics.hasScrollbar)
    {
        return true;
    }
    const int trackHeight = (std::max)(1, static_cast<int>(metrics.clientRect.bottom));
    metrics.thumbHeight =
        (std::max)(24, (std::min)(trackHeight, trackHeight * metrics.visibleRows / (std::max)(1, metrics.itemCount)));
    metrics.travel = (std::max)(1, trackHeight - metrics.thumbHeight);
    metrics.thumbTop = metrics.maxOffset > 0 ? metrics.travel * state->scrollOffset / metrics.maxOffset : 0;
    return true;
}

int CustomComboPopupVisibleRows(HWND popup)
{
    CustomComboPopupMetrics metrics{};
    return GetCustomComboPopupMetrics(popup, metrics) ? metrics.visibleRows : 1;
}

int CustomComboPopupMaxOffset(HWND popup)
{
    CustomComboPopupMetrics metrics{};
    return GetCustomComboPopupMetrics(popup, metrics) ? metrics.maxOffset : 0;
}

int CustomComboPopupRowAtPoint(const CustomComboPopupMetrics &metrics, const CustomComboPopupState &state, int x, int y)
{
    if (x < 1 || x >= metrics.contentRight || y < 1)
    {
        return -1;
    }
    const int row = (y - 1) / kCustomComboPopupRowHeight;
    if (row < 0 || row >= metrics.visibleRows)
    {
        return -1;
    }
    const int index = state.scrollOffset + row;
    return index >= 0 && index < metrics.itemCount ? index : -1;
}

std::wstring GetComboItemText(HWND combo, int index)
{
    const int length = static_cast<int>(SendMessageW(combo, CB_GETLBTEXTLEN, index, 0));
    if (length < 0)
    {
        return {};
    }
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    SendMessageW(combo, CB_GETLBTEXT, index, reinterpret_cast<LPARAM>(text.data()));
    text.resize(static_cast<size_t>(length));
    return text;
}

void NotifyCustomCombo(HWND combo, WORD notification)
{
    if (!combo)
    {
        return;
    }
    HWND parent = GetParent(combo);
    if (parent)
    {
        SendMessageW(parent, WM_COMMAND, MAKEWPARAM(static_cast<WORD>(GetDlgCtrlID(combo)), notification),
                     reinterpret_cast<LPARAM>(combo));
    }
}

void EnsureCustomComboPopupClass();
void CloseCustomComboPopup(HWND popup, CustomComboPopupCloseReason reason);
void CommitCustomComboPopupSelection(HWND popup, int index);
void InvalidateCustomComboPopup(HWND popup);
void StopCustomComboPopupDrag(HWND popup)
{
    CustomComboPopupState *state = GetCustomComboPopupState(popup);
    if (!state)
    {
        return;
    }
    state->draggingScrollbar = false;
    state->scrollbarDragOffset = 0;
    KillTimer(popup, kCustomComboPopupDragTimerId);
    if (GetCapture() == popup)
    {
        state->releasingCapture = true;
        ReleaseCapture();
        state->releasingCapture = false;
    }
    InvalidateCustomComboPopup(popup);
}

void UpdateCustomComboPopupDrag(HWND popup)
{
    CustomComboPopupState *state = GetCustomComboPopupState(popup);
    if (!state || !state->draggingScrollbar)
    {
        return;
    }
    if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0)
    {
        StopCustomComboPopupDrag(popup);
        return;
    }
    CustomComboPopupMetrics metrics{};
    if (!GetCustomComboPopupMetrics(popup, metrics) || metrics.maxOffset <= 0)
    {
        return;
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(popup, &cursor);
    state->scrollOffset =
        (std::clamp)((static_cast<int>(cursor.y) - state->scrollbarDragOffset) * metrics.maxOffset / metrics.travel, 0,
                     metrics.maxOffset);
    InvalidateCustomComboPopup(popup);
}

void EnsureCustomComboPopupHighlightVisible(HWND popup)
{
    CustomComboPopupState *state = GetCustomComboPopupState(popup);
    if (!state)
    {
        return;
    }
    CustomComboPopupMetrics metrics{};
    if (!GetCustomComboPopupMetrics(popup, metrics))
    {
        return;
    }
    const int visibleRows = metrics.visibleRows;
    const int maxOffset = metrics.maxOffset;
    if (state->highlightedIndex >= 0)
    {
        if (state->highlightedIndex < state->scrollOffset)
        {
            state->scrollOffset = state->highlightedIndex;
        }
        else if (state->highlightedIndex >= state->scrollOffset + visibleRows)
        {
            state->scrollOffset = state->highlightedIndex - visibleRows + 1;
        }
    }
    state->scrollOffset = (std::clamp)(state->scrollOffset, 0, maxOffset);
}

void DrawCustomComboPopup(HWND popup, HDC dc)
{
    CustomComboPopupState *state = GetCustomComboPopupState(popup);
    if (!state || !dc)
    {
        return;
    }
    CustomComboPopupMetrics metrics{};
    if (!GetCustomComboPopupMetrics(popup, metrics))
    {
        return;
    }
    state->scrollOffset = (std::clamp)(state->scrollOffset, 0, metrics.maxOffset);

    HBRUSH backgroundBrush = CreateSolidBrush(kColorInputBg);
    if (backgroundBrush)
    {
        FillRect(dc, &metrics.clientRect, backgroundBrush);
        DeleteObject(backgroundBrush);
    }

    SetBkMode(dc, TRANSPARENT);
    HFONT font = state->combo ? reinterpret_cast<HFONT>(SendMessageW(state->combo, WM_GETFONT, 0, 0)) : nullptr;
    if (!font)
    {
        font = gTheme.uiFont;
    }
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    for (int row = 0; row < metrics.visibleRows; ++row)
    {
        const int itemIndex = state->scrollOffset + row;
        if (itemIndex >= metrics.itemCount)
        {
            break;
        }
        RECT rowRect{1, 1 + row * kCustomComboPopupRowHeight, metrics.contentRight,
                     1 + (row + 1) * kCustomComboPopupRowHeight};
        const bool highlighted = itemIndex == state->highlightedIndex;
        HBRUSH rowBrush = CreateSolidBrush(highlighted ? kThemeColors.dropdownHoverBackground : kColorInputBg);
        if (rowBrush)
        {
            FillRect(dc, &rowRect, rowBrush);
            DeleteObject(rowBrush);
        }
        SetTextColor(dc, kColorTextPrimary);
        RECT textRect = rowRect;
        textRect.left += 10;
        textRect.right -= 10;
        DrawTextW(dc, GetComboItemText(state->combo, itemIndex).c_str(), -1, &textRect,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    if (oldFont)
    {
        SelectObject(dc, oldFont);
    }

    if (metrics.hasScrollbar)
    {
        HBRUSH trackBrush = CreateSolidBrush(kThemeColors.scrollbarTrack);
        if (trackBrush)
        {
            RECT trackRect{metrics.contentRight, 0, metrics.clientRect.right, metrics.clientRect.bottom};
            FillRect(dc, &trackRect, trackBrush);
            DeleteObject(trackBrush);
        }
        HBRUSH thumbBrush =
            CreateSolidBrush(state->draggingScrollbar ? kThemeColors.scrollbarThumbHover : kThemeColors.scrollbarThumb);
        if (thumbBrush)
        {
            RECT thumbRect{metrics.contentRight + 2, metrics.thumbTop + 2, metrics.clientRect.right - 2,
                           metrics.thumbTop + metrics.thumbHeight - 2};
            FillRect(dc, &thumbRect, thumbBrush);
            DeleteObject(thumbBrush);
        }
    }

    HBRUSH borderBrush = CreateSolidBrush(kColorInputBorder);
    if (borderBrush)
    {
        RECT top{0, 0, metrics.clientRect.right, 1};
        RECT bottom{0, metrics.clientRect.bottom - 1, metrics.clientRect.right, metrics.clientRect.bottom};
        RECT left{0, 0, 1, metrics.clientRect.bottom};
        RECT right{metrics.clientRect.right - 1, 0, metrics.clientRect.right, metrics.clientRect.bottom};
        FillRect(dc, &top, borderBrush);
        FillRect(dc, &bottom, borderBrush);
        FillRect(dc, &left, borderBrush);
        FillRect(dc, &right, borderBrush);
        DeleteObject(borderBrush);
    }
}

void PaintCustomComboPopupBuffered(HWND popup, HDC target, const PAINTSTRUCT &paint)
{
    RECT clientRect{};
    GetClientRect(popup, &clientRect);
    const int width = static_cast<int>(clientRect.right);
    const int height = static_cast<int>(clientRect.bottom);
    HDC buffer = (width > 0 && height > 0) ? CreateCompatibleDC(target) : nullptr;
    HBITMAP bitmap = buffer ? CreateCompatibleBitmap(target, width, height) : nullptr;
    if (!buffer || !bitmap)
    {
        if (bitmap)
            DeleteObject(bitmap);
        if (buffer)
            DeleteDC(buffer);
        DrawCustomComboPopup(popup, target);
        return;
    }
    HGDIOBJ oldBitmap = SelectObject(buffer, bitmap);
    DrawCustomComboPopup(popup, buffer);
    const RECT &dirty = paint.rcPaint;
    BitBlt(target, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top, buffer, dirty.left,
           dirty.top, SRCCOPY);
    SelectObject(buffer, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(buffer);
}

void SetCustomComboPopupHighlight(HWND popup, int index)
{
    CustomComboPopupState *state = GetCustomComboPopupState(popup);
    if (!state)
    {
        return;
    }
    const int count = static_cast<int>(SendMessageW(state->combo, CB_GETCOUNT, 0, 0));
    state->highlightedIndex = count > 0 ? (std::clamp)(index, 0, count - 1) : -1;
    EnsureCustomComboPopupHighlightVisible(popup);
    InvalidateCustomComboPopup(popup);
}

void CommitCustomComboPopupSelection(HWND popup, int index)
{
    CustomComboPopupState *state = GetCustomComboPopupState(popup);
    if (!state)
    {
        return;
    }
    const HWND combo = state->combo;
    const int count = static_cast<int>(SendMessageW(combo, CB_GETCOUNT, 0, 0));
    const int previousIndex = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
    const bool validIndex = index >= 0 && index < count;
    const bool selectionChanged = validIndex && index != previousIndex;
    if (selectionChanged)
    {
        SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
    }
    CloseCustomComboPopup(popup,
                          validIndex ? CustomComboPopupCloseReason::Commit : CustomComboPopupCloseReason::Dismiss);
}

int FindCustomComboPopupPrefixMatch(HWND combo, int startIndex, const std::wstring &prefix)
{
    const int count = static_cast<int>(SendMessageW(combo, CB_GETCOUNT, 0, 0));
    if (count <= 0 || prefix.empty())
    {
        return -1;
    }
    const int first = (std::max)(0, (std::min)(startIndex, count - 1));
    for (int offset = 0; offset < count; ++offset)
    {
        const int index = (first + offset) % count;
        const std::wstring text = GetComboItemText(combo, index);
        if (text.size() < prefix.size())
        {
            continue;
        }
        bool matches = true;
        for (size_t character = 0; character < prefix.size(); ++character)
        {
            if (std::towlower(text[character]) != std::towlower(prefix[character]))
            {
                matches = false;
                break;
            }
        }
        if (matches)
        {
            return index;
        }
    }
    return -1;
}

bool MoveClosedCustomComboSelection(HWND combo, int direction)
{
    const int count = static_cast<int>(SendMessageW(combo, CB_GETCOUNT, 0, 0));
    if (count <= 0 || direction == 0)
    {
        return true;
    }
    const int current = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
    const int next = current < 0 ? (direction < 0 ? count - 1 : 0) : (std::clamp)(current + direction, 0, count - 1);
    if (next != current)
    {
        SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(next), 0);
        NotifyCustomCombo(combo, CBN_SELCHANGE);
        RefreshModernCombo(combo);
    }
    return true;
}

void UpdateCustomComboPopupHighlightFromPoint(HWND popup, int x, int y)
{
    CustomComboPopupState *state = GetCustomComboPopupState(popup);
    CustomComboPopupMetrics metrics{};
    if (!state || !GetCustomComboPopupMetrics(popup, metrics))
    {
        return;
    }
    const int index = CustomComboPopupRowAtPoint(metrics, *state, x, y);
    if (index >= 0)
    {
        SetCustomComboPopupHighlight(popup, index);
    }
    else if (state->highlightedIndex != -1)
    {
        state->highlightedIndex = -1;
        InvalidateCustomComboPopup(popup);
    }
}

bool HandleCustomComboPopupKey(HWND combo, WPARAM key)
{
    CustomComboPopupState *state =
        gCustomComboPopup && gCustomComboPopup->combo == combo ? gCustomComboPopup.get() : nullptr;
    if (!state)
    {
        return false;
    }
    const HWND popup = state->popup;
    const int count = static_cast<int>(SendMessageW(combo, CB_GETCOUNT, 0, 0));
    if (key == VK_ESCAPE)
    {
        CloseCustomComboPopup(popup, CustomComboPopupCloseReason::Cancel);
        return true;
    }
    if (key == VK_F4 || (key == VK_UP && (GetKeyState(VK_MENU) & 0x8000) != 0))
    {
        CloseCustomComboPopup(popup, CustomComboPopupCloseReason::Dismiss);
        return true;
    }
    if (key == VK_RETURN || key == VK_SPACE)
    {
        CommitCustomComboPopupSelection(popup, state->highlightedIndex);
        return true;
    }
    if (count <= 0)
    {
        return true;
    }
    int next = state->highlightedIndex < 0 ? static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0))
                                           : state->highlightedIndex;
    switch (key)
    {
    case VK_UP:
        --next;
        break;
    case VK_DOWN:
        ++next;
        break;
    case VK_PRIOR:
        next -= CustomComboPopupVisibleRows(popup);
        break;
    case VK_NEXT:
        next += CustomComboPopupVisibleRows(popup);
        break;
    case VK_HOME:
        next = 0;
        break;
    case VK_END:
        next = count - 1;
        break;
    default:
        return false;
    }
    SetCustomComboPopupHighlight(popup, next);
    return true;
}

LRESULT CALLBACK CustomComboPopupWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    CustomComboPopupState *state = GetCustomComboPopupState(hwnd);
    switch (message)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        PaintCustomComboPopupBuffered(hwnd, dc, paint);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (!state)
            return 0;
        const int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        if (state->draggingScrollbar)
        {
            UpdateCustomComboPopupDrag(hwnd);
            return 0;
        }
        CustomComboPopupMetrics metrics{};
        if (!GetCustomComboPopupMetrics(hwnd, metrics))
        {
            return 0;
        }
        if (metrics.hasScrollbar && x >= metrics.contentRight)
        {
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = hwnd;
            TrackMouseEvent(&track);
            if (state->highlightedIndex != -1)
            {
                state->highlightedIndex = -1;
                InvalidateCustomComboPopup(hwnd);
            }
            return 0;
        }
        UpdateCustomComboPopupHighlightFromPoint(hwnd, x, y);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (state && !state->draggingScrollbar)
        {
            state->highlightedIndex = -1;
            InvalidateCustomComboPopup(hwnd);
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (state)
        {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            const int lines = (std::max)(1, std::abs(delta) / WHEEL_DELTA);
            const int maxOffset = CustomComboPopupMaxOffset(hwnd);
            state->scrollOffset = (std::clamp)(state->scrollOffset + (delta > 0 ? -lines : lines), 0, maxOffset);
            InvalidateCustomComboPopup(hwnd);
            POINT cursor{};
            GetCursorPos(&cursor);
            ScreenToClient(hwnd, &cursor);
            UpdateCustomComboPopupHighlightFromPoint(hwnd, static_cast<int>(cursor.x), static_cast<int>(cursor.y));
        }
        return 0;
    case WM_LBUTTONDOWN: {
        if (!state)
            return 0;
        const int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        CustomComboPopupMetrics metrics{};
        if (!GetCustomComboPopupMetrics(hwnd, metrics))
        {
            CloseCustomComboPopup(hwnd, CustomComboPopupCloseReason::Dismiss);
            return 0;
        }
        if (x < 0 || y < 0 || x >= metrics.clientRect.right || y >= metrics.clientRect.bottom)
        {
            CloseCustomComboPopup(hwnd, CustomComboPopupCloseReason::Dismiss);
            return 0;
        }
        if (metrics.hasScrollbar && x >= metrics.contentRight)
        {
            if (y >= metrics.thumbTop && y < metrics.thumbTop + metrics.thumbHeight)
            {
                state->draggingScrollbar = true;
                state->scrollbarDragOffset = y - metrics.thumbTop;
                SetCapture(hwnd);
                SetTimer(hwnd, kCustomComboPopupDragTimerId, 10, nullptr);
            }
            else
            {
                state->scrollOffset = (std::clamp)(
                    state->scrollOffset + (y < metrics.thumbTop ? -metrics.visibleRows : metrics.visibleRows), 0,
                    metrics.maxOffset);
                InvalidateCustomComboPopup(hwnd);
            }
            return 0;
        }
        const int index = CustomComboPopupRowAtPoint(metrics, *state, x, y);
        if (index >= 0)
        {
            CommitCustomComboPopupSelection(hwnd, index);
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (state && state->draggingScrollbar)
        {
            StopCustomComboPopupDrag(hwnd);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (state)
        {
            if (!state->releasingCapture)
            {
                if (state->draggingScrollbar && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0)
                {
                    SetCapture(hwnd);
                    SetTimer(hwnd, kCustomComboPopupDragTimerId, 10, nullptr);
                    InvalidateCustomComboPopup(hwnd);
                    return 0;
                }
                state->draggingScrollbar = false;
                state->scrollbarDragOffset = 0;
                KillTimer(hwnd, kCustomComboPopupDragTimerId);
                if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0)
                {
                    CloseCustomComboPopup(hwnd, CustomComboPopupCloseReason::Dismiss);
                }
                else
                {
                    InvalidateCustomComboPopup(hwnd);
                }
            }
        }
        return 0;
    case WM_TIMER:
        if (wParam == kCustomComboPopupDragTimerId)
        {
            UpdateCustomComboPopupDrag(hwnd);
            return 0;
        }
        break;
    case WM_ACTIVATEAPP:
        if (!wParam && state)
        {
            CloseCustomComboPopup(hwnd, CustomComboPopupCloseReason::Dismiss);
        }
        return 0;
    case WM_CANCELMODE:
        CloseCustomComboPopup(hwnd, CustomComboPopupCloseReason::Cancel);
        return 0;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_NCRBUTTONDOWN:
        CloseCustomComboPopup(hwnd, CustomComboPopupCloseReason::Dismiss);
        return 0;
    case WM_NCHITTEST:
        return HTCLIENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCDESTROY:
        KillTimer(hwnd, kCustomComboPopupDragTimerId);
        if (GetCapture() == hwnd)
        {
            ReleaseCapture();
        }
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void EnsureCustomComboPopupClass()
{
    static bool registered = false;
    if (registered)
        return;
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpfnWndProc = CustomComboPopupWndProc;
    windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(IDC_ARROW));
    windowClass.lpszClassName = L"BeanCustomComboPopup";
    windowClass.hbrBackground = nullptr;
    if (RegisterClassExW(&windowClass))
    {
        registered = true;
    }
}

void OpenCustomComboPopup(HWND combo)
{
    if (!IsCustomComboControl(combo))
    {
        return;
    }
    if (gCustomComboPopup)
    {
        CloseCustomComboPopup(gCustomComboPopup->popup, CustomComboPopupCloseReason::Dismiss);
    }
    EnsureCustomComboPopupClass();
    RECT comboRect{};
    if (!GetWindowRect(combo, &comboRect))
        return;
    const int itemCount = static_cast<int>(SendMessageW(combo, CB_GETCOUNT, 0, 0));
    if (itemCount <= 0)
        return;
    const int visibleRowLimit = CustomComboPopupRowLimit(combo, itemCount);
    const int popupHeight = kCustomComboPopupRowHeight * visibleRowLimit + 2;
    HMONITOR monitor = MonitorFromWindow(combo, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!monitor || !GetMonitorInfoW(monitor, &monitorInfo))
    {
        return;
    }
    const int workLeft = static_cast<int>(monitorInfo.rcWork.left);
    const int workRight = static_cast<int>(monitorInfo.rcWork.right);
    const int workTop = static_cast<int>(monitorInfo.rcWork.top);
    const int workBottom = static_cast<int>(monitorInfo.rcWork.bottom);
    const int popupWidth = (std::min)((std::max)(120, static_cast<int>(comboRect.right - comboRect.left)),
                                      (std::max)(120, workRight - workLeft));
    int x = comboRect.left;
    int y = comboRect.bottom;
    if (y + popupHeight > monitorInfo.rcWork.bottom && comboRect.top - popupHeight >= monitorInfo.rcWork.top)
    {
        y = comboRect.top - popupHeight;
    }
    x = (std::max)(workLeft, (std::min)(x, workRight - popupWidth));
    y = (std::max)(workTop, (std::min)(y, workBottom - popupHeight));
    HWND owner = GetAncestor(combo, GA_ROOT);
    HWND popup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"BeanCustomComboPopup", L"", WS_POPUP, x, y,
                                 popupWidth, popupHeight, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!popup)
        return;
    auto state = std::make_unique<CustomComboPopupState>();
    state->popup = popup;
    state->combo = combo;
    state->originalIndex = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
    state->highlightedIndex = state->originalIndex;
    state->visibleRowLimit = visibleRowLimit;
    gCustomComboPopup = std::move(state);
    SetWindowLongPtrW(popup, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(gCustomComboPopup.get()));
    NotifyCustomCombo(combo, CBN_DROPDOWN);
    if (!GetCustomComboPopupState(popup) || !IsWindow(popup))
    {
        return;
    }
    CustomComboPopupState *currentState = GetCustomComboPopupState(popup);
    currentState->originalIndex = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
    currentState->highlightedIndex = currentState->originalIndex;
    EnsureCustomComboPopupHighlightVisible(popup);
    SetWindowPos(popup, HWND_TOP, x, y, popupWidth, popupHeight, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetCapture(popup);
}

void CloseCustomComboPopup(HWND popup, CustomComboPopupCloseReason reason)
{
    CustomComboPopupState *state = GetCustomComboPopupState(popup);
    if (!state || state->closing)
    {
        return;
    }
    const HWND combo = state->combo;
    const int originalIndex = state->originalIndex;
    const bool commit = reason == CustomComboPopupCloseReason::Commit;
    const bool destroy = reason == CustomComboPopupCloseReason::Destroy;
    state->closing = true;
    KillTimer(popup, kCustomComboPopupDragTimerId);
    if (GetCapture() == popup)
    {
        state->releasingCapture = true;
        ReleaseCapture();
        state->releasingCapture = false;
    }
    DestroyWindow(popup);
    if (gCustomComboPopup && gCustomComboPopup->popup == popup)
    {
        gCustomComboPopup.reset();
    }
    if (!destroy && combo && IsWindow(combo))
    {
        if (reason == CustomComboPopupCloseReason::Cancel &&
            static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0)) != originalIndex)
        {
            SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(originalIndex), 0);
        }
        NotifyCustomCombo(combo, commit ? CBN_SELENDOK : CBN_SELENDCANCEL);
        if (commit)
        {
            const int currentIndex = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
            if (currentIndex != originalIndex)
            {
                NotifyCustomCombo(combo, CBN_SELCHANGE);
            }
        }
        NotifyCustomCombo(combo, CBN_CLOSEUP);
    }
}

void InvalidateCustomComboPopup(HWND popup)
{
    if (popup)
    {
        InvalidateRect(popup, nullptr, FALSE);
    }
}

LRESULT CALLBACK ModernComboSubclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR)
{
    const bool isCustomCombo = IsCustomComboControl(hwnd);
    switch (message)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        DrawModernCombo(hwnd, dc);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        DrawModernCombo(hwnd, reinterpret_cast<HDC>(wParam));
        return 0;
    case WM_NCPAINT:
        return 0;
    case kRefreshModernComboMessage:
        RefreshModernCombo(hwnd);
        return 0;
    case WM_MOUSEMOVE: {
        if (gHoveredModernCombo != hwnd)
        {
            HWND previous = gHoveredModernCombo;
            gHoveredModernCombo = hwnd;
            if (previous && IsWindow(previous))
            {
                InvalidateRect(previous, nullptr, FALSE);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        TRACKMOUSEEVENT track{};
        track.cbSize = sizeof(track);
        track.dwFlags = TME_LEAVE;
        track.hwndTrack = hwnd;
        TrackMouseEvent(&track);
        break;
    }
    case WM_MOUSELEAVE:
        if (gHoveredModernCombo == hwnd)
        {
            gHoveredModernCombo = nullptr;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_ENABLE:
    case CB_SETCURSEL: {
        if (message == WM_KILLFOCUS && gCustomComboPopup && gCustomComboPopup->combo == hwnd)
        {
            CloseCustomComboPopup(gCustomComboPopup->popup, CustomComboPopupCloseReason::Dismiss);
        }
        LRESULT result = DefSubclassProc(hwnd, message, wParam, lParam);
        if (message == CB_SETCURSEL && gCustomComboPopup && gCustomComboPopup->combo == hwnd)
        {
            CustomComboPopupState *state = gCustomComboPopup.get();
            if (state)
            {
                state->highlightedIndex = static_cast<int>(wParam);
                EnsureCustomComboPopupHighlightVisible(state->popup);
                InvalidateCustomComboPopup(state->popup);
            }
        }
        RefreshModernCombo(hwnd);
        return result;
    }
    case CB_GETDROPPEDSTATE:
        if (isCustomCombo)
        {
            return gCustomComboPopup && gCustomComboPopup->combo == hwnd;
        }
        break;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        if (isCustomCombo)
        {
            if (IsWindowEnabled(hwnd) && GetFocus() != hwnd)
            {
                SetFocus(hwnd);
            }
            if (gCustomComboPopup && gCustomComboPopup->combo == hwnd)
            {
                CloseCustomComboPopup(gCustomComboPopup->popup, CustomComboPopupCloseReason::Dismiss);
            }
            else
            {
                OpenCustomComboPopup(hwnd);
            }
            return 0;
        }
        LRESULT result = DefSubclassProc(hwnd, message, wParam, lParam);
        RefreshModernCombo(hwnd);
        return result;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (isCustomCombo)
        {
            if (gCustomComboPopup && HandleCustomComboPopupKey(hwnd, wParam))
            {
                return 0;
            }
            const bool altDown = (GetKeyState(VK_MENU) & 0x8000) != 0;
            if (!gCustomComboPopup && !altDown && (wParam == VK_UP || wParam == VK_DOWN))
            {
                MoveClosedCustomComboSelection(hwnd, wParam == VK_UP ? -1 : 1);
                return 0;
            }
            if (!gCustomComboPopup &&
                (wParam == VK_SPACE || wParam == VK_RETURN || wParam == VK_F4 || (wParam == VK_DOWN && altDown)))
            {
                OpenCustomComboPopup(hwnd);
                return 0;
            }
        }
        break;
    case WM_CHAR:
        if (isCustomCombo && gCustomComboPopup && gCustomComboPopup->combo == hwnd && wParam >= 0x20 && wParam != 0x7F)
        {
            CustomComboPopupState *state = gCustomComboPopup.get();
            const DWORD now = GetTickCount();
            if (now - state->typeAheadTick > kCustomComboPopupTypeAheadTimeoutMs)
            {
                state->typeAhead.clear();
            }
            state->typeAhead.push_back(static_cast<wchar_t>(wParam));
            state->typeAheadTick = now;
            const int current = state->highlightedIndex >= 0 ? state->highlightedIndex + 1
                                                             : static_cast<int>(SendMessageW(hwnd, CB_GETCURSEL, 0, 0));
            int match = FindCustomComboPopupPrefixMatch(hwnd, current, state->typeAhead);
            if (match < 0 && state->typeAhead.size() > 1)
            {
                state->typeAhead.assign(1, state->typeAhead.back());
                match = FindCustomComboPopupPrefixMatch(hwnd, current, state->typeAhead);
            }
            if (match >= 0)
            {
                SetCustomComboPopupHighlight(state->popup, match);
            }
            return 0;
        }
        break;
    case CB_SHOWDROPDOWN:
        if (isCustomCombo)
        {
            if (wParam)
            {
                OpenCustomComboPopup(hwnd);
            }
            else
            {
                if (gCustomComboPopup && gCustomComboPopup->combo == hwnd)
                {
                    CloseCustomComboPopup(gCustomComboPopup->popup, CustomComboPopupCloseReason::Dismiss);
                }
            }
            return gCustomComboPopup && gCustomComboPopup->combo == hwnd;
        }
        break;
    case WM_LBUTTONUP: {
        LRESULT result = DefSubclassProc(hwnd, message, wParam, lParam);
        RefreshModernCombo(hwnd);
        return result;
    }
    case WM_NCDESTROY:
        if (gCustomComboPopup && gCustomComboPopup->combo == hwnd)
        {
            CloseCustomComboPopup(gCustomComboPopup->popup, CustomComboPopupCloseReason::Destroy);
        }
        if (gHoveredModernCombo == hwnd)
        {
            gHoveredModernCombo = nullptr;
        }
        RemovePropW(hwnd, L"Bean.Combo.Rows");
        RemoveWindowSubclass(hwnd, ModernComboSubclassProc, 1);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

} // namespace
void ScheduleModernComboRedraw(HWND combo)
{
    if (combo)
    {
        PostMessageW(combo, kRefreshModernComboMessage, 0, 0);
    }
}

void DismissCustomComboPopup()
{
    if (gCustomComboPopup)
    {
        CloseCustomComboPopup(gCustomComboPopup->popup, CustomComboPopupCloseReason::Dismiss);
    }
}

void AttachBeanComboBox(HWND combo, int popupRows)
{
    SetPropW(combo, L"Bean.Combo.Rows", reinterpret_cast<HANDLE>(static_cast<INT_PTR>((std::max)(1, popupRows))));
    SetWindowSubclass(combo, ModernComboSubclassProc, 1, 0);
}

void DrawStyledComboItem(const DRAWITEMSTRUCT *drawInfo)
{
    if (!drawInfo || !drawInfo->hwndItem)
    {
        return;
    }

    const bool isEditItem = (drawInfo->itemState & ODS_COMBOBOXEDIT) != 0;
    const bool isSelected = !isEditItem && (drawInfo->itemState & ODS_SELECTED) != 0;
    const bool enabled = IsWindowEnabled(drawInfo->hwndItem) != FALSE;
    const COLORREF background = !enabled ? kThemeColors.controlDisabledBackground
                                         : (isSelected ? kThemeColors.dropdownHoverBackground : kColorInputBg);
    const COLORREF textColor = !enabled ? kThemeColors.controlDisabledText : kColorTextPrimary;

    HBRUSH backgroundBrush = CreateSolidBrush(background);
    if (backgroundBrush)
    {
        FillRect(drawInfo->hDC, &drawInfo->rcItem, backgroundBrush);
        DeleteObject(backgroundBrush);
    }

    std::wstring text;
    if (drawInfo->itemID == static_cast<UINT>(-1))
    {
        const int textLength = GetWindowTextLengthW(drawInfo->hwndItem);
        text.resize(static_cast<size_t>((std::max)(0, textLength)) + 1);
        if (textLength > 0)
        {
            GetWindowTextW(drawInfo->hwndItem, text.data(), textLength + 1);
        }
        text.resize(static_cast<size_t>((std::max)(0, textLength)));
    }
    else
    {
        const int textLength = static_cast<int>(SendMessageW(drawInfo->hwndItem, CB_GETLBTEXTLEN, drawInfo->itemID, 0));
        if (textLength >= 0)
        {
            text.resize(static_cast<size_t>(textLength) + 1);
            if (textLength > 0)
            {
                SendMessageW(drawInfo->hwndItem, CB_GETLBTEXT, drawInfo->itemID, reinterpret_cast<LPARAM>(text.data()));
            }
            text.resize(static_cast<size_t>(textLength));
        }
    }

    RECT textRect = drawInfo->rcItem;
    textRect.left += 10;
    textRect.right -= isEditItem ? 32 : 10;
    SetBkMode(drawInfo->hDC, TRANSPARENT);
    SetTextColor(drawInfo->hDC, textColor);
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(drawInfo->hwndItem, WM_GETFONT, 0, 0));
    if (!font)
    {
        font = gTheme.uiFont;
    }
    HGDIOBJ oldFont = font ? SelectObject(drawInfo->hDC, font) : nullptr;
    DrawTextW(drawInfo->hDC, text.c_str(), -1, &textRect,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (oldFont)
    {
        SelectObject(drawInfo->hDC, oldFont);
    }
}
