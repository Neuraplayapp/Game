// Banner cloth sway, shared by the visibility vertex shader and the resolve pass so
// both reconstruct the SAME triangle. CPU mirror: traversal::clothSwayOffset.
#ifndef CLOTH_SWAY_GLSL
#define CLOTH_SWAY_GLSL

const uint CLOTH_SWAY_MATERIAL = 24u;

vec3 clothSwayWorldOffset(vec3 localPos, vec4 wind, float t) {
    const float along = clamp((1.17 - localPos.y) / 1.55, 0.0, 1.0);
    const float ax = abs(localPos.x);
    const float across = clamp((ax - 0.035) / 0.085, 0.0, 1.0);
    const float weight = along * across * (3.0 - 2.0 * across);
    const float w = clamp(wind.z, 0.0, 12.0);
    const float sway = sin(t * (2.2 + w * 0.25) + localPos.y * 2.6 + localPos.x * 1.1) * 0.5 +
        sin(t * 4.3 + localPos.y * 5.0) * 0.2;
    const float amp = (0.06 + 0.035 * w) * weight * weight;
    return vec3(wind.x * sway * amp, -abs(sway) * amp * 0.25, wind.y * sway * amp);
}

#endif
