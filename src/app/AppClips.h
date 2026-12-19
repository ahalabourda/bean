#pragma once

#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>

struct AppContext;
struct RecordingLibrarySnapshot;

inline constexpr UINT WM_BEAN_CLIPS_EXPORT_READY = WM_APP + 107;
inline constexpr UINT WM_BEAN_CLIPS_MEDIA_EVENT = WM_APP + 109;

void ApplyClipVideoWindowBounds(AppContext* ctx);
void RefreshClipsPlaybackControls(AppContext* ctx);
void OpenClipSource(AppContext* ctx, const std::filesystem::path& path);
void RefreshClipsSourceList(AppContext* ctx);
void ApplyClipsLibrarySnapshot(AppContext* ctx, const RecordingLibrarySnapshot& snapshot);
bool HandleClipsCommand(HWND hwnd, AppContext* ctx, int controlId);
void HandleClipsPreviewEvent(AppContext* ctx, DWORD eventCode, std::uint64_t generation);
void DrainClipExportResults(AppContext* ctx);
void CancelClipExport(AppContext* ctx);
void ShutdownClipsPreview(AppContext* ctx);
void UpdateClipsPlayback(AppContext* ctx);
void SyncClipTimelineFromPlayback(AppContext* ctx);
void ClearClipsExportStatus(AppContext* ctx);

std::optional<std::filesystem::path> ResolveFfmpegExecutablePath(AppContext* ctx);
bool IsFfmpegExecutableRunnable(const std::filesystem::path& executablePath, const std::function<bool()>& cancelled = {});

void DrawClipsSlider(const DRAWITEMSTRUCT* drawInfo, const AppContext* ctx, bool isTimeline);
LRESULT CALLBACK ClipsSliderSubclassProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam,
    UINT_PTR subclassId,
    DWORD_PTR refData);
