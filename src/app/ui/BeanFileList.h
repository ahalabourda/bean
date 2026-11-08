#pragma once
#include <windows.h>
#include <commctrl.h>
#include <functional>
#include <string>
#include <vector>
enum class BeanFileListKind
{
    Recordings,
    YouTube,
    Participants
};

inline constexpr int kBeanFileListRowHeight = 26;
inline constexpr int kBeanFileListScrollbarWidth = 14;
inline constexpr int kBeanParticipantVisibleRows = 5;
inline constexpr int kBeanParticipantListHeight = kBeanFileListRowHeight * kBeanParticipantVisibleRows;

enum class BeanFileListAction
{
    Selection,
    Sort,
    Open,
    Clip
};
struct BeanFileListRow
{
    std::vector<std::wstring> cells;
    COLORREF accent = RGB(228, 234, 246);
    HIMAGELIST icons = nullptr;
    int iconIndex = I_IMAGENONE;
};
struct BeanFileListModel
{
    HWND owner = nullptr;
    std::function<std::size_t()> count;
    std::function<int &()> selection;
    std::function<BeanFileListRow(std::size_t)> row;
    std::function<void(HWND, BeanFileListAction, int)> action;
};
HWND CreateBeanFileListControl(HWND parent, int controlId, BeanFileListKind kind, BeanFileListModel model);
void RefreshBeanFileList(HWND list);
int GetBeanFileListSelectedIndex(HWND list);
