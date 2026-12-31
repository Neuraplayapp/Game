#include "rigged_model.h"

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/matrix_decompose.hpp>

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <filesystem>
#include <unordered_map>
#include <variant>

namespace {

std::string lowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

glm::vec4 sampleChannel(const RigClipChannel& ch, float t) {
    const size_t n = ch.times.size();
    if (n == 0 || ch.values.size() < n) return glm::vec4(0.0f);
    if (t <= ch.times.front()) return ch.values.front();
    if (t >= ch.times.back()) return ch.values.back();
    const size_t hi = static_cast<size_t>(
        std::upper_bound(ch.times.begin(), ch.times.end(), t) - ch.times.begin());
    const size_t lo = hi > 0 ? hi - 1 : 0;
    const float t0 = ch.times[lo];
    const float t1 = ch.times[hi < n ? hi : n - 1];
    const glm::vec4 v0 = ch.values[lo];
    const glm::vec4 v1 = ch.values[hi < n ? hi : n - 1];
    if (ch.interpolation == 1 || t1 - t0 < 1e-6f) return v0;
    const float u = std::clamp((t - t0) / (t1 - t0), 0.0f, 1.0f);
    if (ch.path == 1) {
        const glm::quat qa(v0.w, v0.x, v0.y, v0.z);
        const glm::quat qb(v1.w, v1.x, v1.y, v1.z);
        glm::quat q = glm::slerp(qa, qb, u);
        q = glm::normalize(q);
        return glm::vec4(q.x, q.y, q.z, q.w);
    }
    return v0 + (v1 - v0) * u;
}

} // namespace

