// Breaking things: any body, any mesh.
//
// A blow first leaves a crack. Enough of them at one spot cut a bite out of the body's own
// mesh (mesh_fracture.h) and leave its pieces sitting in the hole with real gaps between them,
// so light comes through. The next blow knocks them out. Small things fall apart whole.
// Nothing here knows an asset by name or id; what differs is the material's style, hardness
// and weight, all of it in kinds() below.
#include "meshlet.h"

#include "hitch_log.h"
#include "impact_audio.h"
#include "material_profile.h"

#include "stats.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <limits>

namespace {

struct Kind {
    fracture::Style style;
    float toughness; // blows needed, as a factor on "Hits to break"
    float density;   // kg/m3
    float biteScale; // size of a bite
    int innerMaterial; // -1 = same as the surface that was hit
    uint32_t dust;   // 0 stone, 1 wood, 2 earth
    int sound;       // impact audio material
    const char* item; // what a piece is called in the bag
};

const Kind& kindOf(BreakMaterial m) {
    using fracture::Style;
    static const Kind stone{Style::Blocks, 1.15f, 2400.0f, 1.0f, 12, 0u, 4, "stone_rubble"};
    static const Kind brick{Style::Blocks, 0.9f, 1900.0f, 0.9f, 12, 0u, 4, "brick_rubble"};
    static const Kind cobble{Style::Rubble, 0.9f, 2300.0f, 0.9f, 14, 2u, 7, "cobblestone"};
    static const Kind timber{Style::Splinters, 1.0f, 650.0f, 0.95f, 13, 1u, 5, "wood_scrap"};
    static const Kind plank{Style::Splinters, 0.8f, 600.0f, 0.9f, 13, 1u, 5, "wood_scrap"};
    static const Kind plaster{Style::Plates, 0.6f, 1300.0f, 1.2f, 12, 0u, 4, "plaster_rubble"};
    static const Kind thatch{Style::Plates, 0.5f, 160.0f, 1.2f, 13, 1u, 5, "straw_bundle"};
    static const Kind slate{Style::Plates, 0.7f, 2600.0f, 1.0f, -1, 0u, 6, "slate_shard"};
    static const Kind glass{Style::Shards, 0.25f, 2500.0f, 1.3f, -1, 0u, 6, "glass_shard"};
    static const Kind iron{Style::Plates, 2.6f, 7600.0f, 0.75f, -1, 0u, 6, "iron_scrap"};
    static const Kind foliage{Style::Rubble, 0.2f, 60.0f, 1.3f, -1, 2u, 5, "plant_fibre"};
    static const Kind earth{Style::Rubble, 0.5f, 1500.0f, 1.25f, 14, 2u, 7, "earth"};
    static const Kind other{Style::Rubble, 0.9f, 1500.0f, 1.0f, -1, 0u, 4, "rubble"};
    switch (m) {
        case BreakMaterial::AshlarBlock: return stone;
        case BreakMaterial::Brick: return brick;
        case BreakMaterial::CobblePaving: return cobble;
        case BreakMaterial::TimberBeam: return timber;
        case BreakMaterial::PlankDoor: return plank;
        case BreakMaterial::PlasterInfill: return plaster;
        case BreakMaterial::Thatch: return thatch;
        case BreakMaterial::SlateTile: return slate;
        case BreakMaterial::Glass: return glass;
        case BreakMaterial::Iron: return iron;
        case BreakMaterial::Foliage: return foliage;
        case BreakMaterial::Earth: return earth;
        default: return other;
    }
}

// Houses, keeps and their walls take several times what a crate or a barrel takes.
bool isBuilding(const AssetRecord& rec, float longest) {
    if (longest < 2.4f) return false;
    for (const char* w : {"lamp", "sign", "cart", "fence", "bench", "table", "barrel", "chest", "crate"}) {
        if (rec.name.find(w) != std::string::npos) return false; // furniture of the street, whatever its tag says
    }
    if (rec.meta.supportTag == "structure" || rec.meta.supportTag == "foundation") return true;
    std::string n = rec.name;
    for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char* w : {"house", "castle", "keep", "tower", "fort", "hall", "church", "cathedral", "barn", "stable",
             "shelter", "inn_shell", "palace", "wall", "gate_piece", "battlement"}) {
        if (n.find(w) != std::string::npos && n.find("fence") == std::string::npos) return true;
    }
    return false;
}

// Hollow things and things put together from boards fall apart as a whole. A bite out of a chest
// only opened a view into its unlit inside.
bool fallsApartWhole(BreakMaterial m, const AssetRecord& rec, float longest, const std::string& recipe) {
    const bool wood = m == BreakMaterial::PlankDoor || m == BreakMaterial::TimberBeam;
    return wood && longest < 1.9f && recipe.empty() && !assetIsTreeFlora(rec.name);
}

const Kind& pieceKind(int stored, const AssetRecord& rec) {
    return kindOf(stored >= 0 ? static_cast<BreakMaterial>(stored) : classifyBreakMaterial(rec.name, rec.meta.supportTag));
}

float hash01(uint32_t& s) {
    s = s * 747796405u + 2891336453u;
    const uint32_t w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
    return static_cast<float>((w >> 22u) ^ w) * 2.3283064365386963e-10f;
}

void worldBounds(const glm::mat4& xf, const glm::vec3& lo, const glm::vec3& hi, glm::vec3& outLo,
                 glm::vec3& outHi) {
    const glm::vec3 c = glm::vec3(xf * glm::vec4(0.5f * (lo + hi), 1.0f));
    const glm::vec3 e = 0.5f * (hi - lo);
    const glm::mat3 m(xf);
    const glm::vec3 w = glm::abs(m[0]) * e.x + glm::abs(m[1]) * e.y + glm::abs(m[2]) * e.z;
    outLo = c - w;
    outHi = c + w;
}

float averageScale(const glm::mat4& xf) {
    return std::cbrt(std::max(std::fabs(glm::determinant(glm::mat3(xf))), 1e-12f));
}

std::vector<glm::vec3> pointsOf(const std::vector<Vertex>& vertices) {
    std::vector<glm::vec3> p;
    p.reserve(vertices.size());
    for (const Vertex& v : vertices) p.emplace_back(v.position[0], v.position[1], v.position[2]);
    return p;
}

// What a falling piece lands on: its wood. Pure leaves count at a third of their spread.
std::vector<glm::vec3> woodPoints(const MeshAsset& mesh, const std::vector<uint8_t>& thin) {
    std::vector<glm::vec3> p;
    const bool perTri = mesh.triangleMaterials.size() * 3u == mesh.indices.size();
    std::vector<uint8_t> used(mesh.vertices.size(), 0u);
    for (size_t i = 0; i < mesh.indices.size(); ++i) {
        const uint32_t m = perTri ? mesh.triangleMaterials[i / 3u] : mesh.materialIndex;
        if ((m < thin.size() && thin[m] != 0u) || used[mesh.indices[i]] != 0u) continue;
        used[mesh.indices[i]] = 1u;
        const Vertex& v = mesh.vertices[mesh.indices[i]];
        p.emplace_back(v.position[0], v.position[1], v.position[2]);
    }
    if (p.size() >= 4u) return p;
    p = pointsOf(mesh.vertices);
    const glm::vec3 c = 0.5f * (mesh.boundsMin + mesh.boundsMax);
    for (glm::vec3& q : p) {
        q.x = c.x + (q.x - c.x) * 0.35f;
        q.z = c.z + (q.z - c.z) * 0.35f;
    }
    return p;
}

std::string biteStep(const fracture::Bite& b, const std::vector<int>& loose) {
    char buf[320];
    std::snprintf(buf, sizeof(buf), "b%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%u,%d,%u",
        static_cast<double>(b.center.x), static_cast<double>(b.center.y), static_cast<double>(b.center.z),
        static_cast<double>(b.normal.x), static_cast<double>(b.normal.y), static_cast<double>(b.normal.z),
        static_cast<double>(b.radius), static_cast<double>(b.uvPerUnit), b.seed, static_cast<int>(b.style),
        b.innerMaterial);
    std::string s(buf);
    for (int k : loose) s += "," + std::to_string(k);
    return s;
}

std::string shatterStep(int count, fracture::Style style, uint32_t seed, uint32_t inner) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "s%d,%d,%u,%u", count, static_cast<int>(style), seed, inner);
    return buf;
}

bool isLamp(const std::string& name) {
    for (const char* w : {"lantern", "candle", "candelabra", "brazier", "torch", "lamp", "fire_pit", "chandelier"}) {
        if (name.find(w) != std::string::npos) return true;
    }
    return false;
}

std::string join(const std::string& a, const std::string& b) { return a.empty() ? b : a + "|" + b; }

} // namespace

struct MeshletRenderer::BreakJob {
    uint64_t body = 0;
    // Input, copied so the game can go on while a worker cuts.
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> materials;
    std::vector<uint8_t> thin;
    uint32_t materialIndex = 0;
    glm::mat4 xf{1.0f};
    bool standing = true;
    std::string recipeBase;
    // What can hold the body: ground heights over its footprint and its neighbours.
    glm::vec3 lo{0.0f};
    glm::vec3 hi{0.0f};
    static constexpr int kGround = 7;
    float ground[kGround][kGround] = {};
    std::vector<std::pair<glm::vec3, glm::vec3>> neighbours;
    // The cut.
    bool whole = false;
    int pieceCount = 0;
    fracture::Bite bite;
    int material = 0; // BreakMaterial of what was hit
    glm::vec3 hitPos{0.0f};
    glm::vec3 hitNormal{0.0f};
    glm::vec3 dir{0.0f};
    float worldRadius = 0.3f;
    float power = 1.0f;
    bool loosenOnly = false;
    float hold = 0.0f; // blows the loosened pieces still take
    // Output.
    fracture::CarveResult result;
    std::shared_ptr<void> restShape;
    std::vector<std::shared_ptr<void>> pieceShapes;
    std::future<void> done;

