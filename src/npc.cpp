#include "npc.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace {

constexpr int kParents[NpcRig::kBoneCount] = {-1, 0, 1, 2, 2, 4, 2, 6, 0, 8, 0, 10};
constexpr float kRestY[NpcRig::kBoneCount] = {
    0.95f, 1.10f, 1.28f, 1.52f, 1.44f, 1.12f, 1.44f, 1.12f, 0.92f, 0.50f, 0.92f, 0.50f};
constexpr float kRestX[NpcRig::kBoneCount] = {
    0.0f, 0.0f, 0.0f, 0.0f, 0.24f, 0.30f, -0.24f, -0.30f, 0.11f, 0.12f, -0.11f, -0.12f};

glm::vec3 restPosition(int bone) {
    return glm::vec3(kRestX[bone], kRestY[bone], 0.0f);
}

void basisFromDir(const glm::vec3& dir, glm::vec3& u, glm::vec3& v) {
    const glm::vec3 ref = std::fabs(dir.y) < 0.95f ? glm::vec3(0.0f, 1.0f, 0.0f)
                                                   : glm::vec3(1.0f, 0.0f, 0.0f);
    u = glm::normalize(glm::cross(ref, dir));
    v = glm::normalize(glm::cross(dir, u));
}

} // namespace

NpcRig::NpcRig() {
    build();
}

void NpcRig::build() {
    bind_.clear();
    indices_.clear();
    for (int b = 0; b < kBoneCount; ++b) {
        parent_[b] = kParents[b];
        restWorld_[b] = restPosition(b);
        restInverse_[b] = glm::translate(glm::mat4(1.0f), -restWorld_[b]);
    }

    // Torso.
    addLimb(0, {0.0f, 0.88f, 0.0f}, {0.0f, 1.02f, 0.0f}, 0.155f, 0.165f, 12);
    addLimb(1, {0.0f, 1.02f, 0.0f}, {0.0f, 1.20f, 0.0f}, 0.145f, 0.165f, 12);
    addLimb(2, {0.0f, 1.20f, 0.0f}, {0.0f, 1.46f, 0.0f}, 0.17f, 0.20f, 12);
    addSphere(2, {0.21f, 1.43f, 0.0f}, 0.085f, 10, 6);
    addSphere(2, {-0.21f, 1.43f, 0.0f}, 0.085f, 10, 6);
    // Neck + head.
    addLimb(3, {0.0f, 1.46f, 0.0f}, {0.0f, 1.55f, 0.0f}, 0.055f, 0.06f, 10);
    addSphere(3, {0.0f, 1.63f, 0.01f}, 0.135f, 12, 8);
    // Arms (left +X, right -X).
    addLimb(4, {0.24f, 1.44f, 0.0f}, {0.30f, 1.12f, 0.0f}, 0.065f, 0.052f, 10);
    addSphere(5, {0.30f, 1.12f, 0.0f}, 0.055f, 8, 5);
    addLimb(5, {0.30f, 1.12f, 0.0f}, {0.32f, 0.88f, 0.02f}, 0.050f, 0.042f, 10);
    addSphere(5, {0.32f, 0.84f, 0.03f}, 0.058f, 8, 5);
    addLimb(6, {-0.24f, 1.44f, 0.0f}, {-0.30f, 1.12f, 0.0f}, 0.065f, 0.052f, 10);
    addSphere(7, {-0.30f, 1.12f, 0.0f}, 0.055f, 8, 5);
    addLimb(7, {-0.30f, 1.12f, 0.0f}, {-0.32f, 0.88f, 0.02f}, 0.050f, 0.042f, 10);
    addSphere(7, {-0.32f, 0.84f, 0.03f}, 0.058f, 8, 5);
    // Legs + feet.
    addLimb(8, {0.11f, 0.92f, 0.0f}, {0.12f, 0.50f, 0.0f}, 0.085f, 0.068f, 10);
    addSphere(9, {0.12f, 0.50f, 0.0f}, 0.065f, 8, 5);
    addLimb(9, {0.12f, 0.50f, 0.0f}, {0.12f, 0.08f, 0.0f}, 0.062f, 0.052f, 10);
    addBox(9, {0.12f, 0.05f, 0.07f}, {0.055f, 0.05f, 0.125f});
    addLimb(10, {-0.11f, 0.92f, 0.0f}, {-0.12f, 0.50f, 0.0f}, 0.085f, 0.068f, 10);
    addSphere(11, {-0.12f, 0.50f, 0.0f}, 0.065f, 8, 5);
    addLimb(11, {-0.12f, 0.50f, 0.0f}, {-0.12f, 0.08f, 0.0f}, 0.062f, 0.052f, 10);
    addBox(11, {-0.12f, 0.05f, 0.07f}, {0.055f, 0.05f, 0.125f});

    boundsMin_ = glm::vec3(1e30f);
    boundsMax_ = glm::vec3(-1e30f);
    for (const BindVertex& v : bind_) {
        boundsMin_ = glm::min(boundsMin_, v.pos);
        boundsMax_ = glm::max(boundsMax_, v.pos);
    }
    if (bind_.empty()) {
        boundsMin_ = glm::vec3(-0.3f, 0.0f, -0.3f);
        boundsMax_ = glm::vec3(0.3f, 1.8f, 0.3f);
    }
}

