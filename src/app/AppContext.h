#pragma once
#include "app/state/ApplicationServices.h"
#include "app/state/ConfigurationState.h"
#include "app/state/RecordingsState.h"
#include "app/state/ClipsState.h"
#include "app/state/YouTubeState.h"
#include "app/state/ChatPrivacyState.h"
#include "app/state/KeybindsState.h"
#include "app/ui/ThemeResources.h"
#include "app/AppControlIds.h"

#include "app/AppRecordingHelpers.h"
#include "app/AppWorkerRegistry.h"
#include "app/ClipPreviewEngine.h"
#include "core/RecordingOrchestrator.h"
#include "core/RunRepository.h"
#include "core/SettingsStore.h"

#include <windows.h>
#include <shobjidl.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

inline constexpr wchar_t kWindowClassName[] = L"BeanMainWindow";
inline constexpr wchar_t kWindowTitleBase[] = L"Battle Encounter Archival Nexus - WoW Recorder";
inline constexpr wchar_t kAboutTitleText[] = L"Battle Encounter Archival Nexus";
inline constexpr wchar_t kAboutFlavorText[] = L"\"Thanks for using Bean!\"";
inline constexpr wchar_t kIconFileName[] = L"bean-logo.ico";
inline constexpr int kEmbeddedAppIconResourceId = 101;
inline constexpr UINT WM_BEAN_STATUS = WM_APP + 100;
inline constexpr UINT WM_BEAN_RECORDING_EVENT = WM_APP + 118;
inline constexpr UINT WM_BEAN_LIBRARY_READY = WM_APP + 119;
inline constexpr UINT WM_BEAN_YOUTUBE_UI_REFRESH = WM_APP + 101;
inline constexpr UINT WM_BEAN_YOUTUBE_AUTH_COMPLETE = WM_APP + 102;
inline constexpr UINT WM_BEAN_YOUTUBE_UPLOAD_PROGRESS = WM_APP + 103;
inline constexpr UINT WM_BEAN_YOUTUBE_IDENTITY_RESOLVED = WM_APP + 104;
inline constexpr UINT WM_BEAN_CLIPS_UI_REFRESH = WM_APP + 105;
inline constexpr UINT WM_BEAN_CLIPS_EXPORT_COMPLETE = WM_APP + 107;
inline constexpr UINT WM_BEAN_UPDATE_AVAILABILITY_READY = WM_APP + 108;
inline constexpr UINT WM_BEAN_CLIPS_MEDIA_EVENT = WM_APP + 109;
inline constexpr UINT WM_BEAN_FFMPEG_PROBE_COMPLETE = WM_APP + 110;
inline constexpr UINT WM_BEAN_FILE_LIST_SELECTION = WM_APP + 111;
inline constexpr UINT WM_BEAN_FILE_LIST_COLUMN_CLICK = WM_APP + 112;
inline constexpr UINT WM_BEAN_FILE_LIST_DOUBLE_CLICK = WM_APP + 113;
inline constexpr UINT WM_BEAN_FOLDER_AVAILABILITY_COMPLETE = WM_APP + 114;
inline constexpr UINT WM_BEAN_DISK_SPACE_COMPLETE = WM_APP + 115;
inline constexpr UINT WM_BEAN_RECORDING_RECONCILIATION_COMPLETE = WM_APP + 116;
inline constexpr UINT WM_BEAN_FILE_LIST_ACTION = WM_APP + 117;
inline constexpr wchar_t kStatusLogFilePrefix[] = L"bean-status-log-";
inline constexpr wchar_t kStatusLogFileExtension[] = L".txt";
inline constexpr size_t kStatusLogRetentionCount = 5;
inline constexpr wchar_t kYouTubeOAuthCredentialsMissingMessage[] =
    L"YouTube auth server is unavailable. Please try again later.";
