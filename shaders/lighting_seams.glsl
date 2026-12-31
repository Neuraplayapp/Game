#ifndef LIGHTING_SEAMS_GLSL
#define LIGHTING_SEAMS_GLSL
// Shared lighting seams used by resolve, SHaRC update and the GI query pass.

#include "weather_common.glsl"

// Ambient sky energy relative to the visible sky. 1.0 = shadows receive the same sky the
// camera sees. (It was 0.55, which removed almost half of the light in every shadow.)
const float SKY_AMBIENT_SCALE = 1.0;
// Luminance cap for photographed-sky GI misses (sun disc / aureole texels).
const float SKY_GI_LUMINANCE_CAP = 6.0;

vec3 evalPhysicalSky(vec3 dir, vec3 sunDir, float discIntensity, float turbidity,
                     float cloudCoverage, float cloudDensity, vec2 windOffset,
                     float cloudShadowStrength, float cloudHeight) {
    const float mu = max(dot(dir, sunDir), 0.0);
    const float y = clamp(dir.y, 0.0, 1.0);
    const float tMix = clamp((turbidity - 1.0) / 4.0, 0.0, 1.0);
    // Blue-grey zenith with depth; warmer scattering low on the horizon.
    const vec3 zenith = mix(vec3(0.09, 0.22, 0.52), vec3(0.32, 0.37, 0.45), tMix * 0.8);
    const vec3 horizonWarm = mix(vec3(0.98, 0.78, 0.52) * 0.85, vec3(0.78, 0.74, 0.70), tMix * 0.6);
    const vec3 horizonCool = mix(horizonWarm, vec3(0.70, 0.74, 0.80), tMix * 0.45);
    const float grad = pow(1.0 - y, 3.2);
    vec3 col = mix(zenith, horizonCool, grad);
    // Warm low-horizon scattering concentrated toward the sun azimuth.
    const float horizonBand = pow(1.0 - y, 6.0);
    col += vec3(1.0, 0.62, 0.32) * horizonBand * (0.10 + 0.35 * pow(mu, 3.0)) * (1.0 - 0.35 * tMix);

    // Time of day: as the sun drops below the horizon the analytic sky blends
    // into a night sky with a hashed star field and a moon opposite the sun.
    const float day = smoothstep(-0.10, 0.12, sunDir.y);
    if (day < 0.999) {
        const vec3 sd = normalize(dir);
        const float night = 1.0 - day;
        vec3 nightCol = mix(vec3(0.004, 0.008, 0.022), vec3(0.012, 0.020, 0.048), y);
        const vec3 q = sd * 180.0;
        const vec3 cell = floor(q);
        const vec3 f = fract(q) - 0.5;
        const float h = weatherHashCell(cell.xy + cell.z * 17.0);
        const float h2 = weatherHashCell(cell.yz + cell.x * 29.0 + vec2(11.0, 7.0));
        const float star = step(0.992, h) * exp(-dot(f, f) * 26.0) * (0.35 + 0.65 * h2);
        nightCol += vec3(0.75, 0.82, 1.0) * star * 2.4 * smoothstep(0.02, 0.25, sd.y);
        const vec3 moonDir = normalize(vec3(-sunDir.x, max(-sunDir.y, 0.18), -sunDir.z));
        const float m = max(dot(sd, moonDir), 0.0);
        nightCol += vec3(0.50, 0.62, 0.85) * (pow(m, 220.0) * 0.45 + pow(m, 24.0) * 0.05);
        nightCol += vec3(0.90, 0.93, 1.0) * smoothstep(0.99965, 0.99985, m) * 1.1 * night;
        col = mix(nightCol, col, day);
    }

    float cloud = 0.0;
    if (cloudCoverage > 0.001 && cloudDensity > 0.001 && dir.y > 0.004) {
        // Smooth projection onto the cloud plane: no max() kink (which caused a
        // hard horizontal seam near dir.y ~ 0.06); clouds fade into the haze
        // band at the horizon instead.
        const float denom = max(dir.y, 0.02);
        const float t = cloudHeight / denom;
        const vec2 planePos = dir.xz * t;
        const float horizonFade = smoothstep(0.004, 0.085, dir.y);
        cloud = weatherCloudOpacity(planePos, windOffset, cloudCoverage, cloudDensity) * horizonFade;
        const vec3 lit = mix(vec3(0.40, 0.43, 0.50), vec3(0.96, 0.95, 0.93),
            0.42 + 0.58 * pow(mu, 2.0)) * mix(0.12, 1.0, day);
        col = mix(col, lit, clamp(cloud * clamp(cloudShadowStrength, 0.0, 1.0), 0.0, 1.0));
    }

    // Circular sun glow + disc around sunDir (smooth, no seams or clipped lobes).
    const float glow = pow(mu, 8.0) * 0.22 + pow(mu, 64.0) * 0.42 + pow(mu, 512.0) * 0.6;
    col += vec3(1.0, 0.72, 0.40) * glow * (1.0 - 0.5 * tMix) * (1.0 - 0.75 * cloud) * day;
    const float disc = smoothstep(0.99975, 0.99990, dot(dir, sunDir));
    col += vec3(1.0, 0.92, 0.78) * disc * discIntensity * day *
        (1.0 - cloud * clamp(cloudShadowStrength, 0.0, 1.0));
    return col;
}

// Ambient sky radiance arriving along dir (sun disc excluded: direct sun is
// evaluated analytically at surfaces).
vec3 evalSkyRadiance(vec3 dir, vec3 sunDir, uint lightingFlags, float turbidity,
                     float cloudCoverage, float cloudDensity, vec2 windOffset,
                     float cloudShadowStrength, float cloudHeight) {
    if ((lightingFlags & 8u) != 0u) {
        return evalPhysicalSky(dir, sunDir, 0.0, turbidity, cloudCoverage, cloudDensity,
            windOffset, cloudShadowStrength, cloudHeight) * SKY_AMBIENT_SCALE;
    }
    const vec3 base = vec3(0.35, 0.42, 0.55);
    return mix(base, base * 0.55, clamp(cloudCoverage * 0.8, 0.0, 1.0));
}

#endif