    static bool held(const glm::vec3& p, const void* user) {
        const BreakJob& j = *static_cast<const BreakJob*>(user);
        const glm::vec3 w(j.xf * glm::vec4(p, 1.0f));
        const glm::vec3 span = glm::max(j.hi - j.lo, glm::vec3(1e-3f));
        const float gx = std::clamp((w.x - j.lo.x) / span.x, 0.0f, 1.0f) * static_cast<float>(kGround - 1);
        const float gz = std::clamp((w.z - j.lo.z) / span.z, 0.0f, 1.0f) * static_cast<float>(kGround - 1);
        const int ix = std::min(static_cast<int>(gx), kGround - 2);
        const int iz = std::min(static_cast<int>(gz), kGround - 2);
        const float fx = gx - static_cast<float>(ix);
        const float fz = gz - static_cast<float>(iz);
        const float h = glm::mix(glm::mix(j.ground[iz][ix], j.ground[iz][ix + 1], fx),
            glm::mix(j.ground[iz + 1][ix], j.ground[iz + 1][ix + 1], fx), fz);
        if (w.y <= h + 0.08f) return true;
        for (const auto& [a, b] : j.neighbours) {
            if (glm::all(glm::greaterThanEqual(w, a)) && glm::all(glm::lessThanEqual(w, b))) return true;
        }
        return false;
    }

    void run() {
        const fracture::SourceMesh src{&vertices, &indices, &materials, materialIndex, &thin};
        if (whole) {
            result.pieces = fracture::shatter(src, pieceCount, bite.style, bite.seed, bite.innerMaterial);
            result.changed = !result.pieces.empty();
            return;
        }
        result = fracture::carve(src, bite, standing ? &BreakJob::held : nullptr, this);
        if (!result.changed || !standing) return;
        const auto cook = [](const fracture::MeshPart& m) {
            return SandboxPhysics::cookStaticShape(m.vertices.data(), static_cast<uint32_t>(m.vertices.size()),
                m.indices.data(), static_cast<uint32_t>(m.indices.size()));
        };
        if (!result.rest.empty()) restShape = cook(result.rest);
        for (const fracture::Piece& p : result.pieces) pieceShapes.push_back(cook(p.mesh));
    }
};

AssetID MeshletRenderer::makeBrokenAsset(const AssetRecord& like, fracture::MeshPart&& part,
                                         uint32_t materialIndex, const std::shared_ptr<void>& staticShape,
                                         AssetID reuse) {
    const std::string name = like.name; // "like" may move when an asset is added
    const AssetMeta meta = like.meta;
    if (reuse == kInvalidAssetId && !freeBrokenAssets_.empty()) {
        reuse = freeBrokenAssets_.back();
        freeBrokenAssets_.pop_back();
    }
    AssetID id = reuse;
    MeshHandle handle = kInvalidMeshHandle;
    if (AssetRecord* rec = assets_.findAssetMutable(id)) {
        rec->name = name;
        rec->meta = meta;
        handle = rec->mesh;
    } else {
        handle = assets_.addMesh(name, {}, {}, materialIndex, "runtime:broken");
        id = assets_.addRuntimeAsset(name, handle, meta);
    }
    MeshAsset* mesh = assets_.findMeshMutable(handle);
    if (mesh == nullptr) return kInvalidAssetId;
    mesh->name = name;
    mesh->vertices = std::move(part.vertices);
    mesh->indices = std::move(part.indices);
    mesh->triangleMaterials = std::move(part.triangleMaterials);
    mesh->materialIndex = materialIndex;
    mesh->boundsMin = part.boundsMin;
    mesh->boundsMax = part.boundsMax;
    meshRtFlags_.erase(handle);
    std::string err;
    if (accelManagerReady_ && !accelManager_.createOrUpdateBlas(handle, mesh->vertices.data(),
            static_cast<uint32_t>(mesh->vertices.size()), mesh->indices.data(),
            static_cast<uint32_t>(mesh->indices.size()), true, err)) {
        std::fprintf(stderr, "[break] BLAS build failed: %s\n", err.c_str());
    }
    if (physicsActive_) {
        if (staticShape != nullptr) physics_.setStaticShape(handle, staticShape);
        else physics_.forgetStaticShape(handle);
    }
    return id;
}

void MeshletRenderer::freeBrokenAsset(const SandboxBody& body) {
    if (body.breakSource == kInvalidAssetId || body.assetId < kFirstRuntimeAsset) return;
    int users = 0;
    for (const SandboxBody& b : sandboxBodies_) users += b.assetId == body.assetId ? 1 : 0;
    if (users <= 1) freeBrokenAssets_.push_back(body.assetId);
}

bool MeshletRenderer::applyBreakRecipe(SandboxBody& body, const std::string& recipe) {
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    const MeshAsset* mesh = rec != nullptr ? assets_.findMesh(rec->mesh) : nullptr;
    if (mesh == nullptr) return false;
    fracture::MeshPart now;
    now.vertices = mesh->vertices;
    now.indices = mesh->indices;
    now.triangleMaterials = mesh->triangleMaterials;
    now.boundsMin = mesh->boundsMin;
    now.boundsMax = mesh->boundsMax;
    uint32_t material = mesh->materialIndex;
    fracture::CarveResult last;
    size_t at = 0;
    bool piece = false;
    size_t lastStep = 0;
    while (at < recipe.size()) {
        size_t end = recipe.find('|', at);
        if (end == std::string::npos) end = recipe.size();
        const char kind = recipe[at];
        std::vector<double> n;
        const char* c = recipe.c_str() + at + 1u;
        while (c < recipe.c_str() + end) {
            char* next = nullptr;
            n.push_back(std::strtod(c, &next));
            if (next == c) return false;
            c = *next == ',' ? next + 1 : next;
        }
        lastStep = at;
        at = end + 1u;
        piece = false;
        const fracture::SourceMesh src{&now.vertices, &now.indices, &now.triangleMaterials, material, &thinMaterials_};
        if (kind == 'm' && n.size() == 1u) {
            material = static_cast<uint32_t>(n[0]);
            now.triangleMaterials.assign(now.indices.size() / 3u, material);
        } else if (kind == 'b' && n.size() >= 11u) {
            fracture::Bite b;
            b.center = {n[0], n[1], n[2]};
            b.normal = {n[3], n[4], n[5]};
            b.radius = static_cast<float>(n[6]);
            b.uvPerUnit = static_cast<float>(n[7]);
            b.seed = static_cast<uint32_t>(n[8]);
            b.style = static_cast<fracture::Style>(static_cast<int>(n[9]));
            b.innerMaterial = static_cast<uint32_t>(n[10]);
            std::vector<int> loose;
            for (size_t i = 11; i < n.size(); ++i) loose.push_back(static_cast<int>(n[i]));
            last = fracture::recarve(src, b, loose);
            if (!last.changed) return false;
            now = std::move(last.rest);
        } else if (kind == 's' && n.size() == 4u) {
            last = {};
            last.pieces = fracture::shatter(src, static_cast<int>(n[0]),
                static_cast<fracture::Style>(static_cast<int>(n[1])), static_cast<uint32_t>(n[2]),
                static_cast<uint32_t>(n[3]));
            now = {};
        } else if (kind == 'f' && n.size() == 8u) {
            fracture::FellResult cut = fracture::fell(src, {n[0], n[1], n[2]}, {n[3], n[4], n[5]},
                static_cast<uint32_t>(n[6]), static_cast<float>(n[7]));
            if (!cut.ok) return false;
            last = {};
            last.pieces.push_back(std::move(cut.top));
            now = std::move(cut.stump);
        } else if ((kind == 'p' || kind == 'i') && n.size() == 1u) {
            std::vector<fracture::Piece>& from = kind == 'p' ? last.pieces : last.islands;
            const size_t k = static_cast<size_t>(n[0]);
            if (k >= from.size()) return false;
            now = std::move(from[k].mesh);
            piece = kind == 'p';
        } else {
            return false;
        }
    }
    if (now.empty()) return false;
    const AssetID source = body.assetId;
    const glm::vec3 ext = now.boundsMax - now.boundsMin;
    std::shared_ptr<void> shape;
    const AssetID id = makeBrokenAsset(*rec, std::move(now), material, shape, kInvalidAssetId);
    const AssetRecord* made = assets_.findAsset(id);
    if (made == nullptr) return false;
    body.assetId = id;
    body.mesh = made->mesh;
    body.blasKey = made->mesh;
    body.halfExtents = glm::max(ext * 0.5f, glm::vec3(0.01f));
    body.breakSource = source;
    body.breakRecipe = recipe;
    const float s = averageScale(body.current);
    body.breakVolume = 0.5f * ext.x * ext.y * ext.z * s * s * s;
    if (piece && body.anchored) { // still sitting in its hole
        uint32_t group = 2166136261u;
        for (size_t i = 0; i < lastStep; ++i) group = (group ^ static_cast<uint8_t>(recipe[i])) * 16777619u;
        body.looseParent = ~uint64_t{0};
        body.looseGroup = group | 0x80000000u;
    }
    return true;
}

float MeshletRenderer::brokenPieceMass(const SandboxBody& body) const {
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    if (rec == nullptr) return 0.1f;
    const Kind& kind = pieceKind(body.fractureMaterial, *rec);
    return std::clamp(body.breakVolume * kind.density, 0.08f, 900.0f);
}

