#pragma once
#include "app/AppContext.h"
#include "app/AppProbeController.h"
void PullSettingsFromUi(AppContext *ctx);
void PushSettingsToUi(AppContext *ctx);
void CommitChatBlockerSettings(AppContext *ctx);
void CommitConfigurationSettings(AppContext *ctx);
void AutoSaveChatBlockerSettings(AppContext *ctx);
void AutoSaveConfigurationSettings(AppContext *ctx);
void FlushPendingAutoSaves(AppContext *ctx);
void ApplyFolderAvailabilityResult(AppContext *ctx, const FolderAvailabilityResult &result);
