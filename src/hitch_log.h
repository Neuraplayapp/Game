// Frame hitch profiler. Wrap any CPU stage in HITCH_SCOPE("name"); when a frame's
// CPU work exceeds the budget the slowest stages of that frame are printed, so a
// stutter always names its cause:
//   [hitch] frame 812 cpu 23.4 ms: geometry.rebuild 18.9x1 | npc.nav 2.1x1 | tlas 1.2x1
// Main-thread only (worker threads are ignored). Cost: two clock reads per scope.
#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>

namespace hitch {

struct Entry {
    const char* name = nullptr;
    double ms = 0.0;
    uint32_t calls = 0;
};

class Log {
public:
    static Log& get() {
        static Log log;
        return log;
    }
    void setBudgetMs(double ms) { budgetMs_ = ms; }
    void setEnabled(bool on) { enabled_ = on; }
    bool enabled() const { return enabled_; }

    void add(const char* name, double ms) {
        if (!enabled_ || std::this_thread::get_id() != owner_) return;
        for (size_t i = 0; i < count_; ++i) {
            if (entries_[i].name == name || std::strcmp(entries_[i].name, name) == 0) {
                entries_[i].ms += ms;
                ++entries_[i].calls;
                return;
            }
        }
        if (count_ < entries_.size()) entries_[count_++] = {name, ms, 1u};
    }

    // Call once per frame with the CPU time of the frame (GPU waits excluded).
    void endFrame(uint64_t frame, double cpuMs) {
        worstMs_ = std::max(worstMs_, cpuMs);
        sumMs_ += cpuMs;
        ++frames_;
        if (enabled_ && cpuMs > budgetMs_) {
            ++hitches_;
            std::sort(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(count_),
                [](const Entry& a, const Entry& b) { return a.ms > b.ms; });
            std::printf("[hitch] frame %llu cpu %.1f ms:", static_cast<unsigned long long>(frame), cpuMs);
            for (size_t i = 0; i < std::min<size_t>(count_, 7u); ++i) {
                if (entries_[i].ms < 0.05) break;
                std::printf("%s %s %.2fx%u", i == 0 ? "" : " |", entries_[i].name, entries_[i].ms,
                    entries_[i].calls);
            }
            std::printf("\n");
        }
        count_ = 0;
    }
    void printSummary() const {
        if (frames_ == 0) return;
        std::printf("[hitch] summary: %llu frames, avg cpu %.2f ms, worst %.1f ms, %llu over %.1f ms budget\n",
            static_cast<unsigned long long>(frames_), sumMs_ / static_cast<double>(frames_), worstMs_,
            static_cast<unsigned long long>(hitches_), budgetMs_);
    }

private:
    std::array<Entry, 64> entries_{};
    size_t count_ = 0;
    double budgetMs_ = 12.0;
    double worstMs_ = 0.0;
    double sumMs_ = 0.0;
    uint64_t frames_ = 0;
    uint64_t hitches_ = 0;
    bool enabled_ = true;
    std::thread::id owner_ = std::this_thread::get_id();
};

class Scope {
public:
    explicit Scope(const char* name) : name_(name), start_(std::chrono::steady_clock::now()) {}
    ~Scope() {
        Log::get().add(name_, std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start_).count());
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    const char* name_;
    std::chrono::steady_clock::time_point start_;
};

} // namespace hitch

#define HITCH_CONCAT_INNER(a, b) a##b
#define HITCH_CONCAT(a, b) HITCH_CONCAT_INNER(a, b)
#define HITCH_SCOPE(name) ::hitch::Scope HITCH_CONCAT(hitchScope_, __LINE__)(name)
