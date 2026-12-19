#include "obs/ObsInternals.h"
namespace bean::obs::detail
{

#pragma comment(lib, "Gdiplus.lib")

std::mutex gObsLogMutex;
std::string gLastObsLogLine;
std::vector<std::string> gObsRecentLogLines;

void ObsLogHandler(int, const char *msg, va_list args, void *)
{
    if (!msg)
    {
        return;
    }
    char buffer[2048] = {};
    vsnprintf(buffer, sizeof(buffer), msg, args);
    std::scoped_lock lock(gObsLogMutex);
    gLastObsLogLine = buffer;
    gObsRecentLogLines.emplace_back(buffer);
    if (gObsRecentLogLines.size() > 24)
    {
        gObsRecentLogLines.erase(gObsRecentLogLines.begin());
    }
}

std::string GetLastObsLogLine()
{
    std::scoped_lock lock(gObsLogMutex);
    return gLastObsLogLine;
}

void ClearLastObsLogLine()
{
    std::scoped_lock lock(gObsLogMutex);
    gLastObsLogLine.clear();
    gObsRecentLogLines.clear();
}

std::string GetRecentObsLogSnippet()
{
    std::scoped_lock lock(gObsLogMutex);
    if (gObsRecentLogLines.empty())
    {
        return {};
    }

    std::ostringstream os;
    int emitted = 0;
    for (auto it = gObsRecentLogLines.rbegin(); it != gObsRecentLogLines.rend() && emitted < 8; ++it)
    {
        if (it->empty())
        {
            continue;
        }
        if (it->find("Freeing OBS context data") != std::string::npos)
        {
            continue;
        }
        if (it->find("Number of memory leaks") != std::string::npos)
        {
            continue;
        }
        if (emitted > 0)
        {
            os << " | ";
        }
        os << *it;
        ++emitted;
    }

    return os.str();
}

VideoQualityTier ResolveVideoQualityTier(const RecordingConfig &config)
{
    if (config.encoderPreset == "ultra")
    {
        return VideoQualityTier::Ultra;
    }
    if (config.encoderPreset == "medium" || config.encoderPreset == "balanced")
    {
        return VideoQualityTier::Medium;
    }
    if (config.encoderPreset == "low" || config.encoderPreset == "speed")
    {
        return VideoQualityTier::Low;
    }
    if (config.encoderPreset == "minimum")
    {
        return VideoQualityTier::Minimum;
    }
    // Default "high", and migrate legacy "quality" into this tier.
    return VideoQualityTier::High;
}

int ResolveConstantQualityValue(const RecordingConfig &config)
{
    switch (ResolveVideoQualityTier(config))
    {
    case VideoQualityTier::Ultra:
        return 20;
    case VideoQualityTier::High:
        return 24;
    case VideoQualityTier::Medium:
        return 28;
    case VideoQualityTier::Low:
        return 32;
    case VideoQualityTier::Minimum:
    default:
        return 40;
    }
}

const char *ResolveX264Preset(const RecordingConfig &config)
{
    switch (ResolveVideoQualityTier(config))
    {
    case VideoQualityTier::Ultra:
        return "medium";
    case VideoQualityTier::High:
    case VideoQualityTier::Medium:
        return "veryfast";
    case VideoQualityTier::Low:
    case VideoQualityTier::Minimum:
    default:
        return "superfast";
    }
}

int ResolveFallbackBitrateKbps(const RecordingConfig &config)
{
    int baseBitrateKbps = 20000;
    switch (ResolveVideoQualityTier(config))
    {
    case VideoQualityTier::Ultra:
        baseBitrateKbps = 30000;
        break;
    case VideoQualityTier::High:
        baseBitrateKbps = 20000;
        break;
    case VideoQualityTier::Medium:
        baseBitrateKbps = 12000;
        break;
    case VideoQualityTier::Low:
        baseBitrateKbps = 8000;
        break;
    case VideoQualityTier::Minimum:
        baseBitrateKbps = 6000;
        break;
    }

    const double widthScale = static_cast<double>((std::max)(1, config.width)) / 1920.0;
    const double heightScale = static_cast<double>((std::max)(1, config.height)) / 1080.0;
    const double fpsScale = static_cast<double>((std::max)(1, config.fps)) / 60.0;
    const double scaled = static_cast<double>(baseBitrateKbps) * widthScale * heightScale * fpsScale;
    const int clamped = static_cast<int>(scaled + 0.5);
    return (std::max)(3000, (std::min)(80000, clamped));
}

bool IsNvencEncoder(const std::string &encoderId)
{
    return encoderId == "jim_nvenc" || encoderId == "ffmpeg_nvenc";
}

bool IsAmfEncoder(const std::string &encoderId)
{
    return encoderId == "h264_texture_amf" || encoderId == "h264_ffmpeg_amf";
}

bool IsQsvEncoder(const std::string &encoderId)
{
    return encoderId == "obs_qsv11";
}

bool IsX264Encoder(const std::string &encoderId)
{
    return encoderId == "obs_x264";
}

bool SupportsQualityTarget(const std::string &encoderId)
{
    return IsNvencEncoder(encoderId) || IsAmfEncoder(encoderId) || IsQsvEncoder(encoderId) || IsX264Encoder(encoderId);
}

void ApplyVideoEncoderSettings(void *videoSettings, const std::string &encoderId, const RecordingConfig &config,
                               bool useCbrFallback, void (*obs_data_set_int)(void *, const char *, long long),
                               void (*obs_data_set_string)(void *, const char *, const char *))
{
    const int cqValue = ResolveConstantQualityValue(config);
    if (!useCbrFallback)
    {
        if (IsX264Encoder(encoderId))
        {
            obs_data_set_string(videoSettings, "rate_control", "CRF");
            obs_data_set_int(videoSettings, "crf", cqValue);
            obs_data_set_string(videoSettings, "preset", ResolveX264Preset(config));
            return;
        }
        if (IsNvencEncoder(encoderId))
        {
            obs_data_set_string(videoSettings, "rate_control", "CQP");
            obs_data_set_int(videoSettings, "cq", cqValue);
            obs_data_set_int(videoSettings, "cqp", cqValue);
            return;
        }
        if (IsAmfEncoder(encoderId))
        {
            obs_data_set_string(videoSettings, "rate_control", "CQP");
            obs_data_set_int(videoSettings, "qp_i", cqValue);
            obs_data_set_int(videoSettings, "qp_p", cqValue);
            obs_data_set_int(videoSettings, "qp_b", cqValue);
            return;
        }
        if (IsQsvEncoder(encoderId))
        {
            obs_data_set_string(videoSettings, "rate_control", "ICQ");
            obs_data_set_int(videoSettings, "icq_quality", cqValue);
            return;
        }
    }

    obs_data_set_int(videoSettings, "bitrate", ResolveFallbackBitrateKbps(config));
    obs_data_set_string(videoSettings, "rate_control", "CBR");
    if (IsX264Encoder(encoderId))
    {
        obs_data_set_string(videoSettings, "preset", ResolveX264Preset(config));
    }
}

obs_vec2 ResolveChatBlockerPosition(const RecordingConfig &config, uint32_t videoWidth, uint32_t videoHeight)
{
    const int blockerWidth = (std::max)(0, config.chatBlockerWidth);
    const int blockerHeight = (std::max)(0, config.chatBlockerHeight);
    const int xMax = (std::max)(0, static_cast<int>(videoWidth) - blockerWidth);
    const int yMax = (std::max)(0, static_cast<int>(videoHeight) - blockerHeight);

    int x = 0;
    int y = yMax;
    switch (config.chatBlockerAnchor)
    {
    case RecordingConfig::ChatBlockerAnchor::BottomRight:
        x = xMax;
        y = yMax;
        break;
    case RecordingConfig::ChatBlockerAnchor::TopLeft:
        x = 0;
        y = 0;
        break;
    case RecordingConfig::ChatBlockerAnchor::TopRight:
        x = xMax;
        y = 0;
        break;
    case RecordingConfig::ChatBlockerAnchor::BottomLeft:
    default:
        x = 0;
        y = yMax;
        break;
    }

    return {static_cast<float>(x), static_cast<float>(y)};
}

std::vector<const char *> BuildVideoEncoderCandidates(const std::string &selectedEncoder)
{
    if (selectedEncoder == "qsv")
    {
        return {"obs_qsv11"};
    }
    if (selectedEncoder == "nvenc")
    {
        return {"jim_nvenc", "ffmpeg_nvenc"};
    }
    if (selectedEncoder == "amf")
    {
        return {"h264_texture_amf", "h264_ffmpeg_amf"};
    }
    if (selectedEncoder == "x264")
    {
        return {"obs_x264"};
    }

    // Default to hardware-first auto mode, preferring discrete GPU encoders first.
    return {"jim_nvenc", "ffmpeg_nvenc", "h264_texture_amf", "h264_ffmpeg_amf", "obs_qsv11", "obs_x264"};
}

using bean::util::ToUtf8;

bool IsLikelyWowGameClientExecutableName(std::wstring exeName)
{
    std::transform(exeName.begin(), exeName.end(), exeName.begin(), towlower);
    if (exeName.size() < 7 || exeName.substr(exeName.size() - 4) != L".exe")
    {
        return false;
    }
    if (exeName.rfind(L"wow", 0) != 0)
    {
        return false;
    }

    // Explicitly exclude helper/sidecar processes that are not the main game audio emitter.
    if (exeName.find(L"voice") != std::wstring::npos || exeName.find(L"proxy") != std::wstring::npos ||
        exeName.find(L"launcher") != std::wstring::npos || exeName.find(L"browser") != std::wstring::npos ||
        exeName.find(L"update") != std::wstring::npos || exeName.find(L"crash") != std::wstring::npos)
    {
        return false;
    }

    const std::wstring stem = exeName.substr(0, exeName.size() - 4);
    // Common game-client binary names.
    return stem == L"wow" || stem == L"wowt" || stem == L"wowclassic";
}

int GetGdiPlusEncoderClsid(const wchar_t *mimeType, CLSID &outClsid)
{
    using namespace Gdiplus;
    UINT num = 0;
    UINT size = 0;
    if (GetImageEncodersSize(&num, &size) != Ok || size == 0)
    {
        return -1;
    }

    std::vector<BYTE> buffer(size);
    auto *codecs = reinterpret_cast<ImageCodecInfo *>(buffer.data());
    if (GetImageEncoders(num, size, codecs) != Ok)
    {
        return -1;
    }

    for (UINT i = 0; i < num; ++i)
    {
        if (codecs[i].MimeType && wcscmp(codecs[i].MimeType, mimeType) == 0)
        {
            outClsid = codecs[i].Clsid;
            return static_cast<int>(i);
        }
    }

    return -1;
}

bool EnsureBlackPng(const std::filesystem::path &path, std::string &error)
{
    error.clear();
    std::error_code ec;
    if (std::filesystem::exists(path, ec) && !ec)
    {
        return true;
    }

    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec)
    {
        error = "Failed to create blocker image directory: " + ec.message();
        return false;
    }

