#include "sandbox_physics.h"

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Geometry/IndexedTriangle.h>
#include <Jolt/Math/Float3.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionGroup.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <unordered_set>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <thread>
#include <unordered_map>

namespace {

namespace Layers {
static constexpr JPH::ObjectLayer NON_MOVING = 0;
static constexpr JPH::ObjectLayer MOVING = 1;
// Plants: a blow or a look finds them, people, cameras and falling stones pass through.
static constexpr JPH::ObjectLayer PLANT = 2;
static constexpr JPH::ObjectLayer NUM_LAYERS = 3;
} // namespace Layers

namespace BroadPhaseLayers {
static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
static constexpr JPH::BroadPhaseLayer MOVING(1);
static constexpr JPH::uint NUM_LAYERS = 2;
} // namespace BroadPhaseLayers

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BPLayerInterfaceImpl() {
        objectToBroadPhase_[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        objectToBroadPhase_[Layers::MOVING] = BroadPhaseLayers::MOVING;
        objectToBroadPhase_[Layers::PLANT] = BroadPhaseLayers::NON_MOVING;
    }
    JPH::uint GetNumBroadPhaseLayers() const override {
        return BroadPhaseLayers::NUM_LAYERS;
    }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return objectToBroadPhase_[inLayer];
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        return inLayer == BroadPhaseLayers::NON_MOVING ? "NON_MOVING" : "MOVING";
    }
#endif

private:
    JPH::BroadPhaseLayer objectToBroadPhase_[Layers::NUM_LAYERS];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        if (inLayer1 == Layers::PLANT) return false;
        if (inLayer1 == Layers::NON_MOVING) {
            return inLayer2 == BroadPhaseLayers::MOVING;
        }
        return true;
    }
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
        if (inObject1 == Layers::PLANT || inObject2 == Layers::PLANT) return false;
        if (inObject1 == Layers::NON_MOVING) {
            return inObject2 == Layers::MOVING;
        }
        if (inObject2 == Layers::NON_MOVING) {
            return inObject1 == Layers::MOVING;
        }
        return true;
    }
};

class CharacterListenerImpl final : public JPH::CharacterContactListener {
public:
    void OnContactAdded(const JPH::CharacterVirtual*, const JPH::CharacterContact& inContact,
                        JPH::CharacterContactSettings&) override {
        // Jolt v5.6+: CharacterContact replaces Contact; normals point into the
        // character, so invert for surface/outward use in gameplay logic.
        lastContactNormal = glm::vec3(-inContact.mContactNormal.GetX(),
            -inContact.mContactNormal.GetY(), -inContact.mContactNormal.GetZ());
        ++contactCount;
    }
    void OnContactPersisted(const JPH::CharacterVirtual*, const JPH::CharacterContact& inContact,
                            JPH::CharacterContactSettings&) override {
        lastContactNormal = glm::vec3(-inContact.mContactNormal.GetX(),
            -inContact.mContactNormal.GetY(), -inContact.mContactNormal.GetZ());
        ++contactCount;
    }

    glm::vec3 lastContactNormal{0.0f, 1.0f, 0.0f};
    uint64_t contactCount = 0;
};

bool decomposeTransform(const glm::mat4& m, glm::vec3& outPos, glm::quat& outRot,
                        glm::vec3& outScale) {
    outPos = glm::vec3(m[3]);
    const glm::vec3 c0(m[0]);
    const glm::vec3 c1(m[1]);
    const glm::vec3 c2(m[2]);
    outScale = glm::vec3(std::max(glm::length(c0), 0.01f),
        std::max(glm::length(c1), 0.01f), std::max(glm::length(c2), 0.01f));
    const glm::mat3 r(c0 / outScale.x, c1 / outScale.y, c2 / outScale.z);
    outRot = glm::normalize(glm::quat_cast(r));
    return true;
}

glm::vec3 toGlmVec3(const JPH::Vec3& v) {
    return glm::vec3(v.GetX(), v.GetY(), v.GetZ());
}

JPH::ShapeRefC makeMeshShape(const Vertex* vertices, uint32_t vertexCount,
                             const uint32_t* indices, uint32_t indexCount) {
    if (!vertices || !indices || vertexCount == 0 || indexCount < 3) {
        return nullptr;
    }
    JPH::VertexList joltVerts;
    joltVerts.reserve(vertexCount);
    for (uint32_t i = 0; i < vertexCount; ++i) {
        joltVerts.push_back(JPH::Float3(vertices[i].position[0], vertices[i].position[1],
            vertices[i].position[2]));
    }
    JPH::IndexedTriangleList joltTris;
    joltTris.reserve(indexCount / 3u);
    for (uint32_t t = 0; t + 2 < indexCount; t += 3) {
        joltTris.push_back(JPH::IndexedTriangle(indices[t], indices[t + 1], indices[t + 2], 0));
    }
    JPH::MeshShapeSettings settings(std::move(joltVerts), std::move(joltTris));
    settings.mBuildQuality = JPH::MeshShapeSettings::EBuildQuality::FavorBuildSpeed;
    JPH::ShapeSettings::ShapeResult result = settings.Create();
    if (!result.IsValid()) {
        return nullptr;
    }
    return result.Get();
}

} // namespace

