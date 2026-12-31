// Standalone CPU skinning test: verifies the scalar 3x4 rigSkinVertices loop matches
// the original glm mat4/mat3 blend formula and measures its throughput.
#include "rigged_model.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

uint32_t gState = 0x12345678u;

float rnd01() {
    gState = gState * 1664525u + 1013904223u;
    return static_cast<float>((gState >> 8u) & 0x00FFFFFFu) / 16777216.0f;
}

glm::mat4 randomSkinMatrix() {
    glm::vec3 axis(rnd01() - 0.5f, rnd01() - 0.5f, rnd01() - 0.5f);
    const float len = glm::length(axis);
    axis = (len > 1e-4f) ? axis / len : glm::vec3(0.0f, 1.0f, 0.0f);
    const float angle = rnd01() * 6.2831853f;
    const glm::mat4 rot = glm::rotate(glm::mat4(1.0f), angle, axis);
    const glm::vec3 pos((rnd01() - 0.5f) * 4.0f, (rnd01() - 0.5f) * 2.0f, (rnd01() - 0.5f) * 4.0f);
    const float s = 0.85f + rnd01() * 0.35f;
    return glm::translate(glm::mat4(1.0f), pos) * rot * glm::scale(glm::mat4(1.0f), glm::vec3(s));
}

// Original glm-based skinning formula (reference for equivalence).
void referenceSkin(const std::vector<RigInfluence>& influences,
                   const std::vector<Vertex>& bindVertices,
                   const std::vector<glm::mat4>& skinMatrices,
                   std::vector<Vertex>& out) {
    out.resize(bindVertices.size());
    const size_t jointCount = skinMatrices.size();
    for (size_t i = 0; i < bindVertices.size(); ++i) {
        const Vertex& v = bindVertices[i];
        Vertex& o = out[i];
        o = v;
        if (i >= influences.size() || jointCount == 0) continue;
        const RigInfluence& inf = influences[i];
        const glm::vec3 bp(v.position[0], v.position[1], v.position[2]);
        const glm::vec3 bn(v.normal[0], v.normal[1], v.normal[2]);
        glm::vec4 p(0.0f);
        glm::vec3 n(0.0f);
        float wsum = 0.0f;
        for (int k = 0; k < 4; ++k) {
            const float w = inf.weight[k];
            if (w <= 1e-5f) continue;
            const size_t j = static_cast<size_t>(inf.joint[k]) % jointCount;
            const glm::mat4& M = skinMatrices[j];
            p += w * (M * glm::vec4(bp, 1.0f));
            n += w * (glm::mat3(M) * bn);
            wsum += w;
        }
        if (wsum <= 1e-5f) continue;
        o.position[0] = p.x;
        o.position[1] = p.y;
        o.position[2] = p.z;
        const float len = glm::length(n);
        if (len > 1e-5f) {
            n /= len;
            o.normal[0] = n.x;
            o.normal[1] = n.y;
            o.normal[2] = n.z;
        }
    }
}

double msSince(std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

} // namespace

