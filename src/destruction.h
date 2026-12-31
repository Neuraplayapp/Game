// Localized Crack -> Detach -> Collapse destruction graph.
//
// Destructible structures are connected graphs of chunks joined by breakable
// bonds. Impacts only touch bonds/chunks inside a tight world-space radius;
// nothing outside that neighbourhood is cracked, shrunk or destabilised.
#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace destruction {

constexpr float kMinImpactRadius = 1.0f;
constexpr float kMaxImpactRadius = 2.5f;
constexpr float kMinSeamGap = 0.005f;        // 0.5 cm ripping at first damage
constexpr float kMaxSeamGap = 0.030f;        // 3.0 cm ripping at near failure
constexpr int kIgnoreTicks = 4;              // 3-5 physics ticks same-parent ignore
constexpr float kIgnoreSeparation = 0.015f;  // 1-2 cm centre separation releases it
constexpr float kMaxDetachImpulse = 1.5f;    // clamped directional impulse speed (m/s)
constexpr size_t kMaxStamps = 8;             // recent local impact stamps per entity
constexpr float kCrackGrowSeconds = 0.22f;   // crack front propagation time after a hit

struct Chunk {
    uint64_t persistentId = 0;
    glm::vec3 restCenter{0.0f};     // world rest pivot/centre
    glm::vec3 halfExtents{0.5f};    // local collider half extents
    glm::vec3 worldHalfExtents{0.0f}; // world-space AABB half extents (rotation aware; 0 = use halfExtents)
    glm::vec3 offset{0.0f};         // stage-1 seam displacement (world, <= 6 cm)
    glm::vec3 sagAxis{1.0f, 0.0f, 0.0f};
    float tiltRad = 0.0f;           // subtle sag/tilt from cracked seams
    float volume = 1.0f;
    float mass = 10.0f;
    bool ground = false;            // touches the terrain / foundation
    bool detached = false;          // no longer connected to an anchor
    glm::vec3 detachImpulse{0.0f};  // clamped directional impulse along hitNormal
    int ignoreTicks = 0;            // same-parent collision ignore countdown
    int ignoreGroup = 0;            // >0 while ignoring same-parent collisions
};

struct Bond {
    int a = -1;
    int b = -1;
    float hp = 100.0f;
    float maxHp = 100.0f;
    float contactArea = 1.0f;
    float seamGap = 0.0f;           // current stage-1 opening (0.5..3 cm)
    glm::vec3 seamCenter{0.0f};
    // World-space contact manifold box (AABB overlap of the two chunks, or the
    // shared face plane when they only touch). Local impact distance is measured
    // to this box so large sliced chunks crack from surface hits too.
    glm::vec3 contactMin{0.0f};
    glm::vec3 contactMax{0.0f};
    glm::vec3 seamNormal{0.0f, 1.0f, 0.0f}; // from a towards b
    bool broken = false;
};

struct ImpactStamp {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f}; // surface normal at the hit (crack tangent frame)
    float radius = 0.0f;
    float damage = 0.0f;   // accumulated local damage 0..1 (grows with every nearby hit)
    float growFrom = 0.0f; // damage shown when the latest hit landed (animation start)
    float growT = 1.0f;    // 0..1 propagation progress of the latest hit
    uint32_t seed = 0;     // stable for the lifetime of the stamp so cracks extend in place
};

struct ImpactResult {
    float radius = 0.0f;
    int bondsDamaged = 0;
    int bondsBroken = 0;
    int chunksCracked = 0;
    int chunksDetached = 0;
    bool detachedChanged = false;
    bool stampMerged = false;   // latest hit accumulated onto an existing local stamp
    float stampDamage = 0.0f;   // accumulated damage of the local stamp after this hit
};

class Graph {
public:
    std::vector<Chunk> chunks;
    std::vector<Bond> bonds;
    std::vector<ImpactStamp> stamps;
    uint32_t seedCounter = 0x51C0FFEEu;

    // Joins chunks whose world AABBs touch/overlap within contactGap. Bond HP
    // scales with contact area and strengthScale (material strength).
    void buildBonds(float contactGap = 0.35f, float strengthScale = 1.0f);
    // Applies localized damage around hitPos, rips seams, breaks local bonds
    // and detaches every chunk disconnected from a ground anchor. Nothing
    // outside the returned radius is modified.
    ImpactResult applyImpact(const glm::vec3& hitPos, const glm::vec3& hitNormal, float force);
    // Recomputes per-chunk stage-1 seam offsets from cracked bond gaps.
    int recomputeSeamOffsets();
    // BFS from ground anchors; returns number of chunks newly detached.
    int detachDisconnected(const glm::vec3& hitPos, const glm::vec3& hitNormal, float force,
                           int& outBrokenBonds);
    // Advances the crack-front propagation of all local impact stamps.
    void advanceStamps(float dt);
    // Damage value currently visible to the shaders (eased from growFrom to
    // damage over kCrackGrowSeconds) so cracks extend gradually after each hit.
    static float shownDamage(const ImpactStamp& stamp);
    // Counts connected components over unbroken bonds.
    int connectedComponentCount() const;
    // True when a chunk has at least one anchored path over unbroken bonds.
    bool connectedToGround(int chunkIndex) const;
    size_t activeChunkCount() const;
    size_t brokenBondCount() const;

    static float impactRadiusFor(float force);
    static float seamGapFor(float hp, float maxHp);
    static float clampedImpulseSpeed(float force, float falloff);
};

// Pure unit test covering locality, seam ripping range, anchor BFS collapse,
// directional-only impulse and the ignore window. Returns true on success.
bool selfTest(std::string& outReport);

} // namespace destruction
