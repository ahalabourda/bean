#include "app/AppLibraryController.h"
#include "core/ProcessRunner.h"
#include "app/AppClips.h"

#include "app/AppDraw.h"
#include "app/AppLiveStatus.h"
#include "app/AppRecordingHelpers.h"
#include "app/AppStatusLog.h"
#include "app/AppUtilities.h"
#include "app/ClipPreviewEngine.h"
#include "core/RecordingSizeEstimate.h"
#include "obs/IRecorderEngine.h"
#include "util/Strings.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <mfmediaengine.h>
#include <optional>
#include <shellapi.h>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using bean::util::ToUtf8;
using bean::util::ToWide;

void UpdateClipsPositionLabel(AppContext* ctx);
constexpr int kClipsTimelineMax = 1000;
constexpr int kClipsSliderInsetPx = 6;
constexpr int kClipsTimelineThumbWidthPx = 10;
constexpr int kClipsVolumeThumbWidthPx = 8;

int SliderValueFromPointX(const RECT& rc, int x, int minValue, int maxValue, int thumbWidth)
{
    const int width = (std::max)(1, static_cast<int>(rc.right - rc.left));
    const int trackLeft = kClipsSliderInsetPx;
    const int trackRight = (std::max)(trackLeft + 1, width - kClipsSliderInsetPx);
    const int minCenter = trackLeft + thumbWidth / 2;
    const int maxCenter = (std::max)(minCenter + 1, trackRight - (thumbWidth - thumbWidth / 2));
    const int clampedX = (std::clamp)(x, minCenter, maxCenter);
    const double ratio = static_cast<double>(clampedX - minCenter) / static_cast<double>((std::max)(1, maxCenter - minCenter));
    const int value = minValue + static_cast<int>(std::lround(ratio * static_cast<double>(maxValue - minValue)));
    return (std::clamp)(value, minValue, maxValue);
}

void ApplyClipVolumePercent(AppContext* ctx, int percent)
{
    if (!ctx) {
        return;
    }
    ctx->clips.volumePercent = (std::clamp)(percent, 0, 100);
    if (ctx->clips.previewEngine) {
        ctx->clips.previewEngine->SetVolumePercent(ctx->clips.volumePercent);
    }
}

void SeekClipTimelineToSliderPosition(AppContext* ctx)
{
    if (!ctx || !ctx->clips.loaded || !ctx->clips.previewEngine) {
        return;
    }
    const int targetMs = static_cast<int>((static_cast<long long>(ctx->clips.timelinePosition) * (std::max)(1, ctx->clips.durationMs)) / kClipsTimelineMax);
    ctx->clips.previewEngine->SeekMilliseconds(targetMs);
    if (ctx->clips.isPlaying) {
        ctx->clips.previewEngine->Play();
    }
}

void UpdateClipsTimelineFromMouse(AppContext* ctx, HWND control, LPARAM lParam)
{
    if (!ctx || !control || !ctx->clips.loaded) {
        return;
    }
    RECT rc{};
    GetClientRect(control, &rc);
    const int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
    ctx->clips.timelinePosition = SliderValueFromPointX(rc, x, 0, kClipsTimelineMax, kClipsTimelineThumbWidthPx);
    SeekClipTimelineToSliderPosition(ctx);
    InvalidateControlAndParentRegion(control);
}

void UpdateClipsVolumeFromMouse(AppContext* ctx, HWND control, LPARAM lParam)
{
    if (!ctx || !control || !ctx->clips.loaded) {
        return;
    }
    RECT rc{};
    GetClientRect(control, &rc);
    const int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
    ApplyClipVolumePercent(ctx, SliderValueFromPointX(rc, x, 0, 100, kClipsVolumeThumbWidthPx));
    InvalidateControlAndParentRegion(control);
}