int MeshletRenderer::sandboxFindPiece(const glm::vec3& origin, const glm::vec3& dir, float reach,
                                      std::string& item, float& massKg) const {
    const auto usable = [&](const SandboxBody& b) {
        return !b.anchored && b.isRubble && !b.runtimeActor && !b.impactBall && b.physicsIndex >= 0;
    };
    // What the crosshair is on, else the piece closest to where the player looks.
    float hitDist = 0.0f;
    int best = sandboxRaycastBodyIndex(origin, dir, reach, &hitDist);
    if (best < 0 || !usable(sandboxBodies_[static_cast<size_t>(best)])) {
        best = -1;
        float bestScore = 0.34f; // tangent of the widest accepted angle
        for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
            const SandboxBody& b = sandboxBodies_[i];
            if (!usable(b)) continue;
            const glm::vec3 to = glm::vec3(b.current[3]) - origin;
            const float along = glm::dot(to, dir);
            if (along < 0.2f || along > reach) continue;
            const float score = glm::length(to - dir * along) / along;
            if (score < bestScore) {
                bestScore = score;
                best = static_cast<int>(i);
            }
        }
    }
    if (best < 0) return -1;
    const SandboxBody& b = sandboxBodies_[static_cast<size_t>(best)];
    const AssetRecord* rec = assets_.findAsset(b.assetId);
    if (rec == nullptr) return -1;
    const Kind& kind = pieceKind(b.fractureMaterial, *rec);
    if (b.breakSource != kInvalidAssetId) {
        massKg = brokenPieceMass(b);
    } else {
        const glm::vec3 half = b.halfExtents * averageScale(b.current);
        if (std::max(half.x, std::max(half.y, half.z)) > 0.3f) return -1; // a whole toppled object
        massKg = std::max(0.1f, 4.0f * half.x * half.y * half.z * kind.density);
    }
    item = kind.item;
    return best;
}

bool MeshletRenderer::sandboxDropPiece(const std::string& item, const glm::vec3& position,
                                       const glm::vec3& velocity) {
    if (!sandboxActive_ || !physicsActive_) return false;
    for (int m = 0; m <= kLastBreakMaterial; ++m) {
        if (item != kindOf(static_cast<BreakMaterial>(m)).item) continue;
        const Kind& kind = kindOf(static_cast<BreakMaterial>(m));
        const uint32_t mat = static_cast<uint32_t>(std::clamp(kind.sound, 4, 7));
        const AssetRecord* rec = assets_.findAsset(fractureChunkAssetByMat_[mat]);
        const MeshAsset* mesh = rec != nullptr ? assets_.findMesh(rec->mesh) : nullptr;
        if (mesh == nullptr) return false;
        const glm::vec3 ext = glm::max(mesh->boundsMax - mesh->boundsMin, glm::vec3(1e-3f));
        const float s = 0.26f / std::max(ext.x, std::max(ext.y, ext.z));
        SandboxBody b;
        b.persistentId = nextPersistentId_++;
        b.assetId = rec->id;
        b.mesh = rec->mesh;
        b.blasKey = mesh->blasKey;
        b.current = glm::translate(glm::mat4(1.0f), position) * glm::scale(glm::mat4(1.0f), glm::vec3(s));
        b.previous = b.current;
        b.halfExtents = ext * 0.5f;
        b.awake = true;
        b.isRubble = true;
        b.rubbleSeq = ++rubbleSeqCounter_;
        SandboxPhysicsBodyDesc desc;
        desc.assetId = rec->id;
        desc.mass = std::max(0.2f, 0.4f * ext.x * ext.y * ext.z * s * s * s * kind.density);
        desc.friction = 0.7f;
        desc.restitution = 0.06f;
        desc.transform = b.current;
        desc.halfExtents = b.halfExtents;
        desc.linearVelocity = velocity;
        desc.angularVelocity = glm::vec3(velocity.z, 0.4f, -velocity.x);
        std::string err;
        b.physicsIndex = physics_.addBody(desc, err);
        if (b.physicsIndex < 0) return false;
        sandboxBodies_.push_back(b);
        geometryListDirty_ = true;
        trimRubblePool();
        return true;
    }
    return false;
}

int MeshletRenderer::breakMaterialAt(const SandboxBody& body, const glm::vec3& hitPos) const {
    if (body.fractureMaterial >= 0) return body.fractureMaterial;
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    const MeshAsset* mesh = assets_.findMesh(body.mesh);
    if (rec == nullptr || mesh == nullptr) return static_cast<int>(BreakMaterial::Generic);
    const BreakMaterial whole = classifyBreakMaterial(rec->name, rec->meta.supportTag);
    const size_t count = mesh->indices.size() / 3u;
    if (mesh->triangleMaterials.size() != count) return static_cast<int>(whole);
    // The triangle under the blow.
    const glm::vec3 p(glm::inverse(body.current) * glm::vec4(hitPos, 1.0f));
    float best = std::numeric_limits<float>::max();
    uint32_t material = 0;
    for (size_t t = 0; t < count; ++t) {
        glm::vec3 v[3];
        for (size_t k = 0; k < 3; ++k) {
            const Vertex& s = mesh->vertices[mesh->indices[t * 3u + k]];
            v[k] = {s.position[0], s.position[1], s.position[2]};
        }
        const glm::vec3 nearby = glm::clamp(p, glm::min(v[0], glm::min(v[1], v[2])), glm::max(v[0], glm::max(v[1], v[2])));
        const glm::vec3 n = glm::cross(v[1] - v[0], v[2] - v[0]);
        const float plane = std::fabs(glm::dot(n, p - v[0])) / std::max(glm::length(n), 1e-12f);
        const float d = glm::distance(nearby, p) + plane;
        if (d < best) {
            best = d;
            material = mesh->triangleMaterials[t];
        }
    }
    if (material >= materialNames_.size() || materialNames_[material].empty()) return static_cast<int>(whole);
    const BreakMaterial hit = classifyBreakMaterial(materialNames_[material]);
    // Iron fittings on something breakable give way with what they are nailed to.
    if (hit == BreakMaterial::Generic || hit == BreakMaterial::Iron) return static_cast<int>(whole);
    return static_cast<int>(hit);
}

bool MeshletRenderer::sandboxBreakAt(size_t bodyIndex, const glm::vec3& hitPos, const glm::vec3& hitNormal,
                                     const glm::vec3& dir, float power, float radius) {
    return breakHit(bodyIndex, hitPos, hitNormal, dir, power, radius) >= 0;
}

