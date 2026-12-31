#include "destruction.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <queue>

namespace destruction {

namespace {

glm::vec3 chunkHalf(const Chunk& c) {
    return (glm::dot(c.worldHalfExtents, c.worldHalfExtents) > 1e-8f)
        ? c.worldHalfExtents : c.halfExtents;
}
glm::vec3 chunkMin(const Chunk& c) { return c.restCenter - chunkHalf(c); }
glm::vec3 chunkMax(const Chunk& c) { return c.restCenter + chunkHalf(c); }

uint32_t mixHash(uint32_t x) {
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

} // namespace

float Graph::impactRadiusFor(float force) {
    if (!(force > 0.0f)) return kMinImpactRadius;
    // Pickaxe (~30-80) -> 1.2-1.8 m, sledgehammer/demolition/cannon -> up to 2.5 m.
    return std::clamp(1.0f + 0.010f * force, kMinImpactRadius, kMaxImpactRadius);
}

float Graph::seamGapFor(float hp, float maxHp) {
    if (!(maxHp > 0.0f)) return 0.0f;
    if (hp <= 0.0f) return kMaxSeamGap;
    if (hp >= maxHp) return 0.0f;
    const float damage = std::clamp(1.0f - hp / maxHp, 0.0f, 1.0f);
    // 0.5 cm at the first crack growing to 3 cm just before the bond fails.
    return std::clamp(kMinSeamGap + (kMaxSeamGap - kMinSeamGap) * damage,
        kMinSeamGap, kMaxSeamGap);
}

float Graph::clampedImpulseSpeed(float force, float falloff) {
    if (!(force > 0.0f) || !(falloff > 0.0f)) return 0.0f;
    // Never an explosion: a small push proportional to force and local falloff,
    // hard-clamped so exact-fit chunks do not launch on frame 1.
    return std::clamp(force * 0.008f, 0.05f, kMaxDetachImpulse) *
        std::clamp(falloff, 0.0f, 1.0f);
}

void Graph::buildBonds(float contactGap, float strengthScale) {
    bonds.clear();
    const int n = static_cast<int>(chunks.size());
    for (int i = 0; i < n; ++i) {
        const glm::vec3 amin = chunkMin(chunks[static_cast<size_t>(i)]);
        const glm::vec3 amax = chunkMax(chunks[static_cast<size_t>(i)]);
        for (int j = i + 1; j < n; ++j) {
            const glm::vec3 bmin = chunkMin(chunks[static_cast<size_t>(j)]);
            const glm::vec3 bmax = chunkMax(chunks[static_cast<size_t>(j)]);
            const float gapX = std::max(amin.x - bmax.x, bmin.x - amax.x);
            const float gapY = std::max(amin.y - bmax.y, bmin.y - amax.y);
            const float gapZ = std::max(amin.z - bmax.z, bmin.z - amax.z);
            if (gapX > contactGap || gapY > contactGap || gapZ > contactGap) continue;
            const float ox = std::min(amax.x, bmax.x) - std::max(amin.x, bmin.x);
            const float oy = std::min(amax.y, bmax.y) - std::max(amin.y, bmin.y);
            const float oz = std::min(amax.z, bmax.z) - std::max(amin.z, bmin.z);
            // Separation axis = the axis with the smallest overlap. The two
            // remaining axes must have real contact area, so diagonally
            // touching chunks never become bonded.
            const float overlaps[3] = {ox, oy, oz};
            int sepAxis = 0;
            if (overlaps[1] < overlaps[sepAxis]) sepAxis = 1;
            if (overlaps[2] < overlaps[sepAxis]) sepAxis = 2;
            float area = 1.0f;
            bool realContact = true;
            for (int a = 0; a < 3; ++a) {
                if (a == sepAxis) continue;
                if (overlaps[a] <= 0.02f) realContact = false;
                area *= std::max(overlaps[a], 0.05f);
            }
            if (!realContact) continue;
            const glm::vec3 ca = chunks[static_cast<size_t>(i)].restCenter;
            const glm::vec3 cb = chunks[static_cast<size_t>(j)].restCenter;
            glm::vec3 normal(0.0f);
            normal[sepAxis] = (cb[sepAxis] >= ca[sepAxis]) ? 1.0f : -1.0f;
            Bond bond;
            bond.a = i;
            bond.b = j;
            bond.contactArea = area;
            bond.maxHp = 100.0f * std::clamp(area, 0.35f, 2.2f) * std::max(strengthScale, 0.05f);
            bond.hp = bond.maxHp;
            bond.seamNormal = normal;
            glm::vec3 contactMin(0.0f);
            glm::vec3 contactMax(0.0f);
            for (int a = 0; a < 3; ++a) {
                const float lo = std::max(amin[a], bmin[a]);
                const float hi = std::min(amax[a], bmax[a]);
                if (hi >= lo) {
                    contactMin[a] = lo;
                    contactMax[a] = hi;
                } else {
                    const float mid = 0.5f * (lo + hi);
                    contactMin[a] = mid;
                    contactMax[a] = mid;
                }
            }
            bond.contactMin = contactMin;
            bond.contactMax = contactMax;
            bond.seamCenter = 0.5f * (contactMin + contactMax);
            bonds.push_back(bond);
        }
    }
}

int Graph::recomputeSeamOffsets() {
    for (Chunk& c : chunks) {
        if (c.detached) continue;
        c.offset = glm::vec3(0.0f);
        c.tiltRad = 0.0f;
        c.sagAxis = glm::vec3(1.0f, 0.0f, 0.0f);
    }
    for (const Bond& bond : bonds) {
        if (bond.broken || bond.seamGap <= 0.0f) continue;
        if (bond.a < 0 || bond.b < 0) continue;
        Chunk& a = chunks[static_cast<size_t>(bond.a)];
        Chunk& b = chunks[static_cast<size_t>(bond.b)];
        if (a.detached || b.detached) continue;
        const float half = bond.seamGap * 0.5f;
        const glm::vec3 n = glm::normalize(bond.seamNormal);
        a.offset -= n * half;
        b.offset += n * half;
        // Subtle sag/tilt proportional to the local opening.
        const float k = bond.seamGap / kMaxSeamGap;
        a.offset.y -= 0.006f * k;
        b.offset.y -= 0.006f * k;
        glm::vec3 axis = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), n);
        if (glm::dot(axis, axis) > 1e-6f) {
            axis = glm::normalize(axis);
            a.sagAxis = axis;
            b.sagAxis = axis;
            a.tiltRad += 0.012f * k;
            b.tiltRad += 0.012f * k;
        }
    }
    int cracked = 0;
    for (Chunk& c : chunks) {
        if (c.detached) continue;
        const float len = glm::length(c.offset);
        if (len > 0.06f) c.offset *= 0.06f / len;
        c.tiltRad = std::min(c.tiltRad, 0.03f);
        if (glm::length(c.offset) > 1e-4f || c.tiltRad > 1e-5f) ++cracked;
    }
    return cracked;
}