    Gdiplus::GdiplusStartupInput startupInput;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &startupInput, nullptr) != Gdiplus::Ok)
    {
        error = "Failed to initialize GDI+ for blocker image generation.";
        return false;
    }

    bool success = false;
    do
    {
        Gdiplus::Bitmap bitmap(kBlockerImageSizePx, kBlockerImageSizePx, PixelFormat32bppARGB);
        Gdiplus::Graphics graphics(&bitmap);
        graphics.Clear(Gdiplus::Color(255, 0, 0, 0));

        CLSID pngClsid{};
        if (GetGdiPlusEncoderClsid(L"image/png", pngClsid) < 0)
        {
            error = "Failed to locate PNG encoder for blocker image generation.";
            break;
        }

        if (bitmap.Save(path.wstring().c_str(), &pngClsid, nullptr) != Gdiplus::Ok)
        {
            error = "Failed to save blocker PNG file.";
            break;
        }
        success = true;
    } while (false);

    Gdiplus::GdiplusShutdown(token);
    return success;
}

BOOL CALLBACK FindWowWindowProc(HWND hwnd, LPARAM lParam)
{
    if (!IsWindowVisible(hwnd))
    {
        return TRUE;
    }

    DWORD processId = 0;
    GetWindowThreadProcessId(hwnd, &processId);
    if (processId == 0)
    {
        return TRUE;
    }

    HANDLE processHandle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!processHandle)
    {
        return TRUE;
    }

    wchar_t processPath[MAX_PATH] = {};
    DWORD processPathSize = static_cast<DWORD>(std::size(processPath));
    bool wowProcess = false;
    std::wstring executableName;
    if (QueryFullProcessImageNameW(processHandle, 0, processPath, &processPathSize))
    {
        executableName = std::filesystem::path(processPath).filename().wstring();
        wowProcess = IsLikelyWowGameClientExecutableName(executableName);
    }
    CloseHandle(processHandle);
    if (!wowProcess)
    {
        return TRUE;
    }

    wchar_t title[256] = {};
    const int titleLen = GetWindowTextW(hwnd, title, static_cast<int>(std::size(title)));
    wchar_t className[128] = {};
    GetClassNameW(hwnd, className, static_cast<int>(std::size(className)));
    const bool titleLooksLikeWow = (titleLen > 0 && wcsstr(title, L"World of Warcraft") != nullptr);
    const bool classLooksLikeWow = (_wcsicmp(className, L"GxWindowClass") == 0);

    int score = 0;
    if (classLooksLikeWow)
    {
        score += 2;
    }
    if (titleLooksLikeWow)
    {
        score += 1;
    }

    auto *state = reinterpret_cast<WowWindowSearchState *>(lParam);
    std::transform(executableName.begin(), executableName.end(), executableName.begin(), towlower);
    const bool ptrWindow = executableName == L"wowt.exe";
    if (!state->ptrWindow && (score > state->bestScore || ptrWindow))
    {
        state->bestScore = score;
        state->ptrWindow = ptrWindow;
        state->wowWindow = hwnd;
        state->wowProcessId = processId;
        state->processPath = processPath;
        state->windowTitle = (titleLen > 0) ? std::wstring(title, static_cast<size_t>(titleLen)) : std::wstring();
        state->className = className;
    }

    // Best possible match found; no need to keep scanning.
    if (score >= 3 && state->ptrWindow)
    {
        return FALSE;
    }

    return TRUE;
}