int MeshletRenderer::breakHit(size_t bodyIndex, const glm::vec3& hitPos, const glm::vec3& hitNormal,
                              const glm::vec3& dir, float power, float radius) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return -1;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    const MeshAsset* mesh = rec != nullptr ? assets_.findMesh(body.mesh) : nullptr;
    if (mesh == nullptr || mesh->indices.size() < 3u || isSkinnedMeshHandle(body.mesh) ||
        body.runtimeActor || body.decalOwnerPid != 0 ||
        rec->name.rfind("editor_light", 0) == 0) return -1;
    if (body.assetId == 3103u || body.assetId == 3106u) return 1; // water
    if (body.roadGenerated) {
        const MeshAsset* road = assets_.findMesh(body.mesh);
        return breakGround(hitPos, hitNormal, dir, power, road != nullptr ? static_cast<int>(road->materialIndex) : 7);
    }
    if (body.locked || body.missingAsset != kInvalidAssetId) return 1;
    if (body.anchored && assetIsTreeFlora(rec->name) && body.breakRecipe.find('f') == std::string::npos) {
        return chopTree(bodyIndex, hitPos, dir, power, radius);
    }
    const BreakMaterial material = static_cast<BreakMaterial>(breakMaterialAt(body, hitPos));
    if (!breakProfileFor(material).shatters) return -1;
    lastBreakMaterial_ = static_cast<int>(material);
    const Kind& kind = kindOf(material);
    const uint64_t pid = body.persistentId;
    radius *= kind.biteScale;

    const auto strikeFx = [&](float strength, int chips) {
        if (material == BreakMaterial::Foliage) { // a rustle, no sparks or chips
            spawnDustCloud(hitPos, 0.2f, 2, kind.dust);
            playImpactPair(kToolIron, kind.sound, 0.18f, &hitPos);
            return;
        }
        // Little of both: what the blow did to the stone has to stay in view.
        spawnFractureChips(hitPos, dir, chips, 0.030f + 0.015f * strength, static_cast<uint32_t>(kind.sound));
        spawnDustCloud(hitPos, 0.22f + 0.12f * strength, 2 + static_cast<int>(3.0f * strength), kind.dust);
        playImpactPair(kToolIron, kind.sound, std::clamp(0.35f + 0.3f * strength, 0.0f, 1.0f), &hitPos);
    };

    if (body.looseParent != 0 && body.anchored) {
        // Cracked already: every blow works the pieces looser until they fall.
        const uint32_t group = body.looseGroup;
        LooseGroup* loose = nullptr;
        for (LooseGroup& g : looseGroups_) {
            if (g.id == group) loose = &g;
        }
        if (loose != nullptr) {
            const float before = loose->left;
            loose->left -= power;
            if (loose->left > 0.0f) {
                loosenFurther(group, hitPos, dir, 1.0f - loose->left / std::max(loose->whole, 0.1f));
                // The struck piece goes first, half way.
                if (before > loose->whole * 0.5f && loose->left <= loose->whole * 0.5f) {
                    dropLooseGroup(group, hitPos, 0.0f, dir * (0.4f + 0.3f * power), false);
                }
                strikeFx(0.7f, 2);
                return std::max(1, static_cast<int>(std::ceil(loose->left / std::max(power, 0.1f))));
            }
        }
        strikeFx(1.0f, 3);
        dropLooseGroup(group, hitPos, radius * 1.15f, dir * (0.6f + 0.5f * power));
        requestLightHistoryReset(hitPos, radius * 2.0f);
        return 1;
    }

    const glm::vec3 size = (mesh->boundsMax - mesh->boundsMin) *
        glm::vec3(glm::length(glm::vec3(body.current[0])), glm::length(glm::vec3(body.current[1])),
            glm::length(glm::vec3(body.current[2])));
    const float longest = std::max(size.x, std::max(size.y, size.z));
    if (longest < 0.24f && !body.anchored) { // already as small as it gets: send it flying
        if (body.physicsIndex >= 0) {
            physics_.setBodyVelocityByIndex(body.physicsIndex, dir * (1.5f + power) + glm::vec3(0.0f, 1.2f, 0.0f),
                glm::vec3(dir.z, 0.3f, -dir.x) * 7.0f);
        }
        strikeFx(0.4f, 2);
        return 1;
    }
    for (const std::shared_ptr<BreakJob>& j : breakJobs_) {
        if (j->body == pid) return 1; // the last blow is still being cut
    }

    // Wear adds up per spot, so hitting around weakens nothing and hitting one place does.
    BreakSpot* spot = nullptr;
    for (BreakSpot& s : breakSpots_) {
        if (s.body != pid) continue;
        if (glm::distance(glm::vec3(body.current * glm::vec4(s.local, 1.0f)), hitPos) < radius * 0.85f) spot = &s;
    }
    if (spot == nullptr) {
        if (breakSpots_.size() > 512u) breakSpots_.erase(breakSpots_.begin());
        BreakSpot s;
        s.body = pid;
        s.local = glm::vec3(glm::inverse(body.current) * glm::vec4(hitPos, 1.0f));
        breakSpots_.push_back(s);
        spot = &breakSpots_.back();
    }
    const bool building = body.anchored && isBuilding(*rec, longest);
    const float blows = std::max(1.0f, static_cast<float>(std::max(1, settings_.pickaxeHitsToBreak)) * kind.toughness *
        stats::structureToughness(longest, building));
    const float before = spot->wear;
    spot->wear += power / blows;
    const float wear = spot->wear;
    const bool anchored = body.anchored;

    bodyIndex = static_cast<size_t>(std::max(findBodyIndexByPersistentId(pid), 0));
    // Cracks are cut into the thing itself, so nothing is painted on it any more.
    if (destructDirty_) rebuildDestructibleStructures();
    const int entity = sandboxBodies_[bodyIndex].destructEntity;
    if (entity >= 0 && entity < static_cast<int>(destructGraphs_.size())) {
        destructGraphs_[static_cast<size_t>(entity)].stamps.clear();
    }

    const bool plant = material == BreakMaterial::Foliage;
    const bool whole = fallsApartWhole(material, *rec, longest, body.breakRecipe);
    const bool isSmall = longest < radius * 3.4f || whole || (plant && longest < 3.0f);
    strikeFx(std::min(power, 2.0f) * 0.6f, 2);
    {
        const int at = findBodyIndexByPersistentId(pid); // the chips may have shifted the list
        if (at < 0) return 1;
        bodyIndex = static_cast<size_t>(at);
    }
    geometryListDirty_ = true;
    const int left = std::max(1, static_cast<int>(std::ceil((1.0f - wear) * blows / std::max(power, 0.1f))));
    if (isSmall) {
        if (wear >= 0.999f) {
            breakSpots_.erase(breakSpots_.begin() + (spot - breakSpots_.data()));
            startBite(bodyIndex, hitPos, hitNormal, dir, radius, power, false);
            return 0;
        }
        // Something that stands cracks through at the first proper blow and then holds together
        // for the rest of them.
        if (anchored && !plant && material != BreakMaterial::Glass && wear >= 0.12f) {
            breakSpots_.erase(breakSpots_.begin() + (spot - breakSpots_.data()));
            pendingHold_ = std::max(blows * (1.0f - wear), 0.05f);
            startBite(bodyIndex, hitPos, hitNormal, dir, radius, power, true);
            return left;
        }
        // Every solid blow takes a bite out of it on the way.
        if (!plant && !whole && material != BreakMaterial::Glass && longest > 0.45f &&
            (before == 0.0f ? wear >= 0.12f : std::floor(before * 3.0f) != std::floor(wear * 3.0f))) {
            startBite(bodyIndex, hitPos, hitNormal, dir, std::min(radius * 0.42f, longest / 3.6f), power, false);
        }
        return left;
    }
    // The first proper blow opens real cracks (a bare fist needs a few); the pieces then hold for
    // the rest of the blows.
    if (wear < (building ? 0.04f : 0.12f)) return left;
    breakSpots_.erase(breakSpots_.begin() + (spot - breakSpots_.data()));
    const bool atOnce = wear >= 0.999f || !anchored;
    pendingHold_ = atOnce ? 0.0f : std::max(blows * (1.0f - wear), 0.05f);
    startBite(bodyIndex, hitPos, hitNormal, dir, radius, power, !atOnce);
    return 1;
}

// Works a cracked group looser: gaps widen, pieces slip out of line.
void MeshletRenderer::loosenFurther(uint32_t group, const glm::vec3& around, const glm::vec3& dir, float worn) {
    uint32_t rng = group * 747796405u ^ static_cast<uint32_t>(frameCounter_);
    for (SandboxBody& b : sandboxBodies_) {
        if (b.looseGroup != group || b.looseParent == 0) continue;
        const float d = glm::distance(glm::vec3(b.current[3]), around);
        const float near01 = 1.0f / (1.0f + 6.0f * d);
        const glm::vec3 slip = dir * (0.010f * near01 * (0.4f + hash01(rng))) - glm::vec3(0.0f, 0.004f * near01 * worn, 0.0f);
        const glm::vec3 c(b.current[3]);
        const glm::vec3 axis = glm::normalize(glm::vec3(hash01(rng) - 0.5f, hash01(rng) - 0.5f, hash01(rng) - 0.51f));
        b.current = glm::translate(glm::mat4(1.0f), c + slip) *
            glm::rotate(glm::mat4(1.0f), 0.045f * near01 * (hash01(rng) - 0.5f), axis) *
            glm::translate(glm::mat4(1.0f), -c) * b.current;
        b.previous = b.current;
    }
    geometryListDirty_ = true;
}

// A blow against a standing tree. Leaves in the way are lopped off; the trunk gets notched
// where the axe keeps landing and goes over, away from the blow, once it is weak enough.
int MeshletRenderer::chopTree(size_t bodyIndex, const glm::vec3& hitPos, const glm::vec3& dir, float power,
                              float radius) {
    // By value: the effects below add bodies, which may move the list and shift indices.
    const uint64_t pid = sandboxBodies_[bodyIndex].persistentId;
    const SandboxBody body = sandboxBodies_[bodyIndex];
    const auto again = [&]() {
        const int at = findBodyIndexByPersistentId(pid);
        bodyIndex = at >= 0 ? static_cast<size_t>(at) : sandboxBodies_.size();
        return at >= 0;
    };
    const MeshAsset* mesh = assets_.findMesh(body.mesh);
    glm::vec3 lo, hi;
    worldBounds(body.current, mesh->boundsMin, mesh->boundsMax, lo, hi);
    const float height = std::max(hi.y - lo.y, 0.01f);
    // The trunk at that height, from the wood there; the middle of the model without any.
    const float chopY = std::clamp(hitPos.y, lo.y + std::min(0.35f, height * 0.2f), lo.y + std::max(0.4f, height * 0.5f));
    glm::vec3 axis(0.5f * (lo.x + hi.x), chopY, 0.5f * (lo.z + hi.z));
    float trunk = std::clamp(height * 0.012f, 0.03f, 0.6f);
    {
        const bool perTri = mesh->triangleMaterials.size() * 3u == mesh->indices.size();
        std::vector<glm::vec2> ring;
        const float band = std::max(0.35f, height * 0.03f);
        for (size_t i = 0; i < mesh->indices.size(); ++i) {
            const uint32_t m = perTri ? mesh->triangleMaterials[i / 3u] : mesh->materialIndex;
            if (m < thinMaterials_.size() && thinMaterials_[m] != 0u) continue;
            const Vertex& v = mesh->vertices[mesh->indices[i]];
            const glm::vec3 w(body.current * glm::vec4(v.position[0], v.position[1], v.position[2], 1.0f));
            if (std::fabs(w.y - chopY) < band) ring.emplace_back(w.x, w.z);
        }
        if (ring.size() >= 6u) {
            // Medians: a few branches in the band do not move the trunk.
            const auto middle = [&](int k) {
                std::vector<float> c;
                for (const glm::vec2& p : ring) c.push_back(p[k]);
                std::nth_element(c.begin(), c.begin() + static_cast<std::ptrdiff_t>(c.size() / 2u), c.end());
                return c[c.size() / 2u];
            };
            const glm::vec2 centre(middle(0), middle(1));
            std::vector<float> d;
            for (const glm::vec2& p : ring) d.push_back(glm::distance(p, centre));
            std::nth_element(d.begin(), d.begin() + static_cast<std::ptrdiff_t>(d.size() / 2u), d.end());
            axis.x = centre.x;
            axis.z = centre.y;
            trunk = std::clamp(d[d.size() / 2u], 0.02f, 1.6f);
        }
    }
    const glm::vec2 toTrunk(axis.x - hitPos.x, axis.z - hitPos.z);
    if (glm::length(toTrunk) > trunk + 1.3f) { // only branches here
        for (const std::shared_ptr<BreakJob>& j : breakJobs_) {
            if (j->body == pid) return 1;
        }
        spawnDustCloud(hitPos, 0.3f, 3, 2u);
        playImpactPair(kToolIron, 5, 0.25f, &hitPos);
        if (!again()) return 1;
        startBite(bodyIndex, hitPos, -dir, dir, std::max(radius * 1.6f, 0.45f), power, false);
        return 1;
    }
    const glm::vec3 side = -glm::normalize(glm::vec3(dir.x, 0.0f, dir.z) + glm::vec3(1e-5f, 0.0f, 0.0f));
    const glm::vec3 at(axis.x + side.x * trunk, chopY, axis.z + side.z * trunk);
    spawnFractureChips(at, dir, 5, 0.05f, 5u);
    playImpactPair(kToolIron, 5, 0.7f, &at);
    spawnDustCloud(at, 0.25f, 4, 1u);

    if (!again()) return 1;
    BreakSpot* spot = nullptr;
    for (BreakSpot& s : breakSpots_) {
        if (s.body == pid) spot = &s; // a tree has one trunk
    }
    if (spot == nullptr) {
        if (breakSpots_.size() > 512u) breakSpots_.erase(breakSpots_.begin());
        BreakSpot s;
        s.body = pid;
        breakSpots_.push_back(s);
        spot = &breakSpots_.back();
    }
    const float axe = settings_.breakTool == "axe" ? 2.0f : 1.0f;
    const float blows = static_cast<float>(std::max(1, settings_.pickaxeHitsToBreak)) *
        std::clamp(trunk / 0.12f, 0.4f, 5.0f);
    const float before = spot->wear;
    spot->wear += power * axe / blows;
    const float wear = spot->wear;
    geometryListDirty_ = true;
    std::printf("[break] chop %s: %.0f%% through, trunk %.2f m\n", assets_.findAsset(body.assetId)->name.c_str(),
        static_cast<double>(std::min(wear, 1.0f) * 100.0f), static_cast<double>(trunk * 2.0f));
    for (const std::shared_ptr<BreakJob>& j : breakJobs_) {
        if (j->body != pid) continue;
        spot->wear = std::min(spot->wear, 0.98f); // the last notch is still being cut
        return 1;
    }
    if (wear < 0.999f) {
        if (trunk > 0.07f && std::floor(before * 3.0f) != std::floor(wear * 3.0f)) {
            startBite(bodyIndex, at, side, dir, std::max(trunk * 0.62f, 0.09f), power, false);
        }
        return std::max(1, static_cast<int>(std::ceil((1.0f - wear) * blows / std::max(power * axe, 0.1f))));
    }
    breakSpots_.erase(breakSpots_.begin() + (spot - breakSpots_.data()));
    fellTree(bodyIndex, axis, dir, trunk);
    return 0;
}

