#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <utility>
#include <mutex>
#include <thread>
#include <type_traits>

namespace bean::core
{

// One owner for recording operations, with synchronous entry points for tests/shutdown.
class SerialExecutor
{
  public:
    SerialExecutor() : worker_([this]() { Run(); }) {}
    ~SerialExecutor()
    {
        Stop();
    }
    SerialExecutor(const SerialExecutor &) = delete;
    SerialExecutor &operator=(const SerialExecutor &) = delete;

    bool Submit(std::function<void()> work)
    {
        {
            std::scoped_lock lock(mutex_);
            if (stopping_)
                return false;
            queue_.push_back(std::move(work));
        }
        ready_.notify_one();
        return true;
    }
    template <class F> auto Invoke(F &&function) -> std::invoke_result_t<F>
    {
        if (std::this_thread::get_id() == worker_.get_id())
            return function();
        auto task = std::make_shared<std::packaged_task<std::invoke_result_t<F>()>>(std::forward<F>(function));
        auto result = task->get_future();
        if (!Submit([task]() { (*task)(); }))
            throw std::runtime_error("Recording executor has stopped.");
        return result.get();
    }
    void Stop()
    {
        {
            std::scoped_lock lock(mutex_);
            stopping_ = true;
        }
        ready_.notify_all();
        if (worker_.joinable())
            worker_.join();
    }

  private:
    void Run()
    {
        for (;;)
        {
            std::function<void()> work;
            {
                std::unique_lock lock(mutex_);
                ready_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
                if (queue_.empty() && stopping_)
                    return;
                work = std::move(queue_.front());
                queue_.pop_front();
            }
            // Async commands handle errors at admission; Invoke transports exceptions through its future.
            try
            {
                work();
            }
            catch (...)
            {
            }
        }
    }
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<std::function<void()>> queue_;
    bool stopping_ = false;
    std::thread worker_;
};
} // namespace bean::core
