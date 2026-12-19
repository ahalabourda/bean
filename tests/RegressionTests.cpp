#include "app/AppContext.h"
#include "app/AppDraw.h"
#include "app/AppRecordings.h"
#include "app/AppChatPrivacy.h"
#include "app/AppClips.h"
#include "app/AppLibraryController.h"
#include "app/AppLiveStatus.h"
#include "app/ClipPreviewEngine.h"
#include <mfmediaengine.h>
#include "core/ProcessRunner.h"
#include "core/RecordingOrchestrator.h"
#include "obs/MockRecorderEngine.h"
#include "util/Json.h"
#include "util/Strings.h"
#include <commctrl.h>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <shellapi.h>
#include <string_view>
#include <thread>

using namespace std::chrono_literals;
namespace fs = std::filesystem;
int failures = 0;
void Expect(bool value, const char *message)
{
    if (!value)
    {
        ++failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}
const auto fixtureRoot = fs::temp_directory_path() / ("bean-regressions-" + std::to_string(GetCurrentProcessId()));
void Append(const fs::path &path, const std::string &line)
{
    std::ofstream out(path, std::ios::app | std::ios::binary);
    out << line << '\n';
}
template <class F> bool Wait(F condition)
{
    for (int index = 0; index < 100; ++index)
    {
        if (condition())
            return true;
        std::this_thread::sleep_for(20ms);
    }
    return false;
}

void RecordingTransitions(bool emptyLogs)
{
    const auto folder = fixtureRoot / (emptyLogs ? "new-log" : "existing-log");
    const auto logs = folder / "_retail_" / "Logs";
    fs::create_directories(logs);
    const auto log = logs / "WoWCombatLog-110326_120000.txt";
    if (!emptyLogs)
        Append(log, "seed");
    auto repository = std::make_shared<bean::core::RunRepository>(folder / "runs.db");
    bean::core::RecordingOrchestrator recording(std::make_unique<bean::obs::MockRecorderEngine>());
    recording.SetRunRepository(repository);
    bean::core::AppSettings settings;
    settings.outputDirectory = folder / "out";
    settings.wowInstallDirectory = folder;
    settings.postRunStopDelaySeconds = 0;
    recording.ApplySettings(settings);
    std::string error;
    Expect(recording.StartMonitoring(error), "Monitoring starts");
    Append(log, "CHALLENGE_MODE_START,\"Skyreach\",161,161,12,[1]");
    Expect(Wait([&] {
               recording.Tick();
               return recording.GetState() == bean::core::OrchestratorState::Recording;
           }),
           "Run begins from initial or newly created log");
    Expect(!recording.StartManualRecording(error), "Duplicate start is rejected");
    Append(log, "CHALLENGE_MODE_END,161,1,12,1000000.0,0.0,0.0");
    Expect(Wait([&] {
               recording.Tick();
               return recording.GetState() == bean::core::OrchestratorState::Armed;
           }),
           "Rejected command preserves run completion");
    recording.StopMonitoring();
    Expect(recording.StartManualRecording(error), "Manual recording begins");
    settings.encoderPreset = "low";
    recording.ApplySettings(settings);
    Expect(recording.StopManualRecording(error), "Manual recording stops");
    for (const auto &run : repository->ListRuns(error))
        if (run.triggerReason == "manual")
        {
            Expect(!run.keystoneLevel && !run.challengeMapId, "Manual session has no stale Mythic identity");
            Expect(run.encoderPreset == "high", "Capture quality comes from start snapshot");
        }
}

void RosterQueuedWithChallengeStart()
{
    const auto folder = fixtureRoot / "queued-roster";
    const auto logs = folder / "_retail_" / "Logs";
    fs::create_directories(logs);
    const auto log = logs / "WoWCombatLog-110326_120000.txt";
    Append(log, "seed");

    auto repository = std::make_shared<bean::core::RunRepository>(folder / "runs.db");
    std::atomic<bool> monitoring{false};
    std::atomic<bool> release{false};
    bean::core::RecordingOrchestrator recording(std::make_unique<bean::obs::MockRecorderEngine>());
    bean::core::AppSettings settings;
    settings.outputDirectory = folder / "out";
    settings.wowInstallDirectory = folder;
    recording.ApplySettings(settings);
    recording.SetRunRepository(repository);
    recording.SetStatusCallback([&](const std::string &status) {
        if (status == "Monitoring enabled.")
        {
            monitoring = true;
            Wait([&] { return release.load(); });
        }
    });

    std::string error;
    Expect(recording.StartMonitoringAsync(error), "Roster test queues monitoring");
    Expect(Wait([&] { return monitoring.load(); }), "Watcher starts while the recording executor is held");
    {
        std::ofstream batch(log, std::ios::app | std::ios::binary);
        batch << "CHALLENGE_MODE_START,\"Skyreach\",161,161,12,[1]\n"
              << "COMBATANT_INFO,Player-1-AAAA,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,268\n"
              << "SPELL_AURA_APPLIED,Player-1-AAAA,\"Alpha-Area52\",0x511,0x0,Creature-0-0-0-0-1,"
                 "\"Target\",0x10a48,0x0,373113,\"Bounty: Haste\",0x1,BUFF\n";
    }
    // Give the watcher several polling intervals to queue the entire batch.
    std::this_thread::sleep_for(600ms);
    release = true;
    Expect(Wait([&] { return recording.GetState() == bean::core::OrchestratorState::Recording; }),
           "Queued challenge starts recording");
    Expect(recording.StopManualRecording(error), "Queued roster session stops");
    const auto runs = repository->ListRuns(error);
    Expect(runs.size() == 1 && runs.front().participants.size() == 1 &&
               runs.front().participants.front().name == "Alpha" && runs.front().participants.front().specId == 268,
           "Roster entries read before the executor processes the challenge start are persisted");
}

class BlockingEngine final : public bean::obs::IRecorderEngine
{
  public:
    bean::obs::MockRecorderEngine engine;
    std::atomic<bool> entered{false}, release{false}, failed{false}, failOnStop{false};
    bool Initialize(const bean::obs::RecordingConfig &config, std::string &error) override
    {
        return engine.Initialize(config, error);
    }
    bool StartRecording(const std::string &stem, std::string &error) override
    {
        entered = true;
        while (!release)
            std::this_thread::sleep_for(1ms);
        return engine.StartRecording(stem, error);
    }
    bool StopRecording(std::string &error) override
    {
        if (failOnStop.exchange(false))
        {
            failed = true;
            error = "Backend stop failed.";
            return false;
        }
        return engine.StopRecording(error);
    }
    bool SetMicrophoneNoiseSuppressionEnabled(bool enabled, std::string &error) override
    {
        return engine.SetMicrophoneNoiseSuppressionEnabled(enabled, error);
    }
    bool IsRecording() const override
    {
        return engine.IsRecording();
    }
    std::string GetLastStartDiagnostics() const override
    {
        return engine.GetLastStartDiagnostics();
    }
    void Shutdown() override
    {
        engine.Shutdown();
    }
    std::optional<bean::obs::RecorderEvent> PollEvent() override
    {
        if (!failed.exchange(false))
            return std::nullopt;
        engine.Shutdown();
        return bean::obs::RecorderEvent{-8, "Disk full"};
    }
};

void RecordingFailureAndCancellation()
{
    auto backend = std::make_unique<BlockingEngine>();
    auto *engine = backend.get();
    bean::core::RecordingOrchestrator recording(std::move(backend));
    bean::core::AppSettings settings;
    settings.outputDirectory = fixtureRoot / "cancel";
    recording.ApplySettings(settings);
    std::thread start([&] {
        std::string error;
        recording.StartManualRecording(error);
    });
    Expect(Wait([&] { return engine->entered.load(); }), "Blocked engine reached start");
    std::string error;
    Expect(recording.StopManualRecording(error), "Stop during start is accepted");
    engine->release = true;
    start.join();
    Expect(recording.GetState() == bean::core::OrchestratorState::Idle && !engine->IsRecording(),
           "Pending stop is completed before start returns");
    Expect(recording.StartManualRecording(error), "Recording starts after cancelled session");
    engine->failed = true;
    recording.Tick();
    Expect(recording.GetState() == bean::core::OrchestratorState::Idle, "Backend failure ends recording state");
    Expect(recording.StartManualRecording(error), "A new session can follow a backend failure");
    engine->failed = true;
    Expect(!recording.StopManualRecording(error) && recording.GetState() == bean::core::OrchestratorState::Idle,
           "Manual stop preserves an already-reported backend failure");
    Expect(recording.StartManualRecording(error), "A new session starts after the reported failure");
    engine->failOnStop = true;
    Expect(!recording.StopManualRecording(error) && recording.GetState() == bean::core::OrchestratorState::Idle,
           "Backend errors reported during Stop are persisted as failure");
    recording.StopForShutdown(error);
    Expect(!recording.StartManualRecording(error), "Shutdown closes recording admission");
}

void RestartAfterBackendFailure()
{
    const auto folder = fixtureRoot / "restart-failure";
    const auto logs = folder / "_retail_" / "Logs";
    fs::create_directories(logs);
    const auto log = logs / "WoWCombatLog-110326_120000.txt";
    Append(log, "seed");
    auto backend = std::make_unique<BlockingEngine>();
    auto *engine = backend.get();
    engine->release = true;
    bean::core::RecordingOrchestrator recording(std::move(backend));
    bean::core::AppSettings settings;
    settings.outputDirectory = folder / "out";
    settings.wowInstallDirectory = folder;
    settings.postRunStopDelaySeconds = 0;
    recording.ApplySettings(settings);
    std::string error;
    Expect(recording.StartMonitoring(error), "Failure-restart monitoring starts");
    const std::string start = "CHALLENGE_MODE_START,\"Skyreach\",161,161,12,[1]";
    Append(log, start);
    Expect(Wait([&] { return recording.GetRecordingSessionId() == 1; }), "First automatic session starts");
    engine->failed = true;
    Append(log, start);
    Expect(Wait([&] { return recording.GetRecordingSessionId() == 2; }),
           "A pending backend failure does not discard a new dungeon start");
    engine->failOnStop = true;
    Append(log, start);
    Expect(Wait([&] { return recording.GetRecordingSessionId() == 3; }),
           "A backend failure during restart does not discard the new dungeon start");
    Append(log, "CHALLENGE_MODE_END,161,1,12,1000000.0,0.0,0.0");
    Expect(Wait([&] {
               recording.Tick();
               return recording.GetState() == bean::core::OrchestratorState::Armed;
           }),
           "Recovered automatic session retains run completion tracking");
    recording.StopMonitoring();
}

void AsyncCommandsAndPreviewGenerations()
{
    auto backend = std::make_unique<BlockingEngine>();
    auto *engine = backend.get();
    bean::core::RecordingOrchestrator recording(std::move(backend));
    bean::core::AppSettings settings;
    settings.outputDirectory = fixtureRoot / "async";
    recording.ApplySettings(settings);
    auto repository = std::make_shared<bean::core::RunRepository>(settings.outputDirectory / "runs.db");
    recording.SetRunRepository(repository);
    std::atomic<bool> started{false};
    recording.SetEventCallback([&](bean::core::RecordingEvent event) {
        if (event == bean::core::RecordingEvent::Started)
            started = true;
    });
    std::string error;
    const auto accepted = std::chrono::steady_clock::now();
    Expect(recording.StartManualRecordingAsync(error), "Async start is admitted");
    Expect(std::chrono::steady_clock::now() - accepted < 100ms, "Async command does not wait for backend start");
    Expect(Wait([&] { return engine->entered.load(); }), "Async start reaches backend owner");
    Expect(recording.GetState() == bean::core::OrchestratorState::Starting,
           "Starting is visible without blocking the UI");
    recording.ApplySettingsAsync(settings);
    recording.TickAsync();
    Expect(recording.StopManualRecordingAsync(error), "Manual stop is admitted before shutdown");
    std::atomic<bool> shutdownReturned{false};
    bool shutdownStopped = false;
    std::thread shutdown([&] {
        std::string shutdownError;
        shutdownStopped = recording.StopForShutdown(shutdownError);
        shutdownReturned = true;
    });
    Expect(Wait([&] { return !recording.StopManualRecordingAsync(error); }),
           "Shutdown closes manual stop admission");
    Expect(!recording.StopManualRecording(error), "Synchronous manual stop cannot override shutdown");
    Expect(!recording.StartManualRecordingAsync(error), "Shutdown closes asynchronous start admission");
    Expect(!shutdownReturned, "Shutdown waits for a blocked backend start");
    engine->release = true;
    shutdown.join();
    Expect(shutdownStopped, "Shutdown reports the completed stop");
    const auto runs = repository->ListRuns(error);
    Expect(runs.size() == 1 && runs.front().stopReason == "shutdown",
           "Shutdown takes precedence over a pending manual stop");
    recording.StopMonitoring();
    Expect(recording.GetState() == bean::core::OrchestratorState::Idle && !engine->IsRecording(),
           "Shutdown drains and cancels active start");
    Expect(started, "Recording lifecycle emits a typed start event");
    Expect(!recording.StartManualRecording(error), "Shutdown rejects a later start");
    recording.SetEventCallback({});
    ClipPreviewEngine preview(nullptr, nullptr);
    Expect(!preview.HandleEvent(MF_MEDIA_ENGINE_EVENT_CANPLAY, 99), "Preview ignores another generation");
    Expect(preview.HandleEvent(MF_MEDIA_ENGINE_EVENT_CANPLAY, 0) && preview.IsReady(),
           "UI thread applies current preview event");
    preview.Close();
    Expect(!preview.HandleEvent(MF_MEDIA_ENGINE_EVENT_CANPLAY, 0) && !preview.IsReady(),
           "Close invalidates queued preview readiness");
}

void LegacyPathMigration()
{
    if (GetACP() != 1252)
        return;
    const auto folder = fixtureRoot / "legacy";
    fs::create_directories(folder);
    const auto database = folder / "runs.db";
    {
        bean::core::RunRepository repository(database);
        std::string error;
        Expect(repository.Initialize(error), "Legacy migration fixture initializes");
        bean::core::RunRecord row;
        row.videoPath = folder / "placeholder.mkv";
        row.videoFileName = "placeholder.mkv";
        Expect(repository.UpsertRun(row, error), "Legacy migration fixture persists");
    }
    const auto library = LoadLibraryW(L"winsqlite3.dll");
    using Open = int (*)(const char *, void **, int, const char *);
    using Execute = int (*)(void *, const char *, int (*)(void *, int, char **, char **), void *, char **);
    using Close = int (*)(void *);
    const auto open = reinterpret_cast<Open>(GetProcAddress(library, "sqlite3_open_v2"));
    const auto execute = reinterpret_cast<Execute>(GetProcAddress(library, "sqlite3_exec"));
    const auto close = reinterpret_cast<Close>(GetProcAddress(library, "sqlite3_close"));
    void *connection = nullptr;
    Expect(open(bean::util::ToUtf8(database).c_str(), &connection, 2, nullptr) == 0, "Legacy fixture connection opens");
    const auto hex = [](const std::string &bytes) {
        constexpr char digits[] = "0123456789abcdef";
        std::string result;
        for (const unsigned char byte : bytes)
        {
            result += digits[byte >> 4];
            result += digits[byte & 15];
        }
        return result;
    };
    const std::string filename = "caf\xe9.mkv";
    const auto oldPath = bean::util::ToUtf8(folder) + "\\" + filename;
    const auto sql = "UPDATE runs SET video_path=CAST(X'" + hex(oldPath) + "' AS TEXT), video_file_name=CAST(X'" +
                     hex(filename) + "' AS TEXT); PRAGMA user_version=4;";
    Expect(execute(connection, sql.c_str(), nullptr, nullptr, nullptr) == 0, "Legacy ANSI bytes are seeded");
    close(connection);
    FreeLibrary(library);
    bean::core::RunRepository migrated(database);
    std::string error;
    Expect(migrated.Initialize(error), "Legacy ANSI path migration succeeds");
    const auto row = migrated.GetRunByVideoPath(folder / L"caf\u00e9.mkv", error);
    Expect(row && row->videoFileName == "caf\xc3\xa9.mkv", "Migrated paths and filenames are UTF-8 and searchable");
}

void UnicodeAndRecovery()
{
    const auto folder = fixtureRoot / fs::path(L"\u5f55\u50cf-\u00e9");
    fs::create_directories(folder);
    std::string error;
    bean::core::RunRepository repository(folder / "runs.db");
    Expect(repository.Initialize(error), "Unicode database location initializes");
    bean::core::RunRecord run;
    run.videoPath = folder / L"\u5f55\u50cf.mkv";
    run.videoFileName = bean::util::ToUtf8(run.videoPath.filename());
    Expect(repository.UpsertRun(run, error), "Unicode media metadata persists");
    const auto rows = repository.ListRuns(error);
    Expect(rows.size() == 1 && rows.front().videoPath == run.videoPath, "Unicode paths round-trip through repository");
    {
        const auto original = bean::util::GetEnvironmentWide(L"APPDATA");
        struct RestoreEnvironment
        {
            std::wstring value;
            ~RestoreEnvironment()
            {
                SetEnvironmentVariableW(L"APPDATA", value.empty() ? nullptr : value.c_str());
            }
        } restore{original};
        const auto appData = folder / "profile";
        SetEnvironmentVariableW(L"APPDATA", appData.c_str());
        bean::core::SettingsStore store;
        bean::core::AppSettings settings;
        settings.outputDirectory = folder;
        settings.wowInstallDirectory = folder / L"\u6e38\u620f";
        Expect(store.GetConfigPath().parent_path().parent_path() == appData,
               "Unicode profile environment stays native");
        Expect(store.Save(settings, error), "Unicode profile settings save");
        bean::core::AppSettings loaded;
        Expect(store.Load(loaded, error), "Unicode profile settings load");
        Expect(loaded.outputDirectory == settings.outputDirectory &&
                   loaded.wowInstallDirectory == settings.wowInstallDirectory,
               "Unicode setting paths round-trip");
    }
    const auto changedFile = folder / "changing.mkv";
    Append(changedFile, "old");
    const auto originalSize = fs::file_size(changedFile);
    const auto originalWrite = fs::last_write_time(changedFile);
    Append(changedFile, "new bytes");
    Expect(
        !repository.SetContentHashIfUnchanged(run.videoPath, changedFile, "stale", originalSize, originalWrite, error),
        "Changed media cannot publish a stale hash");
    const auto file = folder / "run.mkv";
    Append(file, "fixture");
    {
        bean::core::ClipExportService service;
        service.SetJournalDirectory(folder);
        Expect(service.RequestClip(file, std::chrono::system_clock::now() - 60s, std::chrono::steady_clock::now() - 60s,
                                   error),
               "Clip request is durable");
    }
    const auto journal = folder / "bean-clip-journal.log";
    std::uint64_t id = 0;
    std::string type;
    {
        std::ifstream in(journal);
        in >> type >> id;
    }
    for (int attempt = 0; attempt < 3; ++attempt)
        Append(journal, "FAIL " + std::to_string(id));
    {
        bean::core::ClipExportService recovered;
        recovered.SetJournalDirectory(folder);
        recovered.RecoverPendingWork();
    }
    Expect(fs::file_size(journal) == 0, "Abandoned recovery closes input before replacing journal");
}

int changes = 0;
HWND selectionSource = nullptr;
LRESULT CALLBACK ParentProc(HWND hwnd, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_COMMAND && HIWORD(w) == EN_CHANGE)
        ++changes;
    if (message == WM_BEAN_FILE_LIST_SELECTION)
        selectionSource = reinterpret_cast<HWND>(w);
    return DefWindowProcW(hwnd, message, w, l);
}
void WidgetAndMetadataContracts()
{
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&common);
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = ParentProc;
    wc.lpszClassName = L"BeanRegressionParent";
    RegisterClassW(&wc);
    HWND parent = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
    AppContext context;
    context.mainWindow = parent;
    HWND text = CreateBeanTextBox(parent, 123, L"hello", WS_CHILD | ES_READONLY, &context);
    SendMessageW(text, EM_SETSEL, 5, 5);
    SendMessageW(text, WM_KEYDOWN, VK_LEFT, 0);
    DWORD caret = 0;
    SendMessageW(text, EM_GETSEL, 0, reinterpret_cast<LPARAM>(&caret));
    Expect(caret == 4, "Read-only controls retain keyboard navigation");
    SetWindowTextW(text, L"changed");
    Expect(changes == 1, "WM_SETTEXT publishes single-line change notification");
    HWND combo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST, 0, 0, 100, 100, parent, nullptr,
                               wc.hInstance, nullptr);
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Alpha"));
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Beta"));
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
    AttachBeanComboBox(combo, 5);
    SendMessageW(combo, WM_KEYDOWN, VK_DOWN, 0);
    Expect(SendMessageW(combo, CB_GETCURSEL, 0, 0) == 1,
           "Generic combo keyboard selection preserves native item state");
    const auto folder = fixtureRoot / "metadata";
    fs::create_directories(folder);
    const auto video = folder / "recording.mkv";
    Append(video, "fixture");
    context.services.settings.outputDirectory = folder;
    context.configuration.outputEdit = CreateBeanTextBox(parent, IDC_OUTPUT_EDIT, folder.c_str(), WS_CHILD, &context);
    context.recordings.label =
        CreateWindowW(L"STATIC", L"", WS_CHILD, 0, 0, 10, 10, parent, nullptr, wc.hInstance, nullptr);
    context.recordings.list = CreateBeanFileList(parent, IDC_RECORDINGS_LIST, &context, BeanFileListKind::Recordings);
    context.services.runRepository = std::make_shared<bean::core::RunRepository>(folder / "runs.db");
    std::string error;
    context.services.runRepository->Initialize(error);
    RefreshRecordingsList(&context, false);
    bean::core::RunRecord run;
    run.videoPath = video;
    run.videoFileName = "recording.mkv";
    run.dungeonName = "Updated dungeon";
    context.services.runRepository->UpsertRun(run, error);
    RefreshRecordingsList(&context, false);
    Expect(!context.recordings.allRecordingItems.empty() &&
               context.recordings.allRecordingItems.front().dungeonName == L"Updated dungeon",
           "Metadata refresh ignores unchanged media mtime");
    SendMessageW(context.recordings.list, WM_KEYDOWN, VK_DOWN, 0);
    Expect(selectionSource == context.recordings.list && context.recordings.selectedIndex == 0,
           "File-list adapter preserves source and synchronous selection");
    DestroyWindow(parent);
}

