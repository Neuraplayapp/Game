#version 450

layout(set = 0, binding = 0) uniform sampler2D equirectTex;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(push_constant) uniform Push {
    int face;
    int pad0;
    float roughness;
    float outSize;
} pc;

const float PI = 3.14159265359;

vec3 cubeDirection(vec2 uv, int face) {
    const vec2 st = uv * 2.0 - 1.0;
    vec3 dir;
    if (face == 0) dir = vec3(1.0, -st.y, -st.x);       // +X
    else if (face == 1) dir = vec3(-1.0, -st.y, st.x);  // -X
    else if (face == 2) dir = vec3(st.x, 1.0, st.y);    // +Y
    else if (face == 3) dir = vec3(st.x, -1.0, -st.y);  // -Y
    else if (face == 4) dir = vec3(st.x, -st.y, 1.0);   // +Z
    else dir = vec3(-st.x, -st.y, -1.0);                // -Z
    return normalize(dir);
}

vec2 equirectUv(vec3 dir) {
    const float theta = atan(dir.z, dir.x);
    const float phi = asin(clamp(dir.y, -1.0, 1.0));
    return vec2(theta / (2.0 * PI) + 0.5, 0.5 - phi / PI);
}

void main() {
    const vec3 dir = cubeDirection(vUv, pc.face);
    outColor = vec4(texture(equirectTex, equirectUv(dir)).rgb, 1.0);
}
