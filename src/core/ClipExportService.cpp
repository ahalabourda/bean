#include "core/ProcessRunner.h"
#include "util/Strings.h"
#include "core/ClipExportService.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <regex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace bean::core
{
namespace
{

constexpr auto kMinCheapTrimSeconds = std::chrono::seconds(5);
constexpr int kMinClipDurationSeconds = 1;
constexpr int kMaxClipDurationSeconds = 3600;
constexpr DWORD kFfmpegProcessTimeoutMs = 30 * 60 * 1000;

std::string FormatWallClock(const std::chrono::system_clock::time_point &value)
{
    const auto time = std::chrono::system_clock::to_time_t(value);
    std::tm tm{};
    localtime_s(&tm, &time);
    std::ostringstream os;
    os << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
    return os.str();
}

std::string FormatDurationClock(std::chrono::seconds duration)
{
    auto total = duration.count();
    if (total < 0)
    {
        total = 0;
    }
    const auto hours = total / 3600;
    const auto minutes = (total % 3600) / 60;
    const auto seconds = total % 60;
    std::ostringstream os;
    os << std::setfill('0') << std::setw(2) << hours << ":" << std::setw(2) << minutes << ":" << std::setw(2)
       << seconds;
    return os.str();
}

std::wstring QuoteArg(const std::filesystem::path &path)
{
    return L"\"" + path.wstring() + L"\"";
}

std::string FormatWinExitCode(DWORD exitCode)
{
    std::ostringstream os;
    os << exitCode << " (0x" << std::uppercase << std::hex << exitCode << std::nouppercase << std::dec << ")";
    return os.str();
}

std::int64_t ToEpochMilliseconds(const std::chrono::system_clock::time_point &value)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(value.time_since_epoch()).count();
}

std::chrono::system_clock::time_point FromEpochMilliseconds(std::int64_t value)
{
    return std::chrono::system_clock::time_point(std::chrono::milliseconds(value));
}

std::vector<std::filesystem::path> ResolveFfmpegExecutableCandidates()
{
    std::vector<std::filesystem::path> candidates;
    const auto existsExe = [](const std::filesystem::path &candidate) -> std::optional<std::filesystem::path> {
        std::error_code ec;
        if (!candidate.empty() && std::filesystem::exists(candidate, ec) && !ec)
        {
            return candidate;
        }
        return std::nullopt;
    };

    wchar_t modulePath[MAX_PATH] = {};
    const DWORD moduleLen = GetModuleFileNameW(nullptr, modulePath, static_cast<DWORD>(std::size(modulePath)));
    if (moduleLen > 0)
    {
        const auto localCandidate = std::filesystem::path(modulePath).parent_path() / "ffmpeg.exe";
        if (const auto resolved = existsExe(localCandidate); resolved.has_value())
        {
            candidates.push_back(resolved->lexically_normal());
        }
    }

    return candidates;
}

bool ProbeKeyframeTimes(const std::filesystem::path &ffmpegPath, const std::filesystem::path &videoPath,
                        std::vector<double> &keyframes, std::string &error, const std::function<bool()> &cancelled)
{
    keyframes.clear();
    error.clear();
    const auto result = RunProcess(ffmpegPath,
                                   L" -nostdin -hide_banner -loglevel info -skip_frame nokey -i " +
                                       QuoteArg(videoPath) + L" -an -vf showinfo -f null NUL",
                                   cancelled, kFfmpegProcessTimeoutMs, 64 * 1024 * 1024);
    if (!result.launched || result.cancelled || result.timedOut || result.exitCode != 0)
    {
        error = "FFmpeg keyframe probe failed or cancelled.";
        return false;
    }
    std::istringstream stream(result.output);
    const std::regex ptsPattern(R"(pts_time:([0-9]+(?:\.[0-9]+)?))");
    std::string line;
    while (std::getline(stream, line))
    {
        if (line.find("iskey:1") == std::string::npos)
        {
            continue;
        }
        std::smatch match;
        if (std::regex_search(line, match, ptsPattern))
        {
            keyframes.push_back(std::stod(match[1].str()));
        }
    }
    if (keyframes.empty())
    {
        error = "FFmpeg did not report any keyframes.";
        return false;
    }
    return true;
}

} // namespace

