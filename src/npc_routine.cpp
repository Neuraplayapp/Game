#include "npc_routine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace routine {

namespace {
constexpr float kTimeEps = 1e-4f;
}

float wrapHour(float hour) {
    float h = std::fmod(hour, kHoursPerDay);
    if (h < 0.0f) h += kHoursPerDay;
    return h;
}

Schedule Schedule::stewardDefault() {
    Schedule s;
    s.locations = {
        {"courtyard", glm::vec3(-5.0f, 0.0f, 2.8f)},
        {"keep_door", glm::vec3(-5.0f, 0.0f, 1.0f)},
        {"banquet", glm::vec3(-3.55f, 0.0f, -0.5f)},
    };
    s.entries = {
        {6.0f, "keep_door", "guard", "idle", false},
        {8.0f, "courtyard", "idle", "idle", false},
        {18.0f, "banquet", "eat", "crouchIdle", false},
        {22.0f, "keep_door", "sleep", "idle", false},
    };
    return s;
}

bool Schedule::findLocation(const std::string& name, glm::vec3& out) const {
    for (const Location& loc : locations) {
        if (loc.name == name) {
            out = loc.pos;
            return true;
        }
    }
    return false;
}

int Schedule::entryIndexAt(float hour) const {
    if (entries.empty()) return -1;
    const float h = wrapHour(hour);
    int active = -1;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].startHour <= h + kTimeEps) {
            active = static_cast<int>(i);
        }
    }
    if (active < 0) {
        active = static_cast<int>(entries.size()) - 1;
    }
    return active;
}

float Schedule::nextTransitionHour(float hour) const {
    if (entries.empty()) return wrapHour(hour);
    const float h = wrapHour(hour);
    for (const Entry& e : entries) {
        if (e.startHour > h + kTimeEps) return e.startHour;
    }
    return entries.front().startHour;
}

void Runner::reset(const Schedule* schedule, float startHour, float hoursPerSecond) {
    schedule_ = schedule;
    hour_ = wrapHour(startHour);
    hoursPerSecond_ = std::max(0.0f, hoursPerSecond);
    elapsed_ = 0.0f;
    lastMoveAt_ = -1000.0f;
    currentIndex_ = -1;
    arrived_ = false;
    target_ = glm::vec3(0.0f);
}

void Runner::setHour(float hour) {
    hour_ = wrapHour(hour);
}

const Entry* Runner::currentEntry() const {
    if (schedule_ == nullptr || currentIndex_ < 0 ||
        currentIndex_ >= static_cast<int>(schedule_->entries.size())) {
        return nullptr;
    }
    return &schedule_->entries[static_cast<size_t>(currentIndex_)];
}

StepResult Runner::update(float dt, const glm::vec3& npcPos, bool npcHasPath) {
    StepResult out;
    if (schedule_ == nullptr || schedule_->entries.empty()) return out;

    const float safeDt = std::max(dt, 0.0f);
    elapsed_ += safeDt;
    hour_ = wrapHour(hour_ + safeDt * hoursPerSecond_);

    const int idx = schedule_->entryIndexAt(hour_);
    if (idx != currentIndex_) {
        currentIndex_ = idx;
        const Entry& e = schedule_->entries[static_cast<size_t>(idx)];
        out.entryIndex = idx;
        out.enteredNewEntry = true;
        out.transitionDue = true;
        out.location = e.location;
        out.action = e.action;
        out.clip = e.clip;
        if (schedule_->findLocation(e.location, out.target)) {
            target_ = out.target;
            arrived_ = false;
            lastMoveAt_ = elapsed_;
            out.moveIssued = true;
        } else {
            arrived_ = true;
            out.stop = true;
        }
        return out;
    }

    const Entry& e = schedule_->entries[static_cast<size_t>(currentIndex_)];
    out.entryIndex = currentIndex_;
    out.location = e.location;
    out.action = e.action;
    out.clip = e.clip;
    out.target = target_;
    if (!arrived_) {
        const float dx = npcPos.x - target_.x;
        const float dz = npcPos.z - target_.z;
        const float dist = std::sqrt(dx * dx + dz * dz);
        if (dist <= kArrivalRadius && !npcHasPath) {
            arrived_ = true;
            out.arrived = true;
            out.stop = true;
        } else if (elapsed_ - lastMoveAt_ >= kRetryMoveSeconds) {
            lastMoveAt_ = elapsed_;
            out.moveIssued = true;
        }
    }
    return out;
}

bool Runner::selfTest(std::string& report) {
    const Schedule schedule = Schedule::stewardDefault();
    const bool h10 = schedule.entryIndexAt(10.0f) == 1;
    const bool h185 = schedule.entryIndexAt(18.5f) == 2;
    const bool h23 = schedule.entryIndexAt(23.0f) == 3;
    const bool h7 = schedule.entryIndexAt(7.0f) == 0;
    const bool h2 = schedule.entryIndexAt(2.0f) == 3;
    const bool nextOk = std::fabs(schedule.nextTransitionHour(10.0f) - 18.0f) < 1e-3f;

    Runner runner;
    runner.reset(&schedule, 10.0f, 0.0f);
    const StepResult start = runner.update(0.01f, glm::vec3(-5.0f, 0.0f, 2.8f), false);
    const bool startOk = start.enteredNewEntry && start.moveIssued &&
        start.location == "courtyard" && runner.entryIndex() == 1;
    const StepResult arrived = runner.update(0.01f, glm::vec3(-5.0f, 0.0f, 2.8f), false);
    const bool arrivedOk = arrived.arrived && arrived.stop;

    runner.setHour(18.5f);
    const StepResult dusk = runner.update(0.01f, glm::vec3(-5.0f, 0.0f, 2.8f), false);
    const bool duskOk = dusk.enteredNewEntry && dusk.moveIssued &&
        dusk.location == "banquet" && runner.entryIndex() == 2 &&
        std::fabs(dusk.target.x - (-3.55f)) < 1e-3f;

    runner.setHour(23.0f);
    const StepResult night = runner.update(0.01f, glm::vec3(-3.55f, 0.0f, -0.5f), false);
    const bool nightOk = night.enteredNewEntry && night.moveIssued &&
        night.location == "keep_door" && runner.entryIndex() == 3;

    runner.setHour(1.0f);
    const int wrapped = runner.entryIndex();
    const bool wrapOk = wrapped == 3;
    runner.reset(&schedule, 23.5f, 24.0f);
    runner.update(0.02f, glm::vec3(-5.0f, 0.0f, 1.0f), false);
    const bool advanceOk = std::fabs(runner.hour() - 0.0f) < 0.1f ||
        std::fabs(runner.hour() - 23.98f) < 0.1f;

    const bool pass = h10 && h185 && h23 && h7 && h2 && nextOk && startOk &&
        arrivedOk && duskOk && nightOk && wrapOk && advanceOk;
    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "hour10=%d hour18=%d hour23=%d hour7=%d wrap=%d next=%d start=%d arrived=%d "
        "dusk=%d night=%d advance=%d -> %s",
        h10 ? 1 : 0, h185 ? 1 : 0, h23 ? 1 : 0, h7 ? 1 : 0, h2 ? 1 : 0,
        nextOk ? 1 : 0, startOk ? 1 : 0, arrivedOk ? 1 : 0, duskOk ? 1 : 0,
        nightOk ? 1 : 0, advanceOk ? 1 : 0, pass ? "PASS" : "FAIL");
    report = buf;
    return pass;
}

} // namespace routine