inline constexpr UINT_PTR kLiveStatusTimerId = 1;
inline constexpr UINT_PTR kClipsExportStatusTimerId = 2;
inline constexpr UINT_PTR kConfigurationAutoSaveTimerId = 3;
inline constexpr UINT_PTR kChatBlockerAutoSaveTimerId = 4;
inline constexpr UINT_PTR kFolderAvailabilityTimerId = 5;
// Edit controls raise EN_CHANGE per keystroke. Coalesce them so typing a path
// does not rewrite config.json and reconfigure the orchestrator per character.
inline constexpr UINT kAutoSaveDebounceMs = 400;
inline constexpr UINT kFolderAvailabilityDebounceMs = 250;
inline constexpr int kClipHotkeyId = 1;
inline constexpr int kManualStartHotkeyId = 2;
inline constexpr int kManualStopHotkeyId = 3;
inline constexpr UINT kLiveStatusIntervalMs = 500;
inline constexpr auto kChatPreviewCaptureInterval = std::chrono::milliseconds(1000);
inline constexpr auto kChatPreviewInvalidateInterval = std::chrono::milliseconds(1000);
inline constexpr auto kWowWindowPollInterval = std::chrono::seconds(2);
inline constexpr auto kObsInstallPollInterval = std::chrono::seconds(2);
inline constexpr auto kMonitoringRetryInterval = std::chrono::seconds(5);
inline constexpr auto kWarcraftRecorderPollInterval = std::chrono::seconds(30);
inline constexpr size_t kStatusMaxLines = 300;
enum class TaskbarOverlayState
{
    Idle,
    MonitoringReady,
    Recording,
    Warning
};

// Set when mythic auto-start fails so the taskbar overlay shows Warning without
// requiring the Status tab to be open. Cleared on a successful recording start
// or when monitoring is not active.
inline constexpr char kAutoRecordFailedStatusPrefix[] = "AUTO-RECORD FAILED";

struct AppIconSet
{
    HICON smallIcon = nullptr;
    HICON largeIcon = nullptr;
};

struct TaskbarOverlayIconSet
{
    HICON readyIcon = nullptr;
    HICON recordingIcon = nullptr;
    HICON warningIcon = nullptr;
};

struct AppContext
{
    // Thread ownership (f9):
    // - UI thread owns HWND fields, settings edits, and list/combo state.
    // - Background workers started via LaunchAppWorker may only touch atomics
    //   and must PostMessage results; JoinAppWorkers runs in WM_DESTROY.
    // - Orchestrator / combat-log / trim workers are owned by bean_core and
    //   never hold raw AppContext pointers.

    ApplicationServices services;
    ConfigurationState configuration;
    RecordingsState recordings;
    ClipsState clips;
    YouTubeState youtube;
    ChatPrivacyState chatPrivacy;
    KeybindsState keybinds;
    HWND mainWindow = nullptr;