int Graph::detachDisconnected(const glm::vec3& hitPos, const glm::vec3& hitNormal, float force,
                              int& outBrokenBonds) {
    const int n = static_cast<int>(chunks.size());
    outBrokenBonds = 0;
    for (const Bond& b : bonds) {
        if (b.broken) ++outBrokenBonds;
    }
    // A graph with no ground anchor is already a free-floating/dynamic set.
    bool hasAnchor = false;
    for (const Chunk& c : chunks) {
        if (c.ground) { hasAnchor = true; break; }
    }
    if (!hasAnchor) return 0;

    std::vector<std::vector<int>> adjacency(static_cast<size_t>(n));
    for (const Bond& bond : bonds) {
        if (bond.broken || bond.a < 0 || bond.b < 0) continue;
        if (chunks[static_cast<size_t>(bond.a)].detached ||
            chunks[static_cast<size_t>(bond.b)].detached) continue;
        adjacency[static_cast<size_t>(bond.a)].push_back(bond.b);
        adjacency[static_cast<size_t>(bond.b)].push_back(bond.a);
    }
    std::vector<uint8_t> reachable(static_cast<size_t>(n), 0u);
    std::queue<int> q;
    for (int i = 0; i < n; ++i) {
        const Chunk& c = chunks[static_cast<size_t>(i)];
        if (c.ground && !c.detached) {
            reachable[static_cast<size_t>(i)] = 1u;
            q.push(i);
        }
    }
    while (!q.empty()) {
        const int cur = q.front();
        q.pop();
        for (int next : adjacency[static_cast<size_t>(cur)]) {
            if (reachable[static_cast<size_t>(next)] != 0u) continue;
            reachable[static_cast<size_t>(next)] = 1u;
            q.push(next);
        }
    }
    glm::vec3 nrm = hitNormal;
    if (glm::dot(nrm, nrm) < 1e-8f) nrm = glm::vec3(0.0f, 1.0f, 0.0f);
    nrm = glm::normalize(nrm);
    int detachedNow = 0;
    for (int i = 0; i < n; ++i) {
        Chunk& c = chunks[static_cast<size_t>(i)];
        if (c.detached || reachable[static_cast<size_t>(i)] != 0u) continue;
        c.detached = true;
        c.offset = glm::vec3(0.0f);
        c.tiltRad = 0.0f;
        c.ignoreTicks = kIgnoreTicks;
        // Directional impulse only along hitNormal, falloff by distance from the
        // impact point to the chunk's surface; distant collapse sections get 0.
        const float reach = std::max(chunkHalf(c).x,
            std::max(chunkHalf(c).y, chunkHalf(c).z));
        const float d = std::max(glm::length(c.restCenter - hitPos) - reach, 0.0f);
        const float radius = std::max(impactRadiusFor(force), 0.1f);
        const float falloff = std::clamp(1.0f - d / radius, 0.0f, 1.0f);
        c.detachImpulse = nrm * clampedImpulseSpeed(force, falloff);
        ++detachedNow;
    }
    return detachedNow;
}

