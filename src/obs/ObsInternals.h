#pragma once
#include "core/RecordingPath.h"
#include "obs/LibObsRecorderEngine.h"

#include "util/Strings.h"

#include <Windows.h>
#include <gdiplus.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace bean::obs::detail
{
inline constexpr auto kGameCaptureWarmupDelay = std::chrono::milliseconds(1500);
inline constexpr auto kNoiseFilterAttachCheckDelay = std::chrono::milliseconds(50);
inline constexpr int kNoiseFilterAttachCheckAttempts = 3;
inline constexpr int kObsOrderMoveTop = 2;
inline constexpr int kBlockerImageSizePx = 8;
inline constexpr char kMicrophoneNoiseFilterName[] = "BeanMicrophoneNoiseSuppression";
enum class VideoQualityTier
{
    Ultra,
    High,
    Medium,
    Low,
    Minimum
};
struct obs_vec2
{
    float x;
    float y;
};
enum video_format
{
    VIDEO_FORMAT_NONE,
    VIDEO_FORMAT_I420,
    VIDEO_FORMAT_NV12,
    VIDEO_FORMAT_YVYU,
    VIDEO_FORMAT_YUY2,
    VIDEO_FORMAT_UYVY,
    VIDEO_FORMAT_RGBA,
    VIDEO_FORMAT_BGRA
};
enum video_colorspace
{
    VIDEO_CS_DEFAULT,
    VIDEO_CS_601,
    VIDEO_CS_709,
    VIDEO_CS_SRGB
};
enum video_range_type
{
    VIDEO_RANGE_DEFAULT,
    VIDEO_RANGE_PARTIAL,
    VIDEO_RANGE_FULL
};
enum obs_scale_type
{
    OBS_SCALE_DISABLE,
    OBS_SCALE_POINT,
    OBS_SCALE_BICUBIC,
    OBS_SCALE_BILINEAR,
    OBS_SCALE_LANCZOS,
    OBS_SCALE_AREA
};
enum speaker_layout
{
    SPEAKERS_UNKNOWN,
    SPEAKERS_MONO,
    SPEAKERS_STEREO
};
struct obs_video_info
{
    const char *graphics_module;
    uint32_t fps_num;
    uint32_t fps_den;
    uint32_t base_width;
    uint32_t base_height;
    uint32_t output_width;
    uint32_t output_height;
    video_format output_format;
    uint32_t adapter;
    bool gpu_conversion;
    video_colorspace colorspace;
    video_range_type range;
    obs_scale_type scale_type;
};
struct obs_audio_info
{
    uint32_t samples_per_sec;
    speaker_layout speakers;
};
struct WowWindowSearchState
{
    HWND wowWindow = nullptr;
    DWORD wowProcessId = 0;
    int bestScore = -1;
    bool ptrWindow = false;
    std::wstring processPath;
    std::wstring windowTitle;
    std::wstring className;
};
struct AudioCaptureBinding
{
    DWORD processId = 0;
    std::wstring executablePathWide;
    std::string executablePath;
    std::string windowTitle;
    std::string windowClass;
};
struct ProcessWindowSearchState
{
    std::wstring targetExecutableNameLower;
    bool requireVisibleWindow = true;
    DWORD processId = 0;
    int bestScore = -1;
    std::wstring processPath;
    std::wstring windowTitle;
    std::wstring className;
};
using bean::util::ToUtf8;
void ObsLogHandler(int, const char *msg, va_list args, void *);
std::string GetLastObsLogLine();
void ClearLastObsLogLine();
std::string GetRecentObsLogSnippet();
VideoQualityTier ResolveVideoQualityTier(const RecordingConfig &config);
int ResolveConstantQualityValue(const RecordingConfig &config);
const char *ResolveX264Preset(const RecordingConfig &config);
int ResolveFallbackBitrateKbps(const RecordingConfig &config);
bool IsNvencEncoder(const std::string &encoderId);
bool IsAmfEncoder(const std::string &encoderId);
bool IsQsvEncoder(const std::string &encoderId);
bool IsX264Encoder(const std::string &encoderId);
bool SupportsQualityTarget(const std::string &encoderId);
void ApplyVideoEncoderSettings(void *videoSettings, const std::string &encoderId, const RecordingConfig &config,
                               bool useCbrFallback, void (*obs_data_set_int)(void *, const char *, long long),
                               void (*obs_data_set_string)(void *, const char *, const char *));
obs_vec2 ResolveChatBlockerPosition(const RecordingConfig &config, uint32_t videoWidth, uint32_t videoHeight);
std::vector<const char *> BuildVideoEncoderCandidates(const std::string &selectedEncoder);
bool IsLikelyWowGameClientExecutableName(std::wstring exeName);
int GetGdiPlusEncoderClsid(const wchar_t *mimeType, CLSID &outClsid);
bool EnsureBlackPng(const std::filesystem::path &path, std::string &error);
BOOL CALLBACK FindWowWindowProc(HWND hwnd, LPARAM lParam);
bool DetectWowClientSize(uint32_t &outWidth, uint32_t &outHeight);
BOOL CALLBACK FindWindowByExecutableProc(HWND hwnd, LPARAM lParam);
bool DetectAudioCaptureBindingByExecutableName(const std::wstring &executableName, AudioCaptureBinding &outBinding);
bool DetectWowAudioCaptureBinding(AudioCaptureBinding &outBinding);
bool DetectDiscordAudioCaptureBinding(AudioCaptureBinding &outBinding);
std::string BuildObsWasapiProcessWindowSetting(const AudioCaptureBinding &binding, const std::string &fallbackTitle,
                                               const std::string &fallbackClassName,
                                               const std::string &fallbackExeName);
std::filesystem::path GetCurrentProcessDirectory();
std::filesystem::path GetEnvPath(const char *name);
std::vector<std::filesystem::path> EnumerateDriveRootsStartingAtC();
template <typename T> bool LoadProc(HMODULE module, const char *name, T &out, std::string &error)
{
    const auto proc = reinterpret_cast<T>(GetProcAddress(module, name));
    if (!proc)
    {
        error = std::string("Missing required libobs export: ") + name;
        return false;
    }
    out = proc;
    return true;
}

// Runs the supplied cleanup on scope exit unless dismissed. Used to guarantee
// partially-created OBS objects are released on every failure path, including
// ones added later, since libobs has no RAII of its own.
template <typename F> class ScopeGuard
{
  public:
    explicit ScopeGuard(F cleanup) : cleanup_(std::move(cleanup)) {}

    ~ScopeGuard()
    {
        if (active_)
        {
            cleanup_();
        }
    }

    ScopeGuard(const ScopeGuard &) = delete;
    ScopeGuard &operator=(const ScopeGuard &) = delete;

    void Dismiss()
    {
        active_ = false;
    }

  private:
    F cleanup_;
    bool active_ = true;
};

} // namespace bean::obs::detail
