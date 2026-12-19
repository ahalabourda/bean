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
using bean::util::ToUtf8;
using bean::util::ToWide;
using bean::util::Trim;
void SetActiveTab(AppContext *ctx, AppContext::MainTab tab)
{
    ApplyActiveTab(ctx, tab, RefreshLiveStatus);
}

void OpenRecordingInClipmaker(AppContext *ctx, int recordingIndex)
{
    if (!ctx || recordingIndex < 0 || static_cast<size_t>(recordingIndex) >= ctx->recordings.recordingItems.size())
    {
        return;
    }

    const auto requestedPath =
        ctx->recordings.recordingItems[static_cast<size_t>(recordingIndex)].path.lexically_normal();
    SetActiveTab(ctx, AppContext::MainTab::Clips);
    if (!ctx->clips.sourceCombo)
    {
        return;
    }

    int matchingSourceIndex = -1;
    for (size_t index = 0; index < ctx->clips.clipSourceItems.size(); ++index)
    {
        if (ctx->clips.clipSourceItems[index].lexically_normal() == requestedPath)
        {
            matchingSourceIndex = static_cast<int>(index);
            break;
        }
    }
    if (matchingSourceIndex < 0)
    {
        std::error_code pathEc;
        if (std::filesystem::exists(requestedPath, pathEc) && !pathEc)
        {
            ctx->clips.clipSourceItems.push_back(requestedPath);
            const auto displayName = requestedPath.filename().wstring();
            SendMessageW(ctx->clips.sourceCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(displayName.c_str()));
            matchingSourceIndex = static_cast<int>(ctx->clips.clipSourceItems.size() - 1);
        }
    }
    if (matchingSourceIndex < 0)
    {
        SetStatus(ctx, L"Selected recording is unavailable in Clipmaker.");
        return;
    }

    SendMessageW(ctx->clips.sourceCombo, CB_SETCURSEL, static_cast<WPARAM>(matchingSourceIndex), 0);
    LoadClipFromSelection(ctx, true);
}

