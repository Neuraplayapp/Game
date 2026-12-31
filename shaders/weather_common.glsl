// Shared procedural weather helpers (clouds, rain ripples). Pure functions with
// explicit parameters so they can be included from any stage.
#ifndef WEATHER_COMMON_GLSL
#define WEATHER_COMMON_GLSL

const float WEATHER_RAIN_MAP_EXTENT = 64.0;

// Integer-mixed lattice hash wrapped into a bounded period. Unlike fract(p*C)
// hashes this never loses precision at large world/cloud-plane coordinates,
// so procedural clouds stay smooth at every elevation and the noise is
// exactly periodic (period 512 cells per axis) with no lattice seams.
float weatherHashCell(vec2 cell) {
    const vec2 w = mod(cell, 512.0);
    uint x = uint(w.x) * 1597334677u;
    uint y = uint(w.y) * 3812015801u;
    uint h = (x ^ y) * 2798796415u;
    h ^= h >> 15u;
    h *= 2246822519u;
    h ^= h >> 13u;
    return float(h & 0x00FFFFFFu) / 16777216.0;
}

float weatherHash21(vec2 p) {
    const vec2 w = mod(p, 512.0);
    const vec2 f = fract(w);
    uint x = uint(floor(w.x)) * 1597334677u;
    uint y = uint(floor(w.y)) * 3812015801u;
    uint h = (x ^ y) * 2798796415u;
    h ^= uint(clamp(f.x * 255.0, 0.0, 255.0)) * 2654435761u;
    h ^= uint(clamp(f.y * 255.0, 0.0, 255.0)) * 2246822519u;
    h ^= h >> 15u;
    h *= 668265263u;
    h ^= h >> 13u;
    return float(h & 0x00FFFFFFu) / 16777216.0;
}

float weatherValueNoise(vec2 p) {
    const vec2 i = floor(p);
    const vec2 f = fract(p);
    // Quintic fade keeps C2 continuity across lattice cells.
    const vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    const float a = weatherHashCell(i);
    const float b = weatherHashCell(i + vec2(1.0, 0.0));
    const float c = weatherHashCell(i + vec2(0.0, 1.0));
    const float d = weatherHashCell(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float weatherFbm(vec2 p) {
    float sum = 0.0;
    float amp = 0.5;
    for (int i = 0; i < 4; ++i) {
        sum += amp * weatherValueNoise(p);
        p = p * 2.03 + vec2(17.1, 9.2);
        amp *= 0.5;
    }
    return sum;
}

float weatherWorley(vec2 p) {
    const vec2 cell = floor(p);
    const vec2 f = fract(p);
    float minDist = 1.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            const vec2 g = vec2(float(x), float(y));
            const vec2 c = cell + g;
            const vec2 o = vec2(weatherHashCell(c), weatherHashCell(c + vec2(37.0, 17.0)));
            minDist = min(minDist, length(g + o - f));
        }
    }
    return clamp(minDist, 0.0, 1.0);
}

// 2D scrolling cloud opacity in [0, 1]. planePos is in world meters on the
// cloud plane; windOffset = windDirXZ * cloudSpeed * time * 12.
float weatherCloudOpacity(vec2 planePos, vec2 windOffset, float coverage, float density) {
    if (coverage <= 0.001 || density <= 0.001) {
        return 0.0;
    }
    const vec2 p = planePos - windOffset;
    const float f = weatherFbm(p * 0.02);
    const float d = weatherFbm(p * 0.06 + vec2(11.3, 4.7));
    const float w = weatherWorley(p * 0.035);
    const float field = f * 0.72 + d * 0.22 + (1.0 - w) * 0.16;
    const float threshold = mix(0.98, 0.20, clamp(coverage, 0.0, 1.0));
    const float c = smoothstep(threshold, threshold + 0.30, field);
    return clamp(c * density, 0.0, 1.0);
}

// Direct-sun transmittance due to the moving cloud layer, projecting the ray
// from worldPos toward the sun onto the cloud plane at cloudHeight.
float weatherSunCloudTransmission(vec3 worldPos, vec3 sunDir, float coverage, float density,
                                  vec2 windOffset, float cloudShadowStrength, float cloudHeight) {
    if (coverage <= 0.001 || density <= 0.001) {
        return 1.0;
    }
    const float t = (cloudHeight - worldPos.y) / max(sunDir.y, 0.06);
    const vec2 planePos = worldPos.xz + sunDir.xz * clamp(t, 0.0, cloudHeight * 4.0);
    return 1.0 - weatherCloudOpacity(planePos, windOffset, coverage, density) *
        clamp(cloudShadowStrength, 0.0, 1.0);
}

// Cloud layer advection offset (matches windDirXZ * cloudSpeed * time).
vec2 weatherCloudWindOffset(vec4 weatherWind, vec4 weatherTime) {
    return weatherWind.xy * weatherWind.w * weatherTime.x * 12.0;
}

// Animated concentric raindrop ripple height field (puddle normal detail).
float weatherRippleHeight(vec2 p, float t) {
    float h = 0.0;
    for (int layer = 0; layer < 2; ++layer) {
        const float scale = (layer == 0) ? 1.8 : 3.4;
        const vec2 q = p * scale;
        const vec2 cell = floor(q);
        const vec2 f = fract(q);
        const float rnd = weatherHash21(cell + float(layer) * 19.7);
        const float phase = fract(t * (1.3 + rnd * 0.9) + rnd * 7.3);
        const vec2 center = vec2(weatherHash21(cell + 3.1), weatherHash21(cell + 9.4));
        const float d = length(f - center);
        const float radius = phase * 0.55;
        const float ring = sin((d - radius) * 38.0) * exp(-abs(d - radius) * 22.0) *
            (1.0 - phase) * smoothstep(0.0, 0.08, phase);
        h += ring;
    }
    return h;
}

vec2 weatherRippleSlope(vec2 p, float t) {
    const float eps = 0.004;
    const float h0 = weatherRippleHeight(p, t);
    const float hx = weatherRippleHeight(p + vec2(eps, 0.0), t);
    const float hz = weatherRippleHeight(p + vec2(0.0, eps), t);
    return vec2(hx - h0, hz - h0) / eps;
}

// Rain splash field on wet surfaces: an expanding impact ring plus a brief
// crown fleck in each ~0.4 m cell. Returns xz = normal slope, z = crown mask
// (brightness), w = ring mask.
vec4 weatherSplash(vec2 p, float t) {
    const float scale = 2.4;
    const vec2 q = p * scale;
    const vec2 cell = floor(q);
    const vec2 f = fract(q);
    const float rnd = weatherHash21(cell + 5.7);
    const float phase = fract(t * (1.9 + rnd * 1.3) + rnd * 9.1);
    const vec2 center = vec2(weatherHash21(cell + 1.7), weatherHash21(cell + 7.9));
    const vec2 d2 = f - center;
    const float d = length(d2);
    const float radius = phase * 0.40;
    const float env = (1.0 - phase) * smoothstep(0.0, 0.07, phase);
    const float ringWave = sin((d - radius) * 34.0) * exp(-abs(d - radius) * 20.0) * env;
    const float crown = exp(-d * d * 90.0) * (1.0 - smoothstep(0.0, 0.35, phase)) *
        smoothstep(0.0, 0.04, phase);
    const float edgeFade = 1.0 - smoothstep(0.30, 0.50, d);
    const vec2 dir = d > 1e-4 ? d2 / d : vec2(0.0);
    return vec4(dir * (ringWave * 30.0 * edgeFade), crown * edgeFade, ringWave * edgeFade);
}

#endif
