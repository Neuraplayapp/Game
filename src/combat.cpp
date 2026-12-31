#include "combat.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace combat {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTimeEps = 1e-4f;

glm::vec3 horizontalForward(const glm::vec3& fwd) {
    glm::vec3 flat(fwd.x, 0.0f, fwd.z);
    const float len = glm::length(flat);
    if (len < 1e-5f) return glm::vec3(0.0f, 0.0f, 1.0f);
    return flat / len;
}
} // namespace

void reset(FighterState& f) {
    f = FighterState{};
}

bool isStaggered(const FighterState& f, float now) {
    return now < f.staggerUntil;
}

bool isInvulnerable(const FighterState& f, float now) {
    return now < f.iframeUntil;
}

bool isGuardBroken(const FighterState& f, float now) {
    return now < f.guardBreakUntil;
}

bool inHitStop(const FighterState& f, float now) {
    return now < f.hitStopUntil;
}

bool isParryActive(bool blocking, float blockStartedAt, float now) {
    if (!blocking) return false;
    const float elapsed = now - blockStartedAt;
    return elapsed >= -kTimeEps && elapsed <= kParryWindow + kTimeEps;
}

bool canAct(const FighterState& f, float now) {
    if (!f.alive) return false;
    if (isStaggered(f, now) || isGuardBroken(f, now) || inHitStop(f, now)) return false;
    if (f.action != Action::None && now < f.actionEndsAt) return false;
    return true;
}

bool startAttack(FighterState& f, float now, bool armed, std::string& outClip) {
    if (!canAct(f, now)) return false;
    if (f.stamina < kStaminaAttack - kTimeEps) return false;
    if (now - f.lastAttackAt > kComboResetTime) f.comboIndex = 0;
    f.armed = armed;
    if (armed) {
        static const char* kSlashes[] = {"slash1", "slash2", "slash3", "slash4", "slash5"};
        const int count = 5;
        const int idx = f.comboIndex % count;
        outClip = kSlashes[idx];
        f.comboIndex = (idx + 1) % count;
    } else {
        static const char* kPunches[] = {"punch1", "punch2", "punch3"};
        const int count = 3;
        const int idx = f.comboIndex % count;
        outClip = kPunches[idx];
        f.comboIndex = (idx + 1) % count;
    }
    f.action = Action::Attack;
    f.actionStartedAt = now;
    f.actionEndsAt = now + kAttackActionTime;
    f.impactAt = now + kAttackImpactDelay;
    f.impactPending = true;
    f.lastAttackAt = now;
    f.stamina = std::max(0.0f, f.stamina - kStaminaAttack);
    f.blocking = false;
    return true;
}

bool startKick(FighterState& f, float now, std::string& outClip) {
    if (!canAct(f, now)) return false;
    if (!f.armed) return false;
    if (f.stamina < kStaminaKick - kTimeEps) return false;
    f.action = Action::Kick;
    f.actionStartedAt = now;
    f.actionEndsAt = now + kKickActionTime;
    f.impactAt = now + kKickImpactDelay;
    f.impactPending = true;
    f.stamina = std::max(0.0f, f.stamina - kStaminaKick);
    f.blocking = false;
    outClip = "swordKick";
    return true;
}

bool startDodge(FighterState& f, float now, std::string& outClip) {
    if (!canAct(f, now)) return false;
    if (f.stamina < kStaminaDodge - kTimeEps) return false;
    f.action = Action::Dodge;
    f.actionStartedAt = now;
    f.actionEndsAt = now + kDodgeActionTime;
    f.impactAt = -1e9f;
    f.impactPending = false;
    f.iframeUntil = now + kDodgeIFrameDuration;
    f.stamina = std::max(0.0f, f.stamina - kStaminaDodge);
    f.blocking = false;
    outClip = "roll";
    return true;
}

void setBlocking(FighterState& f, bool held, float now) {
    if (!held) {
        f.blocking = false;
        return;
    }
    if (f.blocking) return;
    if (!canAct(f, now)) return;
    f.blocking = true;
    f.blockStartedAt = now;
}

