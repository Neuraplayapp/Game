// Localized Crack -> Detach -> Collapse surface tearing helpers.
// All masks are strictly clamped to distance(worldPos, hitPos) < radius so a
// local impact never bleeds cracks across the rest of a building.
//
// Fracture growth is incremental: each stamp accumulates damage on repeated
// nearby hits and keeps its seed, so the same few fracture lines lengthen and
// widen, small forks appear, and only near failure does a jagged pit break
// through instead of stamping a full radial web on the first hit.

float ldHash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float ldNoise(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    const float n000 = ldHash31(i);
    const float n100 = ldHash31(i + vec3(1.0, 0.0, 0.0));
    const float n010 = ldHash31(i + vec3(0.0, 1.0, 0.0));
    const float n110 = ldHash31(i + vec3(1.0, 1.0, 0.0));
    const float n001 = ldHash31(i + vec3(0.0, 0.0, 1.0));
    const float n101 = ldHash31(i + vec3(1.0, 0.0, 1.0));
    const float n011 = ldHash31(i + vec3(0.0, 1.0, 1.0));
    const float n111 = ldHash31(i + vec3(1.0, 1.0, 1.0));
    const float nx00 = mix(n000, n100, f.x);
    const float nx10 = mix(n010, n110, f.x);
    const float nx01 = mix(n001, n101, f.x);
    const float nx11 = mix(n011, n111, f.x);
    return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

struct LocalCrack {
    float shade; // 0..1 dark fissure line / chipped edge shading
    float open;  // 0..1 broken-out pit or open fissure (discarded above 0.5)
    float rim;   // 0..1 chipped band around the torn edge
};

float ldSegDist(vec2 p, vec2 a, vec2 b) {
    const vec2 pa = p - a;
    const vec2 ba = b - a;
    const float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
    return length(pa - ba * h);
}

// Crack propagation front as a fraction of the stamp radius: a small star at
// the first hit that reaches the full radius only at damage 1.
float ldCrackFront(float damage) {
    return 0.10 + 0.90 * pow(clamp(damage, 0.0, 1.0), 1.25);
}

LocalCrack localCrackField(vec3 worldPos, vec3 hitPos, vec3 hitNormal,
                           float radius, float damage, float seed) {
    LocalCrack c;
    c.shade = 0.0;
    c.open = 0.0;
    c.rim = 0.0;
    if (damage <= 0.005 || radius <= 0.001) return c;
    const vec3 d = worldPos - hitPos;
    const float dist = length(d);
    if (dist >= radius) return c; // hard local clamp: never bleeds across the mesh
    const float dm = clamp(damage, 0.0, 1.0);

    // Tangent frame from the stored impact normal: the fractures lie in the
    // surface plane through the hit point.
    vec3 n = hitNormal;
    const float nl = length(n);
    if (nl > 0.25) n /= nl; else n = vec3(0.0, 1.0, 0.0);
    const vec3 up = abs(n.y) < 0.85 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    const vec3 T = normalize(cross(up, n));
    const vec3 B = cross(n, T);
    const vec2 p = vec2(dot(d, T), dot(d, B)) / radius; // normalised surface coords

    // Two octaves of domain warp knuckle the straight rays into jagged,
    // stair-stepped fracture paths.
    const float sd = seed * 47.0;
    const vec2 w1 = vec2(
        ldNoise(vec3(p * 3.6 + vec2(sd * 0.7, 4.3), sd)),
        ldNoise(vec3(p * 3.6 + vec2(11.9, sd * 1.3), sd + 5.0)));
    const vec2 w2 = vec2(
        ldNoise(vec3(p * 10.5 + vec2(3.1, sd * 1.7), sd + 11.0)),
        ldNoise(vec3(p * 10.5 + vec2(sd * 2.1, 17.7), sd + 23.0)));
    const vec2 q = p + (w1 * 2.0 - 1.0) * 0.068 + (w2 * 2.0 - 1.0) * 0.017;

    // Primary fractures: a few irregular rays from the impact point whose reach
    // is driven by the growing front, so every hit extends them outward.
    const float front = ldCrackFront(dm);
    const float a0 = fract(seed * 7.13 + 0.21) * 6.2831853;
    float angs[4];
    float lens[4];
    angs[0] = a0;
    angs[1] = a0 + 1.05 + (fract(seed * 11.7 + 0.31) - 0.5) * 0.9;
    angs[2] = a0 - 1.25 - (fract(seed * 7.9 + 0.73) - 0.5) * 0.9;
    angs[3] = a0 + 3.14159 + (fract(seed * 17.3 + 0.11) - 0.5) * 1.1;
    lens[0] = 1.00;
    lens[1] = 0.70 + 0.22 * fract(seed * 23.1 + 0.4);
    lens[2] = 0.78 + 0.20 * fract(seed * 29.7 + 0.6);
    lens[3] = 0.48 + 0.22 * fract(seed * 31.3 + 0.8);

    // Hairline on the first hit, widening into chipped fissures near failure.
    const float wBase = 0.0085 + 0.022 * dm; // normalised half-width
    float shade = 0.0;
    float openCrack = 0.0;
    float rim = 0.0;
    float minCrack = 1e3;
    for (int i = 0; i < 4; ++i) {
        const float a = angs[i];
        const vec2 u = vec2(cos(a), sin(a));
        const vec2 v = vec2(-u.y, u.x);
        const float reach = front * lens[i];
        const float hsh = fract(seed * (37.0 + float(i) * 13.0) + float(i) * 0.61);
        const float start = 0.012 + 0.040 * hsh;
        if (reach <= start + 0.015) continue;
        const float drift = (fract(seed * (43.0 + float(i) * 7.0)) - 0.5) * 0.45;
        const vec2 A = u * start;
        const vec2 Bp = u * reach + v * drift * (reach - start);
        const float sd2 = ldSegDist(q, A, Bp);
        minCrack = min(minCrack, sd2);
        const vec2 ba = Bp - A;
        const float tAlong = clamp(dot(q - A, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
        // Widest at the impact, tapering to a hairline at the growing tip.
        const float taper = mix(0.45, 1.0, smoothstep(1.0, 0.10, tAlong));
        const float w = wBase * taper * (0.72 + 0.28 * lens[i]);
        shade = max(shade, smoothstep(w, w * 0.22, sd2));
        rim = max(rim, smoothstep(w * 1.95, w * 0.95, sd2) * (1.0 - smoothstep(w * 0.95, w * 0.55, sd2)));
        // Narrow open fissure on the thick part of a failing crack.
        const float g = smoothstep(0.55, 0.95, dm);
        if (g > 0.001) {
            const float wg = w * 0.50 * g * (1.0 - smoothstep(0.30, 0.75, tAlong));
            openCrack = max(openCrack, smoothstep(wg, wg * 0.2, sd2));
        }
    }
    // Forks branching off the two strongest fractures, lengthening with the front.
    for (int i = 0; i < 2; ++i) {
        const float a = (i == 0) ? angs[0] : angs[2];
        const float reach = front * ((i == 0) ? lens[0] : lens[2]);
        if (reach < 0.20) continue;
        const vec2 u = vec2(cos(a), sin(a));
        const float forkT = 0.34 + 0.20 * fract(seed * (53.0 + float(i) * 9.0));
        const float forkLen = reach * (0.32 + 0.18 * fract(seed * (61.0 + float(i) * 5.0)));
        const float sgn = (i == 0) ? 1.0 : -1.0;
        const float ba = a + sgn * (0.55 + 0.35 * fract(seed * 67.0 + float(i) * 0.7));
        const vec2 A = u * (reach * forkT);
        const vec2 Bp = A + vec2(cos(ba), sin(ba)) * forkLen;
        const float sd2 = ldSegDist(q, A, Bp);
        minCrack = min(minCrack, sd2);
        const float w = wBase * 0.72;
        shade = max(shade, smoothstep(w, w * 0.25, sd2));
        rim = max(rim, smoothstep(w * 1.9, w * 0.9, sd2) * (1.0 - smoothstep(w * 0.9, w * 0.5, sd2)));
        const float g = smoothstep(0.62, 0.98, dm);
        if (g > 0.001) {
            const float wg = w * 0.40 * g;
            openCrack = max(openCrack, smoothstep(wg, wg * 0.2, sd2) * g);
        }
    }

    // Broken-out pit: opens past ~42% damage with jagged torn edges.
    float pit = 0.0;
    const float pitGate = smoothstep(0.42, 1.0, dm);
    const float pitR = pitGate * (0.045 + 0.23 * dm);
    if (pitR > 0.004) {
        const vec2 pdir = p / max(length(p), 1e-4);
        const float lobes = ldNoise(vec3(pdir * 2.6, seed * 23.0));
        const float chips = ldNoise(vec3(p * 7.0 + vec2(seed * 13.0, 5.0), seed * 41.0));
        const float pb = pitR * (0.52 + 0.35 * lobes + 0.75 * chips);
        const float pr = length(q);
        pit = 1.0 - smoothstep(pb * 0.78, pb, pr);
        rim = max(rim, smoothstep(pb * 1.16, pb * 0.86, pr) * (1.0 - smoothstep(pb * 0.86, pb * 0.64, pr)));
        // Tear notches: fractures entering the pit flare open near its rim.
        const float nearRim = 1.0 - smoothstep(pb * 1.0, pb * 2.1, pr);
        const float tear = nearRim * smoothstep(wBase * 0.85, wBase * 0.25, minCrack) *
            smoothstep(0.58, 0.95, dm);
        openCrack = max(openCrack, tear);
    }

    const float edge = 1.0 - smoothstep(0.90, 1.0, dist / radius);
    c.shade = clamp(max(shade, rim * 0.35), 0.0, 1.0) * edge;
    c.open = clamp(max(pit, openCrack) * edge, 0.0, 1.0);
    c.rim = clamp(rim, 0.0, 1.0) * edge;
    return c;
}

float localCrackShade(vec3 worldPos, vec3 hitPos, vec3 hitNormal, float radius,
                      float damage, float seed) {
    if (damage <= 0.005 || radius <= 0.001) return 0.0;
    if (distance(worldPos, hitPos) >= radius) return 0.0;
    return localCrackField(worldPos, hitPos, hitNormal, radius, damage, seed).shade;
}

float localCrackRim(vec3 worldPos, vec3 hitPos, vec3 hitNormal, float radius,
                    float damage, float seed) {
    if (damage <= 0.005 || radius <= 0.001) return 0.0;
    if (distance(worldPos, hitPos) >= radius) return 0.0;
    return localCrackField(worldPos, hitPos, hitNormal, radius, damage, seed).rim;
}

bool localCrackedAt(vec3 worldPos, vec3 hitPos, vec3 hitNormal, float radius,
                    float damage, float seed) {
    // Pit and open fissure only form past ~50% local damage: cheap early-out
    // for shadow/GI rays on lightly cracked structures.
    if (damage < 0.50 || radius <= 0.001) return false;
    if (distance(worldPos, hitPos) >= radius) return false;
    return localCrackField(worldPos, hitPos, hitNormal, radius, damage, seed).open > 0.5;
}
