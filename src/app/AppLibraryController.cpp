#include "app/AppLibraryController.h"
#include "app/AppLiveStatus.h"
#include "app/AppRecordings.h"
#include "app/AppClips.h"
#include "app/AppYouTubeController.h"
#include "app/AppUtilities.h"
#include "app/AppStatusLog.h"
#include "util/Strings.h"

std::shared_ptr<RecordingLibrarySnapshot> BuildRecordingLibrarySnapshot(
    const std::filesystem::path &output, const std::shared_ptr<bean::core::RunRepository> &repository,
    const std::function<bool()> &cancelled)
{
    auto snapshot = std::make_shared<RecordingLibrarySnapshot>();
    if (repository)
        snapshot->runs = repository->ListRuns(snapshot->error);
    AddKnownRecordingFolder(snapshot->folders, output);
    for (const auto &run : snapshot->runs)
    {
        AddKnownRecordingFolder(snapshot->folders, run.videoPath.parent_path());
        for (const auto &alias : run.pathAliases)
            AddKnownRecordingFolder(snapshot->folders, alias.parent_path());
    }
    for (const auto &folder : snapshot->folders)
    {
        if (cancelled && cancelled())
            return snapshot;
        if (!DirectoryExists(folder.wstring()))
            continue;
        snapshot->anyFolderAvailable = true;
        for (const auto &path : EnumerateRecordingMediaFiles(folder))
        {
            std::error_code error;
            const auto modified = std::filesystem::last_write_time(path, error);
            if (!error)
                snapshot->files.push_back({path, modified});
        }
    }
    if (!cancelled || !cancelled())
        snapshot->uploadFiles = EnumerateYouTubeMediaFilesInFolders(snapshot->folders);
    return snapshot;
}

void BeginLibraryRefresh(AppContext *ctx)
{
    if (!ctx || ctx->shuttingDown.load())
        return;
    const auto requestId = ++ctx->recordings.libraryRequestId;
    if (ctx->recordings.libraryInFlight.exchange(true))
        return;
    const auto output = ResolveRecordingsFolderPath(ctx);
    const auto repository = ctx->services.runRepository;
    if (!LaunchAppWorker(ctx, [ctx, requestId, output, repository]() {
            std::shared_ptr<RecordingLibrarySnapshot> snapshot;
            try
            {
                snapshot =
                    BuildRecordingLibrarySnapshot(output, repository, [ctx]() { return ctx->shuttingDown.load(); });
            }
            catch (const std::exception &exception)
            {
                snapshot = std::make_shared<RecordingLibrarySnapshot>();
                snapshot->error = exception.what();
            }
            snapshot->requestId = requestId;
            auto *payload = new std::shared_ptr<const RecordingLibrarySnapshot>(std::move(snapshot));
            if (!PostOwnedAppMessage(ctx, WM_BEAN_LIBRARY_READY, payload))
                ctx->recordings.libraryInFlight = false;
        }))
        ctx->recordings.libraryInFlight = false;
}

void ApplyLibrarySnapshot(AppContext *ctx, std::shared_ptr<const RecordingLibrarySnapshot> snapshot)
{
    if (!ctx || !snapshot)
        return;
    ctx->recordings.libraryInFlight = false;
    if (snapshot->requestId != ctx->recordings.libraryRequestId)
    {
        BeginLibraryRefresh(ctx);
        return;
    }
    ctx->recordings.library = std::move(snapshot);
    if (!ctx->recordings.library->error.empty())
        SetStatus(ctx, L"Recording library warning: " + bean::util::ToWide(ctx->recordings.library->error));
    RefreshRecordingsList(ctx, false);
    RefreshYouTubeMediaList(ctx, false);
    if (ctx->activeTab == AppContext::MainTab::Clips)
        ApplyClipsLibrarySnapshot(ctx, *ctx->recordings.library);
}
