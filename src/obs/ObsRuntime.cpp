#include "obs/ObsApi.h"
namespace bean::obs
{
using namespace detail;
bool LibObsRecorderEngine::ResolveObsInstallRoot(std::filesystem::path &root) const
{
    const auto envRoot = GetEnvPath("BEAN_OBS_ROOT");
    if (!envRoot.empty() && std::filesystem::exists(envRoot / "bin" / "64bit" / "obs.dll"))
    {
        root = envRoot;
        return true;
    }

    for (const auto &driveRoot : EnumerateDriveRootsStartingAtC())
    {
        const std::filesystem::path candidates[] = {driveRoot / "Program Files" / "obs-studio",
                                                    driveRoot / "Program Files (x86)" / "obs-studio"};
        for (const auto &candidate : candidates)
        {
            if (std::filesystem::exists(candidate / "bin" / "64bit" / "obs.dll"))
            {
                root = candidate;
                return true;
            }
        }
    }
    return false;
}

bool LibObsRecorderEngine::LoadObsApi(const std::filesystem::path &obsBinDir, std::string &error)
{
    error.clear();
    obsBinDir_ = obsBinDir;
    const auto obsDllPath = obsBinDir_ / "obs.dll";
    obsModule_ = LoadLibraryExW(obsDllPath.wstring().c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!obsModule_)
    {
        error = "Failed to load obs.dll from: " + bean::util::ToUtf8(obsDllPath);
        return false;
    }

    auto *api = new ObsApi();
    if (!LoadProc(obsModule_, "obs_startup", api->obs_startup, error) ||
        !LoadProc(obsModule_, "obs_shutdown", api->obs_shutdown, error) ||
        !LoadProc(obsModule_, "base_set_log_handler", api->base_set_log_handler, error) ||
        !LoadProc(obsModule_, "obs_add_data_path", api->obs_add_data_path, error) ||
        !LoadProc(obsModule_, "obs_reset_video", api->obs_reset_video, error) ||
        !LoadProc(obsModule_, "obs_reset_audio", api->obs_reset_audio, error) ||
        !LoadProc(obsModule_, "obs_add_module_path", api->obs_add_module_path, error) ||
        !LoadProc(obsModule_, "obs_open_module", api->obs_open_module, error) ||
        !LoadProc(obsModule_, "obs_init_module", api->obs_init_module, error) ||
        !LoadProc(obsModule_, "obs_post_load_modules", api->obs_post_load_modules, error) ||
        !LoadProc(obsModule_, "obs_log_loaded_modules", api->obs_log_loaded_modules, error) ||
        !LoadProc(obsModule_, "obs_data_create", api->obs_data_create, error) ||
        !LoadProc(obsModule_, "obs_data_release", api->obs_data_release, error) ||
        !LoadProc(obsModule_, "obs_data_set_string", api->obs_data_set_string, error) ||
        !LoadProc(obsModule_, "obs_data_set_int", api->obs_data_set_int, error) ||
        !LoadProc(obsModule_, "obs_data_set_bool", api->obs_data_set_bool, error) ||
        !LoadProc(obsModule_, "obs_source_create", api->obs_source_create, error) ||
        !LoadProc(obsModule_, "obs_source_release", api->obs_source_release, error) ||
        !LoadProc(obsModule_, "obs_set_output_source", api->obs_set_output_source, error) ||
        !LoadProc(obsModule_, "obs_scene_create", api->obs_scene_create, error) ||
        !LoadProc(obsModule_, "obs_scene_release", api->obs_scene_release, error) ||
        !LoadProc(obsModule_, "obs_scene_add", api->obs_scene_add, error) ||
        !LoadProc(obsModule_, "obs_scene_get_source", api->obs_scene_get_source, error) ||
        !LoadProc(obsModule_, "obs_output_create", api->obs_output_create, error) ||
        !LoadProc(obsModule_, "obs_output_release", api->obs_output_release, error) ||
        !LoadProc(obsModule_, "obs_output_get_signal_handler", api->obs_output_get_signal_handler, error) ||
        !LoadProc(obsModule_, "signal_handler_connect", api->signal_handler_connect, error) ||
        !LoadProc(obsModule_, "signal_handler_disconnect", api->signal_handler_disconnect, error) ||
        !LoadProc(obsModule_, "calldata_get_data", api->calldata_get_data, error) ||
        !LoadProc(obsModule_, "obs_output_start", api->obs_output_start, error) ||
        !LoadProc(obsModule_, "obs_output_stop", api->obs_output_stop, error) ||
        !LoadProc(obsModule_, "obs_output_force_stop", api->obs_output_force_stop, error) ||
        !LoadProc(obsModule_, "obs_output_get_last_error", api->obs_output_get_last_error, error) ||
        !LoadProc(obsModule_, "obs_video_encoder_create", api->obs_video_encoder_create, error) ||
        !LoadProc(obsModule_, "obs_audio_encoder_create", api->obs_audio_encoder_create, error) ||
        !LoadProc(obsModule_, "obs_encoder_release", api->obs_encoder_release, error) ||
        !LoadProc(obsModule_, "obs_encoder_set_video", api->obs_encoder_set_video, error) ||
        !LoadProc(obsModule_, "obs_encoder_set_audio", api->obs_encoder_set_audio, error) ||
        !LoadProc(obsModule_, "obs_get_video", api->obs_get_video, error) ||
        !LoadProc(obsModule_, "obs_get_audio", api->obs_get_audio, error) ||
        !LoadProc(obsModule_, "obs_output_set_video_encoder", api->obs_output_set_video_encoder, error) ||
        !LoadProc(obsModule_, "obs_output_set_audio_encoder", api->obs_output_set_audio_encoder, error))
    {
        delete api;
        FreeLibrary(obsModule_);
        obsModule_ = nullptr;
        return false;
    }

    api->obs_source_filter_add =
        reinterpret_cast<decltype(api->obs_source_filter_add)>(GetProcAddress(obsModule_, "obs_source_filter_add"));
    api->obs_source_filter_remove = reinterpret_cast<decltype(api->obs_source_filter_remove)>(
        GetProcAddress(obsModule_, "obs_source_filter_remove"));
    api->obs_source_get_filter_by_name = reinterpret_cast<decltype(api->obs_source_get_filter_by_name)>(
        GetProcAddress(obsModule_, "obs_source_get_filter_by_name"));
    api->obs_source_update =
        reinterpret_cast<decltype(api->obs_source_update)>(GetProcAddress(obsModule_, "obs_source_update"));
    api->obs_sceneitem_set_pos =
        reinterpret_cast<decltype(api->obs_sceneitem_set_pos)>(GetProcAddress(obsModule_, "obs_sceneitem_set_pos"));
    api->obs_sceneitem_set_scale =
        reinterpret_cast<decltype(api->obs_sceneitem_set_scale)>(GetProcAddress(obsModule_, "obs_sceneitem_set_scale"));
    api->obs_sceneitem_set_order =
        reinterpret_cast<decltype(api->obs_sceneitem_set_order)>(GetProcAddress(obsModule_, "obs_sceneitem_set_order"));
    api->obs_sceneitem_set_visible = reinterpret_cast<decltype(api->obs_sceneitem_set_visible)>(
        GetProcAddress(obsModule_, "obs_sceneitem_set_visible"));
    api_ = api;
    return true;
}

bool LibObsRecorderEngine::InitializeObsCore(const std::filesystem::path &obsRoot, std::string &error)
{
    error.clear();

    // obs_startup and module loading are one-time and expensive. The video
    // config, however, must be re-applied whenever resolution or FPS changed,
    // which is why the caller re-Initializes before every recording.
    if (!coreStarted_)
    {
        if (!StartObsCore(obsRoot, error))
        {
            return false;
        }
        coreStarted_ = true;
    }

    return ApplyVideoConfig(error);
}

bool LibObsRecorderEngine::StartObsCore(const std::filesystem::path &obsRoot, std::string &error)
{
    ClearLastObsLogLine();
    obsRoot_ = obsRoot;
    if (!processEnvironmentModified_)
    {
        std::vector<wchar_t> dllDirectoryBuffer(256);
        for (;;)
        {
            const DWORD length =
                GetDllDirectoryW(static_cast<DWORD>(dllDirectoryBuffer.size()), dllDirectoryBuffer.data());
            if (length == 0)
            {
                hadPreviousDllDirectory_ = false;
                break;
            }
            if (length < dllDirectoryBuffer.size())
            {
                previousDllDirectory_.assign(dllDirectoryBuffer.data(), length);
                hadPreviousDllDirectory_ = true;
                break;
            }
            dllDirectoryBuffer.resize(static_cast<size_t>(length) + 1);
        }

        std::vector<wchar_t> pathBuffer(512);
        for (;;)
        {
            const DWORD length =
                GetEnvironmentVariableW(L"PATH", pathBuffer.data(), static_cast<DWORD>(pathBuffer.size()));
            if (length == 0)
            {
                hadPreviousPath_ = GetLastError() != ERROR_ENVVAR_NOT_FOUND;
                break;
            }
            if (length < pathBuffer.size())
            {
                previousPath_.assign(pathBuffer.data(), length);
                hadPreviousPath_ = true;
                break;
            }
            pathBuffer.resize(static_cast<size_t>(length) + 1);
        }
        processEnvironmentModified_ = true;
    }
    SetDllDirectoryW(obsBinDir_.wstring().c_str());

    const auto pluginsBin = ToUtf8(obsRoot_ / "obs-plugins" / "64bit");
    const auto pluginsData = ToUtf8(obsRoot_ / "data" / "obs-plugins" / "%module%");
    std::string libobsData = ToUtf8(obsRoot_ / "data" / "libobs");
    if (!libobsData.empty() && libobsData.back() != '/' && libobsData.back() != '\\')
    {
        libobsData.push_back('/');
    }
    const auto moduleConfigPath = ToUtf8(std::filesystem::temp_directory_path() / "bean-obs-config");
    std::filesystem::create_directories(std::filesystem::temp_directory_path() / "bean-obs-config");

    api_->base_set_log_handler(ObsLogHandler, nullptr);
    if (!api_->obs_startup("en-US", moduleConfigPath.c_str(), nullptr))
    {
        error = "obs_startup failed.";
        const auto logSnippet = GetRecentObsLogSnippet();
        if (!logSnippet.empty())
        {
            error += " OBS: " + logSnippet;
        }
        return false;
    }

    api_->obs_add_data_path(libobsData.c_str());

    // Ensure plugin dependency DLLs (avcodec, Qt, etc) are discoverable when libobs loads modules.
    const auto obsBinWide = obsBinDir_.wstring();
    const auto currentPath = bean::util::GetEnvironmentWide(L"PATH");
    if (!obsBinWide.empty())
    {
        const auto mergedPath = obsBinWide + (currentPath.empty() ? L"" : L";" + currentPath);
        SetEnvironmentVariableW(L"PATH", mergedPath.c_str());
    }

    // ffmpeg_muxer resolves helper path relative to host executable.
    // Ensure helper exists next to bean.exe.
    const auto helperSource = obsBinDir_ / "obs-ffmpeg-mux.exe";
    const auto helperTarget = GetCurrentProcessDirectory() / "obs-ffmpeg-mux.exe";
    if (std::filesystem::exists(helperSource))
    {
        std::error_code copyEc;
        std::filesystem::copy_file(helperSource, helperTarget, std::filesystem::copy_options::overwrite_existing,
                                   copyEc);
        if (copyEc)
        {
            const auto logSnippet = GetRecentObsLogSnippet();
            std::ostringstream os;
            os << "Failed to stage ffmpeg helper executable: " << copyEc.message();
            if (!logSnippet.empty())
            {
                os << " OBS: " << logSnippet;
            }
            error = os.str();
            api_->obs_shutdown();
            return false;
        }
    }

    api_->obs_add_module_path(pluginsBin.c_str(), pluginsData.c_str());

    const std::filesystem::path pluginBinDir = obsRoot_ / "obs-plugins" / "64bit";
    struct ModuleSpec
    {
        const char *dllName;
        const char *dataDirName;
    };
    const ModuleSpec requiredModules[] = {{"obs-outputs.dll", "obs-outputs"},   {"obs-ffmpeg.dll", "obs-ffmpeg"},
                                          {"obs-x264.dll", "obs-x264"},         {"obs-filters.dll", "obs-filters"},
                                          {"image-source.dll", "image-source"}, {"win-capture.dll", "win-capture"},
                                          {"win-wasapi.dll", "win-wasapi"}};

    for (const auto &module : requiredModules)
    {
        const auto modulePath = pluginBinDir / module.dllName;
        if (!std::filesystem::exists(modulePath))
        {
            continue;
        }

        const auto modulePathUtf8 = ToUtf8(modulePath);
        const auto moduleDataPathUtf8 = ToUtf8(obsRoot_ / "data" / "obs-plugins" / module.dataDirName);
        void *moduleHandle = nullptr;
        const int openResult = api_->obs_open_module(&moduleHandle, modulePathUtf8.c_str(), moduleDataPathUtf8.c_str());
        if (openResult != 0 || !moduleHandle)
        {
            const auto logSnippet = GetRecentObsLogSnippet();
            std::ostringstream os;
            os << "Failed to open OBS module '" << module.dllName << "' (code " << openResult << ").";
            if (!logSnippet.empty())
            {
                os << " OBS: " << logSnippet;
            }
            error = os.str();
            api_->obs_shutdown();
            return false;
        }
        if (!api_->obs_init_module(moduleHandle))
        {
            const auto logSnippet = GetRecentObsLogSnippet();
            std::ostringstream os;
            os << "Failed to init OBS module '" << module.dllName << "'.";
            if (!logSnippet.empty())
            {
                os << " OBS: " << logSnippet;
            }
            error = os.str();
            api_->obs_shutdown();
            return false;
        }
    }

    api_->obs_post_load_modules();
    api_->obs_log_loaded_modules();

    return true;
}

bool LibObsRecorderEngine::ApplyVideoConfig(std::string &error)
{
    error.clear();

    const auto d3d11Path = obsBinDir_ / "libobs-d3d11.dll";
    const auto openglPath = obsBinDir_ / "libobs-opengl.dll";

    const uint32_t baseWidth = static_cast<uint32_t>(config_.baseWidth > 0 ? config_.baseWidth : 1920);
    const uint32_t baseHeight = static_cast<uint32_t>(config_.baseHeight > 0 ? config_.baseHeight : 1080);
    const uint32_t width = static_cast<uint32_t>(config_.width > 0 ? config_.width : baseWidth);
    const uint32_t height = static_cast<uint32_t>(config_.height > 0 ? config_.height : baseHeight);
    videoWidth_ = baseWidth;
    videoHeight_ = baseHeight;
    const uint32_t fps = static_cast<uint32_t>(config_.fps > 0 ? config_.fps : 60);

    const AppliedVideoConfig desired{baseWidth, baseHeight, width, height, fps};
    if (appliedVideoConfig_ == desired)
    {
        // Already live with exactly this geometry; obs_reset_video would be a
        // no-op at best and can fail outright while outputs are active.
        return true;
    }

    struct VideoAttempt
    {
        const char *moduleName;
        std::filesystem::path dllPath;
        video_format format;
        bool gpuConversion;
        video_colorspace colorspace;
        video_range_type range;
        obs_scale_type scaleType;
    };

    const VideoAttempt attempts[] = {
        {"libobs-d3d11", d3d11Path, VIDEO_FORMAT_NV12, true, VIDEO_CS_709, VIDEO_RANGE_PARTIAL, OBS_SCALE_BICUBIC},
        {"libobs-d3d11", d3d11Path, VIDEO_FORMAT_BGRA, false, VIDEO_CS_SRGB, VIDEO_RANGE_FULL, OBS_SCALE_BILINEAR},
        {"libobs-opengl", openglPath, VIDEO_FORMAT_BGRA, false, VIDEO_CS_SRGB, VIDEO_RANGE_FULL, OBS_SCALE_BILINEAR}};

    int videoResetResult = -9999;

    for (const auto &attempt : attempts)
    {
        if (!std::filesystem::exists(attempt.dllPath))
        {
            continue;
        }

        HMODULE graphicsPreload =
            LoadLibraryExW(attempt.dllPath.wstring().c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);

        obs_video_info vi{};
        vi.graphics_module = attempt.moduleName;
        vi.fps_num = fps;
        vi.fps_den = 1;
        vi.base_width = baseWidth;
        vi.base_height = baseHeight;
        vi.output_width = width;
        vi.output_height = height;
        vi.output_format = attempt.format;
        vi.adapter = 0;
        vi.gpu_conversion = attempt.gpuConversion;
        vi.colorspace = attempt.colorspace;
        vi.range = attempt.range;
        vi.scale_type = attempt.scaleType;

        videoResetResult = api_->obs_reset_video(&vi);
        if (graphicsPreload)
        {
            FreeLibrary(graphicsPreload);
        }

        if (videoResetResult == 0)
        {
            break;
        }
    }

    if (videoResetResult != 0)
    {
        const auto logSnippet = GetRecentObsLogSnippet();
        api_->obs_shutdown();
        coreStarted_ = false;
        appliedVideoConfig_ = {};
        std::ostringstream os;
        os << "obs_reset_video failed (code " << videoResetResult << ", width " << width << ", height " << height
           << ", fps " << fps
           << "). Tried modules/formats: d3d11+NV12(709/partial), d3d11+BGRA(sRGB/full), opengl+BGRA(sRGB/full).";
        if (!logSnippet.empty())
        {
            os << " OBS: " << logSnippet;
        }
        error = os.str();
        return false;
    }

    obs_audio_info ai{};
    ai.samples_per_sec = 48000;
    ai.speakers = SPEAKERS_STEREO;
    if (!api_->obs_reset_audio(&ai))
    {
        const auto logSnippet = GetRecentObsLogSnippet();
        api_->obs_shutdown();
        coreStarted_ = false;
        appliedVideoConfig_ = {};
        error = "obs_reset_audio failed.";
        if (!logSnippet.empty())
        {
            error += " OBS: " + logSnippet;
        }
        return false;
    }

    appliedVideoConfig_ = desired;
    return true;
}

void LibObsRecorderEngine::ShutdownObsCore()
{
    if (api_)
    {
        api_->obs_shutdown();
    }
    if (obsModule_)
    {
        FreeLibrary(obsModule_);
        obsModule_ = nullptr;
    }
    delete api_;
    api_ = nullptr;
    coreStarted_ = false;
    appliedVideoConfig_ = {};
    initialized_ = false;
    recording_ = false;
    if (processEnvironmentModified_)
    {
        SetDllDirectoryW(hadPreviousDllDirectory_ ? previousDllDirectory_.c_str() : nullptr);
        SetEnvironmentVariableW(L"PATH", hadPreviousPath_ ? previousPath_.c_str() : nullptr);
        previousDllDirectory_.clear();
        previousPath_.clear();
        hadPreviousDllDirectory_ = false;
        hadPreviousPath_ = false;
        processEnvironmentModified_ = false;
    }
}

} // namespace bean::obs
