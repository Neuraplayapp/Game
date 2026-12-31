// Slice 5: GPU point lights (set 1, binding 54).
// Buffer layout: vec4 header + up to 64 GpuPointLight records.
//   header.x = active light count
//   header.y = 1 when ray-query shadow rays are enabled
//   header.z/w reserved
// Each light: posRadius (xyz world position, w radius),
//             colorIntensity (rgb linear color, w intensity),
//             params (reserved).
// Include after the TLAS and LightingBuffer declarations and rt_alpha.glsl.

struct GpuPointLight {
    vec4 posRadius;
    vec4 colorIntensity;
    vec4 dirCone; // xyz direction (spot), w = cos outer cone
    vec4 params;  // x = cos inner cone, y = type (0 point, 1 spot, 2 fire), w = cast shadow
};

layout(std430, set = 1, binding = 54) readonly buffer PointLightBuffer {
    vec4 header;
    GpuPointLight lights[];
} pointLights;

#include "ies_lookup.glsl"

float plDistributionGGX(float NdotH, float roughness) {
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / max(3.14159265 * d * d, 1e-5);
}

float plGeometrySchlickGGX(float NdotX, float roughness) {
    const float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    return NdotX / max(NdotX * (1.0 - k) + k, 1e-5);
}

vec3 plFresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 evalLocalLights(vec3 worldPos, vec3 N, vec3 V, vec3 albedo, float roughness, float metallic,
                     bool traceShadowRays) {
    const int count = clamp(int(pointLights.header.x + 0.5), 0, 64);
    if (count <= 0) {
        return vec3(0.0);
    }
    const bool castShadows = traceShadowRays && pointLights.header.y > 0.5;
    const float r = clamp(roughness, 0.045, 1.0);
    const vec3 F0 = mix(vec3(0.04), albedo, metallic);
    const float NdotV = max(dot(N, V), 1e-4);
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 64; ++i) {
        if (i >= count) {
            break;
        }
        const vec3 lp = pointLights.lights[i].posRadius.xyz;
        const float radius = max(pointLights.lights[i].posRadius.w, 0.01);
        const vec3 toL = lp - worldPos;
        const float dist2 = dot(toL, toL);
        if (dist2 >= radius * radius) {
            continue;
        }
        const float dist = sqrt(dist2);
        const vec3 L = toL / max(dist, 1e-4);
        const float NdotL = max(dot(N, L), 0.0);
        if (NdotL <= 0.001) {
            continue;
        }
        const float lightType = pointLights.lights[i].params.y;
        float coneFactor = 1.0;
        if (lightType > 0.5 && lightType < 1.5) {
            // Spot: smooth falloff between inner and outer cone angles.
            const float cosOuter = pointLights.lights[i].dirCone.w;
            const float cosInner = pointLights.lights[i].params.x;
            const float cd = dot(-L, normalize(pointLights.lights[i].dirCone.xyz));
            coneFactor = smoothstep(cosOuter, cosInner, cd);
            if (coneFactor <= 0.001) {
                continue;
            }
        }
        float vis = 1.0;
        const bool lightShadows = pointLights.lights[i].params.w > 0.5;
        if (castShadows && lightShadows) {
            rayQueryEXT rq;
            rayQueryInitializeEXT(rq, tlas,
                gl_RayFlagsTerminateOnFirstHitEXT,
                RT_MASK_ALL, worldPos + N * 0.03, 0.03, L, max(dist - 0.08, 0.03));
            RT_TRAVERSE(rq, worldPos + N * 0.03, L);
            if (rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
                vis = 0.0;
            }
        }
        if (vis <= 0.0) {
            continue;
        }
        // IES photometric web: params.z holds a 1-based profile index (0 = none);
        // the luminaire axis is dirCone.xyz (spot direction, down for point/fire).
        float iesFactor = 1.0;
        const int iesIndex = int(pointLights.lights[i].params.z + 0.5);
        if (iesIndex > 0) {
            iesFactor = iesLookup(iesIndex, -L, pointLights.lights[i].dirCone.xyz);
            if (iesFactor <= 0.001) {
                continue;
            }
        }
        const float nd = clamp(1.0 - pow(dist / radius, 4.0), 0.0, 1.0);
        const float atten = nd * nd / max(dist2, 0.60);
        const vec3 radiance = pointLights.lights[i].colorIntensity.rgb *
            (pointLights.lights[i].colorIntensity.w * atten * vis * coneFactor * iesFactor);
        const vec3 H = normalize(V + L);
        const float NdotH = max(dot(N, H), 0.0);
        const float VdotH = max(dot(V, H), 0.0);
        const float D = plDistributionGGX(NdotH, r);
        const float G = plGeometrySchlickGGX(NdotV, r) * plGeometrySchlickGGX(NdotL, r);
        const vec3 F = plFresnelSchlick(VdotH, F0);
        const vec3 spec = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
        const vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
        sum += (kD * albedo / 3.14159265 + spec) * radiance * NdotL;
    }
    return sum;
}