float Graph::shownDamage(const ImpactStamp& stamp) {
    const float t = std::clamp(stamp.growT, 0.0f, 1.0f);
    const float ease = 1.0f - (1.0f - t) * (1.0f - t); // ease-out front growth
    return std::clamp(stamp.growFrom + (stamp.damage - stamp.growFrom) * ease, 0.0f, 1.0f);
}

void Graph::advanceStamps(float dt) {
    if (!(dt > 0.0f)) return;
    const float step = dt / std::max(kCrackGrowSeconds, 1e-4f);
    for (ImpactStamp& st : stamps) {
        if (st.growT < 1.0f) st.growT = std::min(1.0f, st.growT + step);
    }
}

ImpactResult Graph::applyImpact(const glm::vec3& hitPos, const glm::vec3& hitNormal, float force) {
    ImpactResult res;
    res.radius = impactRadiusFor(force);
    if (!(force > 0.0f)) return res;
    const glm::vec3 nrm = (glm::dot(hitNormal, hitNormal) > 1e-8f)
        ? glm::normalize(hitNormal) : glm::vec3(0.0f, 1.0f, 0.0f);
    // Local impact stamp for the shader alpha-cutout (clamped radius). Repeated
    // hits near an existing stamp accumulate damage on it and keep its seed so
    // the same fracture lines extend and widen instead of re-rolling a web.
    const float add = std::clamp(force / 260.0f, 0.08f, 0.80f);
    ImpactStamp* merged = nullptr;
    float bestD = 0.4f * res.radius;
    for (ImpactStamp& st : stamps) {
        const float d = glm::length(st.pos - hitPos);
        if (d <= bestD) {
            bestD = d;
            merged = &st;
        }
    }
    if (merged != nullptr) {
        merged->growFrom = shownDamage(*merged);
        merged->damage = std::min(1.0f, merged->damage + add);
        merged->radius = std::max(merged->radius, res.radius);
        merged->growT = 0.0f;
        res.stampMerged = true;
        res.stampDamage = merged->damage;
    } else {
        ImpactStamp stamp;
        stamp.pos = hitPos;
        stamp.normal = nrm;
        stamp.radius = res.radius;
        stamp.damage = add;
        stamp.growFrom = 0.0f;
        stamp.growT = 0.0f;
        stamp.seed = mixHash(seedCounter++ ^ 0x9E3779B9u);
        res.stampDamage = stamp.damage;
        stamps.push_back(stamp);
        if (stamps.size() > kMaxStamps) {
            stamps.erase(stamps.begin(), stamps.begin() +
                static_cast<std::ptrdiff_t>(stamps.size() - kMaxStamps));
        }
    }

    for (Bond& bond : bonds) {
        if (bond.broken) continue;
        // Distance to the contact manifold box: strictly localized even for
        // large sliced chunks whose overlap volume reaches the outer surface.
        const glm::vec3 nearest = glm::clamp(hitPos, bond.contactMin, bond.contactMax);
        const float d = glm::length(hitPos - nearest);
        if (d >= res.radius) continue; // strictly local: outside stays untouched
        const float falloff = std::clamp(1.0f - d / res.radius, 0.0f, 1.0f);
        const float dmg = force * 0.85f * falloff;
        bond.hp -= dmg;
        ++res.bondsDamaged;
        if (bond.hp <= 0.0f) {
            bond.hp = 0.0f;
            bond.broken = true;
            bond.seamGap = kMaxSeamGap;
            ++res.bondsBroken;
        } else {
            bond.seamGap = seamGapFor(bond.hp, bond.maxHp);
        }
    }
    // Stage 1: only bonds with 0 < HP < maxHP open their seam (0.5..3 cm).
    res.chunksCracked = recomputeSeamOffsets();
    if (res.bondsBroken > 0) {
        int broken = 0;
        res.chunksDetached = detachDisconnected(hitPos, nrm, force, broken);
        res.detachedChanged = res.chunksDetached > 0;
    }
    return res;
}