TickResult tick(FighterState& f, float now, float dt) {
    TickResult r;
    if (f.hitStopUntil > -1e8f && now >= f.hitStopUntil) {
        f.hitStopUntil = -1e9f;
        r.hitStopEnded = true;
    }
    if (f.staggerUntil > -1e8f && now >= f.staggerUntil) {
        f.staggerUntil = -1e9f;
        r.staggerEnded = true;
    }
    if (f.guardBreakUntil > -1e8f && now >= f.guardBreakUntil) {
        f.guardBreakUntil = -1e9f;
    }
    if (f.impactPending && now >= f.impactAt) {
        f.impactPending = false;
        f.impactAt = -1e9f;
        r.impactDue = true;
    }
    if (f.action != Action::None && now >= f.actionEndsAt) {
        f.action = Action::None;
        f.impactPending = false;
        r.actionEnded = true;
    }
    const float safeDt = std::max(dt, 0.0f);
    if (f.alive && !f.blocking && !isStaggered(f, now) && !inHitStop(f, now) &&
        f.action == Action::None) {
        f.stamina = std::min(kMaxStamina, f.stamina + kStaminaRegenPerSecond * safeDt);
    }
    if (f.health <= 0.0f) {
        f.health = 0.0f;
        f.alive = false;
        f.blocking = false;
    }
    return r;
}

SweepResult resolveMelee(const FighterState& attacker, const glm::vec3& attackerPos,
    const glm::vec3& attackerForward, const SweepTarget& target, float now, bool kick) {
    SweepResult out;
    if (!attacker.alive || !target.alive) return out;

    const glm::vec3 delta = target.pos - attackerPos;
    const float dx = delta.x;
    const float dz = delta.z;
    out.distance = std::sqrt(dx * dx + dz * dz);
    // Horizontal reach is the 2.2 m sweep; vertical reach is a shorter arm tolerance
    // so targets far above or below the attacker are not caught by the sweep.
    out.inRange = out.distance <= kMeleeRange + kDistanceEps &&
        std::fabs(delta.y) <= kMeleeVerticalReach + kDistanceEps;

    const glm::vec3 dir = horizontalForward(attackerForward);
    const glm::vec3 toTarget = (out.distance > 1e-4f)
        ? glm::vec3(dx / out.distance, 0.0f, dz / out.distance)
        : dir;
    const float dot = std::clamp(glm::dot(dir, toTarget), -1.0f, 1.0f);
    out.angleDeg = std::acos(dot) * 180.0f / kPi;
    const float halfRad = kMeleeHalfAngleDeg * kPi / 180.0f;
    out.inCone = out.distance <= kMeleePointBlankRadius || dot >= std::cos(halfRad);

    if (!out.inRange || !out.inCone) return out;

    if (now < target.iframeUntil) {
        out.targetDodged = true;
        return out;
    }

    out.hit = true;
    const float baseDamage = kick ? kKickDamage
        : (attacker.armed ? kArmedDamage : kUnarmedDamage);
    const bool targetBlocking = target.blocking && now >= target.guardBreakUntil;
    if (targetBlocking) {
        if (isParryActive(target.blocking, target.blockStartedAt, now)) {
            out.parried = true;
            out.attackerStaggered = true;
            out.staggerUntil = now + kStaggerDuration;
            out.hitStopUntil = now + 0.12f;
            out.damage = 0.0f;
            return out;
        }
        out.blocked = true;
        out.guardBroken = kick;
        if (kick) {
            out.targetStaggered = true;
            out.staggerUntil = now + kGuardBreakDuration;
            out.damage = baseDamage * 0.25f;
            out.hitStopUntil = now + kHitStopDuration;
        } else {
            out.damage = baseDamage * kBlockedDamageScale;
            out.hitStopUntil = now + 0.05f;
        }
        return out;
    }

    out.damage = baseDamage;
    out.targetStaggered = true;
    out.staggerUntil = now + (kick ? kGuardBreakDuration : kHitStaggerDuration);
    out.hitStopUntil = now + kHitStopDuration;
    return out;
}

IncomingResult applyIncomingAttack(FighterState& defender, float damage,
    bool attackerBlocked, float now) {
    IncomingResult out;
    (void)attackerBlocked;
    if (!defender.alive) return out;
    if (now < defender.iframeUntil) {
        out.dodged = true;
        return out;
    }

    if (defender.blocking && now >= defender.guardBreakUntil) {
        if (isParryActive(defender.blocking, defender.blockStartedAt, now)) {
            out.parried = true;
            defender.hitStopUntil = now + 0.12f;
            out.hitStopUntil = defender.hitStopUntil;
            return out;
        }
        out.hit = true;
        out.blocked = true;
        out.damage = damage * kBlockedDamageScale;
        defender.health = std::max(0.0f, defender.health - out.damage);
        defender.stamina = std::max(0.0f, defender.stamina - kStaminaBlockHit);
        defender.lastHitAt = now;
        defender.hitStopUntil = now + 0.05f;
        out.hitStopUntil = defender.hitStopUntil;
        if (defender.stamina <= 0.0f) {
            out.guardBroken = true;
            defender.guardBreakUntil = now + kGuardBreakDuration;
            defender.blocking = false;
        }
        if (defender.health <= 0.0f) {
            defender.health = 0.0f;
            defender.alive = false;
            defender.blocking = false;
        }
        return out;
    }

    out.hit = true;
    out.damage = damage;
    defender.health = std::max(0.0f, defender.health - damage);
    defender.lastHitAt = now;
    defender.hitStopUntil = now + kHitStopDuration;
    out.hitStopUntil = defender.hitStopUntil;
    if (defender.health <= 0.0f) {
        defender.health = 0.0f;
        defender.alive = false;
        defender.blocking = false;
    } else {
        defender.staggerUntil = now + kHitStaggerDuration;
    }
    return out;
}

