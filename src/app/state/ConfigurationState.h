#pragma once
#include <windows.h>
#include <commctrl.h>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "app/ui/ThemeResources.h"

struct MicrophoneOption
{
    std::wstring displayName;
    std::string deviceId;
};

struct ConfigurationState
{
    HWND outputEdit = nullptr;
    HWND outputStatus = nullptr;
    HWND wowLogEdit = nullptr;
    HWND wowLogStatus = nullptr;
    HWND encoderCombo = nullptr;
    HWND presetCombo = nullptr;
    HWND presetHelpIcon = nullptr;
    HWND containerCombo = nullptr;
    HWND audioScopeCheck = nullptr;
    HWND audioScopeWowDiscordRadio = nullptr;
    HWND audioScopeAllRadio = nullptr;
    HWND microphoneCheck = nullptr;
    HWND microphoneNoiseSuppressionCheck = nullptr;
    HWND microphoneCombo = nullptr;
    HWND gameResolutionText = nullptr;
    HWND recordingResolutionCombo = nullptr;
    HWND fpsEdit = nullptr;
    HWND postRunDelayEdit = nullptr;
    HWND postRunDelayHelpIcon = nullptr;
    HWND clipDurationEdit = nullptr;
    HWND configurationTooltip = nullptr;
    bool outputAvailable = false;
    bool wowLogAvailable = false;
    bool configurationAutoSaveArmed = false;
    bool configurationSettingsDirty = false;
    bool outputFolderWillBeCreatedOnRecordStart = false;
    std::vector<MicrophoneOption> microphoneOptions;
};
