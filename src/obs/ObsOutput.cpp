#include "obs/ObsApi.h"
namespace bean::obs
{
using namespace detail;
bool LibObsRecorderEngine::StartOutputWithEncoders(const std::filesystem::path &outputPath,
                                                   const std::string &audioDebug, const std::string &micDebug,
                                                   const std::string &blockerDebug, std::string &error)
{
    error.clear();
    const bool useMp4 = (config_.containerFormat == "mp4");
    auto prepareOutput = [&]() -> bool {
        auto *outputSettings = api_->obs_data_create();
        if (!outputSettings)
        {
            error = "Failed to allocate output settings.";
            return false;
        }
        const auto outputPathUtf8 = ToUtf8(outputPath);
        api_->obs_data_set_string(outputSettings, "path", outputPathUtf8.c_str());
        api_->obs_data_set_string(outputSettings, "format_name", useMp4 ? "mp4" : "matroska");
        output_ = api_->obs_output_create("ffmpeg_muxer", "BeanRecordingOutput", outputSettings, nullptr);
        api_->obs_data_release(outputSettings);
        if (!output_)
        {
            error = "Failed to create ffmpeg_muxer output. Ensure obs-ffmpeg plugin is available.";
            const auto logSnippet = GetRecentObsLogSnippet();
            if (!logSnippet.empty())
            {
                error += " OBS: " + logSnippet;
            }
            return false;
        }

        if (!outputStoppedEvent_)
            outputStoppedEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!outputStoppedEvent_)
        {
            error = "Unable to create OBS completion event.";
            return false;
        }
        ResetEvent(outputStoppedEvent_);
        outputStopCode_.store((std::numeric_limits<int>::min)());
        api_->signal_handler_connect(api_->obs_output_get_signal_handler(output_), "stop", OutputStopped, this);
        return true;
    };
    const auto candidates = BuildVideoEncoderCandidates(config_.videoEncoder);
    std::string attemptedEncoders;
    std::string encoderFailures;

    auto *audioEncSettings = api_->obs_data_create();
    if (!audioEncSettings)
    {
        error = "Failed to allocate audio encoder settings.";
        return false;
    }
    api_->obs_data_set_int(audioEncSettings, "bitrate", 160);
    audioEncoder_ = api_->obs_audio_encoder_create("ffmpeg_aac", "BeanAudioEncoder", audioEncSettings, 0, nullptr);
    api_->obs_data_release(audioEncSettings);
    if (!audioEncoder_)
    {
        error = "Failed to create ffmpeg_aac audio encoder.";
        const auto logSnippet = GetRecentObsLogSnippet();
        if (!logSnippet.empty())
        {
            error += " OBS: " + logSnippet;
        }
        return false;
    }

    api_->obs_encoder_set_audio(audioEncoder_, api_->obs_get_audio());
    for (const char *encoderIdRaw : candidates)
    {
        if (!encoderIdRaw)
        {
            continue;
        }
        const std::string encoderId = encoderIdRaw;
        const bool supportsQualityTarget = SupportsQualityTarget(encoderId);
        const int attemptCount = supportsQualityTarget ? 2 : 1;
        for (int attemptIndex = 0; attemptIndex < attemptCount; ++attemptIndex)
        {
            const bool useCbrFallback = supportsQualityTarget && attemptIndex == 1;
            if (!attemptedEncoders.empty())
            {
                attemptedEncoders += ", ";
            }
            attemptedEncoders += encoderId + (useCbrFallback ? " (cbr fallback)" : " (quality target)");

            if (videoEncoder_)
            {
                api_->obs_encoder_release(videoEncoder_);
                videoEncoder_ = nullptr;
            }

            auto *videoSettings = api_->obs_data_create();
            if (!videoSettings)
            {
                error = "Failed to allocate video encoder settings.";
                return false;
            }
            ApplyVideoEncoderSettings(videoSettings, encoderId, config_, useCbrFallback, api_->obs_data_set_int,
                                      api_->obs_data_set_string);
            videoEncoder_ =
                api_->obs_video_encoder_create(encoderId.c_str(), "BeanVideoEncoder", videoSettings, nullptr);
            api_->obs_data_release(videoSettings);

            if (!videoEncoder_)
            {
                if (!encoderFailures.empty())
                {
                    encoderFailures += " | ";
                }
                encoderFailures +=
                    encoderId + (useCbrFallback ? " (cbr fallback)" : " (quality target)") + ": create failed";
                continue;
            }

            if (output_)
            {
                api_->signal_handler_disconnect(api_->obs_output_get_signal_handler(output_), "stop", OutputStopped,
                                                this);
                api_->obs_output_release(output_);
                output_ = nullptr;
            }
            if (!prepareOutput())
                return false;
            api_->obs_output_set_audio_encoder(output_, audioEncoder_, 0);
            api_->obs_encoder_set_video(videoEncoder_, api_->obs_get_video());
            api_->obs_output_set_video_encoder(output_, videoEncoder_);
            if (api_->obs_output_start(output_))
            {
                recording_ = true;
                lastStartDiagnostics_ = "audio=" + audioDebug + ", microphone=" + micDebug +
                                        ", container=" + config_.containerFormat + ", blocker=" + blockerDebug;
                return true;
            }

            // A failed start can still leave the output half-armed; stop it
            // before swapping the encoder or the next attempt inherits it.
            api_->obs_output_stop(output_);

            std::string attemptError;
            if (api_->obs_output_get_last_error)
            {
                const char *outputError = api_->obs_output_get_last_error(output_);
                if (outputError && *outputError)
                {
                    attemptError = outputError;
                }
            }
            if (attemptError.empty())
            {
                attemptError = GetLastObsLogLine();
            }
            if (attemptError.empty())
            {
                attemptError = "start failed";
            }
            if (!encoderFailures.empty())
            {
                encoderFailures += " | ";
            }
            encoderFailures +=
                encoderId + (useCbrFallback ? " (cbr fallback)" : " (quality target)") + ": " + attemptError;
        }
    }