struct SandboxPhysics::Impl {
    JPH::TempAllocatorImpl* tempAllocator = nullptr;
    JPH::JobSystem* jobSystem = nullptr;
    int jobThreads = 1;
    bool singleThread = true;
    std::unique_ptr<JPH::PhysicsSystem> physicsSystem;
    std::unique_ptr<BPLayerInterfaceImpl> bpLayerInterface;
    std::unique_ptr<ObjectVsBroadPhaseLayerFilterImpl> objVsBp;
    std::unique_ptr<ObjectLayerPairFilterImpl> layerPair;
    std::vector<JPH::BodyID> chunkBodies;
    std::unordered_map<uint32_t, JPH::ShapeRefC> staticShapes;
    std::vector<JPH::BodyID> staticBodies;
    std::unordered_set<uint32_t> passable; // meshes that only looks and blows meet
    struct BodyEntry {
        JPH::BodyID id;
        glm::vec3 scale{1.0f};
        glm::vec3 halfExtents{0.5f};
        AssetID assetId = kInvalidAssetId;
    };
    std::vector<BodyEntry> bodies;
    // Shared filter for same-parent collision ignore groups: bodies sharing a
    // non-zero group ID (same subgroup 0) never collide with each other.
    JPH::Ref<JPH::GroupFilterTable> ignoreGroupFilter;
    std::unique_ptr<JPH::CharacterVirtual> character;
    std::unique_ptr<CharacterListenerImpl> characterListener;
    float characterRadius = 0.30f;
    float characterHalfHeight = 0.55f;
    float accumulator = 0.0f;
    bool initialized = false;
    uint64_t activateCalls = 0;
    uint64_t stepCount = 0;
    uint64_t raycastCount = 0;
    uint64_t impulseCount = 0;
};

SandboxPhysics::SandboxPhysics() : impl_(std::make_unique<Impl>()) {}

SandboxPhysics::~SandboxPhysics() {
    shutdown();
}

static void joltTrace(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    std::vfprintf(stderr, fmt, args);
    va_end(args);
    std::fprintf(stderr, "\n");
}

bool SandboxPhysics::init(const std::string& tag, int physicsThreads,
                          bool deterministicSingleThread, std::string& error) {
    shutdown();
    static bool bootstrapped = false;
    if (!bootstrapped) {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
        JPH::Trace = joltTrace;
        bootstrapped = true;
    }
    impl_->tempAllocator = new JPH::TempAllocatorImpl(32 * 1024 * 1024);
    impl_->singleThread = deterministicSingleThread;
    if (deterministicSingleThread) {
        impl_->jobThreads = 1;
        impl_->jobSystem = new JPH::JobSystemSingleThreaded(4096);
        std::printf("[jolt] job system: single-threaded (deterministic capture, Jolt v5.7.0)\n");
    } else {
        const unsigned hw = std::thread::hardware_concurrency();
        int threads = physicsThreads;
        if (threads <= 0) {
            threads = static_cast<int>(hw > 0 ? hw : 2u) - 1;
        }
        threads = std::max(threads, 1);
        impl_->jobThreads = threads;
        impl_->jobSystem = new JPH::JobSystemThreadPool(
            static_cast<int>(JPH::cMaxPhysicsJobs), static_cast<int>(JPH::cMaxPhysicsBarriers), threads);
        std::printf("[jolt] job system: JobSystemThreadPool (%d threads, Jolt v5.7.0)\n", threads);
    }
    impl_->bpLayerInterface = std::make_unique<BPLayerInterfaceImpl>();
    impl_->objVsBp = std::make_unique<ObjectVsBroadPhaseLayerFilterImpl>();
    impl_->layerPair = std::make_unique<ObjectLayerPairFilterImpl>();
    impl_->physicsSystem = std::make_unique<JPH::PhysicsSystem>();
    impl_->physicsSystem->Init(32768, 0, 32768, 32768, *impl_->bpLayerInterface,
        *impl_->objVsBp, *impl_->layerPair);
    impl_->physicsSystem->SetGravity(JPH::Vec3(0.0f, -9.81f, 0.0f));
    impl_->ignoreGroupFilter = new JPH::GroupFilterTable(1);
    impl_->initialized = true;
    impl_->accumulator = 0.0f;
    impl_->activateCalls = 0;
    impl_->stepCount = 0;
    impl_->raycastCount = 0;
    impl_->impulseCount = 0;
    std::printf("[jolt] physics initialized (%s, gravity -9.81 m/s^2)\n", tag.c_str());
    (void)error;
    return true;
}

void SandboxPhysics::shutdown() {
    if (!impl_) {
        return;
    }
    if (impl_->character) {
        impl_->character.reset();
        impl_->characterListener.reset();
    }
    if (impl_->initialized && impl_->physicsSystem) {
        JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
        for (auto& entry : impl_->bodies) {
            if (!entry.id.IsInvalid()) {
                bi.RemoveBody(entry.id);
                bi.DestroyBody(entry.id);
            }
        }
        impl_->bodies.clear();
        for (JPH::BodyID& id : impl_->chunkBodies) {
            if (!id.IsInvalid()) {
                bi.RemoveBody(id);
                bi.DestroyBody(id);
            }
        }
        impl_->chunkBodies.clear();
        for (JPH::BodyID& id : impl_->staticBodies) {
            if (!id.IsInvalid()) {
                bi.RemoveBody(id);
                bi.DestroyBody(id);
            }
        }
        impl_->staticBodies.clear();
        impl_->staticShapes.clear();
        impl_->physicsSystem.reset();
    }
    impl_->bpLayerInterface.reset();
    impl_->objVsBp.reset();
    impl_->layerPair.reset();
    delete impl_->jobSystem;
    impl_->jobSystem = nullptr;
    delete impl_->tempAllocator;
    impl_->tempAllocator = nullptr;
    impl_->initialized = false;
}

