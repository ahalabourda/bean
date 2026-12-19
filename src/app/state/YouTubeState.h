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
#include "app/AppRecordingHelpers.h"

struct YouTubeState
{
    HWND tabButton = nullptr;
    HWND panel = nullptr;
    HWND label = nullptr;
    HWND mediaList = nullptr;
    HWND uploadProgress = nullptr;
    HWND uploadStatus = nullptr;
    HWND linkButton = nullptr;
    HWND unlinkButton = nullptr;
    HWND unlinkConfirmLabel = nullptr;
    HWND unlinkYesButton = nullptr;
    HWND unlinkNoButton = nullptr;
    HWND linkStatus = nullptr;
    HWND accountLabel = nullptr;
    HWND accountLink = nullptr;
    HWND titleEdit = nullptr;
    HWND privacyCombo = nullptr;
    HWND uploadButton = nullptr;
    std::vector<YouTubeMediaFile> mediaItems;
    int mediaSelectedIndex = -1;
    enum class YouTubeSortColumn
    {
        Type = 0,
        Name = 1,
        Date = 2
    };
    YouTubeSortColumn sortColumn = YouTubeSortColumn::Date;
    bool sortAscending = false;
    std::atomic<bool> busy{false};
    bool oAuthConfigured = false;
    bool linked = false;
    bool unlinkConfirmPending = false;
    std::wstring lastVideoUrl;
    int uploadPercent = -1;
    std::wstring uploadStatusText;
    RECT uploadLinkBounds{};
};