void HandleCommand(HWND hwnd, AppContext *ctx, int controlId)
{
    if (!ctx)
    {
        return;
    }

    if (controlId == IDC_YOUTUBE_UPLOAD_BUTTON)
    {
        PullSettingsFromUi(ctx);
    }
    if (HandleYouTubeCommand(hwnd, ctx, controlId))
    {
        RefreshLiveStatus(ctx);
        return;
    }
    switch (controlId)
    {
    case IDC_TAB_STATUS:
        SetActiveTab(ctx, AppContext::MainTab::Status);
        break;
    case IDC_TAB_CONFIGURATION:
        SetActiveTab(ctx, AppContext::MainTab::Configuration);
        break;
    case IDC_TAB_CHAT_PRIVACY:
        SetActiveTab(ctx, AppContext::MainTab::ChatPrivacy);
        break;
    case IDC_TAB_RECORDINGS:
        SetActiveTab(ctx, AppContext::MainTab::Recordings);
        break;
    case IDC_TAB_YOUTUBE:
        SetActiveTab(ctx, AppContext::MainTab::YouTube);
        break;
    case IDC_TAB_CLIPS:
        SetActiveTab(ctx, AppContext::MainTab::Clips);
        break;
    case IDC_TAB_KEYBINDS:
        SetActiveTab(ctx, AppContext::MainTab::Keybinds);
        break;
    case IDC_TAB_ABOUT:
        SetActiveTab(ctx, AppContext::MainTab::About);
        RefreshAboutUpdateButtonState(ctx);
        break;
    case IDC_OUTPUT_BROWSE: {
        const auto folder = PickFolder(hwnd);
        if (!folder.empty())
        {
            SetWindowTextW(ctx->configuration.outputEdit, folder.c_str());
            RequestFolderAvailabilityRefresh(ctx);
            AutoSaveConfigurationSettings(ctx);
        }
        break;
    }
    case IDC_LOG_BROWSE: {
        const auto folder = PickFolder(hwnd);
        if (!folder.empty())
        {
            SetWindowTextW(ctx->configuration.wowLogEdit, folder.c_str());
            RequestFolderAvailabilityRefresh(ctx);
            AutoSaveConfigurationSettings(ctx);
        }
        break;
    }
    case IDC_MICROPHONE_CHECK: {
        RefreshMicrophoneOptionsUi(ctx);
        break;
    }
    case IDC_CHAT_BLOCKER_ANCHOR_COMBO:
        AutoSaveChatBlockerSettings(ctx);
        if (ctx->chatPrivacy.preview)
        {
            InvalidateRect(ctx->chatPrivacy.preview, nullptr, FALSE);
        }
        break;
    case IDC_CHAT_BLOCKER_IMAGE_BLANK_RADIO:
        RefreshChatBlockerImageControls(ctx);
        AutoSaveChatBlockerSettings(ctx);
        if (ctx->chatPrivacy.preview)
        {
            InvalidateRect(ctx->chatPrivacy.preview, nullptr, FALSE);
        }
        break;
    case IDC_CHAT_BLOCKER_IMAGE_CUSTOM_RADIO:
        SyncChatBlockerSelectionToImageMetadata(ctx, true);
        RefreshChatBlockerImageControls(ctx);
        AutoSaveChatBlockerSettings(ctx);
        if (ctx->chatPrivacy.preview)
        {
            InvalidateRect(ctx->chatPrivacy.preview, nullptr, FALSE);
        }
        break;
    case IDC_CHAT_BLOCKER_IMAGE_IMPORT_BUTTON: {
        const auto selectedFile = PickImageFile(hwnd);
        if (selectedFile.empty())
        {
            break;
        }
        std::wstring saveError;
        if (!SaveCustomChatBlockerImage(ctx, selectedFile, saveError))
        {
            SetStatus(ctx, std::wstring(L"Custom chat blocker image error: ") + saveError);
            break;
        }
        SetStatus(ctx, L"Custom chat blocker image imported successfully.");
        SendMessageW(ctx->chatPrivacy.blockerImageCustomRadio, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(ctx->chatPrivacy.blockerImageBlankRadio, BM_SETCHECK, BST_UNCHECKED, 0);
        SyncChatBlockerSelectionToImageMetadata(ctx, true);
        RefreshChatBlockerImageControls(ctx);
        AutoSaveChatBlockerSettings(ctx);
        if (ctx->chatPrivacy.preview)
        {
            InvalidateRect(ctx->chatPrivacy.preview, nullptr, FALSE);
        }
        break;
    }
    case IDC_CHAT_BLOCKER_IMAGE_OPEN_FOLDER_BUTTON: {
        const auto imagesDirectory = ResolveChatBlockerImagesDirectory(ctx);
        if (imagesDirectory.empty())
        {
            SetStatus(ctx, L"Custom image folder is unavailable.");
            break;
        }
        std::error_code ec;
        std::filesystem::create_directories(imagesDirectory, ec);
        if (ec)
        {
            SetStatus(ctx, std::wstring(L"Failed to open image folder: ") + ToWide(ec.message()));
            break;
        }
        const auto result = reinterpret_cast<intptr_t>(
            ShellExecuteW(hwnd, L"open", imagesDirectory.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32)
        {
            SetStatus(ctx, L"Failed to open custom image folder.");
        }
        RefreshChatBlockerImageCombo(ctx, {});
        RefreshChatBlockerImageControls(ctx);
        if (ctx->chatPrivacy.preview)
        {
            InvalidateRect(ctx->chatPrivacy.preview, nullptr, FALSE);
        }
        break;
    }
    case IDC_CHAT_BLOCKER_ENABLED_CHECK:
        AutoSaveChatBlockerSettings(ctx);
        if (ctx->chatPrivacy.preview)
        {
            InvalidateRect(ctx->chatPrivacy.preview, nullptr, FALSE);
        }
        break;
    case IDC_RECORDINGS_REFRESH:
        RefreshRecordingsList(ctx);
        break;
    case IDC_YOUTUBE_REFRESH:
        RefreshYouTubeMediaList(ctx);
        SetStatus(ctx, L"YouTube media list refreshed.");
        break;
    case IDC_YOUTUBE_MEDIA_LIST:
        UpdateYouTubeMediaSelection(ctx);
        break;
    case IDC_CLIPS_REFRESH:
        RefreshClipsSourceList(ctx);
        SetStatus(ctx, L"Clip source list refreshed.");
        break;
    case IDC_CLIPS_SOURCE_COMBO:
        LoadClipFromSelection(ctx, true);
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
    case IDC_RECORDINGS_OPEN_FOLDER: {
        std::wstring folder = GetWindowTextString(ctx->configuration.outputEdit);
        if (folder.empty())
        {
            folder = ToWide(bean::util::ToUtf8(ctx->services.settings.outputDirectory));
        }
        if (!DirectoryExists(folder))
        {
            SetStatus(ctx, L"Cannot open recordings folder: path is unavailable.");
            break;
        }
        const auto result =
            reinterpret_cast<intptr_t>(ShellExecuteW(hwnd, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32)
        {
            SetStatus(ctx, L"Failed to open recordings folder.");
        }
        break;
    }
    case IDC_RECORDINGS_OPEN_DB_FOLDER: {
        if (!ctx->services.runRepository)
        {
            SetStatus(ctx, L"Run metadata repository is unavailable.");
            break;
        }
        const auto dbFolder = ctx->services.runRepository->GetDatabasePath().parent_path();
        if (dbFolder.empty() || !std::filesystem::exists(dbFolder))
        {
            SetStatus(ctx, L"Run metadata database folder is unavailable.");
            break;
        }
        const auto folderWide = dbFolder.wstring();
        const auto result = reinterpret_cast<intptr_t>(
            ShellExecuteW(hwnd, L"open", folderWide.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32)
        {
            SetStatus(ctx, L"Failed to open run metadata database folder.");
        }
        break;
    }
    case IDC_STATUS_OPEN_LOG_FOLDER: {
        const auto folder = ResolveStatusLogDirectory(ctx);
        if (folder.empty())
        {
            SetStatus(ctx, L"Status log folder is unavailable.");
            break;
        }
        std::error_code ec;
        if (!std::filesystem::exists(folder, ec))
        {
            std::filesystem::create_directories(folder, ec);
            if (ec)
            {
                SetStatus(ctx, std::wstring(L"Failed to prepare status log folder: ") + ToWide(ec.message()));
                break;
            }
        }
        const std::wstring folderWide = folder.wstring();
        const auto result = reinterpret_cast<intptr_t>(
            ShellExecuteW(hwnd, L"open", folderWide.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32)
        {
            SetStatus(ctx, L"Failed to open status log folder.");
        }
        break;
    }
    case IDC_STATUS_COPY_LOG_TEXT:
        if (!CopyBeanTextBoxText(ctx->statusText))
        {
            SetStatus(ctx, L"Failed to copy status log text.");
        }
        break;
    case IDC_ABOUT_WEBSITE_BUTTON: {
        const auto result = reinterpret_cast<intptr_t>(
            ShellExecuteW(hwnd, L"open", L"https://andrew.gg/bean", nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32)
        {
            SetStatus(ctx, L"Failed to open website.");
        }
        break;
    }
    case IDC_ABOUT_EMAIL_BUTTON: {
        const auto result = reinterpret_cast<intptr_t>(ShellExecuteW(
            hwnd, L"open", L"mailto:goatrope@gmail.com?subject=BEAN%20Inquiry", nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32)
        {
            SetStatus(ctx, L"Failed to open default email app.");
        }
        break;
    }
    case IDC_ABOUT_DISCORD_BUTTON: {
        const auto result = reinterpret_cast<intptr_t>(
            ShellExecuteW(hwnd, L"open", L"https://discord.gg/57JGRw6x3D", nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32)
        {
            SetStatus(ctx, L"Failed to open Discord support invite.");
        }
        break;
    }
    case IDC_ABOUT_CHECK_UPDATES_BUTTON: {
        const HWND updateButton = GetDlgItem(ctx->aboutPanel, IDC_ABOUT_CHECK_UPDATES_BUTTON);
        const std::wstring buttonText = updateButton ? GetWindowTextString(updateButton) : std::wstring();
        if (buttonText != L"Update now")
        {
            RefreshAboutUpdateButtonState(ctx);
            break;
        }

        EnableWindow(updateButton, FALSE);
        SetWindowTextW(updateButton, L"Updating...");
        UpdateWindow(updateButton);
        std::wstring updateStatus;
        const auto result = bean::app::ApplyUpdate(updateStatus);
        SetStatus(ctx, updateStatus);
        if (result == bean::app::UpdateApplyResult::UpdateReadyAndExitRequested)
        {
            ctx->closeConfirmationBypassRequested = true;
            if (!PostMessageW(hwnd, WM_CLOSE, 0, 0))
            {
                ctx->closeConfirmationBypassRequested = false;
            }
        }
        else
        {
            RefreshAboutUpdateButtonState(ctx);
        }
        break;
    }
    case IDC_RECORD_START: {
        PullSettingsFromUi(ctx);
        std::string prepareError;
        if (!EnsureOutputDirectoryReady(ctx->services.settings.outputDirectory, prepareError))
        {
            SetStatus(ctx, std::wstring(L"Recording start failed: ") + ToWide(prepareError));
            break;
        }
        RequestFolderAvailabilityRefresh(ctx);
        ctx->services.orchestrator->ApplySettingsAsync(ctx->services.settings);
        std::string error;
        ctx->services.orchestrator->StartManualRecordingAsync(error);
        break;
    }
    case IDC_RECORD_STOP: {
        std::string error;
        ctx->services.orchestrator->StopManualRecordingAsync(error);
        break;
    }
    case IDC_KEYBINDS_CREATE_CLIP_REBIND:
        BeginKeybindCapture(ctx, 0);
        break;
    case IDC_KEYBINDS_MANUAL_START_REBIND:
        BeginKeybindCapture(ctx, 1);
        break;
    case IDC_KEYBINDS_MANUAL_STOP_REBIND:
        BeginKeybindCapture(ctx, 2);
        break;
    case IDC_KEYBINDS_CREATE_CLIP_UNBIND:
        UnbindKeybind(ctx, 0);
        break;
    case IDC_KEYBINDS_MANUAL_START_UNBIND:
        UnbindKeybind(ctx, 1);
        break;
    case IDC_KEYBINDS_MANUAL_STOP_UNBIND:
        UnbindKeybind(ctx, 2);
        break;
    case IDC_KEYBINDS_CREATE_CLIP_RESET:
        ResetKeybind(ctx, 0);
        break;
    case IDC_KEYBINDS_MANUAL_START_RESET:
        ResetKeybind(ctx, 1);
        break;
    case IDC_KEYBINDS_MANUAL_STOP_RESET:
        ResetKeybind(ctx, 2);
        break;
    default:
        break;
    }

    RefreshLiveStatus(ctx);
}
