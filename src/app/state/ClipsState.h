#pragma once
#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>
#include "app/ClipPreviewEngine.h"

struct ClipExportResult
{
    std::uint64_t requestId;
    bool success;
    std::wstring message;
    std::wstring status;
};

// One export can be active per window. Workers publish the result here and
// the window message carries only a wakeup.
struct ClipExportResults
{
    std::mutex mutex;
    std::optional<ClipExportResult> pending;
    std::stop_source cancellation;
};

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
    std::uint64_t nextExportRequestId = 0;
    std::optional<std::uint64_t> activeExportRequest;
    ClipExportResults exportResults;
    std::filesystem::path selectedSourcePath;
    std::filesystem::path loadedPath;
    std::vector<std::filesystem::path> clipSourceItems;
    int durationMs = 0;
    int timelinePosition = 0;
    int volumePercent = 100;
    int videoSourceWidth = 0;
    int videoSourceHeight = 0;
};