void MeshletRenderer::fellTree(size_t bodyIndex, const glm::vec3& at, const glm::vec3& dir, float trunkRadius) {
    HITCH_SCOPE("break.fell");
    const SandboxBody original = sandboxBodies_[bodyIndex];
    const AssetRecord like = *assets_.findAsset(original.assetId);
    const MeshAsset* mesh = assets_.findMesh(original.mesh);
    if (mesh == nullptr) return;
    const uint32_t surface = mesh->materialIndex;
    const float scale = averageScale(original.current);
    const glm::mat4 inv = glm::inverse(original.current);
    const glm::vec3 flat = glm::normalize(glm::vec3(dir.x, 0.0f, dir.z) + glm::vec3(1e-5f, 0.0f, 0.0f));
    // The cut leans the way it will fall, so the trunk slides off its stump.
    const glm::vec3 up = glm::normalize(glm::transpose(glm::mat3(original.current)) *
        glm::normalize(glm::vec3(0.0f, 1.0f, 0.0f) + flat * 0.16f));
    const glm::vec3 local(inv * glm::vec4(at, 1.0f));
    const uint32_t inner = static_cast<uint32_t>(kindOf(BreakMaterial::TimberBeam).innerMaterial);
    fracture::FellResult cut = fracture::fell(
        {&mesh->vertices, &mesh->indices, &mesh->triangleMaterials, mesh->materialIndex, &thinMaterials_},
        local, up, inner, scale);
    if (!cut.ok) return;
    char step[256];
    std::snprintf(step, sizeof(step), "f%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%u,%.9g", static_cast<double>(local.x),
        static_cast<double>(local.y), static_cast<double>(local.z), static_cast<double>(up.x),
        static_cast<double>(up.y), static_cast<double>(up.z), inner, static_cast<double>(scale));
    const std::string recipe = join(original.breakRecipe, step);
    const AssetID source = original.breakSource != kInvalidAssetId ? original.breakSource : original.assetId;
    const float length = (cut.top.mesh.boundsMax.y - cut.top.mesh.boundsMin.y) * scale;

    SandboxBody top;
    const glm::vec3 centre = cut.top.center;
    const glm::vec3 topExt = cut.top.mesh.boundsMax - cut.top.mesh.boundsMin;
    top.assetId = makeBrokenAsset(like, std::move(cut.top.mesh), surface, nullptr, kInvalidAssetId);
    const AssetRecord* made = assets_.findAsset(top.assetId);
    if (made == nullptr) return;
    top.persistentId = nextPersistentId_++;
    top.mesh = made->mesh;
    top.blasKey = made->mesh;
    top.breakSource = source;
    top.breakRecipe = recipe + "|p0";
    // A taper, not the hull of the crown.
    top.breakVolume = 1.2f * trunkRadius * trunkRadius * length;
    top.fractureMaterial = static_cast<int>(BreakMaterial::TimberBeam);
    top.halfExtents = glm::max(topExt * 0.5f, glm::vec3(0.01f));
    top.current = original.current * glm::translate(glm::mat4(1.0f), centre);
    top.previous = top.current;
    top.anchored = true;
    top.sleeping = true;

    // The stump stays, in the same body.
    if (cut.stump.empty()) {
        removeSandboxBodyAt(bodyIndex);
    } else {
        const glm::vec3 ext = cut.stump.boundsMax - cut.stump.boundsMin;
        const std::shared_ptr<void> shape = SandboxPhysics::cookStaticShape(cut.stump.vertices.data(),
            static_cast<uint32_t>(cut.stump.vertices.size()), cut.stump.indices.data(),
            static_cast<uint32_t>(cut.stump.indices.size()));
        const AssetID id = makeBrokenAsset(like, std::move(cut.stump), surface, shape,
            original.breakSource != kInvalidAssetId ? original.assetId : kInvalidAssetId);
        const AssetRecord* rest = assets_.findAsset(id);
        SandboxBody& body = sandboxBodies_[bodyIndex];
        body.assetId = id;
        body.mesh = rest->mesh;
        body.blasKey = rest->mesh;
        body.breakSource = source;
        body.breakRecipe = recipe;
        body.fractureMaterial = static_cast<int>(BreakMaterial::TimberBeam);
        body.halfExtents = glm::max(ext * 0.5f, glm::vec3(0.02f));
        if (physicsActive_) {
            if (body.staticIndex >= 0) physics_.removeStaticBodyByIndex(body.staticIndex);
            std::string err;
            body.staticIndex = physics_.addStaticBody(rest->mesh, body.current, like.meta.friction,
                like.meta.restitution, err);
        }
    }
    sandboxBodies_.push_back(top);
    const size_t index = sandboxBodies_.size() - 1u;
    releasePiece(index, glm::vec3(0.0f), 0.0f);
    FallingTree fall;
    fall.body = sandboxBodies_[index].persistentId;
    fall.length = length;
    fall.hinge = at + flat * trunkRadius;
    fall.toward = flat;
    fall.turn = 0.06f;
    fallingTrees_.push_back(fall);
    nextLooseGroup_ = std::max(nextLooseGroup_, 2u);
    playCollapseSound(5, 0.55f, 0.8f); // the creak
    requestLightHistoryReset(at, 3.0f);
    geometryListDirty_ = true;
    trimRubblePool();
    std::printf("[break] %s felled: %.1f m, trunk %.2f m, about %.0f kg\n", like.name.c_str(),
        static_cast<double>(length), static_cast<double>(trunkRadius * 2.0f),
        static_cast<double>(brokenPieceMass(sandboxBodies_[index])));
}

