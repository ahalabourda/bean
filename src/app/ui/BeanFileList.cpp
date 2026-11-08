#include "app/ui/BeanFileList.h"
#include "app/ui/ThemeResources.h"
#include <algorithm>
#include <cstdlib>
#include <utility>
#include <memory>

namespace
{
struct BeanFileListState
{
    BeanFileListModel model;
    BeanFileListKind kind = BeanFileListKind::Recordings;
    int scrollOffset = 0;
    bool draggingScrollbar = false;
    int dragOffset = 0;
};

LRESULT CALLBACK BeanFileListSubclassProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
constexpr int kBeanFileListHeaderHeight = 28;

BeanFileListState *GetBeanFileListState(HWND hwnd)
{
    DWORD_PTR state = 0;
    return GetWindowSubclass(hwnd, BeanFileListSubclassProc, 1, &state) ? reinterpret_cast<BeanFileListState *>(state)
                                                                        : nullptr;
}

int BeanFileListHeaderHeightFor(const BeanFileListState &state)
{
    return state.kind == BeanFileListKind::Participants ? 0 : kBeanFileListHeaderHeight;
}

int &BeanFileListSelection(BeanFileListState &state)
{
    return state.model.selection();
}
size_t BeanFileListItemCount(const BeanFileListState &state)
{
    return state.model.count();
}
COLORREF BeanFileListSelectionBackground(const BeanFileListState &state)
{
    return GetForegroundWindow() == state.model.owner ? kColorListSelection : kThemeColors.listSelectionInactive;
}

int BeanFileListScrollRows(const BeanFileListState &state, int clientHeight)
{
    const int contentHeight = (std::max)(0, clientHeight - BeanFileListHeaderHeightFor(state));
    return (std::max)(1, contentHeight / kBeanFileListRowHeight);
}

int BeanFileListVisibleRows(const BeanFileListState &state, int clientHeight)
{
    const int contentHeight = (std::max)(0, clientHeight - BeanFileListHeaderHeightFor(state));
    return (std::max)(1, (contentHeight + kBeanFileListRowHeight - 1) / kBeanFileListRowHeight);
}

bool BeanFileListNeedsScrollbar(const BeanFileListState &state, int clientHeight)
{
    return static_cast<int>(BeanFileListItemCount(state)) > BeanFileListScrollRows(state, clientHeight);
}

int BeanFileListScrollbarGutter(const BeanFileListState &state, int clientHeight)
{
    if (state.kind == BeanFileListKind::Participants && !BeanFileListNeedsScrollbar(state, clientHeight))
    {
        return 0;
    }
    return kBeanFileListScrollbarWidth;
}

std::vector<int> BeanFileListColumnWidths(HWND hwnd, const BeanFileListState &state)
{
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int contentWidth =
        (std::max)(100, static_cast<int>(rc.right) - BeanFileListScrollbarGutter(state, rc.bottom));
    std::vector<int> widths;
    if (state.kind == BeanFileListKind::Participants)
    {
        widths = {contentWidth};
    }
    else if (state.kind == BeanFileListKind::Recordings)
    {
        const int dungeonWidth = (std::max)(120, contentWidth * 40 / 100);
        const int keyWidth = (std::max)(56, contentWidth * 11 / 100);
        constexpr int actionWidth = 38;
        const int lengthWidth = (std::max)(78, contentWidth * 16 / 100);
        const int dateWidth = (std::max)(84, contentWidth - dungeonWidth - keyWidth - lengthWidth - actionWidth);
        widths = {dungeonWidth, keyWidth, lengthWidth, dateWidth, actionWidth};
    }
    else
    {
        const int typeWidth = (std::max)(76, contentWidth * 10 / 100);
        const int dateWidth = (std::max)(130, contentWidth * 23 / 100);
        const int nameWidth = (std::max)(220, contentWidth - typeWidth - dateWidth);
        widths = {typeWidth, nameWidth, dateWidth};
    }
    int totalWidth = 0;
    for (const int width : widths)
    {
        totalWidth += width;
    }
    if (totalWidth > contentWidth)
    {
        int assignedWidth = 0;
        for (size_t index = 0; index + 1 < widths.size(); ++index)
        {
            widths[index] = (std::max)(1, widths[index] * contentWidth / totalWidth);
            assignedWidth += widths[index];
        }
        widths.back() = (std::max)(1, contentWidth - assignedWidth);
    }
    return widths;
}

bool BeanFileListActionHit(const BeanFileListState &state, HWND hwnd, int x, int y)
{
    if (state.kind != BeanFileListKind::Recordings)
    {
        return false;
    }

    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
    const int clientHeight = static_cast<int>(clientRect.bottom);
    const int contentWidth = clientRect.right - BeanFileListScrollbarGutter(state, clientHeight);
    const int headerHeight = BeanFileListHeaderHeightFor(state);
    if (x < 0 || x >= contentWidth || y < headerHeight)
    {
        return false;
    }

    const int row = (y - headerHeight) / kBeanFileListRowHeight;
    const int index = state.scrollOffset + row;
    if (row < 0 || index < 0 || static_cast<size_t>(index) >= BeanFileListItemCount(state))
    {
        return false;
    }

    const auto widths = BeanFileListColumnWidths(hwnd, state);
    return !widths.empty() && x >= contentWidth - widths.back();
}

std::vector<std::wstring> BeanFileListHeaders(BeanFileListKind kind)
{
    if (kind == BeanFileListKind::Participants)
    {
        return {};
    }
    return kind == BeanFileListKind::Recordings
               ? std::vector<std::wstring>{L"Dungeon", L"Level", L"Duration", L"Date", L""}
               : std::vector<std::wstring>{L"Type", L"Name", L"Date"};
}

bool BeanFileListColumnCentered(BeanFileListKind kind, size_t column)
{
    return kind == BeanFileListKind::YouTube ? column == 2 : column > 0;
}

void DrawBeanFileListText(HDC dc, const RECT &rect, const std::wstring &text, bool centered, COLORREF color, HFONT font)
{
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    RECT textRect = rect;
    textRect.left += centered ? 3 : 8;
    textRect.right -= centered ? 3 : 6;
    DrawTextW(dc, text.c_str(), -1, &textRect,
              (centered ? DT_CENTER : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (oldFont)
    {
        SelectObject(dc, oldFont);
    }
}

void DrawBeanFileList(HWND hwnd, HDC dc)
{
    BeanFileListState *state = GetBeanFileListState(hwnd);
    if (!state || !state->model.count || !dc)
    {
        return;
    }
    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
    HBRUSH backgroundBrush = CreateSolidBrush(kColorListRow);
    if (backgroundBrush)
    {
        FillRect(dc, &clientRect, backgroundBrush);
        DeleteObject(backgroundBrush);
    }

    const auto widths = BeanFileListColumnWidths(hwnd, *state);
    const auto headers = BeanFileListHeaders(state->kind);
    const int clientHeight = static_cast<int>(clientRect.bottom);
    const int scrollbarGutter = BeanFileListScrollbarGutter(*state, clientHeight);
    const int contentWidth = clientRect.right - scrollbarGutter;
    const int headerHeight = BeanFileListHeaderHeightFor(*state);
    if (headerHeight > 0)
    {
        HBRUSH headerBrush = CreateSolidBrush(kColorInputBg);
        if (headerBrush)
        {
            RECT headerRect{0, 0, contentWidth, headerHeight};
            FillRect(dc, &headerRect, headerBrush);
            DeleteObject(headerBrush);
        }
    }

    const HFONT font = gTheme.recordingsFont ? gTheme.recordingsFont : gTheme.uiFont;
    int columnLeft = 0;
    for (size_t column = 0; column < headers.size(); ++column)
    {
        RECT cell{columnLeft, 0, columnLeft + widths[column], headerHeight};
        DrawBeanFileListText(dc, cell, headers[column], BeanFileListColumnCentered(state->kind, column),
                             kColorTextMuted, font);
        HBRUSH lineBrush = CreateSolidBrush(kColorListGrid);
        if (lineBrush)
        {
            RECT line{cell.right - 1, 0, cell.right, clientRect.bottom};
            FillRect(dc, &line, lineBrush);
            DeleteObject(lineBrush);
        }
        columnLeft += widths[column];
    }

    const size_t itemCount = BeanFileListItemCount(*state);
    const int visibleRows = BeanFileListVisibleRows(*state, clientHeight);
    const int maxOffset = (std::max)(0, static_cast<int>(itemCount) - BeanFileListScrollRows(*state, clientHeight));
    state->scrollOffset = (std::clamp)(state->scrollOffset, 0, maxOffset);
    const int selectedIndex = BeanFileListSelection(*state);

    for (int row = 0; row < visibleRows; ++row)
    {
        const size_t itemIndex = static_cast<size_t>(state->scrollOffset + row);
        if (itemIndex >= itemCount)
        {
            break;
        }
        const int top = headerHeight + row * kBeanFileListRowHeight;
        const bool selected = static_cast<int>(itemIndex) == selectedIndex;
        const COLORREF rowColor = selected ? BeanFileListSelectionBackground(*state)
                                           : ((itemIndex % 2 == 0) ? kColorListRow : kColorListRowAlt);
        HBRUSH rowBrush = CreateSolidBrush(rowColor);
        if (rowBrush)
        {
            RECT rowRect{0, top, contentWidth, top + kBeanFileListRowHeight};
            FillRect(dc, &rowRect, rowBrush);
            DeleteObject(rowBrush);
        }

        const auto display = state->model.row(itemIndex);
        if (display.cells.empty())
            continue;
        if (state->kind == BeanFileListKind::Participants)
        {
            const auto &displayText = display.cells.front();
            const int iconIndex = display.iconIndex;
            const int iconLeft = 6;
            const int iconTop = top + (kBeanFileListRowHeight - kSpecIconCanvasSizePx) / 2;
            if (iconIndex != I_IMAGENONE && display.icons)
            {
                ImageList_Draw(display.icons, iconIndex, dc, iconLeft, iconTop, ILD_TRANSPARENT);
            }
            RECT textRect{iconLeft + kSpecIconCanvasSizePx + 2, top, contentWidth, top + kBeanFileListRowHeight};
            DrawBeanFileListText(dc, textRect, displayText, false, display.accent, font);
        }
        else
        {
            const auto &cells = display.cells;
            columnLeft = 0;
            for (size_t column = 0; column < cells.size(); ++column)
            {
                RECT cell{columnLeft, top, columnLeft + widths[column], top + kBeanFileListRowHeight};
                if (state->kind == BeanFileListKind::Recordings && column == cells.size() - 1)
                {
                    DrawBeanFileListText(dc, cell, L"\x2702", true, RGB(255, 255, 255),
                                         gTheme.scissorsFont ? gTheme.scissorsFont : font);
                    columnLeft += widths[column];
                    continue;
                }
                COLORREF textColor = kColorTextPrimary;
                if (state->kind == BeanFileListKind::Recordings && column == 1 && !selected)
                    textColor = display.accent;
                DrawBeanFileListText(dc, cell, cells[column], BeanFileListColumnCentered(state->kind, column),
                                     textColor, font);
                columnLeft += widths[column];
            }
        }
        HBRUSH gridBrush = CreateSolidBrush(kColorListGrid);
        if (gridBrush)
        {
            RECT line{0, top + kBeanFileListRowHeight - 1, contentWidth, top + kBeanFileListRowHeight};
            FillRect(dc, &line, gridBrush);
            DeleteObject(gridBrush);
        }
    }

    if (scrollbarGutter > 0)
    {
        HBRUSH scrollbarTrack = CreateSolidBrush(kThemeColors.scrollbarTrack);
        if (scrollbarTrack)
        {
            RECT track{contentWidth, 0, clientRect.right, clientRect.bottom};
            FillRect(dc, &track, scrollbarTrack);
            DeleteObject(scrollbarTrack);
        }
        if (maxOffset > 0)
        {
            const int trackHeight = clientHeight;
            const int scrollRows = BeanFileListScrollRows(*state, clientHeight);
            const int thumbHeight = (std::max)(
                24, (std::min)(trackHeight, trackHeight * scrollRows / (std::max)(1, static_cast<int>(itemCount))));
            const int travel = (std::max)(1, trackHeight - thumbHeight);
            const int thumbTop = travel * state->scrollOffset / maxOffset;
            const COLORREF thumbColor =
                state->draggingScrollbar ? kThemeColors.scrollbarThumbHover : kThemeColors.scrollbarThumb;
            HBRUSH thumbBrush = CreateSolidBrush(thumbColor);
            if (thumbBrush)
            {
                RECT thumb{contentWidth + 2, thumbTop + 2, clientRect.right - 2, thumbTop + thumbHeight - 2};
                FillRect(dc, &thumb, thumbBrush);
                DeleteObject(thumbBrush);
            }
        }
    }
    HBRUSH borderBrush = CreateSolidBrush(kColorInputBorder);
    if (borderBrush)
    {
        RECT topBorder{0, 0, clientRect.right, 1};
        RECT bottomBorder{0, clientRect.bottom - 1, clientRect.right, clientRect.bottom};
        RECT leftBorder{0, 0, 1, clientRect.bottom};
        RECT rightBorder{clientRect.right - 1, 0, clientRect.right, clientRect.bottom};
        FillRect(dc, &topBorder, borderBrush);
        FillRect(dc, &bottomBorder, borderBrush);
        FillRect(dc, &leftBorder, borderBrush);
        FillRect(dc, &rightBorder, borderBrush);
        DeleteObject(borderBrush);
    }
}

void NotifyBeanFileList(HWND hwnd, BeanFileListAction action, LPARAM value)
{
    if (const auto *state = GetBeanFileListState(hwnd))
        state->model.action(hwnd, action, static_cast<int>(value));
}

void EnsureBeanFileListSelectionVisible(HWND hwnd, BeanFileListState &state)
{
    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
    const int clientHeight = static_cast<int>(clientRect.bottom);
    const int visibleRows = BeanFileListScrollRows(state, clientHeight);
    const int selected = BeanFileListSelection(state);
    if (selected >= 0)
    {
        if (selected < state.scrollOffset)
        {
            state.scrollOffset = selected;
        }
        else if (selected >= state.scrollOffset + visibleRows)
        {
            state.scrollOffset = selected - visibleRows + 1;
        }
    }
    const int maxOffset = (std::max)(0, static_cast<int>(BeanFileListItemCount(state)) - visibleRows);
    state.scrollOffset = (std::clamp)(state.scrollOffset, 0, maxOffset);
}

void PaintBeanFileListBuffered(HWND hwnd, HDC target, const PAINTSTRUCT &paint)
{
    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
    const int width = static_cast<int>(clientRect.right);
    const int height = static_cast<int>(clientRect.bottom);
    if (width <= 0 || height <= 0)
    {
        return;
    }

    HDC buffer = CreateCompatibleDC(target);
    HBITMAP bitmap = buffer ? CreateCompatibleBitmap(target, width, height) : nullptr;
    if (!buffer || !bitmap)
    {
        if (bitmap)
        {
            DeleteObject(bitmap);
        }
        if (buffer)
        {
            DeleteDC(buffer);
        }
        DrawBeanFileList(hwnd, target);
        return;
    }

    const HGDIOBJ oldBitmap = SelectObject(buffer, bitmap);
    DrawBeanFileList(hwnd, buffer);
    const RECT &dirty = paint.rcPaint;
    BitBlt(target, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top, buffer, dirty.left,
           dirty.top, SRCCOPY);
    SelectObject(buffer, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(buffer);
}

LRESULT CALLBACK BeanFileListSubclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR)
{
    BeanFileListState *state = GetBeanFileListState(hwnd);
    if (!state)
    {
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }
    switch (message)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        PaintBeanFileListBuffered(hwnd, dc, paint);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_SIZE:
        EnsureBeanFileListSelectionVisible(hwnd, *state);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_GETDLGCODE: {
        LRESULT code = DefSubclassProc(hwnd, message, wParam, lParam) | DLGC_WANTARROWS;
        const MSG *keyMessage = reinterpret_cast<const MSG *>(lParam);
        if (keyMessage && keyMessage->message == WM_KEYDOWN && keyMessage->wParam == VK_RETURN)
        {
            code |= DLGC_WANTMESSAGE;
        }
        return code;
    }
    case WM_MOUSEWHEEL: {
        const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        const int lines = (std::max)(1, std::abs(delta) / WHEEL_DELTA);
        state->scrollOffset += delta > 0 ? -lines : lines;
        RECT clientRect{};
        GetClientRect(hwnd, &clientRect);
        const int maxOffset = (std::max)(0, static_cast<int>(BeanFileListItemCount(*state)) -
                                                BeanFileListScrollRows(*state, static_cast<int>(clientRect.bottom)));
        state->scrollOffset = (std::clamp)(state->scrollOffset, 0, maxOffset);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        SetFocus(hwnd);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const int clientHeight = static_cast<int>(rc.bottom);
        const int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        const int contentWidth = rc.right - BeanFileListScrollbarGutter(*state, clientHeight);
        const size_t itemCount = BeanFileListItemCount(*state);
        const int visibleRows = BeanFileListScrollRows(*state, clientHeight);
        const int maxOffset = (std::max)(0, static_cast<int>(itemCount) - visibleRows);
        if (x >= contentWidth && maxOffset > 0)
        {
            const int trackHeight = clientHeight;
            const int thumbHeight = (std::max)(
                24, (std::min)(trackHeight, trackHeight * visibleRows / (std::max)(1, static_cast<int>(itemCount))));
            const int travel = (std::max)(1, trackHeight - thumbHeight);
            const int thumbTop = travel * state->scrollOffset / maxOffset;
            if (y >= thumbTop && y < thumbTop + thumbHeight)
            {
                state->draggingScrollbar = true;
                state->dragOffset = y - thumbTop;
                SetCapture(hwnd);
            }
            else
            {
                state->scrollOffset += y < thumbTop ? -visibleRows : visibleRows;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        const int headerHeight = BeanFileListHeaderHeightFor(*state);
        if (y >= headerHeight && x < contentWidth)
        {
            const int row = (y - headerHeight) / kBeanFileListRowHeight;
            const int index = state->scrollOffset + row;
            if (row >= 0 && index >= 0 && static_cast<size_t>(index) < itemCount)
            {
                const bool clickedAction = BeanFileListActionHit(*state, hwnd, x, y);
                if (clickedAction)
                {
                    if (BeanFileListSelection(*state) != index)
                    {
                        BeanFileListSelection(*state) = index;
                        NotifyBeanFileList(hwnd, BeanFileListAction::Selection, index);
                    }
                    NotifyBeanFileList(hwnd, BeanFileListAction::Clip, index);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                if (BeanFileListSelection(*state) != index)
                {
                    BeanFileListSelection(*state) = index;
                    NotifyBeanFileList(hwnd, BeanFileListAction::Selection, index);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        if (y < headerHeight && x < contentWidth)
        {
            const auto widths = BeanFileListColumnWidths(hwnd, *state);
            int left = 0;
            for (size_t column = 0; column < widths.size(); ++column)
            {
                if (x >= left && x < left + widths[column])
                {
                    NotifyBeanFileList(hwnd, BeanFileListAction::Sort, static_cast<LPARAM>(column));
                    break;
                }
                left += widths[column];
            }
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (state->draggingScrollbar)
        {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int clientHeight = static_cast<int>(rc.bottom);
            const int itemCount = static_cast<int>(BeanFileListItemCount(*state));
            const int visibleRows = BeanFileListScrollRows(*state, clientHeight);
            const int maxOffset = (std::max)(0, itemCount - visibleRows);
            const int thumbHeight =
                (std::max)(24, (std::min)(clientHeight, clientHeight * visibleRows / (std::max)(1, itemCount)));
            const int travel = (std::max)(1, clientHeight - thumbHeight);
            const int y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            state->scrollOffset = (std::clamp)((y - state->dragOffset) * maxOffset / travel, 0, maxOffset);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        {
            POINT cursor{};
            GetCursorPos(&cursor);
            ScreenToClient(hwnd, &cursor);
            SetCursor(LoadCursorW(
                nullptr,
                MAKEINTRESOURCEW(BeanFileListActionHit(*state, hwnd, cursor.x, cursor.y) ? IDC_HAND : IDC_ARROW)));
        }
        return 0;
    case WM_SETCURSOR: {
        if (LOWORD(lParam) == HTCLIENT)
        {
            POINT cursor{};
            GetCursorPos(&cursor);
            ScreenToClient(hwnd, &cursor);
            SetCursor(LoadCursorW(
                nullptr,
                MAKEINTRESOURCEW(BeanFileListActionHit(*state, hwnd, cursor.x, cursor.y) ? IDC_HAND : IDC_ARROW)));
            return TRUE;
        }
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }
    case WM_LBUTTONUP:
        if (state->draggingScrollbar)
        {
            state->draggingScrollbar = false;
            ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_KEYDOWN: {
        const int itemCount = static_cast<int>(BeanFileListItemCount(*state));
        if (itemCount <= 0)
        {
            return 0;
        }
        int &selected = BeanFileListSelection(*state);
        if (wParam == VK_RETURN)
        {
            if (selected >= 0 && selected < itemCount)
            {
                NotifyBeanFileList(hwnd, BeanFileListAction::Open, selected);
            }
            return 0;
        }
        int next = selected < 0 ? 0 : selected;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const int visibleRows = BeanFileListScrollRows(*state, static_cast<int>(rc.bottom));
        if (wParam == VK_UP)
            next -= 1;
        else if (wParam == VK_DOWN)
            next += 1;
        else if (wParam == VK_PRIOR)
            next -= visibleRows;
        else if (wParam == VK_NEXT)
            next += visibleRows;
        else if (wParam == VK_HOME)
            next = 0;
        else if (wParam == VK_END)
            next = itemCount - 1;
        else
            break;
        next = (std::clamp)(next, 0, itemCount - 1);
        if (selected != next)
        {
            selected = next;
            EnsureBeanFileListSelectionVisible(hwnd, *state);
            NotifyBeanFileList(hwnd, BeanFileListAction::Selection, selected);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        const int y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        if (y >= BeanFileListHeaderHeightFor(*state))
        {
            const int row = (y - BeanFileListHeaderHeightFor(*state)) / kBeanFileListRowHeight;
            const int index = state->scrollOffset + row;
            if (index >= 0 && static_cast<size_t>(index) < BeanFileListItemCount(*state))
            {
                NotifyBeanFileList(hwnd, BeanFileListAction::Open, index);
            }
        }
        return 0;
    }
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, BeanFileListSubclassProc, 1);
        delete state;
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

} // namespace

HWND CreateBeanFileListControl(HWND parent, int controlId, BeanFileListKind kind, BeanFileListModel model)
{
    if (!parent || !model.count || !model.row || !model.selection || !model.action)
    {
        return nullptr;
    }
    HWND list = CreateWindowExW(0, L"STATIC", L"", WS_VISIBLE | WS_CHILD | WS_TABSTOP | SS_NOTIFY, 0, 0, 10, 10, parent,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(controlId)), nullptr, nullptr);
    if (!list)
    {
        return nullptr;
    }
    auto state = std::make_unique<BeanFileListState>();
    state->model = std::move(model);
    state->kind = kind;
    if (!SetWindowSubclass(list, BeanFileListSubclassProc, 1, reinterpret_cast<DWORD_PTR>(state.get())))
    {
        DestroyWindow(list);
        return nullptr;
    }
    state.release();
    return list;
}

void RefreshBeanFileList(HWND list)
{
    if (list)
    {
        InvalidateRect(list, nullptr, FALSE);
    }
}

int GetBeanFileListSelectedIndex(HWND list)
{
    const BeanFileListState *state = GetBeanFileListState(list);
    return state && state->model.selection ? BeanFileListSelection(*const_cast<BeanFileListState *>(state)) : -1;
}

namespace
{

}
