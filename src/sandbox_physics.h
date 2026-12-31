#pragma once

#include "asset_contract.h"
#include "scene.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct SandboxPhysicsBodyDesc {
    AssetID assetId = kInvalidAssetId;
    ColliderType colliderType = ColliderType::Box;
    float mass = 1.0f;
    float friction = 0.5f;
    float restitution = 0.1f;
    glm::mat4 transform{1.0f};
    glm::vec3 linearVelocity{0.0f};
    glm::vec3 angularVelocity{0.0f};
    glm::vec3 halfExtents{0.5f};
    bool sleeping = false;
    // Localized destruction: realistic damping, CCD for fast balls/chunks and
    // a same-parent collision ignore group (0 = collide with everything).
    float linearDamping = 0.05f;
    float angularDamping = 0.10f;
    bool ccd = false;
    uint32_t collisionGroup = 0;
    // Convex pieces: when set, the collider is the hull of these points (unscaled mesh space).
    const std::vector<glm::vec3>* hullPoints = nullptr;
};

struct SandboxPhysicsBodyState {
    glm::mat4 transform{1.0f};
    glm::vec3 linearVelocity{0.0f};
    glm::vec3 angularVelocity{0.0f};
    bool awake = true;
};

// Thin Jolt v5.7.0 wrapper for the sandbox world. Chunk SDF chunks become static
// MeshShapes (FavorBuildSpeed), dynamic props use AssetMeta collider descriptors.
class SandboxPhysics {
public:
    SandboxPhysics();
    ~SandboxPhysics();

    bool init(const std::string& tag, int physicsThreads, bool deterministicSingleThread,
              std::string& error);
    void shutdown();

    // Shared static collision shapes (one MeshShape per unique asset mesh).
    // Heavy part of registerStaticShape(); safe on a worker thread. Null when it fails.
    static std::shared_ptr<void> cookStaticShape(const Vertex* vertices, uint32_t vertexCount,
                                                 const uint32_t* indices, uint32_t indexCount);
    // Installs a cooked shape, replacing the one registered for this mesh.
    void setStaticShape(uint32_t meshKey, const std::shared_ptr<void>& cooked);
    // Call before registerStaticShape() when a mesh has changed; bodies in use keep the old one.
    void forgetStaticShape(uint32_t meshKey);
    // A moving body that lost a piece: new hull and mass, same motion.
    bool setBodyHull(int bodyIndex, const std::vector<glm::vec3>& points, float mass);
    void registerStaticShape(uint32_t meshKey, const Vertex* vertices, uint32_t vertexCount,
                             const uint32_t* indices, uint32_t indexCount);
    int addStaticBody(uint32_t meshKey, const glm::mat4& transform, float friction,
                      float restitution, std::string& error);
    // Plants: static bodies of this mesh are hit by rays and stop nobody. Before addStaticBody().
    void setPassable(uint32_t meshKey, bool passable);
    bool removeStaticBodyByIndex(int index);
    // Moves an existing static body (keeps seam-ripped chunk colliders aligned
    // with their rendered transform; scale stays baked in the shared shape).
    bool setStaticBodyTransform(int index, const glm::mat4& transform);
    bool addStaticBox(const glm::vec3& center, const glm::vec3& halfExtents,
                      const glm::quat& rotation, float friction, float restitution,
                      std::string& error);

    // Replace (or add/remove) the static MeshShape for one terrain chunk and
    // wake dynamic bodies inside the chunk AABB.
    void updateChunk(int chunkIndex, const Vertex* vertices, uint32_t vertexCount,
                     const uint32_t* indices, uint32_t indexCount,
                     const glm::vec3& chunkMin, const glm::vec3& chunkMax);

    int addBody(const SandboxPhysicsBodyDesc& desc, std::string& error);
    void step(float dt, float fixedDt);
    void getBodyStates(std::vector<SandboxPhysicsBodyState>& outStates) const;

    bool castRay(const glm::vec3& origin, const glm::vec3& dir, float maxDistance,
                 glm::vec3& outHitPos, glm::vec3& outHitNormal, uint32_t& outBodyId,
                 bool& outDynamic, bool solidOnly = false) const;
    bool bodyTransform(uint32_t bodyId, glm::mat4& outTransform, glm::vec3& outHalfExtents) const;
    bool setBodyTransformByIndex(int bodyIndex, const glm::mat4& transform,
                                 const glm::vec3& linearVelocity);
    bool setBodyVelocityByIndex(int bodyIndex, const glm::vec3& linearVelocity,
                                const glm::vec3& angularVelocity);
    void addImpulse(uint32_t bodyId, const glm::vec3& impulse);
    // Same-parent collision ignore mask: bodies in the same non-zero group do
    // not collide with each other (group 0 = collide-all, the default).
    void setBodyCollisionGroup(int bodyIndex, uint32_t group);
    uint32_t bodyCollisionGroup(int bodyIndex) const;
    void setBodyDamping(int bodyIndex, float linearDamping, float angularDamping);
    int applyRadialImpulse(const glm::vec3& center, float radius, float strength);
    void setGravityFactor(int bodyIndex, float factor);
    int activateBodiesInAABB(const glm::vec3& bmin, const glm::vec3& bmax);
    // Physics bubble: dynamic bodies beyond `radius` are deactivated and wake
    // automatically when the camera comes back within range.
    void updateActiveBubble(const glm::vec3& cameraPos, float radius);
    bool removeDynamicBodyByIndex(size_t index);
    int raycastHitOwner(uint32_t bodyId, bool& outDynamic) const;

    bool createCharacter(const glm::vec3& footPosition, float radius, float halfHeight);
    void destroyCharacter();
    void setCharacterPosition(const glm::vec3& footPosition);
    glm::vec3 characterFootPosition() const;
    void updateCharacter(float dt, const glm::vec3& desiredVelocity, float jumpSpeed,
                         bool& outGrounded, glm::vec3& outVelocity);
    bool characterInitialized() const;

    bool active() const;
    size_t bodyCount() const;
    size_t staticChunkCount() const;
    uint64_t activateCalls() const;
    int jobThreadCount() const;
    bool singleThreaded() const;
    uint64_t raycastCount() const;
    uint64_t impulseCount() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