void DrawClipsSlider(const DRAWITEMSTRUCT* drawInfo, const AppContext* ctx, bool isTimeline)
{
    if (!drawInfo || !ctx) {
        return;
    }
    RECT rc = drawInfo->rcItem;
    HBRUSH panelBrush = CreateSolidBrush(kColorPanelBottom);
    if (panelBrush) {
        FillRect(drawInfo->hDC, &rc, panelBrush);
        DeleteObject(panelBrush);
    }

    RECT track = rc;
    track.left += kClipsSliderInsetPx;
    track.right -= kClipsSliderInsetPx;
    track.top += 8;
    track.bottom -= 8;
    if (track.right <= track.left) {
        return;
    }

    HBRUSH trackBrush = CreateSolidBrush(kThemeColors.sliderTrack);
    if (trackBrush) {
        FillRect(drawInfo->hDC, &track, trackBrush);
        DeleteObject(trackBrush);
    }
    HPEN borderPen = CreatePen(PS_SOLID, 1, kColorInputBorder);
    HGDIOBJ oldPen = borderPen ? SelectObject(drawInfo->hDC, borderPen) : nullptr;
    HGDIOBJ oldBrush = SelectObject(drawInfo->hDC, GetStockObject(HOLLOW_BRUSH));
    Rectangle(drawInfo->hDC, track.left, track.top, track.right, track.bottom);
    if (oldBrush) {
        SelectObject(drawInfo->hDC, oldBrush);
    }

    if (isTimeline && ctx->clips.loaded && ctx->clips.durationMs > 0) {
        int startSeconds = 0;
        int endSeconds = 0;
        if (ParseClipTime(GetWindowTextString(ctx->clips.startEdit), startSeconds)
            && ParseClipTime(GetWindowTextString(ctx->clips.endEdit), endSeconds)
            && endSeconds > startSeconds) {
            const int durationSeconds = (std::max)(1, ctx->clips.durationMs / 1000);
            startSeconds = (std::clamp)(startSeconds, 0, durationSeconds);
            endSeconds = (std::clamp)(endSeconds, 0, durationSeconds);
            if (endSeconds > startSeconds) {
                const int trackLeft = static_cast<int>(track.left);
                const int trackRight = static_cast<int>(track.right);
                const int trackWidth = (std::max)(1, trackRight - trackLeft);
                const int selectedLeft = trackLeft + static_cast<int>((static_cast<long long>(startSeconds) * trackWidth) / durationSeconds);
                const int selectedRight = trackLeft + static_cast<int>((static_cast<long long>(endSeconds) * trackWidth) / durationSeconds);

                RECT selectedRect{
                    (std::clamp)(selectedLeft, trackLeft, trackRight),
                    track.top + 1,
                    (std::clamp)(selectedRight, trackLeft, trackRight),
                    track.bottom - 1};
                if (selectedRect.right > selectedRect.left) {
                    HBRUSH selectedBrush = CreateSolidBrush(kThemeColors.sliderSelection);
                    if (selectedBrush) {
                        FillRect(drawInfo->hDC, &selectedRect, selectedBrush);
                        DeleteObject(selectedBrush);
                    }
                }

                HPEN markerPen = CreatePen(PS_SOLID, 1, kThemeColors.sliderMarker);
                HGDIOBJ oldMarkerPen = markerPen ? SelectObject(drawInfo->hDC, markerPen) : nullptr;
                const int markerTop = track.top - 2;
                const int markerBottom = track.bottom + 2;
                MoveToEx(drawInfo->hDC, selectedRect.left, markerTop, nullptr);
                LineTo(drawInfo->hDC, selectedRect.left, markerBottom);
                MoveToEx(drawInfo->hDC, selectedRect.right - 1, markerTop, nullptr);
                LineTo(drawInfo->hDC, selectedRect.right - 1, markerBottom);
                if (oldMarkerPen) {
                    SelectObject(drawInfo->hDC, oldMarkerPen);
                }
                if (markerPen) {
                    DeleteObject(markerPen);
                }
            }
        }
    }

    const int sliderValue = isTimeline ? ctx->clips.timelinePosition : ctx->clips.volumePercent;
    const int sliderMax = isTimeline ? kClipsTimelineMax : 100;
    const int thumbWidth = isTimeline ? kClipsTimelineThumbWidthPx : kClipsVolumeThumbWidthPx;
    const int trackLeft = static_cast<int>(track.left);
    const int trackRight = static_cast<int>(track.right);
    const int minCenter = trackLeft + thumbWidth / 2;
    const int maxCenter = (std::max)(minCenter + 1, trackRight - (thumbWidth - thumbWidth / 2));
    const int thumbCenter = minCenter + static_cast<int>((static_cast<long long>(sliderValue) * (maxCenter - minCenter)) / (std::max)(1, sliderMax));
    const int thumbLeft = thumbCenter - (thumbWidth / 2);
    RECT thumb{thumbLeft, track.top - 2, thumbLeft + thumbWidth, track.bottom + 2};
    HBRUSH thumbBrush = CreateSolidBrush(kThemeColors.sliderThumb);
    if (thumbBrush) {
        FillRect(drawInfo->hDC, &thumb, thumbBrush);
        DeleteObject(thumbBrush);
    }
    if (borderPen && oldPen) {
        SelectObject(drawInfo->hDC, oldPen);
    }
    if (borderPen) {
        DeleteObject(borderPen);
    }
}