    error = "OBS failed to start output with encoder(s): " + attemptedEncoders + ".";
    if (!encoderFailures.empty())
    {
        error += " Attempts: " + encoderFailures + ".";
    }
    const auto logSnippet = GetRecentObsLogSnippet();
    if (!logSnippet.empty())
    {
        error += " OBS: " + logSnippet;
    }
    return false;
}

bool LibObsRecorderEngine::WaitForOutputStop(std::string &error)
{
    api_->obs_output_stop(output_);
    auto stopped = WaitForSingleObject(outputStoppedEvent_, 10000);
    bool forced = false;
    if (stopped != WAIT_OBJECT_0)
    {
        forced = true;
        api_->obs_output_force_stop(output_);
        stopped = WaitForSingleObject(outputStoppedEvent_, 5000);
    }
    if (stopped != WAIT_OBJECT_0)
    {
        error = "OBS has not confirmed that recording stopped.";
        return false;
    }
    if (forced)
        outputStopCode_ = ERROR_TIMEOUT;
    if (outputStopCode_.load() != 0)
    {
        const char *message = api_->obs_output_get_last_error(output_);
        error = message && *message ? message : "OBS reported an error while stopping.";
        return false;
    }
    return true;
}

bool LibObsRecorderEngine::StopRecording(std::string &error)
{
    std::scoped_lock lock(mutex_);
    error.clear();

    if (!recording_)
    {
        error = "libobs recorder is not currently recording.";
        return false;
    }

    if (output_ && !WaitForOutputStop(error))
        return false;
    api_->obs_set_output_source(0, nullptr);
    ReleaseObsObjects();
    recording_ = false;
    return true;
}

void LibObsRecorderEngine::OutputStopped(void *owner, void *calldata)
{
    auto *engine = static_cast<LibObsRecorderEngine *>(owner);
    long long code = 0;
    engine->api_->calldata_get_data(calldata, "code", &code, sizeof(code));
    engine->outputStopCode_.store(static_cast<int>(code), std::memory_order_release);
    if (engine->outputStoppedEvent_)
        SetEvent(engine->outputStoppedEvent_);
}

std::optional<RecorderEvent> LibObsRecorderEngine::PollEvent()
{
    std::scoped_lock lock(mutex_);
    const int code = outputStopCode_.exchange((std::numeric_limits<int>::min)(), std::memory_order_acq_rel);
    if (code == (std::numeric_limits<int>::min)() || !recording_)
        return std::nullopt;
    RecorderEvent event{code, "OBS output stopped unexpectedly (code " + std::to_string(code) + ")."};
    if (output_)
    {
        const char *message = api_->obs_output_get_last_error(output_);
        if (message && *message)
            event.error = message;
    }
    if (code == ERROR_TIMEOUT)
        event.error = "OBS did not finish stopping in time; recording was force-stopped.";
    recording_ = false;
    api_->obs_set_output_source(0, nullptr);
    ReleaseObsObjects();
    return event;
}

bool LibObsRecorderEngine::IsRecording() const
{
    // Lock-free so the UI timer never stalls behind OBS setup. The warmup sleep
    // no longer holds mutex_, but encoder creation can still take noticeable time.
    return recording_.load(std::memory_order_acquire);
}

std::string LibObsRecorderEngine::GetLastStartDiagnostics() const
{
    std::scoped_lock lock(mutex_);
    return lastStartDiagnostics_;
}

void LibObsRecorderEngine::ReleaseObsObjects()
{
    if (!api_)
    {
        return;
    }

    if (output_)
    {
        api_->signal_handler_disconnect(api_->obs_output_get_signal_handler(output_), "stop", OutputStopped, this);
        api_->obs_output_release(output_);
        output_ = nullptr;
    }
    if (videoEncoder_)
    {
        api_->obs_encoder_release(videoEncoder_);
        videoEncoder_ = nullptr;
    }
    if (audioEncoder_)
    {
        api_->obs_encoder_release(audioEncoder_);
        audioEncoder_ = nullptr;
    }
    if (gameCaptureSource_)
    {
        api_->obs_source_release(gameCaptureSource_);
        gameCaptureSource_ = nullptr;
    }
    if (chatBlockerSource_)
    {
        api_->obs_source_release(chatBlockerSource_);
        chatBlockerSource_ = nullptr;
    }
    if (desktopAudioSource_)
    {
        api_->obs_source_release(desktopAudioSource_);
        desktopAudioSource_ = nullptr;
    }
    if (discordAudioSource_)
    {
        api_->obs_source_release(discordAudioSource_);
        discordAudioSource_ = nullptr;
    }
    if (microphoneAudioSource_)
    {
        api_->obs_source_release(microphoneAudioSource_);
        microphoneAudioSource_ = nullptr;
    }
    if (scene_)
    {
        api_->obs_scene_release(scene_);
        scene_ = nullptr;
    }
}

} // namespace bean::obs