int RiggedModel::findClip(const std::string& name) const {
    if (name.empty()) return -1;
    for (size_t i = 0; i < clips.size(); ++i) {
        if (clips[i].name == name) return static_cast<int>(i);
    }
    const std::string want = lowerCopy(name);
    for (size_t i = 0; i < clips.size(); ++i) {
        const std::string have = lowerCopy(clips[i].name);
        if (have.empty()) continue; // an unnamed clip would match every request
        if (have.find(want) != std::string::npos || want.find(have) != std::string::npos) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void RiggedModel::finalize() {
    const int nj = static_cast<int>(jointNames.size());
    restGlobal.assign(static_cast<size_t>(nj), glm::mat4(1.0f));
    restT.assign(static_cast<size_t>(nj), glm::vec3(0.0f));
    restR.assign(static_cast<size_t>(nj), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    restS.assign(static_cast<size_t>(nj), glm::vec3(1.0f));
    if (parent.size() != static_cast<size_t>(nj)) {
        parent.assign(static_cast<size_t>(nj), -1);
    }
    if (restLocal.size() != static_cast<size_t>(nj)) {
        restLocal.assign(static_cast<size_t>(nj), glm::mat4(1.0f));
    }
    if (inverseBind.size() != static_cast<size_t>(nj)) {
        inverseBind.assign(static_cast<size_t>(nj), glm::mat4(1.0f));
    }
    // Topological order: parents before children.
    evalOrder.clear();
    std::vector<std::vector<int>> children(static_cast<size_t>(nj));
    for (int j = 0; j < nj; ++j) {
        const int p = parent[static_cast<size_t>(j)];
        if (p >= 0 && p < nj) children[static_cast<size_t>(p)].push_back(j);
    }
    for (int j = 0; j < nj; ++j) {
        if (parent[static_cast<size_t>(j)] < 0) evalOrder.push_back(j);
    }
    for (size_t qi = 0; qi < evalOrder.size(); ++qi) {
        for (int c : children[static_cast<size_t>(evalOrder[qi])]) evalOrder.push_back(c);
    }
    if (static_cast<int>(evalOrder.size()) != nj) {
        evalOrder.resize(static_cast<size_t>(nj));
        for (int j = 0; j < nj; ++j) evalOrder[static_cast<size_t>(j)] = j;
    }
    for (int j : evalOrder) {
        const int p = parent[static_cast<size_t>(j)];
        const glm::mat4 base = (p >= 0 && p < nj) ? restGlobal[static_cast<size_t>(p)] : glm::mat4(1.0f);
        restGlobal[static_cast<size_t>(j)] = base * restLocal[static_cast<size_t>(j)];
        glm::vec3 scaleOut(1.0f);
        glm::quat rotOut(1.0f, 0.0f, 0.0f, 0.0f);
        glm::vec3 transOut(0.0f);
        glm::vec3 skewOut(0.0f);
        glm::vec4 perspOut(0.0f);
        glm::decompose(restLocal[static_cast<size_t>(j)], scaleOut, rotOut, transOut, skewOut, perspOut);
        restT[static_cast<size_t>(j)] = transOut;
        restR[static_cast<size_t>(j)] = rotOut;
        restS[static_cast<size_t>(j)] = scaleOut;
    }
    // Detect MakeHuman-style humanoid rigs for procedural cycles.
    bool hasSpine = false;
    bool hasThigh = false;
    bool hasArm = false;
    for (const std::string& n : jointNames) {
        if (n == "spine_01" || n == "spine_02" || n == "spine_03") hasSpine = true;
        if (n == "thigh_l" || n == "thigh_r") hasThigh = true;
        if (n == "upperarm_l" || n == "upperarm_r") hasArm = true;
    }
    if (hasSpine && hasThigh && hasArm) proceduralHumanoid = true;
    // Auto-resolve useful clip indices when not set by asset metadata.
    auto pickClip = [&](const std::vector<const char*>& tokens, float minDur, float maxDur) -> int {
        int best = -1;
        float bestScore = -1.0f;
        for (size_t i = 0; i < clips.size(); ++i) {
            const std::string n = lowerCopy(clips[i].name);
            bool match = false;
            for (const char* tok : tokens) {
                if (n.find(tok) != std::string::npos) match = true;
            }
            if (!match) continue;
            if (clips[i].duration < minDur || clips[i].duration > maxDur) continue;
            const float score = clips[i].duration;
            if (score > bestScore) {
                bestScore = score;
                best = static_cast<int>(i);
            }
        }
        return best;
    };
    if (idleClip < 0) {
        idleClip = pickClip({"idle"}, 0.5f, 20.0f);
        if (idleClip < 0) idleClip = pickClip({"stand"}, 0.2f, 20.0f);
        if (idleClip < 0) idleClip = pickClip({"scream", "look"}, 0.5f, 20.0f);
    }
    if (eatClip < 0) {
        eatClip = pickClip({"pecking", "eating", "eat"}, 0.25f, 6.0f);
        if (eatClip < 0) eatClip = pickClip({"peck"}, 0.2f, 6.0f);
    }
    if (walkClip < 0) walkClip = pickClip({"walk"}, 0.2f, 12.0f);
    if (runClip < 0) runClip = pickClip({"run"}, 0.2f, 8.0f);
}

void rigEvaluatePose(const RiggedModel& m, int clipIndex, float clipTime,
                     const RigPoseWeights& w, float walkPhase,
                     std::vector<glm::mat4>& out) {
    const int nj = static_cast<int>(m.jointNames.size());
    out.assign(static_cast<size_t>(std::max(nj, 0)), glm::mat4(1.0f));
    if (nj <= 0) return;

    const RigClip* clip = (clipIndex >= 0 && clipIndex < static_cast<int>(m.clips.size()))
        ? &m.clips[clipIndex] : nullptr;
    float t = std::max(clipTime, 0.0f);
    // Breathing / head drift run on unwrapped time so they do not jump when a clip loops.
    const float procT = t;
    if (clip != nullptr && clip->duration > 1e-3f) {
        t = std::fmod(t, clip->duration);
    } else if (clip != nullptr) {
        t = 0.0f;
    }
    std::vector<const RigClipChannel*> chan(static_cast<size_t>(nj) * 3u, nullptr);
    if (clip != nullptr) {
        for (const RigClipChannel& c : clip->channels) {
            if (c.joint < 0 || c.joint >= nj || c.path < 0 || c.path > 2) continue;
            chan[static_cast<size_t>(c.joint) * 3u + static_cast<size_t>(c.path)] = &c;
        }
    }

    const bool proc = m.proceduralHumanoid;
    auto findJoint = [&](const char* nm) -> int {
        for (int j = 0; j < nj; ++j) {
            if (m.jointNames[static_cast<size_t>(j)] == nm) return j;
        }
        return -1;
    };
    int jRoot = -1, jPelvis = -1, jSpine = -1, jHead = -1;
    int jThighL = -1, jThighR = -1, jCalfL = -1, jCalfR = -1;
    int jArmL = -1, jArmR = -1, jForeL = -1, jForeR = -1;
    if (proc) {
        jRoot = findJoint("Root");
        if (jRoot < 0) {
            for (int j = 0; j < nj; ++j) {
                if (m.parent[static_cast<size_t>(j)] < 0) { jRoot = j; break; }
            }
        }
        jPelvis = findJoint("pelvis");
        jSpine = findJoint("spine_02");
        if (jSpine < 0) jSpine = findJoint("spine_01");
        jHead = findJoint("head");
        jThighL = findJoint("thigh_l");
        jThighR = findJoint("thigh_r");
        jCalfL = findJoint("calf_l");
        jCalfR = findJoint("calf_r");
        jArmL = findJoint("upperarm_l");
        jArmR = findJoint("upperarm_r");
        jForeL = findJoint("lowerarm_l");
        jForeR = findJoint("lowerarm_r");
    }

    const float moveW = w.walk + w.run;
    const float sL = std::sin(walkPhase);
    const float amp = 0.50f * w.walk + 0.85f * w.run;
    const float armAmp = 0.34f * w.walk + 0.58f * w.run;
    const float kneeAmp = 0.70f * w.walk + 1.05f * w.run;
    const float kneeL = std::max(0.0f, -std::sin(walkPhase - 0.85f)) * kneeAmp;
    const float kneeR = std::max(0.0f, -std::sin(walkPhase - 0.85f + 3.14159265f)) * kneeAmp;
    const float armLower = 0.58f * (w.idle + moveW) + 0.20f * w.talk;
    const float breathe = std::sin(procT * 1.5f) * 0.006f * w.idle;
    const float bob = std::fabs(std::cos(walkPhase)) * 0.03f * moveW;

    std::vector<glm::mat4> world(static_cast<size_t>(nj), glm::mat4(1.0f));
    for (int j : m.evalOrder) {
        const int p = m.parent[static_cast<size_t>(j)];
        glm::vec3 T = m.restT[static_cast<size_t>(j)];
        glm::quat R = m.restR[static_cast<size_t>(j)];
        glm::vec3 S = m.restS[static_cast<size_t>(j)];
        if (clip != nullptr) {
            if (const RigClipChannel* c = chan[static_cast<size_t>(j) * 3u + 0u]) {
                T = glm::vec3(sampleChannel(*c, t));
                // Strip horizontal root motion so clips play in place; gameplay
                // locomotion and foot locking drive world travel.
                if (m.parent[static_cast<size_t>(j)] < 0 || m.jointNames[static_cast<size_t>(j)] == "Root" ||
                    m.jointNames[static_cast<size_t>(j)] == "root") {
                    T.x = m.restT[static_cast<size_t>(j)].x;
                    T.z = m.restT[static_cast<size_t>(j)].z;
                }
            }
            if (const RigClipChannel* c = chan[static_cast<size_t>(j) * 3u + 1u]) {
                const glm::vec4 q = sampleChannel(*c, t);
                R = glm::normalize(glm::quat(q.w, q.x, q.y, q.z));
            }
            if (const RigClipChannel* c = chan[static_cast<size_t>(j) * 3u + 2u]) {
                S = glm::vec3(sampleChannel(*c, t));
            }
        }
        const glm::mat4 local = glm::translate(glm::mat4(1.0f), T) * glm::mat4_cast(R) *
            glm::scale(glm::mat4(1.0f), S);
        glm::mat4 wm = (p >= 0 && p < nj ? world[static_cast<size_t>(p)] : glm::mat4(1.0f)) * local;
        if (proc) {
            // Rotate about the joint where it is NOW. The rest-pose position is wrong as soon
            // as a parent has moved: knees and elbows were swung around a point left behind
            // in the bind pose, which detached and stretched the lower limbs.
            const glm::vec3 pivot(wm[3]);
            auto rot = [&](const glm::vec3& axis, float angle) {
                if (std::fabs(angle) < 1e-5f) return;
                wm = glm::translate(glm::mat4(1.0f), pivot) *
                    glm::rotate(glm::mat4(1.0f), angle, axis) *
                    glm::translate(glm::mat4(1.0f), -pivot) * wm;
            };
            const glm::vec3 X(1.0f, 0.0f, 0.0f);
            const glm::vec3 Y(0.0f, 1.0f, 0.0f);
            const glm::vec3 Z(0.0f, 0.0f, 1.0f);
            if (j == jSpine) {
                rot(X, std::sin(procT * 1.6f) * 0.022f * w.idle + 0.10f * w.walk + 0.22f * w.run);
                rot(Y, sL * 0.10f * moveW);
            }
            if (j == jHead) {
                rot(Y, std::sin(procT * 0.6f) * 0.05f * w.idle);
                rot(X, std::sin(procT * 0.9f) * 0.02f * w.idle - 0.06f * w.talk);
            }
            if (j == jThighL) rot(X, -sL * amp);
            if (j == jThighR) rot(X, sL * amp);
            if (j == jCalfL) rot(X, kneeL);
            if (j == jCalfR) rot(X, kneeR);
            if (j == jArmL) {
                rot(Z, -armLower);
                rot(X, sL * armAmp);
            }
            if (j == jArmR) {
                rot(Z, armLower);
                rot(X, -sL * armAmp - 0.28f * w.talk);
            }
            if (j == jForeL) rot(X, -0.12f * moveW);
            if (j == jForeR) {
                rot(X, -0.12f * moveW - (0.55f + 0.18f * std::sin(procT * 7.5f)) * w.talk);
            }
            // Once only: the pelvis inherits the root, so applying it to both doubled it.
            if (j == (jPelvis >= 0 ? jPelvis : jRoot)) {
                wm[3].y += bob + breathe;
            }
            if (w.climb > 0.001f) {
                const float c = w.climb;
                const float cs = std::sin(walkPhase);
                const float cc = std::cos(walkPhase);
                if (j == jSpine) rot(X, 0.12f * c);
                if (j == jHead) rot(X, -0.28f * c);
                if (j == jArmL) {
                    rot(X, (-2.25f + cs * 0.35f) * c);
                    rot(Z, -0.12f * c);
                }
                if (j == jArmR) {
                    rot(X, (-2.25f - cs * 0.35f) * c);
                    rot(Z, 0.12f * c);
                }
                if (j == jForeL) rot(X, (-0.62f - cc * 0.18f) * c);
                if (j == jForeR) rot(X, (-0.62f + cc * 0.18f) * c);
                if (j == jThighL) rot(X, (-0.55f + cs * 0.48f) * c);
                if (j == jThighR) rot(X, (-0.55f - cs * 0.48f) * c);
                if (j == jCalfL) rot(X, (0.92f + cs * 0.26f) * c);
                if (j == jCalfR) rot(X, (0.92f - cs * 0.26f) * c);
            }
            if (w.ride > 0.001f) {
                // Seated astride a mount: hips flex forward and abduct outward so
                // the thighs straddle the barrel, knees fold down the flanks, and
                // the arms reach forward to the saddle/handle area.
                const float r = std::clamp(w.ride, 0.0f, 1.0f);
                if (j == jThighL) {
                    rot(Z, 0.42f * r);
                    rot(X, -1.12f * r);
                }
                if (j == jThighR) {
                    rot(Z, -0.42f * r);
                    rot(X, -1.12f * r);
                }
                if (j == jCalfL || j == jCalfR) rot(X, 1.28f * r);
                if (j == jSpine) rot(X, -0.08f * r);
                if (j == jHead) rot(X, 0.05f * r);
                // Arms rest at the rider's sides with elbows bent so the hands
                // sit by the saddle instead of sticking out in a T-pose.
                if (j == jArmL) {
                    rot(Z, -1.02f * r);
                    rot(X, -0.22f * r);
                }
                if (j == jArmR) {
                    rot(Z, 1.02f * r);
                    rot(X, -0.22f * r);
                }
                if (j == jForeL || j == jForeR) rot(X, -0.80f * r);
            }
        }
        world[static_cast<size_t>(j)] = wm;
    }
    const glm::mat4 pre = glm::translate(glm::mat4(1.0f), -m.centerOffset);
    const glm::mat4 post = glm::translate(glm::mat4(1.0f), m.centerOffset);
    for (int j = 0; j < nj; ++j) {
        out[static_cast<size_t>(j)] = pre * world[static_cast<size_t>(j)] *
            m.inverseBind[static_cast<size_t>(j)] * post;
    }
}

void rigBlendSkinMatrices(const std::vector<glm::mat4>& a,
                          const std::vector<glm::mat4>& b, float t,
                          std::vector<glm::mat4>& out) {
    const float u = std::clamp(t, 0.0f, 1.0f);
    if (b.empty() || u <= 0.0f) {
        out = a;
        return;
    }
    if (a.size() != b.size()) {
        out = u < 0.5f ? a : b;
        return;
    }
    out.resize(a.size());
    for (size_t i = 0; i < a.size(); ++i) {
        // Blend rigid transforms as TRS (lerp position/scale, slerp rotation) so
        // cross-fades never introduce shear/scale stretch into the skinned mesh.
        glm::vec3 sa(1.0f), sb(1.0f);
        glm::quat ra(1.0f, 0.0f, 0.0f, 0.0f), rb(1.0f, 0.0f, 0.0f, 0.0f);
        glm::vec3 ta(0.0f), tb(0.0f);
        glm::vec3 ska(0.0f), skb(0.0f);
        glm::vec4 pa(0.0f), pb(0.0f);
        const bool oka = glm::decompose(a[i], sa, ra, ta, ska, pa);
        const bool okb = glm::decompose(b[i], sb, rb, tb, skb, pb);
        if (!oka || !okb) {
            out[i] = a[i] * (1.0f - u) + b[i] * u;
            continue;
        }
        const glm::vec3 s = glm::mix(sa, sb, u);
        const glm::quat r = glm::normalize(glm::slerp(ra, rb, u));
        const glm::vec3 t = glm::mix(ta, tb, u);
        out[i] = glm::translate(glm::mat4(1.0f), t) * glm::mat4_cast(r) *
            glm::scale(glm::mat4(1.0f), s);
    }
}

void rigBlendPoses(const RiggedModel& model, const std::vector<glm::mat4>& a,
                   const std::vector<glm::mat4>& b, float t, std::vector<glm::mat4>& out) {
    const float u = std::clamp(t, 0.0f, 1.0f);
    const size_t nj = model.jointNames.size();
    if (u <= 0.0f || b.empty()) {
        out = a;
        return;
    }
    if (u >= 1.0f || a.empty()) {
        out = b;
        return;
    }
    if (a.size() != nj || b.size() != nj || model.inverseBind.size() != nj ||
        model.parent.size() != nj || model.evalOrder.size() != nj) {
        rigBlendSkinMatrices(a, b, u, out);
        return;
    }
    // skin = T(-c) * W * IBM * T(c)  ->  bone = T(-c) * W = skin * T(-c) * inverse(IBM)
    const glm::mat4 pre = glm::translate(glm::mat4(1.0f), -model.centerOffset);
    const glm::mat4 post = glm::translate(glm::mat4(1.0f), model.centerOffset);
    std::vector<glm::mat4> wa(nj), wb(nj), wo(nj);
    for (size_t j = 0; j < nj; ++j) {
        const glm::mat4 toBone = pre * glm::inverse(model.inverseBind[j]);
        wa[j] = a[j] * toBone;
        wb[j] = b[j] * toBone;
    }
    std::vector<glm::mat4> result(nj);
    for (int ji : model.evalOrder) {
        const size_t j = static_cast<size_t>(ji);
        const int p = model.parent[j];
        const bool hasParent = p >= 0 && static_cast<size_t>(p) < nj;
        const glm::mat4 la = hasParent ? glm::inverse(wa[static_cast<size_t>(p)]) * wa[j] : wa[j];
        const glm::mat4 lb = hasParent ? glm::inverse(wb[static_cast<size_t>(p)]) * wb[j] : wb[j];
        glm::vec3 sa(1.0f), sb(1.0f), ta(0.0f), tb(0.0f), ska(0.0f), skb(0.0f);
        glm::quat ra(1.0f, 0.0f, 0.0f, 0.0f), rb(1.0f, 0.0f, 0.0f, 0.0f);
        glm::vec4 pa(0.0f), pb(0.0f);
        glm::mat4 local;
        if (glm::decompose(la, sa, ra, ta, ska, pa) && glm::decompose(lb, sb, rb, tb, skb, pb)) {
            local = glm::translate(glm::mat4(1.0f), glm::mix(ta, tb, u)) *
                glm::mat4_cast(glm::normalize(glm::slerp(ra, rb, u))) *
                glm::scale(glm::mat4(1.0f), glm::mix(sa, sb, u));
        } else {
            local = u < 0.5f ? la : lb;
        }
        wo[j] = hasParent ? wo[static_cast<size_t>(p)] * local : local;
        result[j] = wo[j] * model.inverseBind[j] * post;
    }
    out = std::move(result);
}

void rigSkinVertices(const RiggedModel& model, const std::vector<Vertex>& bindVertices,
                     const std::vector<glm::mat4>& skinMatrices,
                     std::vector<Vertex>& out) {
    const size_t count = bindVertices.size();
    out.resize(count);
    const size_t jointCount = skinMatrices.size();
    const size_t influenceCount = model.influences.size();
    const float* mats = (jointCount > 0) ? &skinMatrices[0][0][0] : nullptr;
    for (size_t i = 0; i < count; ++i) {
        const Vertex& v = bindVertices[i];
        Vertex& o = out[i];
        o.uv[0] = v.uv[0];
        o.uv[1] = v.uv[1];
        const float bx = v.position[0];
        const float by = v.position[1];
        const float bz = v.position[2];
        const float nx = v.normal[0];
        const float ny = v.normal[1];
        const float nz = v.normal[2];
        float px = 0.0f;
        float py = 0.0f;
        float pz = 0.0f;
        float tnx = 0.0f;
        float tny = 0.0f;
        float tnz = 0.0f;
        float wsum = 0.0f;
        if (i < influenceCount && jointCount > 0) {
            const RigInfluence& inf = model.influences[i];
            for (int k = 0; k < 4; ++k) {
                const float w = inf.weight[k];
                if (w <= 1e-5f) continue;
                const size_t j = static_cast<size_t>(inf.joint[k]) % jointCount;
                const float* m = mats + j * 16; // column-major: m[col * 4 + row]
                px += w * (m[0] * bx + m[4] * by + m[8] * bz + m[12]);
                py += w * (m[1] * bx + m[5] * by + m[9] * bz + m[13]);
                pz += w * (m[2] * bx + m[6] * by + m[10] * bz + m[14]);
                tnx += w * (m[0] * nx + m[4] * ny + m[8] * nz);
                tny += w * (m[1] * nx + m[5] * ny + m[9] * nz);
                tnz += w * (m[2] * nx + m[6] * ny + m[10] * nz);
                wsum += w;
            }
        }
        if (wsum <= 1e-5f) {
            o.position[0] = bx;
            o.position[1] = by;
            o.position[2] = bz;
            o.normal[0] = nx;
            o.normal[1] = ny;
            o.normal[2] = nz;
            continue;
        }
        o.position[0] = px;
        o.position[1] = py;
        o.position[2] = pz;
        const float len = std::sqrt(tnx * tnx + tny * tny + tnz * tnz);
        if (len > 1e-5f) {
            const float inv = 1.0f / len;
            o.normal[0] = tnx * inv;
            o.normal[1] = tny * inv;
            o.normal[2] = tnz * inv;
        } else {
            o.normal[0] = nx;
            o.normal[1] = ny;
            o.normal[2] = nz;
        }
    }
}

int rigFindJoint(const RiggedModel& model, const char* name) {
    for (size_t i = 0; i < model.jointNames.size(); ++i) {
        if (model.jointNames[i] == name) return static_cast<int>(i);
    }
    return -1;
}

glm::mat4 rigBoneModelMatrix(const RiggedModel& model, const std::vector<glm::mat4>& skinMatrices,
                             int jointIndex) {
    if (jointIndex < 0 || static_cast<size_t>(jointIndex) >= skinMatrices.size() ||
        static_cast<size_t>(jointIndex) >= model.inverseBind.size()) {
        return glm::mat4(1.0f);
    }
    // Recover the animated bone transform in recentred model space:
    //   skinM = T(-c) * W * IBM * T(+c)
    //   W = T(+c) * skinM * T(-c) * inv(IBM)
    //   recentred bone = T(-c) * W = skinM * T(-c) * inv(IBM)
    // (the old trailing * T(+c) shifted every socketed tool off the hand).
    const glm::mat4 pre = glm::translate(glm::mat4(1.0f), -model.centerOffset);
    return skinMatrices[static_cast<size_t>(jointIndex)] * pre *
        glm::inverse(model.inverseBind[static_cast<size_t>(jointIndex)]);
}

namespace {

glm::mat4 makeSocketFrame(const glm::vec3& yAxis, const glm::vec3& xHint) {
    const glm::vec3 y = glm::normalize(yAxis);
    const glm::vec3 x = glm::normalize(xHint - y * glm::dot(xHint, y));
    const glm::vec3 z = glm::cross(x, y);
    return glm::mat4(glm::vec4(x, 0.0f), glm::vec4(y, 0.0f), glm::vec4(z, 0.0f),
        glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
}

} // namespace

bool rigFindSocket(const RiggedModel& model, const std::string& name, RigSocket& out) {
    out = RigSocket{};
    if (name == "hand_r.weapon" || name == "hand_r.tool") {
        out.joint = rigFindJoint(model, "hand_r");
        // Grip frame from the knight's crudesword bind axes in hand_r local
        // space: +Y along the blade/tool shaft, +X across the blade width.
        out.local = makeSocketFrame(glm::vec3(0.734f, 0.329f, 0.594f),
            glm::vec3(-0.449f, 0.891f, 0.062f));
        return out.valid();
    }
    if (name == "hand_l.shield") {
        out.joint = rigFindJoint(model, "hand_l");
        out.local = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.10f, 0.06f)) *
            glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f)) *
            glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        return out.valid();
    }
    if (name == "mount.saddle" || name == "horse.saddle") {
        const char* candidates[] = {"spine_fk.004", "spine_fk.003", "DEF-spine.004", "chest", "hips"};
        for (const char* cand : candidates) {
            out.joint = rigFindJoint(model, cand);
            if (out.joint >= 0) break;
        }
        // Saddle top surface: spine joint sits ~0.23 m below the back outline.
        out.local = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.23f, 0.0f));
        return out.valid();
    }
    return false;
}

