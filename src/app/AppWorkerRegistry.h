#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

// A bounded executor. UI and background jobs share this admission/shutdown owner.
struct AppWorkerRegistry {
    ~AppWorkerRegistry();
    bool Submit(std::function<void()> work);
    void Stop();
private:
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<std::function<void()>> queue;
    std::vector<std::thread> threads;
    bool stopping = false;
};