int Graph::connectedComponentCount() const {
    const int n = static_cast<int>(chunks.size());
    std::vector<int> parent(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) parent[static_cast<size_t>(i)] = i;
    auto find = [&](int x) {
        while (parent[static_cast<size_t>(x)] != x) {
            parent[static_cast<size_t>(x)] = parent[static_cast<size_t>(parent[static_cast<size_t>(x)])];
            x = parent[static_cast<size_t>(x)];
        }
        return x;
    };
    for (const Bond& b : bonds) {
        if (b.broken || b.a < 0 || b.b < 0) continue;
        const int ra = find(b.a);
        const int rb = find(b.b);
        if (ra != rb) parent[static_cast<size_t>(ra)] = rb;
    }
    int comps = 0;
    for (int i = 0; i < n; ++i) {
        if (find(i) == i) ++comps;
    }
    return comps;
}

bool Graph::connectedToGround(int chunkIndex) const {
    const int n = static_cast<int>(chunks.size());
    if (chunkIndex < 0 || chunkIndex >= n) return false;
    std::vector<std::vector<int>> adjacency(static_cast<size_t>(n));
    for (const Bond& bond : bonds) {
        if (bond.broken || bond.a < 0 || bond.b < 0) continue;
        adjacency[static_cast<size_t>(bond.a)].push_back(bond.b);
        adjacency[static_cast<size_t>(bond.b)].push_back(bond.a);
    }
    std::vector<uint8_t> seen(static_cast<size_t>(n), 0u);
    std::queue<int> q;
    q.push(chunkIndex);
    seen[static_cast<size_t>(chunkIndex)] = 1u;
    while (!q.empty()) {
        const int cur = q.front();
        q.pop();
        if (chunks[static_cast<size_t>(cur)].ground) return true;
        for (int next : adjacency[static_cast<size_t>(cur)]) {
            if (seen[static_cast<size_t>(next)] != 0u) continue;
            seen[static_cast<size_t>(next)] = 1u;
            q.push(next);
        }
    }
    return false;
}

size_t Graph::activeChunkCount() const {
    size_t n = 0;
    for (const Chunk& c : chunks) {
        if (!c.detached) ++n;
    }
    return n;
}

size_t Graph::brokenBondCount() const {
    size_t n = 0;
    for (const Bond& b : bonds) {
        if (b.broken) ++n;
    }
    return n;
}

namespace {

// Builds an n*n*2 block of unit chunks (bottom layer grounded) for the tests.
Graph makeTestBlock(int nx, int nz) {
    Graph g;
    for (int layer = 0; layer < 2; ++layer) {
        for (int iz = 0; iz < nz; ++iz) {
            for (int ix = 0; ix < nx; ++ix) {
                Chunk c;
                c.persistentId = static_cast<uint64_t>(g.chunks.size() + 1u);
                c.halfExtents = glm::vec3(0.5f);
                c.restCenter = glm::vec3(static_cast<float>(ix), 0.5f + static_cast<float>(layer),
                    static_cast<float>(iz));
                c.volume = 1.0f;
                c.mass = 10.0f;
                c.ground = (layer == 0);
                g.chunks.push_back(c);
            }
        }
    }
    g.buildBonds(0.05f, 1.0f);
    return g;
}

} // namespace

