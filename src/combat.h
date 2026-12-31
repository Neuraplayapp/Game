// Phase 5 combat core: player/enemy combat state, 2.2 m melee sweep,
// timed parry, stagger, dodge i-frames, hit-stop and health/stamina.
// Headlessly testable: no renderer or SDL dependencies.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace combat {

constexpr float kMeleeRange = 2.2f;
constexpr float kMeleeHalfAngleDeg = 70.0f;
constexpr float kMeleeVerticalReach = 1.4f;
constexpr float kMeleePointBlankRadius = 0.35f;
constexpr float kDistanceEps = 1e-3f;
constexpr float kWorldStrikeImpulseScale = 0.9f;
constexpr float kWorldStrikeMinMass = 0.2f;
constexpr float kAttackImpactDelay = 0.24f;
constexpr float kKickImpactDelay = 0.20f;
constexpr float kAttackActionTime = 0.58f;
constexpr float kKickActionTime = 0.45f;
constexpr float kDodgeActionTime = 0.50f;
constexpr float kParryWindow = 0.22f;
constexpr float kStaggerDuration = 1.2f;
constexpr float kHitStaggerDuration = 0.32f;
constexpr float kDodgeIFrameDuration = 0.35f;
constexpr float kHitStopDuration = 0.07f;
constexpr float kGuardBreakDuration = 0.6f;
constexpr float kComboResetTime = 1.4f;
constexpr float kMaxHealth = 100.0f;
constexpr float kMaxStamina = 100.0f;
constexpr float kStaminaAttack = 12.0f;
constexpr float kStaminaKick = 15.0f;
constexpr float kStaminaDodge = 18.0f;
constexpr float kStaminaBlockHit = 10.0f;
constexpr float kStaminaRegenPerSecond = 20.0f;
constexpr float kBlockedDamageScale = 0.15f;
constexpr float kArmedDamage = 28.0f;
constexpr float kUnarmedDamage = 12.0f;
constexpr float kKickDamage = 35.0f;
constexpr float kEnemyCounterDamage = 18.0f;

enum class Action {
    None,
    Attack,
    Kick,
    Dodge,
};

struct FighterState {
    float health = kMaxHealth;
    float stamina = kMaxStamina;
    bool armed = false;
    bool blocking = false;
    bool alive = true;
    float blockStartedAt = -1e9f;
    float actionStartedAt = -1e9f;
    float actionEndsAt = -1e9f;
    float impactAt = -1e9f;
    bool impactPending = false;
    float lastAttackAt = -1e9f;
    float staggerUntil = -1e9f;
    float iframeUntil = -1e9f;
    float hitStopUntil = -1e9f;
    float guardBreakUntil = -1e9f;
    float lastHitAt = -1e9f;
    int comboIndex = 0;
    Action action = Action::None;
};

struct TickResult {
    bool impactDue = false;
    bool actionEnded = false;
    bool hitStopEnded = false;
    bool staggerEnded = false;
};

struct SweepTarget {
    glm::vec3 pos{0.0f};
    bool blocking = false;
    bool alive = true;
    bool armed = false;
    float blockStartedAt = -1e9f;
    float iframeUntil = -1e9f;
    float guardBreakUntil = -1e9f;
};

struct SweepResult {
    bool hit = false;
    bool inRange = false;
    bool inCone = false;
    bool blocked = false;
    bool parried = false;
    bool guardBroken = false;
    bool targetDodged = false;
    bool attackerStaggered = false;
    bool targetStaggered = false;
    float distance = 0.0f;
    float angleDeg = 0.0f;
    float damage = 0.0f;
    float hitStopUntil = -1e9f;
    float staggerUntil = -1e9f;
};

struct IncomingResult {
    bool hit = false;
    bool blocked = false;
    bool parried = false;
    bool dodged = false;
    bool guardBroken = false;
    float damage = 0.0f;
    float hitStopUntil = -1e9f;
};

void reset(FighterState& f);
bool canAct(const FighterState& f, float now);
bool isStaggered(const FighterState& f, float now);
bool isInvulnerable(const FighterState& f, float now);
bool isGuardBroken(const FighterState& f, float now);
bool inHitStop(const FighterState& f, float now);
bool isParryActive(bool blocking, float blockStartedAt, float now);

// Starts an attack. Returns false and leaves the state untouched when the
// fighter cannot act, has no stamina or is already mid-action.
bool startAttack(FighterState& f, float now, bool armed, std::string& outClip);
bool startKick(FighterState& f, float now, std::string& outClip);
bool startDodge(FighterState& f, float now, std::string& outClip);
void setBlocking(FighterState& f, bool held, float now);

