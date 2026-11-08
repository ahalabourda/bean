#include "app/ui/BeanTextBox.h"
#include "app/ui/ThemeResources.h"
#include <algorithm>
#include <cstring>
#include <cwctype>
#include <vector>

namespace
{
struct BeanTextBoxState
{
    std::wstring text;
    size_t caret = 0;
    size_t anchor = 0;
    std::wstring undoText;
    size_t undoCaret = 0;
    size_t undoAnchor = 0;
    bool hasUndo = false;
    bool numberOnly = false;
    bool multiline = false;
    bool readOnly = false;
    std::wstring placeholder;
    bool selecting = false;
    bool caretVisible = true;
    int scrollX = 0;
    int scrollY = 0;
    bool draggingVerticalScrollbar = false;
    int verticalScrollDragOffset = 0;
    HFONT font = nullptr;
    DWORD lastClickTime = 0;
    POINT lastClickPoint{};
    int clickCount = 0;
};

constexpr wchar_t kBeanTextBoxClassName[] = L"Bean.TextBox";
constexpr UINT_PTR kBeanTextBoxCaretTimerId = 1;

BeanTextBoxState *GetBeanTextBoxState(HWND hwnd)
{
    return reinterpret_cast<BeanTextBoxState *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
}

size_t BeanTextBoxSelectionStart(const BeanTextBoxState &state)
{
    return (std::min)(state.caret, state.anchor);
}

size_t BeanTextBoxSelectionEnd(const BeanTextBoxState &state)
{
    return (std::max)(state.caret, state.anchor);
}

void NotifyBeanTextBoxChanged(HWND hwnd)
{
    HWND parent = GetParent(hwnd);
    if (parent)
    {
        SendMessageW(parent, WM_COMMAND, MAKEWPARAM(static_cast<WORD>(GetDlgCtrlID(hwnd)), EN_CHANGE),
                     reinterpret_cast<LPARAM>(hwnd));
    }
}

void BeanTextBoxSaveUndo(BeanTextBoxState &state)
{
    state.undoText = state.text;
    state.undoCaret = state.caret;
    state.undoAnchor = state.anchor;
    state.hasUndo = true;
}

bool BeanTextBoxReplaceSelection(BeanTextBoxState &state, std::wstring replacement)
{
    if (state.numberOnly)
    {
        replacement.erase(std::remove_if(replacement.begin(), replacement.end(),
                                         [](wchar_t character) { return character < L'0' || character > L'9'; }),
                          replacement.end());
    }
    const size_t start = BeanTextBoxSelectionStart(state);
    const size_t end = BeanTextBoxSelectionEnd(state);
    if (start == end && replacement.empty())
    {
        return false;
    }
    BeanTextBoxSaveUndo(state);
    state.text.replace(start, end - start, replacement);
    state.caret = start + replacement.size();
    state.anchor = state.caret;
    return true;
}

void BeanTextBoxCopySelection(HWND hwnd, const BeanTextBoxState &state)
{
    const size_t start = BeanTextBoxSelectionStart(state);
    const size_t end = BeanTextBoxSelectionEnd(state);
    if (start == end || !OpenClipboard(hwnd))
    {
        return;
    }
    EmptyClipboard();
    const size_t byteCount = (end - start + 1) * sizeof(wchar_t);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, byteCount);
    if (data)
    {
        void *destination = GlobalLock(data);
        if (destination)
        {
            std::memcpy(destination, state.text.data() + start, (end - start) * sizeof(wchar_t));
            static_cast<wchar_t *>(destination)[end - start] = L'\0';
            GlobalUnlock(data);
            SetClipboardData(CF_UNICODETEXT, data);
            data = nullptr;
        }
    }
    if (data)
    {
        GlobalFree(data);
    }
    CloseClipboard();
}