void SandboxPhysics::registerStaticShape(uint32_t meshKey, const Vertex* vertices,
                                         uint32_t vertexCount, const uint32_t* indices,
                                         uint32_t indexCount) {
    if (!impl_ || !impl_->initialized) return;
    if (impl_->staticShapes.find(meshKey) != impl_->staticShapes.end()) return;
    JPH::ShapeRefC shape = makeMeshShape(vertices, vertexCount, indices, indexCount);
    if (shape != nullptr) {
        impl_->staticShapes.emplace(meshKey, shape);
    }
}

std::shared_ptr<void> SandboxPhysics::cookStaticShape(const Vertex* vertices, uint32_t vertexCount,
                                                      const uint32_t* indices, uint32_t indexCount) {
    JPH::ShapeRefC shape = makeMeshShape(vertices, vertexCount, indices, indexCount);
    if (shape == nullptr) return nullptr;
    return std::make_shared<JPH::ShapeRefC>(shape);
}

void SandboxPhysics::setStaticShape(uint32_t meshKey, const std::shared_ptr<void>& cooked) {
    if (!impl_ || !impl_->initialized || cooked == nullptr) return;
    impl_->staticShapes[meshKey] = *static_cast<const JPH::ShapeRefC*>(cooked.get());
}

void SandboxPhysics::forgetStaticShape(uint32_t meshKey) {
    if (impl_) impl_->staticShapes.erase(meshKey);
}

bool SandboxPhysics::setBodyHull(int bodyIndex, const std::vector<glm::vec3>& points, float mass) {
    if (!impl_ || !impl_->initialized || bodyIndex < 0 ||
        static_cast<size_t>(bodyIndex) >= impl_->bodies.size() || points.size() < 4u) return false;
    const Impl::BodyEntry& entry = impl_->bodies[static_cast<size_t>(bodyIndex)];
    JPH::Array<JPH::Vec3> hullPoints;
    hullPoints.reserve(points.size());
    for (const glm::vec3& p : points) {
        hullPoints.push_back(JPH::Vec3(p.x * entry.scale.x, p.y * entry.scale.y, p.z * entry.scale.z));
    }
    JPH::ConvexHullShapeSettings hull(hullPoints, 0.005f);
    const JPH::ShapeSettings::ShapeResult made = hull.Create();
    if (!made.IsValid()) return false;
    impl_->physicsSystem->GetBodyInterface().SetShape(entry.id, made.Get(), true, JPH::EActivation::Activate);
    JPH::BodyLockWrite lock(impl_->physicsSystem->GetBodyLockInterface(), entry.id);
    if (lock.Succeeded() && lock.GetBody().GetMotionProperties() != nullptr) {
        JPH::MassProperties props = made.Get()->GetMassProperties();
        props.ScaleToMass(std::max(mass, 0.05f));
        lock.GetBody().GetMotionProperties()->SetMassProperties(JPH::EAllowedDOFs::All, props);
    }
    return true;
}

int SandboxPhysics::addStaticBody(uint32_t meshKey, const glm::mat4& transform, float friction,
                                  float restitution, std::string& error) {
    if (!impl_ || !impl_->initialized) {
        error = "Jolt physics not initialized";
        return -1;
    }
    auto it = impl_->staticShapes.find(meshKey);
    if (it == impl_->staticShapes.end()) {
        error = "static shape not registered";
        return -1;
    }
    glm::vec3 pos;
    glm::quat rot;
    glm::vec3 scale;
    decomposeTransform(transform, pos, rot, scale);
    // Static bodies ignore scale in Jolt transforms; if a uniform scale differs
    // from 1 we create a scaled shape instance only when necessary.
    JPH::ShapeRefC shape = it->second;
    const float uniform = 0.5f * (scale.x + scale.z);
    if (std::fabs(uniform - 1.0f) > 1e-3f || std::fabs(scale.y - uniform) > 1e-3f) {
        JPH::ShapeSettings::ShapeResult scaled = shape->ScaleShape(
            JPH::Vec3(scale.x, scale.y, scale.z));
        if (scaled.IsValid()) shape = scaled.Get();
    }
    JPH::BodyCreationSettings settings(shape.GetPtr(), JPH::Vec3(pos.x, pos.y, pos.z),
        JPH::Quat(rot.x, rot.y, rot.z, rot.w), JPH::EMotionType::Static, impl_->passable.count(meshKey) != 0u ? Layers::PLANT : Layers::NON_MOVING);
    settings.mFriction = std::max(friction, 0.01f);
    settings.mRestitution = std::max(restitution, 0.0f);
    JPH::BodyID id = impl_->physicsSystem->GetBodyInterface().CreateAndAddBody(settings,
        JPH::EActivation::DontActivate);
    if (id.IsInvalid()) {
        error = "Jolt static CreateAndAddBody failed";
        return -1;
    }
    impl_->staticBodies.push_back(id);
    return static_cast<int>(impl_->staticBodies.size() - 1u);
}

void SandboxPhysics::setPassable(uint32_t meshKey, bool passable) {
    if (!impl_) return;
    if (passable) impl_->passable.insert(meshKey);
    else impl_->passable.erase(meshKey);
}

bool SandboxPhysics::removeStaticBodyByIndex(int index) {
    if (!impl_ || !impl_->initialized || index < 0 ||
        static_cast<size_t>(index) >= impl_->staticBodies.size()) {
        return false;
    }
    JPH::BodyID& id = impl_->staticBodies[static_cast<size_t>(index)];
    if (!id.IsInvalid()) {
        JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
        bi.RemoveBody(id);
        bi.DestroyBody(id);
        id = JPH::BodyID();
    }
    return true;
}