void NpcRig::addLimb(int bone, const glm::vec3& a, const glm::vec3& b, float ra, float rb,
                     int sides) {
    const glm::vec3 delta = b - a;
    const float len = std::max(glm::length(delta), 1e-4f);
    const glm::vec3 dir = delta / len;
    glm::vec3 u;
    glm::vec3 v;
    basisFromDir(dir, u, v);
    const int ringCount = 5;
    const uint32_t ringBase = static_cast<uint32_t>(bind_.size());
    for (int r = 0; r <= ringCount; ++r) {
        const float t = static_cast<float>(r) / static_cast<float>(ringCount);
        // Rounded end caps: first/last rings shrink and offset along the axis.
        float capT = t;
        float radius = glm::mix(ra, rb, t);
        glm::vec3 center = glm::mix(a, b, t);
        if (r == 0) {
            center = a - dir * (ra * 0.55f);
            radius = ra * 0.55f;
        } else if (r == ringCount) {
            center = b + dir * (rb * 0.55f);
            radius = rb * 0.55f;
        }
        (void)capT;
        for (int s = 0; s <= sides; ++s) {
            const float ang = 6.2831853f * static_cast<float>(s) / static_cast<float>(sides);
            const glm::vec3 radial = u * std::cos(ang) + v * std::sin(ang);
            BindVertex vtx;
            vtx.pos = center + radial * radius;
            vtx.normal = radial;
            vtx.uv = glm::vec2(static_cast<float>(s) / static_cast<float>(sides), t);
            vtx.bone = static_cast<uint8_t>(bone);
            bind_.push_back(vtx);
        }
    }
    for (int r = 0; r < ringCount; ++r) {
        for (int s = 0; s < sides; ++s) {
            const uint32_t i0 = ringBase + static_cast<uint32_t>(r * (sides + 1) + s);
            const uint32_t i1 = i0 + 1u;
            const uint32_t i2 = i0 + static_cast<uint32_t>(sides + 1);
            const uint32_t i3 = i2 + 1u;
            indices_.push_back(i0); indices_.push_back(i2); indices_.push_back(i1);
            indices_.push_back(i1); indices_.push_back(i2); indices_.push_back(i3);
        }
    }
}

