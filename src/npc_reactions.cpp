#include "npc_reactions.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace reactions {

namespace {

int moodRank(Mood m) {
    switch (m) {
        case Mood::Calm: return 0;
        case Mood::Alert: return 1;
        case Mood::Challenge: return 2;
        case Mood::Cower: return 3;
        case Mood::Flee: return 4;
    }
    return 0;
}

float horizontalDist(const glm::vec3& a, const glm::vec3& b) {
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

glm::vec3 horizontalAway(const glm::vec3& from, const glm::vec3& threat) {
    glm::vec3 d(from.x - threat.x, 0.0f, from.z - threat.z);
    const float len = std::sqrt(d.x * d.x + d.z * d.z);
    if (len < 1e-4f) return glm::vec3(0.0f, 0.0f, 1.0f);
    return d / len;
}

} // namespace

const char* System::moodName(Mood m) {
    switch (m) {
        case Mood::Calm: return "calm";
        case Mood::Alert: return "alert";
        case Mood::Challenge: return "challenge";
        case Mood::Flee: return "flee";
        case Mood::Cower: return "cower";
    }
    return "calm";
}

const char* System::stimulusName(StimulusKind k) {
    switch (k) {
        case StimulusKind::Break: return "break";
        case StimulusKind::Smoke: return "smoke";
        case StimulusKind::Noise: return "noise";
        case StimulusKind::Fire: return "fire";
        case StimulusKind::Damage: return "damage";
    }
    return "noise";
}

System::System(const Config& cfg) : cfg_(cfg) {}

void System::clear() {
    agents_.clear();
    queue_.clear();
    lastBackgroundUpdates_ = 0;
}

void System::setPlayerPosition(const glm::vec3& p) {
    player_ = p;
}

int System::addAgent(const Agent& a) {
    Agent copy = a;
    if (copy.id == 0) {
        int maxId = 0;
        for (const Agent& existing : agents_) maxId = std::max(maxId, existing.id);
        copy.id = maxId + 1;
    }
    agents_.push_back(std::move(copy));
    return static_cast<int>(agents_.size() - 1);
}

void System::setAgentPosition(int index, const glm::vec3& p) {
    if (index < 0 || static_cast<size_t>(index) >= agents_.size()) return;
    agents_[static_cast<size_t>(index)].pos = p;
}

void System::setMood(Agent& a, Mood m, float now, float holdSeconds) {
    const bool expired = a.mood == Mood::Calm || now >= a.moodUntil;
    if (!expired && moodRank(m) < moodRank(a.mood)) return;
    a.mood = m;
    a.moodUntil = now + holdSeconds;
}

Reaction System::makeReaction(const Agent& a) const {
    Reaction r;
    r.agentId = a.id;
    r.mood = a.mood;
    const glm::vec3 away = horizontalAway(a.pos, a.threat);
    switch (a.mood) {
        case Mood::Flee:
            r.move = true;
            r.run = true;
            r.clip = "run";
            r.target = glm::vec3(a.pos.x + away.x * 5.0f, a.pos.y, a.pos.z + away.z * 5.0f);
            break;
        case Mood::Challenge:
            r.move = true;
            r.run = true;
            r.clip = "run";
            r.target = glm::vec3(a.threat.x + away.x * 1.8f, a.threat.y,
                a.threat.z + away.z * 1.8f);
            break;
        case Mood::Alert:
            r.clip = "idle";
            break;
        case Mood::Cower:
            r.stop = true;
            r.clip = "cower";
            break;
        case Mood::Calm:
            r.stop = true;
            r.clip = "idle";
            break;
    }
    return r;
}

void System::yieldIfCornered(Agent& a, float now) {
    if (a.animal || a.yielded) return;
    if (a.mood != Mood::Flee && a.mood != Mood::Cower) return;
    if (horizontalDist(player_, a.pos) > cfg_.yieldDistance) return;
    a.yielded = true;
    a.mood = Mood::Cower;
    a.moodUntil = now + cfg_.alertSeconds;
    Reaction r = makeReaction(a);
    r.yield = true;
    r.stop = true;
    r.move = false;
    r.run = false;
    r.text = "I yield! Enough!";
    queue_.push_back(std::move(r));
}

void System::respond(Agent& a, const Stimulus& s, float now) {
    const float dist = horizontalDist(a.pos, s.pos);
    if (dist > s.radius) return;
    const Mood beforeMood = a.mood;
    const float beforeUntil = a.moodUntil;
    std::string text;
    bool fleeText = false;
    switch (s.kind) {
        case StimulusKind::Break:
            a.threat = s.pos;
            if (a.animal) {
                setMood(a, Mood::Flee, now, cfg_.fleeSeconds);
            } else if (a.guard && a.courage >= 0.5f && dist <= cfg_.guardChallengeRadius) {
                setMood(a, Mood::Challenge, now, cfg_.challengeSeconds);
                text = "Hold! What is the meaning of this?";
            } else {
                setMood(a, Mood::Flee, now, cfg_.fleeSeconds);
                fleeText = true;
                text = "The wall is coming down!";
            }
            break;
        case StimulusKind::Smoke:
        case StimulusKind::Fire:
            a.threat = s.pos;
            setMood(a, Mood::Flee, now, cfg_.fleeSeconds);
            fleeText = !a.animal;
            text = s.kind == StimulusKind::Fire ? "Fire! Get out!" : "Smoke! Get out!";
            break;
        case StimulusKind::Noise:
            if (a.animal) {
                if (s.strength >= cfg_.loudNoise) {
                    a.threat = s.pos;
                    setMood(a, Mood::Flee, now, cfg_.fleeSeconds);
                }
            } else if (s.strength >= cfg_.loudNoise) {
                a.threat = s.pos;
                if (a.guard && a.courage >= 0.5f && dist <= cfg_.guardChallengeRadius * 0.75f) {
                    setMood(a, Mood::Challenge, now, cfg_.challengeSeconds);
                    text = "Hold! Who goes there?";
                } else {
                    setMood(a, Mood::Alert, now, cfg_.alertSeconds);
                    text = "What was that?";
                }
            } else if (s.strength >= cfg_.quietNoise) {
                a.threat = s.pos;
                setMood(a, Mood::Alert, now, cfg_.alertSeconds);
                text = "What was that?";
            }
            break;
        case StimulusKind::Damage:
            a.threat = s.pos;
            if (a.animal) {
                setMood(a, Mood::Flee, now, cfg_.fleeSeconds);
            } else if (a.guard) {
                setMood(a, Mood::Challenge, now, cfg_.challengeSeconds);
                text = "Guards! To arms!";
            } else {
                setMood(a, Mood::Flee, now, cfg_.fleeSeconds);
                fleeText = true;
                text = "Help! I am hurt!";
            }
            break;
    }
    if (a.mood == beforeMood && a.moodUntil == beforeUntil) return;
    Reaction r = makeReaction(a);
    if (a.animal) text.clear();
    else if (!fleeText && a.mood == Mood::Flee) text.clear();
    r.text = text;
    queue_.push_back(std::move(r));
    if (a.mood == Mood::Flee) yieldIfCornered(a, now);
}

int System::notify(const Stimulus& s, float now) {
    int direct = 0;
    std::vector<size_t> panicked;
    for (size_t i = 0; i < agents_.size(); ++i) {
        Agent& a = agents_[i];
        if (horizontalDist(a.pos, s.pos) > s.radius) continue;
        const Mood beforeMood = a.mood;
        const float beforeUntil = a.moodUntil;
        respond(a, s, now);
        if (a.mood == beforeMood && a.moodUntil == beforeUntil) continue;
        ++direct;
        if (a.animal && a.mood == Mood::Flee) panicked.push_back(i);
    }
    // Herd panic: a panicked animal panics calm animals near it.
    for (size_t idx : panicked) {
        const glm::vec3 centre = agents_[idx].pos;
        const glm::vec3 threat = agents_[idx].threat;
        for (Agent& other : agents_) {
            if (!other.animal || other.mood == Mood::Flee) continue;
            if (horizontalDist(other.pos, centre) > cfg_.panicSpreadRadius) continue;
            other.threat = threat;
            setMood(other, Mood::Flee, now, cfg_.fleeSeconds);
            if (other.mood == Mood::Flee) queue_.push_back(makeReaction(other));
        }
    }
    return direct;
}

void System::update(float now) {
    lastBackgroundUpdates_ = 0;
    for (Agent& a : agents_) {
        if (a.nextUpdate > now) continue;
        a.nextUpdate = now + cfg_.backgroundInterval;
        ++lastBackgroundUpdates_;
        if (a.mood != Mood::Calm && now >= a.moodUntil) {
            a.mood = Mood::Calm;
            Reaction r = makeReaction(a);
            queue_.push_back(std::move(r));
        } else if (a.mood == Mood::Flee || a.mood == Mood::Cower) {
            yieldIfCornered(a, now);
        }
    }
}

std::vector<Reaction> System::poll() {
    std::vector<Reaction> out = std::move(queue_);
    queue_.clear();
    return out;
}

bool System::selfTest(std::string& report) {
    std::ostringstream out;
    bool pass = true;
    auto check = [&](const char* name, bool ok) {
        out << name << "=" << (ok ? 1 : 0) << " ";
        pass = pass && ok;
    };

    // 1. A break next to a civilian sends it running away; a far agent stays calm.
    {
        System sys;
        sys.setPlayerPosition(glm::vec3(0.0f, 0.0f, 50.0f));
        Agent civ;
        civ.id = 1;
        civ.pos = glm::vec3(0.0f, 0.0f, 0.0f);
        sys.addAgent(civ);
        Agent far;
        far.id = 2;
        far.pos = glm::vec3(40.0f, 0.0f, 0.0f);
        sys.addAgent(far);
        const int affected = sys.notify({StimulusKind::Break, glm::vec3(1.0f, 0.0f, 0.0f), 8.0f, 1.0f},
            0.0f);
        const auto rs = sys.poll();
        bool flee = sys.agents()[0].mood == Mood::Flee;
        bool movedAway = false;
        bool ran = false;
        for (const Reaction& r : rs) {
            if (r.agentId == 1 && r.move) {
                movedAway = r.target.x < -1.0f;
                ran = r.run;
            }
        }
        check("break_flee", affected == 1 && flee && movedAway && ran &&
            sys.agents()[1].mood == Mood::Calm);
    }

    // 2. A guard challenges the break point instead of fleeing.
    {
        System sys;
        sys.setPlayerPosition(glm::vec3(0.0f, 0.0f, 50.0f));
        Agent guard;
        guard.id = 1;
        guard.guard = true;
        guard.courage = 0.8f;
        guard.pos = glm::vec3(0.0f, 0.0f, 0.0f);
        sys.addAgent(guard);
        sys.notify({StimulusKind::Break, glm::vec3(2.0f, 0.0f, 0.0f), 8.0f, 1.0f}, 0.0f);
        const auto rs = sys.poll();
        bool challenge = sys.agents()[0].mood == Mood::Challenge;
        bool approach = false;
        bool spoke = false;
        for (const Reaction& r : rs) {
            if (r.agentId == 1 && r.move) {
                approach = std::fabs(r.target.x - 0.2f) < 0.05f && r.target.z < 0.05f;
                spoke = !r.text.empty();
            }
        }
        check("guard_challenge", challenge && approach && spoke);
    }

    // 3. Panic spreads through a herd of animals.
    {
        System sys;
        Agent a1;
        a1.id = 1;
        a1.animal = true;
        a1.pos = glm::vec3(0.0f, 0.0f, 0.0f);
        Agent a2;
        a2.id = 2;
        a2.animal = true;
        a2.pos = glm::vec3(4.0f, 0.0f, 0.0f);
        Agent a3;
        a3.id = 3;
        a3.animal = true;
        a3.pos = glm::vec3(30.0f, 0.0f, 0.0f);
        sys.addAgent(a1);
        sys.addAgent(a2);
        sys.addAgent(a3);
        sys.notify({StimulusKind::Break, glm::vec3(-1.0f, 0.0f, 0.0f), 3.0f, 1.0f}, 0.0f);
        check("herd_panic", sys.agents()[0].mood == Mood::Flee &&
            sys.agents()[1].mood == Mood::Flee && sys.agents()[2].mood == Mood::Calm);
    }

    // 4. Smoke makes a human leave the smoky area.
    {
        System sys;
        sys.setPlayerPosition(glm::vec3(0.0f, 0.0f, 50.0f));
        Agent civ;
        civ.id = 1;
        civ.pos = glm::vec3(0.0f, 0.0f, 0.0f);
        sys.addAgent(civ);
        sys.notify({StimulusKind::Smoke, glm::vec3(1.0f, 0.0f, 0.0f), 6.0f, 0.8f}, 0.0f);
        const auto rs = sys.poll();
        bool leave = sys.agents()[0].mood == Mood::Flee;
        for (const Reaction& r : rs) {
            if (r.agentId == 1 && r.move) leave = leave && r.target.x < -1.0f && r.run;
        }
        check("smoke_leave", leave);
    }

    // 5. A quiet noise is ignored; a loud noise puts a civilian on alert.
    {
        System sys;
        sys.setPlayerPosition(glm::vec3(0.0f, 0.0f, 50.0f));
        Agent civ;
        civ.id = 1;
        civ.pos = glm::vec3(0.0f, 0.0f, 0.0f);
        sys.addAgent(civ);
        sys.notify({StimulusKind::Noise, glm::vec3(2.0f, 0.0f, 0.0f), 6.0f, 0.4f}, 0.0f);
        const bool quietIgnored = sys.agents()[0].mood == Mood::Calm;
        sys.notify({StimulusKind::Noise, glm::vec3(2.0f, 0.0f, 0.0f), 6.0f, 0.9f}, 0.0f);
        const bool alerted = sys.agents()[0].mood == Mood::Alert;
        check("noise_alert", quietIgnored && alerted);
    }

    // 6. A fleeing person yields once when the player closes in, and stops.
    {
        System sys;
        sys.setPlayerPosition(glm::vec3(0.0f, 0.0f, 0.0f));
        Agent civ;
        civ.id = 1;
        civ.pos = glm::vec3(0.0f, 0.0f, 0.0f);
        sys.addAgent(civ);
        sys.notify({StimulusKind::Break, glm::vec3(0.0f, 0.0f, 1.0f), 8.0f, 1.0f}, 0.0f);
        const auto rs = sys.poll();
        bool yielded = false;
        bool stopped = false;
        bool line = false;
        for (const Reaction& r : rs) {
            if (r.agentId == 1 && r.yield) {
                yielded = true;
                stopped = r.stop && !r.move;
                line = r.text == "I yield! Enough!";
            }
        }
        const bool cower = sys.agents()[0].mood == Mood::Cower;
        sys.update(0.3f);
        const auto rs2 = sys.poll();
        bool repeated = false;
        for (const Reaction& r : rs2) {
            if (r.agentId == 1 && r.yield) repeated = true;
        }
        check("yield_once", yielded && stopped && line && cower && !repeated &&
            sys.agents()[0].yielded);
    }

    // 7. Background updates touch only agents whose slot is due.
    {
        System sys;
        sys.setPlayerPosition(glm::vec3(0.0f, 0.0f, 50.0f));
        for (int i = 0; i < 8; ++i) {
            Agent a;
            a.id = i + 1;
            a.pos = glm::vec3(static_cast<float>(i) * 2.0f, 0.0f, 0.0f);
            sys.addAgent(a);
        }
        sys.update(0.0f);
        const int first = sys.backgroundUpdatesLastTick();
        sys.update(0.1f);
        const int second = sys.backgroundUpdatesLastTick();
        sys.update(0.25f);
        const int third = sys.backgroundUpdatesLastTick();
        check("background", first == 8 && second == 0 && third == 8);
    }

    // 8. Mood recovers to calm after its timer expires and stops the agent.
    {
        System sys;
        sys.setPlayerPosition(glm::vec3(0.0f, 0.0f, 50.0f));
        Agent civ;
        civ.id = 1;
        civ.pos = glm::vec3(0.0f, 0.0f, 0.0f);
        sys.addAgent(civ);
        sys.notify({StimulusKind::Noise, glm::vec3(2.0f, 0.0f, 0.0f), 6.0f, 0.9f}, 0.0f);
        sys.poll();
        sys.update(0.3f);
        const bool stillAlert = sys.agents()[0].mood == Mood::Alert;
        sys.update(6.5f);
        const auto rs = sys.poll();
        bool stopped = false;
        for (const Reaction& r : rs) {
            if (r.agentId == 1 && r.mood == Mood::Calm && r.stop) stopped = true;
        }
        check("calm_recover", stillAlert && sys.agents()[0].mood == Mood::Calm && stopped);
    }

    out << "-> " << (pass ? "PASS" : "FAIL");
    report = out.str();
    return pass;
}

} // namespace reactions