bool SandboxPhysics::setStaticBodyTransform(int index, const glm::mat4& transform) {
    if (!impl_ || !impl_->initialized || index < 0 ||
        static_cast<size_t>(index) >= impl_->staticBodies.size()) {
        return false;
    }
    const JPH::BodyID id = impl_->staticBodies[static_cast<size_t>(index)];
    if (id.IsInvalid()) return false;
    glm::vec3 pos(0.0f);
    glm::quat rot(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 scale(1.0f);
    decomposeTransform(transform, pos, rot, scale);
    JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    bi.SetPositionAndRotation(id, JPH::RVec3(pos.x, pos.y, pos.z),
        JPH::Quat(rot.x, rot.y, rot.z, rot.w), JPH::EActivation::DontActivate);
    return true;
}

bool SandboxPhysics::addStaticBox(const glm::vec3& center, const glm::vec3& halfExtents,
                                  const glm::quat& rotation, float friction, float restitution,
                                  std::string& error) {
    if (!impl_ || !impl_->initialized) {
        error = "Jolt physics not initialized";
        return false;
    }
    JPH::ShapeRefC shape = new JPH::BoxShape(JPH::Vec3(
        std::max(halfExtents.x, 0.01f), std::max(halfExtents.y, 0.01f),
        std::max(halfExtents.z, 0.01f)));
    JPH::BodyCreationSettings settings(shape.GetPtr(),
        JPH::Vec3(center.x, center.y, center.z),
        JPH::Quat(rotation.x, rotation.y, rotation.z, rotation.w),
        JPH::EMotionType::Static, Layers::NON_MOVING);
    settings.mFriction = std::max(friction, 0.01f);
    settings.mRestitution = std::max(restitution, 0.0f);
    JPH::BodyID id = impl_->physicsSystem->GetBodyInterface().CreateAndAddBody(settings,
        JPH::EActivation::DontActivate);
    if (id.IsInvalid()) {
        error = "Jolt static box CreateAndAddBody failed";
        return false;
    }
    impl_->staticBodies.push_back(id);
    return true;
}

void SandboxPhysics::updateChunk(int chunkIndex, const Vertex* vertices, uint32_t vertexCount,
                                 const uint32_t* indices, uint32_t indexCount,
                                 const glm::vec3& chunkMin, const glm::vec3& chunkMax) {
    if (!impl_ || !impl_->initialized || chunkIndex < 0) {
        return;
    }
    if (static_cast<size_t>(chunkIndex) >= impl_->chunkBodies.size()) {
        impl_->chunkBodies.resize(static_cast<size_t>(chunkIndex) + 1u, JPH::BodyID());
    }
    JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    JPH::BodyID& oldId = impl_->chunkBodies[static_cast<size_t>(chunkIndex)];
    if (!oldId.IsInvalid()) {
        bi.RemoveBody(oldId);
        bi.DestroyBody(oldId);
        oldId = JPH::BodyID();
    }
    if (vertices != nullptr && indices != nullptr && vertexCount > 0 && indexCount >= 3) {
        JPH::ShapeRefC shape = makeMeshShape(vertices, vertexCount, indices, indexCount);
        if (shape != nullptr) {
            JPH::BodyCreationSettings bodySettings(shape.GetPtr(), JPH::Vec3::sZero(),
                JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::NON_MOVING);
            bodySettings.mFriction = 0.8f;
            bodySettings.mRestitution = 0.05f;
            oldId = bi.CreateAndAddBody(bodySettings, JPH::EActivation::DontActivate);
        } else {
            std::fprintf(stderr, "[jolt] chunk %d MeshShape failed\n", chunkIndex);
        }
    }
    JPH::AABox box(JPH::Vec3(chunkMin.x, chunkMin.y, chunkMin.z),
        JPH::Vec3(chunkMax.x, chunkMax.y, chunkMax.z));
    auto bpFilter = impl_->physicsSystem->GetDefaultBroadPhaseLayerFilter(Layers::MOVING);
    auto objFilter = impl_->physicsSystem->GetDefaultLayerFilter(Layers::MOVING);
    bi.ActivateBodiesInAABox(box, bpFilter, objFilter);
    ++impl_->activateCalls;
}

int SandboxPhysics::addBody(const SandboxPhysicsBodyDesc& desc, std::string& error) {
    if (!impl_ || !impl_->initialized) {
        error = "Jolt physics not initialized";
        return -1;
    }
    glm::vec3 pos;
    glm::quat rot;
    glm::vec3 scale;
    decomposeTransform(desc.transform, pos, rot, scale);

    JPH::ShapeRefC shape;
    const float sx = std::max(scale.x, 0.01f);
    const float sy = std::max(scale.y, 0.01f);
    const float sz = std::max(scale.z, 0.01f);
    switch (desc.colliderType) {
        case ColliderType::Capsule:
            shape = new JPH::CapsuleShape(0.5f * sy, 0.35f * std::min(sx, sz));
            break;
        case ColliderType::Convex:
            shape = new JPH::SphereShape(0.5f * std::min(sx, std::min(sy, sz)));
            break;
        case ColliderType::Mesh:
        case ColliderType::NodeCol:
        case ColliderType::Box:
        default:
            shape = new JPH::BoxShape(JPH::Vec3(desc.halfExtents.x * sx,
                desc.halfExtents.y * sy, desc.halfExtents.z * sz));
            break;
    }
    if (desc.hullPoints != nullptr && desc.hullPoints->size() >= 4u) {
        JPH::Array<JPH::Vec3> points;
        points.reserve(desc.hullPoints->size());
        for (const glm::vec3& p : *desc.hullPoints) {
            points.push_back(JPH::Vec3(p.x * sx, p.y * sy, p.z * sz));
        }
        JPH::ConvexHullShapeSettings hull(points, 0.005f);
        const JPH::ShapeSettings::ShapeResult made = hull.Create();
        if (made.IsValid()) shape = made.Get(); // else the box above
    }
    JPH::BodyCreationSettings settings(shape.GetPtr(),
        JPH::Vec3(pos.x, pos.y, pos.z),
        JPH::Quat(rot.x, rot.y, rot.z, rot.w),
        JPH::EMotionType::Dynamic, Layers::MOVING);
    settings.mFriction = std::max(desc.friction, 0.01f);
    settings.mRestitution = std::max(desc.restitution, 0.0f);
    settings.mLinearDamping = std::max(desc.linearDamping, 0.0f);
    settings.mAngularDamping = std::max(desc.angularDamping, 0.0f);
    settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    settings.mMassPropertiesOverride.mMass = std::max(desc.mass, 0.05f);
    settings.mLinearVelocity = JPH::Vec3(desc.linearVelocity.x, desc.linearVelocity.y,
        desc.linearVelocity.z);
    settings.mAngularVelocity = JPH::Vec3(desc.angularVelocity.x, desc.angularVelocity.y,
        desc.angularVelocity.z);
    settings.mGravityFactor = 1.0f;
    if (desc.ccd) {
        settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
    }
    if (desc.collisionGroup != 0u && impl_->ignoreGroupFilter != nullptr) {
        JPH::CollisionGroup cg(impl_->ignoreGroupFilter, desc.collisionGroup,
            JPH::CollisionGroup::SubGroupID(0));
        settings.mCollisionGroup = cg;
    }
    JPH::BodyID id = impl_->physicsSystem->GetBodyInterface().CreateAndAddBody(settings,
        desc.sleeping ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    if (id.IsInvalid()) {
        error = "Jolt CreateAndAddBody failed";
        return -1;
    }
    impl_->physicsSystem->GetBodyInterface().SetGravityFactor(id, 1.0f);
    Impl::BodyEntry entry;
    entry.id = id;
    entry.scale = scale;
    entry.halfExtents = desc.halfExtents;
    entry.assetId = desc.assetId;
    impl_->bodies.push_back(entry);
    return static_cast<int>(impl_->bodies.size() - 1u);
}

void SandboxPhysics::step(float dt, float fixedDt) {
    if (!impl_ || !impl_->initialized) return;
    const float fixed = std::clamp(fixedDt, 1.0f / 240.0f, 1.0f / 20.0f);
    impl_->accumulator = std::min(impl_->accumulator + std::clamp(dt, 0.0f, 0.05f), fixed * 4.0f);
    int steps = 0;
    while (impl_->accumulator + 1e-5f >= fixed && steps < 4) {
        impl_->physicsSystem->Update(fixed, 1, impl_->tempAllocator, impl_->jobSystem);
        impl_->accumulator = std::max(0.0f, impl_->accumulator - fixed);
        ++impl_->stepCount;
        ++steps;
    }
}

void SandboxPhysics::getBodyStates(std::vector<SandboxPhysicsBodyState>& outStates) const {
    outStates.clear();
    if (!impl_ || !impl_->initialized) return;
    const JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    outStates.reserve(impl_->bodies.size());
    for (const Impl::BodyEntry& entry : impl_->bodies) {
        SandboxPhysicsBodyState state;
        const JPH::RVec3 p = bi.GetPosition(entry.id);
        const JPH::Quat q = bi.GetRotation(entry.id);
        const glm::vec3 gp(p.GetX(), p.GetY(), p.GetZ());
        const glm::quat gq(q.GetW(), q.GetX(), q.GetY(), q.GetZ());
        state.transform = glm::translate(glm::mat4(1.0f), gp) *
            glm::mat4_cast(gq) * glm::scale(glm::mat4(1.0f), entry.scale);
        state.linearVelocity = toGlmVec3(bi.GetLinearVelocity(entry.id));
        state.angularVelocity = toGlmVec3(bi.GetAngularVelocity(entry.id));
        state.awake = bi.IsActive(entry.id);
        outStates.push_back(state);
    }
}

bool SandboxPhysics::castRay(const glm::vec3& origin, const glm::vec3& dir, float maxDistance,
                             glm::vec3& outHitPos, glm::vec3& outHitNormal, uint32_t& outBodyId,
                             bool& outDynamic, bool solidOnly) const {
    if (!impl_ || !impl_->initialized) return false;
    const glm::vec3 d = glm::normalize(dir);
    JPH::RayCastResult hit;
    JPH::RRayCast ray(JPH::RVec3(origin.x, origin.y, origin.z),
        JPH::Vec3(d.x, d.y, d.z) * maxDistance);
    class SkipPlants final : public JPH::ObjectLayerFilter {
    public:
        explicit SkipPlants(bool on) : on_(on) {}
        bool ShouldCollide(JPH::ObjectLayer layer) const override { return !on_ || layer != Layers::PLANT; }
    private:
        bool on_;
    };
    const SkipPlants layers(solidOnly);
    if (!impl_->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, hit, {}, layers)) {
        return false;
    }
    const float dist = hit.mFraction * maxDistance;
    outHitPos = origin + d * dist;
    outBodyId = hit.mBodyID.GetIndexAndSequenceNumber();
    outDynamic = false;
    outHitNormal = -d;
    JPH::BodyLockRead lock(impl_->physicsSystem->GetBodyLockInterface(), hit.mBodyID);
    if (lock.Succeeded()) {
        const JPH::Body& body = lock.GetBody();
        const JPH::Vec3 n = body.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2,
            JPH::RVec3(outHitPos.x, outHitPos.y, outHitPos.z));
        outHitNormal = toGlmVec3(n);
        outDynamic = body.IsDynamic();
    }
    ++impl_->raycastCount;
    return true;
}