glm::mat4 rigSocketWorld(const RiggedModel& model,
                         const std::vector<glm::mat4>& skinMatrices,
                         const glm::mat4& bodyTransform, const RigSocket& socket,
                         const glm::vec3& extraGrip) {
    if (!socket.valid() || static_cast<size_t>(socket.joint) >= skinMatrices.size()) {
        return bodyTransform;
    }
    const glm::mat4 bone = rigBoneModelMatrix(model, skinMatrices, socket.joint);
    return bodyTransform * bone * socket.local *
        glm::translate(glm::mat4(1.0f), socket.gripOffset + extraGrip);
}

bool loadRigClipLibrary(const std::string& path, RigClipLibrary& out, std::string& error) {
    out = RigClipLibrary{};
    fastgltf::Parser parser(fastgltf::Extensions::None);
    auto file = fastgltf::MappedGltfFile::FromPath(path);
    if (!file) {
        error = "failed to open clip library: " + path + ": " +
            std::string(fastgltf::getErrorMessage(file.error()));
        return false;
    }
    constexpr auto options = fastgltf::Options::LoadExternalBuffers |
        fastgltf::Options::LoadGLBBuffers;
    auto assetRes = parser.loadGltf(file.get(), std::filesystem::path(path).parent_path(), options);
    if (assetRes.error() != fastgltf::Error::None) {
        error = "failed to parse clip library: " + std::string(fastgltf::getErrorMessage(assetRes.error()));
        return false;
    }
    fastgltf::Asset asset = std::move(assetRes.get());
    std::unordered_map<std::string, int> nodeToJoint;
    for (size_t i = 0; i < asset.nodes.size(); ++i) {
        const std::string nm(asset.nodes[i].name);
        if (nm.empty()) continue;
        nodeToJoint[nm] = static_cast<int>(out.jointNames.size());
        out.jointNames.push_back(nm);
        glm::quat restQ(1.0f, 0.0f, 0.0f, 0.0f);
        bool restOk = false;
        if (const auto* trs = std::get_if<fastgltf::TRS>(&asset.nodes[i].transform)) {
            restQ = glm::quat(trs->rotation.w(), trs->rotation.x(), trs->rotation.y(),
                trs->rotation.z());
            restOk = true;
        }
        out.restRot.push_back(restQ);
        out.restRotValid.push_back(restOk ? 1u : 0u);
    }
    for (const fastgltf::Animation& anim : asset.animations) {
        RigClip clip;
        clip.name = anim.name;
        for (const fastgltf::AnimationChannel& ch : anim.channels) {
            if (!ch.nodeIndex.has_value() || *ch.nodeIndex >= asset.nodes.size()) continue;
            const std::string nm(asset.nodes[*ch.nodeIndex].name);
            auto jt = nodeToJoint.find(nm);
            if (jt == nodeToJoint.end()) continue;
            if (ch.samplerIndex >= anim.samplers.size()) continue;
            int pathKind = -1;
            if (ch.path == fastgltf::AnimationPath::Translation) pathKind = 0;
            else if (ch.path == fastgltf::AnimationPath::Rotation) pathKind = 1;
            else if (ch.path == fastgltf::AnimationPath::Scale) pathKind = 2;
            if (pathKind < 0) continue;
            const fastgltf::AnimationSampler& sampler = anim.samplers[ch.samplerIndex];
            if (sampler.inputAccessor >= asset.accessors.size() ||
                sampler.outputAccessor >= asset.accessors.size()) continue;
            RigClipChannel outCh;
            outCh.joint = jt->second;
            outCh.path = pathKind;
            outCh.interpolation = sampler.interpolation == fastgltf::AnimationInterpolation::Step ? 1 : 0;
            const fastgltf::Accessor& inAcc = asset.accessors[sampler.inputAccessor];
            const fastgltf::Accessor& outAcc = asset.accessors[sampler.outputAccessor];
            outCh.times.reserve(inAcc.count);
            fastgltf::iterateAccessor<float>(asset, inAcc, [&](float t) { outCh.times.push_back(t); });
            if (outCh.times.empty()) continue;
            clip.duration = std::max(clip.duration, outCh.times.back());
            outCh.values.resize(outCh.times.size(), glm::vec4(0.0f));
            // CUBICSPLINE stores (in-tangent, value, out-tangent) per key. Keep the values;
            // reading the first N entries as keys played tangents as poses.
            const bool cubic = sampler.interpolation == fastgltf::AnimationInterpolation::CubicSpline;
            auto storeKey = [&](size_t raw, const glm::vec4& value) {
                if (cubic && raw % 3u != 1u) return;
                const size_t key = cubic ? raw / 3u : raw;
                if (key < outCh.values.size()) outCh.values[key] = value;
            };
            size_t vi = 0;
            if (pathKind == 1) {
                fastgltf::iterateAccessor<fastgltf::math::fvec4>(asset, outAcc,
                    [&](fastgltf::math::fvec4 q) {
                        storeKey(vi, glm::vec4(q.x(), q.y(), q.z(), q.w()));
                        ++vi;
                    });
            } else {
                fastgltf::iterateAccessor<fastgltf::math::fvec3>(asset, outAcc,
                    [&](fastgltf::math::fvec3 v) {
                        storeKey(vi, glm::vec4(v.x(), v.y(), v.z(), 0.0f));
                        ++vi;
                    });
            }
            if (vi == 0) continue;
            clip.channels.push_back(std::move(outCh));
        }
        if (!clip.channels.empty()) out.clips.push_back(std::move(clip));
    }
    return true;
}