void NpcRig::addSphere(int bone, const glm::vec3& center, float radius, int slices, int stacks) {
    const uint32_t base = static_cast<uint32_t>(bind_.size());
    for (int j = 0; j <= stacks; ++j) {
        const float theta = 3.14159265f * static_cast<float>(j) / static_cast<float>(stacks);
        const float st = std::sin(theta);
        const float ct = std::cos(theta);
        for (int i = 0; i <= slices; ++i) {
            const float phi = 6.2831853f * static_cast<float>(i) / static_cast<float>(slices);
            const glm::vec3 unit(st * std::cos(phi), ct, st * std::sin(phi));
            BindVertex vtx;
            vtx.pos = center + unit * radius;
            vtx.normal = unit;
            vtx.uv = glm::vec2(static_cast<float>(i) / static_cast<float>(slices),
                static_cast<float>(j) / static_cast<float>(stacks));
            vtx.bone = static_cast<uint8_t>(bone);
            bind_.push_back(vtx);
        }
    }
    for (int j = 0; j < stacks; ++j) {
        for (int i = 0; i < slices; ++i) {
            const uint32_t a = base + static_cast<uint32_t>(j * (slices + 1) + i);
            const uint32_t b = a + 1u;
            const uint32_t c = a + static_cast<uint32_t>(slices + 1);
            const uint32_t d = c + 1u;
            indices_.push_back(a); indices_.push_back(b); indices_.push_back(c);
            indices_.push_back(b); indices_.push_back(d); indices_.push_back(c);
        }
    }
}

