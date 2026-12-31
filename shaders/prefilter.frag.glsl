#version 450

layout(set = 0, binding = 1) uniform samplerCube envCube;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(push_constant) uniform Push {
    int face;
    int pad0;
    float roughness;
    float outSize;
} pc;

const float PI = 3.14159265359;
const uint SAMPLE_COUNT = 96u;

vec3 cubeDirection(vec2 uv, int face) {
    const vec2 st = uv * 2.0 - 1.0;
    vec3 dir;
    if (face == 0) dir = vec3(1.0, -st.y, -st.x);
    else if (face == 1) dir = vec3(-1.0, -st.y, st.x);
    else if (face == 2) dir = vec3(st.x, 1.0, st.y);
    else if (face == 3) dir = vec3(st.x, -1.0, -st.y);
    else if (face == 4) dir = vec3(st.x, -st.y, 1.0);
    else dir = vec3(-st.x, -st.y, -1.0);
    return normalize(dir);
}

float radicalInverseVdC(uint bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10;
}

vec2 hammersley(uint i, uint count) {
    return vec2(float(i) / float(count), radicalInverseVdC(i));
}

vec3 importanceSampleGGX(vec2 xi, vec3 N, float roughness) {
    const float a = roughness * roughness;
    const float phi = 2.0 * PI * xi.x;
    const float cosTheta = sqrt((1.0 - xi.y) / (1.0 + (a * a - 1.0) * xi.y));
    const float sinTheta = sqrt(max(1.0 - cosTheta * cosTheta, 0.0));
    const vec3 H = vec3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
    const vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    const vec3 tangent = normalize(cross(up, N));
    const vec3 bitangent = cross(N, tangent);
    return normalize(tangent * H.x + bitangent * H.y + N * H.z);
}

void main() {
    const vec3 N = cubeDirection(vUv, pc.face);
    if (pc.roughness < 0.001) {
        outColor = vec4(textureLod(envCube, N, 0.0).rgb, 1.0);
        return;
    }
    const vec3 R = N;
    const vec3 V = R;
    vec3 prefiltered = vec3(0.0);
    float totalWeight = 0.0;
    for (uint i = 0u; i < SAMPLE_COUNT; ++i) {
        const vec2 xi = hammersley(i, SAMPLE_COUNT);
        const vec3 H = importanceSampleGGX(xi, N, pc.roughness);
        const vec3 L = normalize(2.0 * dot(V, H) * H - V);
        const float NdotL = max(dot(N, L), 0.0);
        if (NdotL > 0.0) {
            prefiltered += texture(envCube, L).rgb * NdotL;
            totalWeight += NdotL;
        }
    }
    outColor = vec4(prefiltered / max(totalWeight, 1e-4), 1.0);
}
