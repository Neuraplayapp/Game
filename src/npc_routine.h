// Phase 5 L13a: scripted NPC daily routine (time-of-day schedule + target
// handoff to the existing NavGrid mover). Headlessly testable, no renderer or
// SDL dependencies.
#pragma once

#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace routine {

constexpr float kHoursPerDay = 24.0f;
constexpr float kArrivalRadius = 0.80f;
constexpr float kRetryMoveSeconds = 3.0f;

struct Entry {
    float startHour = 0.0f;
    std::string location;
    std::string action = "idle";
    std::string clip = "idle";
    bool run = false;
};

struct Location {
    std::string name;
    glm::vec3 pos{0.0f};
};

struct Schedule {
    std::vector<Entry> entries;
    std::vector<Location> locations;

    static Schedule stewardDefault();
    bool findLocation(const std::string& name, glm::vec3& out) const;
    int entryIndexAt(float hour) const;
    float nextTransitionHour(float hour) const;
};

struct StepResult {
    bool enteredNewEntry = false;
    bool moveIssued = false;
    bool arrived = false;
    bool stop = false;
    bool transitionDue = false;
    int entryIndex = -1;
    std::string location;
    std::string action;
    std::string clip;
    glm::vec3 target{0.0f};
};

class Runner {
public:
    void reset(const Schedule* schedule, float startHour, float hoursPerSecond);
    StepResult update(float dt, const glm::vec3& npcPos, bool npcHasPath);
    void setHour(float hour);
    float hour() const { return hour_; }
    float hoursPerSecond() const { return hoursPerSecond_; }
    int entryIndex() const { return currentIndex_; }
    const Entry* currentEntry() const;
    glm::vec3 target() const { return target_; }
    bool arrived() const { return arrived_; }
    const Schedule* schedule() const { return schedule_; }
    static bool selfTest(std::string& report);

private:
    const Schedule* schedule_ = nullptr;
    float hour_ = 10.0f;
    float hoursPerSecond_ = 1.0f / 60.0f;
    float elapsed_ = 0.0f;
    float lastMoveAt_ = -1000.0f;
    int currentIndex_ = -1;
    bool arrived_ = false;
    glm::vec3 target_{0.0f};
};

float wrapHour(float hour);

} // namespace routine