ClipExportService::~ClipExportService()
{
    Stop();
}

void ClipExportService::SetStatusCallback(StatusCallback callback)
{
    std::scoped_lock lock(statusCallbackMutex_);
    statusCallback_ = std::move(callback);
}

void ClipExportService::SetCompletionCallback(std::function<void()> callback)
{
    std::scoped_lock lock(statusCallbackMutex_);
    completionCallback_ = std::move(callback);
}

void ClipExportService::SetMediaChangedCallback(std::function<void(const std::filesystem::path &)> callback)
{
    std::scoped_lock lock(statusCallbackMutex_);
    mediaChangedCallback_ = std::move(callback);
}

void ClipExportService::SetJournalDirectory(std::filesystem::path journalDirectory)
{
    std::scoped_lock lock(clipJournalMutex_);
    journalDirectory_ = std::move(journalDirectory);
}

void ClipExportService::SetClipDurationSeconds(int seconds)
{
    std::scoped_lock lock(pendingMutex_);
    clipDurationSeconds_ = (std::clamp)(seconds, kMinClipDurationSeconds, kMaxClipDurationSeconds);
}

void ClipExportService::PushStatus(const std::string &status) const
{
    StatusCallback callback;
    {
        std::scoped_lock lock(statusCallbackMutex_);
        callback = statusCallback_;
    }
    if (callback)
    {
        callback(status);
    }
}

namespace
{

std::int64_t EpochMs(const std::chrono::system_clock::time_point &value)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(value.time_since_epoch()).count();
}

} // namespace

bool ClipExportService::RequestClip(const std::filesystem::path &videoPath,
                                    std::chrono::system_clock::time_point recordingStartedAt,
                                    std::chrono::steady_clock::time_point recordingStartedAtSteady, std::string &error)
{
    std::scoped_lock lock(pendingMutex_);
    error.clear();
    ClipRequest request;
    {
        std::scoped_lock journalLock(clipJournalMutex_);
        request.journalPath = ClipJournalPath();
    }
    request.videoPath = videoPath;
    request.recordingStartedAt = recordingStartedAt;
    request.recordingStartedAtSteady = recordingStartedAtSteady;
    request.requestedAtSteady = std::chrono::steady_clock::now();
    request.requestedAt = recordingStartedAt + std::chrono::duration_cast<std::chrono::system_clock::duration>(
                                                   request.requestedAtSteady - recordingStartedAtSteady);
    request.id = (static_cast<std::uint64_t>(EpochMs(request.requestedAt)) << 10) ^ (nextClipRequestId_++ & 0x3FFu);
    request.durationSeconds = clipDurationSeconds_;
    request.clipIndex = static_cast<int>(pendingClipRequests_.size()) + 1;
    request.outputPath = BuildClipPath(request.videoPath, request);
    if (!AppendClipJournalRequest(request.videoPath, request, error))
    {
        PushStatus("Clip request journal write failed: " + error);
        return false;
    }
    pendingClipRequests_.push_back(request);
    {
        std::scoped_lock queueLock(trimQueueMutex_);
        activeRequests_.insert(request.id);
    }
    PushStatus("Clip requested (" + std::to_string(request.durationSeconds) +
               "s); it will be exported when the recording finishes.");
    return true;
}

