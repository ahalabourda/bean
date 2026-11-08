#pragma once
#include "app/AppRecordingHelpers.h"
#include "core/RunRepository.h"
#include <cstdint>
#include <memory>

struct RecordingLibrarySnapshot
{
    struct File
    {
        std::filesystem::path path;
        std::filesystem::file_time_type modified;
    };
    std::uint64_t requestId = 0;
    bool anyFolderAvailable = false;
    std::vector<std::filesystem::path> folders;
    std::vector<bean::core::RunRecord> runs;
    std::vector<File> files;
    std::vector<YouTubeMediaFile> uploadFiles;
    std::string error;
};
