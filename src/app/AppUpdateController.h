#pragma once
#include "app/AppContext.h"
#include "app/BeanUpdater.h"
struct UpdateAvailabilityPayload
{
    std::uint64_t requestId = 0;
    bean::app::UpdateAvailability availability = bean::app::UpdateAvailability::Failed;
    std::wstring statusMessage;
};

void ApplyAboutUpdateAvailabilityResult(AppContext *ctx, const UpdateAvailabilityPayload &payload);
void RefreshAboutUpdateButtonState(AppContext *ctx);
