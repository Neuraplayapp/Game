// What the player's body is doing, once, for both views.
//
// Player holds the current action (door, pick-up, ...), crouch, knee bend and their timing.
// First person reads it as camera and hand movement, third person as a pose laid over whatever
// the character is already playing. Both therefore show the same thing at the same moment.
//
// pose() needs only joint names, so it works for characters with a clip library, for those
// without one, and for any new humanoid.
#pragma once

#include <glm/glm.hpp>

#include <functional>
#include <vector>

struct RiggedModel;

namespace motion {

enum class Act { None, Door, PickUp, Harvest, Drink };

class Player {
public:
    // The effect runs when the hand gets there, not on the key press.
    void start(Act act, const glm::vec3& target, std::function<void()> effect);
    void cancel(); // runs an effect that has not happened yet, then stops
    void jumped();
    void landed(float fallSpeed); // m/s, positive downward
    void update(float dt, bool crouching);
    void reset();

    bool busy() const { return act_ != Act::None; }
    Act act() const { return act_; }
    float reach() const;   // 0..1, 1 when the hand is on it
    float bend() const;    // 0..1, how far the body goes down for it
    float crouch() const { return crouch_; }
    float knees() const { return knees_; }  // 0..1, spring from take-off and landing
    const glm::vec3& target() const { return target_; }
    // Height the eye loses, as a share of standing eye height.
    float eyeDrop() const;

private:
    Act act_ = Act::None;
    float time_ = 0.0f;
    float duration_ = 0.0f;
    float contact_ = 0.0f;
    bool done_ = true;
    glm::vec3 target_{0.0f};
    std::function<void()> effect_;
    float crouch_ = 0.0f;
    float knees_ = 0.0f;
    float kneeVel_ = 0.0f;
};

enum class Hold {
    None,
    TwoHanded, // pick, spade, axe, hammer, hoe
    OneHanded, // bucket, stick
    Blade,     // sword, mace, dagger: the right hand, the left one stays free for a shield
};

struct Held {
    Hold hold = Hold::None;
    float rightGrip = 0.0f; // along the handle, in the tool's own frame (+Y toward the head)
    float leftGrip = 0.3f;
    int faceAxis = 0;       // axis the working end points along: 0 = x, 2 = z
    float faceSign = 1.0f;
    float headSign = 1.0f;  // -1: the working end is at -Y (a spade)
};

struct Body {
    float crouch = 0.0f;
    float knees = 0.0f;
    float air = 0.0f;       // 0..1 off the ground
    float reach = 0.0f;
    float bend = 0.0f;
    glm::vec3 reachAt{0.0f}; // world
    float roll = -1.0f;     // 0..1 through a roll, < 0 none
    float swing = -1.0f;    // 0..1 through a swing, < 0 none
    float windup = 0.22f;   // the first-person tool spec's fractions
    float strike = 0.42f;
    float settle = 0.56f;
    float run = 0.0f;
    float phase = 0.0f;     // walk cycle, for the arms that carry something
    bool guard = false;
    Held held;
    bool shield = false;
    bool fistRight = false;  // close the fingers only: a clip already moves the arm
    bool fistLeft = false;
};

struct Placed {
    bool tool = false;
    glm::mat4 toolModel{1.0f};  // tool frame -> character model space
    bool shield = false;
    glm::mat4 shieldModel{1.0f};
};

// Lays the body over a posed skeleton. bodyXf: model space -> world.
Placed pose(const RiggedModel& rig, std::vector<glm::mat4>& skin, const glm::mat4& bodyXf, const Body& body);

} // namespace motion
