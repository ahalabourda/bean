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

struct ChatPrivacyState
{
    HWND privacyTabButton = nullptr;
    HWND privacyPanel = nullptr;
    HWND blockerWidthEdit = nullptr;
    HWND blockerHeightEdit = nullptr;
    HWND blockerAnchorCombo = nullptr;
    HWND blockerEnabledCheck = nullptr;
    HWND blockerImageBlankRadio = nullptr;
    HWND blockerImageCustomRadio = nullptr;
    HWND blockerImageImportButton = nullptr;
    HWND blockerImageOpenFolderButton = nullptr;
    HWND blockerImageCombo = nullptr;
    HWND preview = nullptr;
    HBITMAP previewFrameBitmap = nullptr;
    int previewFrameWidth = 0;
    int previewFrameHeight = 0;
    int previewSourceWidth = 1920;
    int previewSourceHeight = 1080;
    bool previewFrameValid = false;
    std::optional<std::chrono::steady_clock::time_point> previewLastCaptureAt;
    std::optional<std::chrono::steady_clock::time_point> previewLastInvalidateAt;
    bool blockerAutoSaveArmed = false;
    bool blockerSettingsDirty = false;
    bool blockerAspectAdjusting = false;
    int blockerCustomSourceWidth = 0;
    int blockerCustomSourceHeight = 0;
};