const char* actionName(Action action) {
    switch (action) {
    case Action::None: return "none";
    case Action::Attack: return "attack";
    case Action::Kick: return "kick";
    case Action::Dodge: return "dodge";
    }
    return "none";
}

void spawnClash(ClashEffect& fx, const glm::vec3& position,
    const glm::vec3& incomingDir, float now, int sparkCount) {
    if (sparkCount < 1) sparkCount = 1;
    if (sparkCount > 32) sparkCount = 32;
    glm::vec3 dir = horizontalForward(incomingDir);
    // Sparks fan back toward the attacker and upward off the blade contact.
    glm::vec3 back = -dir;
    fx.lightPos = position;
    fx.lightPeak = 4.5f;
    fx.lightStartedAt = now;
    fx.lightDuration = 0.18f;
    fx.lastBurstAt = now;
    ++fx.burstCount;
    for (int i = 0; i < sparkCount; ++i) {
        const float fi = static_cast<float>(i) + 1.0f;
        const float h1 = std::fabs(std::sin(fi * 12.9898f + now * 0.71f));
        const float h2 = std::fabs(std::sin(fi * 78.233f + now * 1.31f));
        const float h3 = std::fabs(std::sin(fi * 37.719f + now * 0.37f));
        const float side = (h1 * 2.0f - 1.0f);
        const glm::vec3 tangent(-back.z, 0.0f, back.x);
        glm::vec3 v = back * (1.4f + h2 * 2.8f) + tangent * (side * 2.6f) +
            glm::vec3(0.0f, 0.9f + h3 * 2.4f, 0.0f);
        const float speed = 3.2f + h3 * 4.2f;
        if (glm::length(v) > 1e-4f) v = glm::normalize(v) * speed;
        SparkStreak s;
        s.pos = position + glm::vec3(side * 0.05f, (h2 - 0.5f) * 0.06f, h3 * 0.05f);
        s.vel = v;
        s.age = 0.0f;
        s.life = 0.20f + h1 * 0.26f;
        s.length = 0.10f + h2 * 0.16f;
        s.intensity = 0.7f + h3 * 0.6f;
        fx.sparks.push_back(s);
    }
}

bool updateClash(ClashEffect& fx, float now, float dt) {
    const float safeDt = std::max(dt, 0.0f);
    for (SparkStreak& s : fx.sparks) {
        s.age += safeDt;
        s.vel.y -= 9.2f * safeDt;
        s.vel *= std::max(0.0f, 1.0f - 1.8f * safeDt);
        s.pos += s.vel * safeDt;
    }
    fx.sparks.erase(std::remove_if(fx.sparks.begin(), fx.sparks.end(),
        [](const SparkStreak& s) { return s.age >= s.life; }), fx.sparks.end());
    const float light = clashLightCurrent(fx, now);
    return !fx.sparks.empty() || light > 0.001f;
}

float clashLightCurrent(const ClashEffect& fx, float now) {
    const float t = now - fx.lightStartedAt;
    if (t < 0.0f || t >= fx.lightDuration || fx.lightDuration <= 1e-4f) return 0.0f;
    const float k = 1.0f - t / fx.lightDuration;
    return fx.lightPeak * k * k;
}

size_t activeSparkCount(const ClashEffect& fx, float now) {
    size_t n = 0;
    for (const SparkStreak& s : fx.sparks) {
        if (s.age < s.life && s.age >= 0.0f) ++n;
    }
    (void)now;
    return n;
}