void NpcRig::addBox(int bone, const glm::vec3& center, const glm::vec3& halfExtents) {
    static const glm::vec3 kN[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const glm::vec3 kU[6] = {{0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}};
    static const glm::vec3 kV[6] = {{0, 1, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, 1, 0}};
    for (int f = 0; f < 6; ++f) {
        const uint32_t base = static_cast<uint32_t>(bind_.size());
        const glm::vec3 n = kN[f];
        const glm::vec3 u = kU[f];
        const glm::vec3 v = kV[f];
        for (int j = 0; j < 2; ++j) {
            for (int i = 0; i < 2; ++i) {
                const float su = (i == 0) ? -1.0f : 1.0f;
                const float sv = (j == 0) ? -1.0f : 1.0f;
                BindVertex vtx;
                vtx.pos = center + glm::vec3(n.x * halfExtents.x, n.y * halfExtents.y,
                    n.z * halfExtents.z) + u * (su * glm::dot(glm::abs(u), halfExtents)) +
                    v * (sv * glm::dot(glm::abs(v), halfExtents));
                vtx.normal = n;
                vtx.uv = glm::vec2(i == 0 ? 0.0f : 1.0f, j == 0 ? 0.0f : 1.0f);
                vtx.bone = static_cast<uint8_t>(bone);
                bind_.push_back(vtx);
            }
        }
        indices_.push_back(base); indices_.push_back(base + 1u); indices_.push_back(base + 2u);
        indices_.push_back(base + 1u); indices_.push_back(base + 3u); indices_.push_back(base + 2u);
    }
}

void NpcRig::createMesh(std::vector<Vertex>& outVertices, std::vector<uint32_t>& outIndices) const {
    outVertices.clear();
    outIndices = indices_;
    outVertices.reserve(bind_.size());
    for (const BindVertex& b : bind_) {
        Vertex v{};
        v.position[0] = b.pos.x;
        v.position[1] = b.pos.y;
        v.position[2] = b.pos.z;
        v.normal[0] = b.normal.x;
        v.normal[1] = b.normal.y;
        v.normal[2] = b.normal.z;
        v.uv[0] = b.uv.x;
        v.uv[1] = b.uv.y;
        outVertices.push_back(v);
    }
}

void NpcRig::bonePalette(float time, const NpcClipWeights& c,
                         glm::mat4 outModel[kBoneCount]) const {
    glm::vec3 euler[kBoneCount] = {};
    glm::vec3 offset[kBoneCount] = {};
    const float wIdle = std::max(c.idle, 0.0f);
    const float wWalk = std::max(c.walk, 0.0f);
    const float wRun = std::max(c.run, 0.0f);
    const float wTalk = std::max(c.talk, 0.0f);
    const float wReact = std::max(c.react, 0.0f);

    // Idle: subtle breathing sway + slow head drift.
    if (wIdle > 0.0f) {
        const float b = std::sin(time * 1.5f);
        euler[1].x += 0.025f * b * wIdle;
        euler[2].x += 0.03f * b * wIdle;
        euler[3].y += 0.09f * std::sin(time * 0.55f) * wIdle;
        euler[4].z += 0.05f * b * wIdle;
        euler[6].z -= 0.05f * b * wIdle;
        offset[0].y += 0.006f * b * wIdle;
    }
    auto addLocomotion = [&](float weight, float freq, float amp, float lean) {
        if (weight <= 0.0f) return;
        const float phase = time * freq;
        const float sw = std::sin(phase);
        euler[8].x += -0.50f * amp * sw * weight;
        euler[10].x += 0.50f * amp * sw * weight;
        euler[9].x += (0.55f * amp * std::max(0.0f, -sw) + 0.08f) * weight;
        euler[11].x += (0.55f * amp * std::max(0.0f, sw) + 0.08f) * weight;
        euler[4].x += 0.42f * amp * sw * weight;
        euler[6].x += -0.42f * amp * sw * weight;
        euler[5].x += -0.28f * weight;
        euler[7].x += -0.28f * weight;
        euler[1].x += -lean * weight;
        euler[2].x += -lean * 0.5f * weight;
        offset[0].y += (0.028f * amp * std::fabs(sw) - 0.014f * amp) * weight;
    };
    addLocomotion(wWalk, 5.2f, 1.0f, 0.05f);
    addLocomotion(wRun, 8.4f, 1.55f, 0.20f);
    // Talk: right-hand gesture + head nod + chest turn.
    if (wTalk > 0.0f) {
        euler[6].x += (-0.70f + 0.32f * std::sin(time * 3.1f)) * wTalk;
        euler[6].z += 0.22f * std::sin(time * 2.3f) * wTalk;
        euler[7].x += (-0.75f + 0.38f * std::sin(time * 4.1f)) * wTalk;
        euler[3].x += 0.10f * std::sin(time * 2.7f) * wTalk;
        euler[2].y += 0.07f * std::sin(time * 1.7f) * wTalk;
    }
    // React: flinch back with raised arms.
    if (wReact > 0.0f) {
        euler[1].x += 0.18f * wReact;
        euler[2].x += 0.12f * wReact;
        euler[3].x += -0.20f * wReact;
        euler[4].x += -0.85f * wReact;
        euler[6].x += -0.85f * wReact;
        euler[5].x += -0.65f * wReact;
        euler[7].x += -0.65f * wReact;
    }
    for (int b = 0; b < kBoneCount; ++b) {
        const int p = parent_[b];
        const glm::vec3 localRest = (p >= 0) ? (restWorld_[b] - restWorld_[p]) : restWorld_[b];
        glm::mat4 local = glm::translate(glm::mat4(1.0f), localRest + offset[b]);
        local = glm::rotate(local, euler[b].y, glm::vec3(0.0f, 1.0f, 0.0f));
        local = glm::rotate(local, euler[b].x, glm::vec3(1.0f, 0.0f, 0.0f));
        local = glm::rotate(local, euler[b].z, glm::vec3(0.0f, 0.0f, 1.0f));
        outModel[b] = (p >= 0 ? outModel[p] : glm::mat4(1.0f)) * local;
    }
}

void NpcRig::skin(float time, const NpcClipWeights& clips,
                  std::vector<Vertex>& outVertices) const {
    glm::mat4 palette[kBoneCount];
    bonePalette(time, clips, palette);
    glm::mat4 delta[kBoneCount];
    for (int b = 0; b < kBoneCount; ++b) {
        delta[b] = palette[b] * restInverse_[b];
    }
    outVertices.resize(bind_.size());
    for (size_t i = 0; i < bind_.size(); ++i) {
        const BindVertex& src = bind_[i];
        const glm::mat4& d = delta[src.bone % kBoneCount];
        const glm::vec3 p = glm::vec3(d * glm::vec4(src.pos, 1.0f));
        const glm::vec3 n = glm::normalize(glm::mat3(d) * src.normal);
        Vertex& dst = outVertices[i];
        dst.position[0] = p.x;
        dst.position[1] = p.y;
        dst.position[2] = p.z;
        dst.normal[0] = n.x;
        dst.normal[1] = n.y;
        dst.normal[2] = n.z;
        dst.uv[0] = src.uv.x;
        dst.uv[1] = src.uv.y;
    }
}
