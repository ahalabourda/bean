#pragma once
#include "app/AppContext.h"
void SetActiveTab(AppContext *ctx, AppContext::MainTab tab);
void OpenRecordingInClipmaker(AppContext *ctx, int recordingIndex);
void HandleCommand(HWND hwnd, AppContext *ctx, int controlId);