DirectorIntent updateDirector(DirectorState& d, const FighterState& self,
    const FighterState& target, float distance, bool targetAttacking, float now) {
    if (!self.alive || !target.alive) {
        d.intent = DirectorIntent::Idle;
        return d.intent;
    }
    if (isStaggered(self, now) || isGuardBroken(self, now) || inHitStop(self, now)) {
        d.intent = DirectorIntent::Idle;
        return d.intent;
    }
    const bool threat = targetAttacking && distance <= kMeleeRange + 0.4f;
    if (!threat && now < d.nextDecisionAt) return d.intent;

    DirectorIntent chosen = DirectorIntent::Circle;
    if (threat) {
        // Reaction to a telegraphed swing: aggressive fighters try to parry,
        // cautious ones raise a block.
        if (d.aggression >= 0.65f && self.stamina >= kStaminaBlockHit) {
            chosen = DirectorIntent::Parry;
        } else {
            chosen = DirectorIntent::Block;
        }
        d.nextDecisionAt = now + 0.12f;
    } else if (distance > d.preferredRange + 0.6f) {
        chosen = DirectorIntent::Approach;
        d.nextDecisionAt = now + d.decisionInterval;
    } else if (distance < 0.75f) {
        chosen = DirectorIntent::Retreat;
        d.nextDecisionAt = now + d.decisionInterval;
    } else if (now - d.lastAttackAt >= d.attackCooldown && self.stamina >= kStaminaAttack &&
               distance <= kMeleeRange) {
        chosen = DirectorIntent::Attack;
        d.lastAttackAt = now;
        d.nextDecisionAt = now + d.attackCooldown;
    } else {
        chosen = DirectorIntent::Circle;
        d.nextDecisionAt = now + d.decisionInterval;
    }
    if (chosen != d.intent) {
        d.intent = chosen;
        ++d.decisionCount;
    }
    return d.intent;
}

const char* intentName(DirectorIntent intent) {
    switch (intent) {
    case DirectorIntent::Idle: return "idle";
    case DirectorIntent::Approach: return "approach";
    case DirectorIntent::Attack: return "attack";
    case DirectorIntent::Block: return "block";
    case DirectorIntent::Parry: return "parry";
    case DirectorIntent::Retreat: return "retreat";
    case DirectorIntent::Circle: return "circle";
    }
    return "idle";
}

WorldStrikeResult resolveWorldStrike(const FighterState& attacker,
    const glm::vec3& attackerPos, const glm::vec3& attackerForward,
    const WorldStrikeTarget& target, float now, bool kick) {
    WorldStrikeResult out;
    if (!attacker.alive || !target.present) return out;
    const glm::vec3 delta = target.pos - attackerPos;
    const float dx = delta.x;
    const float dz = delta.z;
    out.distance = std::sqrt(dx * dx + dz * dz);
    out.inRange = out.distance <= kMeleeRange + target.radius + kDistanceEps &&
        std::fabs(delta.y) <= kMeleeVerticalReach + kDistanceEps;
    const glm::vec3 dir = horizontalForward(attackerForward);
    const glm::vec3 toTarget = (out.distance > 1e-4f)
        ? glm::vec3(dx / out.distance, 0.0f, dz / out.distance) : dir;
    const float dot = std::clamp(glm::dot(dir, toTarget), -1.0f, 1.0f);
    out.angleDeg = std::acos(dot) * 180.0f / kPi;
    const float halfRad = kMeleeHalfAngleDeg * kPi / 180.0f;
    out.inCone = out.distance <= target.radius + kMeleePointBlankRadius ||
        dot >= std::cos(halfRad);
    if (!out.inRange || !out.inCone) return out;
    out.hit = true;
    const float base = kick ? kKickDamage * 0.75f : (attacker.armed ? kArmedDamage : kUnarmedDamage);
    out.impulse = (base * kWorldStrikeImpulseScale) / std::max(target.mass, kWorldStrikeMinMass);
    out.point = attackerPos + (target.pos - attackerPos) * 0.85f;
    (void)now;
    return out;
}

CarryMode carryModeForMass(float mass) {
    if (mass <= 0.0f) return CarryMode::None;
    if (mass <= kMaxOneHandMass) return CarryMode::OneHand;
    if (mass <= kMaxTwoHandMass) return CarryMode::TwoHands;
    if (mass <= kMaxDragMass) return CarryMode::Drag;
    return CarryMode::None;
}

const char* carryModeName(CarryMode mode) {
    switch (mode) {
    case CarryMode::None: return "none";
    case CarryMode::OneHand: return "one_hand";
    case CarryMode::TwoHands: return "two_hands";
    case CarryMode::Drag: return "drag";
    }
    return "none";
}