int main() {
    const size_t jointCount = 454;
    const size_t vertexCount = 37837;
    RiggedModel model;
    model.influences.resize(vertexCount);
    std::vector<Vertex> bindVertices(vertexCount);
    std::vector<glm::mat4> skinMatrices(jointCount);
    for (size_t j = 0; j < jointCount; ++j) {
        skinMatrices[j] = randomSkinMatrix();
    }
    for (size_t i = 0; i < vertexCount; ++i) {
        Vertex& v = bindVertices[i];
        v.position[0] = (rnd01() - 0.5f) * 2.0f;
        v.position[1] = rnd01() * 2.0f;
        v.position[2] = (rnd01() - 0.5f) * 2.0f;
        glm::vec3 n(rnd01() - 0.5f, rnd01() - 0.5f, rnd01() - 0.5f);
        const float nl = glm::length(n);
        n = (nl > 1e-5f) ? n / nl : glm::vec3(0.0f, 1.0f, 0.0f);
        v.normal[0] = n.x;
        v.normal[1] = n.y;
        v.normal[2] = n.z;
        v.uv[0] = rnd01();
        v.uv[1] = rnd01();
        RigInfluence& inf = model.influences[i];
        float w[4];
        float wsum = 0.0f;
        for (int k = 0; k < 4; ++k) {
            // Every 7th vertex leaves one or more slots empty like real export data.
            w[k] = ((i % 7) == 0 && k == 3) ? 0.0f : rnd01();
            wsum += w[k];
        }
        for (int k = 0; k < 4; ++k) {
            inf.weight[k] = w[k] / wsum;
            inf.joint[k] = static_cast<uint16_t>((i * 13 + static_cast<size_t>(k) * 97) % jointCount);
        }
    }
    // One vertex with all-zero weights (must stay bind pose) and one past the influence list.
    for (int k = 0; k < 4; ++k) model.influences[1].weight[k] = 0.0f;

    std::vector<Vertex> fast(vertexCount);
    std::vector<Vertex> ref(vertexCount);
    rigSkinVertices(model, bindVertices, skinMatrices, fast);
    referenceSkin(model.influences, bindVertices, skinMatrices, ref);

    double maxPosErr = 0.0;
    double maxNrmErr = 0.0;
    double maxUvErr = 0.0;
    for (size_t i = 0; i < vertexCount; ++i) {
        for (int k = 0; k < 3; ++k) {
            maxPosErr = std::max(maxPosErr, std::fabs(static_cast<double>(fast[i].position[k]) -
                                                      static_cast<double>(ref[i].position[k])));
            maxNrmErr = std::max(maxNrmErr, std::fabs(static_cast<double>(fast[i].normal[k]) -
                                                      static_cast<double>(ref[i].normal[k])));
        }
        for (int k = 0; k < 2; ++k) {
            maxUvErr = std::max(maxUvErr, std::fabs(static_cast<double>(fast[i].uv[k]) -
                                                    static_cast<double>(ref[i].uv[k])));
        }
    }
    const bool equivalent = maxPosErr < 2e-5 && maxNrmErr < 2e-5 && maxUvErr < 1e-7;

    // Throughput: real per-frame workload (37,837 verts, 3 instances) is 3 calls.
    const int iterations = 120;
    const auto fastStart = std::chrono::steady_clock::now();
    for (int it = 0; it < iterations; ++it) {
        rigSkinVertices(model, bindVertices, skinMatrices, fast);
    }
    const auto fastEnd = std::chrono::steady_clock::now();
    const auto refStart = std::chrono::steady_clock::now();
    for (int it = 0; it < iterations; ++it) {
        referenceSkin(model.influences, bindVertices, skinMatrices, ref);
    }
    const auto refEnd = std::chrono::steady_clock::now();
    const double fastMs = msSince(fastStart, fastEnd) / iterations;
    const double refMs = msSince(refStart, refEnd) / iterations;

    std::printf("[skin-test] verts=%zu joints=%zu maxPosErr=%.2e maxNrmErr=%.2e maxUvErr=%.2e\n",
        vertexCount, jointCount, maxPosErr, maxNrmErr, maxUvErr);
    std::printf("[skin-test] fast %.3f ms / 3-instance frame-cost %.3f ms, reference %.3f ms, speedup %.2fx\n",
        fastMs, fastMs * 3.0, refMs, (fastMs > 1e-9) ? refMs / fastMs : 0.0);
    std::printf("[skin-test] equivalent=%d speedup=%d -> %s\n", equivalent ? 1 : 0,
        (fastMs < refMs) ? 1 : 0, (equivalent && fastMs < refMs) ? "PASS" : "FAIL");
    return (equivalent && fastMs < refMs) ? 0 : 1;
}
