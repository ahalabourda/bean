#pragma once
#include "app/AppContext.h"
#include <optional>
std::optional<LRESULT> HandleAppResult(HWND hwnd, AppContext *ctx, UINT message, WPARAM wParam, LPARAM lParam);
void DiscardQueuedAppMessages(HWND targetWindow);