bool selfTest(std::string& outReport) {
    char buf[768];
    bool ok = true;
    // 1. Radius clamp and seam gap range.
    const bool radiusOk = Graph::impactRadiusFor(0.0f) >= kMinImpactRadius - 1e-5f &&
        Graph::impactRadiusFor(5000.0f) <= kMaxImpactRadius + 1e-5f &&
        Graph::impactRadiusFor(80.0f) > kMinImpactRadius &&
        Graph::impactRadiusFor(80.0f) <= kMaxImpactRadius;
    ok = ok && radiusOk;
    const float gapStart = Graph::seamGapFor(99.0f, 100.0f);
    const float gapEnd = Graph::seamGapFor(1.0f, 100.0f);
    const bool seamOk = gapStart >= kMinSeamGap - 1e-5f && gapStart <= kMaxSeamGap + 1e-5f &&
        gapEnd >= kMinSeamGap - 1e-5f && gapEnd <= kMaxSeamGap + 1e-5f && gapEnd > gapStart;
    ok = ok && seamOk;

    // 2. Graph connectivity: 3x3x2 block has 33 face bonds.
    Graph g = makeTestBlock(3, 3);
    const bool bondsOk = g.bonds.size() == 33u && g.connectedToGround(17);
    ok = ok && bondsOk;

    // 3. Strict locality: an impact far away leaves every bond untouched.
    std::vector<float> hpBefore;
    for (const Bond& b : g.bonds) hpBefore.push_back(b.hp);
    const ImpactResult far = g.applyImpact(glm::vec3(40.0f, 5.0f, 40.0f), glm::vec3(0.0f, 1.0f, 0.0f), 120.0f);
    bool localOk = far.bondsDamaged == 0 && far.bondsBroken == 0 && far.chunksDetached == 0;
    for (size_t i = 0; i < g.bonds.size(); ++i) {
        if (std::fabs(g.bonds[i].hp - hpBefore[i]) > 1e-5f) localOk = false;
        if (g.bonds[i].seamGap != 0.0f) localOk = false;
    }
    for (const Chunk& c : g.chunks) {
        if (glm::length(c.offset) > 1e-6f) localOk = false;
    }
    ok = ok && localOk;

    // 4. Stage 1 seam ripping: a light local hit cracks seams by 0.5..3 cm only
    // next to the impact and does not detach anything.
    const glm::vec3 topSeam(0.5f, 1.5f, 0.0f);
    const ImpactResult light = g.applyImpact(topSeam, glm::vec3(1.0f, 0.0f, 0.0f), 6.0f);
    bool ripOk = light.bondsDamaged > 0 && light.bondsBroken == 0 && light.chunksDetached == 0;
    float minGap = 1e9f;
    float maxGap = 0.0f;
    for (const Bond& b : g.bonds) {
        if (b.seamGap > 0.0f) {
            minGap = std::min(minGap, b.seamGap);
            maxGap = std::max(maxGap, b.seamGap);
        }
    }
    ripOk = ripOk && maxGap >= kMinSeamGap - 1e-5f && maxGap <= kMaxSeamGap + 1e-5f &&
        minGap >= kMinSeamGap - 1e-5f;
    // Far corner chunk stays exactly at rest.
    ripOk = ripOk && glm::length(g.chunks[8].offset) < 1e-6f;
    ok = ok && ripOk;

    // 5. Stage 2/3: strong local hit at the top breaks local bonds, detaches
    // the unanchored top layer, keeps grounded chunks anchored, and every
    // detachment impulse is directional along hitNormal and clamped.
    const glm::vec3 normal = glm::normalize(glm::vec3(1.0f, 0.2f, 0.0f));
    const ImpactResult heavy = g.applyImpact(glm::vec3(0.5f, 1.5f, 0.5f), normal, 1500.0f);
    bool collapseOk = heavy.bondsBroken > 0 && heavy.chunksDetached > 0;
    int detachedTop = 0;
    int detachedGround = 0;
    bool impulseOk = true;
    for (const Chunk& c : g.chunks) {
        if (c.ground && c.detached) ++detachedGround;
        if (!c.ground && c.detached) ++detachedTop;
        if (c.detached) {
            const float mag = glm::length(c.detachImpulse);
            if (mag > kMaxDetachImpulse + 1e-4f) impulseOk = false;
            if (mag > 1e-5f) {
                const float align = glm::dot(c.detachImpulse / mag, normal);
                if (align < 0.999f) impulseOk = false; // no radial component
            }
        }
    }
    collapseOk = collapseOk && detachedTop == 9 && detachedGround == 0 && impulseOk;
    ok = ok && collapseOk;
    // The detached top chunks are no longer connected to ground.
    int topIndex = -1;
    for (size_t i = 0; i < g.chunks.size(); ++i) {
        if (!g.chunks[i].ground && g.chunks[i].detached) { topIndex = static_cast<int>(i); break; }
    }
    if (topIndex >= 0 && g.connectedToGround(topIndex)) ok = false;
    const bool tabsOk = g.connectedComponentCount() >= 2;

    // 6. Already-free (no ground) graphs never report collapse detachments.
    Graph freeGraph;
    Chunk a;
    a.persistentId = 1;
    a.restCenter = glm::vec3(0.0f);
    a.volume = 1.0f;
    a.mass = 2.0f;
    Chunk b;
    b.persistentId = 2;
    b.restCenter = glm::vec3(1.0f, 0.0f, 0.0f);
    b.volume = 1.0f;
    b.mass = 2.0f;
    freeGraph.chunks = {a, b};
    freeGraph.buildBonds(0.05f, 1.0f);
    const ImpactResult freeHit = freeGraph.applyImpact(glm::vec3(0.5f, 0.0f, 0.0f),
        glm::vec3(1.0f, 0.0f, 0.0f), 500.0f);
    const bool freeOk = freeHit.chunksDetached == 0;
    ok = ok && tabsOk && freeOk;

    // 7. Incremental local cracking: repeated hits at one spot accumulate damage
    // on a single stamp with a stable seed and an eased front; a distant hit
    // creates a second independent stamp instead of growing the first one.
    Graph sg;
    Chunk lone;
    lone.persistentId = 11;
    lone.restCenter = glm::vec3(0.0f);
    lone.volume = 1.0f;
    lone.mass = 2.0f;
    sg.chunks = {lone};
    sg.applyImpact(glm::vec3(1.0f, 2.0f, 3.0f), glm::vec3(1.0f, 0.0f, 0.0f), 60.0f);
    const bool stampFirst = sg.stamps.size() == 1u;
    const float d1 = stampFirst ? sg.stamps.back().damage : 0.0f;
    const uint32_t sd1 = stampFirst ? sg.stamps.back().seed : 0u;
    const bool growStart = stampFirst && sg.stamps.back().growT < 0.01f &&
        Graph::shownDamage(sg.stamps.back()) < 0.01f;
    sg.advanceStamps(10.0f);
    const bool growFull = !sg.stamps.empty() &&
        std::fabs(Graph::shownDamage(sg.stamps.back()) - d1) < 1e-4f;
    sg.applyImpact(glm::vec3(1.05f, 2.02f, 3.0f), glm::vec3(1.0f, 0.0f, 0.0f), 60.0f);
    const bool stampMerged = sg.stamps.size() == 1u;
    const float d2 = stampMerged ? sg.stamps.back().damage : 0.0f;
    const bool stampGrow = stampMerged && sg.stamps.back().seed == sd1 && d2 > d1 + 0.05f &&
        std::fabs(sg.stamps.back().growFrom - d1) < 0.02f && sg.stamps.back().growT < 0.01f;
    sg.advanceStamps(0.11f);
    const float shownMid = sg.stamps.empty() ? 0.0f : Graph::shownDamage(sg.stamps.back());
    const bool gradualOk = shownMid > d1 + 0.01f && shownMid < d2 - 1e-4f;
    sg.applyImpact(glm::vec3(1.0f, 2.0f, 6.2f), glm::vec3(1.0f, 0.0f, 0.0f), 30.0f);
    const bool stampSeparate = sg.stamps.size() == 2u;
    const bool stampOk = stampFirst && growStart && growFull && stampMerged && stampGrow &&
        gradualOk && stampSeparate;
    ok = ok && stampOk;

    std::snprintf(buf, sizeof(buf),
        "[destruction-pure] radius=%d seam=%d bonds=%d local=%d rip=%d collapse=%d "
        "tabs=%d free=%d stamps=%d bonded=%zu damaged=%d/%d broken=%d detached=%d maxGap=%.3f "
        "impulseMax=%.2f -> %s",
        radiusOk ? 1 : 0, seamOk ? 1 : 0, bondsOk ? 1 : 0, localOk ? 1 : 0,
        ripOk ? 1 : 0, collapseOk ? 1 : 0, tabsOk ? 1 : 0, freeOk ? 1 : 0, stampOk ? 1 : 0,
        g.bonds.size(), heavy.bondsDamaged, light.bondsDamaged, heavy.bondsBroken,
        heavy.chunksDetached, static_cast<double>(maxGap),
        static_cast<double>(kMaxDetachImpulse), ok ? "PASS" : "FAIL");
    outReport = buf;
    return ok;
}

} // namespace destruction