void ClipSelectionSurvivesLibraryRefresh()
{
    const auto root = fixtureRoot / "clip-selection";
    const auto current = root / "current" / "recording.mp4";
    const auto archived = root / "archive" / current.filename();
    fs::create_directories(current.parent_path());
    fs::create_directories(archived.parent_path());
    std::ofstream(current) << "current";
    std::ofstream(archived) << "archived";

    const auto instance = GetModuleHandleW(nullptr);
    const HWND parent = CreateWindowW(L"STATIC", L"", WS_OVERLAPPED, 0, 0, 100, 100,
                                     nullptr, nullptr, instance, nullptr);
    AppContext context;
    context.mainWindow = parent;
    context.activeTab = AppContext::MainTab::Clips;
    context.services.settings.outputDirectory = current.parent_path();
    context.clips.sourceCombo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST,
                                               0, 0, 100, 100, parent, nullptr, instance, nullptr);
    context.statusText = CreateWindowW(L"EDIT", L"", WS_CHILD | ES_MULTILINE,
                                       0, 0, 100, 100, parent, nullptr, instance, nullptr);
    Expect(parent && context.clips.sourceCombo && context.statusText, "Clip selection fixture creates its controls");

    // Exercise source selection and refresh without starting a real preview.
    context.clips.loaded = true;
    context.clips.loadedPath = archived;
    OpenClipSource(&context, archived);
    auto snapshot = std::make_shared<RecordingLibrarySnapshot>();
    snapshot->files = {{current, {}}, {archived, {}}};
    ApplyLibrarySnapshot(&context, snapshot);
    Expect(context.clips.clipSourceItems == std::vector<fs::path>{current, archived} &&
               SendMessageW(context.clips.sourceCombo, CB_GETCURSEL, 0, 0) == 1 &&
               context.clips.loadedPath == archived && context.clips.selectedSourcePath == archived,
           "Refresh retains the archived selection by path even with a duplicate filename");

    fs::remove(archived);
    ApplyLibrarySnapshot(&context, snapshot);
    Expect(context.clips.clipSourceItems == std::vector<fs::path>{current} &&
               SendMessageW(context.clips.sourceCombo, CB_GETCURSEL, 0, 0) == CB_ERR &&
               !context.clips.loaded && context.clips.loadedPath.empty() &&
               !context.statusLines.empty() &&
               context.statusLines.back().find(L"Selected clip file is unavailable.") != std::wstring::npos,
           "A deleted selection is reported without substituting another source");
    DestroyWindow(parent);
}

