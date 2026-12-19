#include "app/AppLibraryController.h"
#include "app/AppUpdateController.h"
#include "app/AppConfigurationController.h"
#include "app/AppContext.h"
#include "app/AppApplication.h"
#include "app/AppClips.h"
#include "app/AppChatPrivacy.h"
#include "app/AppChatPreview.h"
#include "app/AppDraw.h"
#include "app/AppKeybinds.h"
#include "app/AppLiveStatusController.h"
#include "app/AppIconsTaskbar.h"
#include "app/AppLayout.h"
#include "app/AppLiveStatus.h"
#include "app/AppPanelFactory.h"
#include "app/AppPlatformUi.h"
#include "app/AppProbeController.h"
#include "app/AppRecordings.h"
#include "app/AppYouTube.h"
#include "app/AppYouTubeController.h"
#include "app/AppRecordingHelpers.h"
#include "app/AppStatusLog.h"
#include "app/AppStartupSettings.h"
#include "app/AppStatusUi.h"
#include "app/AppTabs.h"
#include "app/AppTheme.h"
#include "app/AppUtilities.h"
#include "app/BeanUpdater.h"
#include "bean_version.h"
#include "core/FileHash.h"
#include "core/GameEnvironment.h"
#include "core/RecordingSizeEstimate.h"
#include "core/WowData.h"
#include "integrations/YouTubeUploader.h"
#include "obs/IRecorderEngine.h"
#if defined(BEAN_ENABLE_LIBOBS) && BEAN_ENABLE_LIBOBS
#include "obs/LibObsRecorderEngine.h"
#else
#include "obs/MockRecorderEngine.h"
#endif
#include "util/Json.h"
#include "util/Strings.h"

#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <mfmediaengine.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <uxtheme.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cwctype>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "Dwmapi.lib")
#pragma comment(lib, "Msimg32.lib")
#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "UxTheme.lib")
#pragma comment(lib, "Windowscodecs.lib")
#pragma comment(lib, "Gdiplus.lib")

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_TEXT_COLOR
#define DWMWA_TEXT_COLOR 36
#endif

#include "app/AppCommandController.h"
#include "app/AppResultsController.h"
using bean::util::ToUtf8;
using bean::util::ToWide;
void ApplyDiskSpaceProbeResult(AppContext *ctx, const DiskSpaceProbeResult &result)
{
    if (!ctx)
    {
        return;
    }

    const bool wasLow = ctx->diskSpaceLow;
    ctx->diskSpaceLow = result.status == bean::core::DiskSpaceStatus::Warning;
    ctx->diskSpaceQueryFailed = result.status == bean::core::DiskSpaceStatus::Unknown;
    ctx->diskSpaceAvailableBytes = result.availableBytes;
    ctx->diskSpaceEstimatedRecordingBytes = result.estimatedRecordingBytes;
    ctx->diskSpaceWarningThresholdBytes = result.warningThresholdBytes;

    std::wstring statusText = L"Checking...";
    if (ctx->diskSpaceQueryFailed)
    {
        statusText = L"Unable to check";
    }
    else if (ctx->diskSpaceLow)
    {
        statusText = std::wstring(L"Low (") + FormatBytes(result.availableBytes) + L" free)";
    }
    else
    {
        statusText = FormatBytes(result.availableBytes) + L" free";
    }
    if (ctx->diskSpaceText)
    {
        UpdateTransparentStaticText(ctx->diskSpaceText, statusText.c_str());
    }
    if (ctx->diskSpaceIcon)
    {
        InvalidateRect(ctx->diskSpaceIcon, nullptr, FALSE);
    }
    if (ctx->statusTabButton && wasLow != ctx->diskSpaceLow)
    {
        InvalidateRect(ctx->statusTabButton, nullptr, FALSE);
    }
    ApplyTaskbarOverlayState(ctx);

    if (ctx->diskSpaceLow)
    {
        if (!ctx->diskSpaceWarningLogged)
        {
            ctx->diskSpaceWarningLogged = true;
            SetStatus(ctx, std::wstring(L"Warning: recordings drive is low on space (") +
                               FormatBytes(result.availableBytes) +
                               L" free). A typical 35-minute recording at your current settings is about " +
                               FormatBytes(result.estimatedRecordingBytes) + L". Bean warns below " +
                               FormatBytes(result.warningThresholdBytes) + L" free (3 recordings).");
        }
    }
    else if (wasLow && ctx->diskSpaceWarningLogged)
    {
        ctx->diskSpaceWarningLogged = false;
        if (!ctx->diskSpaceQueryFailed)
        {
            SetStatus(ctx, L"Recordings drive has enough free space again.");
        }
    }
}

