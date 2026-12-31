#version 450

#extension GL_EXT_nonuniform_qualifier : enable

layout(set = 0, binding = 0) uniform sampler2D textures[];

struct GpuMaterial {
    vec4 baseColorFactor;
    vec4 emissiveFactor;
    float metallicFactor;
    float roughnessFactor;
    uint baseColorTexture;
    uint metallicRoughnessTexture;
    uint normalTexture;
    uint occlusionTexture;
    uint emissiveTexture;
    uint reserved;
    uint heightTexture;
    uint pad1;
    uint pad2;
    uint pad3;
    uint altBaseColorTexture;
    uint altMetallicRoughnessTexture;
    uint altNormalTexture;
    uint altOcclusionTexture;
    uint altHeightTexture;
    uint alt2BaseColorTexture;
    uint alt2MetallicRoughnessTexture;
    uint alt2NormalTexture;
    uint alt2OcclusionTexture;
    uint alt2HeightTexture;
    uint alt3BaseColorTexture;
    uint alt3MetallicRoughnessTexture;
    uint alt3NormalTexture;
    uint alt3OcclusionTexture;
    uint alt3HeightTexture;
    uint pad4;
};
layout(std430, set = 0, binding = 1) readonly buffer MaterialBuffer { GpuMaterial materials[]; };

layout(set = 0, binding = 2) uniform FrameUBO {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 lightDir;
    vec4 lightColor;
} frame;

layout(push_constant) uniform PushConstants {
    mat4 model;
    uint materialIndex;
} pc;

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vUv;

layout(location = 0) out vec4 outColor;

const float PI = 3.14159265359;

vec3 acesFilm(vec3 x) {
    x *= 0.6;
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

float distributionGGX(float NdotH, float roughness) {
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 1e-7);
}

float geometrySchlickGGX(float NdotX, float roughness) {
    const float r = roughness + 1.0;
    const float k = (r * r) / 8.0;
    return NdotX / max(NdotX * (1.0 - k) + k, 1e-7);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

mat3 cotangentFrame(vec3 N, vec3 p, vec2 uv) {
    const vec3 dp1 = dFdx(p);
    const vec3 dp2 = dFdy(p);
    const vec2 duv1 = dFdx(uv);
    const vec2 duv2 = dFdy(uv);

    const vec3 dp2perp = cross(dp2, N);
    const vec3 dp1perp = cross(N, dp1);
    const vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    const vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;

    const float det = max(dot(T, T), dot(B, B));
    if (det > 1e-12) {
        const float invmax = inversesqrt(det);
        return mat3(T * invmax, B * invmax, N);
    }
    return mat3(1.0);
}

void main() {
    const uint materialIndex = pc.materialIndex;
    const vec4 baseColorFactor = materials[materialIndex].baseColorFactor;
    const vec4 emissiveFactor = materials[materialIndex].emissiveFactor;
    const float metallicFactor = materials[materialIndex].metallicFactor;
    const float roughnessFactor = materials[materialIndex].roughnessFactor;

    const vec4 baseColorSample =
        texture(textures[nonuniformEXT(materials[materialIndex].baseColorTexture)], vUv);
    const vec4 baseColor = baseColorFactor * baseColorSample;

    const vec4 mrSample =
        texture(textures[nonuniformEXT(materials[materialIndex].metallicRoughnessTexture)], vUv);
    const float roughness = clamp((mrSample.g > 1e-4 ? mrSample.g : mrSample.r) * roughnessFactor, 0.04, 1.0);
    const float metallic = clamp(mrSample.b * metallicFactor, 0.0, 1.0);

    const float ao = texture(textures[nonuniformEXT(materials[materialIndex].occlusionTexture)], vUv).r;
    const vec3 emissive =
        emissiveFactor.rgb * texture(textures[nonuniformEXT(materials[materialIndex].emissiveTexture)], vUv).rgb;

    vec3 N = normalize(vNormal);
    const vec3 V = normalize(frame.cameraPos.xyz - vWorldPos);

    if (dot(N, V) < 0.0) {
        N = -N;
    }

    const vec2 nsXy = texture(
        textures[nonuniformEXT(materials[materialIndex].normalTexture)], vUv).xy * 2.0 - 1.0;
    const vec3 normalSample = vec3(nsXy, sqrt(max(0.0, 1.0 - dot(nsXy, nsXy))));
    const mat3 TBN = cotangentFrame(N, vWorldPos, vUv);
    N = normalize(TBN * normalSample);

    const vec3 L = normalize(frame.lightDir.xyz);
    const vec3 H = normalize(V + L);
    const float NdotL = max(dot(N, L), 0.0);
    const float NdotV = max(dot(N, V), 1e-4);
    const float NdotH = max(dot(N, H), 0.0);
    const float VdotH = max(dot(V, H), 0.0);

    const vec3 F0 = mix(vec3(0.04), baseColor.rgb, metallic);
    const float D = distributionGGX(NdotH, roughness);
    const float G = geometrySchlickGGX(NdotV, roughness) * geometrySchlickGGX(NdotL, roughness);
    const vec3 F = fresnelSchlick(VdotH, F0);

    const vec3 specular = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    const vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    const vec3 radiance = frame.lightColor.rgb * frame.lightDir.w;
    const vec3 Lo = (kD * baseColor.rgb / PI + specular) * radiance * NdotL;

    const vec3 ambientLight =
        mix(vec3(0.05, 0.055, 0.06), vec3(0.35, 0.40, 0.48), N.y * 0.5 + 0.5);
    const vec3 Famb = F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(1.0 - NdotV, 5.0);
    const vec3 kDamb = (vec3(1.0) - Famb) * (1.0 - metallic);
    const vec3 ambient = (kDamb * baseColor.rgb * ambientLight +
                          Famb * ambientLight * (1.0 - roughness) * 0.5) * ao;

    const vec3 color = Lo + ambient + emissive;
    outColor = vec4(acesFilm(color), baseColor.a);
}
