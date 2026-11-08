#include "app/AppLiveStatus.h"
#include "app/AppStatusLog.h"
#include "util/Strings.h"

AppWorkerRegistry::~AppWorkerRegistry()
{
    Stop();
}

bool AppWorkerRegistry::Submit(std::function<void()> work)
{
    std::scoped_lock lock(mutex);
    if (stopping || queue.size() >= 128)
        return false;
    if (threads.empty())
    {
        for (int index = 0; index < 4; ++index)
            threads.emplace_back([this]() {
                for (;;)
                {
                    std::function<void()> task;
                    {
                        std::unique_lock taskLock(mutex);
                        ready.wait(taskLock, [this]() { return stopping || !queue.empty(); });
                        if (queue.empty() && stopping)
                            return;
                        task = std::move(queue.front());
                        queue.pop_front();
                    }
                    task();
                }
            });
    }
    queue.push_back(std::move(work));
    ready.notify_one();
    return true;
}

void AppWorkerRegistry::Stop()
{
    std::vector<std::thread> joined;
    {
        std::scoped_lock lock(mutex);
        stopping = true;
        joined.swap(threads);
    }
    ready.notify_all();
    for (auto &thread : joined)
        if (thread.joinable())
            thread.join();
}

bool LaunchAppWorker(AppContext *ctx, std::function<void()> work)
{
    if (!ctx || !work || ctx->shuttingDown.load())
        return false;
    return ctx->backgroundWorkers.Submit([ctx, work = std::move(work)]() {
        if (ctx->shuttingDown.load())
            return;
        try
        {
            work();
        }
        catch (const std::exception &error)
        {
            PostStatus(ctx, L"Background operation failed: " + bean::util::ToWide(error.what()));
        }
        catch (...)
        {
            PostStatus(ctx, L"Background operation failed.");
        }
    });
}

void JoinAppWorkers(AppContext *ctx)
{
    if (ctx)
        ctx->backgroundWorkers.Stop();
}
