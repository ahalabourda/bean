#include "app/AppLibraryController.h"
#include "app/AppYouTubeController.h"

#include "app/AppDraw.h"
#include "app/AppLiveStatus.h"
#include "app/AppProbeController.h"
#include "app/AppRecordingHelpers.h"
#include "app/AppStatusLog.h"
#include "app/AppUtilities.h"
#include "app/AppYouTube.h"
#include "integrations/YouTubeUploader.h"
#include "util/Strings.h"

#include <algorithm>
#include <cstdint>
#include <string>

using bean::util::ToUtf8;
using bean::util::ToWide;

constexpr char kYouTubeAuthServerUrl[] = "https://andrew.gg/bean/youtube-auth/";

std::string GetYouTubeAuthServerUrl()
{
    return kYouTubeAuthServerUrl;
}

void PostYouTubeUploadProgress(
    AppContext* ctx,
    int percent,
    const std::wstring& text,
    const std::wstring& videoUrl = {})
{
    if (!ctx) {
        return;
    }
    auto* payload = new YouTubeUploadProgressPayload();
    payload->percent = std::clamp(percent, 0, 100);
    payload->text = text;
    payload->videoUrl = videoUrl;
    PostOwnedAppMessage(ctx, WM_BEAN_YOUTUBE_UPLOAD_PROGRESS, payload);
}

