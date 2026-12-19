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

#include "app/AppUpdateController.h"

using bean::util::ToUtf8;
using bean::util::ToWide;
void ApplyAboutUpdateAvailabilityResult(AppContext *ctx, const UpdateAvailabilityPayload &payload)
{
    if (!ctx)
    {
        return;
    }

    if (payload.requestId != ctx->aboutUpdateCheckRequestId.load())
    {
        return;
    }
    ctx->aboutUpdateCheckInProgress.store(false);

    const bool wasUpdateAvailable = ctx->aboutUpdateAvailable;
#ifdef _DEBUG
    // Temporary visual-test override; keep the indicator visible regardless
    // of whether the Debug build can reach the update server.
    ctx->aboutUpdateAvailable = true;
#else
    if (payload.availability == bean::app::UpdateAvailability::UpdateAvailable)
    {
        ctx->aboutUpdateAvailable = true;
    }
    else if (payload.availability == bean::app::UpdateAvailability::UpToDate)
    {
        ctx->aboutUpdateAvailable = false;
    }
#endif
    if (wasUpdateAvailable != ctx->aboutUpdateAvailable && ctx->aboutTabButton)
    {
        InvalidateRect(ctx->aboutTabButton, nullptr, TRUE);
    }

    HWND updateButton = ctx->aboutPanel ? GetDlgItem(ctx->aboutPanel, IDC_ABOUT_CHECK_UPDATES_BUTTON) : nullptr;
    HWND updateText = ctx->aboutPanel ? GetDlgItem(ctx->aboutPanel, IDC_ABOUT_UPDATE_TEXT) : nullptr;
    if (!updateButton || !updateText)
    {
        return;
    }
    std::wstring updateTextValue;
    const wchar_t *updateButtonText = L"Check for updates";
    bool reportStatus = false;
    switch (payload.availability)
    {
    case bean::app::UpdateAvailability::UpdateAvailable:
        updateTextValue = payload.statusMessage;
        updateButtonText = L"Update now";
        reportStatus = true;
        break;
    case bean::app::UpdateAvailability::UpToDate:
        updateTextValue = L"Up to date.";
        break;
    case bean::app::UpdateAvailability::NotConfigured:
        updateTextValue = L"Failed to check for updates";
        reportStatus = true;
        break;
    case bean::app::UpdateAvailability::Failed:
        updateTextValue = L"Failed to check for updates";
        reportStatus = true;
        break;
    }
    UpdateTransparentStaticText(updateText, updateTextValue.c_str());
    if (GetWindowTextString(updateButton) != updateButtonText)
    {
        SetWindowTextW(updateButton, updateButtonText);
    }
    if (!IsWindowEnabled(updateButton))
    {
        EnableWindow(updateButton, TRUE);
    }
    if (reportStatus)
    {
        SetStatus(ctx, payload.statusMessage);
    }
}

void RefreshAboutUpdateButtonState(AppContext *ctx)
{
    if (!ctx || !ctx->aboutPanel)
    {
        return;
    }

    HWND updateButton = GetDlgItem(ctx->aboutPanel, IDC_ABOUT_CHECK_UPDATES_BUTTON);
    if (!updateButton)
    {
        return;
    }
    HWND updateText = GetDlgItem(ctx->aboutPanel, IDC_ABOUT_UPDATE_TEXT);

    if (ctx->aboutUpdateCheckInProgress.exchange(true))
    {
        return;
    }

    const std::uint64_t requestId = ctx->aboutUpdateCheckRequestId.fetch_add(1) + 1;
    EnableWindow(updateButton, FALSE);
    SetWindowTextW(updateButton, L"Checking...");
    UpdateTransparentStaticText(updateText, L"Checking for updates...");

    if (!LaunchAppWorker(ctx, [ctx, requestId]() {
            auto *payload = new UpdateAvailabilityPayload();
            payload->requestId = requestId;
            payload->availability = bean::app::GetUpdateAvailability(payload->statusMessage);
            PostOwnedAppMessage(ctx, WM_BEAN_UPDATE_AVAILABILITY_READY, payload);
        }))
    {
        ctx->aboutUpdateCheckInProgress.store(false, std::memory_order_release);
    }
}
