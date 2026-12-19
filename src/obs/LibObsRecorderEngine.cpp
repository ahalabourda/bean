#include "obs/ObsApi.h"
namespace bean::obs
{
using namespace detail;
int ResolveConstantQualityValueForPreset(const std::string &encoderPreset)
{
    RecordingConfig config;
    config.encoderPreset = encoderPreset;
    return ResolveConstantQualityValue(config);
}

int ResolveEstimatedVideoBitrateKbps(const RecordingConfig &config)
{
    return ResolveFallbackBitrateKbps(config);
}

LibObsRecorderEngine::~LibObsRecorderEngine()
{
    Shutdown();
    if (outputStoppedEvent_)
        CloseHandle(outputStoppedEvent_);
}

void LibObsRecorderEngine::Shutdown()
{
    std::scoped_lock lock(mutex_);
    if (recording_ && output_ && api_)
    {
        std::string error;
        WaitForOutputStop(error);
    }
    if (api_)
    {
        api_->obs_set_output_source(0, nullptr);
    }
    ReleaseObsObjects();
    ShutdownObsCore();
}

bool LibObsRecorderEngine::Initialize(const RecordingConfig &config, std::string &error)
{
    std::scoped_lock lock(mutex_);
    config_ = config;
    lastStartDiagnostics_.clear();
    error.clear();

    std::error_code ec;
    std::filesystem::create_directories(config_.outputDirectory, ec);
    if (ec)
    {
        initialized_ = false;
        error = "Failed to create output directory: " + ec.message();
        return false;
    }

    std::filesystem::path root;
    if (!ResolveObsInstallRoot(root))
    {
        initialized_ = false;
        error = "Could not locate OBS installation. Set BEAN_OBS_ROOT or install OBS to <drive>:\\Program "
                "Files\\obs-studio.";
        return false;
    }

    const auto desiredBin = root / "bin" / "64bit";
    if (!obsModule_ || desiredBin != obsBinDir_)
    {
        ReleaseObsObjects();
        ShutdownObsCore();
        if (!LoadObsApi(desiredBin, error))
        {
            initialized_ = false;
            return false;
        }
    }

    if (!InitializeObsCore(root, error))
    {
        initialized_ = false;
        return false;
    }

    initialized_ = true;
    return true;
}

bool LibObsRecorderEngine::StartRecording(const std::string &fileStem, std::string &error)
{
    std::unique_lock lock(mutex_);
    error.clear();
    lastStartDiagnostics_.clear();
    ClearLastObsLogLine();

    if (!initialized_)
    {
        error = "libobs recorder is not initialized.";
        return false;
    }
    if (recording_)
    {
        error = "libobs recorder is already recording.";
        return false;
    }

    ReleaseObsObjects();

    // Everything created below is torn down automatically unless the output
    // actually starts. Individual failure paths only need to set `error`.
    ScopeGuard cleanup([this] { ReleaseObsObjects(); });

    std::string audioSourceDebug;
    std::string micSourceDebug;
    std::string blockerDebug;
    if (!SetupGameCaptureSource(error) || !SetupAudioSources(audioSourceDebug, error) ||
        !SetupMicrophoneSource(micSourceDebug, error) || !SetupSceneAndChatBlocker(blockerDebug, error))
    {
        return false;
    }

    void *sceneSource = api_->obs_scene_get_source(scene_);
    if (!sceneSource)
    {
        error = "Failed to get source from scene.";
        return false;
    }
    api_->obs_set_output_source(0, sceneSource);

    // Game capture needs a moment to attach. Holding mutex_ across this sleep
    // blocked StopRecording, diagnostics, and live mic filter updates for 1.5s.
    lock.unlock();
    std::this_thread::sleep_for(kGameCaptureWarmupDelay);
    lock.lock();
    if (!initialized_)
    {
        error = "Recorder was shut down during game-capture warmup.";
        return false;
    }
    if (recording_)
    {
        error = "Recording was started by another caller during warmup.";
        return false;
    }

    const auto outputPath = bean::core::BuildRecordingPath(config_.outputDirectory, fileStem, config_.containerFormat);
    if (!StartOutputWithEncoders(outputPath, audioSourceDebug, micSourceDebug, blockerDebug, error))
    {
        return false;
    }
    cleanup.Dismiss();
    return true;
}

} // namespace bean::obs