void ClipExportResultsReturnToUi(const fs::path& executable)
{
    const auto folder = fixtureRoot / "clip-export";
    fs::create_directories(folder);
    const auto instance = GetModuleHandleW(nullptr);
    const HWND parent = CreateWindowW(L"STATIC", L"", WS_OVERLAPPED, 0, 0, 100, 100,
                                     nullptr, nullptr, instance, nullptr);
    AppContext context;
    context.mainWindow = parent;
    context.services.settings.outputDirectory = folder;
    context.ffmpegExecutablePath = executable;
    context.clips.startEdit = CreateWindowW(L"EDIT", L"00:01", WS_CHILD,
                                           0, 0, 100, 20, parent, nullptr, instance, nullptr);
    context.clips.endEdit = CreateWindowW(L"EDIT", L"00:02", WS_CHILD,
                                         0, 20, 100, 20, parent, nullptr, instance, nullptr);
    context.statusText = CreateWindowW(L"EDIT", L"", WS_CHILD | ES_MULTILINE,
                                       0, 40, 100, 40, parent, nullptr, instance, nullptr);
    Expect(parent && context.clips.startEdit && context.clips.endEdit && context.statusText,
           "Clip export fixture creates its controls");

    const auto startExport = [&](const wchar_t* filename) {
        context.clips.loaded = true;
        context.clips.loadedPath = folder / filename;
        std::ofstream(context.clips.loadedPath) << "source";
        Expect(HandleClipsCommand(parent, &context, IDC_CLIPS_EXPORT), "Clip command routes to the feature");
        Expect(context.clips.activeExportRequest.has_value(), "Clip export is active until the UI handles its result");
    };
    const auto waitForWakeup = [&] {
        MSG message{};
        const bool arrived = Wait([&] {
            return PeekMessageW(&message, parent, WM_BEAN_CLIPS_EXPORT_READY, WM_BEAN_CLIPS_EXPORT_READY, PM_REMOVE);
        });
        Expect(arrived && message.wParam == 0 && message.lParam == 0, "Clip export posts a payload-free wakeup");
    };

    startExport(L"recording.mp4");
    waitForWakeup();
    Expect(context.clips.activeExportRequest.has_value(), "Worker publication leaves the busy state to the UI");
    DrainClipExportResults(&context);
    Expect(!context.clips.activeExportRequest &&
               context.clips.exportStatus == ClipsState::ClipExportStatus::Success &&
               fs::exists(folder / "Clips" / "recording_clip_1_2.mp4"),
           "Successful result publishes the file and clears the busy state");

    startExport(L"failing.mp4");
    waitForWakeup();
    // The timer can drain the stored result even if the window never handles the wakeup.
    DrainClipExportResults(&context);
    Expect(!context.clips.activeExportRequest &&
               context.clips.exportStatus == ClipsState::ClipExportStatus::Failure &&
               !fs::exists(folder / "Clips" / "failing_clip_1_2.exporting.mp4") &&
               !fs::exists(folder / "Clips" / "failing_clip_1_2.mp4"),
           "Failed export clears the busy state and removes its temporary file");

    startExport(L"waiting.mp4");
    const auto temporary = folder / "Clips" / "waiting_clip_1_2.exporting.mp4";
    Expect(Wait([&] { return fs::exists(temporary); }), "Blocked export starts writing its temporary file");
    CancelClipExport(&context);
    JoinAppWorkers(&context);
    DrainClipExportResults(&context);
    Expect(!context.clips.activeExportRequest && !context.clips.exportResults.pending &&
               !fs::exists(temporary) && !fs::exists(folder / "Clips" / "waiting_clip_1_2.mp4"),
           "Closing cancels the worker and discards the completion without publishing the file");
    DestroyWindow(parent);
}

