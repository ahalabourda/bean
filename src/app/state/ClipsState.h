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
#include "app/ClipPreviewEngine.h"

struct ClipsState
{
    HWND tabButton = nullptr;
    HWND panel = nullptr;
    HWND sourceCombo = nullptr;
    HWND videoSurface = nullptr;
    HWND playPauseButton = nullptr;
    HWND timeline = nullptr;
    HWND positionText = nullptr;
    HWND volumeSlider = nullptr;
    HWND startEdit = nullptr;
    HWND endEdit = nullptr;
    HWND ffmpegWarning = nullptr;
    std::unique_ptr<ClipPreviewEngine> previewEngine;
    bool loaded = false;
    bool isPlaying = false;
    bool timelineScrubbing = false;
    bool timelineDragActive = false;
    bool volumeDragActive = false;
    bool resizeInProgress = false;
    enum class ClipExportStatus
    {
        Idle,
        Exporting,
        Success,
        Failure
    };
    ClipExportStatus exportStatus = ClipExportStatus::Idle;
    std::atomic<bool> exportInProgress{false};
    std::filesystem::path selectedSourcePath;
    std::filesystem::path loadedPath;
    std::vector<std::filesystem::path> clipSourceItems;
    int durationMs = 0;
    int timelinePosition = 0;
    int volumePercent = 100;
    int videoSourceWidth = 0;
    int videoSourceHeight = 0;
};
