// Wind sway for foliage-card assets (trees, ferns, grass), shared by the
// visibility vertex shader and the resolve pass so both reconstruct the same
// displaced triangle. Sway is anchored at the instance origin and grows with
// height above it, so plant bases stay planted while crowns move.
#ifndef FOLIAGE_SWAY_GLSL
#define FOLIAGE_SWAY_GLSL

vec3 foliageSwayWorldOffset(vec3 worldPos, vec3 origin, vec4 wind, float t) {
    const float h = max(worldPos.y - origin.y, 0.0);
    const float heightMask = smoothstep(0.08, 0.75, h);
    const float windSpeed = clamp(wind.z, 0.0, 12.0);
    const float phase = dot(worldPos.xz, vec2(0.37, 0.29)) + worldPos.y * 0.42;
    const float s1 = sin(t * (1.5 + windSpeed * 0.17) + phase);
    const float s2 = sin(t * (3.4 + windSpeed * 0.29) + phase * 1.63 + 1.1);
    const float sway = s1 * 0.7 + s2 * 0.3;
    const float flutter = s2 * 0.35;
    const float amp = (0.0035 + 0.0030 * windSpeed) * clamp(h, 0.0, 8.0) * heightMask;
    vec2 wd = wind.xy;
    const float wl = length(wd);
    wd = wl > 1e-4 ? wd / wl : vec2(1.0, 0.0);
    const vec3 along = vec3(wd.x, 0.0, wd.y);
    const vec3 across = vec3(-wd.y, 0.0, wd.x);
    return along * (sway * amp) + across * (flutter * amp * 0.35) +
        vec3(0.0, -abs(sway) * amp * 0.10, 0.0);
}

#endif
