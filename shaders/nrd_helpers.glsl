// GLSL equivalents of the NRD v4.18.0 front-end/back-end helpers that our
// shaders need. Mirrors the exact math in NVIDIA-RTX/NRD Shaders/NRD.hlsli
// for the build configuration we use:
//   NRD_NORMAL_ENCODING    = 2 (R10G10B10A2_UNORM)
//   NRD_ROUGHNESS_ENCODING = 1 (LINEAR)
// (NRD.hlsli itself is HLSL and does not compile under glslc, so the small
// subset used here is reproduced verbatim in GLSL.)

const float NRD_FP16_MAX = 65504.0;
const float NRD_PI = 3.14159265358979323846;

// Must match nrd::ReblurHitDistanceParameters defaults (3, 0.1, 20).
const vec3 NRD_HITDIST_PARAMS = vec3(3.0, 0.1, 20.0);

// _NRD_EncodeNormalRoughness101010 + NRD_FrontEnd_PackNormalAndRoughness
vec4 nrdPackNormalAndRoughness(vec3 N, float roughness, float materialID) {
    N = normalize(N);
    N /= abs(N.x) + abs(N.y) + abs(N.z);
    vec3 r;
    r.y = N.y * 0.5 + 0.5;
    r.x = N.x * 0.5 + r.y;
    r.y -= N.x * 0.5;
    const float rough = max(roughness, 1.5 / 512.0);
    const float s = N.z < 0.0 ? -rough : rough;
    r.z = s * 0.5 + 0.5;
    return vec4(r, clamp(materialID / 3.0, 0.0, 1.0));
}

vec3 nrdLinearToYCoCg(vec3 color) {
    const float Y = dot(color, vec3(0.25, 0.5, 0.25));
    const float Co = dot(color, vec3(0.5, 0.0, -0.5));
    const float Cg = dot(color, vec3(-0.25, 0.5, -0.25));
    return vec3(Y, Co, Cg);
}

vec3 nrdYCoCgToLinear(vec3 color) {
    const float t = color.x - color.z;
    return max(vec3(t + color.y, color.x + color.z, t - color.y), vec3(0.0));
}

float nrdSpecMagicCurve(float roughness, float power) {
    float f = 1.0 - exp2(-200.0 * roughness * roughness);
    f *= pow(clamp(roughness, 0.0, 1.0), power);
    return f;
}

float nrdReblurGetNormHitDist(float hitDist, float viewZ, float roughness) {
    const float smc = nrdSpecMagicCurve(roughness, 0.5);
    const float f = (NRD_HITDIST_PARAMS.x + abs(viewZ) * NRD_HITDIST_PARAMS.y) *
                    mix(NRD_HITDIST_PARAMS.z, 1.0, smc);
    return clamp(hitDist / max(f, 1e-6), 0.0, 1.0);
}

vec4 nrdReblurPackRadianceAndNormHitDist(vec3 radiance, float normHitDist, bool sanitize) {
    if (sanitize) {
        radiance = (any(isnan(radiance)) || any(isinf(radiance)))
            ? vec3(0.0) : clamp(radiance, vec3(0.0), vec3(NRD_FP16_MAX));
        normHitDist = (isnan(normHitDist) || isinf(normHitDist))
            ? 0.0 : clamp(normHitDist, 0.0, 1.0);
    }
    return vec4(nrdLinearToYCoCg(radiance), normHitDist);
}

vec4 nrdReblurUnpackRadianceAndNormHitDist(vec4 data) {
    return vec4(nrdYCoCgToLinear(data.rgb), data.w);
}

// _NRD_EnvironmentTerm_Rtg (Ray Tracing Gems, chapter 32 eq. 4). Matrix
// multiplies from the HLSL source are expanded as row dot products because
// GLSL mat constructors are column-major.
vec3 nrdEnvironmentTermRtg(vec3 Rf0, float NoV, float roughness) {
    const float m = clamp(roughness * roughness, 0.0, 1.0);
    const vec4 X = vec4(1.0, NoV, NoV * NoV, NoV * NoV * NoV);
    const vec4 Y = vec4(1.0, m, m * m, m * m * m);

    const vec2 m1x = vec2(
        0.99044 * X.x - 1.28514 * X.y,
        1.29678 * X.x - 0.755907 * X.y);
    const vec3 m2x = vec3(
        1.0 * X.x + 2.92338 * X.y + 59.4188 * X.w,
        20.3225 * X.x - 27.0302 * X.y + 222.592 * X.w,
        121.563 * X.x + 626.13 * X.y + 316.627 * X.w);
    const float bias = dot(m1x, Y.xy) / max(dot(m2x, Y.xyw), 1e-6);

    const vec2 m3x = vec2(
        0.0365463 * X.x + 3.32707 * X.y,
        9.0632 * X.x - 9.04756 * X.y);
    const vec3 m4x = vec3(
        1.0 * X.x + 3.59685 * X.z - 1.36772 * X.w,
        9.04401 * X.x - 16.3174 * X.z + 9.22949 * X.w,
        5.56589 * X.x + 19.7886 * X.z - 20.2123 * X.w);
    const float scale = dot(m3x, Y.xy) / max(dot(m4x, Y.xyw), 1e-6);

    return clamp(Rf0 * scale + bias, vec3(0.0), vec3(1.0));
}

void nrdMaterialFactors(vec3 N, vec3 V, vec3 albedo, vec3 Rf0, float roughness,
                        out vec3 diffFactor, out vec3 specFactor) {
    const float NoV = abs(dot(N, V));
    const vec3 Fenv = nrdEnvironmentTermRtg(Rf0, NoV, roughness);

    diffFactor = clamp((vec3(1.0) - Fenv) * albedo, vec3(0.0), vec3(1.0));
    diffFactor = mix(vec3(0.02), vec3(1.0), diffFactor);

    // Dielectric remodulation: Fenv is the environment BRDF for the surface F0
    // (about 0.04 for stone, soil and wood). Rough dielectrics get only a small
    // fraction of the reflection signal so they never pick up a metallic sheen;
    // glossy / wet surfaces and true metals keep the full fresnel reflection.
    // (A former mix(0.10, 1.0, roughness) term did the opposite of the above: it cut
    // polished metal, wet stone and eyes to ~10-40 % of their reflection.)
    specFactor = Fenv;
    const float dielectric = 1.0 - smoothstep(0.06, 0.25, max(Rf0.r, max(Rf0.g, Rf0.b)));
    specFactor *= mix(vec3(1.0), vec3(1.0) - 0.85 * smoothstep(0.32, 0.68, roughness), vec3(dielectric));
}

float nrdSigmaPackPenumbra(float distanceToOccluder, float tanOfLightAngularRadius) {
    const float penumbraSize = distanceToOccluder * tanOfLightAngularRadius;
    const float penumbraRadius = penumbraSize * 0.5;
    return distanceToOccluder >= NRD_FP16_MAX ? NRD_FP16_MAX : min(penumbraRadius, 32768.0);
}

float nrdSigmaUnpackShadow(float shadow) {
    return shadow * shadow;
}