// Launches ffmpeg to confirm it actually runs, so this must never happen on the
// UI thread. The result comes back via WM_BEAN_FFMPEG_PROBE_COMPLETE.

void DiscardQueuedAppMessages(HWND targetWindow)
{
    if (!targetWindow)
    {
        return;
    }
    MSG message{};
    while (PeekMessageW(&message, targetWindow, WM_APP + 100, WM_APP + 119, PM_REMOVE))
    {
        switch (message.message)
        {
        case WM_BEAN_LIBRARY_READY:
            delete reinterpret_cast<std::shared_ptr<const RecordingLibrarySnapshot> *>(message.lParam);
            break;
        case WM_BEAN_STATUS:
            delete reinterpret_cast<std::wstring *>(message.lParam);
            break;
        case WM_BEAN_YOUTUBE_AUTH_COMPLETE:
            delete reinterpret_cast<YouTubeAuthCompletionPayload *>(message.lParam);
            break;
        case WM_BEAN_YOUTUBE_UPLOAD_PROGRESS:
            delete reinterpret_cast<YouTubeUploadProgressPayload *>(message.lParam);
            break;
        case WM_BEAN_YOUTUBE_IDENTITY_RESOLVED:
            delete reinterpret_cast<YouTubeIdentityResolvedPayload *>(message.lParam);
            break;
        case WM_BEAN_CLIPS_EXPORT_COMPLETE:
            delete reinterpret_cast<ClipExportCompletePayload *>(message.lParam);
            break;
        case WM_BEAN_UPDATE_AVAILABILITY_READY:
            delete reinterpret_cast<UpdateAvailabilityPayload *>(message.lParam);
            break;
        case WM_BEAN_FFMPEG_PROBE_COMPLETE:
            delete reinterpret_cast<FfmpegProbeResult *>(message.lParam);
            break;
        case WM_BEAN_FOLDER_AVAILABILITY_COMPLETE:
            delete reinterpret_cast<FolderAvailabilityResult *>(message.lParam);
            break;
        case WM_BEAN_DISK_SPACE_COMPLETE:
            delete reinterpret_cast<DiskSpaceProbeResult *>(message.lParam);
            break;
        case WM_BEAN_RECORDING_RECONCILIATION_COMPLETE:
            delete reinterpret_cast<RecordingReconciliationResult *>(message.lParam);
            break;
        default:
            break;
        }
    }
}