// The road lies on the ground, so breaking it up means digging there; the ribbon follows.
// The ground breaks like everything else. A blow lifts a plate of it, cut from the ground's own
// surface, and that plate then cracks, loosens and falls into clods like any other body. The
// earth under it is dug out, so the gaps are dark and there is a hole when the clods are gone.
int MeshletRenderer::breakGround(const glm::vec3& hitPos, const glm::vec3& hitNormal, const glm::vec3& dir,
                                 float power, int roadMaterial) {
    if (groundPlateAssetId_ == kInvalidAssetId || sandboxBodies_.size() >= 15800u) return -1;
    lastBreakMaterial_ = static_cast<int>(roadMaterial >= 0 ? BreakMaterial::CobblePaving : BreakMaterial::Earth);
    GroundSpot* spot = nullptr;
    for (GroundSpot& s : groundSpots_) {
        if (glm::distance(s.pos, hitPos) < 0.35f) spot = &s;
    }
    if (spot == nullptr) {
        if (groundSpots_.size() > 64u) groundSpots_.erase(groundSpots_.begin());
        groundSpots_.push_back({hitPos, 0.0f});
        spot = &groundSpots_.back();
    }
    spot->wear += power;
    playImpactPair(kToolIron, 7, 0.5f, &hitPos);
    spawnDustCloud(hitPos, 0.18f, 1, 2u);
    if (spot->wear < 0.55f) return 2; // fists and sticks scratch at it for a while
    groundSpots_.erase(groundSpots_.begin() + (spot - groundSpots_.data()));

    const AssetID plate = roadMaterial >= 0 ? roadPlateAssetId_ : groundPlateAssetId_;
    const AssetRecord* rec = assets_.findAsset(plate);
    const MeshAsset* mesh = rec != nullptr ? assets_.findMesh(rec->mesh) : nullptr;
    if (mesh == nullptr) return -1;
    const glm::vec3 ext = mesh->boundsMax - mesh->boundsMin;
    const MeshHandle handle = rec->mesh;
    const AssetMeta meta = rec->meta;

    CsgOp op;
    op.type = CsgOpType::CarveSphere;
    // Large maps have a coarser ground: the hole must be wide enough to exist in it.
    op.radius = std::max(0.68f, sdfWorld_.config().voxelSize * 1.1f);
    op.center = hitPos + glm::vec3(0.0f, 0.42f * op.radius, 0.0f);
    if (!applyCsgOpRecorded(op)) return -1; // bedrock

    const glm::vec3 up = glm::normalize(hitNormal.y > 0.2f ? hitNormal : hitNormal + glm::vec3(0.0f, 0.5f, 0.0f));
    glm::vec3 side = glm::cross(up, glm::vec3(0.0f, 0.0f, 1.0f));
    side = glm::length(side) > 1e-3f ? glm::normalize(side) : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 ahead = glm::cross(side, up);
    glm::mat4 xf(1.0f);
    xf[0] = glm::vec4(side, 0.0f);
    xf[1] = glm::vec4(up, 0.0f);
    xf[2] = glm::vec4(ahead, 0.0f);
    xf[3] = glm::vec4(hitPos + up * 0.012f, 1.0f);
    const uint64_t pid = nextPersistentId_++;
    SandboxBody b;
    b.persistentId = pid;
    b.assetId = plate;
    b.mesh = handle;
    b.blasKey = handle;
    const float wide = std::clamp(op.radius / 0.68f, 1.0f, 1.7f);
    b.current = xf * glm::rotate(glm::mat4(1.0f), static_cast<float>(pid % 13u) * 0.48f, glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::scale(glm::mat4(1.0f), glm::vec3(wide, 1.0f, wide));
    b.previous = b.current;
    b.anchored = true;
    b.sleeping = true;
    b.awake = false;
    b.halfExtents = ext * 0.5f;
    b.fractureMaterial = lastBreakMaterial_;
    if (roadMaterial >= 0) b.materialOverrideId = roadMaterial;
    if (physicsActive_) {
        std::string err;
        registerCollider(handle, *mesh);
        b.staticIndex = physics_.addStaticBody(handle, b.current, meta.friction, meta.restitution, err);
    }
    sandboxBodies_.push_back(b);
    geometryListDirty_ = true;
    pendingHold_ = roadMaterial >= 0 ? 2.2f : 1.4f;
    startBite(sandboxBodies_.size() - 1u, hitPos, up, dir, 0.45f, power, true);
    return 1;
}

void MeshletRenderer::setMaterialNames(std::vector<std::string> names) {
    materialNames_ = std::move(names);
    // Leaves and cloth: the foliage shading flag, or cut-out texture that is not bark or iron.
    thinMaterials_.assign(std::max(materialNames_.size(), materialRtFlags_.size()), 0u);
    for (size_t i = 0; i < thinMaterials_.size(); ++i) {
        std::string n = i < materialNames_.size() ? materialNames_[i] : std::string();
        for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const uint8_t flags = i < materialRtFlags_.size() ? materialRtFlags_[i] : uint8_t{0};
        bool thin = (flags & (kMatRtFoliage | kMatRtAlpha)) != 0u;
        for (const char* w : {"bark", "trunk", "wood", "log", "branch_solid", "iron", "metal", "stone", "rock"}) {
            if (n.find(w) != std::string::npos) thin = false;
        }
        for (const char* w : {"leaf", "leaves", "needle", "frond", "foliage"}) {
            if (n.find(w) != std::string::npos) thin = true;
        }
        thinMaterials_[i] = thin ? 1u : 0u;
    }
}

void MeshletRenderer::startBite(size_t bodyIndex, const glm::vec3& hitPos, const glm::vec3& hitNormal,
                                const glm::vec3& dir, float radius, float power, bool loosenOnly) {
    HITCH_SCOPE("break.start");
    const SandboxBody& body = sandboxBodies_[bodyIndex];
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    const MeshAsset* mesh = assets_.findMesh(body.mesh);
    if (rec == nullptr || mesh == nullptr) return;
    const BreakMaterial material = static_cast<BreakMaterial>(breakMaterialAt(body, hitPos));
    const Kind& kind = kindOf(material);
    auto job = std::make_shared<BreakJob>();
    job->body = body.persistentId;
    job->material = static_cast<int>(material);
    job->vertices = mesh->vertices;
    job->indices = mesh->indices;
    job->materials = mesh->triangleMaterials;
    job->materialIndex = mesh->materialIndex;
    job->thin = thinMaterials_;
    job->recipeBase = body.breakRecipe;
    if (body.materialOverrideId >= 0) {
        job->materialIndex = static_cast<uint32_t>(body.materialOverrideId);
        job->materials.assign(job->indices.size() / 3u, job->materialIndex);
        job->recipeBase = join(job->recipeBase, "m" + std::to_string(job->materialIndex));
    }
    job->xf = body.current;
    job->standing = body.anchored;
    worldBounds(body.current, mesh->boundsMin, mesh->boundsMax, job->lo, job->hi);
    const float scale = averageScale(body.current);
    const glm::mat4 inv = glm::inverse(body.current);
    job->hitPos = hitPos;
    job->hitNormal = hitNormal;
    job->dir = dir;
    job->power = power;
    job->worldRadius = radius;
    job->loosenOnly = loosenOnly && body.anchored;
    job->hold = pendingHold_;
    pendingHold_ = 0.0f;
    job->bite.center = glm::vec3(inv * glm::vec4(hitPos, 1.0f));
    job->bite.normal = glm::normalize(glm::transpose(glm::mat3(body.current)) * hitNormal);
    // Reach a little into the body so a glancing hit still takes a proper piece.
    job->bite.center -= job->bite.normal * (radius * 0.18f / scale);
    job->bite.radius = radius / scale;
    job->bite.style = kind.style;
    job->bite.seed = static_cast<uint32_t>(body.persistentId * 7919ull) ^
        (body.fractureSeed + static_cast<uint32_t>(job->recipeBase.size()) * 2654435761u);
    // Inner faces: raw stone, wood or earth where the material has one, else what was hit.
    uint32_t hitMaterial = job->materialIndex;
    if (job->materials.size() == job->indices.size() / 3u) {
        float best = std::numeric_limits<float>::max();
        for (size_t t = 0; t < job->materials.size(); ++t) {
            glm::vec3 c(0.0f);
            for (size_t k = 0; k < 3; ++k) {
                const Vertex& v = job->vertices[job->indices[t * 3u + k]];
                c += glm::vec3(v.position[0], v.position[1], v.position[2]) / 3.0f;
            }
            const float d = glm::distance(c, job->bite.center);
            if (d < best) {
                best = d;
                hitMaterial = job->materials[t];
            }
        }
    }
    job->bite.innerMaterial = kind.innerMaterial >= 0 ? static_cast<uint32_t>(kind.innerMaterial) : hitMaterial;
    // The raw materials tile once per metre.
    job->bite.uvPerUnit = kind.innerMaterial >= 0 ? scale : 0.0f;
    const glm::vec3 size = job->hi - job->lo;
    const float longest = std::max(size.x, std::max(size.y, size.z));
    const bool standsAlone = fallsApartWhole(material, *rec, longest, job->recipeBase);
    job->whole = longest < radius * 3.4f || standsAlone || (material == BreakMaterial::Foliage && longest < 3.0f);
    job->pieceCount = kind.style == fracture::Style::Shards ? 22 : kind.style == fracture::Style::Splinters ? 13 : 11;
    if (material == BreakMaterial::Foliage) job->pieceCount = 5;
    if (standsAlone && longest > 0.7f) job->pieceCount = 18;
    if (longest < 0.5f) job->pieceCount = job->pieceCount / 2;
    if (material == BreakMaterial::Earth) job->pieceCount = 17;
    if (roadPlateAssetId_ != kInvalidAssetId && body.assetId == roadPlateAssetId_) job->pieceCount = 15;
    if (job->standing && !job->whole) {
        const glm::vec3 span = job->hi - job->lo;
        for (int z = 0; z < BreakJob::kGround; ++z) {
            for (int x = 0; x < BreakJob::kGround; ++x) {
                const float fx = static_cast<float>(x) / static_cast<float>(BreakJob::kGround - 1);
                const float fz = static_cast<float>(z) / static_cast<float>(BreakJob::kGround - 1);
                job->ground[z][x] = sdfWorld_.heightAt(job->lo.x + span.x * fx, job->lo.z + span.z * fz);
            }
        }
        const glm::vec3 slack(0.05f);
        const auto nrecName = [&](const SandboxBody& b) {
            const AssetRecord* r = assets_.findAsset(b.assetId);
            return r != nullptr ? r->name : std::string();
        };
        for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
            const SandboxBody& n = sandboxBodies_[i];
            if (i == bodyIndex || !n.anchored || n.staticIndex < 0 || n.looseParent != 0) continue;
            const MeshAsset* nm = assets_.findMesh(n.mesh);
            if (nm == nullptr) continue;
            glm::vec3 a, b;
            worldBounds(n.current, nm->boundsMin, nm->boundsMax, a, b);
            if (a.y > job->hi.y - 0.12f) continue; // stands on this one, so it cannot hold it
            if (glm::any(glm::greaterThan(a - slack, job->hi)) || glm::any(glm::lessThan(b + slack, job->lo))) continue;
            const std::string held = nrecName(n);
            if (assetIsTreeFlora(held) || held.find("grass") != std::string::npos || held.find("fern") != std::string::npos ||
                held.find("ue_sm_") != std::string::npos) continue; // leaves hold nothing up
            const glm::vec3 big = b - a;
            if (std::max(big.x, big.z) < 2.0f * std::max(span.x, span.z) + 0.5f) {
                job->neighbours.emplace_back(a - slack, b + slack);
                continue;
            }
            // Something much larger, a house or a hall: only the parts of it that really touch this
            // body hold it, not the empty air inside its box.
            const glm::vec3 lo = job->lo - slack, hi = job->hi + slack;
            const size_t before = job->neighbours.size();
            for (size_t t = 0; t + 2u < nm->indices.size() && job->neighbours.size() < before + 400u; t += 3u) {
                glm::vec3 ta(1e9f), tb(-1e9f);
                for (size_t k = 0; k < 3u; ++k) {
                    const Vertex& v = nm->vertices[nm->indices[t + k]];
                    const glm::vec3 p(n.current * glm::vec4(v.position[0], v.position[1], v.position[2], 1.0f));
                    ta = glm::min(ta, p);
                    tb = glm::max(tb, p);
                }
                if (glm::any(glm::greaterThan(ta, hi)) || glm::any(glm::lessThan(tb, lo))) continue;
                // A long triangle passing by diagonally is not a touch either.
                job->neighbours.emplace_back(glm::max(ta, lo) - slack, glm::min(tb, hi) + slack);
            }
        }
    }
    BreakJob* raw = job.get();
    job->done = std::async(std::launch::async, [raw]() { raw->run(); });
    if (headlessCapture_) { // captures and replays must not depend on timing
        HITCH_SCOPE("break.cut (worker; waited for in captures only)");
        job->done.wait();
    }
    breakJobs_.push_back(std::move(job));
}

