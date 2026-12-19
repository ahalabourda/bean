# Audit implementation — 2026-11-03

This implements the correctness fixes and staged refactoring from [the audit](code-audit-2026-11-03.md), which described revision `b979b1f`. Changes are in the working tree; no release has been published.

## Recording and shutdown

- Rejected manual starts and failed stops preserve the active run (F1).
- A newly created combat log starts at offset zero; an existing log resumes the offset captured at monitoring startup (F2).
- OBS output stop/error signals become backend events, with failure metadata and UI updates (F3). Encoder fallbacks use fresh outputs so an old attempt cannot report failure for a new one. A finished recording waits for the stop signal; timeout and stop-time errors propagate as failures. Failure cleanup also preserves a new dungeon start arriving during the previous session's failure.
- A recording executor owns backend operations. The UI submits starts, stops, settings, ticks, and clip requests asynchronously and reads atomic state snapshots. Synchronous entry points remain available for tests and shutdown.
- Starting and Stopping are explicit states. A stop during startup is retained and completed; shutdown closes admission to later starts. Log work is processed in batches so controls cannot starve behind a combat-log backlog.
- Capture settings, dungeon identity, and known run outcome belong to the recording session (F10).
- UI behavior uses typed recording events rather than matching human-readable status text.

## Persistence and media work

- Paths remain native UTF-16 during filesystem and Windows operations, with explicit UTF-8 at persistence/API boundaries (F4). Database schema v5 transactionally converts legacy ANSI path rows using the current Windows code page; settings/journal readers accept those legacy paths as well.
- Clip jobs retain the journal that admitted them. Path access uses consistent locking, recovery closes the reader before replacing the journal, and active request IDs prevent duplicate recovery (F5, F7).
- Both export paths and executable probes share `ProcessRunner`, which owns the child process, pipe, job object, cancellation, time limit, and bounded output capture (F11). Successful media is published from temporary files; failed exports preserve existing output.
- Automatic clip offsets use elapsed monotonic time, including the durable request timestamp representation, so wall-clock changes do not shift the requested segment.
- The app worker registry is a fixed four-thread executor with bounded admission instead of retaining every completed thread (F12).
- Reconciliation stays in flight through hash seeding, hashes check file facts before publication, hashing checks cancellation, and media replacement invalidates content hashes (F13).
- JSON readers handle Unicode escapes/surrogate pairs, reject invalid escapes and incorrect scalar types, and identify keys through complete string tokens (F14). They retain field-level tolerance for hand-edited legacy configurations; this is not a general JSON DOM API.

## UI ownership and decomposition

- `app/ui/BeanTextBox`: text, selection, clipboard, read-only navigation, painting, and per-window state. Programmatic changes emit the expected notification; aspect updates use a synchronous suppression guard (F8).
- `app/ui/BeanComboBox`: native item storage, popup interaction, selection, type-ahead, painting, and configurable popup rows. Application control IDs stay in the application configuration policy.
- `app/ui/BeanFileList`: row rendering, selection, scrolling, keyboard/mouse input, and typed actions. `AppFileLists` adapts panel models and preserves synchronous source-window notifications.
- `app/ui/ThemeResources`, `app/ui/Glyphs`, and `AppTooltips`: resource lifetime, reusable glyphs, and contextual tooltips. The unused legacy scrollbar implementation was removed; active scroll behavior stays with its control family.
- `app/state/*`: shared services and separate configuration, recording-library, clips, YouTube, chat-privacy, and keybind state owners.
- `AppCommandController`, `AppConfigurationController`, `AppUpdateController`, and `AppResultsController`: commands, settings, update results, and background message handling extracted from the main window.
- Preview callbacks post immutable event/generation pairs. UI state changes on the UI thread, reference counts are atomic, old source events are ignored, and Media Foundation is explicitly shut down before releasing the owning apartment (F6).

Media-library queries and filesystem enumeration produce immutable background snapshots for Recordings, YouTube, and Clips. Database-derived display fields refresh independently of media modification times (F9). Repository listing uses three batch queries for runs, participants, and aliases.

OBS implementation is divided into the small `LibObsRecorderEngine` facade, runtime loading/configuration, capture/composition, output lifecycle, and shared internals/API declarations. Runtime exports are checked individually at load time. The application still uses the separately installed OBS distribution; the compatibility policy is documented in [the integration notes](libobs-integration.md).

The original large files changed as follows (physical lines; supporting modules contain the extracted implementations):

| File | Before | After |
| --- | ---: | ---: |
| `AppDraw.cpp` | 5,196 | 1,080 |
| `main.cpp` | 2,050 | 839 |
| `AppContext.h` | 955 | 250 |
| `LibObsRecorderEngine.cpp` | 2,008 | 153 |

## Validation

The original five test suites and the new regression suite have passed during implementation. `run_all_checks.bat` and `run_unit_tests.bat` explicitly build all six test executables, including contract and regression tests (F15).

Regression coverage includes rejected recording commands, initial/new logs, pending start cancellation, terminal shutdown, backend failure during ticks, manual stops, and dungeon restarts, capture snapshots, Unicode profile/path persistence, legacy database migration, journal cleanup, preview generations, text-box behavior, dropdown keyboard selection, file-list message identity, metadata refresh, JSON decoding, process cancellation, and bounded worker draining.

Final validation on Windows/MSVC 19.44:

- `scripts/run_all_checks.bat`: Debug build succeeded; all six CTest suites passed (7.00 seconds). The updated script was also verified from a fresh build directory during this work.
- `cmake --build build --config Release --parallel 4`: succeeded.
- `ctest --test-dir build -C Release --output-on-failure`: all six suites passed (6.91 seconds).
- No compiler warnings were reported in either final build. `git diff --check` passed.
- Local output logs: `build-audit/final-debug-checks.txt`, `build-audit/final-release-build.txt`, and `build-audit/final-release-tests.txt` (ignored build artifacts).

OBS and FFmpeg are absent from this environment, so live WoW capture, actual hardware encoders/audio devices, Media Foundation playback, real exports, OAuth/upload, and Velopack installation still require the [manual smoke checks](../tests/AppManualSmokeChecklist.md). Large-library and realistic combat-log performance should also be measured on the target installation; the tests establish functional contracts rather than gameplay performance.
