# Bean code audit — 2026-11-03

Audited revision: `b979b1f`. Production source was not modified during this audit.

## Assessment

Bean already has useful boundaries: recorder engines implement `IRecorderEngine`, combat-log detection is separate from tailing, and recording orchestration, metadata persistence, and automatic clip export have their own classes. Keep these boundaries. A rewrite would risk the timing-sensitive behavior that already works.

The main structural concern is a cluster of large, coupled units, rather than one isolated file:

| File | Physical lines | Responsibilities |
| --- | ---: | --- |
| `src/app/AppDraw.cpp` | 5,196 | Text editing, dropdown interaction, scrolling, file-list interaction, drawing, fonts, images, theme resources, tooltips |
| `src/app/main.cpp` | 2,050 | Window dispatch, configuration, recording commands, update actions, background-result handling, shutdown |
| `src/obs/LibObsRecorderEngine.cpp` | 2,008 | Dynamic OBS API binding, runtime setup, video, audio, game capture, privacy composition, encoding, output lifecycle |
| `src/app/AppContext.h` | 955 | Theme definitions, control IDs, UI handles, services, models, asynchronous-operation state |
| `src/core/RecordingOrchestrator.cpp` | 836 | Recording state machine, engine operations, watcher lifecycle, log queue, metadata coordination |

`AppDraw.cpp` is effectively a custom widget toolkit. Splitting its drawing functions alone will not address the coupling: its widgets also reach into `AppContext` for application models and actions. The concrete defects below show where those boundaries are currently failing.

## Scope and validation

Reviewed the main recording path and its concurrency/lifecycle behavior; watcher and detector; OBS integration; automatic and manual clip export; settings, JSON, database and hashing; preview; major UI controls/controllers; YouTube integration; build/test/release scripts and CI.

Validation performed:

- Built the entire Debug application and all test targets using MSVC 19.44, with `BEAN_ENABLE_LIBOBS=ON`.
- Ran CTest: **all five suites passed**, in approximately 10 seconds.
- Built isolated audit probes against the existing core library and application object files. UI probes created hidden test windows and exercised the actual custom controls and recording-list implementation.
- Reproduced rejected-manual-start state loss, first-log attachment loss, clip recovery cleanup failure, Unicode path exceptions, JSON Unicode decoding failure, custom text-box notification/navigation differences, stale recording metadata display, and incorrect recording-session metadata.

Probe sources, executables, and captured output are under ignored `build-audit/`: `probes/`, `probes-build/`, `audit-probes-output.txt`, and `ui-probe-output.txt`. Probes diagnose the existing behavior; they are not committed regression tests. Core probes use the mock recorder, and their media fixtures contain dummy bytes.

This is a source and local test audit, not a claim of exhaustive correctness. No live WoW recording, real OBS encoder/device matrix, OAuth authorization, upload, FFmpeg media export, or Velopack installation was exercised. The build used the default Velopack-disabled configuration. Source-established threading/lifecycle findings are distinguished from runtime reproductions below. The remote YouTube token broker is outside this repository and was not audited; it is a trust boundary because the client sends it refresh tokens over HTTPS.

## Findings

P1 means high priority because recording correctness, crashes, or thread safety are affected. P2 means a reproducible functional defect, lifecycle issue, or significant reliability problem. Ordering within a priority reflects suggested attention, not a measured incident frequency.

### F1 — P1: A rejected manual start disables automatic run completion

**Locations:** `src/core/RecordingOrchestrator.cpp:302–314`, `:537`, `:642`.

`StartManualRecording()` calls `ResetMythicTrackingState()` before `StartRecordingInternal()` checks whether recording is already active. During an automatic recording, the manual-start hotkey therefore clears the detector and Mythic start timestamp, then returns “Already recording.” The subsequent `CHALLENGE_MODE_END` is ignored because the detector no longer considers itself in a run. The combat-log idle fallback also requires the now-cleared Mythic timestamp.

**Reproduced:** automatic recording started; manual start returned false; an END event with zero post-run delay did not stop recording. This can leave recording running until another explicit stop or run start.

`StopManualRecording()` and `StopForShutdown()` also reset tracking after a failed stop, including the “start is still in progress” case.