// Advances timers. Reports the single frame the attack / kick reaches its
// impact apex and when actions, hit-stop and stagger expire.
TickResult tick(FighterState& f, float now, float dt);

// Resolves a 2.2 m, 140-degree horizontal melee sweep at the impact apex.
SweepResult resolveMelee(const FighterState& attacker, const glm::vec3& attackerPos,
    const glm::vec3& attackerForward, const SweepTarget& target, float now, bool kick);

// Resolves an incoming strike against a defender (parry outer window, normal
// block, dodge i-frames, or full damage). Mutates the defender's health,
// stamina, stagger and hit-stop.
IncomingResult applyIncomingAttack(FighterState& defender, float damage,
    bool attackerBlocked, float now);

const char* actionName(Action action);

// ---- L9b combat polish: clash sparks and transient light ----
struct SparkStreak {
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    float age = 0.0f;
    float life = 0.32f;
    float length = 0.16f;
    float intensity = 1.0f;
};

struct ClashEffect {
    std::vector<SparkStreak> sparks;
    glm::vec3 lightPos{0.0f};
    glm::vec3 lightColor{1.0f, 0.72f, 0.38f};
    float lightPeak = 0.0f;
    float lightStartedAt = -1e9f;
    float lightDuration = 0.18f;
    float lastBurstAt = -1e9f;
    int burstCount = 0;
};

// Spawns a burst of short spark streaks and a transient clash light.
void spawnClash(ClashEffect& fx, const glm::vec3& position,
    const glm::vec3& incomingDir, float now, int sparkCount = 14);
// Advances spark streaks and the light decay. Returns true while anything is active.
bool updateClash(ClashEffect& fx, float now, float dt);
float clashLightCurrent(const ClashEffect& fx, float now);
size_t activeSparkCount(const ClashEffect& fx, float now);

// ---- L9b combat AI director ----
enum class DirectorIntent {
    Idle,
    Approach,
    Attack,
    Block,
    Parry,
    Retreat,
    Circle,
};

struct DirectorState {
    float aggression = 0.6f;
    float preferredRange = 1.8f;
    float decisionInterval = 0.35f;
    float nextDecisionAt = -1e9f;
    float attackCooldown = 0.75f;
    float lastAttackAt = -1e9f;
    bool sparring = true;
    int decisionCount = 0;
    DirectorIntent intent = DirectorIntent::Idle;
};

DirectorIntent updateDirector(DirectorState& d, const FighterState& self,
    const FighterState& target, float distance, bool targetAttacking, float now);
const char* intentName(DirectorIntent intent);

// ---- L9b world-body hit reactions ----
struct WorldStrikeTarget {
    bool present = false;
    glm::vec3 pos{0.0f};
    float radius = 0.5f;
    float mass = 1.0f;
};

struct WorldStrikeResult {
    bool hit = false;
    bool inRange = false;
    bool inCone = false;
    float distance = 0.0f;
    float angleDeg = 0.0f;
    float impulse = 0.0f;
    glm::vec3 point{0.0f};
};

WorldStrikeResult resolveWorldStrike(const FighterState& attacker,
    const glm::vec3& attackerPos, const glm::vec3& attackerForward,
    const WorldStrikeTarget& target, float now, bool kick);

// ---- L9c pinning and carrying ----
constexpr float kMaxOneHandMass = 18.0f;
constexpr float kMaxTwoHandMass = 38.0f;
constexpr float kMaxDragMass = 85.0f;
constexpr float kCarryOneHandSpeedScale = 0.88f;
constexpr float kCarryTwoHandSpeedScale = 0.62f;
constexpr float kCarryDragSpeedScale = 0.40f;
constexpr float kCarryDragStaminaPerSecond = 4.0f;
constexpr float kCarryTwoHandStaminaPerSecond = 1.5f;
constexpr float kCarryThrowStamina = 16.0f;
constexpr float kThrowMinSpeed = 4.5f;
constexpr float kThrowMaxSpeed = 11.0f;
constexpr float kPinMassThreshold = 8.0f;
constexpr float kPinEscapeDuration = 0.55f;
constexpr float kPinMaxDuration = 5.0f;
constexpr float kPinPushOffStrength = 3.0f;

enum class CarryMode {
    None,
    OneHand,
    TwoHands,
    Drag,
};

struct CarryState {
    CarryMode mode = CarryMode::None;
    float mass = 0.0f;
    float startedAt = -1e9f;
    float staminaDrained = 0.0f;
    bool slowed = false;
    bool canThrow = false;
};

enum class PinRelease {
    None,
    Lifted,
    Broken,
    PushedOff,
    Escaped,
    TimedOut,
};

