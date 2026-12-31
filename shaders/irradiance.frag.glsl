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

void main() {
    const vec3 N = cubeDirection(vUv, pc.face);
    const vec3 up = abs(N.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    const vec3 right = normalize(cross(up, N));
    const vec3 tangentUp = cross(N, right);

    const float sampleDelta = 0.075;
    vec3 irradiance = vec3(0.0);
    float sampleCount = 0.0;
    for (float phi = 0.0; phi < 2.0 * PI; phi += sampleDelta) {
        for (float theta = 0.0; theta < 0.5 * PI; theta += sampleDelta) {
            const vec3 tangentSample = vec3(sin(theta) * cos(phi), sin(theta) * sin(phi), cos(theta));
            const vec3 sampleDir = tangentSample.x * right + tangentSample.y * tangentUp + tangentSample.z * N;
            irradiance += texture(envCube, sampleDir).rgb * cos(theta) * sin(theta);
            sampleCount += 1.0;
        }
    }
    irradiance = PI * irradiance / max(sampleCount, 1.0);
    outColor = vec4(irradiance, 1.0);
}