bool DetectWowClientSize(uint32_t &outWidth, uint32_t &outHeight)
{
    WowWindowSearchState state;
    EnumWindows(FindWowWindowProc, reinterpret_cast<LPARAM>(&state));
    if (!state.wowWindow)
    {
        return false;
    }

    RECT client{};
    if (!GetClientRect(state.wowWindow, &client))
    {
        return false;
    }

    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0)
    {
        return false;
    }

    outWidth = static_cast<uint32_t>(width);
    outHeight = static_cast<uint32_t>(height);
    return true;
}

BOOL CALLBACK FindWindowByExecutableProc(HWND hwnd, LPARAM lParam)
{
    auto *state = reinterpret_cast<ProcessWindowSearchState *>(lParam);
    if (!state)
    {
        return TRUE;
    }
    if (state->requireVisibleWindow && !IsWindowVisible(hwnd))
    {
        return TRUE;
    }

    DWORD processId = 0;
    GetWindowThreadProcessId(hwnd, &processId);
    if (processId == 0)
    {
        return TRUE;
    }

    HANDLE processHandle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!processHandle)
    {
        return TRUE;
    }

    wchar_t processPath[MAX_PATH] = {};
    DWORD processPathSize = static_cast<DWORD>(std::size(processPath));
    if (!QueryFullProcessImageNameW(processHandle, 0, processPath, &processPathSize))
    {
        CloseHandle(processHandle);
        return TRUE;
    }
    CloseHandle(processHandle);

    std::wstring exeName = std::filesystem::path(processPath).filename().wstring();
    std::transform(exeName.begin(), exeName.end(), exeName.begin(), towlower);
    if (exeName != state->targetExecutableNameLower)
    {
        return TRUE;
    }

    wchar_t title[256] = {};
    const int titleLen = GetWindowTextW(hwnd, title, static_cast<int>(std::size(title)));
    wchar_t className[128] = {};
    const int classLen = GetClassNameW(hwnd, className, static_cast<int>(std::size(className)));

    int score = 0;
    if (titleLen > 0)
    {
        score += 2;
    }
    if (classLen > 0)
    {
        score += 1;
    }
    if (state->processId == 0 || processId == state->processId)
    {
        score += 1;
    }
    if (score > state->bestScore)
    {
        state->bestScore = score;
        state->processId = processId;
        state->processPath = processPath;
        state->windowTitle = (titleLen > 0) ? std::wstring(title, static_cast<size_t>(titleLen)) : std::wstring();
        state->className = (classLen > 0) ? std::wstring(className, static_cast<size_t>(classLen)) : std::wstring();
    }

    if (score >= 4)
    {
        return FALSE;
    }
    return TRUE;
}