float carrySpeedScale(const CarryState& c) {
    switch (c.mode) {
    case CarryMode::None: return 1.0f;
    case CarryMode::OneHand: return kCarryOneHandSpeedScale;
    case CarryMode::TwoHands: return kCarryTwoHandSpeedScale;
    case CarryMode::Drag: return kCarryDragSpeedScale;
    }
    return 1.0f;
}

bool startCarry(CarryState& c, const FighterState& f, float mass, float now) {
    if (c.mode != CarryMode::None) return false;
    if (!canAct(f, now)) return false;
    const CarryMode mode = carryModeForMass(mass);
    if (mode == CarryMode::None) return false;
    c.mode = mode;
    c.mass = mass;
    c.startedAt = now;
    c.staminaDrained = 0.0f;
    c.slowed = mode != CarryMode::OneHand;
    c.canThrow = mode != CarryMode::Drag;
    return true;
}

void stopCarry(CarryState& c) {
    c = CarryState{};
}

bool updateCarry(CarryState& c, FighterState& f, float now, float dt) {
    (void)now;
    if (c.mode == CarryMode::None) return true;
    if (!f.alive) {
        stopCarry(c);
        return false;
    }
    const float safeDt = std::max(dt, 0.0f);
    const float drainRate = c.mode == CarryMode::Drag ? kCarryDragStaminaPerSecond
        : (c.mode == CarryMode::TwoHands ? kCarryTwoHandStaminaPerSecond : 0.0f);
    const float drain = drainRate * safeDt;
    if (drain > 0.0f) {
        c.staminaDrained += drain;
        f.stamina = std::max(0.0f, f.stamina - drain);
    }
    if (f.stamina <= 0.0f) {
        stopCarry(c);
        return false;
    }
    c.slowed = c.mode != CarryMode::OneHand;
    c.canThrow = c.mode != CarryMode::Drag;
    return true;
}

ThrowResult throwCarried(CarryState& c, FighterState& f, const glm::vec3& dir, float now) {
    (void)now;
    ThrowResult out;
    if (c.mode == CarryMode::None || c.mode == CarryMode::Drag || !f.alive) return out;
    if (f.stamina < kCarryThrowStamina - kTimeEps) return out;
    glm::vec3 d = dir;
    const float len = glm::length(d);
    if (len < 1e-5f) return out;
    d /= len;
    float speed = kThrowMaxSpeed;
    if (c.mode == CarryMode::OneHand) {
        const float t = std::clamp(c.mass / kMaxOneHandMass, 0.0f, 1.0f);
        speed = kThrowMaxSpeed + (7.5f - kThrowMaxSpeed) * t;
    } else {
        const float span = std::max(kMaxTwoHandMass - kMaxOneHandMass, 0.01f);
        const float t = std::clamp((c.mass - kMaxOneHandMass) / span, 0.0f, 1.0f);
        speed = 9.0f + (kThrowMinSpeed - 9.0f) * t;
    }
    out.thrown = true;
    out.speed = speed;
    out.velocity = d * speed;
    out.damage = std::clamp(c.mass * speed * 0.18f, 4.0f, 80.0f);
    out.impulse = c.mass * speed * 0.35f;
    f.stamina = std::max(0.0f, f.stamina - kCarryThrowStamina);
    stopCarry(c);
    return out;
}

bool applyPinLoad(PinState& p, float mass, float now) {
    if (p.pinned) return true;
    if (mass < kPinMassThreshold) return false;
    p.pinned = true;
    p.since = now;
    p.loadMass = mass;
    p.escapeProgress = 0.0f;
    p.lastRelease = PinRelease::None;
    return true;
}

PinRelease releasePin(PinState& p, PinRelease reason, float now) {
    if (reason == PinRelease::None) return PinRelease::None;
    p.pinned = false;
    p.loadMass = 0.0f;
    p.escapeProgress = 0.0f;
    p.since = now;
    p.lastRelease = reason;
    return reason;
}

bool updatePin(PinState& p, float now, float dt, bool escapeHeld) {
    if (!p.pinned) return false;
    const float safeDt = std::max(dt, 0.0f);
    if (escapeHeld) {
        p.escapeProgress += safeDt / kPinEscapeDuration;
        if (p.escapeProgress >= 1.0f) {
            p.escapeProgress = 1.0f;
            ++p.escapeCount;
            releasePin(p, PinRelease::Escaped, now);
            return false;
        }
    } else {
        p.escapeProgress = std::max(0.0f, p.escapeProgress - safeDt * 0.35f / kPinEscapeDuration);
    }
    if (now - p.since >= kPinMaxDuration - kTimeEps) {
        releasePin(p, PinRelease::TimedOut, now);
        return false;
    }
    return true;
}

