// Phase 5 L13b: NPC reactions to breaks, smoke and noise, panic/herd for
// animals, yield lines and throttled background updates. Headlessly testable,
// no renderer or SDL dependencies.
#pragma once

#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace reactions {

enum class StimulusKind { Break, Smoke, Noise, Fire, Damage };

struct Stimulus {
    StimulusKind kind = StimulusKind::Noise;
    glm::vec3 pos{0.0f};
    float radius = 10.0f;
    float strength = 1.0f;
};

enum class Mood { Calm, Alert, Challenge, Flee, Cower };

struct Agent {
    int id = 0;
    std::string name;
    glm::vec3 pos{0.0f};
    bool animal = false;   // animals panic, herd and avoid fire
    bool guard = false;    // guards challenge threats instead of fleeing
    float courage = 0.5f;  // 0..1, decides challenge vs flee on a break
    bool yielded = false;
    Mood mood = Mood::Calm;
    float moodUntil = 0.0f;
    glm::vec3 threat{0.0f};
    float nextUpdate = 0.0f;
};

struct Reaction {
    int agentId = 0;
    Mood mood = Mood::Calm;
    std::string text;      // spoken line, empty for animals/states without one
    glm::vec3 target{0.0f};
    bool move = false;     // walk/run toward target
    bool run = false;
    bool stop = false;
    bool yield = false;    // the agent yielded
    const char* clip = nullptr;
};

struct Config {
    float alertSeconds = 6.0f;
    float fleeSeconds = 8.0f;
    float challengeSeconds = 7.0f;
    float yieldDistance = 2.6f;       // player closer than this makes a fleeing agent yield
    float guardChallengeRadius = 9.0f;
    float panicSpreadRadius = 5.0f;   // a panicked animal panics its herd
    float backgroundInterval = 0.25f; // per-agent background update slot
    float loudNoise = 0.8f;
    float quietNoise = 0.5f;
};

class System {
public:
    explicit System(const Config& cfg = Config{});
    void clear();
    void setPlayerPosition(const glm::vec3& p);
    int addAgent(const Agent& a); // returns the agent index
    void setAgentPosition(int index, const glm::vec3& p);

    // A break / smoke / noise / fire / damage event at a world position.
    // Returns how many agents reacted directly (before herd spread).
    int notify(const Stimulus& s, float now);

    // Background update: only agents whose slot is due are evaluated; the
    // rest keep their state until their slot comes up (spread over frames).
    void update(float now);

    // Drain queued reactions (move/stop/clip/line/yield).
    std::vector<Reaction> poll();
    const std::vector<Agent>& agents() const { return agents_; }
    const Config& config() const { return cfg_; }
    int backgroundUpdatesLastTick() const { return lastBackgroundUpdates_; }

    static const char* moodName(Mood m);
    static const char* stimulusName(StimulusKind k);
    static bool selfTest(std::string& report);

private:
    Config cfg_;
    std::vector<Agent> agents_;
    std::vector<Reaction> queue_;
    glm::vec3 player_{0.0f};
    int lastBackgroundUpdates_ = 0;

    void respond(Agent& a, const Stimulus& s, float now);
    void setMood(Agent& a, Mood m, float now, float holdSeconds);
    void yieldIfCornered(Agent& a, float now);
    Reaction makeReaction(const Agent& a) const;
};

} // namespace reactions
