#include "obs/ObsApi.h"
namespace bean::obs
{
using namespace detail;
bool LibObsRecorderEngine::SetupGameCaptureSource(std::string &error)
{
    AudioCaptureBinding wowWindowBinding;
    if (!DetectWowAudioCaptureBinding(wowWindowBinding))
    {
        error = "No World of Warcraft window was detected for game capture.";
        return false;
    }
    const std::string wowWindowSelector = BuildObsWasapiProcessWindowSetting(
        wowWindowBinding, config_.captureWindowTitle.empty() ? "World of Warcraft" : config_.captureWindowTitle,
        "GxWindowClass", "wow.exe");

    auto *gameSettings = api_->obs_data_create();
    if (!gameSettings)
    {
        error = "Failed to create game capture settings.";
        return false;
    }
    api_->obs_data_set_string(gameSettings, "capture_mode", "window");
    api_->obs_data_set_bool(gameSettings, "capture_cursor", false);
    api_->obs_data_set_string(gameSettings, "window", wowWindowSelector.c_str());

    gameCaptureSource_ = api_->obs_source_create("game_capture", "BeanGameCapture", gameSettings, nullptr);
    api_->obs_data_release(gameSettings);
    if (!gameCaptureSource_)
    {
        error = "Failed to create game capture source. Ensure win-capture plugin is available.";
        return false;
    }
    // Stash the WoW binding on the desktop-audio placeholder path via a
    // thread-local is awkward; SetupAudioSources re-detects WoW. Acceptable:
    // detection is cheap relative to OBS setup.
    return true;
}

bool LibObsRecorderEngine::SetupAudioSources(std::string &audioDebug, std::string &error)
{
    audioDebug.clear();
    const auto createProcessAudioSource =
        [&](const AudioCaptureBinding &binding, const char *sourceName, void *&outSource, std::string &createError,
            const std::string &fallbackTitle, const std::string &fallbackClass, const std::string &fallbackExeName) {
            auto *audioSettings = api_->obs_data_create();
            if (!audioSettings)
            {
                createError = "Failed to create process audio settings.";
                return false;
            }
            const std::string windowSetting =
                BuildObsWasapiProcessWindowSetting(binding, fallbackTitle, fallbackClass, fallbackExeName);
            api_->obs_data_set_string(audioSettings, "window", windowSetting.c_str());
            api_->obs_data_set_int(audioSettings, "priority", 2);
            api_->obs_data_set_bool(audioSettings, "exclude", false);
            outSource = api_->obs_source_create("wasapi_process_output_capture", sourceName, audioSettings, nullptr);
            api_->obs_data_release(audioSettings);
            if (!outSource)
            {
                createError = "Failed to create process audio capture source.";
                return false;
            }
            return true;
        };

    AudioCaptureBinding wowWindowBinding;
    if (config_.audioCaptureScope == RecordingConfig::AudioCaptureScope::WowOnly ||
        config_.audioCaptureScope == RecordingConfig::AudioCaptureScope::WowAndDiscord)
    {
        if (!DetectWowAudioCaptureBinding(wowWindowBinding))
        {
            error = "No World of Warcraft window was detected for game capture.";
            return false;
        }
        const std::string wowWindowSelector =
            BuildObsWasapiProcessWindowSetting(wowWindowBinding, "World of Warcraft", "GxWindowClass", "wow.exe");
        std::string sourceError;
        if (!createProcessAudioSource(wowWindowBinding, "BeanWowAudio", desktopAudioSource_, sourceError,
                                      "World of Warcraft", "GxWindowClass", "wow.exe"))
        {
            error = "Failed to create WoW-only audio capture source. Verify OBS supports Application Audio Capture and "
                    "try updating OBS.";
            if (!sourceError.empty())
            {
                error += " Internal: " + sourceError;
            }
            const auto logSnippet = GetRecentObsLogSnippet();
            if (!logSnippet.empty())
            {
                error += " OBS: " + logSnippet;
            }
            return false;
        }
        std::ostringstream os;
        os << "WoW process capture (pid=" << wowWindowBinding.processId;
        if (!wowWindowBinding.executablePath.empty())
        {
            os << ", exe='" << wowWindowBinding.executablePath << "'";
        }
        if (!wowWindowBinding.windowClass.empty())
        {
            os << ", class='" << wowWindowBinding.windowClass << "'";
        }
        if (!wowWindowBinding.windowTitle.empty())
        {
            os << ", title='" << wowWindowBinding.windowTitle << "'";
        }
        os << ", windowSelector='" << wowWindowSelector << "'";
        os << ")";
        if (config_.audioCaptureScope == RecordingConfig::AudioCaptureScope::WowAndDiscord)
        {
            AudioCaptureBinding discordBinding;
            if (!DetectDiscordAudioCaptureBinding(discordBinding))
            {
                error = "WoW + Discord audio capture is enabled, but Discord was not detected. Start Discord and try "
                        "again.";
                return false;
            }
            std::string discordSourceError;
            if (!createProcessAudioSource(discordBinding, "BeanDiscordAudio", discordAudioSource_, discordSourceError,
                                          "Discord", "Chrome_WidgetWin_1", "discord.exe"))
            {
                error = "Failed to create Discord process audio capture source. Verify OBS supports Application Audio "
                        "Capture and try updating OBS.";
                if (!discordSourceError.empty())
                {
                    error += " Internal: " + discordSourceError;
                }
                const auto logSnippet = GetRecentObsLogSnippet();
                if (!logSnippet.empty())
                {
                    error += " OBS: " + logSnippet;
                }
                return false;
            }
            os << " + Discord process capture (pid=" << discordBinding.processId;
            if (!discordBinding.executablePath.empty())
            {
                os << ", exe='" << discordBinding.executablePath << "'";
            }
            if (!discordBinding.windowClass.empty())
            {
                os << ", class='" << discordBinding.windowClass << "'";
            }
            if (!discordBinding.windowTitle.empty())
            {
                os << ", title='" << discordBinding.windowTitle << "'";
            }
            const std::string discordWindowSelector =
                BuildObsWasapiProcessWindowSetting(discordBinding, "Discord", "Chrome_WidgetWin_1", "discord.exe");
            os << ", windowSelector='" << discordWindowSelector << "'";
            os << ")";
        }
        audioDebug = os.str();
        return true;
    }

    auto *audioSettings = api_->obs_data_create();
    if (!audioSettings)
    {
        error = "Failed to create desktop audio settings.";
        return false;
    }
    api_->obs_data_set_string(audioSettings, "device_id", "default");
    desktopAudioSource_ = api_->obs_source_create("wasapi_output_capture", "BeanDesktopAudio", audioSettings, nullptr);
    api_->obs_data_release(audioSettings);
    if (!desktopAudioSource_)
    {
        error = "Failed to create desktop audio capture source.";
        const auto logSnippet = GetRecentObsLogSnippet();
        if (!logSnippet.empty())
        {
            error += " OBS: " + logSnippet;
        }
        return false;
    }
    audioDebug = "Desktop output capture (device='default')";
    return true;
}

bool LibObsRecorderEngine::SetupMicrophoneSource(std::string &micDebug, std::string &error)
{
    micDebug = "disabled";
    if (!config_.captureMicrophone)
    {
        return true;
    }
    auto *micSettings = api_->obs_data_create();
    if (!micSettings)
    {
        error = "Failed to create microphone settings.";
        return false;
    }
    const std::string microphoneDeviceId = config_.microphoneDeviceId.empty() ? "default" : config_.microphoneDeviceId;
    api_->obs_data_set_string(micSettings, "device_id", microphoneDeviceId.c_str());
    microphoneAudioSource_ = api_->obs_source_create("wasapi_input_capture", "BeanMicrophone", micSettings, nullptr);
    api_->obs_data_release(micSettings);
    if (!microphoneAudioSource_)
    {
        error = "Failed to create microphone audio source.";
        const auto logSnippet = GetRecentObsLogSnippet();
        if (!logSnippet.empty())
        {
            error += " OBS: " + logSnippet;
        }
        return false;
    }
    micDebug = "enabled (device='" + microphoneDeviceId + "')";
    if (config_.microphoneNoiseSuppression)
    {
        std::string filterError;
        if (ApplyMicrophoneNoiseSuppressionFilter(true, filterError))
        {
            micDebug += ", noise-suppression=enabled";
        }
        else
        {
            micDebug += ", noise-suppression=unavailable (" + filterError + ")";
        }
    }
    else
    {
        micDebug += ", noise-suppression=disabled";
    }
    return true;
}

bool LibObsRecorderEngine::SetupSceneAndChatBlocker(std::string &blockerDebug, std::string &error)
{
    blockerDebug = "disabled";
    void *blockerItem = nullptr;

    scene_ = api_->obs_scene_create("BeanScene");
    if (!scene_)
    {
        error = "Failed to create OBS scene.";
        return false;
    }
    if (!api_->obs_scene_add(scene_, gameCaptureSource_))
    {
        error = "Failed to insert game capture source into OBS scene.";
        return false;
    }
    if (config_.chatBlockerEnabled && config_.chatBlockerWidth > 0 && config_.chatBlockerHeight > 0)
    {
        auto *blockerSettings = api_->obs_data_create();
        if (!blockerSettings)
        {
            error = "Failed to create chat blocker settings.";
            return false;
        }
        std::filesystem::path blockerImagePath;
        int sourceImageWidth = kBlockerImageSizePx;
        int sourceImageHeight = kBlockerImageSizePx;
        if (config_.chatBlockerUseCustomImage)
        {
            blockerImagePath = config_.chatBlockerCustomImagePath;
            sourceImageWidth = (std::max)(1, config_.chatBlockerCustomImageSourceWidth);
            sourceImageHeight = (std::max)(1, config_.chatBlockerCustomImageSourceHeight);
            std::error_code customImageEc;
            if (blockerImagePath.empty() || !std::filesystem::exists(blockerImagePath, customImageEc) || customImageEc)
            {
                api_->obs_data_release(blockerSettings);
                error = "Custom chat blocker image is missing. Pick a new image in Chat Privacy settings.";
                return false;
            }
        }
        else
        {
            std::string blockerImageError;
            blockerImagePath = std::filesystem::temp_directory_path() / "bean-chat-blocker.png";
            if (!EnsureBlackPng(blockerImagePath, blockerImageError))
            {
                api_->obs_data_release(blockerSettings);
                error = blockerImageError.empty() ? "Failed to create blocker image file." : blockerImageError;
                return false;
            }
        }
        const std::string blockerImagePathUtf8 = ToUtf8(blockerImagePath);
        api_->obs_data_set_string(blockerSettings, "file", blockerImagePathUtf8.c_str());
        api_->obs_data_set_bool(blockerSettings, "unload", false);
        chatBlockerSource_ = api_->obs_source_create("image_source", "BeanChatBlocker", blockerSettings, nullptr);
        const std::string blockerSourceId = "image_source";
        api_->obs_data_release(blockerSettings);
        if (!chatBlockerSource_)
        {
            error = "Failed to create chat blocker image source.";
            return false;
        }
        blockerItem = api_->obs_scene_add(scene_, chatBlockerSource_);
        if (!blockerItem)
        {
            error = "Failed to insert chat blocker source into OBS scene.";
            return false;
        }
        if (blockerItem && api_->obs_sceneitem_set_pos)
        {
            const auto blockerPos = ResolveChatBlockerPosition(config_, videoWidth_, videoHeight_);
            api_->obs_sceneitem_set_pos(blockerItem, &blockerPos);
        }
        if (blockerItem && api_->obs_sceneitem_set_scale)
        {
            const obs_vec2 blockerScale{
                static_cast<float>(config_.chatBlockerWidth) / static_cast<float>((std::max)(1, sourceImageWidth)),
                static_cast<float>(config_.chatBlockerHeight) / static_cast<float>((std::max)(1, sourceImageHeight))};
            api_->obs_sceneitem_set_scale(blockerItem, &blockerScale);
        }
        if (blockerItem && api_->obs_sceneitem_set_visible)
        {
            api_->obs_sceneitem_set_visible(blockerItem, true);
        }
        std::ostringstream blockerOs;
        blockerOs << "enabled(" << blockerSourceId << ", " << config_.chatBlockerWidth << "x"
                  << config_.chatBlockerHeight << ", mode=" << (config_.chatBlockerUseCustomImage ? "custom" : "blank")
                  << ", anchor=";
        switch (config_.chatBlockerAnchor)
        {
        case RecordingConfig::ChatBlockerAnchor::BottomRight:
            blockerOs << "bottom-right";
            break;
        case RecordingConfig::ChatBlockerAnchor::TopLeft:
            blockerOs << "top-left";
            break;
        case RecordingConfig::ChatBlockerAnchor::TopRight:
            blockerOs << "top-right";
            break;
        case RecordingConfig::ChatBlockerAnchor::BottomLeft:
        default:
            blockerOs << "bottom-left";
            break;
        }
        blockerOs << ", item=" << (blockerItem ? "ok" : "null") << ")";
        blockerDebug = blockerOs.str();
    }
    else if (!config_.chatBlockerEnabled)
    {
        blockerDebug = "disabled(toggle)";
    }
    else
    {
        blockerDebug = "disabled(size<=0)";
    }
    if (desktopAudioSource_)
    {
        api_->obs_scene_add(scene_, desktopAudioSource_);
    }
    if (discordAudioSource_)
    {
        api_->obs_scene_add(scene_, discordAudioSource_);
    }
    if (microphoneAudioSource_)
    {
        api_->obs_scene_add(scene_, microphoneAudioSource_);
    }
    if (blockerItem && api_->obs_sceneitem_set_order)
    {
        api_->obs_sceneitem_set_order(blockerItem, kObsOrderMoveTop);
    }
    return true;
}

bool LibObsRecorderEngine::SetMicrophoneNoiseSuppressionEnabled(bool enabled, std::string &error)
{
    std::scoped_lock lock(mutex_);
    error.clear();
    config_.microphoneNoiseSuppression = enabled;

    if (!recording_)
    {
        return true;
    }
    if (!microphoneAudioSource_)
    {
        error = "No active microphone source is available for live filter updates.";
        return false;
    }
    return ApplyMicrophoneNoiseSuppressionFilter(enabled, error);
}

bool LibObsRecorderEngine::ApplyMicrophoneNoiseSuppressionFilter(bool enabled, std::string &error)
{
    error.clear();
    if (!api_)
    {
        error = "OBS API is unavailable.";
        return false;
    }
    if (!microphoneAudioSource_)
    {
        if (enabled)
        {
            error = "Microphone source is unavailable.";
            return false;
        }
        return true;
    }
    if (!api_->obs_source_get_filter_by_name || !api_->obs_source_filter_add || !api_->obs_source_filter_remove)
    {
        if (enabled)
        {
            error = "This OBS installation does not expose source-filter controls.";
            return false;
        }
        return true;
    }

    void *existingFilter = api_->obs_source_get_filter_by_name(microphoneAudioSource_, kMicrophoneNoiseFilterName);
    if (!enabled)
    {
        if (existingFilter)
        {
            api_->obs_source_filter_remove(microphoneAudioSource_, existingFilter);
            api_->obs_source_release(existingFilter);
        }
        return true;
    }

    auto *filterSettings = api_->obs_data_create();
    if (!filterSettings)
    {
        if (existingFilter)
        {
            api_->obs_source_release(existingFilter);
        }
        error = "Failed to create noise suppression filter settings.";
        return false;
    }
    // Prefer RNNoise when available; OBS falls back to the plugin default if unsupported.
    api_->obs_data_set_string(filterSettings, "method", "rnnoise");

    if (existingFilter)
    {
        if (api_->obs_source_update)
        {
            api_->obs_source_update(existingFilter, filterSettings);
        }
        api_->obs_data_release(filterSettings);
        api_->obs_source_release(existingFilter);
        return true;
    }

    void *filterSource =
        api_->obs_source_create("noise_suppress_filter", kMicrophoneNoiseFilterName, filterSettings, nullptr);
    api_->obs_data_release(filterSettings);
    if (!filterSource)
    {
        error = "Failed to create OBS noise suppression filter source.";
        return false;
    }
    api_->obs_source_filter_add(microphoneAudioSource_, filterSource);
    api_->obs_source_release(filterSource);
    for (int attempt = 0; attempt < kNoiseFilterAttachCheckAttempts; ++attempt)
    {
        void *attachedFilter = api_->obs_source_get_filter_by_name(microphoneAudioSource_, kMicrophoneNoiseFilterName);
        if (attachedFilter)
        {
            api_->obs_source_release(attachedFilter);
            return true;
        }
        if (attempt + 1 < kNoiseFilterAttachCheckAttempts)
        {
            std::this_thread::sleep_for(kNoiseFilterAttachCheckDelay);
        }
    }
    error = "Failed to attach OBS noise suppression filter to microphone source.";
    const auto logSnippet = GetRecentObsLogSnippet();
    if (!logSnippet.empty())
    {
        error += " OBS: " + logSnippet;
    }
    return false;
}

} // namespace bean::obs