void JsonAndCancellation(const fs::path &executable)
{
    Expect(bean::util::ReadJsonString(R"({"title":"caf\u00e9"})", "title") == "caf\xc3\xa9",
           "JSON Unicode escape decodes to UTF-8");
    Expect(bean::util::ReadJsonString(R"({"x":"\uD83D\uDE00"})", "x") == "\xf0\x9f\x98\x80",
           "JSON surrogate pair decodes");
    Expect(bean::util::ReadJsonString(R"({"name":123,"other":"text"})", "name").empty(),
           "String reader rejects non-string values");
    Expect(bean::util::ReadJsonString(R"({"message":"\"name\":\"spoof\"","name":"real"})", "name") == "real",
           "Quoted values cannot spoof object keys");
    Expect(bean::util::ReadJsonString(R"({"x":"\uD800"})", "x").empty(), "Unpaired Unicode surrogate is rejected");
    const auto started = std::chrono::steady_clock::now();
    const auto result = bean::core::RunProcess(
        executable, L"--child-wait", [&] { return std::chrono::steady_clock::now() - started > 100ms; }, 5000);
    Expect(result.launched && result.cancelled, "Child process observes cancellation");
    Expect(std::chrono::steady_clock::now() - started < 2s, "Cancellation bounds shutdown wait");
    AppContext context;
    std::atomic<int> done = 0;
    for (int i = 0; i < 60; ++i)
        Expect(LaunchAppWorker(&context, [&] { ++done; }), "Bounded executor accepts short jobs");
    JoinAppWorkers(&context);
    Expect(done == 60, "Executor drains admitted work");
}