LRESULT CALLBACK YouTubeUploadStatusSubclassProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam,
    UINT_PTR,
    DWORD_PTR refData)
{
    auto* ctx = reinterpret_cast<AppContext*>(refData);
    if (message == WM_SETCURSOR && ctx && !ctx->youtube.lastVideoUrl.empty()) {
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(hwnd, &point);
        if (PtInRect(&ctx->youtube.uploadLinkBounds, point)) {
            SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649)));
            return TRUE;
        }
    }
    if (message == WM_LBUTTONUP && ctx && !ctx->youtube.lastVideoUrl.empty()) {
        const POINT point{
            static_cast<short>(LOWORD(lParam)),
            static_cast<short>(HIWORD(lParam))};
        if (PtInRect(&ctx->youtube.uploadLinkBounds, point)) {
            const auto result = reinterpret_cast<intptr_t>(
                ShellExecuteW(hwnd, L"open", ctx->youtube.lastVideoUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
            if (result <= 32) {
                SetStatus(ctx, L"Failed to open the uploaded YouTube video.");
            }
            return 0;
        }
    }
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, YouTubeUploadStatusSubclassProc, 4);
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

void RequestYouTubeUiRefresh(AppContext* ctx)
{
    PostBeanAppMessage(ctx, WM_BEAN_YOUTUBE_UI_REFRESH);
}

void ResolveLinkedYouTubeIdentityAsync(AppContext* ctx, bool postErrorToStatus)
{
    if (!ctx
        || !ctx->mainWindow
        || ctx->shuttingDown.load(std::memory_order_acquire)
        || ctx->services.settings.youtubeRefreshToken.empty()
        || ctx->services.settings.youtubeClientId.empty()) {
        return;
    }
    bean::integrations::YouTubeCredentials creds;
    creds.clientId = ctx->services.settings.youtubeClientId;
    creds.refreshToken = ctx->services.settings.youtubeRefreshToken;
    creds.authServerUrl = GetYouTubeAuthServerUrl();
    LaunchAppWorker(ctx, [ctx, creds, postErrorToStatus]() {
        const auto identity = bean::integrations::YouTubeUploader::GetLinkedChannelIdentity(creds);
        auto* payload = new YouTubeIdentityResolvedPayload();
        payload->success = identity.success;
        payload->channelId = identity.channelId;
        payload->channelTitle = identity.channelTitle;
        payload->error = postErrorToStatus ? identity.error : std::string{};
        PostOwnedAppMessage(ctx, WM_BEAN_YOUTUBE_IDENTITY_RESOLVED, payload);
    });
}

void SetYouTubeUploadUi(AppContext* ctx, int percent, const std::wstring& text)
{
    if (!ctx) {
        return;
    }
    const int clampedPercent = std::clamp(percent, 0, 100);
    if (ctx->youtube.uploadProgress) {
        if (ctx->youtube.uploadPercent != clampedPercent) {
            ctx->youtube.uploadPercent = clampedPercent;
            SendMessageW(ctx->youtube.uploadProgress, PBM_SETPOS, static_cast<WPARAM>(clampedPercent), 0);
        }
    }
    if (ctx->youtube.uploadStatus) {
        if (ctx->youtube.uploadStatusText != text) {
            ctx->youtube.uploadStatusText = text;
            UpdateTransparentStaticText(ctx->youtube.uploadStatus, text.c_str());
        }
    }
}


void UpdateYouTubeMediaSelection(AppContext* ctx)
{
    if (!ctx) {
        return;
    }
    const int selectedIndex = GetSelectedYouTubeMediaIndex(ctx);
    if (selectedIndex >= 0 && static_cast<size_t>(selectedIndex) < ctx->youtube.mediaItems.size()) {
        if (ctx->youtube.titleEdit) {
            const std::wstring title = DefaultYouTubeTitle(
                ctx->youtube.mediaItems[static_cast<size_t>(selectedIndex)].path);
            if (GetWindowTextString(ctx->youtube.titleEdit) != title) {
                SetWindowTextW(ctx->youtube.titleEdit, title.c_str());
            }
        }
    } else if (ctx->youtube.titleEdit) {
        if (!GetWindowTextString(ctx->youtube.titleEdit).empty()) {
            SetWindowTextW(ctx->youtube.titleEdit, L"");
        }
    }
    RefreshYouTubeUiState(ctx);
}


void RefreshYouTubeUiState(AppContext* ctx)
{
    if (!ctx) {
        return;
    }
    const auto setTextIfChanged = [](HWND control, const std::wstring& text) {
        if (control && GetWindowTextString(control) != text) {
            SetWindowTextW(control, text.c_str());
        }
    };
    const auto setVisibleIfChanged = [](HWND control, bool visible) {
        if (control && (IsWindowVisible(control) != FALSE) != visible) {
            ShowWindow(control, visible ? SW_SHOW : SW_HIDE);
        }
    };
    const auto setEnabledIfChanged = [](HWND control, BOOL enabled) {
        if (control && IsWindowEnabled(control) != enabled) {
            EnableWindow(control, enabled);
        }
    };
    const bool wasOauthConfigured = ctx->youtube.oAuthConfigured;
    const bool wasLinked = ctx->youtube.linked;
    const bool oauthConfigured = !GetYouTubeAuthServerUrl().empty();
    const bool linked = !ctx->services.settings.youtubeRefreshToken.empty();
    ctx->youtube.oAuthConfigured = oauthConfigured;
    ctx->youtube.linked = linked;
    if (!linked) {
        ctx->youtube.unlinkConfirmPending = false;
    }
    const int selectedIndex = GetSelectedYouTubeMediaIndex(ctx);
    const bool canUpload = oauthConfigured && linked && !ctx->youtube.busy.load() && selectedIndex >= 0 && static_cast<size_t>(selectedIndex) < ctx->youtube.mediaItems.size();

    if (ctx->youtube.linkStatus) {
        const std::wstring statusText = !oauthConfigured
            ? L"OAuth not configured"
            : (linked ? L"Linked" : L"Not linked");
        setTextIfChanged(ctx->youtube.linkStatus, statusText);
        setVisibleIfChanged(ctx->youtube.linkStatus, false);
        if (wasOauthConfigured != oauthConfigured || wasLinked != linked) {
            InvalidateRect(ctx->youtube.linkStatus, nullptr, FALSE);
        }
    }
    if (ctx->youtube.linkButton) {
        setVisibleIfChanged(ctx->youtube.linkButton, !linked && oauthConfigured);
        setEnabledIfChanged(ctx->youtube.linkButton, ctx->youtube.busy.load() ? FALSE : TRUE);
    }
    const bool showUnlinkConfirm = linked && ctx->youtube.unlinkConfirmPending;
    if (ctx->youtube.unlinkButton) {
        setTextIfChanged(ctx->youtube.unlinkButton, L"Unlink Account");
        setVisibleIfChanged(ctx->youtube.unlinkButton, linked && !showUnlinkConfirm);
        setEnabledIfChanged(ctx->youtube.unlinkButton, ctx->youtube.busy.load() ? FALSE : TRUE);
    }
    if (ctx->youtube.unlinkConfirmLabel) {
        setVisibleIfChanged(ctx->youtube.unlinkConfirmLabel, showUnlinkConfirm);
    }
    if (ctx->youtube.unlinkYesButton) {
        setVisibleIfChanged(ctx->youtube.unlinkYesButton, showUnlinkConfirm);
        setEnabledIfChanged(ctx->youtube.unlinkYesButton, ctx->youtube.busy.load() ? FALSE : TRUE);
    }
    if (ctx->youtube.unlinkNoButton) {
        setVisibleIfChanged(ctx->youtube.unlinkNoButton, showUnlinkConfirm);
        setEnabledIfChanged(ctx->youtube.unlinkNoButton, ctx->youtube.busy.load() ? FALSE : TRUE);
    }
    if (ctx->youtube.accountLabel) {
        // Transparent STATIC: use UpdateTransparentStaticText so repeated refreshes
        // don't stack glyphs (SetWindowText alone doesn't erase under NULL_BRUSH).
        UpdateTransparentStaticText(ctx->youtube.accountLabel, L"YouTube Account:");
        if (!linked) {
            if (ctx->youtube.accountLink) {
                setTextIfChanged(ctx->youtube.accountLink, L"Not linked");
                setEnabledIfChanged(ctx->youtube.accountLink, FALSE);
                setVisibleIfChanged(ctx->youtube.accountLink, true);
            }
        } else if (!ctx->services.settings.youtubeChannelId.empty()) {
            if (ctx->youtube.accountLink) {
                const std::wstring text = ToWide(
                    ctx->services.settings.youtubeChannelTitle.empty()
                        ? ctx->services.settings.youtubeChannelId
                        : ctx->services.settings.youtubeChannelTitle);
                setTextIfChanged(ctx->youtube.accountLink, text);
                setEnabledIfChanged(ctx->youtube.accountLink, TRUE);
                setVisibleIfChanged(ctx->youtube.accountLink, true);
            }
        } else {
            if (ctx->youtube.accountLink) {
                setTextIfChanged(ctx->youtube.accountLink, ctx->youtube.busy.load() ? L"Resolving..." : L"Linked");
                setEnabledIfChanged(ctx->youtube.accountLink, FALSE);
                setVisibleIfChanged(ctx->youtube.accountLink, true);
            }
        }
    }
    if (ctx->youtube.uploadButton) {
        setEnabledIfChanged(ctx->youtube.uploadButton, canUpload ? TRUE : FALSE);
    }
}


void UnlinkYouTubeAccount(AppContext* ctx)
{
    if (!ctx) {
        return;
    }
    ctx->services.settings.youtubeRefreshToken.clear();
    ctx->services.settings.youtubeChannelId.clear();
    ctx->services.settings.youtubeChannelTitle.clear();
    ctx->youtube.lastVideoUrl.clear();
    std::string saveError;
    if (!ctx->services.settingsStore.Save(ctx->services.settings, saveError)) {
        SetStatus(ctx, std::wstring(L"Failed to unlink YouTube account: ") + ToWide(saveError));
    } else {
        SetStatus(ctx, L"YouTube account unlinked.");
        SetYouTubeUploadUi(ctx, 0, L"No upload in progress.");
    }
}



void BeginYouTubeAuthorization(AppContext* ctx, HWND hwnd)
{
const std::string authServerUrl = GetYouTubeAuthServerUrl();
if (authServerUrl.empty()) {
    SetStatus(ctx, kYouTubeOAuthCredentialsMissingMessage);
    return;
}
if (ctx->youtube.busy.load()) {
    SetStatus(ctx, L"YouTube action already in progress.");
    return;
}
ctx->youtube.busy.store(true);
RefreshYouTubeUiState(ctx);
SetStatus(ctx, L"Opening browser for YouTube authorization...");
if (!LaunchAppWorker(ctx, [ctx, hwnd, authServerUrl]() {
    const auto auth = bean::integrations::YouTubeUploader::AuthorizeDesktop(hwnd, authServerUrl);
    auto* payload = new YouTubeAuthCompletionPayload();
    payload->success = auth.success;
    payload->clientId = auth.clientId;
    payload->refreshToken = auth.refreshToken;
    payload->channelId = auth.channelId;
    payload->channelTitle = auth.channelTitle;
    payload->error = auth.error;
    PostOwnedAppMessage(ctx, WM_BEAN_YOUTUBE_AUTH_COMPLETE, payload);
})) {
    ctx->youtube.busy.store(false);
    RefreshYouTubeUiState(ctx);
}
}

void BeginYouTubeUpload(AppContext* ctx)
{
if (ctx->youtube.busy.load()) {
    SetStatus(ctx, L"YouTube action already in progress.");
    return;
}
const int selected = GetSelectedYouTubeMediaIndex(ctx);
if (selected < 0 || static_cast<size_t>(selected) >= ctx->youtube.mediaItems.size()) {
    SetStatus(ctx, L"Select a recording or clip before uploading.");
    return;
}
if (ctx->services.settings.youtubeClientId.empty() || ctx->services.settings.youtubeRefreshToken.empty()) {
    SetStatus(ctx, L"Link your YouTube account first.");
    return;
}
const std::wstring titleWide = GetWindowTextString(ctx->youtube.titleEdit);
if (titleWide.empty()) {
    SetStatus(ctx, L"Enter a title for the upload.");
    return;
}
bean::integrations::YouTubePrivacy privacy = bean::integrations::YouTubePrivacy::Private;
const int privacyIndex = static_cast<int>(SendMessageW(ctx->youtube.privacyCombo, CB_GETCURSEL, 0, 0));
if (privacyIndex == 1) {
    privacy = bean::integrations::YouTubePrivacy::Unlisted;
} else if (privacyIndex == 2) {
    privacy = bean::integrations::YouTubePrivacy::Public;
}

const auto path = ctx->youtube.mediaItems[static_cast<size_t>(selected)].path;
const auto title = ToUtf8(titleWide);
bean::integrations::YouTubeCredentials creds;
creds.clientId = ctx->services.settings.youtubeClientId;
creds.refreshToken = ctx->services.settings.youtubeRefreshToken;
creds.authServerUrl = GetYouTubeAuthServerUrl();
ctx->youtube.lastVideoUrl.clear();
ctx->youtube.busy.store(true);
RefreshYouTubeUiState(ctx);
SetYouTubeUploadUi(ctx, 0, std::wstring(L"Uploading: ") + path.filename().wstring());
SetStatus(ctx, std::wstring(L"Uploading to YouTube: ") + path.filename().wstring());
if (!LaunchAppWorker(ctx, [ctx, path, title, privacy, creds]() {
    bean::integrations::YouTubeUploadRequest req;
    req.videoPath = path;
    req.title = title;
    req.privacy = privacy;
    int lastPercent = -1;
    const auto upload = bean::integrations::YouTubeUploader::UploadVideo(
        creds,
        req,
        [&lastPercent, ctx](uint64_t bytesSent, uint64_t totalBytes, const std::string& phase) {
            if (phase == "auth") {
                PostYouTubeUploadProgress(ctx, 0, L"Preparing YouTube authorization...");
                return;
            }
            if (phase == "session") {
                PostYouTubeUploadProgress(ctx, 0, L"Starting YouTube upload session...");
                return;
            }
            if (phase == "complete") {
                PostYouTubeUploadProgress(ctx, 100, L"Upload complete.");
                return;
            }
            if (phase == "uploading") {
                int percent = 0;
                if (totalBytes > 0) {
                    percent = static_cast<int>((bytesSent * 100ULL) / totalBytes);
                }
                percent = std::clamp(percent, 0, 100);
                if (percent == lastPercent && percent != 100) {
                    return;
                }
                lastPercent = percent;
                std::wostringstream text;
                text << L"Uploading to YouTube... " << percent << L"%";
                PostYouTubeUploadProgress(ctx, percent, text.str());
            }
        });
    if (!upload.success) {
        PostStatus(ctx, std::wstring(L"YouTube upload failed: ") + ToWide(upload.error));
        PostYouTubeUploadProgress(ctx, 0, std::wstring(L"Upload failed: ") + ToWide(upload.error));
        ctx->youtube.busy.store(false);
        RequestYouTubeUiRefresh(ctx);
        return;
    }

    std::wstring message = L"YouTube upload complete.";
    std::wstring videoUrl;
    if (!upload.videoUrl.empty()) {
        videoUrl = ToWide(upload.videoUrl);
    }
    PostStatus(ctx, message);
    PostYouTubeUploadProgress(ctx, 100, message, videoUrl);
    ctx->youtube.busy.store(false);
    RequestYouTubeUiRefresh(ctx);
})) {
    ctx->youtube.busy.store(false);
    RefreshYouTubeUiState(ctx);
}
}

void RefreshYouTubeMediaList(AppContext* ctx, bool startReconciliation)
{
    if (!ctx || !ctx->youtube.mediaList || !ctx->youtube.label) {
        return;
    }

    if (startReconciliation && ctx->mainWindow) {
        BeginLibraryRefresh(ctx);
        BeginRecordingReconciliation(ctx);
        return;
    }
    // Synchronous model construction is retained for callers without an application window (tests).
    const auto snapshot = ctx->mainWindow && ctx->recordings.library ? ctx->recordings.library
        : BuildRecordingLibrarySnapshot(ResolveRecordingsFolderPath(ctx),ctx->services.runRepository);
    const auto& folders = snapshot->folders;
    const bool anyFolderAvailable = snapshot->anyFolderAvailable;
    if (!anyFolderAvailable) {
        if (!ctx->youtube.mediaItems.empty() || ctx->youtube.mediaSelectedIndex != -1) {
            ctx->youtube.mediaItems.clear();
            RepopulateYouTubeMediaList(ctx);
            UpdateYouTubeMediaSelection(ctx);
        }
        UpdateTransparentStaticText(ctx->youtube.label, L"Recordings folder is unavailable.");
        if (startReconciliation) {
            BeginRecordingReconciliation(ctx);
        }
        return;
    }

    const auto previousItems = ctx->youtube.mediaItems;
    ctx->youtube.mediaItems = snapshot->uploadFiles;
    if (ctx->services.runRepository) {
        std::string dbError;
        std::unordered_map<std::string, std::string> triggerReasonsByPath;
        for (const auto& run : snapshot->runs) {
            triggerReasonsByPath[RecordingPathKey(run.videoPath)] = run.triggerReason;
            for (const auto& alias : run.pathAliases) {
                triggerReasonsByPath[RecordingPathKey(alias)] = run.triggerReason;
            }
        }
        for (auto& item : ctx->youtube.mediaItems) {
            if (item.type != YouTubeMediaType::Recording) {
                continue;
            }
            const auto triggerIt = triggerReasonsByPath.find(RecordingPathKey(item.path));
            if (triggerIt != triggerReasonsByPath.end()) {
                item.triggerReason = triggerIt->second;
            }
        }
    }
    SortYouTubeMediaItems(ctx);
    const bool mediaListChanged = !YouTubeMediaItemsEqual(previousItems, ctx->youtube.mediaItems);
    if (mediaListChanged) {
        RepopulateYouTubeMediaList(ctx);
        UpdateYouTubeMediaSelection(ctx);
    } else {
        RefreshYouTubeUiState(ctx);
    }

    size_t recordingCount = 0;
    size_t clipCount = 0;
    for (const auto& item : ctx->youtube.mediaItems) {
        if (item.type == YouTubeMediaType::Clip) {
            ++clipCount;
        } else {
            ++recordingCount;
        }
    }
    std::wostringstream summary;
    if (folders.size() == 1) {
        summary << folders.front().wstring();
    } else {
        summary << L"Known recording folders";
    }
    summary << L" (" << recordingCount << L" recording";
    if (recordingCount != 1) {
        summary << L"s";
    }
    summary << L", " << clipCount << L" clip";
    if (clipCount != 1) {
        summary << L"s";
    }
    summary << L")";
    UpdateTransparentStaticText(ctx->youtube.label, summary.str().c_str());
    if (startReconciliation) {
        BeginRecordingReconciliation(ctx);
    }
}

bool HandleYouTubeCommand(HWND hwnd, AppContext* ctx, int controlId)
{
    if (!ctx) {
        return false;
    }
    switch (controlId) {
    case IDC_YOUTUBE_LINK_BUTTON:
        BeginYouTubeAuthorization(ctx, hwnd);
        return true;
    case IDC_YOUTUBE_UNLINK_BUTTON:
        if (ctx->youtube.busy.load()) {
            SetStatus(ctx, L"YouTube action already in progress.");
        } else {
            ctx->youtube.unlinkConfirmPending = true;
            RefreshYouTubeUiState(ctx);
        }
        return true;
    case IDC_YOUTUBE_UNLINK_YES_BUTTON:
        if (ctx->youtube.busy.load()) {
            SetStatus(ctx, L"YouTube action already in progress.");
        } else {
            ctx->youtube.unlinkConfirmPending = false;
            UnlinkYouTubeAccount(ctx);
            RefreshYouTubeUiState(ctx);
        }
        return true;
    case IDC_YOUTUBE_UNLINK_NO_BUTTON:
        ctx->youtube.unlinkConfirmPending = false;
        RefreshYouTubeUiState(ctx);
        return true;
    case IDC_YOUTUBE_ACCOUNT_LINK: {
        if (ctx->services.settings.youtubeChannelId.empty()) {
            SetStatus(ctx, L"No linked YouTube channel URL is available.");
            return true;
        }
        std::wstring url = L"https://www.youtube.com/channel/";
        url += ToWide(ctx->services.settings.youtubeChannelId);
        const auto result = reinterpret_cast<intptr_t>(
            ShellExecuteW(hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32) {
            SetStatus(ctx, L"Failed to open linked YouTube channel.");
        }
        return true;
    }
    case IDC_YOUTUBE_UPLOAD_BUTTON:
        BeginYouTubeUpload(ctx);
        return true;
    default:
        return false;
    }
}