const char* pinReleaseName(PinRelease reason) {
    switch (reason) {
    case PinRelease::None: return "none";
    case PinRelease::Lifted: return "lifted";
    case PinRelease::Broken: return "broken";
    case PinRelease::PushedOff: return "pushed_off";
    case PinRelease::Escaped: return "escaped";
    case PinRelease::TimedOut: return "timed_out";
    }
    return "none";
}

// ---- P5-2: 3D swept melee (multi-target, line of sight, directional block) ----
MeleeSweepResult resolveMeleeSweep(const MeleeSweepParams& params,
    const std::vector<MeleeCollider>& colliders, const OcclusionFn& occluded) {
    MeleeSweepResult out;
    const glm::vec3 fwd = horizontalForward(params.attackerForward);
    const float halfRad = kMeleeHalfAngleDeg * kPi / 180.0f;
    const float sweepY = params.attackerPos.y +
        (params.kick ? kKickSweepHeight : kAttackSweepHeight);
    const glm::vec3 chest(params.attackerPos.x, sweepY, params.attackerPos.z);
    const float reach = kMeleeRange * std::max(params.reachScale, 0.1f);
    const float baseDamage = params.kick ? kKickDamage
        : (params.attackerArmed ? kArmedDamage : kUnarmedDamage);
    for (size_t i = 0; i < colliders.size(); ++i) {
        const MeleeCollider& c = colliders[i];
        if (!c.alive) continue;
        ++out.considered;
        const float dx = c.base.x - params.attackerPos.x;
        const float dz = c.base.z - params.attackerPos.z;
        const float dist = std::sqrt(dx * dx + dz * dz);
        const glm::vec3 toTarget = (dist > 1e-4f) ? glm::vec3(dx / dist, 0.0f, dz / dist) : fwd;
        const float angleRad = std::acos(std::clamp(glm::dot(fwd, toTarget), -1.0f, 1.0f));
        const float angleDeg = angleRad * 180.0f / kPi;
        // Vertical span of the capsule against the sphere swept at the swing height.
        const float capBottom = c.base.y;
        const float capTop = c.base.y + std::max(c.height, 0.1f);
        const bool verticalOverlap = sweepY + kSweepSphereRadius >= capBottom &&
            sweepY - kSweepSphereRadius <= capTop;
        const float radius = std::max(c.radius, 0.02f);
        const bool inReach = verticalOverlap && dist <= reach + kDistanceEps;
        // The swept arc covers [-halfAngle, +halfAngle]; the swept sphere closes
        // the gap to a capsule whose edge sits inside the nominal reach.
        const float angularHalfWidth = (dist > 1e-4f)
            ? std::atan2(radius + kSweepSphereRadius, dist) : kPi;
        const bool inCone = dist <= kMeleePointBlankRadius + radius + kSweepSphereRadius ||
            angleRad <= halfRad + angularHalfWidth + kDistanceEps;
        if (!inReach || !inCone) continue;
        ++out.inReachCount;
        MeleeHit hit;
        hit.index = static_cast<int>(i);
        hit.id = c.id;
        hit.distance = dist;
        hit.angleDeg = angleDeg;
        const float contactY = std::clamp(sweepY, capBottom + 0.05f, capTop - 0.05f);
        hit.point = glm::vec3(c.base.x - toTarget.x * radius, contactY,
            c.base.z - toTarget.z * radius);
        if (occluded && occluded(chest, hit.point, c.id)) {
            hit.occluded = true;
            ++out.occludedCount;
            continue;
        }
        if (params.now < c.iframeUntil) {
            hit.dodged = true;
            out.hits.push_back(hit);
            continue;
        }
        // Blocking only covers the target's front arc.
        const glm::vec3 targetFwd(std::sin(c.facingYawRad), 0.0f, std::cos(c.facingYawRad));
        const float facingDot = glm::dot(targetFwd, -toTarget);
        const bool frontal = dist <= kMeleePointBlankRadius ||
            facingDot >= std::cos(kBlockFacingDeg * kPi / 180.0f);
        const bool targetBlocking = c.blocking && frontal && params.now >= c.guardBreakUntil;
        const float scaled = baseDamage * std::max(c.damageScale, 0.0f);
        if (targetBlocking) {
            if (isParryActive(c.blocking, c.blockStartedAt, params.now)) {
                hit.parried = true;
                hit.attackerStaggered = true;
                hit.staggerUntil = params.now + kStaggerDuration;
                hit.hitStopUntil = params.now + 0.12f;
                hit.damage = 0.0f;
                out.attackerStaggered = true;
            } else if (params.kick) {
                hit.blocked = true;
                hit.guardBroken = true;
                hit.staggered = true;
                hit.staggerUntil = params.now + kGuardBreakDuration;
                hit.damage = scaled * 0.25f;
                hit.hitStopUntil = params.now + kHitStopDuration;
            } else {
                hit.blocked = true;
                hit.damage = scaled * kBlockedDamageScale;
                hit.hitStopUntil = params.now + 0.05f;
            }
        } else {
            hit.damage = scaled;
            hit.staggered = true;
            hit.staggerUntil = params.now + (params.kick ? kGuardBreakDuration : kHitStaggerDuration);
            hit.hitStopUntil = params.now + kHitStopDuration;
        }
        out.hits.push_back(hit);
    }
    std::sort(out.hits.begin(), out.hits.end(), [](const MeleeHit& a, const MeleeHit& b) {
        if (a.dodged != b.dodged) return !a.dodged;
        if (std::fabs(a.distance - b.distance) > 1e-5f) return a.distance < b.distance;
        return a.id < b.id;
    });
    for (const MeleeHit& h : out.hits) {
        if (!h.dodged) ++out.hitCount;
    }
    return out;
}

