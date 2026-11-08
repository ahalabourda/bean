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

#include "app/AppConfigurationController.h"

using bean::util::ToUtf8;
using bean::util::ToWide;
void PullSettingsFromUi(AppContext *ctx)
{
    if (!ctx)
    {
        return;
    }

    ctx->services.settings.outputDirectory = GetWindowTextString(ctx->configuration.outputEdit);
    ctx->services.settings.wowInstallDirectory = GetWindowTextString(ctx->configuration.wowLogEdit);
    if (ctx->configuration.recordingResolutionCombo)
    {
        const LRESULT selectedIndex = SendMessageW(ctx->configuration.recordingResolutionCombo, CB_GETCURSEL, 0, 0);
        if (selectedIndex >= 0)
        {
            const LRESULT selectedHeight = SendMessageW(ctx->configuration.recordingResolutionCombo, CB_GETITEMDATA,
                                                        static_cast<WPARAM>(selectedIndex), 0);
            if (selectedHeight != CB_ERR)
            {
                ctx->services.settings.recordingResolutionHeight = static_cast<int>(selectedHeight);
            }
        }
    }
    ctx->services.settings.fps = ReadIntControl(ctx->configuration.fpsEdit, 60);
    ctx->services.settings.postRunStopDelaySeconds =
        (std::max)(0, ReadIntControl(ctx->configuration.postRunDelayEdit, 30));
    ctx->services.settings.clipDurationSeconds =
        (std::clamp)(ReadIntControl(ctx->configuration.clipDurationEdit, 30), 1, 3600);
    const bool customBlockerImage =
        ctx->chatPrivacy.blockerImageCustomRadio &&
        SendMessageW(ctx->chatPrivacy.blockerImageCustomRadio, BM_GETCHECK, 0, 0) == BST_CHECKED;
    ctx->services.settings.chatBlockerCustomImagePath =
        customBlockerImage ? ResolveSelectedChatBlockerImagePath(ctx) : std::filesystem::path();
    ctx->services.settings.chatBlockerUseCustomImage =
        customBlockerImage && !ctx->services.settings.chatBlockerCustomImagePath.empty();
    ctx->services.settings.chatBlockerCustomImageSourceWidth =
        customBlockerImage ? (std::max)(0, ctx->chatPrivacy.blockerCustomSourceWidth) : 0;
    ctx->services.settings.chatBlockerCustomImageSourceHeight =
        customBlockerImage ? (std::max)(0, ctx->chatPrivacy.blockerCustomSourceHeight) : 0;
    ctx->services.settings.chatBlockerWidth =
        (std::max)(0, ReadIntControl(ctx->chatPrivacy.blockerWidthEdit, ctx->services.settings.chatBlockerWidth));
    ctx->services.settings.chatBlockerHeight =
        (std::max)(0, ReadIntControl(ctx->chatPrivacy.blockerHeightEdit, ctx->services.settings.chatBlockerHeight));
    RememberChatBlockerSizeForSelectedImage(ctx);
    ctx->services.settings.chatBlockerAnchor = ChatBlockerAnchorFromComboIndex(
        static_cast<int>(SendMessageW(ctx->chatPrivacy.blockerAnchorCombo, CB_GETCURSEL, 0, 0)));
    ctx->services.settings.chatBlockerEnabled =
        (SendMessageW(ctx->chatPrivacy.blockerEnabledCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);

    const int encoderIndex = static_cast<int>(SendMessageW(ctx->configuration.encoderCombo, CB_GETCURSEL, 0, 0));
    if (encoderIndex == 1)
    {
        ctx->services.settings.videoEncoder = "nvenc";
    }
    else if (encoderIndex == 2)
    {
        ctx->services.settings.videoEncoder = "amf";
    }
    else if (encoderIndex == 3)
    {
        ctx->services.settings.videoEncoder = "qsv";
    }
    else if (encoderIndex == 4)
    {
        ctx->services.settings.videoEncoder = "x264";
    }
    else
    {
        ctx->services.settings.videoEncoder = "gpu_auto";
    }

    const int presetIndex = static_cast<int>(SendMessageW(ctx->configuration.presetCombo, CB_GETCURSEL, 0, 0));
    if (presetIndex == 0)
    {
        ctx->services.settings.encoderPreset = "ultra";
    }
    else if (presetIndex == 1)
    {
        ctx->services.settings.encoderPreset = "high";
    }
    else if (presetIndex == 2)
    {
        ctx->services.settings.encoderPreset = "medium";
    }
    else if (presetIndex == 3)
    {
        ctx->services.settings.encoderPreset = "low";
    }
    else
    {
        ctx->services.settings.encoderPreset = "minimum";
    }

    const int containerIndex = static_cast<int>(SendMessageW(ctx->configuration.containerCombo, CB_GETCURSEL, 0, 0));
    ctx->services.settings.videoContainer = (containerIndex == 1) ? "mp4" : "mkv";
    if (SendMessageW(ctx->configuration.audioScopeCheck, BM_GETCHECK, 0, 0) == BST_CHECKED)
    {
        ctx->services.settings.audioCaptureScope = bean::core::AppSettings::AudioCaptureScope::WowOnly;
    }
    else if (ctx->configuration.audioScopeWowDiscordRadio &&
             SendMessageW(ctx->configuration.audioScopeWowDiscordRadio, BM_GETCHECK, 0, 0) == BST_CHECKED)
    {
        ctx->services.settings.audioCaptureScope = bean::core::AppSettings::AudioCaptureScope::WowAndDiscord;
    }
    else
    {
        ctx->services.settings.audioCaptureScope = bean::core::AppSettings::AudioCaptureScope::AllDesktop;
    }
    ctx->services.settings.captureMicrophone =
        (SendMessageW(ctx->configuration.microphoneCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);
    ctx->services.settings.microphoneNoiseSuppression =
        (ctx->configuration.microphoneNoiseSuppressionCheck &&
         SendMessageW(ctx->configuration.microphoneNoiseSuppressionCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);
    const int microphoneIndex = static_cast<int>(SendMessageW(ctx->configuration.microphoneCombo, CB_GETCURSEL, 0, 0));
    if (microphoneIndex >= 0 && static_cast<size_t>(microphoneIndex) < ctx->configuration.microphoneOptions.size())
    {
        ctx->services.settings.microphoneDeviceId =
            ctx->configuration.microphoneOptions[static_cast<size_t>(microphoneIndex)].deviceId;
    }
    else if (ctx->services.settings.microphoneDeviceId.empty())
    {
        ctx->services.settings.microphoneDeviceId = "default";
    }
}

void CommitChatBlockerSettings(AppContext *ctx)
{
    if (!ctx || !ctx->services.orchestrator || !ctx->chatPrivacy.blockerAutoSaveArmed)
    {
        return;
    }

    const bool customBlockerImage =
        ctx->chatPrivacy.blockerImageCustomRadio &&
        SendMessageW(ctx->chatPrivacy.blockerImageCustomRadio, BM_GETCHECK, 0, 0) == BST_CHECKED;
    ctx->services.settings.chatBlockerCustomImagePath =
        customBlockerImage ? ResolveSelectedChatBlockerImagePath(ctx) : std::filesystem::path();
    ctx->services.settings.chatBlockerUseCustomImage =
        customBlockerImage && !ctx->services.settings.chatBlockerCustomImagePath.empty();
    ctx->services.settings.chatBlockerCustomImageSourceWidth =
        customBlockerImage ? (std::max)(0, ctx->chatPrivacy.blockerCustomSourceWidth) : 0;
    ctx->services.settings.chatBlockerCustomImageSourceHeight =
        customBlockerImage ? (std::max)(0, ctx->chatPrivacy.blockerCustomSourceHeight) : 0;
    ctx->services.settings.chatBlockerWidth =
        (std::max)(0, ReadIntControl(ctx->chatPrivacy.blockerWidthEdit, ctx->services.settings.chatBlockerWidth));
    ctx->services.settings.chatBlockerHeight =
        (std::max)(0, ReadIntControl(ctx->chatPrivacy.blockerHeightEdit, ctx->services.settings.chatBlockerHeight));
    RememberChatBlockerSizeForSelectedImage(ctx);
    const int anchorIndex = static_cast<int>(SendMessageW(ctx->chatPrivacy.blockerAnchorCombo, CB_GETCURSEL, 0, 0));
    ctx->services.settings.chatBlockerAnchor = ChatBlockerAnchorFromComboIndex(anchorIndex);
    ctx->services.settings.chatBlockerEnabled =
        (SendMessageW(ctx->chatPrivacy.blockerEnabledCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);

    std::string error;
    if (!ctx->services.settingsStore.Save(ctx->services.settings, error))
    {
        SetStatus(ctx, std::wstring(L"Auto-save failed: ") + ToWide(error));
        return;
    }
    ctx->chatPrivacy.blockerSettingsDirty = false;
    ctx->services.orchestrator->ApplySettingsAsync(ctx->services.settings);
}

void CommitConfigurationSettings(AppContext *ctx)
{
    if (!ctx || !ctx->services.orchestrator || !ctx->configuration.configurationAutoSaveArmed)
    {
        return;
    }

    const auto previousWowInstallDirectory = ctx->services.settings.wowInstallDirectory;
    PullSettingsFromUi(ctx);

    std::string error;
    if (!ctx->services.settingsStore.Save(ctx->services.settings, error))
    {
        SetStatus(ctx, std::wstring(L"Auto-save failed: ") + ToWide(error));
        return;
    }
    ctx->configuration.configurationSettingsDirty = false;
    ctx->services.orchestrator->ApplySettingsAsync(ctx->services.settings);
    BeginDiskSpaceProbe(ctx);
    if (ctx->services.orchestrator->IsMonitoring() &&
        ctx->services.orchestrator->GetState() == bean::core::OrchestratorState::Armed &&
        previousWowInstallDirectory != ctx->services.settings.wowInstallDirectory)
    {
        ctx->services.orchestrator->StopMonitoringAsync();
        std::string monitoringError;
        ctx->services.orchestrator->StartMonitoringAsync(monitoringError);
    }
}

// Restarting an existing timer resets its countdown, so repeated calls while the
// user is still typing collapse into a single save once they pause.
void ScheduleAutoSave(AppContext *ctx, UINT_PTR timerId)
{
    if (!ctx || ctx->shuttingDown.load(std::memory_order_acquire) || !ctx->mainWindow)
    {
        return;
    }
    if (timerId == kChatBlockerAutoSaveTimerId)
    {
        ctx->chatPrivacy.blockerSettingsDirty = true;
    }
    else if (timerId == kConfigurationAutoSaveTimerId)
    {
        ctx->configuration.configurationSettingsDirty = true;
    }
    SetTimer(ctx->mainWindow, timerId, kAutoSaveDebounceMs, nullptr);
}

void AutoSaveChatBlockerSettings(AppContext *ctx)
{
    ScheduleAutoSave(ctx, kChatBlockerAutoSaveTimerId);
}

void AutoSaveConfigurationSettings(AppContext *ctx)
{
    ScheduleAutoSave(ctx, kConfigurationAutoSaveTimerId);
}

// Runs any save still sitting in the debounce window. Called before the window
// goes away so a quick edit-then-close cannot lose the change.
void FlushPendingAutoSaves(AppContext *ctx)
{
    if (!ctx || !ctx->mainWindow)
    {
        return;
    }
    if (KillTimer(ctx->mainWindow, kConfigurationAutoSaveTimerId) || ctx->configuration.configurationSettingsDirty)
    {
        CommitConfigurationSettings(ctx);
    }
    if (KillTimer(ctx->mainWindow, kChatBlockerAutoSaveTimerId) || ctx->chatPrivacy.blockerSettingsDirty)
    {
        CommitChatBlockerSettings(ctx);
    }
}

void ApplyFolderAvailabilityResult(AppContext *ctx, const FolderAvailabilityResult &result)
{
    if (!ctx)
    {
        return;
    }

    const bool wasOutputAvailable = ctx->configuration.outputAvailable;
    const bool wasWowLogAvailable = ctx->configuration.wowLogAvailable;
    const bool wasOutputFolderWillBeCreated = ctx->configuration.outputFolderWillBeCreatedOnRecordStart;
    const bool wasConfigurationValid = (wasOutputAvailable || wasOutputFolderWillBeCreated) && wasWowLogAvailable;

    ctx->configuration.outputAvailable = result.outputAvailable;
    ctx->configuration.wowLogAvailable = result.wowLogAvailable;
    ctx->configuration.outputFolderWillBeCreatedOnRecordStart = result.outputFolderWillBeCreatedOnRecordStart;
    const bool outputStatusChanged =
        wasOutputAvailable != ctx->configuration.outputAvailable ||
        wasOutputFolderWillBeCreated != ctx->configuration.outputFolderWillBeCreatedOnRecordStart;
    const bool wowLogStatusChanged = wasWowLogAvailable != ctx->configuration.wowLogAvailable;
    const bool configurationValid =
        (ctx->configuration.outputAvailable || ctx->configuration.outputFolderWillBeCreatedOnRecordStart) &&
        ctx->configuration.wowLogAvailable;

    if (ctx->configuration.outputStatus)
    {
        const wchar_t *outputStatusText =
            ctx->configuration.outputAvailable
                ? L"\x2713"
                : (ctx->configuration.outputFolderWillBeCreatedOnRecordStart ? L"(!)" : L"X");
        if (outputStatusChanged || GetWindowTextString(ctx->configuration.outputStatus) != outputStatusText)
        {
            SetWindowTextW(ctx->configuration.outputStatus, outputStatusText);
            InvalidateRect(ctx->configuration.outputStatus, nullptr, FALSE);
        }
    }
    if (ctx->configuration.wowLogStatus)
    {
        const wchar_t *wowLogStatusText = ctx->configuration.wowLogAvailable ? L"\x2713" : L"X";
        if (wowLogStatusChanged || GetWindowTextString(ctx->configuration.wowLogStatus) != wowLogStatusText)
        {
            SetWindowTextW(ctx->configuration.wowLogStatus, wowLogStatusText);
            InvalidateRect(ctx->configuration.wowLogStatus, nullptr, FALSE);
        }
    }
    if (ctx->configurationTabButton && wasConfigurationValid != configurationValid)
    {
        InvalidateRect(ctx->configurationTabButton, nullptr, FALSE);
    }
    if (ctx->activeTab == AppContext::MainTab::Recordings)
    {
        RefreshRecordingsList(ctx);
    }
    else if (ctx->activeTab == AppContext::MainTab::YouTube)
    {
        RefreshYouTubeMediaList(ctx);
    }
    else if (ctx->activeTab == AppContext::MainTab::Clips)
    {
        RefreshClipsSourceList(ctx);
    }
}

void PushSettingsToUi(AppContext *ctx)
{
    if (!ctx)
    {
        return;
    }

    SetWindowTextW(ctx->configuration.outputEdit,
                   ToWide(bean::util::ToUtf8(ctx->services.settings.outputDirectory)).c_str());
    SetWindowTextW(ctx->configuration.wowLogEdit,
                   ToWide(bean::util::ToUtf8(ctx->services.settings.wowInstallDirectory)).c_str());
    ctx->detectedWowClientWidth = ctx->services.settings.detectedWowClientWidth;
    ctx->detectedWowClientHeight = ctx->services.settings.detectedWowClientHeight;
    ctx->detectedWowEdition = ctx->services.settings.detectedWowEdition;
    ctx->wowWindowDetected = ctx->detectedWowClientWidth > 0 && ctx->detectedWowClientHeight > 0;
    RefreshRecordingResolutionOptions(ctx);
    SetWindowTextW(ctx->configuration.fpsEdit, ToWide(std::to_string(ctx->services.settings.fps)).c_str());
    SetWindowTextW(ctx->configuration.postRunDelayEdit,
                   ToWide(std::to_string(ctx->services.settings.postRunStopDelaySeconds)).c_str());
    SetWindowTextW(ctx->configuration.clipDurationEdit,
                   ToWide(std::to_string(ctx->services.settings.clipDurationSeconds)).c_str());
    PushKeybindsToUi(ctx);
    if (ctx->customizeThemeCombo)
    {
        SendMessageW(ctx->customizeThemeCombo, CB_SETCURSEL,
                     static_cast<WPARAM>(ThemeIndexForId(ctx->services.settings.theme)), 0);
    }
    const std::wstring selectedCustomImageFileName =
        ctx->services.settings.chatBlockerCustomImagePath.filename().wstring();
    RefreshChatBlockerImageCombo(ctx, selectedCustomImageFileName);
    SendMessageW(ctx->chatPrivacy.blockerImageBlankRadio, BM_SETCHECK,
                 ctx->services.settings.chatBlockerUseCustomImage ? BST_UNCHECKED : BST_CHECKED, 0);
    SendMessageW(ctx->chatPrivacy.blockerImageCustomRadio, BM_SETCHECK,
                 ctx->services.settings.chatBlockerUseCustomImage ? BST_CHECKED : BST_UNCHECKED, 0);
    ctx->chatPrivacy.blockerCustomSourceWidth = (std::max)(0, ctx->services.settings.chatBlockerCustomImageSourceWidth);
    ctx->chatPrivacy.blockerCustomSourceHeight =
        (std::max)(0, ctx->services.settings.chatBlockerCustomImageSourceHeight);
    SyncChatBlockerSelectionToImageMetadata(ctx, false);
    SetWindowTextW(ctx->chatPrivacy.blockerWidthEdit,
                   ToWide(std::to_string(ctx->services.settings.chatBlockerWidth)).c_str());
    SetWindowTextW(ctx->chatPrivacy.blockerHeightEdit,
                   ToWide(std::to_string(ctx->services.settings.chatBlockerHeight)).c_str());
    SendMessageW(ctx->chatPrivacy.blockerAnchorCombo, CB_SETCURSEL,
                 static_cast<WPARAM>(ChatBlockerAnchorToComboIndex(ctx->services.settings.chatBlockerAnchor)), 0);
    SendMessageW(ctx->chatPrivacy.blockerEnabledCheck, BM_SETCHECK,
                 ctx->services.settings.chatBlockerEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    RefreshChatBlockerImageControls(ctx);

    int encoderIndex = 0;
    if (ctx->services.settings.videoEncoder == "nvenc")
    {
        encoderIndex = 1;
    }
    else if (ctx->services.settings.videoEncoder == "amf")
    {
        encoderIndex = 2;
    }
    else if (ctx->services.settings.videoEncoder == "qsv")
    {
        encoderIndex = 3;
    }
    else if (ctx->services.settings.videoEncoder == "x264")
    {
        encoderIndex = 4;
    }
    SendMessageW(ctx->configuration.encoderCombo, CB_SETCURSEL, static_cast<WPARAM>(encoderIndex), 0);

    int presetIndex = 1;
    if (ctx->services.settings.encoderPreset == "ultra")
    {
        presetIndex = 0;
    }
    else if (ctx->services.settings.encoderPreset == "medium")
    {
        presetIndex = 2;
    }
    else if (ctx->services.settings.encoderPreset == "low")
    {
        presetIndex = 3;
    }
    else if (ctx->services.settings.encoderPreset == "minimum")
    {
        presetIndex = 4;
    }
    else if (ctx->services.settings.encoderPreset == "balanced")
    {
        presetIndex = 2;
    }
    else if (ctx->services.settings.encoderPreset == "speed")
    {
        presetIndex = 3;
    }
    else if (ctx->services.settings.encoderPreset == "quality")
    {
        presetIndex = 1;
    }
    SendMessageW(ctx->configuration.presetCombo, CB_SETCURSEL, static_cast<WPARAM>(presetIndex), 0);

    int containerIndex = 0;
    if (ctx->services.settings.videoContainer == "mp4")
    {
        containerIndex = 1;
    }
    SendMessageW(ctx->configuration.containerCombo, CB_SETCURSEL, static_cast<WPARAM>(containerIndex), 0);
    SendMessageW(ctx->configuration.audioScopeCheck, BM_SETCHECK,
                 ctx->services.settings.audioCaptureScope == bean::core::AppSettings::AudioCaptureScope::WowOnly
                     ? BST_CHECKED
                     : BST_UNCHECKED,
                 0);
    if (ctx->configuration.audioScopeWowDiscordRadio)
    {
        SendMessageW(ctx->configuration.audioScopeWowDiscordRadio, BM_SETCHECK,
                     ctx->services.settings.audioCaptureScope ==
                             bean::core::AppSettings::AudioCaptureScope::WowAndDiscord
                         ? BST_CHECKED
                         : BST_UNCHECKED,
                     0);
    }
    SendMessageW(ctx->configuration.audioScopeAllRadio, BM_SETCHECK,
                 ctx->services.settings.audioCaptureScope == bean::core::AppSettings::AudioCaptureScope::AllDesktop
                     ? BST_CHECKED
                     : BST_UNCHECKED,
                 0);
    SendMessageW(ctx->configuration.microphoneCheck, BM_SETCHECK,
                 ctx->services.settings.captureMicrophone ? BST_CHECKED : BST_UNCHECKED, 0);
    if (ctx->configuration.microphoneNoiseSuppressionCheck)
    {
        SendMessageW(ctx->configuration.microphoneNoiseSuppressionCheck, BM_SETCHECK,
                     ctx->services.settings.microphoneNoiseSuppression ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    RefreshMicrophoneDeviceOptionsUi(ctx);
    if (ctx->youtube.privacyCombo)
    {
        SendMessageW(ctx->youtube.privacyCombo, CB_SETCURSEL, 0, 0);
    }
    RequestFolderAvailabilityRefresh(ctx);
    RefreshYouTubeUiState(ctx);
}