LRESULT CALLBACK ClipsSliderSubclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR refData)
{
    auto* ctx = reinterpret_cast<AppContext*>(refData);
    if (!ctx) {
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }
    const int controlId = GetDlgCtrlID(hwnd);
    const bool isTimeline = controlId == IDC_CLIPS_TIMELINE;
    const bool isVolume = controlId == IDC_CLIPS_VOLUME_SLIDER;
    if (!isTimeline && !isVolume) {
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

    switch (message) {
    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        if (isTimeline) {
            ctx->clips.timelineDragActive = true;
            ctx->clips.timelineScrubbing = true;
            UpdateClipsTimelineFromMouse(ctx, hwnd, lParam);
            UpdateClipsPositionLabel(ctx);
        } else {
            ctx->clips.volumeDragActive = true;
            UpdateClipsVolumeFromMouse(ctx, hwnd, lParam);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == hwnd) {
            if (isTimeline && ctx->clips.timelineDragActive) {
                UpdateClipsTimelineFromMouse(ctx, hwnd, lParam);
                UpdateClipsPositionLabel(ctx);
            } else if (isVolume && ctx->clips.volumeDragActive) {
                UpdateClipsVolumeFromMouse(ctx, hwnd, lParam);
            }
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd) {
            if (isTimeline && ctx->clips.timelineDragActive) {
                UpdateClipsTimelineFromMouse(ctx, hwnd, lParam);
                UpdateClipsPositionLabel(ctx);
            } else if (isVolume && ctx->clips.volumeDragActive) {
                UpdateClipsVolumeFromMouse(ctx, hwnd, lParam);
            }
            ReleaseCapture();
            ctx->clips.timelineDragActive = false;
            ctx->clips.volumeDragActive = false;
            ctx->clips.timelineScrubbing = false;
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        ctx->clips.timelineDragActive = false;
        ctx->clips.volumeDragActive = false;
        ctx->clips.timelineScrubbing = false;
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, ClipsSliderSubclassProc, 1);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

std::wstring BuildClipPositionText(int currentMs, int totalMs)
{
    return FormatClipTimeMs(currentMs) + L" / " + FormatClipTimeMs(totalMs);
}

static void SetClipsExportStatus(AppContext* ctx, ClipsState::ClipExportStatus status, const std::wstring& text)
{
    if (!ctx) {
        return;
    }
    ctx->clips.exportStatus = status;
    if (ctx->mainWindow) {
        KillTimer(ctx->mainWindow, kClipsExportStatusTimerId);
    }
    if (ctx->clips.ffmpegWarning) {
        UpdateTransparentStaticText(ctx->clips.ffmpegWarning, text.c_str());
        ShowWindow(ctx->clips.ffmpegWarning, text.empty() ? SW_HIDE : SW_SHOW);
    }
    if (status == ClipsState::ClipExportStatus::Success && ctx->mainWindow) {
        SetTimer(ctx->mainWindow, kClipsExportStatusTimerId, 10'000, nullptr);
    }
}

void ClearClipsExportStatus(AppContext* ctx)
{
    SetClipsExportStatus(ctx, ClipsState::ClipExportStatus::Idle, L"");
}

std::filesystem::path AllocateUniqueClipOutputPath(const std::filesystem::path& desiredPath)
{
    std::error_code ec;
    if (!std::filesystem::exists(desiredPath, ec) && !ec) {
        return desiredPath;
    }

    const auto parent = desiredPath.parent_path();
    const std::wstring stem = desiredPath.stem().wstring();
    const std::wstring extension = desiredPath.extension().wstring();
    for (int suffix = 1; suffix < 10'000; ++suffix) {
        const auto candidate = parent / (stem + L"-" + std::to_wstring(suffix) + extension);
        ec.clear();
        if (!std::filesystem::exists(candidate, ec) && !ec) {
            return candidate;
        }
    }
    return desiredPath;
}

static int QueryClipPositionMs(const AppContext* ctx, int fallback)
{
    if (!ctx || !ctx->clips.previewEngine) {
        return fallback;
    }
    return ctx->clips.previewEngine->PositionMilliseconds();
}

void ApplyClipVideoWindowBounds(AppContext* ctx)
{
    if (!ctx || !ctx->clips.videoSurface) {
        return;
    }
    if (ctx->clips.previewEngine && ctx->clips.previewEngine->IsReady()) {
        ctx->clips.previewEngine->UpdatePlaybackWindow();
    }
    InvalidateRect(ctx->clips.videoSurface, nullptr, FALSE);
}

static void CloseClipMedia(AppContext* ctx)
{
    if (!ctx) {
        return;
    }
    if (ctx->clips.previewEngine) {
        ctx->clips.previewEngine->Close();
    }
    ctx->clips.loaded = false;
    ctx->clips.isPlaying = false;
    ctx->clips.durationMs = 0;
    ctx->clips.videoSourceWidth = 0;
    ctx->clips.videoSourceHeight = 0;
    ctx->clips.loadedPath.clear();
    ctx->clips.timelinePosition = 0;
    ctx->clips.timelineScrubbing = false;
}

void ShutdownClipsPreview(AppContext* ctx)
{
    if (ctx) {
        CloseClipMedia(ctx);
        ctx->clips.previewEngine.reset();
    }
}

void UpdateClipsPositionLabel(AppContext* ctx)
{
    if (!ctx || !ctx->clips.positionText) {
        return;
    }
    int currentMs = 0;
    if (ctx->clips.loaded) {
        currentMs = QueryClipPositionMs(ctx, 0);
    }
    const auto text = BuildClipPositionText(currentMs, ctx->clips.durationMs);
    UpdateTransparentStaticText(ctx->clips.positionText, text.c_str());
}

void RefreshClipsPlaybackControls(AppContext* ctx)
{
    if (!ctx) {
        return;
    }
    const bool previewBusy = false;
    const bool ffmpegAvailable = ctx->ffmpegDetected;
    const BOOL clipControlsEnabled = (ctx->clips.loaded && !previewBusy) ? TRUE : FALSE;
    const auto setEnabledIfChanged = [](HWND control, BOOL enabled) {
        if (!control || IsWindowEnabled(control) == enabled) {
            return false;
        }
        EnableWindow(control, enabled);
        return true;
    };
    if (ctx->clips.ffmpegWarning) {
        if (ctx->clips.exportStatus == ClipsState::ClipExportStatus::Idle) {
            const wchar_t* warningText = ffmpegAvailable
                ? L""
                : L"FFmpeg is required to export clips.";
            UpdateTransparentStaticText(ctx->clips.ffmpegWarning, warningText);
            const bool shouldShow = !ffmpegAvailable;
            if ((IsWindowVisible(ctx->clips.ffmpegWarning) != FALSE) != shouldShow) {
                ShowWindow(ctx->clips.ffmpegWarning, shouldShow ? SW_SHOW : SW_HIDE);
            }
        } else {
            if (!IsWindowVisible(ctx->clips.ffmpegWarning)) {
                ShowWindow(ctx->clips.ffmpegWarning, SW_SHOW);
            }
        }
    }
    if (ctx->clips.sourceCombo) {
        setEnabledIfChanged(ctx->clips.sourceCombo, TRUE);
    }
    setEnabledIfChanged(GetDlgItem(ctx->clips.panel, IDC_CLIPS_REFRESH), previewBusy ? FALSE : TRUE);
    if (ctx->clips.playPauseButton) {
        const wchar_t* playPauseText = ctx->clips.isPlaying ? L"Pause" : L"Play";
        if (GetWindowTextString(ctx->clips.playPauseButton) != playPauseText) {
            SetWindowTextW(ctx->clips.playPauseButton, playPauseText);
        }
        setEnabledIfChanged(ctx->clips.playPauseButton, clipControlsEnabled);
    }
    if (ctx->clips.timeline) {
        if (setEnabledIfChanged(ctx->clips.timeline, clipControlsEnabled)) {
            InvalidateControlAndParentRegion(ctx->clips.timeline);
        }
    }
    if (ctx->clips.volumeSlider) {
        if (setEnabledIfChanged(ctx->clips.volumeSlider, clipControlsEnabled)) {
            InvalidateControlAndParentRegion(ctx->clips.volumeSlider);
        }
    }
    if (ctx->clips.startEdit) {
        setEnabledIfChanged(ctx->clips.startEdit, clipControlsEnabled);
    }
    if (ctx->clips.endEdit) {
        setEnabledIfChanged(ctx->clips.endEdit, clipControlsEnabled);
    }
    setEnabledIfChanged(GetDlgItem(ctx->clips.panel, IDC_CLIPS_SET_START), clipControlsEnabled);
    setEnabledIfChanged(GetDlgItem(ctx->clips.panel, IDC_CLIPS_SET_END), clipControlsEnabled);
    const BOOL exportEnabled =
        (ctx->clips.loaded && ffmpegAvailable && !previewBusy && !ctx->clips.activeExportRequest) ? TRUE : FALSE;
    setEnabledIfChanged(GetDlgItem(ctx->clips.panel, IDC_CLIPS_EXPORT), exportEnabled);
    setEnabledIfChanged(GetDlgItem(ctx->clips.panel, IDC_CLIPS_EXPORT_PRECISE), exportEnabled);
    UpdateClipsPositionLabel(ctx);
}

namespace
{
struct ClipExportRequest
{
    std::uint64_t id;
    std::filesystem::path ffmpeg;
    std::filesystem::path source;
    std::filesystem::path output;
    int startSeconds;
    int durationSeconds;
    bool precise;
    int preciseCrf;
};

ClipExportResult RunClipExport(const ClipExportRequest& request, std::stop_token cancellation)
{
    std::wstringstream arguments;
    arguments << L"-nostdin -y -hide_banner -v error"
              << L" -ss " << request.startSeconds
              << L" -i \"" << request.source.wstring() << L"\""
              << L" -t " << request.durationSeconds;
    if (request.precise) {
        arguments << L" -c:v libx264 -crf " << request.preciseCrf << L" -preset veryfast"
                  << L" -c:a aac -b:a 160k";
        if (_wcsicmp(request.output.extension().c_str(), L".mp4") == 0) {
            arguments << L" -movflags +faststart";
        }
    } else {
        arguments << L" -c copy -avoid_negative_ts make_zero";
    }
    const auto temporaryPath = request.output.parent_path() /
        (request.output.stem().wstring() + L".exporting" + request.output.extension().wstring());
    arguments << L" \"" << temporaryPath.wstring() << L"\"";
    const auto process = bean::core::RunProcess(request.ffmpeg, arguments.str(),
        [cancellation] { return cancellation.stop_requested(); });

    std::error_code outputError;
    if (process.launched && process.exitCode == 0 && !cancellation.stop_requested()) {
        std::filesystem::rename(temporaryPath, request.output, outputError);
        if (!outputError) {
            return {request.id, true, request.precise ? L"Precise export complete!" : L"Fast export complete!",
                    L"Clip export complete: " + request.output.wstring()};
        }
    }
    std::error_code cleanupError;
    std::filesystem::remove(temporaryPath, cleanupError);
    if (!process.launched) {
        const auto details = L"failed to start (error " + std::to_wstring(process.launchError) + L")";
        return {request.id, false, L"Export " + details + L".",
                L"Clip export " + details + L" using " + request.ffmpeg.wstring() + L"."};
    }

    const auto details = outputError ? L"failed: could not publish the clip file" :
        L"failed (ffmpeg exit code " + std::to_wstring(process.exitCode) + L")";
    std::wstring diagnostic = ToWide(process.output);
    const auto lastCharacter = diagnostic.find_last_not_of(L"\r\n ");
    diagnostic.resize(lastCharacter == std::wstring::npos ? 0 : lastCharacter + 1);
    return {request.id, false, L"Export " + details + L".",
            L"Clip export " + details + L" using " + request.ffmpeg.wstring() +
                (diagnostic.empty() ? L"." : L"): " + diagnostic)};
}

void PublishClipExportResult(HWND window, ClipExportResults& results, ClipExportResult result,
                             std::stop_token cancellation)
{
    {
        std::scoped_lock lock(results.mutex);
        if (cancellation.stop_requested()) {
            return;
        }
        results.pending = std::move(result);
    }
    // The live status timer also drains the slot if the message queue is full.
    PostMessageW(window, WM_BEAN_CLIPS_EXPORT_READY, 0, 0);
}
} // namespace

static void BeginClipExport(AppContext* ctx, bool precise)
{
    if (!ctx || !ctx->mainWindow || ctx->clips.exportResults.cancellation.stop_requested()) {
        return;
    }
    if (ctx->clips.activeExportRequest) {
        SetClipsExportStatus(ctx, ClipsState::ClipExportStatus::Exporting, L"Exporting...");
        return;
    }
    if (!ctx->clips.loaded || ctx->clips.loadedPath.empty()) {
        SetClipsExportStatus(ctx, ClipsState::ClipExportStatus::Failure, L"Select and load a recording first.");
        return;
    }
    if (!std::filesystem::exists(ctx->clips.loadedPath)) {
        SetClipsExportStatus(ctx, ClipsState::ClipExportStatus::Failure, L"Selected recording file no longer exists.");
        return;
    }
    int startSeconds = 0;
    int endSeconds = 0;
    if (!ParseClipTime(GetWindowTextString(ctx->clips.startEdit), startSeconds)
        || !ParseClipTime(GetWindowTextString(ctx->clips.endEdit), endSeconds)) {
        SetClipsExportStatus(ctx, ClipsState::ClipExportStatus::Failure, L"Start and end must be valid times (mm:ss).");
        return;
    }
    if (endSeconds <= startSeconds) {
        SetClipsExportStatus(ctx, ClipsState::ClipExportStatus::Failure, L"End must be greater than start.");
        return;
    }
    const auto ffmpegPath = ResolveFfmpegExecutablePath(ctx);
    if (!ffmpegPath.has_value()) {
        SetClipsExportStatus(ctx, ClipsState::ClipExportStatus::Failure, L"FFmpeg executable could not be found.");
        return;
    }
    const auto recordingsFolder = ResolveRecordingsFolderPath(ctx);
    if (recordingsFolder.empty()) {
        SetClipsExportStatus(ctx, ClipsState::ClipExportStatus::Failure, L"Recordings folder is unavailable.");
        return;
    }
    const auto clipsFolder = recordingsFolder / "Clips";
    std::error_code clipsCreateEc;
    std::filesystem::create_directories(clipsFolder, clipsCreateEc);
    if (clipsCreateEc) {
        SetClipsExportStatus(
            ctx,
            ClipsState::ClipExportStatus::Failure,
            std::wstring(L"Could not create Clips folder: ") + ToWide(clipsCreateEc.message()));
        return;
    }

    const std::wstring sourceStem = ctx->clips.loadedPath.stem().wstring();
    const std::wstring extension = ctx->clips.loadedPath.extension().wstring().empty()
        ? L".mp4"
        : ctx->clips.loadedPath.extension().wstring();
    std::wstringstream outputName;
    outputName << sourceStem << L"_clip_" << startSeconds << L"_" << endSeconds << extension;
    const auto outputPath = AllocateUniqueClipOutputPath(clipsFolder / outputName.str());

    // Precise export re-encodes; match the recording's quality tier when known.
    // Fallback CRF 24 == High (see ResolveConstantQualityValueForPreset).
    constexpr int kDefaultPreciseExportCrf = 24;
    int preciseCrf = kDefaultPreciseExportCrf;
    if (precise && ctx->services.runRepository) {
        std::string runLookupError;
        if (const auto run = ctx->services.runRepository->GetRunByVideoPath(ctx->clips.loadedPath, runLookupError);
            run.has_value() && run->encoderPreset.has_value() && !run->encoderPreset->empty()) {
            preciseCrf = bean::obs::ResolveConstantQualityValueForPreset(*run->encoderPreset);
        }
    }

    auto& clips = ctx->clips;
    const ClipExportRequest request{++clips.nextExportRequestId, *ffmpegPath, clips.loadedPath, outputPath,
                                    startSeconds, endSeconds - startSeconds, precise, preciseCrf};
    clips.activeExportRequest = request.id;
    RefreshClipsPlaybackControls(ctx);
    SetClipsExportStatus(
        ctx,
        ClipsState::ClipExportStatus::Exporting,
        precise ? L"Exporting (precise)..." : L"Exporting (fast)...");
    SetStatus(
        ctx,
        std::wstring(precise ? L"Exporting precise clip to " : L"Exporting fast clip to ")
            + outputPath.filename().wstring() + L"...");

    const auto cancellation = clips.exportResults.cancellation.get_token();
    // The window joins app workers before destroying its completion slot.
    if (!LaunchAppWorker(ctx, [window = ctx->mainWindow, &results = clips.exportResults, request, cancellation] {
            ClipExportResult result{request.id, false, L"Clip export failed.", L"Clip export failed unexpectedly."};
            try {
                result = RunClipExport(request, cancellation);
            } catch (const std::exception& error) {
                result.status = L"Clip export failed: " + ToWide(error.what());
            } catch (...) {
                // The default result still releases the request on the UI thread.
            }
            PublishClipExportResult(window, results, std::move(result), cancellation);
        })) {
        clips.activeExportRequest.reset();
        SetClipsExportStatus(ctx, ClipsState::ClipExportStatus::Failure, L"Export queue is full. Please try again.");
        RefreshClipsPlaybackControls(ctx);
    }
}

void DrainClipExportResults(AppContext* ctx)
{
    if (!ctx) {
        return;
    }
    auto& clips = ctx->clips;
    std::optional<ClipExportResult> result;
    {
        std::scoped_lock lock(clips.exportResults.mutex);
        result.swap(clips.exportResults.pending);
    }
    if (!result || clips.activeExportRequest != result->requestId) {
        return;
    }
    clips.activeExportRequest.reset();
    SetClipsExportStatus(ctx, result->success ? ClipsState::ClipExportStatus::Success :
                                              ClipsState::ClipExportStatus::Failure, result->message);
    SetStatus(ctx, result->status);
    RefreshClipsPlaybackControls(ctx);
    if (result->success) {
        RefreshClipsSourceList(ctx);
    }
}

void CancelClipExport(AppContext* ctx)
{
    if (!ctx) {
        return;
    }
    auto& clips = ctx->clips;
    clips.activeExportRequest.reset();
    clips.exportResults.cancellation.request_stop();
    std::scoped_lock lock(clips.exportResults.mutex);
    clips.exportResults.pending.reset();
}

static std::optional<std::filesystem::path> GetSelectedClipSourcePath(const AppContext* ctx)
{
    if (!ctx || !ctx->clips.sourceCombo) {
        return std::nullopt;
    }
    const int selected = static_cast<int>(SendMessageW(ctx->clips.sourceCombo, CB_GETCURSEL, 0, 0));
    if (selected < 0 || static_cast<size_t>(selected) >= ctx->clips.clipSourceItems.size()) {
        return std::nullopt;
    }
    return ctx->clips.clipSourceItems[static_cast<size_t>(selected)];
}

std::optional<std::filesystem::path> ResolveFfmpegExecutablePath(AppContext* ctx)
{
    if (ctx && ctx->ffmpegExecutablePath.has_value()) {
        std::error_code cachedPathEc;
        if (std::filesystem::exists(*ctx->ffmpegExecutablePath, cachedPathEc) && !cachedPathEc) {
            return ctx->ffmpegExecutablePath;
        }
        ctx->ffmpegExecutablePath.reset();
    }

    std::optional<std::filesystem::path> resolvedPath;
    const auto bundledCandidate = GetExecutableDirectory() / "ffmpeg.exe";
    if (std::filesystem::exists(bundledCandidate)) {
        resolvedPath = bundledCandidate;
    }

    if (ctx) {
        ctx->ffmpegExecutablePath = resolvedPath;
    }
    return resolvedPath;
}

bool IsFfmpegExecutableRunnable(const std::filesystem::path& executablePath, const std::function<bool()>& cancelled)
{
    std::error_code error;
    if (executablePath.empty() || !std::filesystem::exists(executablePath,error) || error) return false;
    const auto result = bean::core::RunProcess(executablePath,L"-nostdin -hide_banner -version",cancelled,5000);
    return result.launched && !result.cancelled && !result.timedOut && result.exitCode == 0;
}

static bool LoadClipFromSelection(AppContext* ctx)
{
    if (!ctx || !ctx->clips.sourceCombo) {
        return false;
    }
    const auto selection = GetSelectedClipSourcePath(ctx);
    if (!selection) {
        CloseClipMedia(ctx);
        ctx->clips.timelinePosition = 0;
        if (ctx->clips.startEdit) {
            SetWindowTextW(ctx->clips.startEdit, L"00:00");
        }
        if (ctx->clips.endEdit) {
            SetWindowTextW(ctx->clips.endEdit, L"00:00");
        }
        RefreshClipsPlaybackControls(ctx);
        return false;
    }

    const auto& selectedPath = *selection;
    ctx->clips.selectedSourcePath = selectedPath;
    std::error_code fileError;
    if (!std::filesystem::is_regular_file(selectedPath, fileError)) {
        CloseClipMedia(ctx);
        RefreshClipsPlaybackControls(ctx);
        SetStatus(ctx, L"Selected clip file is unavailable.");
        return false;
    }
    const bool sameSource = !ctx->clips.loadedPath.empty() &&
        RecordingPathKey(ctx->clips.loadedPath) == RecordingPathKey(selectedPath);
    if (ctx->clips.loaded && sameSource) {
        RefreshClipsPlaybackControls(ctx);
        return true;
    }

    if (!ctx->clips.previewEngine) {
        ctx->clips.previewEngine = std::make_unique<ClipPreviewEngine>(ctx->mainWindow, ctx->clips.videoSurface);
        const HRESULT initializeHr = ctx->clips.previewEngine->Initialize();
        if (FAILED(initializeHr)) {
            SetStatus(ctx, L"Could not initialize Media Foundation clip preview (" + FormatHresultHex(initializeHr) + L").");
            RefreshClipsPlaybackControls(ctx);
            return false;
        }
    }

    if (!sameSource) {
        CloseClipMedia(ctx);
        ctx->clips.loadedPath = selectedPath;
        const HRESULT openHr = ctx->clips.previewEngine->Open(selectedPath);
        if (FAILED(openHr)) {
            ctx->clips.loadedPath.clear();
            SetStatus(ctx, L"Could not load clip preview with Media Foundation (" + FormatHresultHex(openHr) + L").");
            RefreshClipsPlaybackControls(ctx);
            return false;
        }
        SetStatus(ctx, L"Loading clip preview...");
    }

    if (!ctx->clips.previewEngine->IsReady()) {
        ctx->clips.loaded = false;
        RefreshClipsPlaybackControls(ctx);
        return false;
    }

    // Media Foundation may retain the previous source's current time while
    // the new source is loading. Force the newly selected clip to its start
    // before syncing the UI playhead from the engine.
    ctx->clips.previewEngine->SeekMilliseconds(0);
    const auto nativeSize = ctx->clips.previewEngine->NativeVideoSize();
    ctx->clips.videoSourceWidth = nativeSize.first;
    ctx->clips.videoSourceHeight = nativeSize.second;
    ApplyClipVideoWindowBounds(ctx);
    ctx->clips.durationMs = ctx->clips.previewEngine->DurationMilliseconds();
    if (ctx->clips.durationMs <= 0) {
        // Some graph combinations fail duration probe until playback advances;
        // keep controls usable and let live position updates refine state.
        ctx->clips.durationMs = 1000;
    }
    ctx->clips.loaded = true;
    ctx->clips.isPlaying = false;
    ctx->clips.loadedPath = selectedPath;

    ctx->clips.timelinePosition = 0;
    if (ctx->clips.startEdit) {
        SetWindowTextW(ctx->clips.startEdit, L"00:00");
    }
    if (ctx->clips.endEdit) {
        SetWindowTextW(
            ctx->clips.endEdit,
            FormatElapsed(std::chrono::seconds((std::max)(0, ctx->clips.durationMs / 1000))).c_str());
    }
    ApplyClipVolumePercent(ctx, ctx->clips.volumePercent);
    RefreshClipsPlaybackControls(ctx);
    SetStatus(ctx, std::wstring(L"Loaded clip: ") + selectedPath.filename().wstring());
    return true;
}

namespace
{
auto FindClipSource(const std::vector<std::filesystem::path>& files, const std::filesystem::path& path)
{
    const auto key = RecordingPathKey(path);
    return std::ranges::find_if(files, [&key](const auto& file) { return RecordingPathKey(file) == key; });
}

void SetClipSources(AppContext* ctx, std::vector<std::filesystem::path> files)
{
    auto& clips = ctx->clips;
    const auto previousSelection = GetSelectedClipSourcePath(ctx);
    int selectionIndex = -1;
    if (!clips.selectedSourcePath.empty()) {
        const auto selected = FindClipSource(files, clips.selectedSourcePath);
        std::error_code error;
        if (std::filesystem::is_regular_file(clips.selectedSourcePath, error)) {
            if (selected == files.end()) {
                selectionIndex = static_cast<int>(files.size());
                files.push_back(clips.selectedSourcePath);
            } else {
                selectionIndex = static_cast<int>(selected - files.begin());
            }
        } else if (selected != files.end()) {
            files.erase(selected);
        }
    } else if (!files.empty()) {
        selectionIndex = 0;
    }

    if (clips.clipSourceItems != files) {
        SendMessageW(clips.sourceCombo, CB_RESETCONTENT, 0, 0);
        clips.clipSourceItems = std::move(files);
        for (const auto& file : clips.clipSourceItems) {
            const auto display = file.filename().wstring();
            SendMessageW(clips.sourceCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(display.c_str()));
        }
    }
    if (SendMessageW(clips.sourceCombo, CB_GETCURSEL, 0, 0) != selectionIndex) {
        SendMessageW(clips.sourceCombo, CB_SETCURSEL, static_cast<WPARAM>(selectionIndex), 0);
    }
    if (selectionIndex >= 0 || previousSelection || !clips.loadedPath.empty() || clips.durationMs != 0) {
        LoadClipFromSelection(ctx);
        if (selectionIndex < 0 && !clips.selectedSourcePath.empty()) {
            SetStatus(ctx, L"Selected clip file is unavailable.");
        }
    }
}
} // namespace

void OpenClipSource(AppContext* ctx, const std::filesystem::path& path)
{
    if (!ctx || !ctx->clips.sourceCombo) {
        return;
    }
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
        SetStatus(ctx, L"Selected recording is unavailable in Clipmaker.");
        return;
    }
    ctx->clips.selectedSourcePath = path.lexically_normal();
    SetClipSources(ctx, ctx->clips.clipSourceItems);
}

void RefreshClipsSourceList(AppContext* ctx)
{
    if (!ctx || !ctx->clips.sourceCombo) {
        return;
    }
    if (ctx->mainWindow) {
        BeginLibraryRefresh(ctx);
    } else {
        SetClipSources(ctx, EnumerateRecordingMediaFiles(ResolveRecordingsFolderPath(ctx)));
    }
}

void ApplyClipsLibrarySnapshot(AppContext* ctx, const RecordingLibrarySnapshot& snapshot)
{
    if (!ctx || !ctx->clips.sourceCombo) {
        return;
    }
    const auto folderKey = RecordingPathKey(ResolveRecordingsFolderPath(ctx));
    std::vector<std::filesystem::path> files;
    for (const auto& file : snapshot.files) {
        if (RecordingPathKey(file.path.parent_path()) == folderKey) {
            files.push_back(file.path);
        }
    }
    SetClipSources(ctx, std::move(files));
}

bool HandleClipsCommand(HWND hwnd, AppContext* ctx, int controlId)
{
    switch (controlId)
    {
    case IDC_CLIPS_REFRESH:
        RefreshClipsSourceList(ctx);
        SetStatus(ctx, L"Clip source list refreshed.");
        break;
    case IDC_CLIPS_SOURCE_COMBO:
        LoadClipFromSelection(ctx);
        break;
    case IDC_CLIPS_PLAY_PAUSE: {
        if (!ctx->clips.loaded || !ctx->clips.previewEngine)
        {
            break;
        }
        if (ctx->clips.isPlaying)
        {
            const HRESULT pauseHr = ctx->clips.previewEngine->Pause();
            if (SUCCEEDED(pauseHr))
            {
                ctx->clips.isPlaying = false;
                SetStatus(ctx, L"Clip pause requested (position-ms=" +
                                   std::to_wstring(ctx->clips.previewEngine->PositionMilliseconds()) + L").");
            }
            else
            {
                SetStatus(ctx, L"Clip pause failed (" + FormatHresultHex(pauseHr) + L").");
            }
        }
        else
        {
            const HRESULT playHr = ctx->clips.previewEngine->Play();
            if (SUCCEEDED(playHr))
            {
                ctx->clips.isPlaying = true;
                SetStatus(ctx, std::wstring(L"Clip play requested (playing=") +
                                   (ctx->clips.previewEngine->IsPlaying() ? L"yes" : L"no") + L", position-ms=" +
                                   std::to_wstring(ctx->clips.previewEngine->PositionMilliseconds()) + L").");
            }
            else
            {
                SetStatus(ctx, L"Clip play failed (" + FormatHresultHex(playHr) + L").");
            }
        }
        RefreshClipsPlaybackControls(ctx);
        break;
    }
    case IDC_CLIPS_SET_START: {
        if (!ctx->clips.loaded)
        {
            break;
        }
        const int currentSeconds = QueryClipPositionMs(ctx, 0) / 1000;
        if (ctx->clips.startEdit)
        {
            SetWindowTextW(ctx->clips.startEdit, FormatElapsed(std::chrono::seconds(currentSeconds)).c_str());
        }
        if (ctx->clips.timeline)
        {
            InvalidateControlAndParentRegion(ctx->clips.timeline);
        }
        break;
    }
    case IDC_CLIPS_SET_END: {
        if (!ctx->clips.loaded)
        {
            break;
        }
        const int currentSeconds = QueryClipPositionMs(ctx, 0) / 1000;
        if (ctx->clips.endEdit)
        {
            SetWindowTextW(ctx->clips.endEdit, FormatElapsed(std::chrono::seconds(currentSeconds)).c_str());
        }
        if (ctx->clips.timeline)
        {
            InvalidateControlAndParentRegion(ctx->clips.timeline);
        }
        break;
    }
    case IDC_CLIPS_EXPORT: {
        BeginClipExport(ctx, false);
        break;
    }
    case IDC_CLIPS_EXPORT_PRECISE: {
        BeginClipExport(ctx, true);
        break;
    }
    case IDC_CLIPS_OPEN_FOLDER: {
        const auto clipsFolder = ResolveClipsOutputFolderPath(ctx);
        if (clipsFolder.empty())
        {
            SetStatus(ctx, L"Clips folder is unavailable.");
            break;
        }
        std::error_code ec;
        std::filesystem::create_directories(clipsFolder, ec);
        if (ec)
        {
            SetStatus(ctx, std::wstring(L"Could not open Clips folder: ") + ToWide(ec.message()));
            break;
        }
        const auto result = reinterpret_cast<intptr_t>(
            ShellExecuteW(hwnd, L"open", clipsFolder.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32)
        {
            SetStatus(ctx, L"Failed to open Clips folder.");
        }
        break;
    }
    default:
        return false;
    }
    return true;
}

void HandleClipsPreviewEvent(AppContext* ctx, DWORD eventCode, std::uint64_t generation)
{
    if (!ctx || !ctx->clips.previewEngine || !ctx->clips.previewEngine->HandleEvent(eventCode, generation)) {
        return;
    }
    auto& clips = ctx->clips;
    switch (eventCode) {
    case MF_MEDIA_ENGINE_EVENT_CANPLAY:
    case MF_MEDIA_ENGINE_EVENT_CANPLAYTHROUGH:
        LoadClipFromSelection(ctx);
        break;
    case MF_MEDIA_ENGINE_EVENT_DURATIONCHANGE:
        if (clips.loaded) {
            clips.durationMs = clips.previewEngine->DurationMilliseconds();
            RefreshClipsPlaybackControls(ctx);
        }
        break;
    case MF_MEDIA_ENGINE_EVENT_ERROR:
        clips.loaded = false;
        SetStatus(ctx, L"Could not load clip preview with Media Foundation.");
        RefreshClipsPlaybackControls(ctx);
        break;
    case MF_MEDIA_ENGINE_EVENT_PLAY:
    case MF_MEDIA_ENGINE_EVENT_PLAYING:
    case MF_MEDIA_ENGINE_EVENT_PAUSE:
    case MF_MEDIA_ENGINE_EVENT_ENDED:
    case MF_MEDIA_ENGINE_EVENT_TIMEUPDATE:
        clips.isPlaying = clips.previewEngine->IsPlaying();
        if (eventCode == MF_MEDIA_ENGINE_EVENT_PLAYING) {
            SetStatus(ctx, L"Clip playback active.");
        } else if (eventCode == MF_MEDIA_ENGINE_EVENT_ENDED) {
            SetStatus(ctx, L"Clip playback ended.");
        }
        InvalidateRect(clips.videoSurface, nullptr, FALSE);
        RefreshClipsPlaybackControls(ctx);
        break;
    }
}

void UpdateClipsPlayback(AppContext* ctx)
{
    if (!ctx || !ctx->clips.loaded) {
        return;
    }
    auto& clips = ctx->clips;
    if (clips.previewEngine) {
        const bool isPlaying = clips.previewEngine->IsPlaying();
        if (clips.isPlaying != isPlaying) {
            clips.isPlaying = isPlaying;
            RefreshClipsPlaybackControls(ctx);
        }
    }
    SyncClipTimelineFromPlayback(ctx);
}

void SyncClipTimelineFromPlayback(AppContext* ctx)
{
    if (!ctx || !ctx->clips.loaded || !ctx->clips.timeline || ctx->clips.timelineScrubbing || ctx->clips.durationMs <= 0) {
        return;
    }
    // A newly loaded clip is paused at the start. Media Foundation can report
    // a tiny nonzero startup timestamp; converting that against a very short
    // duration makes the playhead visibly jump forward. Keep an explicitly
    // left-positioned paused clip at zero until playback or a user seek moves it.
    if (!ctx->clips.isPlaying && ctx->clips.timelinePosition == 0) {
        return;
    }
    const int currentMs = QueryClipPositionMs(ctx, 0);
    if (!ctx->clips.isPlaying && currentMs == 0 && ctx->clips.timelinePosition > 0) {
        // Media Foundation can briefly report zero while a paused seek is
        // being applied. Do not overwrite the user's seek with that transient
        // value; the next media event/timer tick will provide the real time.
        return;
    }
    const int nextTimelinePosition = (std::clamp)(
        static_cast<int>((static_cast<long long>(currentMs) * kClipsTimelineMax) / (std::max)(1, ctx->clips.durationMs)),
        0,
        kClipsTimelineMax);
    if (ctx->clips.timelinePosition != nextTimelinePosition) {
        ctx->clips.timelinePosition = nextTimelinePosition;
        InvalidateControlAndParentRegion(ctx->clips.timeline);
    }
    UpdateClipsPositionLabel(ctx);
}