void ClipExportService::OnRecordingStopped(const std::filesystem::path &videoPath,
                                           std::chrono::system_clock::time_point recordingStartedAt,
                                           std::chrono::steady_clock::time_point recordingStartedAtSteady,
                                           std::optional<std::chrono::system_clock::time_point> logicalEndAt)
{
    if (logicalEndAt.has_value() && recordingStartedAt + kMinCheapTrimSeconds < *logicalEndAt &&
        *logicalEndAt < std::chrono::system_clock::now())
    {
        TrimJob job;
        job.videoPath = videoPath;
        job.recordingStartedAt = recordingStartedAt;
        job.trimEndAt = *logicalEndAt;
        EnqueueTrimJob(job);
    }

    std::vector<ClipRequest> pending;
    {
        std::scoped_lock lock(pendingMutex_);
        pending = std::move(pendingClipRequests_);
        pendingClipRequests_.clear();
    }
    for (const auto &request : pending)
    {
        const auto requestedAt = recordingStartedAt + std::chrono::duration_cast<std::chrono::system_clock::duration>(
                                                          request.requestedAtSteady - recordingStartedAtSteady);
        const auto requestedElapsed = request.requestedAtSteady - recordingStartedAtSteady;
        const auto clipStartAt =
            requestedElapsed < std::chrono::seconds(request.durationSeconds)
                ? recordingStartedAt
                : (std::max)(recordingStartedAt, requestedAt - std::chrono::seconds(request.durationSeconds));
        TrimJob job;
        job.videoPath = videoPath;
        job.outputPath = request.outputPath;
        job.recordingStartedAt = recordingStartedAt;
        job.clipStartAt = clipStartAt;
        job.trimEndAt = requestedAt;
        job.clipRequestId = request.id;
        job.journalPath = request.journalPath;
        job.isClip = true;
        EnqueueTrimJob(job);
    }
}

void ClipExportService::Stop()
{
    {
        std::scoped_lock lock(trimQueueMutex_);
        trimWorkerStopRequested_ = true;
        trimQueue_.clear();
        activeRequests_.clear();
    }
    trimQueueCv_.notify_all();
    if (trimWorker_.joinable())
    {
        trimWorker_.join();
    }
}

void ClipExportService::EnsureTrimWorkerRunning()
{
    if (trimWorker_.joinable())
    {
        return;
    }
    trimWorkerStopRequested_ = false;
    trimWorker_ = std::thread([this]() { TrimWorkerLoop(); });
}

void ClipExportService::EnqueueTrimJob(const TrimJob &job)
{
    const auto trimDuration = std::chrono::duration_cast<std::chrono::seconds>(job.trimEndAt - job.recordingStartedAt);
    {
        std::scoped_lock lock(trimQueueMutex_);
        trimQueue_.push_back(job);
        EnsureTrimWorkerRunning();
    }
    PushStatus("Trim queued for '" + bean::util::ToUtf8(job.videoPath.filename()) + "': logical end " +
               FormatWallClock(job.trimEndAt) + ", keep duration " + FormatDurationClock(trimDuration) + ".");
    trimQueueCv_.notify_one();
}

std::filesystem::path ClipExportService::ClipJournalPath() const
{
    return journalDirectory_ / "bean-clip-journal.log";
}

bool ClipExportService::AppendClipJournalRequest(const std::filesystem::path &videoPath, const ClipRequest &request,
                                                 std::string &error) const
{
    std::scoped_lock journalLock(clipJournalMutex_);
    error.clear();
    std::error_code ec;
    std::filesystem::create_directories(videoPath.parent_path() / "Clips", ec);
    if (ec)
    {
        error = "Unable to create Clips folder: " + ec.message();
        return false;
    }
    ec.clear();
    std::filesystem::create_directories(request.journalPath.parent_path(), ec);
    if (ec)
    {
        error = "Unable to create clip journal folder: " + ec.message();
        return false;
    }
    std::ofstream stream(request.journalPath, std::ios::app);
    if (!stream.is_open())
    {
        error = "Unable to open clip journal.";
        return false;
    }
    stream << "REQ " << request.id << ' ' << ToEpochMilliseconds(request.recordingStartedAt) << ' '
           << ToEpochMilliseconds(request.requestedAt) << ' ' << request.durationSeconds << ' ' << request.clipIndex
           << ' ' << std::quoted(bean::util::ToUtf8(videoPath)) << ' '
           << std::quoted(bean::util::ToUtf8(request.outputPath)) << '\n';
    stream.flush();
    if (!stream.good())
    {
        error = "Failed while writing clip journal.";
        return false;
    }
    return true;
}

