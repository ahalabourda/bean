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
#include "core/RecordingOrchestrator.h"
#include "core/RunRepository.h"
#include "core/SettingsStore.h"

struct ApplicationServices
{
    bean::core::SettingsStore settingsStore;
    std::shared_ptr<bean::core::RunRepository> runRepository;
    bean::core::AppSettings settings;
    std::unique_ptr<bean::core::RecordingOrchestrator> orchestrator;
};
