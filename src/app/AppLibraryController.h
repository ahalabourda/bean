#pragma once
#include "app/AppContext.h"
#include "app/AppLibrarySnapshot.h"

std::shared_ptr<RecordingLibrarySnapshot> BuildRecordingLibrarySnapshot(
    const std::filesystem::path &output, const std::shared_ptr<bean::core::RunRepository> &repository,
    const std::function<bool()> &cancelled = {});
void BeginLibraryRefresh(AppContext *ctx);
void ApplyLibrarySnapshot(AppContext *ctx, std::shared_ptr<const RecordingLibrarySnapshot> snapshot);