    HWND advancedLoggingHelpIcon = nullptr;
    HWND monitorIcon = nullptr;
    HWND recordIcon = nullptr;
    HWND wowWindowIcon = nullptr;
    HWND wowWindowText = nullptr;
    HWND obsInstallIcon = nullptr;
    HWND obsInstallText = nullptr;
    HWND ffmpegIcon = nullptr;
    HWND ffmpegText = nullptr;
    HWND warcraftRecorderIcon = nullptr;
    HWND warcraftRecorderText = nullptr;
    HWND advancedLoggingIcon = nullptr;
    HWND advancedLoggingText = nullptr;
    HWND diskSpaceIcon = nullptr;
    HWND diskSpaceText = nullptr;
    HWND diskSpaceHelpIcon = nullptr;
    HWND lengthValue = nullptr;
    HWND statusText = nullptr;
    HWND statusTabButton = nullptr;
    HWND configurationTabButton = nullptr;
    HWND aboutTabButton = nullptr;
    HWND customizeThemeCombo = nullptr;
    HWND statusPanel = nullptr;
    HWND recorderPanel = nullptr;
    HWND aboutPanel = nullptr;
    AppIconSet idleIcon;
    ITaskbarList3 *taskbarList = nullptr;
    TaskbarOverlayIconSet taskbarOverlayIcons;
    TaskbarOverlayState activeTaskbarOverlayState = TaskbarOverlayState::Idle;
    bool isMonitoring = false;
    bool isRecording = false;
    bool autoRecordFailed = false;
    // Once set, RefreshLiveStatus keeps StartMonitoring alive with no user toggle.
    bool alwaysOnMonitoring = false;
    std::optional<std::chrono::steady_clock::time_point> monitoringLastStartAttemptAt;
    bool wowWindowDetected = false;
    bool wowBothInstancesDetected = false;
    bean::core::WowEdition detectedWowEdition = bean::core::WowEdition::Unknown;
    bool obsInstallDetected = false;
    bool ffmpegDetected = false;
    bool diskSpaceLow = false;
    bool diskSpaceQueryFailed = false;
    std::uint64_t diskSpaceAvailableBytes = 0;
    std::uint64_t diskSpaceEstimatedRecordingBytes = 0;
    std::uint64_t diskSpaceWarningThresholdBytes = 0;
    bool diskSpaceWarningLogged = false;
    std::atomic<bool> diskSpaceProbeInFlight{false};
    std::uint64_t diskSpaceRequestId = 0;
    bool warcraftRecorderDetected = false;
    bool warcraftRecorderWarningLogged = false;
    bool advancedCombatLoggingEnabled = false;
    bool ffmpegCheckRequested = false;
    // Probing ffmpeg means launching it, so it runs on a worker thread and
    // reports back with WM_BEAN_FFMPEG_PROBE_COMPLETE.
    std::atomic<bool> ffmpegProbeInFlight{false};
    std::atomic<bool> folderAvailabilityProbeInFlight{false};
    std::atomic<bool> recordingReconciliationInFlight{false};
    std::uint64_t folderAvailabilityRequestId = 0;
    std::uint64_t recordingReconciliationRequestId = 0;
    std::optional<std::chrono::steady_clock::time_point> wowWindowLastCheckedAt;
    int detectedWowClientWidth = 0;
    int detectedWowClientHeight = 0;
    std::optional<std::chrono::steady_clock::time_point> obsInstallLastCheckedAt;
    std::optional<std::chrono::steady_clock::time_point> ffmpegLastCheckedAt;
    std::optional<std::filesystem::path> ffmpegExecutablePath;
    std::optional<std::chrono::steady_clock::time_point> warcraftRecorderLastCheckedAt;
    std::optional<std::chrono::steady_clock::time_point> advancedCombatLoggingLastCheckedAt;
    std::optional<std::chrono::steady_clock::time_point> recordingStartedAt;
    std::wstring displayedRecordingLength = L"00:00:00";
    std::uint64_t activeRecordingSessionId = 0;
    std::atomic<bool> aboutUpdateCheckInProgress{false};
    std::atomic<std::uint64_t> aboutUpdateCheckRequestId{0};
    // Kept on the UI thread so the About tab can advertise an update even
    // while its panel has never been opened.
    // Temporary Debug-build override for visually testing the indicator.
#ifdef _DEBUG
    bool aboutUpdateAvailable = true;
#else
    bool aboutUpdateAvailable = false;
#endif
    std::filesystem::path statusLogPath;
    std::ofstream statusLogStream;
    bool statusLogWriteFailed = false;
    // Authoritative status tab lines. SetStatus appends here instead of
    // reading the edit control back out and re-parsing it on every message.
    std::deque<std::wstring> statusLines;
    enum class MainTab
    {
        Status,
        Configuration,
        ChatPrivacy,
        Recordings,
        YouTube,
        Clips,
        Keybinds,
        About
    };
    MainTab activeTab = MainTab::Status;
    // Set when an update has already obtained the user's consent to exit.
    bool closeConfirmationBypassRequested = false;
    std::atomic<bool> shuttingDown{false};

    AppWorkerRegistry backgroundWorkers;
};

template <typename Payload> bool PostOwnedAppMessage(AppContext *ctx, UINT message, Payload *payload, WPARAM wParam = 0)
{
    if (!ctx || ctx->shuttingDown.load(std::memory_order_acquire) || !ctx->mainWindow ||
        !PostMessageW(ctx->mainWindow, message, wParam, reinterpret_cast<LPARAM>(payload)))
    {
        delete payload;
        return false;
    }
    return true;
}

inline bool PostBeanAppMessage(AppContext *ctx, UINT message, WPARAM wParam = 0, LPARAM lParam = 0)
{
    return ctx && !ctx->shuttingDown.load(std::memory_order_acquire) && ctx->mainWindow &&
           PostMessageW(ctx->mainWindow, message, wParam, lParam) != FALSE;
}
