#include "core/ProcessRunner.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <mutex>
#include <vector>

namespace bean::core
{
namespace
{
struct Handle
{
    HANDLE value = nullptr;
    ~Handle()
    {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
};
// Only serialize creation: no other runner may inherit a transient pipe writer.
std::mutex launchMutex;
} // namespace

ProcessResult RunProcess(const std::filesystem::path &executable, const std::wstring &arguments,
                         const std::function<bool()> &cancelled, DWORD timeoutMs, std::size_t outputLimit)
{
    ProcessResult result;
    if (cancelled && cancelled())
    {
        result.cancelled = true;
        return result;
    }
    Handle reader, writer, job, process, thread;
    std::unique_lock launchLock(launchMutex);
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, TRUE};
    if (!CreatePipe(&reader.value, &writer.value, &attributes, 0) ||
        !SetHandleInformation(reader.value, HANDLE_FLAG_INHERIT, 0))
    {
        result.launchError = GetLastError();
        return result;
    }
    job.value = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job.value || !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
    {
        result.launchError = GetLastError();
        return result;
    }
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdOutput = writer.value;
    startup.StartupInfo.hStdError = writer.value;
    // Explicit handle inheritance prevents unrelated live pipes keeping each other open.
    SIZE_T attributeBytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
    std::vector<unsigned char> storage(attributeBytes);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attributeBytes))
    {
        result.launchError = GetLastError();
        return result;
    }
    struct AttributesCleanup
    {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        ~AttributesCleanup()
        {
            DeleteProcThreadAttributeList(list);
        }
    } cleanup{startup.lpAttributeList};
    if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &writer.value,
                                   sizeof(writer.value), nullptr, nullptr))
    {
        result.launchError = GetLastError();
        return result;
    }
    PROCESS_INFORMATION info{};
    std::wstring command = L"\"" + executable.wstring() + L"\" " + arguments;
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                        &startup.StartupInfo, &info))
    {
        result.launchError = GetLastError();
        return result;
    }
    process.value = info.hProcess;
    thread.value = info.hThread;
    if (!AssignProcessToJobObject(job.value, process.value))
    {
        result.launchError = GetLastError();
        TerminateProcess(process.value, result.launchError);
        return result;
    }
    ResumeThread(thread.value);
    CloseHandle(writer.value);
    writer.value = nullptr;
    launchLock.unlock();
    result.launched = true;
    const auto started = std::chrono::steady_clock::now();
    for (;;)
    {
        DWORD available = 0;
        std::array<char, 4096> buffer{};
        for (int drain = 0;
             drain < 16 && PeekNamedPipe(reader.value, nullptr, 0, nullptr, &available, nullptr) && available; ++drain)
        {
            DWORD bytes = 0;
            if (!ReadFile(reader.value, buffer.data(), (std::min)(available, static_cast<DWORD>(buffer.size())), &bytes,
                          nullptr) ||
                !bytes)
                break;
            if (result.output.size() < outputLimit)
                result.output.append(buffer.data(),
                                     (std::min)(static_cast<std::size_t>(bytes), outputLimit - result.output.size()));
        }
        const DWORD wait = WaitForSingleObject(process.value, 25);
        if (wait == WAIT_OBJECT_0)
        {
            GetExitCodeProcess(process.value, &result.exitCode);
            // One final drain without waiting for any pipe writer.
            for (int drain = 0;
                 drain < 16 && PeekNamedPipe(reader.value, nullptr, 0, nullptr, &available, nullptr) && available;
                 ++drain)
            {
                DWORD bytes = 0;
                if (!ReadFile(reader.value, buffer.data(), (std::min)(available, static_cast<DWORD>(buffer.size())),
                              &bytes, nullptr) ||
                    !bytes)
                    break;
                if (result.output.size() < outputLimit)
                    result.output.append(
                        buffer.data(), (std::min)(static_cast<std::size_t>(bytes), outputLimit - result.output.size()));
            }
            return result;
        }
        result.cancelled = cancelled && cancelled();
        result.timedOut = std::chrono::steady_clock::now() - started >= std::chrono::milliseconds(timeoutMs);
        if (result.cancelled || result.timedOut || wait == WAIT_FAILED)
        {
            result.exitCode = result.cancelled ? ERROR_CANCELLED : ERROR_TIMEOUT;
            TerminateJobObject(job.value, result.exitCode);
            WaitForSingleObject(process.value, 5000);
            return result;
        }
    }
}
} // namespace bean::core