void rigAppendClipLibrary(RiggedModel& rig, const RigClipLibrary& lib) {
    if (lib.clips.empty()) return;
    std::vector<int> remap(lib.jointNames.size(), -1);
    for (size_t i = 0; i < lib.jointNames.size(); ++i) {
        for (size_t j = 0; j < rig.jointNames.size(); ++j) {
            if (lib.jointNames[i] == rig.jointNames[j]) {
                remap[i] = static_cast<int>(j);
                break;
            }
        }
    }
    for (const RigClip& src : lib.clips) {
        RigClip clip;
        clip.name = src.name;
        clip.duration = src.duration;
        for (const RigClipChannel& ch : src.channels) {
            if (ch.joint < 0 || ch.joint >= static_cast<int>(remap.size())) continue;
            const int j = remap[static_cast<size_t>(ch.joint)];
            if (j < 0) continue;
            RigClipChannel c = ch;
            c.joint = j;
            // Rest-pose-relative retarget: a channel rotation is authored against
            // the library rig's rest local frame. Convert it to a delta from that
            // rest pose and re-apply it on the target joint's rest local rotation
            // so rigs with different bone frames (not just MakeHuman clones) pose
            // correctly. Identical rest frames give the identity mapping.
            if (ch.path == 1 && ch.joint < static_cast<int>(lib.restRotValid.size()) &&
                lib.restRotValid[static_cast<size_t>(ch.joint)] != 0 &&
                j < static_cast<int>(rig.restR.size())) {
                const glm::quat srcRestInv = glm::conjugate(lib.restRot[static_cast<size_t>(ch.joint)]);
                const glm::quat tgtRest = rig.restR[static_cast<size_t>(j)];
                for (glm::vec4& v : c.values) {
                    const glm::quat q(v.w, v.x, v.y, v.z);
                    const glm::quat nq = glm::normalize(tgtRest * (srcRestInv * q));
                    v = glm::vec4(nq.x, nq.y, nq.z, nq.w);
                }
            }
            clip.channels.push_back(std::move(c));
        }
        if (!clip.channels.empty()) rig.clips.push_back(std::move(clip));
    }
    rig.finalize();
}

