#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace sc::data {

// Runs blocking network/disk operations off the LVGL UI thread and delivers
// completion callbacks back to the UI thread via `drain()`.
//
// Two priority lanes ensure interactive operations (library load, search,
// browse, book metadata, progress sync) run ahead of background cover fetches.
class AsyncWorker {
public:
    AsyncWorker();
    ~AsyncWorker();

    AsyncWorker(const AsyncWorker&) = delete;
    AsyncWorker& operator=(const AsyncWorker&) = delete;

    // Enqueues an interactive/high-priority background task.
    void post(std::function<void()> fn);

    // Enqueues a low-priority background task (e.g., cover fetch).
    void post_low(std::function<void()> fn);

    // Posts a callback from the worker thread to run on the UI thread inside
    // `drain()`.
    void post_ui(std::function<void()> fn);

    // Executes all pending UI callbacks on the calling (UI) thread.
    // Returns the number of callbacks executed.
    size_t drain();

    bool has_pending_low() const;

private:
    void worker_loop();

    mutable std::mutex queue_mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> high_queue_;
    std::deque<std::function<void()>> low_queue_;
    bool stopping_ = false;

    std::mutex ui_mutex_;
    std::deque<std::function<void()>> ui_queue_;

    std::thread worker_;
};

}  // namespace sc::data