bool DetectAudioCaptureBindingByExecutableName(const std::wstring &executableName, AudioCaptureBinding &outBinding)
{
    if (executableName.empty())
    {
        return false;
    }
    ProcessWindowSearchState state;
    state.targetExecutableNameLower = executableName;
    std::transform(state.targetExecutableNameLower.begin(), state.targetExecutableNameLower.end(),
                   state.targetExecutableNameLower.begin(), towlower);
    EnumWindows(FindWindowByExecutableProc, reinterpret_cast<LPARAM>(&state));
    if (state.processId == 0)
    {
        return false;
    }

    outBinding.processId = state.processId;
    outBinding.executablePathWide = state.processPath;
    outBinding.executablePath = ToUtf8(state.processPath);
    outBinding.windowTitle = ToUtf8(state.windowTitle);
    outBinding.windowClass = ToUtf8(state.className);
    return true;
}

bool DetectWowAudioCaptureBinding(AudioCaptureBinding &outBinding)
{
    WowWindowSearchState state;
    EnumWindows(FindWowWindowProc, reinterpret_cast<LPARAM>(&state));
    if (state.wowProcessId == 0)
    {
        return false;
    }

    outBinding.processId = state.wowProcessId;
    outBinding.executablePathWide = state.processPath;
    outBinding.executablePath = ToUtf8(state.processPath);
    outBinding.windowTitle = ToUtf8(state.windowTitle);
    outBinding.windowClass = ToUtf8(state.className);
    return true;
}

