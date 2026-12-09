#include "async_worker.h"

namespace az::data {

AsyncWorker::AsyncWorker() {
    worker_ = std::thread(&AsyncWorker::worker_loop, this);
}

AsyncWorker::~AsyncWorker() {
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        stopping_ = true;
        high_queue_.clear();
        low_queue_.clear();
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void AsyncWorker::post(std::function<void()> fn) {
    if (!fn) return;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        if (stopping_) return;
        high_queue_.push_back(std::move(fn));
    }
    cv_.notify_one();
}

void AsyncWorker::post_low(std::function<void()> fn) {
    if (!fn) return;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        if (stopping_) return;
        low_queue_.push_back(std::move(fn));
    }
    cv_.notify_one();
}

void AsyncWorker::post_ui(std::function<void()> fn) {
    if (!fn) return;
    std::lock_guard<std::mutex> lock(ui_mutex_);
    ui_queue_.push_back(std::move(fn));
}

size_t AsyncWorker::drain() {
    std::deque<std::function<void()>> local;
    {
        std::lock_guard<std::mutex> lock(ui_mutex_);
        local.swap(ui_queue_);
    }
    const size_t n = local.size();
    for (auto& fn : local) {
        if (fn) fn();
    }
    return n;
}

bool AsyncWorker::has_pending_low() const {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    return !low_queue_.empty();
}

void AsyncWorker::worker_loop() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(queue_mutex_);
            cv_.wait(lock, [this] {
                return stopping_ || !high_queue_.empty() || !low_queue_.empty();
            });
            if (stopping_) return;
            if (!high_queue_.empty()) {
                job = std::move(high_queue_.front());
                high_queue_.pop_front();
            } else if (!low_queue_.empty()) {
                job = std::move(low_queue_.front());
                low_queue_.pop_front();
            }
        }
        if (job) job();
    }
}

}  // namespace az::data