void MeshletRenderer::updateBreaking(float dt) {
    for (size_t i = 0; i < breakJobs_.size(); ++i) {
        if (breakJobs_[i]->done.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
        const std::shared_ptr<BreakJob> job = breakJobs_[i];
        breakJobs_.erase(breakJobs_.begin() + static_cast<std::ptrdiff_t>(i));
        job->done.get();
        finishBreakJob(*job);
        break; // one per frame
    }
    for (size_t i = 0; i < fallingTrees_.size();) {
        FallingTree& t = fallingTrees_[i];
        const int at = findBodyIndexByPersistentId(t.body);
        t.age += dt;
        bool done = at < 0 || t.age > 14.0f;
        if (!done) {
            const SandboxBody& b = sandboxBodies_[static_cast<size_t>(at)];
            const glm::vec3 axis = glm::normalize(glm::vec3(b.current[1]));
            const glm::vec3 centre(b.current[3]);
            const float speed = t.age > dt * 1.5f ? glm::length(centre - t.last) / std::max(dt, 1e-3f) : 0.0f;
            t.last = centre;
            if (axis.y > 0.72f && t.age < 6.0f && b.physicsIndex >= 0) {
                // While the fibres still hold it turns about the cut like a door, slowly first.
                const float lean = std::max(std::sqrt(std::max(1.0f - axis.y * axis.y, 0.0f)), 0.09f);
                t.turn += 1.5f * 9.81f / std::max(t.length, 0.5f) * lean * dt;
                const glm::vec3 w = glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), t.toward)) *
                    std::min(t.turn, 1.6f);
                physics_.setBodyVelocityByIndex(b.physicsIndex, glm::cross(w, centre - t.hinge), w);
            }
            if (axis.y < 0.6f && t.lastSpeed > 1.5f && speed < t.lastSpeed * 0.55f) {
                const float weight = std::clamp(t.length / 18.0f, 0.15f, 1.0f);
                for (int k = -2; k <= 2; ++k) {
                    glm::vec3 p = centre + axis * (t.length * 0.2f * static_cast<float>(k));
                    p.y = sandboxTerrainHeightAt(p.x, p.z) + 0.2f;
                    spawnDustCloud(p, 1.2f + 1.6f * weight, 14, 2u);
                }
                playCollapseSound(5, 0.6f + 0.4f * weight, 1.0f);
                playImpactSoundAt(5, 1.0f, centre);
                groundShake_ = std::max(groundShake_, weight);
                std::printf("[break] tree down after %.1f s at (%.1f %.1f %.1f)\n", static_cast<double>(t.age),
                    static_cast<double>(centre.x), static_cast<double>(centre.y), static_cast<double>(centre.z));
                done = true;
            }
            t.lastSpeed = std::max(t.lastSpeed, speed); // the fastest it got
        }
        if (done) {
            fallingTrees_.erase(fallingTrees_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    if (nextLooseGroup_ == 1u) return; // nothing has been broken yet
    for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
        SandboxBody& b = sandboxBodies_[i];
        if (b.looseTimer < 0.0f) continue;
        b.looseTimer -= dt;
        if (b.looseTimer <= 0.0f) releasePiece(i, glm::vec3(0.0f), 0.0f);
    }
}

void MeshletRenderer::releasePiece(size_t bodyIndex, const glm::vec3& velocity, float delay) {
    SandboxBody& body = sandboxBodies_[bodyIndex];
    if (delay > 0.0f) {
        body.looseTimer = delay;
        return;
    }
    body.looseTimer = -1.0f;
    body.looseParent = 0;
    if (!body.anchored) return;
    if (body.staticIndex >= 0) {
        physics_.removeStaticBodyByIndex(body.staticIndex);
        body.staticIndex = -1;
    }
    body.anchored = false;
    body.awake = true;
    body.sleeping = false;
    body.isRubble = true;
    body.rubbleSeq = ++rubbleSeqCounter_;
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    const MeshAsset* mesh = assets_.findMesh(body.mesh);
    if (rec == nullptr || mesh == nullptr || !physicsActive_) return;
    const std::vector<glm::vec3> hull = woodPoints(*mesh, thinMaterials_);
    SandboxPhysicsBodyDesc desc;
    desc.assetId = body.assetId;
    desc.mass = brokenPieceMass(body);
    desc.friction = std::max(rec->meta.friction, 0.6f);
    desc.restitution = 0.06f;
    desc.transform = body.current;
    desc.halfExtents = body.halfExtents;
    desc.hullPoints = &hull;
    desc.linearVelocity = velocity;
    uint32_t rng = static_cast<uint32_t>(body.persistentId) * 747796405u;
    const float spin = std::min(glm::length(velocity) * 2.2f, 7.0f);
    desc.angularVelocity = glm::vec3(hash01(rng) - 0.5f, hash01(rng) - 0.5f, hash01(rng) - 0.5f) * 2.0f * spin;
    desc.angularDamping = 0.25f;
    std::string err;
    body.physicsIndex = physics_.addBody(desc, err);
    if (body.physicsIndex < 0) std::fprintf(stderr, "[break] piece has no physics: %s\n", err.c_str());
    geometryListDirty_ = true;
}

void MeshletRenderer::dropLooseGroup(uint32_t group, const glm::vec3& around, float radius,
                                     const glm::vec3& push, bool all) {
    if (group == 0u) return;
    uint32_t rng = group * 2654435761u ^ static_cast<uint32_t>(frameCounter_);
    std::vector<size_t> members;
    for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
        if (sandboxBodies_[i].looseGroup == group && sandboxBodies_[i].looseParent != 0) members.push_back(i);
    }
    // Nothing left to hang on to: they all come down.
    const bool alone = !members.empty() && findBodyIndexByPersistentId(sandboxBodies_[members[0]].looseParent) < 0;
    // The nearest piece always goes.
    size_t nearest = members.empty() ? 0u : members[0];
    for (size_t i : members) {
        if (glm::distance(glm::vec3(sandboxBodies_[i].current[3]), around) <
            glm::distance(glm::vec3(sandboxBodies_[nearest].current[3]), around)) nearest = i;
    }
    int released = 0;
    for (size_t i : members) {
        const glm::vec3 c(sandboxBodies_[i].current[3]);
        const float d = glm::distance(c, around);
        if (i != nearest && !all) continue;
        if (i != nearest && d > radius) {
            // Neighbours have lost their hold: most follow, a few stay stuck.
            if (alone || hash01(rng) < 0.6f) releasePiece(i, glm::vec3(0.0f), 0.12f + 0.7f * hash01(rng));
            continue;
        }
        const float share = 1.0f - 0.6f * std::clamp(d / std::max(radius, 0.01f), 0.0f, 1.0f);
        glm::vec3 v = push * share * (0.7f + 0.6f * hash01(rng));
        v += glm::vec3(hash01(rng) - 0.5f, 0.35f * hash01(rng), hash01(rng) - 0.5f) * 0.9f * share;
        releasePiece(i, v, 0.0f);
        ++released;
    }
    if (released > 0) {
        spawnDustCloud(around, all ? 0.6f : 0.3f, all ? 7 : 3, 0u);
        const glm::vec3 at = around;
        playImpactPair(kToolIron, 4, 0.8f, &at);
    }
    trimRubblePool();
}