bool DetectDiscordAudioCaptureBinding(AudioCaptureBinding &outBinding)
{
    return DetectAudioCaptureBindingByExecutableName(L"discord.exe", outBinding);
}

static std::string EncodeObsWindowSelectorField(const std::string &field)
{
    std::string encoded;
    encoded.reserve(field.size());
    for (const char ch : field)
    {
        if (ch == ':')
        {
            encoded += "#3A";
        }
        else if (ch == '#')
        {
            encoded += "#22";
        }
        else
        {
            encoded += ch;
        }
    }
    return encoded;
}

std::string BuildObsWasapiProcessWindowSetting(const AudioCaptureBinding &binding, const std::string &fallbackTitle,
                                               const std::string &fallbackClassName, const std::string &fallbackExeName)
{
    std::string exeName;
    if (!binding.executablePathWide.empty())
    {
        exeName = ToUtf8(std::filesystem::path(binding.executablePathWide).filename().wstring());
    }
    if (exeName.empty())
    {
        exeName = fallbackExeName;
    }

    const std::string &title = binding.windowTitle.empty() ? fallbackTitle : binding.windowTitle;
    const std::string &className = binding.windowClass.empty() ? fallbackClassName : binding.windowClass;
    // OBS splits on colons before decoding fields, including classes like Zed::Window.
    return EncodeObsWindowSelectorField(title) + ":" + EncodeObsWindowSelectorField(className) + ":" +
           EncodeObsWindowSelectorField(exeName);
}

std::filesystem::path GetCurrentProcessDirectory()
{
    wchar_t modulePath[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
    {
        return {};
    }
    return std::filesystem::path(modulePath).parent_path();
}

std::filesystem::path GetEnvPath(const char *name)
{
    return bean::util::GetEnvironmentWide(bean::util::ToWide(name));
}

std::vector<std::filesystem::path> EnumerateDriveRootsStartingAtC()
{
    std::vector<std::filesystem::path> roots;
    const DWORD logicalDrives = GetLogicalDrives();
    if (logicalDrives == 0)
    {
        roots.emplace_back(R"(C:\)");
        return roots;
    }

    const auto addDriveIfPresent = [&](wchar_t driveLetter) {
        const DWORD bit = 1u << (driveLetter - L'A');
        if ((logicalDrives & bit) != 0)
        {
            std::wstring root;
            root.push_back(driveLetter);
            root += L":\\";
            roots.emplace_back(std::move(root));
        }
    };

    for (wchar_t driveLetter = L'C'; driveLetter <= L'Z'; ++driveLetter)
    {
        addDriveIfPresent(driveLetter);
    }
    for (wchar_t driveLetter = L'A'; driveLetter < L'C'; ++driveLetter)
    {
        addDriveIfPresent(driveLetter);
    }

    if (roots.empty())
    {
        roots.emplace_back(R"(C:\)");
    }
    return roots;
}

} // namespace bean::obs::detail