bool ClipExportService::AppendClipJournalFailure(const std::filesystem::path &journalPath, std::uint64_t requestId,
                                                 const std::string &error) const
{
    std::scoped_lock journalLock(clipJournalMutex_);
    std::ofstream stream(journalPath, std::ios::app);
    if (!stream.is_open())
    {
        return false;
    }
    stream << "FAIL " << requestId;
    if (!error.empty())
    {
        stream << ' ' << std::quoted(error);
    }
    stream << '\n';
    stream.flush();
    return stream.good();
}

bool ClipExportService::RemoveClipJournalRequest(const std::filesystem::path &journalPath,
                                                 std::uint64_t requestId) const
{
    std::scoped_lock journalLock(clipJournalMutex_);
    std::ifstream input(journalPath);
    if (!input.is_open())
    {
        return true;
    }

    const auto temporaryPath = journalPath.parent_path() / (journalPath.filename().wstring() + L".tmp");
    std::ofstream output(temporaryPath, std::ios::trunc);
    if (!output.is_open())
    {
        return false;
    }

    std::string line;
    while (std::getline(input, line))
    {
        std::istringstream lineStream(line);
        std::string type;
        std::uint64_t lineRequestId = 0;
        lineStream >> type >> lineRequestId;
        if ((type == "REQ" || type == "FAIL" || type == "DONE") && lineRequestId == requestId)
        {
            continue;
        }
        output << line << '\n';
    }
    output.flush();
    if (!output.good())
    {
        std::filesystem::remove(temporaryPath);
        return false;
    }
    output.close();
    input.close();

    if (!MoveFileExW(temporaryPath.c_str(), journalPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        std::error_code cleanupError;
        std::filesystem::remove(temporaryPath, cleanupError);
        return false;
    }
    return true;
}

std::filesystem::path ClipExportService::BuildClipPath(const std::filesystem::path &videoPath,
                                                       const ClipRequest &request) const
{
    std::wstring name = videoPath.stem().wstring() + L"-clip";
    if (request.clipIndex > 1)
        name += L"-" + std::to_wstring(request.clipIndex);
    name += videoPath.extension().wstring();
    return videoPath.parent_path() / "Clips" / name;
}

void ClipExportService::RecoverPendingWork()
{
    std::unique_lock journalLock(clipJournalMutex_);
    const auto journalPath = ClipJournalPath();
    std::ifstream stream(journalPath);
    if (!stream.is_open())
    {
        return;
    }

    std::unordered_set<std::uint64_t> completed;
    std::unordered_map<std::uint64_t, int> failureCounts;
    std::vector<ClipRequest> requests;
    std::string line;
    while (std::getline(stream, line))
    {
        std::istringstream input(line);
        std::string type;
        input >> type;
        if (type == "DONE")
        {
            std::uint64_t id = 0;
            if (input >> id)
            {
                completed.insert(id);
            }
            continue;
        }
        if (type == "FAIL")
        {
            std::uint64_t id = 0;
            if (input >> id)
            {
                ++failureCounts[id];
            }
            continue;
        }
        if (type != "REQ")
        {
            continue;
        }
        ClipRequest request;
        request.journalPath = journalPath;
        std::int64_t recordingStartMs = 0;
        std::int64_t requestedMs = 0;
        std::string pathText;
        if (!(input >> request.id >> recordingStartMs >> requestedMs >> request.durationSeconds))
        {
            continue;
        }
        input >> std::ws;
        if (input.peek() == '"')
        {
            // Compatibility with journals written before clip numbering was added.
            if (!(input >> std::quoted(pathText)))
            {
                continue;
            }
        }
        else if (!(input >> request.clipIndex >> std::quoted(pathText)))
        {
            continue;
        }
        request.recordingStartedAt = FromEpochMilliseconds(recordingStartMs);
        request.requestedAt = FromEpochMilliseconds(requestedMs);
        request.videoPath = bean::util::PathFromUtf8(pathText);
        request.durationSeconds =
            (std::clamp)(request.durationSeconds, kMinClipDurationSeconds, kMaxClipDurationSeconds);
        std::string outputText;
        if (input >> std::quoted(outputText))
        {
            request.outputPath = bean::util::PathFromUtf8(outputText);
        }
        requests.push_back(std::move(request));
    }

    stream.close();
    journalLock.unlock();
    for (const auto &request : requests)
    {
        {
            std::scoped_lock queueLock(trimQueueMutex_);
            if (!activeRequests_.insert(request.id).second)
                continue;
        }
        if (completed.contains(request.id))
        {
            if (!RemoveClipJournalRequest(request.journalPath, request.id))
                PushStatus("Unable to clean recovered clip request.");
            {
                std::scoped_lock queueLock(trimQueueMutex_);
                activeRequests_.erase(request.id);
            }
            continue;
        }
        const int failureCount = failureCounts[request.id];
        if (failureCount >= 3)
        {
            if (!RemoveClipJournalRequest(request.journalPath, request.id))
                PushStatus("Unable to clean recovered clip request.");
            {
                std::scoped_lock queueLock(trimQueueMutex_);
                activeRequests_.erase(request.id);
            }
            PushStatus("Giving up on clip request " + std::to_string(request.id) + " after three failed attempts.");
            continue;
        }
        std::error_code ec;
        if (!std::filesystem::exists(request.videoPath, ec) || ec)
        {
            {
                std::scoped_lock queueLock(trimQueueMutex_);
                activeRequests_.erase(request.id);
            }
            continue;
        }
        const auto outputPath =
            request.outputPath.empty() ? BuildClipPath(request.videoPath, request) : request.outputPath;
        if (std::filesystem::exists(outputPath, ec) && !ec)
        {
            if (!RemoveClipJournalRequest(request.journalPath, request.id))
                PushStatus("Unable to clean recovered clip request.");
            {
                std::scoped_lock queueLock(trimQueueMutex_);
                activeRequests_.erase(request.id);
            }
            continue;
        }
        TrimJob job;
        job.videoPath = request.videoPath;
        job.outputPath = outputPath;
        job.recordingStartedAt = request.recordingStartedAt;
        job.clipStartAt =
            (std::max)(request.recordingStartedAt, request.requestedAt - std::chrono::seconds(request.durationSeconds));
        job.trimEndAt = request.requestedAt;
        job.clipRequestId = request.id;
        job.journalPath = request.journalPath;
        job.journalFailureCount = failureCount;
        job.isClip = true;
        EnqueueTrimJob(job);
        PushStatus("Recovered pending clip request " + std::to_string(request.id) + " from the clip journal.");
    }
}

void ClipExportService::TrimWorkerLoop()
{
    for (;;)
    {
        TrimJob job;
        {
            std::unique_lock lock(trimQueueMutex_);
            trimQueueCv_.wait(lock, [this]() { return trimWorkerStopRequested_ || !trimQueue_.empty(); });
            if (trimWorkerStopRequested_)
            {
                return;
            }
            job = trimQueue_.front();
            trimQueue_.pop_front();
        }
        const auto trimStart = job.isClip ? job.clipStartAt : job.recordingStartedAt;
        const auto trimDuration = std::chrono::duration_cast<std::chrono::seconds>(job.trimEndAt - trimStart);
        PushStatus((job.isClip ? "Clip export started for '" : "Trim started for '") +
                   bean::util::ToUtf8(job.videoPath.filename()) + "' -> logical end " + FormatWallClock(job.trimEndAt) +
                   " (keep " + FormatDurationClock(trimDuration) + ").");
        std::string trimError;
        bool trimSucceeded = false;
        for (int attempt = 0; attempt < (job.isClip ? 10 : 1) && !trimWorkerStopRequested_; ++attempt)
        {
            if (RunCheapTrim(job, trimError))
            {
                trimSucceeded = true;
                break;
            }
            if (job.isClip && attempt < 9)
            {
                Sleep(500);
            }
        }
        {
            std::scoped_lock queueLock(trimQueueMutex_);
            activeRequests_.erase(job.clipRequestId);
        }
        if (trimWorkerStopRequested_)
            continue;
        if (trimSucceeded)
        {
            if (!job.isClip)
            {
                std::function<void(const std::filesystem::path &)> changed;
                {
                    std::scoped_lock lock(statusCallbackMutex_);
                    changed = mediaChangedCallback_;
                }
                if (changed)
                    changed(job.videoPath);
            }
            PushStatus((job.isClip ? "Clip export finished for '" : "Trim finished for '") +
                       bean::util::ToUtf8(job.videoPath.filename()) + "' (kept " + FormatDurationClock(trimDuration) +
                       ").");
            if (job.isClip)
            {
                if (!RemoveClipJournalRequest(job.journalPath, job.clipRequestId))
                {
                    PushStatus("Warning: could not remove completed clip request " + std::to_string(job.clipRequestId) +
                               " from the journal.");
                }
                std::function<void()> completed;
                {
                    std::scoped_lock lock(statusCallbackMutex_);
                    completed = completionCallback_;
                }
                if (completed)
                    completed();
                PushStatus("Clip created: '" + bean::util::ToUtf8(job.outputPath.filename()) + "'.");
            }
        }
        else
        {
            PushStatus("Trim failed for '" + bean::util::ToUtf8(job.videoPath.filename()) + "': " + trimError);
            if (job.isClip)
            {
                if (job.journalFailureCount >= 2)
                {
                    if (RemoveClipJournalRequest(job.journalPath, job.clipRequestId))
                    {
                        PushStatus("Giving up on clip request " + std::to_string(job.clipRequestId) +
                                   " after three failed attempts.");
                    }
                    else
                    {
                        PushStatus("Warning: could not remove abandoned clip request " +
                                   std::to_string(job.clipRequestId) + " from the journal.");
                    }
                }
                else if (!AppendClipJournalFailure(job.journalPath, job.clipRequestId, trimError))
                {
                    PushStatus("Warning: could not record clip failure for request " +
                               std::to_string(job.clipRequestId) + ".");
                }
                else
                {
                    PushStatus("Clip export failed for request " + std::to_string(job.clipRequestId) +
                               "; it will be retried on the next launch.");
                }
            }
        }
    }
}

bool ClipExportService::RunCheapTrim(const TrimJob &job, std::string &error) const
{
    error.clear();
    std::error_code ec;
    if (!std::filesystem::exists(job.videoPath, ec) || ec)
    {
        error = "Source video missing.";
        return false;
    }

    const auto trimStart = job.isClip ? job.clipStartAt : job.recordingStartedAt;
    const auto durationSeconds = std::chrono::duration_cast<std::chrono::seconds>(job.trimEndAt - trimStart);
    if (durationSeconds < (job.isClip ? std::chrono::seconds(kMinClipDurationSeconds) : kMinCheapTrimSeconds))
    {
        error = "Trim duration too short.";
        return false;
    }

    const auto ffmpegCandidates = ResolveFfmpegExecutableCandidates();
    if (ffmpegCandidates.empty())
    {
        error = "Bundled ffmpeg.exe is missing beside the Bean executable.";
        return false;
    }
    std::vector<std::string> candidateErrors;
    candidateErrors.reserve(ffmpegCandidates.size());
    for (const auto &ffmpegPath : ffmpegCandidates)
    {
        const auto outputPath = job.isClip ? job.outputPath : job.videoPath;
        const auto tempPath =
            outputPath.parent_path() /
            (outputPath.stem().wstring() + (job.isClip ? L".cliptmp" : L".trimtmp") + outputPath.extension().wstring());
        const auto backupPath = job.videoPath.parent_path() /
                                (job.videoPath.stem().wstring() + L".pretrim" + job.videoPath.extension().wstring());

        std::error_code cleanupEc;
        std::filesystem::remove(tempPath, cleanupEc);

        double exportStartOffsetSeconds =
            static_cast<double>(
                std::chrono::duration_cast<std::chrono::milliseconds>(trimStart - job.recordingStartedAt).count()) /
            1000.0;
        double exportDurationSeconds = static_cast<double>(durationSeconds.count());
        if (job.isClip)
        {
            std::vector<double> keyframes;
            std::string probeError;
            if (ProbeKeyframeTimes(ffmpegPath, job.videoPath, keyframes, probeError,
                                   [this]() { return trimWorkerStopRequested_.load(); }))
            {
                const double requestedEndOffsetSeconds =
                    static_cast<double>(
                        std::chrono::duration_cast<std::chrono::milliseconds>(job.trimEndAt - job.recordingStartedAt)
                            .count()) /
                    1000.0;
                const auto endAtOrAfter =
                    std::lower_bound(keyframes.begin(), keyframes.end(), requestedEndOffsetSeconds);
                const double selectedEndOffsetSeconds =
                    endAtOrAfter != keyframes.end() ? *endAtOrAfter : keyframes.back();
                const double targetStartOffsetSeconds = selectedEndOffsetSeconds - exportDurationSeconds;
                const auto startAfterTarget =
                    std::upper_bound(keyframes.begin(), keyframes.end(), targetStartOffsetSeconds);
                const double selectedStartOffsetSeconds =
                    startAfterTarget == keyframes.begin() ? keyframes.front() : *std::prev(startAfterTarget);
                if (selectedStartOffsetSeconds < selectedEndOffsetSeconds)
                {
                    exportStartOffsetSeconds = selectedStartOffsetSeconds;
                    exportDurationSeconds = selectedEndOffsetSeconds - selectedStartOffsetSeconds;
                }
            }
        }

        std::wstring commandLine = L" -nostdin";
        if (job.isClip)
        {
            commandLine += L" -ss " + std::to_wstring(exportStartOffsetSeconds);
        }
        commandLine += L" -y -v error -i " + QuoteArg(job.videoPath) + L" -t " +
                       std::to_wstring(exportDurationSeconds) + L" -map 0 -c copy " + QuoteArg(tempPath);

        const auto process = RunProcess(ffmpegPath, commandLine, [this]() { return trimWorkerStopRequested_.load(); });
        const auto exitCode = process.exitCode;
        if (!process.launched || process.cancelled || process.timedOut)
        {
            candidateErrors.push_back(bean::util::ToUtf8(ffmpegPath) + ": failed to launch process");
            continue;
        }
        if (exitCode != 0)
        {
            std::string candidateError =
                bean::util::ToUtf8(ffmpegPath) + ": exited with " + FormatWinExitCode(exitCode);
            if (exitCode == 3221225781u)
            { // STATUS_DLL_NOT_FOUND
                candidateError += " (missing runtime DLL dependency)";
            }
            candidateErrors.push_back(std::move(candidateError));
            continue;
        }
        if (!std::filesystem::exists(tempPath, ec) || ec)
        {
            candidateErrors.push_back(bean::util::ToUtf8(ffmpegPath) + ": did not produce output file");
            continue;
        }

        if (job.isClip)
        {
            std::error_code renameEc;
            std::filesystem::rename(tempPath, outputPath, renameEc);
            if (renameEc)
            {
                candidateErrors.push_back(bean::util::ToUtf8(ffmpegPath) + ": unable to create clip output");
                continue;
            }
            return true;
        }

        if (!ReplaceFileW(job.videoPath.c_str(), tempPath.c_str(), backupPath.c_str(), 0, nullptr, nullptr))
        {
            candidateErrors.push_back(bean::util::ToUtf8(ffmpegPath) + ": unable to atomically replace original video");
            continue;
        }
        std::filesystem::remove(backupPath, cleanupEc);
        return true;
    }

    std::ostringstream os;
    os << "All ffmpeg candidates failed";
    if (!candidateErrors.empty())
    {
        os << ": ";
        for (size_t i = 0; i < candidateErrors.size(); ++i)
        {
            if (i > 0)
            {
                os << " | ";
            }
            os << candidateErrors[i];
        }
    }
    error = os.str();
    return false;
}

} // namespace bean::core
