#include "app/AppTabs.h"

#include "app/AppClips.h"
#include "app/AppChatPrivacy.h"
#include "app/AppDraw.h"
#include "app/AppRecordings.h"
#include "app/AppYouTubeController.h"

void ApplyActiveTab(AppContext* ctx, AppContext::MainTab tab, RefreshLiveStatusCallback refreshLiveStatus)
{
    if (!ctx || !ctx->statusTabButton || !ctx->configurationTabButton || !ctx->chatPrivacy.privacyTabButton || !ctx->recordings.tabButton || !ctx->youtube.tabButton || !ctx->clips.tabButton || !ctx->keybinds.keybindsTabButton || !ctx->aboutTabButton
        || !ctx->statusPanel || !ctx->recorderPanel || !ctx->chatPrivacy.privacyPanel || !ctx->recordings.panel || !ctx->youtube.panel || !ctx->clips.panel || !ctx->keybinds.keybindsPanel || !ctx->aboutPanel) {
        return;
    }

    DismissCustomComboPopup();
    if (tab == AppContext::MainTab::Status || tab == AppContext::MainTab::Clips) {
        ctx->ffmpegCheckRequested = true;
    }
    ClearClipsExportStatus(ctx);
    ctx->activeTab = tab;
    const bool showStatus = (tab == AppContext::MainTab::Status);
    const bool showConfiguration = (tab == AppContext::MainTab::Configuration);
    const bool showChatPrivacy = (tab == AppContext::MainTab::ChatPrivacy);
    const bool showRecordings = (tab == AppContext::MainTab::Recordings);
    const bool showYouTube = (tab == AppContext::MainTab::YouTube);
    const bool showClips = (tab == AppContext::MainTab::Clips);
    const bool showKeybinds = (tab == AppContext::MainTab::Keybinds);
    const bool showAbout = (tab == AppContext::MainTab::About);

    ShowWindow(ctx->statusPanel, showStatus ? SW_SHOW : SW_HIDE);
    ShowWindow(ctx->recorderPanel, showConfiguration ? SW_SHOW : SW_HIDE);
    ShowWindow(ctx->chatPrivacy.privacyPanel, showChatPrivacy ? SW_SHOW : SW_HIDE);
    ShowWindow(ctx->recordings.panel, showRecordings ? SW_SHOW : SW_HIDE);
    ShowWindow(ctx->youtube.panel, showYouTube ? SW_SHOW : SW_HIDE);
    ShowWindow(ctx->clips.panel, showClips ? SW_SHOW : SW_HIDE);
    ShowWindow(ctx->keybinds.keybindsPanel, showKeybinds ? SW_SHOW : SW_HIDE);
    ShowWindow(ctx->aboutPanel, showAbout ? SW_SHOW : SW_HIDE);
    if (!showConfiguration && ctx->configuration.configurationTooltip && IsWindow(ctx->configuration.configurationTooltip)) {
        ShowWindow(ctx->configuration.configurationTooltip, SW_HIDE);
    }
    EnableWindow(ctx->statusTabButton, !showStatus);
    EnableWindow(ctx->configurationTabButton, !showConfiguration);
    EnableWindow(ctx->chatPrivacy.privacyTabButton, !showChatPrivacy);
    EnableWindow(ctx->recordings.tabButton, !showRecordings);
    EnableWindow(ctx->youtube.tabButton, !showYouTube);
    EnableWindow(ctx->clips.tabButton, !showClips);
    EnableWindow(ctx->keybinds.keybindsTabButton, !showKeybinds);
    EnableWindow(ctx->aboutTabButton, !showAbout);

    if (showRecordings) {
        RefreshRecordingsList(ctx);
    }
    if (showYouTube) {
        RefreshYouTubeMediaList(ctx);
    }
    if (showClips) {
        RefreshClipsSourceList(ctx);
        SyncClipTimelineFromPlayback(ctx);
    }
    if (showChatPrivacy) {
        RefreshChatBlockerImageCombo(ctx, {});
        SyncChatBlockerSelectionToImageMetadata(ctx, false);
        RefreshChatBlockerImageControls(ctx);
        if (ctx->chatPrivacy.preview) {
            InvalidateRect(ctx->chatPrivacy.preview, nullptr, FALSE);
        }
    }
    if (tab == AppContext::MainTab::Status || tab == AppContext::MainTab::Clips) {
        if (refreshLiveStatus) {
            refreshLiveStatus(ctx);
        }
    }
}

