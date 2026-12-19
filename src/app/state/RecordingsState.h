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
#include "app/AppRecordingHelpers.h"

struct RecordingLibrarySnapshot;
struct RecordingsState
{
    std::shared_ptr<const RecordingLibrarySnapshot> library;
    std::atomic<bool> libraryInFlight{false};
    std::uint64_t libraryRequestId = 0;
    HWND tabButton = nullptr;
    HWND panel = nullptr;
    HWND list = nullptr;
    HWND infoLabel = nullptr;
    HWND label = nullptr;
    HWND infoText = nullptr;
    HWND filterTypeManualCheck = nullptr;
    HWND filterTypeMythicCheck = nullptr;
    HWND filterTypeRaidCheck = nullptr;
    HWND filterTypePvpCheck = nullptr;
    HWND filterTimedCombo = nullptr;
    HWND filterKeyEdit = nullptr;
    HWND filterCharsEdit = nullptr;
    struct RecordingItem
    {
        struct ParticipantUi
        {
            std::string guid;
            std::wstring name;
            std::wstring specAbbrev;
            std::optional<int> specId;
            std::optional<std::string> specName;
            std::optional<std::string> className;
            COLORREF classColor = kColorTextPrimary;
        };

        enum class Outcome
        {
            Unknown,
            Success,
            Failure
        };

        std::filesystem::path path;
        std::wstring fileName;
        std::wstring dungeonName = L"Unknown dungeon";
        std::wstring keystoneText = L"-";
        std::wstring durationText = L"--:--:--";
        std::wstring dateText;
        RecordingKind kind = RecordingKind::Manual;
        int keystoneLevel = -1;
        Outcome outcome = Outcome::Unknown;
        std::chrono::seconds duration = std::chrono::seconds::zero();
        std::filesystem::file_time_type modified{};
        std::vector<ParticipantUi> participants;
    };
    std::vector<RecordingItem> allRecordingItems;
    std::vector<RecordingItem> recordingItems;
    int selectedIndex = -1;
    int participantsSelectedIndex = -1;
    HIMAGELIST participantSpecIcons = nullptr;
    std::unordered_map<std::string, int> participantSpecIconIndexByKey;
    enum class RecordingSortColumn
    {
        Dungeon = 0,
        Keystone = 1,
        Duration = 2,
        Date = 3
    };
    RecordingSortColumn recordingSortColumn = RecordingSortColumn::Date;
    bool recordingSortAscending = false;
};