struct PinState {
    bool pinned = false;
    float since = -1e9f;
    float loadMass = 0.0f;
    float escapeProgress = 0.0f;
    int escapeCount = 0;
    PinRelease lastRelease = PinRelease::None;
};

struct ThrowResult {
    bool thrown = false;
    float speed = 0.0f;
    float damage = 0.0f;
    float impulse = 0.0f;
    glm::vec3 velocity{0.0f};
};

CarryMode carryModeForMass(float mass);
bool startCarry(CarryState& c, const FighterState& f, float mass, float now);
void stopCarry(CarryState& c);
float carrySpeedScale(const CarryState& c);
// Advances stamina drain. Returns false when stamina runs out and the load drops.
bool updateCarry(CarryState& c, FighterState& f, float now, float dt);
ThrowResult throwCarried(CarryState& c, FighterState& f, const glm::vec3& dir, float now);
const char* carryModeName(CarryMode mode);

// Pinning: a trapped character is held until the load is lifted, broken or
// pushed off, or until the escape action / time limit frees them.
bool applyPinLoad(PinState& p, float mass, float now);
// Advances escape progress and the safety time limit. Returns true when the
// pin is still active; false once released (see lastRelease).
bool updatePin(PinState& p, float now, float dt, bool escapeHeld);
PinRelease releasePin(PinState& p, PinRelease reason, float now);
const char* pinReleaseName(PinRelease reason);

// ---- P5-2: 3D swept melee (multi-target, line of sight, directional block) ----
constexpr float kSweepSphereRadius = 0.28f; // swept sphere radius at the swing plane
constexpr float kAttackSweepHeight = 1.15f; // swing plane above the attacker's feet
constexpr float kKickSweepHeight = 0.85f;
constexpr float kBlockFacingDeg = 80.0f;     // blocking only covers the front arc
constexpr float kDefaultCapsuleHeight = 1.8f;
constexpr float kDefaultCapsuleRadius = 0.35f;
constexpr float kMeleeWorldForceScale = 2.2f; // melee damage -> fracture force

// Capsule hitbox for one target (NPC or breakable world body).
struct MeleeCollider {
    int id = -1;                 // caller id (-1 = NPC, >= 0 = body index)
    glm::vec3 base{0.0f};        // feet / bottom centre
    float height = kDefaultCapsuleHeight;
    float radius = kDefaultCapsuleRadius;
    float mass = 75.0f;
    bool alive = true;
    bool blocking = false;
    bool armed = false;
    float facingYawRad = 0.0f;   // forward = (sin(yaw), 0, cos(yaw))
    float blockStartedAt = -1e9f;
    float iframeUntil = -1e9f;
    float guardBreakUntil = -1e9f;
    float damageScale = 1.0f;    // armour / material profile multiplier
};

// Segment occlusion test: returns true when solid geometry blocks `from`->`to`.
// `targetId` is the collider id being tested so a caller can ignore that body.
using OcclusionFn = std::function<bool(const glm::vec3& from, const glm::vec3& to, int targetId)>;

struct MeleeSweepParams {
    glm::vec3 attackerPos{0.0f};                    // attacker feet
    glm::vec3 attackerForward{0.0f, 0.0f, 1.0f};
    bool attackerArmed = true;
    bool kick = false;
    float now = 0.0f;
    float reachScale = 1.0f;
};

struct MeleeHit {
    int index = -1;
    int id = -1;
    float distance = 0.0f;
    float angleDeg = 0.0f;
    float damage = 0.0f;
    bool blocked = false;
    bool parried = false;
    bool guardBroken = false;
    bool dodged = false;
    bool staggered = false;
    bool attackerStaggered = false;
    bool occluded = false;
    float staggerUntil = -1e9f;
    float hitStopUntil = -1e9f;
    glm::vec3 point{0.0f};
};

struct MeleeSweepResult {
    int considered = 0;
    int inReachCount = 0;  // in range + cone, before occlusion
    int hitCount = 0;      // in reach, visible and not dodged
    int occludedCount = 0; // in reach but blocked by world geometry
    bool attackerStaggered = false;
    std::vector<MeleeHit> hits; // nearest first
};

// Sweeps a sphere along the melee arc at the swing height, tests every capsule
// collider (vertical span, reach and cone), drops targets behind world geometry
// through `occluded`, and resolves directional block / parry per target.
MeleeSweepResult resolveMeleeSweep(const MeleeSweepParams& params,
    const std::vector<MeleeCollider>& colliders, const OcclusionFn& occluded = OcclusionFn());

// Pure self-test for the swept resolver (range, cone, capsule height, occlusion,
// directional block, parry, guard break, dodge, multi-target order, determinism).
bool meleeSelfTest(std::string& report);

} // namespace combat