std::wstring BeanTextBoxClipboardText()
{
    std::wstring value;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(nullptr))
    {
        return value;
    }
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (data)
    {
        const auto *source = static_cast<const wchar_t *>(GlobalLock(data));
        if (source)
        {
            value = source;
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return value;
}

int BeanTextBoxMeasureWidth(HDC dc, const std::wstring &text, size_t length)
{
    if (!dc || length == 0)
    {
        return 0;
    }
    SIZE size{};
    GetTextExtentPoint32W(dc, text.data(), static_cast<int>(length), &size);
    return size.cx;
}

size_t BeanTextBoxHitTest(HWND hwnd, BeanTextBoxState &state, int x)
{
    HDC dc = GetDC(hwnd);
    if (!dc)
    {
        return state.text.size();
    }
    HFONT font = state.font ? state.font : gTheme.uiFont;
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
    const int contentLeft = 8;
    const int contentRight = (std::max)(contentLeft, static_cast<int>(clientRect.right) - 8);
    const int contentX = (std::clamp)(x, contentLeft, contentRight) - contentLeft + state.scrollX;
    size_t result = state.text.size();
    for (size_t index = 0; index < state.text.size(); ++index)
    {
        const int left = BeanTextBoxMeasureWidth(dc, state.text, index);
        const int right = BeanTextBoxMeasureWidth(dc, state.text, index + 1);
        if (contentX < (left + right) / 2)
        {
            result = index;
            break;
        }
    }
    if (oldFont)
    {
        SelectObject(dc, oldFont);
    }
    ReleaseDC(hwnd, dc);
    return result;
}

int BeanTextBoxRegisterClick(BeanTextBoxState &state, int x, int y)
{
    const DWORD now = GetTickCount();
    const bool sameSequence = state.clickCount > 0 && now - state.lastClickTime <= GetDoubleClickTime() &&
                              std::abs(x - state.lastClickPoint.x) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
                              std::abs(y - state.lastClickPoint.y) <= GetSystemMetrics(SM_CYDOUBLECLK);
    state.clickCount = sameSequence && state.clickCount < 3 ? state.clickCount + 1 : 1;
    state.lastClickTime = now;
    state.lastClickPoint = POINT{x, y};
    return state.clickCount;
}

bool BeanTextBoxIsWordCharacter(wchar_t character)
{
    return (character >= L'A' && character <= L'Z') || (character >= L'a' && character <= L'z') ||
           (character >= L'0' && character <= L'9') || character == L'_';
}

void BeanTextBoxSelectWord(BeanTextBoxState &state, size_t hit)
{
    if (state.text.empty())
    {
        state.anchor = state.caret = 0;
        return;
    }
    size_t position = (std::min)(hit, state.text.size() - 1);
    const bool wordCharacter = BeanTextBoxIsWordCharacter(state.text[position]);
    size_t start = position;
    size_t end = position + 1;
    while (start > 0 && BeanTextBoxIsWordCharacter(state.text[start - 1]) == wordCharacter)
    {
        --start;
    }
    while (end < state.text.size() && BeanTextBoxIsWordCharacter(state.text[end]) == wordCharacter)
    {
        ++end;
    }
    state.anchor = start;
    state.caret = end;
}

void BeanTextBoxEnsureCaretVisible(HWND hwnd, BeanTextBoxState &state, HDC dc)
{
    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
    const int contentLeft = 8;
    const int contentRight = (std::max)(contentLeft, static_cast<int>(clientRect.right) - 8);
    const int caretX = contentLeft + BeanTextBoxMeasureWidth(dc, state.text, state.caret) - state.scrollX;
    if (caretX < contentLeft)
    {
        state.scrollX -= contentLeft - caretX;
    }
    else if (caretX > contentRight)
    {
        state.scrollX += caretX - contentRight;
    }
    const int textWidth = BeanTextBoxMeasureWidth(dc, state.text, state.text.size());
    const int maxScroll = (std::max)(0, textWidth - (contentRight - contentLeft));
    state.scrollX = (std::clamp)(state.scrollX, 0, maxScroll);
}

struct BeanTextBoxMultilineMetrics
{
    int trackTop = 1;
    int trackBottom = 1;
    int thumbHeight = 0;
    int thumbTravel = 0;
    int thumbTop = 1;
    int maxScroll = 0;
};

BeanTextBoxMultilineMetrics GetBeanTextBoxMultilineMetrics(HWND hwnd, BeanTextBoxState &state)
{
    BeanTextBoxMultilineMetrics result;
    HDC dc = GetDC(hwnd);
    if (!dc)
    {
        return result;
    }
    const HFONT font = state.font ? state.font : gTheme.uiFont;
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    const int textLeft = 8;
    const int textRight = (std::max)(textLeft, static_cast<int>(clientRect.right) - 14 - 2);
    const int textTop = 4;
    const int textBottom = (std::max)(textTop, static_cast<int>(clientRect.bottom) - 4);
    RECT measuredRect{textLeft, textTop, textRight, textTop};
    DrawTextW(dc, state.text.c_str(), static_cast<int>(state.text.size()), &measuredRect,
              DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_CALCRECT);
    const int textHeight = (std::max)(metrics.tmHeight, measuredRect.bottom - measuredRect.top);
    const int viewportHeight = (std::max)(1, textBottom - textTop);
    result.maxScroll = (std::max)(0, textHeight - viewportHeight);
    result.trackBottom = (std::max)(result.trackTop + 1, static_cast<int>(clientRect.bottom) - 1);
    const int trackHeight = result.trackBottom - result.trackTop;
    result.thumbHeight = (std::max)(18, trackHeight * viewportHeight / textHeight);
    result.thumbHeight = (std::min)(result.thumbHeight, trackHeight);
    result.thumbTravel = (std::max)(0, trackHeight - result.thumbHeight);
    result.thumbTop =
        result.trackTop + (result.maxScroll > 0 ? result.thumbTravel * state.scrollY / result.maxScroll : 0);
    if (oldFont)
    {
        SelectObject(dc, oldFont);
    }
    ReleaseDC(hwnd, dc);
    return result;
}

void DrawBeanTextBox(HWND hwnd, HDC dc)
{
    BeanTextBoxState *state = GetBeanTextBoxState(hwnd);
    if (!state || !dc)
    {
        return;
    }
    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
    HBRUSH backgroundBrush =
        CreateSolidBrush(IsWindowEnabled(hwnd) ? kColorInputBg : kThemeColors.controlDisabledBackground);
    if (backgroundBrush)
    {
        FillRect(dc, &clientRect, backgroundBrush);
        DeleteObject(backgroundBrush);
    }

    const COLORREF borderColor = !IsWindowEnabled(hwnd)
                                     ? kThemeColors.controlDisabledBorder
                                     : (GetFocus() == hwnd ? kThemeColors.accentBright : kColorInputBorder);
    HBRUSH borderBrush = CreateSolidBrush(borderColor);
    if (borderBrush)
    {
        RECT top{0, 0, clientRect.right, 1};
        RECT bottom{0, clientRect.bottom - 1, clientRect.right, clientRect.bottom};
        RECT left{0, 0, 1, clientRect.bottom};
        RECT right{clientRect.right - 1, 0, clientRect.right, clientRect.bottom};
        FillRect(dc, &top, borderBrush);
        FillRect(dc, &bottom, borderBrush);
        FillRect(dc, &left, borderBrush);
        FillRect(dc, &right, borderBrush);
        DeleteObject(borderBrush);
    }

    const int contentLeft = 8;
    const int contentRight = (std::max)(contentLeft, static_cast<int>(clientRect.right) - 8);
    const int contentTop = 1;
    const int contentBottom = (std::max)(contentTop, static_cast<int>(clientRect.bottom) - 1);
    const HFONT font = state->font ? state->font : gTheme.uiFont;
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    if (state->multiline)
    {
        const int scrollbarWidth = 14;
        const int textLeft = 8;
        const int textRight = (std::max)(textLeft, static_cast<int>(clientRect.right) - scrollbarWidth - 2);
        const int textTop = 4;
        const int textBottom = (std::max)(textTop, static_cast<int>(clientRect.bottom) - 4);
        RECT measuredRect{textLeft, textTop, textRight, textTop};
        DrawTextW(dc, state->text.c_str(), static_cast<int>(state->text.size()), &measuredRect,
                  DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_CALCRECT);
        const int textHeight = (std::max)(metrics.tmHeight, measuredRect.bottom - measuredRect.top);
        const int viewportHeight = (std::max)(1, textBottom - textTop);
        const int maxScroll = (std::max)(0, textHeight - viewportHeight);
        state->scrollY = (std::clamp)(state->scrollY, 0, maxScroll);

        const int savedDc = SaveDC(dc);
        IntersectClipRect(dc, textLeft, textTop, textRight, textBottom);
        SetWindowOrgEx(dc, 0, state->scrollY, nullptr);
        RECT textRect{textLeft, textTop, textRight, textTop + textHeight};
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, IsWindowEnabled(hwnd) ? kColorTextPrimary : kThemeColors.controlDisabledText);
        DrawTextW(dc, state->text.c_str(), static_cast<int>(state->text.size()), &textRect,
                  DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
        RestoreDC(dc, savedDc);

        if (maxScroll > 0)
        {
            const int trackLeft = static_cast<int>(clientRect.right) - scrollbarWidth;
            const int trackTop = 1;
            const int trackBottom = (std::max)(trackTop + 1, static_cast<int>(clientRect.bottom) - 1);
            HBRUSH trackBrush = CreateSolidBrush(kThemeColors.scrollbarTrack);
            if (trackBrush)
            {
                RECT trackRect{trackLeft, trackTop, static_cast<int>(clientRect.right), trackBottom};
                FillRect(dc, &trackRect, trackBrush);
                DeleteObject(trackBrush);
            }
            const int trackHeight = trackBottom - trackTop;
            const int thumbHeight = (std::max)(18, trackHeight * viewportHeight / textHeight);
            const int thumbTravel = (std::max)(0, trackHeight - thumbHeight);
            const int thumbTop = trackTop + (maxScroll > 0 ? thumbTravel * state->scrollY / maxScroll : 0);
            HBRUSH thumbBrush = CreateSolidBrush(kThemeColors.scrollbarThumb);
            if (thumbBrush)
            {
                RECT thumbRect{trackLeft + 2, thumbTop, static_cast<int>(clientRect.right) - 2, thumbTop + thumbHeight};
                FillRect(dc, &thumbRect, thumbBrush);
                DeleteObject(thumbBrush);
            }
        }
        if (oldFont)
        {
            SelectObject(dc, oldFont);
        }
        return;
    }
    const int textTop = contentTop + (contentBottom - contentTop - metrics.tmHeight) / 2;
    BeanTextBoxEnsureCaretVisible(hwnd, *state, dc);

    const int savedDc = SaveDC(dc);
    IntersectClipRect(dc, contentLeft, contentTop, contentRight, contentBottom);
    const size_t selectionStart = BeanTextBoxSelectionStart(*state);
    const size_t selectionEnd = BeanTextBoxSelectionEnd(*state);
    if (selectionStart != selectionEnd)
    {
        const int selectionLeft =
            contentLeft + BeanTextBoxMeasureWidth(dc, state->text, selectionStart) - state->scrollX;
        const int selectionRight =
            contentLeft + BeanTextBoxMeasureWidth(dc, state->text, selectionEnd) - state->scrollX;
        HBRUSH selectionBrush = CreateSolidBrush(kColorListSelection);
        if (selectionBrush)
        {
            RECT selectionRect{selectionLeft, textTop, selectionRight, textTop + metrics.tmHeight};
            FillRect(dc, &selectionRect, selectionBrush);
            DeleteObject(selectionBrush);
        }
    }

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, IsWindowEnabled(hwnd) ? kColorTextPrimary : kThemeColors.controlDisabledText);
    const int textX = contentLeft - state->scrollX;
    if (!state->text.empty())
    {
        TextOutW(dc, textX, textTop, state->text.c_str(), static_cast<int>(state->text.size()));
    }
    else if (!state->placeholder.empty())
    {
        SetTextColor(dc, kColorTextMuted);
        TextOutW(dc, textX, textTop, state->placeholder.c_str(), static_cast<int>(state->placeholder.size()));
    }
    if (GetFocus() == hwnd && state->caretVisible)
    {
        const int caretX = contentLeft + BeanTextBoxMeasureWidth(dc, state->text, state->caret) - state->scrollX;
        HPEN caretPen = CreatePen(PS_SOLID, 1, kColorTextPrimary);
        HGDIOBJ oldPen = caretPen ? SelectObject(dc, caretPen) : nullptr;
        MoveToEx(dc, caretX, textTop, nullptr);
        LineTo(dc, caretX, textTop + metrics.tmHeight);
        if (oldPen)
        {
            SelectObject(dc, oldPen);
        }
        if (caretPen)
        {
            DeleteObject(caretPen);
        }
    }
    RestoreDC(dc, savedDc);
    if (oldFont)
    {
        SelectObject(dc, oldFont);
    }
}

