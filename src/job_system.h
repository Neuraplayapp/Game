// Background job system: single worker thread with per-job progress and cancel.
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

class JobSystem {
public:
    struct Status {
        std::string name;
        std::atomic<float> progress{0.0f};
        std::atomic<bool> cancel{false};
        std::atomic<bool> done{false};
        std::atomic<bool> ok{false};
        std::string message;
    };
    using JobFn = std::function<void(Status&)>;

    JobSystem();
    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    std::shared_ptr<Status> enqueue(std::string name, JobFn fn);
    int pending() const { return pending_.load(); }
    void shutdown();

private:
    struct Entry {
        std::shared_ptr<Status> status;
        JobFn fn;
    };
    void workerLoop();
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Entry> queue_;
    bool stop_ = false;
    std::atomic<int> pending_{0};
    // Last on purpose: the constructor starts the thread, and workerLoop() uses every member
    // above. Declared first it could lock the mutex before the mutex existed.
    std::thread worker_;
};
