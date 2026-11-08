#pragma once

namespace bean::core {

enum class RecordingEvent { Started, Stopped, AutoStartFailed, BackendFailed, ClipCreated, MediaChanged };

enum class OrchestratorState {
    Idle,
    Armed,
    Starting,
    Stopping,
    Recording
};

enum class RecordingStartReason {
    Manual,
    MythicStart
};

enum class RecordingStopReason {
    Manual,
    Shutdown,
    CombatLogIdleTimeout,
    MythicSuccess,
    MythicFailure,
    MythicRestart,
    BackendFailure
};

} // namespace bean::core
