#include "worn_armor.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>

namespace worn {
namespace {

enum Bone { kHead, kNeck, kTorso, kPelvis, kClavicle, kUpperArm, kLowerArm, kHand, kThigh, kCalf, kFoot, kOther, kBones };

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool has(const std::string& s, std::initializer_list<const char*> words) {
    for (const char* w : words) {
        if (s.find(w) != std::string::npos) return true;
    }
    return false;
}

Bone boneOf(const std::string& joint) {
    const std::string n = lower(joint);
    if (has(n, {"thumb", "index", "middle", "ring", "pinky", "little", "finger", "hand", "wrist", "palm"})) return kHand;
    if (has(n, {"lowerarm", "forearm", "lower_arm", "elbow"})) return kLowerArm;
    if (has(n, {"clavicle", "collar"}) || (has(n, {"shoulder"}) && !has(n, {"arm"}))) return kClavicle;
    if (has(n, {"arm"}) && !has(n, {"armature", "armor", "armour"})) return kUpperArm;
    if (has(n, {"toe", "ball", "foot", "ankle", "heel"})) return kFoot;
    if (has(n, {"upleg", "thigh", "upperleg", "upper_leg"})) return kThigh;
    if (has(n, {"calf", "shin", "knee", "lowerleg", "lower_leg", "leg"})) return kCalf;
    if (has(n, {"neck"})) return kNeck;
    if (has(n, {"head", "jaw", "eye", "face", "brow", "lip", "tongue", "teeth", "hair", "beard"})) return kHead;
    if (has(n, {"spine", "chest", "torso", "breast", "rib"})) return kTorso;
    if (has(n, {"pelvis", "hips", "hip"})) return kPelvis;
    return kOther;
}

struct Point {
    glm::vec3 p{0.0f}; // on the body
    glm::vec3 n{0.0f};
    glm::vec3 plate{0.0f}; // on the armour
    std::array<float, kBones> bone{};
    RigInfluence influence{};
    float along = 0.0f; // 0..1 along the limb or upwards
    float height = 0.0f;
};

RigInfluence blend(const RigInfluence& a, const RigInfluence& b, float t) {
    std::map<uint32_t, float> sum;
    for (int k = 0; k < 4; ++k) {
        sum[static_cast<uint32_t>(a.joint[k])] += a.weight[k] * (1.0f - t);
        sum[static_cast<uint32_t>(b.joint[k])] += b.weight[k] * t;
    }
    std::vector<std::pair<float, uint32_t>> best;
    for (const auto& [joint, w] : sum) best.emplace_back(w, joint);
    std::sort(best.begin(), best.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
    best.resize(4, {0.0f, best.empty() ? 0u : best[0].second});
    float total = 0.0f;
    for (const auto& b4 : best) total += b4.first;
    RigInfluence out = a;
    for (size_t k = 0; k < 4; ++k) {
        out.joint[k] = static_cast<uint16_t>(best[k].second);
        out.weight[k] = best[k].first / std::max(total, 1e-6f);
    }
    return out;
}

Point mix(const Point& a, const Point& b, float t) {
    Point r;
    r.p = glm::mix(a.p, b.p, t);
    r.n = glm::mix(a.n, b.n, t);
    r.plate = glm::mix(a.plate, b.plate, t);
    r.along = glm::mix(a.along, b.along, t);
    r.height = glm::mix(a.height, b.height, t);
    r.influence = blend(a.influence, b.influence, t);
    return r;
}

} // namespace

Plate plateForItem(const std::string& item) {
    const std::string n = lower(item);
    if (has(n, {"pauldron", "spaulder", "shoulder"})) return Plate::Pauldrons;
    if (has(n, {"helm", "coif", "sallet", "bascinet", "barbute", "kettle_hat"})) return Plate::Helm;
    if (has(n, {"jerkin", "gambeson", "brigandine", "vest", "tunic"})) return Plate::Jerkin;
    if (has(n, {"cuirass", "breastplate", "chestplate", "hauberk", "chest_armor"})) return Plate::Cuirass;
    if (has(n, {"gauntlet", "glove", "bracer", "vambrace"})) return Plate::Gauntlets;
    if (has(n, {"greave", "cuisse", "leg_armor", "legplate", "chausses"})) return Plate::Greaves;
    if (has(n, {"boot", "sabaton", "shoe"})) return Plate::Boots;
    return Plate::None;
}

bool isLeather(const std::string& item) {
    return has(lower(item), {"leather", "padded", "hide", "gambeson", "jerkin", "cloth"});
}

const char* slotForItem(const std::string& item) {
    switch (plateForItem(item)) {
        case Plate::Helm: return "head";
        case Plate::Pauldrons: return "shoulders";
        case Plate::Cuirass:
        case Plate::Jerkin: return "chest";
        case Plate::Gauntlets: return "hands";
        case Plate::Greaves: return "legs";
        case Plate::Boots: return "feet";
        case Plate::None: break;
    }
    return "";
}

bool form(const RiggedModel& rig, const std::vector<Vertex>& body, const std::vector<uint32_t>& indices,
          const std::string& item, const Materials& materials, Piece& out, std::string& reason) {
    out = Piece{};
    const Plate plate = plateForItem(item);
    if (plate == Plate::None) {
        reason = "not a kind of armour";
        return false;
    }
    if (rig.influences.size() != body.size() || rig.jointNames.empty() || indices.size() < 300u) {
        reason = "the body has no skin weights";
        return false;
    }
    const bool leather = isLeather(item);
    std::vector<Bone> bones(rig.jointNames.size());
    std::vector<glm::vec3> joint(rig.jointNames.size(), glm::vec3(0.0f));
    for (size_t i = 0; i < bones.size(); ++i) {
        bones[i] = boneOf(rig.jointNames[i]);
        if (i < rig.restGlobal.size()) joint[i] = glm::vec3(rig.restGlobal[i][3]) - rig.centerOffset;
    }
    // Joints with neutral names (twist bones, helpers) act as their parent.
    for (size_t pass = 0; pass < 8; ++pass) {
        for (size_t i = 0; i < bones.size(); ++i) {
            if (bones[i] == kOther && i < rig.parent.size() && rig.parent[i] >= 0) {
                bones[i] = bones[static_cast<size_t>(rig.parent[i])];
            }
        }
    }

    // One point per place on the body: imported meshes split vertices along UV seams.
    std::unordered_map<uint64_t, uint32_t> cells;
    std::vector<uint32_t> pointOf(body.size());
    std::vector<Point> pts;
    glm::vec3 lo(std::numeric_limits<float>::max());
    glm::vec3 hi(-lo);
    for (const Vertex& v : body) {
        const glm::vec3 p(v.position[0], v.position[1], v.position[2]);
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    const float tall = std::max(hi.y - lo.y, 0.1f);
    const float unit = tall / 1.8f; // sizes below are for a 1.8 m person
    for (size_t i = 0; i < body.size(); ++i) {
        const glm::vec3 p(body[i].position[0], body[i].position[1], body[i].position[2]);
        const glm::vec3 q = (p - lo) / (tall * 2e-5f);
        const uint64_t key = (static_cast<uint64_t>(q.x) << 42) ^ (static_cast<uint64_t>(q.y) << 21) ^ static_cast<uint64_t>(q.z);
        const auto [it, fresh] = cells.emplace(key, static_cast<uint32_t>(pts.size()));
        pointOf[i] = it->second;
        const glm::vec3 n(body[i].normal[0], body[i].normal[1], body[i].normal[2]);
        if (!fresh) {
            pts[it->second].n += n;
            continue;
        }
        Point a;
        a.p = p;
        a.n = n;
        a.influence = rig.influences[i];
        for (int k = 0; k < 4; ++k) {
            const size_t j = static_cast<size_t>(a.influence.joint[k]);
            if (j < bones.size()) a.bone[bones[j]] += a.influence.weight[k];
        }
        pts.push_back(a);
    }
    for (Point& a : pts) a.n = glm::length(a.n) > 1e-8f ? glm::normalize(a.n) : glm::vec3(0, 1, 0);

    // Landmarks from the skeleton.
    const auto jointAt = [&](Bone b, int side, bool last) {
        glm::vec3 r(0.0f);
        bool found = false;
        for (size_t i = 0; i < bones.size(); ++i) {
            if (boneOf(rig.jointNames[i]) != b) continue;
            if (side != 0 && joint[i].x * static_cast<float>(side) <= 0.0f) continue;
            if (!found || last) r = joint[i];
            found = true;
        }
        return r;
    };
    const glm::vec3 pelvis = jointAt(kPelvis, 0, false);
    const glm::vec3 chest = jointAt(kTorso, 0, true);
    const glm::vec3 neck = jointAt(kNeck, 0, false);
    glm::vec3 headLo(std::numeric_limits<float>::max());
    glm::vec3 headHi(-headLo);
    for (const Point& a : pts) {
        if (a.bone[kHead] < 0.6f) continue;
        headLo = glm::min(headLo, a.p);
        headHi = glm::max(headHi, a.p);
    }

    // Cover: > 0 where the piece is, 0 at its rim, in metres where possible so rims are clean.
    std::vector<float> cover(pts.size(), -1.0f);
    const float neckY = neck.y != 0.0f ? neck.y : chest.y + 0.15f * unit;
    for (size_t i = 0; i < pts.size(); ++i) {
        Point& a = pts[i];
        const int side = a.p.x >= 0.0f ? 1 : -1;
        const auto along = [&](Bone from, Bone to) {
            const glm::vec3 s = jointAt(from, side, false);
            const glm::vec3 d = jointAt(to, side, false) - s;
            return glm::dot(a.p - s, d) / std::max(glm::dot(d, d), 1e-6f);
        };
        float c = -1.0f;
        switch (plate) {
            case Plate::Helm: {
                if (a.bone[kHead] + a.bone[kNeck] < 0.5f) break;
                const float h = headHi.y - headLo.y;
                const float depth = (a.p.z - headLo.z) / std::max(headHi.z - headLo.z, 1e-4f); // 0 nape, 1 face
                // Low at the nape, over the ears, above the brow in front.
                const float rim = headLo.y + h * (0.16f + 0.46f * glm::smoothstep(0.30f, 0.72f, depth));
                c = a.p.y - rim;
                // Nasal bar.
                const float bar = 0.0105f * unit - std::fabs(a.p.x - 0.5f * (headLo.x + headHi.x));
                if (depth > 0.72f && a.p.y > headLo.y + h * 0.36f) c = std::max(c, bar);
                a.along = (a.p.y - headLo.y) / std::max(h, 1e-4f);
                break;
            }
            case Plate::Pauldrons: {
                const float t = along(kUpperArm, kLowerArm);
                const float w = a.bone[kUpperArm] + a.bone[kClavicle];
                const glm::vec3 s = jointAt(kUpperArm, side, false);
                const float inward = (s.x - a.p.x) * static_cast<float>(side);
                const float under = (s.y - a.p.y) - 0.045f * unit; // keeps the armpit free
                c = std::min({(0.58f - t) * 0.28f * unit, 0.075f * unit - inward, (w - 0.30f) * 0.3f * unit});
                if (t < 0.25f) c = std::min(c, 0.03f * unit - under * (inward > -0.02f * unit ? 1.0f : 0.0f));
                a.along = std::clamp(t + 0.25f, 0.0f, 1.0f);
                break;
            }
            case Plate::Cuirass:
            case Plate::Jerkin: {
                const float w = a.bone[kTorso] + a.bone[kPelvis] + a.bone[kClavicle] + a.bone[kNeck];
                const glm::vec3 s = jointAt(kUpperArm, side, false);
                const float inward = (s.x - a.p.x) * static_cast<float>(side);
                const float hem = pelvis.y - (plate == Plate::Jerkin ? 0.11f : 0.015f) * unit;
                const float front = a.p.z > neck.z ? 0.055f : 0.02f;
                c = std::min({a.p.y - hem, neckY - front * unit - a.p.y + 0.55f * std::fabs(a.p.x - neck.x),
                    inward - 0.022f * unit, (w - 0.45f) * 0.35f * unit});
                a.along = (a.p.y - hem) / std::max(neckY - hem, 1e-4f);
                break;
            }
            case Plate::Gauntlets: {
                const float t = along(kLowerArm, kHand);
                const float w = a.bone[kLowerArm] + a.bone[kHand];
                c = std::min((t - 0.42f) * 0.25f * unit, (w - 0.5f) * 0.3f * unit);
                a.along = std::clamp(t, 0.0f, 1.0f);
                break;
            }
            case Plate::Greaves: {
                const float shin = along(kCalf, kFoot);
                const float w = a.bone[kCalf] + a.bone[kThigh] + a.bone[kFoot];
                const float thigh = along(kThigh, kCalf);
                c = std::min({(0.90f - shin) * 0.40f * unit, (thigh - 0.42f) * 0.42f * unit, (w - 0.5f) * 0.3f * unit});
                a.along = std::clamp(shin * 0.5f + 0.5f, 0.0f, 1.0f);
                break;
            }
            case Plate::Boots: {
                const float shin = along(kCalf, kFoot);
                const float w = a.bone[kCalf] + a.bone[kFoot];
                c = std::min((shin - (leather ? 0.42f : 0.72f)) * 0.40f * unit, (w - 0.5f) * 0.3f * unit);
                a.along = std::clamp(shin, 0.0f, 1.0f);
                break;
            }
            case Plate::None: break;
        }
        cover[i] = c;
    }

    // Lift off the body, then even out: plate spans hollows that skin follows.
    std::vector<std::array<uint32_t, 3>> tris;
    std::vector<uint8_t> used(pts.size(), 0u);
    for (size_t t = 0; t + 2u < indices.size(); t += 3u) {
        const std::array<uint32_t, 3> k{pointOf[indices[t]], pointOf[indices[t + 1u]], pointOf[indices[t + 2u]]};
        if (k[0] == k[1] || k[1] == k[2] || k[0] == k[2]) continue;
        // One ring beyond the rim takes part in the smoothing.
        if (std::max({cover[k[0]], cover[k[1]], cover[k[2]]}) < -0.02f * unit) continue;
        tris.push_back(k);
        for (uint32_t p : k) used[p] = 1u;
    }
    if (tris.size() < 40u) {
        reason = "found no such body part in the skeleton";
        return false;
    }
    const float lift = (leather ? 0.007f : plate == Plate::Helm ? 0.016f : plate == Plate::Pauldrons ? 0.021f
        : plate == Plate::Cuirass ? 0.014f : 0.010f) * unit;
    const int rounds = leather ? 6 : plate == Plate::Helm ? 60 : plate == Plate::Cuirass ? 26 : 16;
    for (Point& a : pts) a.plate = a.p + a.n * lift;
    std::vector<glm::vec3> sum(pts.size());
    std::vector<float> weight(pts.size());
    for (int r = 0; r < rounds; ++r) {
        std::fill(sum.begin(), sum.end(), glm::vec3(0.0f));
        std::fill(weight.begin(), weight.end(), 0.0f);
        for (const auto& t : tris) {
            for (size_t k = 0; k < 3; ++k) {
                const uint32_t a = t[k];
                const uint32_t b = t[(k + 1u) % 3u];
                sum[a] += pts[b].plate;
                sum[b] += pts[a].plate;
                weight[a] += 1.0f;
                weight[b] += 1.0f;
            }
        }
        for (size_t i = 0; i < pts.size(); ++i) {
            if (weight[i] < 1.0f) continue;
            glm::vec3 q = glm::mix(pts[i].plate, sum[i] / weight[i], 0.5f);
            // Never closer to the skin than the lining.
            const float gap = glm::dot(q - pts[i].p, pts[i].n);
            const float least = lift * 0.75f;
            if (gap < least) q += pts[i].n * (least - gap);
            pts[i].plate = q;
        }
    }
    // Lames: overlapping bands, each standing a little proud of the next.
    const float bands = plate == Plate::Pauldrons ? 5.0f : plate == Plate::Gauntlets ? 4.0f : 0.0f;
    std::vector<glm::vec3> normal(pts.size(), glm::vec3(0.0f));
    const auto normals = [&]() {
        std::fill(normal.begin(), normal.end(), glm::vec3(0.0f));
        for (const auto& t : tris) {
            const glm::vec3 n = glm::cross(pts[t[1]].plate - pts[t[0]].plate, pts[t[2]].plate - pts[t[0]].plate);
            for (uint32_t k : t) normal[k] += n;
        }
        for (size_t i = 0; i < pts.size(); ++i) {
            const float l = glm::length(normal[i]);
            normal[i] = l > 1e-12f ? normal[i] / l : pts[i].n;
        }
    };
    normals();
    for (size_t i = 0; i < pts.size(); ++i) {
        if (used[i] == 0u) continue;
        float raise = 0.0f;
        if (bands > 0.0f && !leather) {
            const float f = pts[i].along * bands;
            raise = 0.0045f * unit * (f - std::floor(f));
        }
        if (plate == Plate::Cuirass && pts[i].p.z > chest.z) { // keel down the breastplate
            const float x = std::fabs(pts[i].p.x - chest.x) / (0.10f * unit);
            raise += 0.010f * unit * std::max(0.0f, 1.0f - x);
        }
        if (plate == Plate::Helm) { // crest line over the crown
            const float x = std::fabs(pts[i].p.x - 0.5f * (headLo.x + headHi.x)) / (0.018f * unit);
            raise += 0.007f * unit * std::max(0.0f, 1.0f - x);
        }
        if (plate == Plate::Greaves && pts[i].along > 0.42f && pts[i].along < 0.58f) { // knee cop
            const float k = 1.0f - std::fabs(pts[i].along - 0.5f) / 0.08f;
            raise += 0.012f * unit * std::max(0.0f, k) * std::max(0.0f, normal[i].z);
        }
        const float rim = std::clamp(1.0f - cover[i] / (0.011f * unit), 0.0f, 1.0f); // rolled edge
        raise += 0.0045f * unit * rim * rim;
        pts[i].plate += normal[i] * raise;
    }
    normals();

    // Trim to the rim and build outer face, lining and edge.
    struct Out {
        Point p;
        glm::vec3 n{0.0f};
        float cover = 0.0f;
    };
    std::unordered_map<uint64_t, uint32_t> made; // point or crossing -> outer vertex
    std::vector<Out> outer;
    const auto corner = [&](uint32_t a) {
        const auto [it, fresh] = made.emplace((static_cast<uint64_t>(a) << 32) | a, static_cast<uint32_t>(outer.size()));
        if (fresh) outer.push_back({pts[a], normal[a], cover[a]});
        return it->second;
    };
    const auto crossing = [&](uint32_t a, uint32_t b) {
        const uint32_t x = std::min(a, b);
        const uint32_t y = std::max(a, b);
        const auto [it, fresh] = made.emplace((static_cast<uint64_t>(x) << 32) | y, static_cast<uint32_t>(outer.size()));
        if (fresh) {
            const float t = cover[x] / (cover[x] - cover[y]);
            outer.push_back({mix(pts[x], pts[y], t), glm::normalize(glm::mix(normal[x], normal[y], t) + glm::vec3(1e-6f)), 0.0f});
        }
        return it->second;
    };
    std::vector<std::array<uint32_t, 3>> shell;
    std::vector<std::pair<uint32_t, uint32_t>> rim;
    for (const auto& t : tris) {
        std::array<uint32_t, 4> poly{};
        size_t n = 0;
        std::array<uint32_t, 2> cut{};
        size_t cuts = 0;
        size_t leaves = 0;
        for (size_t k = 0; k < 3; ++k) {
            const uint32_t a = t[k];
            const uint32_t b = t[(k + 1u) % 3u];
            const bool in = cover[a] > 0.0f;
            if (in) poly[n++] = corner(a);
            if (in != (cover[b] > 0.0f)) {
                if (in) leaves = cuts;
                const uint32_t c = crossing(a, b);
                poly[n++] = c;
                if (cuts < 2u) cut[cuts++] = c;
            }
        }
        for (size_t k = 1; k + 1u < n; ++k) shell.push_back({poly[0], poly[k], poly[k + 1u]});
        if (cuts == 2u) rim.emplace_back(cut[leaves], cut[1u - leaves]);
    }
    if (shell.size() < 30u) {
        reason = "the body part is too small";
        return false;
    }

    const uint32_t face = leather ? materials.leather : materials.steel;
    const auto add = [&](const Out& o, const glm::vec3& at, const glm::vec3& n, const glm::vec2& uv) {
        Vertex v{};
        for (int k = 0; k < 3; ++k) {
            v.position[k] = at[k];
            v.normal[k] = n[k];
        }
        v.uv[0] = uv.x;
        v.uv[1] = uv.y;
        out.vertices.push_back(v);
        out.influences.push_back(o.p.influence);
        return static_cast<uint32_t>(out.vertices.size() - 1u);
    };
    // Texture laid on in metres from the side each part faces, so its grain is even.
    const auto uvOf = [&](const Out& o) {
        const glm::vec3 p = o.p.p / unit;
        const glm::vec3 n = glm::abs(o.n);
        if (n.z >= n.x && n.z >= n.y) return glm::vec2(p.x, -p.y) * 2.4f;
        if (n.x >= n.y) return glm::vec2(p.z, -p.y) * 2.4f;
        return glm::vec2(p.x, p.z) * 2.4f;
    };
    const float thick = (leather ? 0.003f : 0.0028f) * unit;
    std::vector<uint32_t> front(outer.size());
    std::vector<uint32_t> back(outer.size());
    for (size_t i = 0; i < outer.size(); ++i) {
        front[i] = add(outer[i], outer[i].p.plate, outer[i].n, uvOf(outer[i]));
        back[i] = add(outer[i], outer[i].p.plate - outer[i].n * thick, -outer[i].n, uvOf(outer[i]));
    }
    const auto tri = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t material) {
        out.indices.insert(out.indices.end(), {a, b, c});
        out.triangleMaterials.push_back(material);
    };
    for (const auto& t : shell) {
        const bool trim = std::max({outer[t[0]].cover, outer[t[1]].cover, outer[t[2]].cover}) < 0.010f * unit;
        tri(front[t[0]], front[t[1]], front[t[2]], trim ? materials.trim : face);
        tri(back[t[0]], back[t[2]], back[t[1]], materials.leather);
    }
    for (const auto& [a, b] : rim) {
        // The rim is seen edge-on: its normals point away from the plate.
        const glm::vec3 d = outer[b].p.plate - outer[a].p.plate;
        glm::vec3 n = glm::cross(outer[a].n, d);
        n = glm::length(n) > 1e-12f ? glm::normalize(n) : outer[a].n;
        const uint32_t a0 = add(outer[a], outer[a].p.plate, n, uvOf(outer[a]));
        const uint32_t b0 = add(outer[b], outer[b].p.plate, n, uvOf(outer[b]));
        const uint32_t a1 = add(outer[a], outer[a].p.plate - outer[a].n * thick, n, uvOf(outer[a]));
        const uint32_t b1 = add(outer[b], outer[b].p.plate - outer[b].n * thick, n, uvOf(outer[b]));
        // Facing the normal.
        const glm::vec3 pa = outer[a].p.plate;
        const glm::vec3 g = glm::cross(outer[b].p.plate - pa, -outer[a].n * thick);
        if (glm::dot(g, n) > 0.0f) {
            tri(a0, b0, a1, materials.trim);
            tri(b0, b1, a1, materials.trim);
        } else {
            tri(a0, a1, b0, materials.trim);
            tri(b0, a1, b1, materials.trim);
        }
    }
    out.boundsMin = glm::vec3(std::numeric_limits<float>::max());
    out.boundsMax = -out.boundsMin;
    for (const Vertex& v : out.vertices) {
        const glm::vec3 p(v.position[0], v.position[1], v.position[2]);
        out.boundsMin = glm::min(out.boundsMin, p);
        out.boundsMax = glm::max(out.boundsMax, p);
    }
    return true;
}

bool fit(const RiggedModel& rig, const std::vector<Vertex>& body, const std::vector<uint32_t>& indices,
         const std::string& item, const std::vector<Vertex>& model, const std::vector<uint32_t>& modelIndices,
         const Fit& how, Piece& out, std::string& reason) {
    Piece guide; // where on this body the piece belongs
    if (!form(rig, body, indices, item, Materials{}, guide, reason)) return false;
    if (model.size() < 12u || modelIndices.size() < 36u) {
        reason = "the model is empty";
        return false;
    }
    out = Piece{};
    out.vertices = model;
    out.indices = modelIndices;
    const float a = glm::radians(how.yaw);
    const glm::mat3 turn(glm::vec3(std::cos(a), 0.0f, -std::sin(a)), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(std::sin(a), 0.0f, std::cos(a)));
    std::vector<glm::vec3> at(model.size());
    struct Box {
        glm::vec3 lo{std::numeric_limits<float>::max()};
        glm::vec3 hi{-std::numeric_limits<float>::max()};
        void add(const glm::vec3& p) { lo = glm::min(lo, p); hi = glm::max(hi, p); }
        glm::vec3 size() const { return glm::max(hi - lo, glm::vec3(1e-4f)); }
        glm::vec3 mid() const { return 0.5f * (lo + hi); }
    };
    Box whole, target;
    for (size_t i = 0; i < model.size(); ++i) {
        at[i] = turn * glm::vec3(model[i].position[0], model[i].position[1], model[i].position[2]);
        whole.add(at[i]);
    }
    for (const Vertex& v : guide.vertices) target.add({v.position[0], v.position[1], v.position[2]});

    const bool helm = plateForItem(item) == Plate::Helm;
    glm::vec3 scale(1.0f), from(0.0f), to(0.0f);
    if (helm) {
        // The skull decides, not the collar or the visor: compare the crowns of both.
        Box crown, skull;
        for (const glm::vec3& p : at) {
            if (p.y > whole.lo.y + 0.62f * whole.size().y) crown.add(p);
        }
        const float cut = target.lo.y + 0.45f * target.size().y;
        for (const Vertex& v : guide.vertices) {
            if (v.position[1] > cut) skull.add({v.position[0], v.position[1], v.position[2]});
        }
        const glm::vec3 c = crown.size(), s = skull.size();
        scale = glm::vec3(std::max(s.x / c.x, s.z / c.z) * 1.07f); // room for the lining
        from = {crown.mid().x, crown.hi.y, crown.mid().z};
        to = {skull.mid().x, skull.hi.y + 0.012f, skull.mid().z};
    } else {
        // Same proportions as far as they go; a third of the difference may be stretched away.
        const glm::vec3 r = target.size() / whole.size();
        const float even = std::cbrt(r.x * r.y * r.z);
        for (int k = 0; k < 3; ++k) scale[k] = std::clamp(r[k], even * 0.75f, even * 1.33f) * 1.04f;
        from = whole.mid();
        to = target.mid();
    }
    scale *= std::max(how.size, 0.05f);
    to.y += how.lift;

    uint16_t head = 0;
    if (helm) { // the joint that carries most of the crown
        std::unordered_map<uint32_t, float> sum;
        for (const RigInfluence& w : guide.influences) {
            for (size_t k = 0; k < 4; ++k) sum[static_cast<uint32_t>(w.joint[k])] += w.weight[k];
        }
        float best = -1.0f;
        for (const auto& [joint, w] : sum) {
            if (w > best) {
                best = w;
                head = static_cast<uint16_t>(joint);
            }
        }
    }
    // Nearest guide vertex through a coarse grid.
    const float cell = std::max(std::max(target.size().x, target.size().y), target.size().z) / 24.0f;
    const auto keyOf = [&](const glm::ivec3& q) {
        return (static_cast<uint64_t>(q.x + 1024) << 40) | (static_cast<uint64_t>(q.y + 1024) << 20) | static_cast<uint64_t>(q.z + 1024);
    };
    const auto cellOf = [&](const glm::vec3& p) { return glm::ivec3(glm::floor((p - target.lo) / cell)); };
    std::unordered_map<uint64_t, std::vector<uint32_t>> grid;
    if (!helm) {
        for (size_t i = 0; i < guide.vertices.size(); ++i) {
            const Vertex& v = guide.vertices[i];
            grid[keyOf(cellOf({v.position[0], v.position[1], v.position[2]}))].push_back(static_cast<uint32_t>(i));
        }
    }
    Box result;
    out.influences.resize(at.size());
    for (size_t i = 0; i < at.size(); ++i) {
        const glm::vec3 p = to + (at[i] - from) * scale;
        const glm::vec3 raw = turn * glm::vec3(model[i].normal[0], model[i].normal[1], model[i].normal[2]) / scale;
        const glm::vec3 n = glm::length(raw) > 1e-8f ? glm::normalize(raw) : glm::vec3(0.0f, 1.0f, 0.0f);
        for (int k = 0; k < 3; ++k) {
            out.vertices[i].position[k] = p[k];
            out.vertices[i].normal[k] = n[k];
        }
        result.add(p);
        if (helm) {
            RigInfluence w = guide.influences.front();
            for (size_t k = 0; k < 4; ++k) {
                w.joint[k] = head;
                w.weight[k] = k == 0 ? 1.0f : 0.0f;
            }
            out.influences[i] = w;
            continue;
        }
        const glm::ivec3 q = glm::clamp(cellOf(p), glm::ivec3(-2), glm::ivec3(27));
        uint32_t best = 0;
        float bestD = std::numeric_limits<float>::max();
        for (int ring = 0; ring < 30; ++ring) {
            if (bestD < std::numeric_limits<float>::max() && static_cast<float>(ring - 1) * cell > std::sqrt(bestD)) break;
            for (int x = -ring; x <= ring; ++x) {
                for (int y = -ring; y <= ring; ++y) {
                    for (int z = -ring; z <= ring; ++z) {
                        if (std::max({std::abs(x), std::abs(y), std::abs(z)}) != ring) continue;
                        const auto it = grid.find(keyOf(q + glm::ivec3(x, y, z)));
                        if (it == grid.end()) continue;
                        for (uint32_t g : it->second) {
                            const Vertex& v = guide.vertices[g];
                            const glm::vec3 d = glm::vec3(v.position[0], v.position[1], v.position[2]) - p;
                            if (glm::dot(d, d) >= bestD) continue;
                            bestD = glm::dot(d, d);
                            best = g;
                        }
                    }
                }
            }
        }
        out.influences[i] = guide.influences[best];
    }
    out.boundsMin = result.lo;
    out.boundsMax = result.hi;
    return true;
}

} // namespace worn
