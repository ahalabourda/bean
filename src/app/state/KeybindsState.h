#pragma once
#include <windows.h>
#include <commctrl.h>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "app/ui/ThemeResources.h"

struct KeybindsState
{
    HWND keybindsTabButton = nullptr;
    HWND keybindsPanel = nullptr;
    std::array<HWND, 3> keybindValueLabels{};
    std::array<HWND, 3> keybindRebindButtons{};
    std::array<HWND, 3> keybindUnbindButtons{};
    std::optional<int> listeningKeybindIndex;
};
