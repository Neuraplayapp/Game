#include "job_system.h"

#include <exception>

JobSystem::JobSystem() : worker_(&JobSystem::workerLoop, this) {}

JobSystem::~JobSystem() {
    shutdown();
}

std::shared_ptr<JobSystem::Status> JobSystem::enqueue(std::string name, JobFn fn) {
    auto status = std::make_shared<Status>();
    status->name = std::move(name);
    Entry entry{status, std::move(fn)};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.push_back(std::move(entry));
        pending_.fetch_add(1);
    }
    cv_.notify_one();
    return status;
}

void JobSystem::shutdown() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stop_) return;
        stop_ = true;
        for (Entry& e : queue_) {
            if (e.status) {
                e.status->cancel.store(true);
                e.status->done.store(true);
            }
        }
        queue_.clear();
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void JobSystem::workerLoop() {
    for (;;) {
        Entry entry;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [&]() { return stop_ || !queue_.empty(); });
            if (stop_ && queue_.empty()) return;
            if (queue_.empty()) continue;
            entry = std::move(queue_.front());
            queue_.pop_front();
        }
        Status* st = entry.status.get();
        bool ok = false;
        try {
            if (!st->cancel.load()) {
                entry.fn(*st);
                ok = !st->cancel.load();
            }
        } catch (const std::exception& e) {
            st->message = std::string("exception: ") + e.what();
        } catch (...) {
            st->message = "unknown exception";
        }
        st->ok.store(ok);
        st->progress.store(1.0f);
        st->done.store(true);
        pending_.fetch_sub(1);
    }
}