void PaintBeanTextBoxBuffered(HWND hwnd, HDC target, const PAINTSTRUCT &paint)
{
    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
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
        DrawBeanTextBox(hwnd, target);
        return;
    }
    HGDIOBJ oldBitmap = SelectObject(buffer, bitmap);
    DrawBeanTextBox(hwnd, buffer);
    const RECT &dirty = paint.rcPaint;
    BitBlt(target, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top, buffer, dirty.left,
           dirty.top, SRCCOPY);
    SelectObject(buffer, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(buffer);
}

void BeanTextBoxInvalidate(HWND hwnd)
{
    InvalidateRect(hwnd, nullptr, FALSE);
}

LRESULT CALLBACK BeanTextBoxWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    BeanTextBoxState *state = GetBeanTextBoxState(hwnd);
    if (!state)
    {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    switch (message)
    {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        PaintBeanTextBoxBuffered(hwnd, dc, paint);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        DrawBeanTextBox(hwnd, reinterpret_cast<HDC>(wParam));
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTCHARS | DLGC_WANTARROWS;
    case WM_GETTEXTLENGTH:
        return static_cast<LRESULT>(state->text.size());
    case WM_GETTEXT: {
        const size_t capacity = static_cast<size_t>(wParam);
        if (capacity == 0 || !lParam)
        {
            return 0;
        }
        const size_t length = (std::min)(state->text.size(), capacity - 1);
        std::memcpy(reinterpret_cast<void *>(lParam), state->text.data(), length * sizeof(wchar_t));
        reinterpret_cast<wchar_t *>(lParam)[length] = L'\0';
        return static_cast<LRESULT>(length);
    }
    case WM_SETTEXT:
        state->text = lParam ? reinterpret_cast<const wchar_t *>(lParam) : L"";
        state->caret = state->anchor = state->text.size();
        state->scrollX = 0;
        state->scrollY = 0;
        state->hasUndo = false;
        NotifyBeanTextBoxChanged(hwnd);
        BeanTextBoxInvalidate(hwnd);
        return TRUE;
    case WM_SETFONT:
        state->font = reinterpret_cast<HFONT>(wParam);
        if (lParam)
        {
            BeanTextBoxInvalidate(hwnd);
            UpdateWindow(hwnd);
        }
        return 0;
    case WM_GETFONT:
        return reinterpret_cast<LRESULT>(state->font);
    case EM_SETSEL: {
        const size_t length = state->text.size();
        const size_t start =
            wParam == static_cast<WPARAM>(-1) ? length : (std::min)(static_cast<size_t>(wParam), length);
        const size_t end = lParam == static_cast<LPARAM>(-1) ? length : (std::min)(static_cast<size_t>(lParam), length);
        state->anchor = start;
        state->caret = end;
        state->caretVisible = true;
        BeanTextBoxInvalidate(hwnd);
        return 0;
    }
    case EM_GETSEL: {
        if (wParam)
            *reinterpret_cast<DWORD *>(wParam) = static_cast<DWORD>(state->anchor);
        if (lParam)
            *reinterpret_cast<DWORD *>(lParam) = static_cast<DWORD>(state->caret);
        return 0;
    }
    case EM_REPLACESEL: {
        const wchar_t *replacement = lParam ? reinterpret_cast<const wchar_t *>(lParam) : L"";
        if (BeanTextBoxReplaceSelection(*state, replacement))
        {
            NotifyBeanTextBoxChanged(hwnd);
            BeanTextBoxInvalidate(hwnd);
        }
        return 0;
    }
    case EM_SCROLLCARET:
        if (state->multiline)
        {
            state->scrollY = GetBeanTextBoxMultilineMetrics(hwnd, *state).maxScroll;
            BeanTextBoxInvalidate(hwnd);
        }
        return 0;
    case WM_COPY:
        BeanTextBoxCopySelection(hwnd, *state);
        return 0;
    case WM_CUT:
        if (state->readOnly)
        {
            return 0;
        }
        BeanTextBoxCopySelection(hwnd, *state);
        if (BeanTextBoxReplaceSelection(*state, L""))
        {
            NotifyBeanTextBoxChanged(hwnd);
            BeanTextBoxInvalidate(hwnd);
        }
        return 0;
    case WM_CLEAR:
        if (state->readOnly)
        {
            return 0;
        }
        if (BeanTextBoxReplaceSelection(*state, L""))
        {
            NotifyBeanTextBoxChanged(hwnd);
            BeanTextBoxInvalidate(hwnd);
        }
        return 0;
    case WM_PASTE: {
        if (state->readOnly)
        {
            return 0;
        }
        if (BeanTextBoxReplaceSelection(*state, BeanTextBoxClipboardText()))
        {
            NotifyBeanTextBoxChanged(hwnd);
            BeanTextBoxInvalidate(hwnd);
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (state->multiline)
        {
            const int wheelDelta = static_cast<short>(HIWORD(wParam));
            const BeanTextBoxMultilineMetrics metrics = GetBeanTextBoxMultilineMetrics(hwnd, *state);
            state->scrollY = (std::clamp)(state->scrollY - wheelDelta / 2, 0, metrics.maxScroll);
            BeanTextBoxInvalidate(hwnd);
            return 0;
        }
        break;
    case WM_SETFOCUS:
        state->caretVisible = true;
        SetTimer(hwnd, kBeanTextBoxCaretTimerId, 500, nullptr);
        BeanTextBoxInvalidate(hwnd);
        return 0;
    case WM_KILLFOCUS:
        KillTimer(hwnd, kBeanTextBoxCaretTimerId);
        state->selecting = false;
        BeanTextBoxInvalidate(hwnd);
        return 0;
    case WM_TIMER:
        if (wParam == kBeanTextBoxCaretTimerId)
        {
            state->caretVisible = !state->caretVisible;
            BeanTextBoxInvalidate(hwnd);
            return 0;
        }
        break;
    case WM_LBUTTONDOWN: {
        const int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        if (state->multiline)
        {
            RECT clientRect{};
            GetClientRect(hwnd, &clientRect);
            const BeanTextBoxMultilineMetrics metrics = GetBeanTextBoxMultilineMetrics(hwnd, *state);
            const int scrollbarLeft = static_cast<int>(clientRect.right) - 14;
            if (x >= scrollbarLeft && metrics.maxScroll > 0)
            {
                if (y >= metrics.thumbTop && y < metrics.thumbTop + metrics.thumbHeight)
                {
                    state->draggingVerticalScrollbar = true;
                    state->verticalScrollDragOffset = y - metrics.thumbTop;
                    SetCapture(hwnd);
                }
                else
                {
                    const int page = (std::max)(1, static_cast<int>(clientRect.bottom) - 8);
                    state->scrollY += y < metrics.thumbTop ? -page : page;
                    state->scrollY = (std::clamp)(state->scrollY, 0, metrics.maxScroll);
                    BeanTextBoxInvalidate(hwnd);
                }
                return 0;
            }
        }
        const int clickCount = BeanTextBoxRegisterClick(*state, x, y);
        SetFocus(hwnd);
        const size_t hit = BeanTextBoxHitTest(hwnd, *state, x);
        if (clickCount == 2)
        {
            BeanTextBoxSelectWord(*state, hit);
            state->selecting = false;
            state->caretVisible = true;
            BeanTextBoxInvalidate(hwnd);
            return 0;
        }
        if (clickCount >= 3)
        {
            state->anchor = 0;
            state->caret = state->text.size();
            state->selecting = false;
            state->caretVisible = true;
            BeanTextBoxInvalidate(hwnd);
            return 0;
        }
        if ((GetKeyState(VK_SHIFT) & 0x8000) == 0)
        {
            state->anchor = hit;
        }
        state->caret = hit;
        state->selecting = true;
        state->caretVisible = true;
        SetCapture(hwnd);
        BeanTextBoxInvalidate(hwnd);
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        const int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        const int clickCount = BeanTextBoxRegisterClick(*state, x, y);
        SetFocus(hwnd);
        const size_t hit = BeanTextBoxHitTest(hwnd, *state, x);
        if (clickCount >= 3)
        {
            state->anchor = 0;
            state->caret = state->text.size();
        }
        else
        {
            BeanTextBoxSelectWord(*state, hit);
        }
        state->selecting = false;
        state->caretVisible = true;
        BeanTextBoxInvalidate(hwnd);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (state->draggingVerticalScrollbar && GetCapture() == hwnd)
        {
            const BeanTextBoxMultilineMetrics metrics = GetBeanTextBoxMultilineMetrics(hwnd, *state);
            const int trackPosition = static_cast<int>(static_cast<short>(HIWORD(lParam))) -
                                      state->verticalScrollDragOffset - metrics.trackTop;
            const int clampedPosition = (std::clamp)(trackPosition, 0, metrics.thumbTravel);
            state->scrollY = metrics.thumbTravel > 0 ? clampedPosition * metrics.maxScroll / metrics.thumbTravel : 0;
            BeanTextBoxInvalidate(hwnd);
            return 0;
        }
        if (state->selecting && GetCapture() == hwnd)
        {
            const size_t hit = BeanTextBoxHitTest(hwnd, *state, static_cast<int>(static_cast<short>(LOWORD(lParam))));
            state->caret = hit;
            state->caretVisible = true;
            BeanTextBoxInvalidate(hwnd);
        }
        return 0;
    case WM_LBUTTONUP:
        if (state->draggingVerticalScrollbar)
        {
            state->draggingVerticalScrollbar = false;
            if (GetCapture() == hwnd)
            {
                ReleaseCapture();
            }
            BeanTextBoxInvalidate(hwnd);
            return 0;
        }
        if (state->selecting)
        {
            state->selecting = false;
            if (GetCapture() == hwnd)
            {
                ReleaseCapture();
            }
            BeanTextBoxInvalidate(hwnd);
        }
        return 0;
    case WM_CAPTURECHANGED:
        state->draggingVerticalScrollbar = false;
        state->selecting = false;
        BeanTextBoxInvalidate(hwnd);
        return 0;
    case WM_KEYDOWN: {
        const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (control)
        {
            if (wParam == 'A')
            {
                state->anchor = 0;
                state->caret = state->text.size();
                BeanTextBoxInvalidate(hwnd);
                return 0;
            }
            if (wParam == 'C')
            {
                BeanTextBoxCopySelection(hwnd, *state);
                return 0;
            }
            if (wParam == 'X')
            {
                SendMessageW(hwnd, WM_CUT, 0, 0);
                return 0;
            }
            if (wParam == 'V')
            {
                SendMessageW(hwnd, WM_PASTE, 0, 0);
                return 0;
            }
            if (wParam == 'Z')
            {
                if (state->readOnly)
                {
                    return 0;
                }
                if (state->hasUndo)
                {
                    std::swap(state->text, state->undoText);
                    std::swap(state->caret, state->undoCaret);
                    std::swap(state->anchor, state->undoAnchor);
                    state->hasUndo = false;
                    NotifyBeanTextBoxChanged(hwnd);
                    BeanTextBoxInvalidate(hwnd);
                }
                return 0;
            }
        }
        if (wParam == VK_LEFT || wParam == VK_RIGHT || wParam == VK_HOME || wParam == VK_END)
        {
            const size_t selectionStart = BeanTextBoxSelectionStart(*state);
            const size_t selectionEnd = BeanTextBoxSelectionEnd(*state);
            if (!shift && selectionStart != selectionEnd)
            {
                state->caret = wParam == VK_LEFT || wParam == VK_HOME ? selectionStart : selectionEnd;
                state->anchor = state->caret;
            }
            else if (wParam == VK_LEFT)
            {
                if (state->caret > 0)
                    --state->caret;
            }
            else if (wParam == VK_RIGHT)
            {
                if (state->caret < state->text.size())
                    ++state->caret;
            }
            else if (wParam == VK_HOME)
            {
                state->caret = 0;
            }
            else
            {
                state->caret = state->text.size();
            }
            if (!shift)
            {
                state->anchor = state->caret;
            }
            state->caretVisible = true;
            BeanTextBoxInvalidate(hwnd);
            return 0;
        }
        if (state->readOnly)
            return 0;
        if (wParam == VK_BACK || wParam == VK_DELETE)
        {
            bool changed = false;
            if (BeanTextBoxSelectionStart(*state) != BeanTextBoxSelectionEnd(*state))
            {
                changed = BeanTextBoxReplaceSelection(*state, L"");
            }
            else if (wParam == VK_BACK && state->caret > 0)
            {
                state->anchor = state->caret - 1;
                changed = BeanTextBoxReplaceSelection(*state, L"");
            }
            else if (wParam == VK_DELETE && state->caret < state->text.size())
            {
                state->anchor = state->caret + 1;
                changed = BeanTextBoxReplaceSelection(*state, L"");
            }
            state->caretVisible = true;
            if (changed)
            {
                NotifyBeanTextBoxChanged(hwnd);
            }
            BeanTextBoxInvalidate(hwnd);
            return 0;
        }
        break;
    }
    case WM_CHAR:
        if (state->readOnly)
        {
            return 0;
        }
        if (wParam == 1)
        {
            state->anchor = 0;
            state->caret = state->text.size();
            BeanTextBoxInvalidate(hwnd);
            return 0;
        }
        if (wParam >= 32 && (!state->numberOnly || (wParam >= L'0' && wParam <= L'9')))
        {
            if (BeanTextBoxReplaceSelection(*state, std::wstring(1, static_cast<wchar_t>(wParam))))
            {
                state->caretVisible = true;
                NotifyBeanTextBoxChanged(hwnd);
                BeanTextBoxInvalidate(hwnd);
            }
        }
        return 0;
    case WM_NCDESTROY:
        KillTimer(hwnd, kBeanTextBoxCaretTimerId);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        delete state;
        return DefWindowProcW(hwnd, message, wParam, lParam);
    default:
        break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool EnsureBeanTextBoxClass()
{
    static bool registered = false;
    if (registered)
    {
        return true;
    }
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_DBLCLKS;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpfnWndProc = BeanTextBoxWndProc;
    windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(IDC_IBEAM));
    windowClass.lpszClassName = kBeanTextBoxClassName;
    if (!RegisterClassExW(&windowClass))
    {
        return false;
    }
    registered = true;
    return true;
}

} // namespace
HWND CreateBeanTextBox(HWND parent, int controlId, const wchar_t *initialText, LONG_PTR style, AppContext *ctx)
{
    if (!parent || !EnsureBeanTextBoxClass())
    {
        return nullptr;
    }
    const bool numberOnly = (style & ES_NUMBER) != 0;
    const bool multiline = (style & ES_MULTILINE) != 0;
    const bool readOnly = (style & ES_READONLY) != 0;
    style &= ~(WS_BORDER | WS_VSCROLL | WS_HSCROLL);
    HWND textBox =
        CreateWindowExW(0, kBeanTextBoxClassName, L"", static_cast<DWORD>(style), 0, 0, 10, 10, parent,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(controlId)), GetModuleHandleW(nullptr), nullptr);
    if (!textBox)
    {
        return nullptr;
    }
    BeanTextBoxState state;
    (void)ctx;
    state.text = initialText ? initialText : L"";
    state.caret = state.anchor = state.text.size();
    state.numberOnly = numberOnly;
    state.multiline = multiline;
    state.readOnly = readOnly;
    state.font = gTheme.uiFont;
    SetWindowLongPtrW(textBox, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(new BeanTextBoxState(std::move(state))));
    BeanTextBoxInvalidate(textBox);
    return textBox;
}

void SetBeanTextBoxPlaceholder(HWND hwnd, const wchar_t *placeholder)
{
    BeanTextBoxState *state = GetBeanTextBoxState(hwnd);
    if (!state)
    {
        return;
    }
    state->placeholder = placeholder ? placeholder : L"";
    BeanTextBoxInvalidate(hwnd);
}

bool CopyBeanTextBoxText(HWND hwnd)
{
    const BeanTextBoxState *state = GetBeanTextBoxState(hwnd);
    if (!state || !OpenClipboard(hwnd))
    {
        return false;
    }
    EmptyClipboard();
    const size_t byteCount = (state->text.size() + 1) * sizeof(wchar_t);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, byteCount);
    bool copied = false;
    if (data)
    {
        void *destination = GlobalLock(data);
        if (destination)
        {
            std::memcpy(destination, state->text.c_str(), byteCount);
            GlobalUnlock(data);
            if (SetClipboardData(CF_UNICODETEXT, data))
            {
                data = nullptr;
                copied = true;
            }
        }
    }
    if (data)
    {
        GlobalFree(data);
    }
    CloseClipboard();
    return copied;
}