**Fix:** validate a command before mutating session state. Rejected commands should leave the active session unchanged. Handle stop-during-start as an explicit pending cancellation, and reset tracking only when a transition commits.

**Regression coverage:** manual start while auto-recording; manual start during post-run delay; stop during a deliberately blocked engine start; failed stop preserving the session.

### F2 — P1: Monitoring can miss the first newly created combat log

**Locations:** `src/log/CombatLogWatcher.cpp:391`, `:425`, `:449` (`attachedBefore` and `next->Open(latest, !attachedBefore)`).

The first successfully attached file always seeks to EOF. That is appropriate for an old log that existed before monitoring, but it also applies when monitoring starts with an empty log directory and WoW subsequently creates its first log. If the first flush already contains `CHALLENGE_MODE_START`, Bean skips it. No later ordinary combat event starts recording.

**Reproduced:** enabled monitoring with an empty Logs directory, then created a matching log containing START. Monitoring remained enabled and no recording started. Existing watcher tests pre-create their initial log, so they do not cover this scenario.

**Fix:** distinguish files present at monitoring startup from files discovered afterward. Capture the initial file identity/offset, and read subsequently created files from the beginning. Establish startup attachment before reporting successful monitoring, or explicitly handle that startup race. Read-error recovery also needs to preserve whether a session was previously attached rather than blindly reverting to initial EOF behavior.

### F3 — P1: OBS can stop recording while Bean continues to report success

**Locations:** `src/obs/LibObsRecorderEngine.cpp:819–871`, `:1396–1404`, `:1441–1481`; `src/core/RecordingOrchestrator.cpp:455–459`.

The engine sets its own atomic `recording_` flag after `obs_output_start()` succeeds and clears it only through Bean-controlled teardown. It does not subscribe to output stop/error signals or check the actual output's state. An asynchronous encoder failure, full disk, or muxer failure therefore cannot update Bean's recording state. A later manual stop also returns success without reporting the actual output error.