void MeshletRenderer::finishBreakJob(BreakJob& job) {
    HITCH_SCOPE("break.finish");
    int index = findBodyIndexByPersistentId(job.body);
    if (index < 0 || !job.result.changed) return;
    const AssetRecord* recPtr = assets_.findAsset(sandboxBodies_[static_cast<size_t>(index)].assetId);
    if (recPtr == nullptr) return;
    const AssetRecord like = *recPtr;
    const Kind& kind = kindOf(static_cast<BreakMaterial>(job.material));
    SandboxBody original = sandboxBodies_[static_cast<size_t>(index)];
    const AssetID source = original.breakSource != kInvalidAssetId ? original.breakSource : original.assetId;
    const float scale = averageScale(job.xf);
    const float scale3 = scale * scale * scale;
    const uint32_t group = nextLooseGroup_++;
    const std::string cut = join(job.recipeBase, job.whole
        ? shatterStep(job.pieceCount, job.bite.style, job.bite.seed, job.bite.innerMaterial)
        : biteStep(job.bite, job.result.loose));
    const size_t firstNew = sandboxBodies_.size();
    uint32_t rng = job.bite.seed ^ 0xA511E9B3u;

    // What is left of the body.
    const bool gone = job.whole || job.result.rest.empty();
    if (!gone) {
        const bool own = original.breakSource != kInvalidAssetId;
        const std::vector<glm::vec3> hull = job.standing ? std::vector<glm::vec3>{} : pointsOf(job.result.rest.vertices);
        const glm::vec3 ext = job.result.rest.boundsMax - job.result.rest.boundsMin;
        const AssetID id = makeBrokenAsset(like, std::move(job.result.rest), job.materialIndex, job.restShape,
            own ? original.assetId : kInvalidAssetId);
        const AssetRecord* made = assets_.findAsset(id);
        SandboxBody& body = sandboxBodies_[static_cast<size_t>(index)];
        body.assetId = id;
        body.mesh = made->mesh;
        body.blasKey = made->mesh;
        body.breakSource = source;
        body.breakRecipe = cut;
        body.materialOverrideId = -1;
        body.halfExtents = glm::max(ext * 0.5f, glm::vec3(0.02f));
        body.health = -1;
        if (physicsActive_ && job.standing) {
            if (body.staticIndex >= 0) physics_.removeStaticBodyByIndex(body.staticIndex);
            std::string err;
            body.staticIndex = physics_.addStaticBody(made->mesh, body.current, like.meta.friction,
                like.meta.restitution, err);
            if (body.staticIndex < 0) std::fprintf(stderr, "[break] no collider: %s\n", err.c_str());
        } else if (physicsActive_ && body.physicsIndex >= 0) {
            physics_.setBodyHull(body.physicsIndex, hull, std::max(like.meta.mass, 1.0f));
        }
    }

    const float thickness = glm::dot(glm::abs(job.hitNormal), job.hi - job.lo);
    const auto spawn = [&](fracture::Piece&& piece, const std::string& recipe, bool loose,
                           const std::shared_ptr<void>& shape) {
        if (sandboxBodies_.size() >= 15900u) return;
        const glm::vec3 ext = piece.mesh.boundsMax - piece.mesh.boundsMin;
        const float volume = piece.volume * scale3;
        SandboxBody b;
        b.assetId = makeBrokenAsset(like, std::move(piece.mesh), job.materialIndex, shape, kInvalidAssetId);
        const AssetRecord* made = assets_.findAsset(b.assetId);
        if (made == nullptr) return;
        b.persistentId = nextPersistentId_++;
        b.mesh = made->mesh;
        b.blasKey = made->mesh;
        b.breakSource = source;
        b.breakRecipe = recipe;
        b.breakVolume = volume;
        b.fractureMaterial = job.material; // it stays what it was, wherever it ends up
        b.halfExtents = glm::max(ext * 0.5f, glm::vec3(0.01f));
        b.lightExtinguished = original.lightExtinguished;
        b.current = job.xf * glm::translate(glm::mat4(1.0f), piece.center);
        b.anchored = true;
        b.sleeping = true;
        b.awake = false;
        const glm::vec3 center(b.current[3]);
        if (loose) {
            // Real gaps on every side of the piece: shrink it a little, settle it out of line.
            const float smallest = std::max(std::min(ext.x, std::min(ext.y, ext.z)) * scale, 0.02f);
            const float gap = std::min(0.012f + 0.010f * hash01(rng), smallest * 0.12f);
            const float longest = std::max(ext.x, std::max(ext.y, ext.z)) * scale;
            const glm::vec3 axis = glm::normalize(glm::vec3(hash01(rng) - 0.5f, hash01(rng) - 0.5f, hash01(rng) - 0.51f));
            const glm::vec3 slip = job.hitNormal * (0.010f * (hash01(rng) - 0.35f)) - glm::vec3(0.0f, gap * 0.4f, 0.0f);
            b.current = glm::translate(glm::mat4(1.0f), center + slip) *
                glm::rotate(glm::mat4(1.0f), std::min(0.03f, 0.5f * gap / longest) * (hash01(rng) - 0.5f) * 2.0f, axis) *
                glm::translate(glm::mat4(1.0f), -center) * b.current *
                glm::scale(glm::mat4(1.0f), glm::max(glm::vec3(0.8f),
                    glm::vec3(1.0f) - glm::vec3(2.0f * gap / scale) / glm::max(ext, glm::vec3(1e-4f))));
            if (job.material == static_cast<int>(BreakMaterial::Earth) || original.assetId == roadPlateAssetId_) {
                // Struck ground heaves: the clods stand up around the blow.
                const float d = glm::length(glm::vec2(center.x - job.hitPos.x, center.z - job.hitPos.z));
                const glm::vec3 away = glm::normalize(glm::vec3(center.x - job.hitPos.x, 0.02f, center.z - job.hitPos.z));
                const float lift = 0.022f + 0.040f * hash01(rng) * std::max(1.0f - d / 0.6f, 0.0f);
                const float tip = 0.05f + 0.16f * hash01(rng) * std::max(1.0f - d / 0.7f, 0.0f);
                b.current = glm::translate(glm::mat4(1.0f), center + glm::vec3(0.0f, lift, 0.0f)) *
                    glm::rotate(glm::mat4(1.0f), tip, glm::normalize(glm::cross(away, glm::vec3(0.0f, 1.0f, 0.0f)))) *
                    glm::translate(glm::mat4(1.0f), -center) * b.current;
            }
            b.looseParent = job.body;
            b.looseGroup = group;
            if (physicsActive_) {
                std::string err;
                b.staticIndex = physics_.addStaticBody(made->mesh, b.current, like.meta.friction,
                    like.meta.restitution, err);
            }
        }
        b.previous = b.current;
        sandboxBodies_.push_back(b);
        if (loose) return;
        glm::vec3 v(0.0f);
        if (job.whole) {
            const glm::vec3 mid = 0.5f * (job.lo + job.hi);
            const glm::vec3 out = center - mid;
            v = out * (2.0f + 1.5f * job.power) + job.dir * (0.6f + 0.5f * job.power) *
                (0.6f + 0.6f * hash01(rng)) + glm::vec3(0.0f, 0.5f * hash01(rng), 0.0f);
        }
        releasePiece(sandboxBodies_.size() - 1u, v, 0.0f);
    };
    for (size_t i = 0; i < job.result.pieces.size(); ++i) {
        spawn(std::move(job.result.pieces[i]), cut + "|p" + std::to_string(i), job.standing && (!job.whole || job.loosenOnly),
            i < job.pieceShapes.size() ? job.pieceShapes[i] : nullptr);
    }
    float fallen = 0.0f;
    for (size_t i = 0; i < job.result.islands.size(); ++i) {
        fallen += job.result.islands[i].volume * scale3;
        spawn(std::move(job.result.islands[i]), cut + "|i" + std::to_string(i), false, nullptr);
    }

    if (job.standing && job.loosenOnly) {
        if (looseGroups_.size() > 256u) looseGroups_.erase(looseGroups_.begin(), looseGroups_.begin() + 64);
        looseGroups_.push_back({group, job.hold, job.hold});
    }
    if (original.destructEntity >= 0 && original.destructEntity < static_cast<int>(destructGraphs_.size())) {
        destructGraphs_[static_cast<size_t>(original.destructEntity)].stamps.clear();
    }
    if (gone) {
        reattachDecalsAfterBreak(job.body, firstNew);
        index = findBodyIndexByPersistentId(job.body);
        if (index >= 0) removeSandboxBodyAt(static_cast<size_t>(index));
    }
    if (!job.loosenOnly && !job.whole && job.standing) {
        // Out through the near side, or out of the back when the wall is pierced.
        const bool through = job.worldRadius > thickness * 0.8f;
        const glm::vec3 push = through ? job.dir * (0.8f + 0.6f * job.power)
                                       : job.hitNormal * (0.7f + 0.4f * job.power);
        dropLooseGroup(group, job.hitPos, job.worldRadius * 1.4f, push);
    }
    const bool open = !job.loosenOnly;
    if (open || job.material != static_cast<int>(BreakMaterial::Earth)) {
        spawnDustCloud(job.hitPos, open ? 0.7f + fallen : 0.3f, open ? 10 : 2, kind.dust);
    }
    if (open && job.material != static_cast<int>(BreakMaterial::Foliage)) playCollapseSound(kind.sound, std::clamp(0.6f + fallen, 0.0f, 1.0f), 1.0f);
    if (open && job.material != static_cast<int>(BreakMaterial::Foliage)) impactAudioBreakWall(job.hitPos, std::max(job.worldRadius, 0.5f));
    requestLightHistoryReset(job.hitPos, job.worldRadius * 2.5f);
    geometryListDirty_ = true;
    if (open && isLamp(like.name)) {
        // The flame goes with whatever was holding it.
        for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
            if (i >= firstNew || sandboxBodies_[i].persistentId == job.body) sandboxBodies_[i].lightExtinguished = true;
        }
    }
    if ((gone && open) || fallen > 0.02f) sandboxApplyStructuralCollapse(job.hitPos, job.worldRadius);
    trimRubblePool();
    std::printf("[break] %s: %zu pieces, %zu fell off, %s\n", like.name.c_str(), job.result.pieces.size(),
        job.result.islands.size(), job.loosenOnly ? "cracked loose" : gone ? "nothing left" : "knocked out");
}