bool SandboxPhysics::bodyTransform(uint32_t bodyId, glm::mat4& outTransform,
                                   glm::vec3& outHalfExtents) const {
    if (!impl_ || !impl_->initialized) return false;
    const JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    for (const Impl::BodyEntry& entry : impl_->bodies) {
        if (entry.id.GetIndexAndSequenceNumber() == bodyId) {
            const JPH::RVec3 p = bi.GetPosition(entry.id);
            const JPH::Quat q = bi.GetRotation(entry.id);
            const glm::quat gq(q.GetW(), q.GetX(), q.GetY(), q.GetZ());
            outTransform = glm::translate(glm::mat4(1.0f),
                glm::vec3(p.GetX(), p.GetY(), p.GetZ())) *
                glm::mat4_cast(gq) * glm::scale(glm::mat4(1.0f), entry.scale);
            outHalfExtents = entry.halfExtents;
            return true;
        }
    }
    return false;
}

bool SandboxPhysics::setBodyTransformByIndex(int bodyIndex, const glm::mat4& transform,
                                            const glm::vec3& linearVelocity) {
    if (!impl_ || !impl_->initialized || bodyIndex < 0 ||
        static_cast<size_t>(bodyIndex) >= impl_->bodies.size()) {
        return false;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    const JPH::BodyID id = impl_->bodies[static_cast<size_t>(bodyIndex)].id;
    if (id.IsInvalid()) return false;
    glm::vec3 pos(0.0f);
    glm::quat rot(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 scale(1.0f);
    decomposeTransform(transform, pos, rot, scale);
    bi.SetPositionAndRotation(id, JPH::RVec3(pos.x, pos.y, pos.z),
        JPH::Quat(rot.x, rot.y, rot.z, rot.w), JPH::EActivation::Activate);
    bi.SetLinearVelocity(id, JPH::Vec3(linearVelocity.x, linearVelocity.y, linearVelocity.z));
    return true;
}

bool SandboxPhysics::setBodyVelocityByIndex(int bodyIndex, const glm::vec3& linearVelocity,
                                           const glm::vec3& angularVelocity) {
    if (!impl_ || !impl_->initialized || bodyIndex < 0 ||
        static_cast<size_t>(bodyIndex) >= impl_->bodies.size()) {
        return false;
    }
    JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    const JPH::BodyID id = impl_->bodies[static_cast<size_t>(bodyIndex)].id;
    if (id.IsInvalid()) return false;
    bi.ActivateBody(id);
    bi.SetLinearVelocity(id, JPH::Vec3(linearVelocity.x, linearVelocity.y, linearVelocity.z));
    bi.SetAngularVelocity(id, JPH::Vec3(angularVelocity.x, angularVelocity.y, angularVelocity.z));
    return true;
}

void SandboxPhysics::addImpulse(uint32_t bodyId, const glm::vec3& impulse) {
    if (!impl_ || !impl_->initialized) return;
    JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    for (const Impl::BodyEntry& entry : impl_->bodies) {
        if (entry.id.GetIndexAndSequenceNumber() == bodyId) {
            bi.ActivateBody(entry.id);
            bi.AddImpulse(entry.id, JPH::Vec3(impulse.x, impulse.y, impulse.z));
            ++impl_->impulseCount;
            return;
        }
    }
}

void SandboxPhysics::setBodyCollisionGroup(int bodyIndex, uint32_t group) {
    if (!impl_ || !impl_->initialized) return;
    if (bodyIndex < 0 || static_cast<size_t>(bodyIndex) >= impl_->bodies.size()) return;
    JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    const JPH::BodyID id = impl_->bodies[static_cast<size_t>(bodyIndex)].id;
    if (id.IsInvalid()) return;
    if (group == 0u || impl_->ignoreGroupFilter == nullptr) {
        bi.SetCollisionGroup(id, JPH::CollisionGroup());
    } else {
        JPH::CollisionGroup cg(impl_->ignoreGroupFilter, group,
            JPH::CollisionGroup::SubGroupID(0));
        bi.SetCollisionGroup(id, cg);
    }
    bi.ActivateBody(id);
}

uint32_t SandboxPhysics::bodyCollisionGroup(int bodyIndex) const {
    if (!impl_ || !impl_->initialized) return 0u;
    if (bodyIndex < 0 || static_cast<size_t>(bodyIndex) >= impl_->bodies.size()) return 0u;
    const JPH::BodyID id = impl_->bodies[static_cast<size_t>(bodyIndex)].id;
    if (id.IsInvalid()) return 0u;
    const JPH::CollisionGroup cg = impl_->physicsSystem->GetBodyInterface().GetCollisionGroup(id);
    const uint32_t g = cg.GetGroupID();
    return g == JPH::CollisionGroup::cInvalidGroup ? 0u : g;
}

void SandboxPhysics::setBodyDamping(int bodyIndex, float linearDamping, float angularDamping) {
    if (!impl_ || !impl_->initialized) return;
    if (bodyIndex < 0 || static_cast<size_t>(bodyIndex) >= impl_->bodies.size()) return;
    const JPH::BodyID id = impl_->bodies[static_cast<size_t>(bodyIndex)].id;
    if (id.IsInvalid()) return;
    JPH::BodyLockWrite lock(impl_->physicsSystem->GetBodyLockInterface(), id);
    if (!lock.Succeeded()) return;
    JPH::Body& body = lock.GetBody();
    if (body.GetMotionProperties() != nullptr) {
        body.GetMotionProperties()->SetLinearDamping(std::max(linearDamping, 0.0f));
        body.GetMotionProperties()->SetAngularDamping(std::max(angularDamping, 0.0f));
    }
}

int SandboxPhysics::applyRadialImpulse(const glm::vec3& center, float radius, float strength) {
    if (!impl_ || !impl_->initialized) return 0;
    JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    int count = 0;
    for (const Impl::BodyEntry& entry : impl_->bodies) {
        const JPH::RVec3 p = bi.GetPosition(entry.id);
        const glm::vec3 d(p.GetX() - center.x, p.GetY() - center.y, p.GetZ() - center.z);
        const float dist = glm::length(d);
        if (dist > radius) continue;
        const glm::vec3 dir = dist > 1e-3f ? d / dist : glm::vec3(0.0f, 1.0f, 0.0f);
        const float falloff = 1.0f - dist / std::max(radius, 0.01f);
        bi.ActivateBody(entry.id);
        bi.AddImpulse(entry.id, JPH::Vec3(dir.x, dir.y, dir.z) *
            (strength * falloff));
        ++count;
    }
    impl_->impulseCount += static_cast<uint64_t>(count);
    return count;
}

void SandboxPhysics::setGravityFactor(int bodyIndex, float factor) {
    if (!impl_ || !impl_->initialized || bodyIndex < 0 ||
        static_cast<size_t>(bodyIndex) >= impl_->bodies.size()) {
        return;
    }
    impl_->physicsSystem->GetBodyInterface().SetGravityFactor(
        impl_->bodies[static_cast<size_t>(bodyIndex)].id, factor);
}

void SandboxPhysics::updateActiveBubble(const glm::vec3& cameraPos, float radius) {
    if (!impl_ || !impl_->initialized) return;
    JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    const float r2 = radius * radius;
    for (const Impl::BodyEntry& entry : impl_->bodies) {
        const JPH::RVec3 p = bi.GetPosition(entry.id);
        const float dx = static_cast<float>(p.GetX()) - cameraPos.x;
        const float dy = static_cast<float>(p.GetY()) - cameraPos.y;
        const float dz = static_cast<float>(p.GetZ()) - cameraPos.z;
        const bool inside = dx * dx + dy * dy + dz * dz <= r2;
        const bool active = bi.IsActive(entry.id);
        if (!inside && active) {
            bi.DeactivateBody(entry.id);
        } else if (inside && !active) {
            bi.ActivateBody(entry.id);
        }
    }
}

int SandboxPhysics::activateBodiesInAABB(const glm::vec3& bmin, const glm::vec3& bmax) {
    if (!impl_ || !impl_->initialized) return 0;
    JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    int count = 0;
    for (const Impl::BodyEntry& entry : impl_->bodies) {
        const JPH::RVec3 p = bi.GetPosition(entry.id);
        const float x = static_cast<float>(p.GetX());
        const float y = static_cast<float>(p.GetY());
        const float z = static_cast<float>(p.GetZ());
        if (x < bmin.x || x > bmax.x || y < bmin.y || y > bmax.y || z < bmin.z || z > bmax.z) {
            continue;
        }
        bi.ActivateBody(entry.id);
        ++count;
    }
    return count;
}

bool SandboxPhysics::removeDynamicBodyByIndex(size_t index) {
    if (!impl_ || !impl_->initialized || index >= impl_->bodies.size()) return false;
    JPH::BodyInterface& bi = impl_->physicsSystem->GetBodyInterface();
    const JPH::BodyID id = impl_->bodies[index].id;
    if (!id.IsInvalid()) {
        bi.RemoveBody(id);
        bi.DestroyBody(id);
    }
    impl_->bodies.erase(impl_->bodies.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

int SandboxPhysics::raycastHitOwner(uint32_t bodyId, bool& outDynamic) const {
    outDynamic = false;
    if (!impl_ || !impl_->initialized) return -1;
    for (size_t i = 0; i < impl_->bodies.size(); ++i) {
        if (impl_->bodies[i].id.GetIndexAndSequenceNumber() == bodyId) {
            outDynamic = true;
            return static_cast<int>(i);
        }
    }
    for (size_t i = 0; i < impl_->staticBodies.size(); ++i) {
        if (impl_->staticBodies[i].GetIndexAndSequenceNumber() == bodyId) {
            outDynamic = false;
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool SandboxPhysics::createCharacter(const glm::vec3& footPosition, float radius, float halfHeight) {
    if (!impl_ || !impl_->initialized) return false;
    destroyCharacter();
    impl_->characterRadius = std::max(radius, 0.1f);
    impl_->characterHalfHeight = std::max(halfHeight, 0.1f);
    JPH::CharacterVirtualSettings settings;
    settings.mShape = new JPH::CapsuleShape(impl_->characterHalfHeight, impl_->characterRadius);
    settings.mMaxSlopeAngle = JPH::DegreesToRadians(50.0f);
    settings.mMass = 70.0f;
    settings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;
    settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -impl_->characterRadius);
    const float footToCenter = impl_->characterHalfHeight + impl_->characterRadius;
    impl_->character = std::make_unique<JPH::CharacterVirtual>(&settings,
        JPH::RVec3(footPosition.x, footPosition.y + footToCenter, footPosition.z),
        JPH::Quat::sIdentity(), 0, impl_->physicsSystem.get());
    impl_->characterListener = std::make_unique<CharacterListenerImpl>();
    impl_->character->SetListener(impl_->characterListener.get());
    auto bpFilter = impl_->physicsSystem->GetDefaultBroadPhaseLayerFilter(Layers::MOVING);
    auto objFilter = impl_->physicsSystem->GetDefaultLayerFilter(Layers::MOVING);
    impl_->character->RefreshContacts(bpFilter, objFilter, JPH::BodyFilter(), JPH::ShapeFilter(),
        *impl_->tempAllocator);
    return true;
}

void SandboxPhysics::destroyCharacter() {
    if (!impl_) return;
    impl_->character.reset();
    impl_->characterListener.reset();
}

void SandboxPhysics::setCharacterPosition(const glm::vec3& footPosition) {
    if (!impl_ || !impl_->character) return;
    const float footToCenter = impl_->characterHalfHeight + impl_->characterRadius;
    impl_->character->SetPosition(JPH::RVec3(footPosition.x, footPosition.y + footToCenter,
        footPosition.z));
}

glm::vec3 SandboxPhysics::characterFootPosition() const {
    if (!impl_ || !impl_->character) return glm::vec3(0.0f);
    const float footToCenter = impl_->characterHalfHeight + impl_->characterRadius;
    const JPH::RVec3 p = impl_->character->GetPosition();
    return glm::vec3(p.GetX(), p.GetY() - footToCenter, p.GetZ());
}

void SandboxPhysics::updateCharacter(float dt, const glm::vec3& desiredVelocity, float jumpSpeed,
                                     bool& outGrounded, glm::vec3& outVelocity) {
    outGrounded = false;
    outVelocity = glm::vec3(0.0f);
    if (!impl_ || !impl_->character || dt <= 0.0f) return;
    const JPH::Vec3 cur = impl_->character->GetLinearVelocity();
    const bool grounded = impl_->character->IsSupported();
    JPH::Vec3 vel;
    if (grounded) {
        const JPH::Vec3 groundVel = impl_->character->GetGroundVelocity();
        vel = JPH::Vec3(groundVel.GetX() + desiredVelocity.x, 0.0f,
            groundVel.GetZ() + desiredVelocity.z);
        if (jumpSpeed > 0.0f && desiredVelocity.y > 0.5f) {
            vel.SetY(jumpSpeed);
        }
    } else {
        vel = JPH::Vec3(desiredVelocity.x, cur.GetY() - 9.81f * dt, desiredVelocity.z);
    }
    if (!std::isfinite(vel.GetX()) || !std::isfinite(vel.GetY()) || !std::isfinite(vel.GetZ())) {
        vel = JPH::Vec3::sZero();
    }
    impl_->character->SetLinearVelocity(vel);
    JPH::CharacterVirtual::ExtendedUpdateSettings settings;
    settings.mStickToFloorStepDown = JPH::Vec3(0.0f, -0.5f, 0.0f);
    settings.mWalkStairsStepUp = JPH::Vec3(0.0f, 0.4f, 0.0f);
    auto bpFilter = impl_->physicsSystem->GetDefaultBroadPhaseLayerFilter(Layers::MOVING);
    auto objFilter = impl_->physicsSystem->GetDefaultLayerFilter(Layers::MOVING);
    impl_->character->ExtendedUpdate(std::clamp(dt, 0.0f, 0.05f), JPH::Vec3(0.0f, -9.81f, 0.0f),
        settings, bpFilter, objFilter, JPH::BodyFilter(), JPH::ShapeFilter(),
        *impl_->tempAllocator);
    const JPH::Vec3 newVel = impl_->character->GetLinearVelocity();
    outVelocity = glm::vec3(std::isfinite(newVel.GetX()) ? newVel.GetX() : 0.0f,
        std::isfinite(newVel.GetY()) ? newVel.GetY() : 0.0f,
        std::isfinite(newVel.GetZ()) ? newVel.GetZ() : 0.0f);
    outGrounded = impl_->character->IsSupported();
    const glm::vec3 foot = characterFootPosition();
    if (!std::isfinite(foot.x) || !std::isfinite(foot.y) || !std::isfinite(foot.z)) {
        setCharacterPosition(glm::vec3(0.0f, 2.0f, 0.0f));
    }
}

bool SandboxPhysics::characterInitialized() const {
    return impl_ && impl_->character != nullptr;
}

bool SandboxPhysics::active() const {
    return impl_ && impl_->initialized;
}

size_t SandboxPhysics::bodyCount() const {
    return (impl_ && impl_->initialized) ? impl_->bodies.size() : 0u;
}

size_t SandboxPhysics::staticChunkCount() const {
    if (!impl_ || !impl_->initialized) return 0u;
    size_t count = 0;
    for (const JPH::BodyID& id : impl_->chunkBodies) {
        if (!id.IsInvalid()) ++count;
    }
    return count;
}

uint64_t SandboxPhysics::activateCalls() const {
    return (impl_ && impl_->initialized) ? impl_->activateCalls : 0u;
}

int SandboxPhysics::jobThreadCount() const {
    return (impl_ && impl_->initialized) ? impl_->jobThreads : 0;
}

bool SandboxPhysics::singleThreaded() const {
    return (impl_ && impl_->initialized) ? impl_->singleThread : true;
}

uint64_t SandboxPhysics::raycastCount() const {
    return (impl_ && impl_->initialized) ? impl_->raycastCount : 0u;
}

uint64_t SandboxPhysics::impulseCount() const {
    return (impl_ && impl_->initialized) ? impl_->impulseCount : 0u;
}