**Evidence:** source-established API contract mismatch; not fault-injected against real OBS. OBS documents both deferred start failures and stop signals carrying errors such as no disk space and encoding failure. See the [official OBS output API](https://docs.obsproject.com/reference-outputs).

**Fix:** bridge OBS start/stop/error signals into typed orchestrator events. End the active session, persist the failure, and update UI state when the backend stops. Ensure callbacks do not call back into the engine under its mutex. Test with a fake engine that fails after a successful start.

Do not assume that calling `obs_output_stop()` and then releasing the output necessarily proves a truncation bug: OBS destruction itself contains stop/wait logic. The confirmed issue here is the missing failure/state propagation.

### F4 — P1: Unicode paths can throw and terminate ordinary operations

**Locations:** `src/core/RunRepository.cpp:373`, `:520`, `:834`; `src/core/SettingsStore.cpp:634–658`; `src/core/RecordingOrchestrator.cpp:228–231`; `src/app/AppRecordingHelpers.cpp:80`.

Persistent paths are repeatedly converted with `std::filesystem::path::string()`. On Windows this is a code-page conversion, not a reliable UTF-8 encoding. Some characters throw conversion exceptions; representable non-ASCII characters can also be passed to APIs expecting UTF-8 or decoded as UTF-8 in the UI.

**Reproduced:** initializing a repository in a directory containing `录像` threw “No mapping for the Unicode character exists in the target multi-byte code page.” This can also affect startup when the user profile name is not representable in the current code page. Several callers have no exception boundary.

**Fix:** retain native wide paths for filesystem/Win32 operations. Use explicit wide↔UTF-8 conversion at JSON, SQLite, journal, and logging boundaries, and decode UTF-8 explicitly when reconstructing paths. Audit persisted path migration rather than changing only one call site. Add accented, CJK, and emoji path tests.

### F5 — P1: The clip-journal directory has a data race

**Locations:** `src/core/ClipExportService.cpp:250–254`, `:389–391`, `:434–455`; `src/core/RecordingOrchestrator.cpp:172–194`; `src/app/AppLiveStatusController.cpp:108–109`.

`SetJournalDirectory()` writes `journalDirectory_` under `pendingMutex_`. Worker-side journal operations read it through `ClipJournalPath()` while holding a different mutex, `clipJournalMutex_`. The UI regularly calls `ApplySettings()`, which assigns the journal path again, including while a trim worker can be finishing a request. Assigning the same path value still races with a concurrent read.

**Evidence:** conflicting accesses and different locks are visible in source; no claim of a reproduced crash or sanitizer result.

**Fix:** make journal location stable for a service/session, or protect every access with the same mutex. Better, capture the journal identity in each durable request/job so an outstanding job cannot suddenly finish against a different journal after settings change. Preserve a consistent lock order.

### F6 — P1: Preview callbacks modify UI-read state without synchronization

**Locations:** `src/app/ClipPreviewEngine.cpp:37–55`, `:97–103`, `:219–239`, `:267–285`, `:393–395`; `src/app/ClipPreviewEngine.h:62–63`.

The callback comment says state changes are forwarded to the UI thread, but `NotifyEvent()` first writes the plain `ready_` and `lastError_` fields on the callback thread. UI methods read/write those same fields without synchronization. The callback's COM reference count is also a plain `ULONG` incremented/decremented without interlocked operations.

There is a related teardown concern: the callback retains a raw owner pointer, while `ReleaseEngine()` releases interfaces without calling the Media Engine's explicit `Shutdown()` operation or visibly detaching the owner. Callback-after-owner teardown is a lifecycle risk requiring a targeted test; it was not reproduced here. Microsoft documents [Media Engine shutdown](https://learn.microsoft.com/en-us/windows/win32/api/mfmediaengine/nf-mfmediaengine-imfmediaengine-shutdown) as releasing its active resources.

**Fix:** have the callback publish events only, with state transitions on the UI thread. Use atomic COM reference counting, shut down the engine explicitly, and make callback ownership safe through shutdown. Include a load-generation identifier so queued events from an old source cannot update a newer selection. Test closing/changing sources while loading and destroying the preview during callbacks.

### F7 — P2: Journal recovery tries to replace a file it still has open

**Locations:** `src/core/ClipExportService.cpp:520–600`, especially `:522`, `:581–600`; replacement implementation at `:451–501`.

`RecoverPendingWork()` keeps its journal `ifstream` alive throughout the loop that removes completed, abandoned, or already-exported requests. `RemoveClipJournalRequest()` rewrites the journal by renaming the original. On Windows, the still-open standard stream prevents this replacement. Several recovery branches also ignore the false removal result.

**Reproduced:** created a request and three FAIL records, then recovered it. The journal retained all 317 bytes instead of removing the abandoned request. The same stale entry can be encountered repeatedly on future starts.

**Fix:** read and close the input before processing recovery actions. Serialize recovery with journal mutations and avoid re-enqueuing request IDs that are already pending or running in the current process. Report cleanup failures truthfully. Test recovery with completed output, three failures, simultaneous job completion, and repeated monitoring restarts.

### F8 — P2: Custom text-box notifications break chat-blocker edit suppression

**Locations:** `src/app/AppDraw.cpp:737–745`, `:997–1000`; `src/app/AppChatPrivacy.cpp:402–415`; `src/app/main.cpp:1453–1472`.

The custom single-line text box handles `WM_SETTEXT` without emitting `EN_CHANGE`. The aspect-ratio controller sets `chatBlockerIgnoreNextHeightChange` or `chatBlockerIgnoreNextWidthChange` immediately before a programmatic `SetWindowTextW()`, expecting its notification to consume the flag. Because that notification never arrives, the next actual user edit is ignored by the main handler. Its aspect correction, autosave scheduling, and preview refresh are skipped for that event.

**Reproduced:** programmatic text replacement emitted zero change notifications and an aspect update left the ignore-next flag set.

A second mismatch is that `WM_KEYDOWN` returns early for read-only text boxes before navigation/selection handling. A hidden-control probe put the caret at 5, pressed Left, and it remained at 5. The read-only status log consequently lacks expected keyboard selection/navigation.

**Fix:** explicitly define and test the supported edit-control message contract. For aspect updates, prefer a scoped “updating controls” guard that cannot outlive the synchronous update, instead of flags waiting for a future notification. Keep selection/navigation available in read-only controls. These are strong reasons to isolate the text-box implementation from drawing code.

### F9 — P2: Refresh can keep stale recording metadata indefinitely

**Locations:** `src/app/AppRecordings.cpp:362–379`, `:299–321`; reconciliation refresh in `src/app/main.cpp`.

The row cache is keyed by video path and video modification time. A database metadata change does not modify the video, so a later refresh reuses the old row even though it has just fetched updated repository records. This is particularly relevant when reconciliation attaches metadata to a file that was previously displayed without it. The display-equality check also compares participant count rather than participant contents.

**Reproduced:** listed a media fixture, saved its dungeon and keystone metadata to SQLite, then refreshed. The database write succeeded but the new dungeon name did not appear.

**Fix:** separate cached filesystem facts from database-derived row fields. Rebuild metadata fields from the current repository snapshot, or key cache entries by a repository revision as well as media identity. Compare participant content or model revisions when deciding whether to repaint.

### F10 — P2: Persisted metadata does not consistently belong to its recording session

**Locations:** `src/core/RecordingOrchestrator.cpp:287–299`, `:664–665`, `:712–713`, `:830`; `src/core/RunMetadataWriter.cpp:112–115`.

Resetting Mythic tracking does not clear `lastChallengeMapId_` or `lastKeystoneLevel_`. A subsequent manual recording copies those values and can be persisted under the previous dungeon/key. Separately, the saved encoder preset is read from current settings when recording stops, rather than captured at the start. Changing quality during a recording changes its metadata even though the running encoder configuration stays the same. Precise clip export then uses that incorrect quality tier.

**Reproduced:** a manual recording after a +12 retained key level 12. A recording started at High and stopped after changing settings to Low persisted Low.

**Fix:** make an immutable session configuration/identity snapshot at accepted start. Populate Mythic fields only for the appropriate session, and persist capture settings from that snapshot. Keep observed run result separate from stop reason so a manual stop during the post-run window can retain an already-known outcome.

### F11 — P2: Closing Bean can wait indefinitely for a manual clip export

**Locations:** `src/app/AppClips.cpp:278–344`, especially `:338`; `src/app/main.cpp:2007`; `src/app/AppLiveStatus.cpp:19–34`.

The manual clip exporter waits on FFmpeg with `INFINITE`, with no cancellation path. Window destruction synchronously joins the worker. A hung exporter can therefore prevent Bean from completing shutdown. The automatic clip service has a 30-minute process timeout, but drains all queued work at Stop and can also delay exit substantially. Hashing workers have no shutdown checks between files or buffers either.

**Evidence:** source-established wait/join path; no intentionally hung external process was launched.

**Fix:** use one process runner with cancellation and a bounded termination policy for both export paths. Track child processes, make shutdown request cancellation before joining, and leave unfinished durable work recoverable. Add cancellation to hashing between buffers/files. Test exit with a deliberately blocked fake exporter rather than a real hung FFmpeg process.

### F12 — P2: Completed background threads accumulate until application exit

**Locations:** `src/app/AppLiveStatus.cpp:6–34`; `src/app/AppProbeController.cpp:278–297`; `src/app/AppLiveStatusController.cpp:141–151`.

Every worker appends a `std::thread` to the registry. Nothing joins/removes completed threads until shutdown. On Windows, joinable finished threads retain their thread handles. For example, when FFmpeg is absent, the retry path creates a short-lived probe worker about every two seconds, leading to roughly 43,000 retained thread objects/handles over a day. Folder probes and other operations add more. This is retained resource growth, not 43,000 simultaneously executing threads.

**Fix:** use a small reusable executor for probes and background work, or reap completed workers regularly. Keep explicit cancellation/join ownership. A long-running retry test should verify stable worker/handle counts.

### F13 — P2: Reconciliation allows overlapping full-file hash passes

**Locations:** `src/app/AppProbeController.cpp:64–76`, `:204–230`.

The reconciliation-in-flight flag is cleared after posting the relocation result, before the expensive hash-seeding loop completes. Another tab refresh can start another reconciliation while the previous worker is still hashing. Both can snapshot the same missing hashes and reread the same large files; repeated refreshes can multiply the work. Shutdown joins every such worker without cancellation. A hash can also become stale if automatic trimming replaces the file while it is being seeded.

**Evidence:** source-established scheduling window; large-library load was not benchmarked.

**Fix:** separate the quick relocation/result phase from a bounded hash queue with per-file deduplication. Verify file identity, size, and modification time before committing a hash; invalidate hashes after media replacement. Posting a UI result does not need to mark the entire job complete.

### F14 — P2: JSON string decoding corrupts valid Unicode escapes

**Locations:** `src/util/Json.cpp:71–112`, `:115–149`; callers in settings and YouTube integration.

`UnescapeJson()` does not implement `\uXXXX`, surrogate pairs, backspace, or form feed. It strips the backslash and passes the escape letter through. This can corrupt channel names and other strings returned by a server using valid JSON escapes, as well as externally edited settings.

**Reproduced:** reading `{"title":"caf\u00e9"}` returned `cafu00e9`, not UTF-8 `café`.

**Fix:** replace substring-based parsing with a standards-compliant JSON parser, or fully implement and validate the format at this boundary. Add Unicode and nested/escaped-value fixtures; the existing string round-trip tests do not establish JSON compliance.

### F15 — P2: Local “all checks” scripts omit a registered test executable

**Locations:** `scripts/run_all_checks.bat:14`, `scripts/run_unit_tests.bat:10`; `CMakeLists.txt:190–205`.

Both scripts explicitly build four test targets, then invoke CTest, which registers five. Neither builds `bean_app_contract_tests`. On a clean build directory that suite is unavailable; on a previously built directory the script can run a stale executable. CI builds all targets and does not have this omission.

**Fix:** build all test targets through one aggregate CMake target, or include the missing executable in both scripts. Verify the scripts once from a fresh build directory.

## Refactoring plan

### 1. Stabilize behavior before moving it

Fix F1–F6 first, with focused regression tests. Add a fake engine that can block, fail asynchronously, and expose completion events. Introduce explicit session transitions such as Idle, Armed, Starting, Recording, Stopping, and failure completion. Rejected commands should preserve state. Snapshot session settings at start.

Exercise shutdown during Starting: the current window shutdown calls `StopForShutdown()` before `StopMonitoring()` waits for the combat-log worker. A stop can be rejected while start is in progress, and joining that worker afterward can allow the start to complete. Normal object destruction eventually attempts another stop, but shutdown should have one explicit, testable cancellation/drain contract rather than relying on this fallback.

### 2. Extract the widget toolkit from AppDraw.cpp

Use cohesive units, not arbitrary line-count splits:

| Proposed unit | Move together | Application boundary |
| --- | --- | --- |
| `ui/BeanTextBox` | State, clipboard, selection, editing, painting, window procedure | Text/value and change notifications |
| `ui/BeanComboBox` | Popup state, keyboard/mouse interaction, metrics, painting, lifecycle | Items, selection, selection-change callback |
| `ui/BeanScrollBar` | Scroll metrics, hit testing, drag state, painting | A small scroll-model interface |
| `ui/BeanFileList` | Selection, row scrolling, header/action clicks, painting | Read-only rows and typed actions |
| `ui/ThemeResources` | Theme colors, fonts, brushes, pens, resource lifetimes | Theme palette and resource owner |
| `ui/Glyphs` / `ui/Tooltips` | Reusable visual primitives and tooltip behavior | Drawing inputs and bounds |

Start by moving each widget unchanged while preserving its existing public entry points, then narrow the dependencies. A file-list control should consume row data and emit “selection changed,” “sort requested,” or “clip requested,” rather than directly examining all of `AppContext`.

Per-window state can use owned window data/subclass state instead of unrelated global HWND maps and hover globals. Give GDI and COM resources RAII owners as those units move. Preserve message ordering, capture behavior, focus, notifications, keyboard support, and read-only semantics with hidden-window contract tests.

### 3. Split AppContext by ownership, then simplify main.cpp

Keep a small application composition root. Separate application services from per-panel state:

- `ApplicationServices`: orchestrator, repository, settings store, background executor.
- Panel state/controllers: Status, Configuration, Recordings, Clips, YouTube, Chat Privacy, and Keybinds, each owning its controls and model state.
- Shared UI resources: theme, icons, taskbar integration.
- Move palette declarations and control IDs out of the service/model context header.

Do this one panel at a time. Temporary adapters can preserve current signatures. Avoid simply replacing `AppContext*` with a different object containing the same hundreds of fields.

Have `WindowProc` route messages to the appropriate controller and own only top-level window lifecycle. Move configuration pull/push/commit/debounce into its controller. Existing `AppProbeController`, `AppYouTubeController`, and `AppLiveStatusController` provide useful starting points.

### 4. Give recording operations one execution owner

The automatic START path runs on a worker, but the manual start handler directly calls the blocking initialization/start sequence on the UI thread. Timer-driven stops can also wait on OBS while holding the orchestrator lock. `Tick()` using `try_lock` does not make operations it performs nonblocking, and the subsequent `GetState()` can still take that mutex.

Route manual/automatic start, stop, settings application, and backend completion through one recording command executor. UI commands should return promptly with an accepted/rejected result; later events update a read-only status snapshot. Model pending stop/cancel during start explicitly. Avoid calling external callbacks while holding the main orchestration lock.

Retain the existing engine interface, but extend its lifecycle contract to represent asynchronous failure and confirmed finalization. Use typed events instead of parsing strings such as `AUTO-RECORD FAILED` or `Clip created:` to drive UI behavior.

### 5. Unify media jobs and bound background work

The automatic clip service and Clips tab have separate FFmpeg runners, naming, timeout, output-handling, and status paths. Share one media-job service with argument construction, process ownership, cancellation, progress/results, temporary-output validation, and atomic publication. Keep job journaling/recovery as a distinct persistence responsibility.

Export clips to unique temporary paths and publish only successful outputs. Preserve originals and recovery backups until replacement is confirmed. Store media offsets using monotonic elapsed time while recording; wall-clock adjustments should not move the selected segment. Preserve enough durable offset information for recovery after restart.

Use bounded executors and deduplicate hashing/probe jobs. Consider filtering combat-log messages after extracting the event token, without discarding roster information required by the detector. The current processing path copies/sorts participants before and after many ordinary lines even after the roster is complete; profile this under realistic log rates before optimizing it.

### 6. Improve repository and UI refresh costs

`ListRuns()` is a convenience batch API, but internally it first lists paths and then calls the single-row reader for every path. That reader also fetches participants and aliases: approximately `1 + 3N` queries, rather than one joined/batched retrieval. Some UI refresh paths call ListRuns more than once and synchronously enumerate all known folders.

Fetch runs, participants, and aliases in a small fixed number of queries and assemble a snapshot. Build display rows off the UI thread, then publish a versioned result. Keep file-fact caching separate from metadata freshness, as in F9. Validate this with a large synthetic library rather than duplicating small helper tests.

## Suggested change sequence

1. Recording correctness: F1, F2, F3, session snapshots, and shutdown-during-start tests.
2. Thread/lifecycle correctness: F5, F6, cancellable media jobs, worker reaping/deduplication.
3. Persistence/UI correctness: Unicode boundaries, journal recovery, text-box notification contract, metadata invalidation, JSON, test scripts.
4. Mechanical widget extraction, one control family per change; then reduce AppContext and dispatch coupling.
5. OBS internal decomposition into API/runtime, capture/audio, composition, and output-session units once lifecycle tests protect it. Prefer official declarations and an explicit supported-version policy over growing a hand-maintained ABI surface.

No new framework is needed to start this work. The useful first extraction is `BeanTextBox`, because it is large, mostly self-contained, and already has concrete message-contract bugs that provide meaningful tests.

## Existing strengths to preserve

- Recorder interface and mock backend make deterministic recording tests practical.
- Tailer handles partial lines, sharing, truncation, file identities, and rotation explicitly.
- Detector matches event names rather than searching arbitrary log text.
- Settings use serialized writes, temporary replacement, flushing, backups, and DPAPI for refresh tokens.
- Repository writes use prepared statements and transactions.
- Many background results use owned payloads and request identifiers.
- Release dependency downloads have checksum checks, and CI builds the production OBS integration.

The most valuable next step is a small correctness patch series backed by failure-path tests, followed by incremental extraction. File size is a useful signal here; ownership and transition rules are the work that will make Bean easier to trust and change.
