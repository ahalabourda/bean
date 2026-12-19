#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <windows.h>

namespace bean::core
{

struct ProcessResult
{
    bool launched = false;
    bool cancelled = false;
    bool timedOut = false;
    DWORD launchError = 0;
    DWORD exitCode = 1;
    std::string output;
};

// Owns the child and its pipe until completion; cancellation also closes descendants.
ProcessResult RunProcess(const std::filesystem::path &executable, const std::wstring &arguments,
                         const std::function<bool()> &cancelled = {}, DWORD timeoutMs = 30 * 60 * 1000,
                         std::size_t outputLimit = 64 * 1024);

} // namespace bean::core