bool meleeSelfTest(std::string& report) {
    MeleeSweepParams p;
    p.attackerPos = glm::vec3(0.0f, 0.0f, 0.0f);
    p.attackerForward = glm::vec3(0.0f, 0.0f, 1.0f);
    p.attackerArmed = true;
    p.now = 10.0f;

    // Multi-target: three in reach, one behind, one too far.
    MeleeCollider nearC;
    nearC.id = 1;
    nearC.base = glm::vec3(0.0f, 0.0f, 1.4f);
    MeleeCollider midC;
    midC.id = 2;
    midC.base = glm::vec3(0.9f, 0.0f, 1.6f);
    MeleeCollider farC;
    farC.id = 3;
    farC.base = glm::vec3(0.0f, 0.0f, 2.4f);
    MeleeCollider behindC;
    behindC.id = 4;
    behindC.base = glm::vec3(-1.5f, 0.0f, -0.5f);
    std::vector<MeleeCollider> all = {nearC, midC, farC, behindC};
    const MeleeSweepResult multi = resolveMeleeSweep(p, all);
    bool nearOk = true;
    for (const MeleeHit& h : multi.hits) {
        if (h.id == 3 || h.id == 4) nearOk = false;
    }
    const bool multiOk = multi.hitCount == 2 && multi.hits.size() == 2 &&
        multi.hits[0].id == 1 && multi.hits[1].id == 2 && nearOk &&
        multi.inReachCount == 2 && multi.occludedCount == 0;

    // Line of sight: a wall between attacker and target 2 drops only that hit.
    MeleeSweepResult los = resolveMeleeSweep(p, all,
        [](const glm::vec3& from, const glm::vec3& to, int targetId) {
            (void)from;
            (void)to;
            return targetId == 2;
        });
    const bool losOk = los.hitCount == 1 && los.hits.size() == 1 && los.hits[0].id == 1 &&
        los.occludedCount == 1 && los.inReachCount == 2;

    // Capsule height: crouched target still hit, downed/low target and a target
    // on a ledge above the swing plane are missed.
    MeleeCollider crouched;
    crouched.id = 5;
    crouched.base = glm::vec3(0.0f, 0.0f, 1.5f);
    crouched.height = 1.0f;
    MeleeCollider downed;
    downed.id = 6;
    downed.base = glm::vec3(0.2f, 0.0f, 1.5f);
    downed.height = 0.45f;
    MeleeCollider ledge;
    ledge.id = 7;
    ledge.base = glm::vec3(-0.2f, 1.6f, 1.5f);
    const MeleeSweepResult crouchRes = resolveMeleeSweep(p, {crouched, downed, ledge});
    const bool heightOk = crouchRes.hitCount == 1 && crouchRes.hits.size() == 1 &&
        crouchRes.hits[0].id == 5;

    // Directional block: facing the attacker blocks (15% damage), facing away
    // takes full damage and staggers.
    MeleeCollider blocker;
    blocker.id = 8;
    blocker.base = glm::vec3(0.0f, 0.0f, 1.5f);
    blocker.blocking = true;
    blocker.blockStartedAt = p.now - 0.6f; // outside the parry window
    blocker.facingYawRad = kPi;            // faces -Z toward the attacker
    const MeleeSweepResult front = resolveMeleeSweep(p, {blocker});
    blocker.facingYawRad = 0.0f; // faces +Z, back turned to the attacker
    const MeleeSweepResult back = resolveMeleeSweep(p, {blocker});
    const bool blockFaceOk = front.hitCount == 1 && front.hits[0].blocked &&
        !front.hits[0].parried &&
        std::fabs(front.hits[0].damage - kArmedDamage * kBlockedDamageScale) < 1e-3f;
    const bool blockBackOk = back.hitCount == 1 && !back.hits[0].blocked &&
        !back.hits[0].parried && std::fabs(back.hits[0].damage - kArmedDamage) < 1e-3f &&
        back.hits[0].staggered;

    // Parry only works from the front and staggers the attacker.
    blocker.facingYawRad = kPi;
    blocker.blockStartedAt = p.now - 0.05f;
    const MeleeSweepResult parryFront = resolveMeleeSweep(p, {blocker});
    blocker.facingYawRad = 0.0f;
    const MeleeSweepResult parryBack = resolveMeleeSweep(p, {blocker});
    const bool parryOk = parryFront.hitCount == 1 && parryFront.hits[0].parried &&
        parryFront.attackerStaggered && parryFront.hits[0].damage == 0.0f &&
        !parryBack.hits[0].parried && !parryBack.hits[0].blocked;

    // Kick guard-break through a normal frontal block.
    MeleeSweepParams kick = p;
    kick.kick = true;
    blocker.facingYawRad = kPi;
    blocker.blockStartedAt = p.now - 0.6f;
    const MeleeSweepResult kickRes = resolveMeleeSweep(kick, {blocker});
    const bool kickOk = kickRes.hitCount == 1 && kickRes.hits[0].blocked &&
        kickRes.hits[0].guardBroken && kickRes.hits[0].staggered &&
        std::fabs(kickRes.hits[0].damage - kKickDamage * 0.25f) < 1e-3f;

    // Dodge i-frames record a dodged pass that is not counted as a hit and sorts last.
    MeleeCollider dodger = nearC;
    dodger.id = 9;
    dodger.base = glm::vec3(0.0f, 0.0f, 0.8f);
    dodger.iframeUntil = p.now + 0.2f;
    const MeleeSweepResult dodgeRes = resolveMeleeSweep(p, {dodger, nearC});
    const bool dodgeOk = dodgeRes.hitCount == 1 && dodgeRes.hits.size() == 2 &&
        dodgeRes.hits[0].id == 1 && dodgeRes.hits[1].id == 9 && dodgeRes.hits[1].dodged;

    // Damage scale (armour / material profile) and reach scale.
    MeleeCollider armoured = nearC;
    armoured.damageScale = 0.5f;
    const MeleeSweepResult scaled = resolveMeleeSweep(p, {armoured});
    MeleeSweepParams shortReach = p;
    shortReach.reachScale = 0.5f;
    const MeleeSweepResult shortRes = resolveMeleeSweep(shortReach, {nearC});
    const bool scaleOk = std::fabs(scaled.hits[0].damage - kArmedDamage * 0.5f) < 1e-3f &&
        shortRes.hitCount == 0;

    // Unarmed damage and determinism.
    MeleeSweepParams unarmed = p;
    unarmed.attackerArmed = false;
    const MeleeSweepResult unarmedRes = resolveMeleeSweep(unarmed, {nearC});
    const MeleeSweepResult again = resolveMeleeSweep(p, all);
    const bool detOk = unarmedRes.hitCount == 1 &&
        std::fabs(unarmedRes.hits[0].damage - kUnarmedDamage) < 1e-3f &&
        again.hits.size() == multi.hits.size() &&
        again.hits[0].id == multi.hits[0].id && again.hits[1].id == multi.hits[1].id &&
        again.hitCount == multi.hitCount;

    const bool ok = multiOk && losOk && heightOk && blockFaceOk && blockBackOk && parryOk &&
        kickOk && dodgeOk && scaleOk && detOk;
    char buf[512];
    std::snprintf(buf, sizeof(buf),
        "multi=%d/%d los=%d/%d height=%d block_front=%d block_back=%d parry=%d kick=%d "
        "dodge=%d scale=%d det=%d -> %s",
        multi.hitCount, static_cast<int>(multi.hits.size()), los.hitCount, los.occludedCount,
        heightOk ? 1 : 0, blockFaceOk ? 1 : 0, blockBackOk ? 1 : 0, parryOk ? 1 : 0,
        kickOk ? 1 : 0, dodgeOk ? 1 : 0, scaleOk ? 1 : 0, detOk ? 1 : 0,
        ok ? "PASS" : "FAIL");
    report = buf;
    return ok;
}

} // namespace combat
