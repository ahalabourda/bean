#include "app/AppCommandController.h"
#include "app/AppResultsController.h"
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

namespace {

constexpr char kYouTubeAuthServerUrl[] = "https://andrew.gg/bean/youtube-auth/";

std::wstring VersionText()
{
    return std::wstring(L"v") + BEAN_APP_VERSION_W;
}

std::wstring MainWindowTitleText()
{
    return std::wstring(kWindowTitleBase) + std::wstring(L" - ") + VersionText();
}

using bean::util::ToUtf8;
using bean::util::ToWide;
using bean::util::Trim;




LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    AppContext* ctx = reinterpret_cast<AppContext*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (auto result = HandleAppResult(hwnd, ctx, message, wParam, lParam)) return *result;

    switch (message) {
    case WM_CREATE: {
        auto* createStruct = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* appCtx = reinterpret_cast<AppContext*>(createStruct->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(appCtx));
        ctx = appCtx;
        // Main-window controls are configured during WM_CREATE, so store it immediately.
        ctx->mainWindow = hwnd;
        ApplySelectedTheme(ctx);

        CreateAppPanels(ctx, hwnd);
        SetWindowSubclass(ctx->statusPanel, PanelMessageForwarder, 1, 0);
        SetWindowSubclass(ctx->recorderPanel, PanelMessageForwarder, 2, 0);
        SetWindowSubclass(ctx->chatPrivacy.privacyPanel, PanelMessageForwarder, 3, 0);
        SetWindowSubclass(ctx->recordings.panel, PanelMessageForwarder, 4, 0);
        SetWindowSubclass(ctx->youtube.panel, PanelMessageForwarder, 5, 0);
        SetWindowSubclass(ctx->clips.panel, PanelMessageForwarder, 6, 0);
        SetWindowSubclass(ctx->keybinds.keybindsPanel, PanelMessageForwarder, 8, 0);
        SetWindowSubclass(ctx->aboutPanel, PanelMessageForwarder, 7, 0);
        SetWindowSubclass(ctx->configuration.presetHelpIcon, HoverTooltipSubclassProc, 1, reinterpret_cast<DWORD_PTR>(ctx));
        SetWindowSubclass(ctx->configuration.postRunDelayHelpIcon, HoverTooltipSubclassProc, 1, reinterpret_cast<DWORD_PTR>(ctx));
        SetWindowSubclass(ctx->configuration.outputStatus, HoverTooltipSubclassProc, 1, reinterpret_cast<DWORD_PTR>(ctx));
        SetWindowSubclass(ctx->advancedLoggingHelpIcon, HoverTooltipSubclassProc, 1, reinterpret_cast<DWORD_PTR>(ctx));
        SetWindowSubclass(ctx->diskSpaceHelpIcon, HoverTooltipSubclassProc, 1, reinterpret_cast<DWORD_PTR>(ctx));
        SetWindowSubclass(ctx->youtube.uploadStatus, YouTubeUploadStatusSubclassProc, 4, reinterpret_cast<DWORD_PTR>(ctx));
        if (ctx->clips.timeline) {
            SetWindowSubclass(ctx->clips.timeline, ClipsSliderSubclassProc, 1, reinterpret_cast<DWORD_PTR>(ctx));
        }
        if (ctx->clips.volumeSlider) {
            SetWindowSubclass(ctx->clips.volumeSlider, ClipsSliderSubclassProc, 1, reinterpret_cast<DWORD_PTR>(ctx));
        }
        RefreshChatBlockerImageCombo(ctx, {});
        RefreshChatBlockerImageControls(ctx);
        EnsureParticipantSpecIconList(ctx);
        RefreshClipsPlaybackControls(ctx);
        ConfigureStyledButtons(ctx);
        ConfigureModernControls(ctx);
        ApplyUiFonts(hwnd);
        ApplyRecordingsFonts(ctx);
        if (gTheme.mutedHintFont) {
            const std::array<int, 4> filterHintLabels = {
                IDC_RECORDINGS_FILTER_TYPE_LABEL,
                IDC_RECORDINGS_FILTER_TIMED_LABEL,
                IDC_RECORDINGS_FILTER_KEY_LABEL,
                IDC_RECORDINGS_FILTER_CHARS_LABEL};
            for (const int id : filterHintLabels) {
                HWND label = GetDlgItem(ctx->recordings.panel, id);
                if (label) {
                    SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(gTheme.mutedHintFont), TRUE);
                }
            }
        }
        HWND autoSaveHint = GetDlgItem(ctx->recorderPanel, IDC_CONFIGURATION_AUTOSAVE_HINT);
        if (autoSaveHint && gTheme.mutedHintFont) {
            SendMessageW(autoSaveHint, WM_SETFONT, reinterpret_cast<WPARAM>(gTheme.mutedHintFont), TRUE);
        }
        HWND keybindAutoSaveHint = GetDlgItem(ctx->keybinds.keybindsPanel, IDC_KEYBINDS_AUTOSAVE_HINT);
        if (keybindAutoSaveHint && gTheme.mutedHintFont) {
            SendMessageW(keybindAutoSaveHint, WM_SETFONT, reinterpret_cast<WPARAM>(gTheme.mutedHintFont), TRUE);
        }
        if (ctx->configuration.outputStatus && gTheme.statusIndicatorFont) {
            SendMessageW(ctx->configuration.outputStatus, WM_SETFONT, reinterpret_cast<WPARAM>(gTheme.statusIndicatorFont), TRUE);
        }
        ConfigureConfigurationTooltips(ctx);
        if (gTheme.headingFont) {
            HWND titleLabel = GetDlgItem(ctx->aboutPanel, IDC_ABOUT_TITLE_LABEL);
            if (titleLabel) {
                SendMessageW(titleLabel, WM_SETFONT, reinterpret_cast<WPARAM>(gTheme.headingFont), TRUE);
            }
        }
        HWND aboutFlavorText = GetDlgItem(ctx->aboutPanel, IDC_ABOUT_FLAVOR_TEXT);
        if (aboutFlavorText && gTheme.mutedItalicHintFont) {
            SendMessageW(aboutFlavorText, WM_SETFONT, reinterpret_cast<WPARAM>(gTheme.mutedItalicHintFont), TRUE);
        }
        SendMessageW(ctx->youtube.uploadProgress, PBM_SETBARCOLOR, 0, static_cast<LPARAM>(kColorListSelection));
        SendMessageW(ctx->youtube.uploadProgress, PBM_SETBKCOLOR, 0, static_cast<LPARAM>(kColorInputBg));

        const std::wstring statusLogInitError = InitializeStatusLogFile(ctx);
        if (!statusLogInitError.empty()) {
            SetStatus(ctx, std::wstring(L"Status log unavailable: ") + statusLogInitError);
        }
        PushSettingsToUi(ctx);
        RefreshLiveStatus(ctx);
        SetActiveTab(ctx, AppContext::MainTab::Status);
        if (!ctx->services.settings.youtubeRefreshToken.empty() && ctx->services.settings.youtubeChannelId.empty() && ctx->services.settings.youtubeChannelTitle.empty()) {
            ResolveLinkedYouTubeIdentityAsync(ctx, false);
        }
        LogSessionDiagnostics(ctx);
        SetStatus(ctx, L"Ready.");
        PullSettingsFromUi(ctx);
        ctx->services.orchestrator->ApplySettingsAsync(ctx->services.settings);
        ctx->alwaysOnMonitoring = true;
        if (!ctx->warcraftRecorderDetected) {
            std::string autoStartError;
            ctx->services.orchestrator->StartMonitoringAsync(autoStartError);
        } else {
            SetStatus(
                ctx,
                L"Monitoring not started because Warcraft Recorder is running. "
                L"Close it and Bean will start monitoring automatically.");
        }
        RefreshLiveStatus(ctx);
        RECT clientRect{};
        GetClientRect(hwnd, &clientRect);
        LayoutMainUi(ctx, clientRect.right - clientRect.left, clientRect.bottom - clientRect.top);
        BeginDiskSpaceProbe(ctx);
        ctx->chatPrivacy.blockerAutoSaveArmed = true;
        ctx->configuration.configurationAutoSaveArmed = true;
        SetTimer(hwnd, kLiveStatusTimerId, kLiveStatusIntervalMs, nullptr);
        RegisterConfiguredHotkeys(ctx);
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            DismissCustomComboPopup();
        }
        if (ctx) {
            if (ctx->activeTab == AppContext::MainTab::Recordings) {
                if (ctx->recordings.list) {
                    InvalidateRect(ctx->recordings.list, nullptr, FALSE);
                }
                if (ctx->recordings.infoText) {
                    InvalidateRect(ctx->recordings.infoText, nullptr, FALSE);
                }
            }
            if (ctx->activeTab == AppContext::MainTab::YouTube && ctx->youtube.mediaList) {
                InvalidateRect(ctx->youtube.mediaList, nullptr, FALSE);
            }
        }
        break;
    case WM_BEAN_FILE_LIST_SELECTION:
        if (ctx && reinterpret_cast<HWND>(wParam) == ctx->recordings.list) {
            UpdateRecordingInfoPane(ctx, static_cast<int>(lParam));
        } else if (ctx && reinterpret_cast<HWND>(wParam) == ctx->youtube.mediaList) {
            UpdateYouTubeMediaSelection(ctx);
        }
        return 0;
    case WM_BEAN_FILE_LIST_COLUMN_CLICK:
        if (ctx && reinterpret_cast<HWND>(wParam) == ctx->recordings.list) {
            const int column = static_cast<int>(lParam);
            if (column >= 0 && column <= 3) {
                const auto clickedColumn = static_cast<RecordingsState::RecordingSortColumn>(column);
                if (ctx->recordings.recordingSortColumn == clickedColumn) {
                    ctx->recordings.recordingSortAscending = !ctx->recordings.recordingSortAscending;
                } else {
                    ctx->recordings.recordingSortColumn = clickedColumn;
                    ctx->recordings.recordingSortAscending = true;
                }
                SortRecordingItems(ctx);
                ApplyRecordingFilters(ctx);
            }
        } else if (ctx && reinterpret_cast<HWND>(wParam) == ctx->youtube.mediaList) {
            const int column = static_cast<int>(lParam);
            if (column >= 0 && column <= 2) {
                const auto clickedColumn = static_cast<YouTubeState::YouTubeSortColumn>(column);
                if (ctx->youtube.sortColumn == clickedColumn) {
                    ctx->youtube.sortAscending = !ctx->youtube.sortAscending;
                } else {
                    ctx->youtube.sortColumn = clickedColumn;
                    ctx->youtube.sortAscending = true;
                }
                SortYouTubeMediaItems(ctx);
                ctx->youtube.mediaSelectedIndex = -1;
                RefreshBeanFileList(ctx->youtube.mediaList);
                UpdateYouTubeMediaSelection(ctx);
            }
        }
        return 0;
    case WM_BEAN_FILE_LIST_ACTION:
        if (ctx && reinterpret_cast<HWND>(wParam) == ctx->recordings.list) {
            OpenRecordingInClipmaker(ctx, static_cast<int>(lParam));
        }
        return 0;
    case WM_BEAN_FILE_LIST_DOUBLE_CLICK:
        if (ctx && reinterpret_cast<HWND>(wParam) == ctx->recordings.list) {
            const int selected = static_cast<int>(lParam);
            if (selected >= 0 && static_cast<size_t>(selected) < ctx->recordings.recordingItems.size()) {
                const auto result = reinterpret_cast<intptr_t>(ShellExecuteW(
                    hwnd,
                    L"open",
                    ctx->recordings.recordingItems[static_cast<size_t>(selected)].path.wstring().c_str(),
                    nullptr,
                    nullptr,
                    SW_SHOWNORMAL));
                if (result <= 32) {
                    SetStatus(ctx, L"Failed to open selected recording.");
                }
            }
        } else if (ctx && reinterpret_cast<HWND>(wParam) == ctx->youtube.mediaList) {
            const int selected = static_cast<int>(lParam);
            if (selected >= 0 && static_cast<size_t>(selected) < ctx->youtube.mediaItems.size()) {
                const auto result = reinterpret_cast<intptr_t>(ShellExecuteW(
                    hwnd,
                    L"open",
                    ctx->youtube.mediaItems[static_cast<size_t>(selected)].path.wstring().c_str(),
                    nullptr,
                    nullptr,
                    SW_SHOWNORMAL));
                if (result <= 32) {
                    SetStatus(ctx, L"Failed to open selected YouTube media file.");
                }
            }
        }
        return 0;
    case WM_HOTKEY:
        if (ctx && ctx->services.orchestrator && wParam == kClipHotkeyId) {
            std::string clipError;
            if (!ctx->services.orchestrator->RequestClipAsync(clipError)) {
                SetStatus(ctx, std::wstring(L"Clip request failed: ") + ToWide(clipError));
            }
            return 0;
        }
        if (ctx && ctx->services.orchestrator && wParam == kManualStartHotkeyId) {
            HandleCommand(hwnd, ctx, IDC_RECORD_START);
            return 0;
        }
        if (ctx && ctx->services.orchestrator && wParam == kManualStopHotkeyId) {
            HandleCommand(hwnd, ctx, IDC_RECORD_STOP);
            return 0;
        }
        break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (CaptureKeybindKey(ctx, wParam)) {
            return 0;
        }
        break;
    case WM_COMMAND:
        if (ctx
            && (HIWORD(wParam) == CBN_SELCHANGE || HIWORD(wParam) == CBN_CLOSEUP)
            && IsStyledComboId(static_cast<int>(LOWORD(wParam)))) {
            // Let the native combo finish its selection transaction first,
            // then repaint the custom closed-state item from the queue.
            ScheduleModernComboRedraw(reinterpret_cast<HWND>(lParam));
        }
        if (ctx
            && HIWORD(wParam) == CBN_SELCHANGE
            && LOWORD(wParam) == IDC_CUSTOMIZE_THEME_COMBO) {
            const LRESULT selectedIndex = SendMessageW(ctx->customizeThemeCombo, CB_GETCURSEL, 0, 0);
            if (selectedIndex >= 0 && static_cast<size_t>(selectedIndex) < kThemeDefinitions.size()) {
                ctx->services.settings.theme = kThemeDefinitions[static_cast<size_t>(selectedIndex)].id;
                ApplySelectedTheme(ctx);
                SaveThemeSettings(ctx);
            }
            return 0;
        }
        if (HIWORD(wParam) == EN_CHANGE && LOWORD(wParam) == IDC_STATUS_TEXT) {
            // The read-only custom status log is updated programmatically.
            // Do not feed its EN_CHANGE notifications back into the live
            // status refresh loop.
            return 0;
        }
        if (HIWORD(wParam) == EN_CHANGE && (LOWORD(wParam) == IDC_OUTPUT_EDIT || LOWORD(wParam) == IDC_LOG_EDIT)) {
            RequestFolderAvailabilityRefresh(ctx);
            if (ctx) {
                AutoSaveConfigurationSettings(ctx);
            }
            return 0;
        }
        if (HIWORD(wParam) == EN_CHANGE
            && (LOWORD(wParam) == IDC_FPS_EDIT
                || LOWORD(wParam) == IDC_POST_RUN_DELAY_EDIT
                || LOWORD(wParam) == IDC_CLIP_DURATION_EDIT)) {
            if (ctx) {
                AutoSaveConfigurationSettings(ctx);
            }
            return 0;
        }
        if (HIWORD(wParam) == EN_CHANGE
            && (LOWORD(wParam) == IDC_CLIPS_START_EDIT || LOWORD(wParam) == IDC_CLIPS_END_EDIT)) {
            if (ctx && ctx->clips.timeline) {
                InvalidateControlAndParentRegion(ctx->clips.timeline);
            }
            return 0;
        }
        if (HIWORD(wParam) == EN_CHANGE
            && (LOWORD(wParam) == IDC_RECORDINGS_FILTER_KEY_EDIT
                || LOWORD(wParam) == IDC_RECORDINGS_FILTER_CHARS_EDIT)) {
            if (ctx) {
                ApplyRecordingFilters(ctx);
            }
            return 0;
        }
        if (HIWORD(wParam) == CBN_SELCHANGE && LOWORD(wParam) == IDC_RECORDINGS_FILTER_TIMED_COMBO) {
            if (ctx) {
                ApplyRecordingFilters(ctx);
            }
            return 0;
        }
        if (LOWORD(wParam) == IDC_RECORDINGS_FILTER_TIMED_COMBO) {
            return 0;
        }
        if (HIWORD(wParam) == BN_CLICKED
            && (LOWORD(wParam) == IDC_RECORDINGS_FILTER_TYPE_MANUAL
                || LOWORD(wParam) == IDC_RECORDINGS_FILTER_TYPE_MYTHIC
                || LOWORD(wParam) == IDC_RECORDINGS_FILTER_TYPE_RAID
                || LOWORD(wParam) == IDC_RECORDINGS_FILTER_TYPE_PVP)) {
            if (ctx) {
                ApplyRecordingFilters(ctx);
            }
            return 0;
        }
        if (HIWORD(wParam) == CBN_SELCHANGE
            && (LOWORD(wParam) == IDC_ENCODER_COMBO
                || LOWORD(wParam) == IDC_PRESET_COMBO
                || LOWORD(wParam) == IDC_CONTAINER_COMBO
                || LOWORD(wParam) == IDC_MICROPHONE_COMBO
                || LOWORD(wParam) == IDC_RECORDING_RESOLUTION_COMBO)) {
            if (ctx) {
                AutoSaveConfigurationSettings(ctx);
            }
            return 0;
        }
        if (HIWORD(wParam) == CBN_SELCHANGE && LOWORD(wParam) == IDC_CLIPS_SOURCE_COMBO) {
            HandleCommand(hwnd, ctx, LOWORD(wParam));
            return 0;
        }
        if (LOWORD(wParam) == IDC_CLIPS_SOURCE_COMBO) {
            // Ignore non-selection combo notifications (dropdown open/close/focus),
            // otherwise we can accidentally trigger clip load work while the user
            // is just interacting with the combo.
            return 0;
        }
        if (HIWORD(wParam) == CBN_DROPDOWN && LOWORD(wParam) == IDC_CHAT_BLOCKER_IMAGE_COMBO) {
            if (ctx) {
                RefreshChatBlockerImageCombo(ctx, {});
                RefreshChatBlockerImageControls(ctx);
            }
            return 0;
        }
        if (HIWORD(wParam) == CBN_SELCHANGE && LOWORD(wParam) == IDC_CHAT_BLOCKER_IMAGE_COMBO) {
            if (ctx) {
                SyncChatBlockerSelectionToImageMetadata(ctx, true);
                AutoSaveChatBlockerSettings(ctx);
            }
            if (ctx && ctx->chatPrivacy.preview) {
                InvalidateRect(ctx->chatPrivacy.preview, nullptr, FALSE);
            }
            return 0;
        }
        if (HIWORD(wParam) == BN_CLICKED
            && (LOWORD(wParam) == IDC_MICROPHONE_CHECK
                || LOWORD(wParam) == IDC_MICROPHONE_NOISE_SUPPRESSION_CHECK
                || LOWORD(wParam) == IDC_AUDIO_SCOPE_CHECK
                || LOWORD(wParam) == IDC_AUDIO_SCOPE_WOW_DISCORD_RADIO
                || LOWORD(wParam) == IDC_AUDIO_SCOPE_ALL_RADIO)) {
            HandleCommand(hwnd, ctx, LOWORD(wParam));
            if (ctx) {
                AutoSaveConfigurationSettings(ctx);
            }
            return 0;
        }
        if (HIWORD(wParam) == EN_CHANGE && (LOWORD(wParam) == IDC_CHAT_BLOCKER_WIDTH_EDIT || LOWORD(wParam) == IDC_CHAT_BLOCKER_HEIGHT_EDIT)) {
            if (ctx) {
                if (ctx->chatPrivacy.blockerAspectAdjusting) return 0;
                ApplyChatBlockerAspectForEdit(ctx, LOWORD(wParam));
                AutoSaveChatBlockerSettings(ctx);
            }
            if (ctx && ctx->chatPrivacy.preview) {
                InvalidateRect(ctx->chatPrivacy.preview, nullptr, FALSE);
            }
            return 0;
        }
        HandleCommand(hwnd, ctx, LOWORD(wParam));
        return 0;
    case WM_HSCROLL: {
        if (!ctx) {
            break;
        }
        break;
    }
    case WM_DRAWITEM: {
        auto* drawInfo = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (!drawInfo) {
            break;
        }
        if (drawInfo->CtlType == ODT_COMBOBOX && IsStyledComboId(static_cast<int>(drawInfo->CtlID))) {
            DrawStyledComboItem(drawInfo);
            return TRUE;
        }
        if (drawInfo->CtlType == ODT_BUTTON && IsStyledButtonId(static_cast<int>(drawInfo->CtlID))) {
            DrawStyledButton(drawInfo, ctx);
            return TRUE;
        }
        if (drawInfo->CtlType == ODT_STATIC
            && (IsOwnerDrawStaticId(static_cast<int>(drawInfo->CtlID))
                || (ctx && drawInfo->hwndItem == ctx->configuration.configurationTooltip))) {
            if (IsStatusLightId(static_cast<int>(drawInfo->CtlID))) {
                DrawStatusLight(drawInfo, ctx);
            } else if (drawInfo->CtlID == IDC_LENGTH_VALUE) {
                DrawLengthValue(drawInfo);
            } else if (drawInfo->CtlID == IDC_YOUTUBE_LINK_STATUS) {
                DrawYouTubeLinkStatus(drawInfo, ctx);
            } else if (drawInfo->CtlID == IDC_YOUTUBE_UPLOAD_STATUS) {
                DrawYouTubeUploadStatus(drawInfo, ctx);
            } else if (drawInfo->CtlID == IDC_CONFIGURATION_TOOLTIP || (ctx && drawInfo->hwndItem == ctx->configuration.configurationTooltip)) {
                DrawConfigurationTooltip(drawInfo);
            } else if (drawInfo->CtlID == IDC_PRESET_HELP || drawInfo->CtlID == IDC_POST_RUN_DELAY_HELP || drawInfo->CtlID == IDC_ADVANCED_LOGGING_HELP || drawInfo->CtlID == IDC_DISK_SPACE_HELP) {
                DrawHelpIcon(drawInfo);
            } else if (drawInfo->CtlID == IDC_CHAT_PREVIEW) {
                DrawChatPrivacyPreview(drawInfo, ctx);
            } else if (drawInfo->CtlID == IDC_CLIPS_TIMELINE) {
                DrawClipsSlider(drawInfo, ctx, true);
            } else if (drawInfo->CtlID == IDC_CLIPS_VOLUME_SLIDER) {
                DrawClipsSlider(drawInfo, ctx, false);
            }
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORSTATIC: {
        if (!ctx) {
            break;
        }
        const auto control = reinterpret_cast<HWND>(lParam);
        HDC dc = reinterpret_cast<HDC>(wParam);
        if (control == ctx->clips.videoSurface) {
            SetBkMode(dc, OPAQUE);
            SetTextColor(dc, kColorTextPrimary);
            SetBkColor(dc, kColorInputBg);
            return reinterpret_cast<LRESULT>(gTheme.inputBrush ? gTheme.inputBrush : reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        }
        if (control == ctx->statusText) {
            SetBkMode(dc, OPAQUE);
            SetTextColor(dc, kColorTextPrimary);
            SetBkColor(dc, kColorInputBg);
            return reinterpret_cast<LRESULT>(gTheme.inputBrush ? gTheme.inputBrush : reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        }
        if (control == ctx->configuration.outputStatus || control == ctx->configuration.wowLogStatus) {
            SetBkMode(dc, OPAQUE);
            SetBkColor(dc, kColorPanelBottom);
            if (control == ctx->configuration.outputStatus) {
                if (ctx->configuration.outputAvailable) {
                    SetTextColor(dc, kColorSuccess);
                } else if (ctx->configuration.outputFolderWillBeCreatedOnRecordStart) {
                    SetTextColor(dc, kColorWarning);
                } else {
                    SetTextColor(dc, kColorFailure);
                }
            } else {
                SetTextColor(dc, ctx->configuration.wowLogAvailable ? kColorSuccess : kColorFailure);
            }
            return reinterpret_cast<LRESULT>(gTheme.panelSolidBrush ? gTheme.panelSolidBrush : reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        }
        if (control == ctx->clips.ffmpegWarning) {
            SetBkMode(dc, TRANSPARENT);
            if (ctx->clips.exportStatus == ClipsState::ClipExportStatus::Success) {
                SetTextColor(dc, kColorSuccess);
            } else if (ctx->clips.exportStatus == ClipsState::ClipExportStatus::Failure || !ctx->ffmpegDetected) {
                SetTextColor(dc, kColorFailure);
            } else {
                SetTextColor(dc, kColorTextMuted);
            }
            return reinterpret_cast<LRESULT>(GetStockObject(NULL_BRUSH));
        }
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, kColorTextPrimary);
        if (control != ctx->configuration.outputStatus && control != ctx->configuration.wowLogStatus) {
            const int id = GetDlgCtrlID(control);
            if (id == IDC_RECORDINGS_LABEL || id == IDC_YOUTUBE_LABEL || id == IDC_YOUTUBE_UPLOAD_STATUS || id == IDC_ABOUT_BUILD_TEXT || id == IDC_ABOUT_FLAVOR_TEXT || id == IDC_YOUTUBE_UNLINK_CONFIRM_LABEL || id == IDC_CONFIGURATION_AUTOSAVE_HINT || id == IDC_KEYBINDS_AUTOSAVE_HINT
                || id == IDC_RECORDINGS_FILTER_TYPE_LABEL
                || id == IDC_RECORDINGS_FILTER_TIMED_LABEL
                || id == IDC_RECORDINGS_FILTER_KEY_LABEL
                || id == IDC_RECORDINGS_FILTER_CHARS_LABEL) {
                SetTextColor(dc, kColorTextMuted);
            }
        }
        return reinterpret_cast<LRESULT>(GetStockObject(NULL_BRUSH));
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, kColorTextPrimary);
        if (ctx && reinterpret_cast<HWND>(lParam) == ctx->youtube.titleEdit) {
            SetBkColor(dc, kColorYouTubeInputBg);
            return reinterpret_cast<LRESULT>(gTheme.youtubeInputBrush ? gTheme.youtubeInputBrush : reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        }
        SetBkColor(dc, kColorInputBg);
        return reinterpret_cast<LRESULT>(gTheme.inputBrush ? gTheme.inputBrush : reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    }
    case WM_CTLCOLORBTN: {
        HWND control = reinterpret_cast<HWND>(lParam);
        HDC dc = reinterpret_cast<HDC>(wParam);
        const int id = control ? GetDlgCtrlID(control) : 0;
        const bool isCheckOrRadioControl =
            id == IDC_AUDIO_SCOPE_CHECK
            || id == IDC_AUDIO_SCOPE_WOW_DISCORD_RADIO
            || id == IDC_AUDIO_SCOPE_ALL_RADIO
            || id == IDC_MICROPHONE_CHECK
            || id == IDC_MICROPHONE_NOISE_SUPPRESSION_CHECK
            || id == IDC_CHAT_BLOCKER_ENABLED_CHECK
            || id == IDC_CHAT_BLOCKER_IMAGE_BLANK_RADIO
            || id == IDC_CHAT_BLOCKER_IMAGE_CUSTOM_RADIO
            || id == IDC_RECORDINGS_FILTER_TYPE_MANUAL
            || id == IDC_RECORDINGS_FILTER_TYPE_MYTHIC
            || id == IDC_RECORDINGS_FILTER_TYPE_RAID
            || id == IDC_RECORDINGS_FILTER_TYPE_PVP;
        if (isCheckOrRadioControl) {
            SetBkMode(dc, OPAQUE);
            SetBkColor(dc, kColorPanelBottom);
            SetTextColor(dc, (control && !IsWindowEnabled(control)) ? kColorTextMuted : kColorTextPrimary);
            return reinterpret_cast<LRESULT>(gTheme.panelSolidBrush ? gTheme.panelSolidBrush : reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        }
        // Owner-draw styled buttons paint their own background from the parent
        // gradient; avoid a solid buttonBrush flash behind the rectangular button.
        if (IsStyledButtonId(id)) {
            SetBkMode(dc, TRANSPARENT);
            return reinterpret_cast<LRESULT>(GetStockObject(NULL_BRUSH));
        }

        SetTextColor(dc, kColorButtonText);
        SetBkColor(dc, kColorButtonBg);
        return reinterpret_cast<LRESULT>(gTheme.buttonBrush ? gTheme.buttonBrush : reinterpret_cast<HBRUSH>(GetStockObject(DKGRAY_BRUSH)));
    }
    case WM_GETMINMAXINFO: {
        auto* minMax = reinterpret_cast<MINMAXINFO*>(lParam);
        minMax->ptMinTrackSize.x = kMinClientWidth;
        minMax->ptMinTrackSize.y = kMinClientHeight;
        return 0;
    }
    case WM_ENTERSIZEMOVE:
        if (ctx) {
            ctx->clips.resizeInProgress = true;
        }
        return 0;
    case WM_EXITSIZEMOVE:
        if (ctx) {
            ctx->clips.resizeInProgress = false;
            ApplyClipVideoWindowBounds(ctx);
            if (!IsZoomed(hwnd) && !IsIconic(hwnd)) {
                RECT windowRect{};
                if (GetWindowRect(hwnd, &windowRect)) {
                    ctx->services.settings.windowWidth = windowRect.right - windowRect.left;
                    ctx->services.settings.windowHeight = windowRect.bottom - windowRect.top;
                    std::string saveError;
                    ctx->services.settingsStore.Save(ctx->services.settings, saveError);
                }
            }
        }
        return 0;
    case WM_SIZE:
        if (ctx && wParam != SIZE_MINIMIZED) {
            LayoutMainUi(ctx, LOWORD(lParam), HIWORD(lParam));
            ApplyClipVideoWindowBounds(ctx);
        }
        return 0;
    case WM_ERASEBKGND: {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        HDC dc = reinterpret_cast<HDC>(wParam);
        TRIVERTEX vertices[2] = {
            {rect.left, rect.top, static_cast<COLOR16>(GetRValue(kColorWindowTop) << 8), static_cast<COLOR16>(GetGValue(kColorWindowTop) << 8), static_cast<COLOR16>(GetBValue(kColorWindowTop) << 8), 0xFF00},
            {rect.right, rect.bottom, static_cast<COLOR16>(GetRValue(kColorWindowBottom) << 8), static_cast<COLOR16>(GetGValue(kColorWindowBottom) << 8), static_cast<COLOR16>(GetBValue(kColorWindowBottom) << 8), 0xFF00},
        };
        GRADIENT_RECT gradientRect{0, 1};
        if (!GradientFill(dc, vertices, 2, &gradientRect, 1, GRADIENT_FILL_RECT_V)) {
            FillRect(dc, &rect, reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        }
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        RECT rect{};
        GetClientRect(hwnd, &rect);
        TRIVERTEX vertices[2] = {
            {rect.left, rect.top, static_cast<COLOR16>(GetRValue(kColorWindowTop) << 8), static_cast<COLOR16>(GetGValue(kColorWindowTop) << 8), static_cast<COLOR16>(GetBValue(kColorWindowTop) << 8), 0xFF00},
            {rect.right, rect.bottom, static_cast<COLOR16>(GetRValue(kColorWindowBottom) << 8), static_cast<COLOR16>(GetGValue(kColorWindowBottom) << 8), static_cast<COLOR16>(GetBValue(kColorWindowBottom) << 8), 0xFF00},
        };
        GRADIENT_RECT gradientRect{0, 1};
        if (!GradientFill(dc, vertices, 2, &gradientRect, 1, GRADIENT_FILL_RECT_V)) {
            FillRect(dc, &rect, reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        }
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_TIMER:
        if (wParam == kClipsExportStatusTimerId) {
            if (ctx) {
                ClearClipsExportStatus(ctx);
            }
            return 0;
        }
        if (wParam == kFolderAvailabilityTimerId) {
            KillTimer(hwnd, kFolderAvailabilityTimerId);
            BeginFolderAvailabilityProbe(ctx);
            return 0;
        }
        if (wParam == kConfigurationAutoSaveTimerId) {
            KillTimer(hwnd, kConfigurationAutoSaveTimerId);
            CommitConfigurationSettings(ctx);
            return 0;
        }
        if (wParam == kChatBlockerAutoSaveTimerId) {
            KillTimer(hwnd, kChatBlockerAutoSaveTimerId);
            CommitChatBlockerSettings(ctx);
            return 0;
        }
        if (wParam == kLiveStatusTimerId) {
            if (ctx && ctx->services.orchestrator) {
                ctx->services.orchestrator->TickAsync();
            }
            RefreshLiveStatus(ctx);
            if (ctx
                && ctx->clips.loaded
                && ctx->activeTab == AppContext::MainTab::Clips) {
                if (ctx->clips.previewEngine) {
                    const bool isRunning = ctx->clips.previewEngine->IsPlaying();
                    if (ctx->clips.isPlaying != isRunning) {
                        ctx->clips.isPlaying = isRunning;
                        RefreshClipsPlaybackControls(ctx);
                    }
                }
                SyncClipTimelineFromPlayback(ctx);
            }
            return 0;
        }
        break;
    case WM_QUERYENDSESSION:
        // Do not veto or prompt for an operating-system shutdown/restart.
        return TRUE;
    case WM_ENDSESSION:
        if (wParam && ctx && ctx->services.orchestrator) {
            // Only stop after Windows has confirmed that the session is ending.
            // Stopping during WM_QUERYENDSESSION would lose a recording if the
            // shutdown were subsequently canceled.
            ctx->alwaysOnMonitoring = false;
            ctx->services.orchestrator->SetStatusCallback({});
                ctx->services.orchestrator->SetEventCallback({});
            std::string stopError;
            ctx->services.orchestrator->StopForShutdown(stopError);
            ctx->services.orchestrator->StopMonitoring();
        }
        return 0;
    case WM_CLOSE:
        if (ctx && ctx->closeConfirmationBypassRequested) {
            ctx->closeConfirmationBypassRequested = false;
            DestroyWindow(hwnd);
        } else if (MessageBoxW(
                       hwnd,
                       L"Are you sure you want to close Bean?\nYour runs will no longer be recorded.",
                       L"Exit Bean",
                       MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES) {
            DestroyWindow(hwnd);
        }
        return 0;
    case WM_DESTROY:
        if (ctx && ctx->shuttingDown.exchange(true, std::memory_order_acq_rel)) {
            return 0;
        }
        DismissCustomComboPopup();
        KillTimer(hwnd, kFolderAvailabilityTimerId);
        if (ctx) {
            ctx->alwaysOnMonitoring = false;
            if (ctx->services.orchestrator) {
                ctx->services.orchestrator->SetStatusCallback({});
                ctx->services.orchestrator->SetEventCallback({});
            }
        }
        FlushPendingAutoSaves(ctx);
        if (ctx) {
            ctx->configuration.configurationAutoSaveArmed = false;
            ctx->chatPrivacy.blockerAutoSaveArmed = false;
        }
        bean::integrations::YouTubeUploader::RequestCancel();
        UnregisterHotKey(hwnd, kClipHotkeyId);
        UnregisterHotKey(hwnd, kManualStartHotkeyId);
        UnregisterHotKey(hwnd, kManualStopHotkeyId);
        if (ctx && ctx->services.orchestrator) {
            std::string stopError;
            ctx->services.orchestrator->StopForShutdown(stopError);
            ctx->services.orchestrator->StopMonitoring();
        }
        JoinAppWorkers(ctx);
        if (ctx) {
            ctx->clips.exportInProgress.store(false);
            ctx->youtube.busy.store(false);
            ctx->ffmpegProbeInFlight.store(false);
            ctx->folderAvailabilityProbeInFlight.store(false);
        }
        CloseClipMedia(ctx);
        if (ctx) ctx->clips.previewEngine.reset();
        ShutdownTaskbarOverlay(ctx);
        if (ctx && ctx->configuration.configurationTooltip && IsWindow(ctx->configuration.configurationTooltip)) {
            DestroyWindow(ctx->configuration.configurationTooltip);
            ctx->configuration.configurationTooltip = nullptr;
        }
        if (ctx && ctx->chatPrivacy.previewFrameBitmap) {
            DeleteObject(ctx->chatPrivacy.previewFrameBitmap);
            ctx->chatPrivacy.previewFrameBitmap = nullptr;
            ctx->chatPrivacy.previewFrameValid = false;
        }
        if (ctx && ctx->statusLogStream.is_open()) {
            ctx->statusLogStream.flush();
            ctx->statusLogStream.close();
        }
        KillTimer(hwnd, kLiveStatusTimerId);
        KillTimer(hwnd, kClipsExportStatusTimerId);
        KillTimer(hwnd, kConfigurationAutoSaveTimerId);
        KillTimer(hwnd, kChatBlockerAutoSaveTimerId);
        DiscardQueuedAppMessages(hwnd);
        DestroyParticipantSpecIcons(ctx);
        DestroyThemeResources();
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    return DefWindowProcW(hwnd, message, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int cmdShow)
{
    return RunApplication(instance, cmdShow, WindowProc, RefreshAboutUpdateButtonState);
}
