#version 460

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;

layout(set = 0, binding = 2) uniform FrameUBO {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 lightDir;
    vec4 lightColor;
    vec4 frustumPlanes[6];
    vec4 screen;
    mat4 invViewProj;
    mat4 prevViewProj;
    mat4 viewProjUnjittered;
    mat4 prevViewProjUnjittered;
    mat4 view;
    mat4 prevView;
    vec4 jitterPixels;
    vec4 weatherTime;
    vec4 weatherWind;
    vec4 weatherSky;
    vec4 weatherFog;
    vec4 weatherExtra;
    vec4 weatherExtra2;
    vec4 pomParams0;
    vec4 pomParams1;
    vec4 pomParams2;
    vec4 weatherExtra3;
    vec4 weatherExtra4;
    vec4 weatherExtra5;
    vec4 lensParams0;
    vec4 lensParams1;
    vec4 lensParams2;
    vec4 lensParams3;
    vec4 lensParams4;
    vec4 terrainParams0;
    vec4 slice5Params0;
    vec4 slice5Params1;
    vec4 slice5Params2;
} frame;

layout(push_constant) uniform PushConstants {
    mat4 model;
    uint materialIndex;
    float swing;   // 0..1 swing progress (reserved for shading accents)
    float skin;
} pc;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec2 vUv;

void main() {
    const vec4 world = pc.model * vec4(inPosition, 1.0);
    vWorldPos = world.xyz;
    vNormal = mat3(pc.model) * inNormal;
    vUv = inUv;
    // Hands are drawn into the linear HDR scene before tonemap so exposure,
    // AgX grading, bloom and lens effects treat them like the rest of the world.
    // A dedicated projection narrows the field of view and its own cleared depth
    // buffer compresses depth into 0.02..2.5 m so hands never clip into walls.
    const float viewDepth = max(-(frame.view * world).z, 1e-3);
    gl_Position = frame.viewProjUnjittered * world;
    gl_Position.xy *= 1.12;
    const float nearZ = 0.02;
    const float farZ = 2.5;
    const float ndc = (farZ + nearZ) / (farZ - nearZ) -
        2.0 * farZ * nearZ / ((farZ - nearZ) * viewDepth);
    gl_Position.z = ndc * gl_Position.w;
}