void rigScaleClipJointSwing(RiggedModel& rig, int clipIndex, const char* jointName, float factor) {
    if (clipIndex < 0 || clipIndex >= static_cast<int>(rig.clips.size())) return;
    const int j = rigFindJoint(rig, jointName);
    if (j < 0 || j >= static_cast<int>(rig.restR.size())) return;
    const glm::quat rest = rig.restR[static_cast<size_t>(j)];
    const glm::quat restInv = glm::conjugate(rest);
    RigClip& clip = rig.clips[static_cast<size_t>(clipIndex)];
    for (RigClipChannel& ch : clip.channels) {
        if (ch.joint != j || ch.path != 1) continue;
        for (glm::vec4& v : ch.values) {
            const glm::quat q = glm::normalize(glm::quat(v.w, v.x, v.y, v.z));
            const glm::quat delta = glm::normalize(restInv * q);
            glm::vec3 axis(delta.x, delta.y, delta.z);
            float s = glm::length(axis);
            float w = std::clamp(delta.w, -1.0f, 1.0f);
            float angle = 2.0f * std::atan2(s, w);
            if (angle > 3.14159265f) {
                angle = 6.2831853f - angle;
                s = -s;
            }
            if (std::fabs(s) < 1e-6f) continue;
            axis /= std::fabs(s);
            const float scaled = angle * factor;
            const float hs = std::sin(scaled * 0.5f);
            const glm::quat newDelta(std::cos(scaled * 0.5f), axis.x * hs, axis.y * hs, axis.z * hs);
            const glm::quat nq = glm::normalize(rest * newDelta);
            v = glm::vec4(nq.x, nq.y, nq.z, nq.w);
        }
    }
}