std::optional<LRESULT> HandleAppResult(HWND hwnd, AppContext *ctx, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_BEAN_LIBRARY_READY: {
        auto *snapshot = reinterpret_cast<std::shared_ptr<const RecordingLibrarySnapshot> *>(lParam);
        if (snapshot)
        {
            ApplyLibrarySnapshot(ctx, std::move(*snapshot));
            delete snapshot;
        }
        return 0;
    }
    case WM_BEAN_RECORDING_EVENT:
        if (ctx)
        {
            const auto event = static_cast<bean::core::RecordingEvent>(wParam);
            if (event == bean::core::RecordingEvent::MediaChanged)
                BeginLibraryRefresh(ctx);
            if (event == bean::core::RecordingEvent::Started)
                ctx->autoRecordFailed = false;
            if (event == bean::core::RecordingEvent::AutoStartFailed ||
                event == bean::core::RecordingEvent::BackendFailed)
                ctx->autoRecordFailed = true;
            if (event == bean::core::RecordingEvent::ClipCreated)
                PostBeanAppMessage(ctx, WM_BEAN_CLIPS_UI_REFRESH);
            RefreshLiveStatus(ctx);
        }
        return 0;
    case WM_BEAN_STATUS: {
        auto *text = reinterpret_cast<std::wstring *>(lParam);
        if (ctx && text)
        {
            SetStatus(ctx, *text);
            ApplyTaskbarOverlayState(ctx);
        }
        delete text;
        return 0;
    }
    case WM_BEAN_YOUTUBE_UI_REFRESH:
        if (ctx)
        {
            RefreshYouTubeUiState(ctx);
            if (ctx->activeTab == AppContext::MainTab::YouTube)
            {
                RefreshYouTubeMediaList(ctx);
            }
        }
        return 0;
    case WM_BEAN_CLIPS_UI_REFRESH:
        if (ctx)
        {
            RefreshClipsPlaybackControls(ctx);
            RefreshClipsSourceList(ctx);
        }
        return 0;
    case WM_BEAN_CLIPS_MEDIA_EVENT:
        if (ctx && ctx->clips.previewEngine)
        {
            const DWORD eventCode = static_cast<DWORD>(wParam);
            if (!ctx->clips.previewEngine->HandleEvent(eventCode, static_cast<std::uint64_t>(lParam)))
                return 0;
            if (eventCode == MF_MEDIA_ENGINE_EVENT_CANPLAY || eventCode == MF_MEDIA_ENGINE_EVENT_CANPLAYTHROUGH)
            {
                LoadClipFromSelection(ctx, true);
            }
            else if (eventCode == MF_MEDIA_ENGINE_EVENT_DURATIONCHANGE && ctx->clips.loaded)
            {
                ctx->clips.durationMs = ctx->clips.previewEngine->DurationMilliseconds();
                RefreshClipsPlaybackControls(ctx);
            }
            else if (eventCode == MF_MEDIA_ENGINE_EVENT_ERROR)
            {
                ctx->clips.loaded = false;
                SetStatus(ctx, L"Could not load clip preview with Media Foundation.");
                RefreshClipsPlaybackControls(ctx);
            }
            else if (eventCode == MF_MEDIA_ENGINE_EVENT_PLAY || eventCode == MF_MEDIA_ENGINE_EVENT_PLAYING ||
                     eventCode == MF_MEDIA_ENGINE_EVENT_PAUSE || eventCode == MF_MEDIA_ENGINE_EVENT_ENDED ||
                     eventCode == MF_MEDIA_ENGINE_EVENT_TIMEUPDATE)
            {
                ctx->clips.isPlaying = ctx->clips.previewEngine->IsPlaying();
                if (eventCode == MF_MEDIA_ENGINE_EVENT_PLAYING)
                {
                    SetStatus(ctx, L"Clip playback active.");
                }
                else if (eventCode == MF_MEDIA_ENGINE_EVENT_ENDED)
                {
                    SetStatus(ctx, L"Clip playback ended.");
                }
                InvalidateRect(ctx->clips.videoSurface, nullptr, FALSE);
                RefreshClipsPlaybackControls(ctx);
            }
        }
        return 0;
    case WM_BEAN_CLIPS_EXPORT_COMPLETE: {
        auto *payload = reinterpret_cast<ClipExportCompletePayload *>(lParam);
        if (ctx && payload)
        {
            SetClipsExportStatus(
                ctx, payload->success ? ClipsState::ClipExportStatus::Success : ClipsState::ClipExportStatus::Failure,
                payload->message);
        }
        delete payload;
        return 0;
    }
    case WM_BEAN_YOUTUBE_AUTH_COMPLETE: {
        auto *payload = reinterpret_cast<YouTubeAuthCompletionPayload *>(lParam);
        if (ctx && payload)
        {
            ctx->youtube.busy.store(false);
            if (!payload->success)
            {
                SetStatus(ctx, std::wstring(L"YouTube link failed: ") + ToWide(payload->error));
            }
            else
            {
                ctx->services.settings.youtubeClientId = payload->clientId;
                ctx->services.settings.youtubeRefreshToken = payload->refreshToken;
                ctx->services.settings.youtubeChannelId = payload->channelId;
                ctx->services.settings.youtubeChannelTitle = payload->channelTitle;
                std::string saveError;
                if (!ctx->services.settingsStore.Save(ctx->services.settings, saveError))
                {
                    SetStatus(ctx, std::wstring(L"YouTube linked but saving settings failed: ") + ToWide(saveError));
                }
                else
                {
                    if (!payload->channelTitle.empty())
                    {
                        SetStatus(ctx, std::wstring(L"YouTube account linked: ") + ToWide(payload->channelTitle));
                    }
                    else
                    {
                        SetStatus(ctx, L"YouTube account linked successfully.");
                    }
                }
                if (payload->channelId.empty() && payload->channelTitle.empty())
                {
                    ResolveLinkedYouTubeIdentityAsync(ctx, true);
                }
            }
            RefreshYouTubeUiState(ctx);
        }
        delete payload;
        return 0;
    }
    case WM_BEAN_YOUTUBE_UPLOAD_PROGRESS: {
        auto *payload = reinterpret_cast<YouTubeUploadProgressPayload *>(lParam);
        if (ctx && payload)
        {
            if (!payload->videoUrl.empty())
            {
                ctx->youtube.lastVideoUrl = payload->videoUrl;
            }
            SetYouTubeUploadUi(ctx, payload->percent, payload->text);
            RefreshYouTubeUiState(ctx);
        }
        delete payload;
        return 0;
    }
    case WM_BEAN_YOUTUBE_IDENTITY_RESOLVED: {
        auto *payload = reinterpret_cast<YouTubeIdentityResolvedPayload *>(lParam);
        if (ctx && payload)
        {
            if (payload->success)
            {
                ctx->services.settings.youtubeChannelId = payload->channelId;
                ctx->services.settings.youtubeChannelTitle = payload->channelTitle;
                std::string saveError;
                if (!ctx->services.settingsStore.Save(ctx->services.settings, saveError))
                {
                    SetStatus(ctx,
                              std::wstring(L"Failed to save linked YouTube account details: ") + ToWide(saveError));
                }
            }
            else if (!payload->error.empty())
            {
                if (ctx->services.settings.youtubeChannelTitle.empty())
                {
                    ctx->services.settings.youtubeChannelTitle = "details unavailable";
                }
                SetStatus(ctx, std::wstring(L"Could not resolve linked YouTube account: ") + ToWide(payload->error));
            }
            RefreshYouTubeUiState(ctx);
        }
        delete payload;
        return 0;
    }
    case WM_BEAN_UPDATE_AVAILABILITY_READY: {
        auto *payload = reinterpret_cast<UpdateAvailabilityPayload *>(lParam);
        if (ctx && payload)
        {
            ApplyAboutUpdateAvailabilityResult(ctx, *payload);
        }
        delete payload;
        return 0;
    }
    case WM_BEAN_FOLDER_AVAILABILITY_COMPLETE: {
        auto *result = reinterpret_cast<FolderAvailabilityResult *>(lParam);
        if (ctx && result)
        {
            ctx->folderAvailabilityProbeInFlight.store(false, std::memory_order_release);
            const bool shouldProbeAgain = result->requestId != ctx->folderAvailabilityRequestId;
            if (result->requestId == ctx->folderAvailabilityRequestId)
            {
                ApplyFolderAvailabilityResult(ctx, *result);
            }
            if (shouldProbeAgain)
            {
                BeginFolderAvailabilityProbe(ctx);
            }
        }
        delete result;
        return 0;
    }
    case WM_BEAN_DISK_SPACE_COMPLETE: {
        auto *result = reinterpret_cast<DiskSpaceProbeResult *>(lParam);
        if (ctx && result)
        {
            ctx->diskSpaceProbeInFlight.store(false, std::memory_order_release);
            const bool shouldProbeAgain = result->requestId != ctx->diskSpaceRequestId;
            if (result->requestId == ctx->diskSpaceRequestId)
            {
                ApplyDiskSpaceProbeResult(ctx, *result);
            }
            if (shouldProbeAgain)
            {
                BeginDiskSpaceProbe(ctx);
            }
        }
        else if (ctx)
        {
            ctx->diskSpaceProbeInFlight.store(false, std::memory_order_release);
        }
        delete result;
        return 0;
    }
    case WM_BEAN_RECORDING_RECONCILIATION_COMPLETE: {
        auto *result = reinterpret_cast<RecordingReconciliationResult *>(lParam);
        if (ctx && result)
        {
            if (result->finished)
                ctx->recordingReconciliationInFlight.store(false, std::memory_order_release);
            const bool shouldReconcileAgain = result->requestId != ctx->recordingReconciliationRequestId;
            if (result->relocatedCount > 0)
            {
                SetStatus(ctx, L"Rediscovered " + std::to_wstring(result->relocatedCount) + L" relocated recording" +
                                   (result->relocatedCount == 1 ? L"." : L"s."));
            }
            if (!result->error.empty())
            {
                SetStatus(ctx, L"Recording reconciliation warning: " + result->error);
            }
            if (result->relocatedCount > 0)
                BeginLibraryRefresh(ctx);
            if (shouldReconcileAgain && result->finished)
            {
                BeginRecordingReconciliation(ctx);
            }
        }
        else if (ctx)
        {
            ctx->recordingReconciliationInFlight.store(false, std::memory_order_release);
        }
        delete result;
        return 0;
    }
    case WM_BEAN_FFMPEG_PROBE_COMPLETE: {
        auto *result = reinterpret_cast<FfmpegProbeResult *>(lParam);
        if (ctx && result)
        {
            const bool wasDetected = ctx->ffmpegDetected;
            ctx->ffmpegDetected = result->runnable;
            ctx->ffmpegExecutablePath = result->executablePath;
            ctx->ffmpegProbeInFlight = false;
            if (ctx->ffmpegIcon)
            {
                InvalidateRect(ctx->ffmpegIcon, nullptr, TRUE);
            }
            if (ctx->ffmpegText)
            {
                UpdateTransparentStaticText(ctx->ffmpegText, ctx->ffmpegDetected ? L"FFmpeg available for trim"
                                                                                 : L"FFmpeg not found for trim");
            }
            RefreshClipsPlaybackControls(ctx);
            if (wasDetected != ctx->ffmpegDetected)
            {
                if (ctx->statusTabButton)
                {
                    InvalidateRect(ctx->statusTabButton, nullptr, TRUE);
                }
                ApplyTaskbarOverlayState(ctx);
            }
        }
        else if (ctx)
        {
            ctx->ffmpegProbeInFlight = false;
        }
        delete result;
        return 0;
    }
    default:
        return std::nullopt;
    }
}