int main(int argc, char **argv)
{
    if (argc > 1 && std::string_view(argv[1]) == "-nostdin")
    {
        int argumentCount = 0;
        const auto arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
        if (!arguments || argumentCount < 2)
            return 1;
        const fs::path output(arguments[argumentCount - 1]);
        LocalFree(arguments);
        std::ofstream(output) << "test export";
        const auto filename = output.filename().wstring();
        if (filename.starts_with(L"waiting_"))
            Sleep(30000);
        return filename.starts_with(L"failing_") ? 1 : 0;
    }
    if (argc > 1)
    {
        Sleep(30000);
        return 0;
    }
    fs::create_directories(fixtureRoot);
    try
    {
        RecordingTransitions(false);
        RecordingTransitions(true);
        RosterQueuedWithChallengeStart();
        RecordingFailureAndCancellation();
        RestartAfterBackendFailure();
        AsyncCommandsAndPreviewGenerations();
        LegacyPathMigration();
        UnicodeAndRecovery();
        WidgetAndMetadataContracts();
        ClipSelectionSurvivesLibraryRefresh();
        wchar_t executable[32768]{};
        GetModuleFileNameW(nullptr, executable, 32768);
        ClipExportResultsReturnToUi(executable);
        JsonAndCancellation(executable);
    }
    catch (const std::exception &error)
    {
        ++failures;
        std::cerr << error.what() << '\n';
    }
    std::error_code cleanup;
    fs::remove_all(fixtureRoot, cleanup);
    std::cout << failures << " regression failure(s).\n";
    return failures ? 1 : 0;
}
