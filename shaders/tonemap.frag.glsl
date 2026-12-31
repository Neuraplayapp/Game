#version 460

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
    vec4 skyTint;
    vec4 paintParams;
    vec4 screenOutput;
} frame;

layout(set = 1, binding = 10) uniform sampler2D depthTex;
layout(set = 1, binding = 12) uniform sampler2D hdrTex;
layout(set = 1, binding = 25) uniform sampler2D motionVectorsTex;
layout(set = 1, binding = 26) uniform sampler2D viewZTex;
layout(set = 1, binding = 27) uniform sampler2D normalRoughnessTex;
layout(set = 1, binding = 30) uniform sampler2D taaTex;
layout(set = 1, binding = 32) uniform sampler2D albedoMetalTex;
layout(set = 1, binding = 50) uniform sampler2D rainHdrTex;
layout(set = 1, binding = 51) uniform sampler3D lut3DTex;
layout(set = 1, binding = 73) uniform sampler2D bloomTex;
layout(set = 1, binding = 22) readonly buffer LightingBuffer {
    float sunDirectionX;
    float sunDirectionY;
    float sunDirectionZ;
    float sunIntensity;
    float sunColorR;
    float sunColorG;
    float sunColorB;
    float sunAngularRadius;
    float iblIntensity;
    float skyRotation;
    float giIntensity;
    float rtMaxDistance;
    int giSamplesPerPixel;
    uint flags;
    float temporalHistoryWeight;
    float debugView;
    float skyBlend;
    float skySunDirX;
    float skySunDirY;
    float skySunDirZ;
    float foliageTranslucency;
    float fabricSheen;
    float giShadowSampleCount;
    float skyMultiScatter;
    float skyDiscIntensity;
    float denoiserBlend;
} lighting;
layout(set = 1, binding = 20) readonly buffer ExposureBuffer {
    float exposure;
    float avgLuminance;
    float time;
    float pad0;
} exposureState;
layout(set = 1, binding = 21) readonly buffer OpticsBuffer {
    float exposureKey;
    float adaptBrightSpeed;
    float adaptDarkSpeed;
    float exposureBias;
    float distortionK1;
    float distortionK2;
    float chromaticAberration;
    float motionBlurStrength;
    float grainStrength;
    float vignetteStrength;
    float histMinLog;
    float histMaxLog;
    int motionBlurSamples;
    uint flags;
    float pad0;
    float pad1;
    float bloomStrength;
    float gradeGainR;
    float gradeGainG;
    float gradeGainB;
    float gradeSaturation;
    float gradeContrast;
    float gradeLift;
    float gradePad;
} optics;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

const float PI = 3.14159265359;
const uint kFlagAutoExposure = 1u << 0u;
const uint kFlagAgx = 1u << 1u;
const uint kFlagMotionBlur = 1u << 2u;
const uint kFlagDistortion = 1u << 3u;
const uint kFlagChromatic = 1u << 4u;
const uint kFlagGrain = 1u << 5u;
const uint kFlagVignette = 1u << 6u;
const uint kFlagDof = 1u << 11u;
const uint kFlagPhotoMode = 1u << 12u;
const uint kFlagGradeShift = 13u;
const uint kFlagBloom = 1u << 16u;
const uint kFlagGrade = 1u << 17u;

vec3 acesFilm(vec3 x) {
    x *= 0.6;
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

vec3 agxContrastApprox(vec3 x) {
    const vec3 x2 = x * x;
    const vec3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x +
           0.4298 * x2 + 0.1191 * x - 0.00232;
}

vec3 agxTonemap(vec3 val) {
    const mat3 agxMat = mat3(
        0.842479062253094, 0.0423282422610123, 0.0423756549057051,
        0.0784335999999992, 0.878468636469772, 0.0784336,
        0.0792237451477643, 0.0791661274605434, 0.879142973793104);
    const mat3 agxMatInv = mat3(
        1.19687900512017, -0.0528968517574562, -0.0529716355144438,
        -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
        -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    const float minEv = -12.47393;
    const float maxEv = 4.026069;
    val = max(val, vec3(1e-10));
    val = agxMat * val;
    val = clamp(log2(val), minEv, maxEv);
    val = (val - minEv) / (maxEv - minEv);
    val = agxContrastApprox(val);
    val = agxMatInv * val;
    return pow(max(val, vec3(0.0)), vec3(2.2));
}

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec3 sampleFinalHdr(vec2 uv, bool useTaa) {
    // The post-particle copy (rain, dust) always feeds rainHdrTex now.
    return texture(rainHdrTex, uv).rgb;
}

float lensHash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

vec2 mapOpticsPos(vec2 uv, float aspect) {
    const vec2 p0 = (uv * 2.0 - 1.0) * vec2(aspect, 1.0);
    const float r2Max = 1.0 + aspect * aspect;
    const float cornerDistort = 1.0 + optics.distortionK1 * r2Max +
        optics.distortionK2 * r2Max * r2Max;
    const float maxDistR2 = r2Max * cornerDistort * cornerDistort;
    const float caScale = ((optics.flags & kFlagChromatic) != 0u)
        ? (1.0 + max(optics.chromaticAberration, 0.0) * maxDistR2) : 1.0;
    const float cornerScale = max(((optics.flags & kFlagDistortion) != 0u) ? cornerDistort : 1.0, 1.0) *
        max(caScale, 1.0);
    vec2 p = p0;
    if ((optics.flags & kFlagDistortion) != 0u) {
        const float r2 = dot(p0, p0);
        p = p0 * (1.0 + optics.distortionK1 * r2 + optics.distortionK2 * r2 * r2);
    }
    return p / cornerScale;
}

vec2 mapOpticsUv(vec2 uv, float aspect) {
    if ((optics.flags & (kFlagDistortion | kFlagChromatic)) == 0u) {
        return clamp(uv, vec2(0.0), vec2(1.0));
    }
    const vec2 p = mapOpticsPos(uv, aspect);
    return clamp(vec2(p.x / aspect, p.y) * 0.5 + 0.5, vec2(0.0), vec2(1.0));
}

vec2 stretchDropCoord(vec2 dp, vec2 velDir, float sqrtStretch) {
    const float along = dot(dp, velDir);
    const vec2 perp = dp - velDir * along;
    // Area-preserving elongation along velDir (identity when sqrtStretch == 1.0).
    return velDir * (along / sqrtStretch) + perp * sqrtStretch;
}

void evalMicroBeadSheet(vec2 p, vec2 shakeOffset, float microSlide,
                        float sheetFreq, float sheetDrainY, float seedOff,
                        float rMin, float rMax, float normalW,
                        float beadSupply, vec2 shakeVel, float shakeStretch,
                        inout vec2 normalSum, inout float dropMask, inout float rimSum) {
    const float sheetShiftY = shakeOffset.y * microSlide + sheetDrainY;
    const vec2 g = vec2(p.x - shakeOffset.x * microSlide, p.y - sheetShiftY) * sheetFreq;
    const vec2 cell = floor(g);
    const vec2 cellH = mod(cell, 1024.0);
    const vec2 f = fract(g);

    const float presence = clamp(beadSupply * 0.95, 0.0, 1.0);
    const float beadLife = smoothstep(0.0, 0.12,
        lensHash21(cellH + seedOff + 5.1) - (1.0 - presence * 0.90));
    if (beadLife <= 0.001) {
        return;
    }

    const vec2 center = vec2(0.24 + 0.52 * lensHash21(cellH + seedOff + 7.7),
        0.24 + 0.52 * lensHash21(cellH + seedOff + 9.4));

    // Suppress new beads entering from above the top edge while draining downward.
    const float beadOriginY = (cell.y + center.y) / sheetFreq + shakeOffset.y * microSlide;
    if (sheetDrainY > 0.001 && beadOriginY < -0.50 - 0.5 / sheetFreq) {
        return;
    }

    const float radius = mix(rMin, rMax, lensHash21(cellH + seedOff + 11.3));
    vec2 dp = (f - center) / max(radius, 1e-3);

    // Combine mouse shake velocity with gentle downward stretch once draining starts.
    const float drainElong = smoothstep(0.0, 0.15, sheetDrainY) * 0.45;
    const vec2 effVel = shakeVel + vec2(0.0, drainElong);
    const float effLen = length(effVel);
    const vec2 effDir = (effLen > 1e-4) ? (effVel / effLen) : vec2(0.0, 1.0);
    // Cap at 1.45 so max bead radius (0.18 * sqrt(1.45) = 0.217) stays inside [0.24..0.76].
    const float microSqrtStretch = sqrt(min(1.0 + effLen * shakeStretch, 1.45));
    dp = stretchDropCoord(dp, effDir, microSqrtStretch);

    const float r2 = dot(dp, dp);
    if (r2 < 1.0) {
        const float h = sqrt(max(1.0 - r2, 0.0));
        const float cover = smoothstep(0.0, 0.15, 1.0 - r2) * beadLife;
        normalSum += dp * h * normalW * cover;
        dropMask = max(dropMask, cover * 0.85);
        rimSum = max(rimSum, smoothstep(0.55, 0.93, sqrt(r2)) * cover * 0.6);
    }
}

vec3 applyLensDrops(vec2 uv, float aspect, bool useTaa, vec3 baseHdr) {
    const float effectiveStrength = frame.lensParams0.x;
    const float lensScale = max(frame.lensParams0.y, 0.05);
    const float refraction = max(frame.lensParams0.w, 0.0);
    const float blurStrength = clamp(frame.lensParams1.x, 0.0, 1.0);
    const float wetness = clamp(frame.lensParams1.y, 0.0, 1.0);
    const float beadSupply = clamp(frame.lensParams1.w, 0.0, 1.0);

    const vec2 shakeVel = frame.lensParams2.xy;
    const vec2 shakeOffset = frame.lensParams2.zw;
    const float shakeLean = max(frame.lensParams3.x, 0.0);
    const float shakeStretch = max(frame.lensParams3.y, 0.0);
    const float maxLeanCol = clamp(frame.lensParams3.z, 0.0, 0.35);
    const float microSlide = clamp(frame.lensParams3.w, 0.0, 1.5);

    const float dropClock = frame.lensParams4.x;
    const float winMin = frame.lensParams4.y;
    const float winMax = frame.lensParams4.z;
    const float drainY = max(frame.lensParams4.w, 0.0);

    const vec2 aspectVec = vec2(max(aspect, 0.01), 1.0);
    const vec2 p = (uv - 0.5) * aspectVec;
    const float presence = clamp(beadSupply * 0.95, 0.0, 1.0);

    const float velLen = length(shakeVel);
    const vec2 velDir = (velLen > 1e-4) ? (shakeVel / velLen) : vec2(0.0, 1.0);
    const float sqrtStretch = sqrt(1.0 + min(velLen * shakeStretch, 1.25));

    vec2 normalSum = vec2(0.0);
    float dropMask = 0.0;
    float rimSum = 0.0;
    float wipeMask = 0.0;

    // Layer 1: gravity-driven tracks in X-only columns (no Y row clipping).
    // Active tracks finish exiting off the bottom; wrapped cycles stay suppressed when drying.
    {
        const float freqX = 7.0 * lensScale;
        const float gx = (p.x - shakeOffset.x) * freqX;
        const float baseCol = floor(gx);
        const float headLeanCol = clamp(shakeVel.x * freqX * shakeLean, -maxLeanCol, maxLeanCol);
        const float headLeadY = clamp(shakeVel.y * shakeLean, -0.18, 0.18);

        // Evaluate 3 neighbor columns so cx spans [0, 1] + wobble + lean + stretched radius safely.
        for (int c = -1; c <= 1; ++c) {
            const float col = baseCol + float(c);
            const float colH = mod(col, 1024.0);
            const float fx = gx - col;

            // Time-invariant per-column schedule (dropClock already includes lensSpeed & drainSpeed).
            const float periodSeed = lensHash21(vec2(colH, 15.7));
            const float startSeed = lensHash21(vec2(colH, 19.1));
            const float period = mix(5.0, 7.0, periodSeed);
            const float tRaw = startSeed + dropClock / period;
            const float cycleIdx = mod(floor(tRaw), 1024.0);
            const float phase = fract(tRaw);
            const float age = phase * period;

            // Gate tracks to cycles born inside the active rain window [winMin, winMax).
            if (age < winMin || age >= winMax) {
                continue;
            }

            // Re-seed every cycle; smooth fade instead of binary step().
            const float cSeed = lensHash21(vec2(colH, cycleIdx + 3.1));
            const float trackLife = smoothstep(0.0, 0.15,
                lensHash21(vec2(cSeed * 43.1, 7.9)) - (1.0 - presence * 0.85));
            if (trackLife <= 0.001) {
                continue;
            }

            const float sizeSeed = lensHash21(vec2(cSeed * 37.3, 11.3));
            const float hyRatio = 1.10 + 0.35 * lensHash21(vec2(cSeed * 53.7, 23.3));
            const float cx = lensHash21(vec2(cSeed * 29.1, 29.9));
            const float startY = -0.44 + 0.55 * lensHash21(vec2(cSeed * 61.9, 31.3));
            const float wobblePh = lensHash21(vec2(cSeed * 71.3, 37.7)) * 6.2831853;
            const float wobbleFreq = 9.0 + 7.0 * lensHash21(vec2(cSeed * 83.1, 39.1));
            const float wobbleAmp = 0.055; // column units (independent of lensScale)

            // Grow (0.00..0.15) -> Slide off bottom (0.15..0.72) -> Trail fade/reset (0.72..1.00).
            const float growP = clamp(phase / 0.15, 0.0, 1.0);
            const float slideP = clamp((phase - 0.15) / 0.57, 0.0, 1.0);
            const float slideEase = slideP * (0.45 + 0.55 * slideP);
            const float sizeFactor = smoothstep(0.0, 1.0, growP) * (1.0 - 0.25 * slideP);

            const float hxCol = 0.09 + 0.09 * sizeSeed;
            const float hx = hxCol / freqX;
            const float hy = hx * hyRatio;
            const float endY = 0.5 + hy + 0.02; // exits cleanly past bottom edge
            const float leadFade = 1.0 - smoothstep(0.88, 1.0, slideP);
            const float cy = mix(startY, endY, slideEase) + headLeadY * leadFade;
            const float hxEff = max(hx * sizeFactor, 1e-4);
            const float hyEff = max(hy * sizeFactor, 1e-4);

            // Head drop locked to y-wobble curve, leaning and stretching with mouse velocity.
            const float headCx = cx + wobbleAmp * sin(cy * wobbleFreq + wobblePh) +
                headLeanCol * leadFade;
            vec2 dp = vec2((fx - headCx) / (hxEff * freqX), (p.y - cy) / hyEff);
            dp = stretchDropCoord(dp, velDir, sqrtStretch);
            const float r2 = dot(dp, dp);
            if (slideP < 1.0 && sizeFactor > 0.001 && r2 < 1.0) {
                const float h = sqrt(max(1.0 - r2, 0.0));
                const float cover = smoothstep(0.0, 0.10, 1.0 - r2) * trackLife;
                normalSum += dp * h * 0.95 * cover;
                dropMask = max(dropMask, cover);
                rimSum = max(rimSum, smoothstep(0.60, 0.95, sqrt(r2)) * cover);
            }

            // Residue beads + soft-ended wiped film along the passed path.
            if (slideP > 0.001 && p.y >= startY - hy * 0.35 && p.y <= cy + hyEff * 0.15) {
                const float spanY = max(cy - startY, 0.05);
                const float spacing = max(hy * 2.2, 0.045);
                const float yi = floor((p.y - startY) / spacing);
                const float beadKeep = lensHash21(vec2(cSeed * 97.3 + 4.1, yi + 13.7));
                if (yi >= 0.0 && beadKeep > 0.20) {
                    const float beadYHash = lensHash21(vec2(cSeed * 89.1 + 11.3, yi + 41.7));
                    const float beadColW = hxCol * (0.18 + 0.32 * lensHash21(vec2(cSeed * 73.9 + 19.7, yi + 53.1)));
                    const float beadH = beadColW / freqX;
                    const float beadVRad = max(beadH * 1.25, 1e-4);
                    // Keep entire bead strictly inside [yi, yi + 1] so large beads never slice.
                    const float vPad = clamp(beadVRad / spacing, 0.0, 0.45);
                    const float beadCenterY = startY + (yi + mix(vPad, 1.0 - vPad, beadYHash)) * spacing;
                    const float passed = cy - hyEff * 0.45 - beadCenterY;
                    if (beadCenterY > startY && passed > 0.0) {
                        const float beadFade = 1.0 - smoothstep(0.70, 0.96, phase);
                        const float appear = smoothstep(0.0, max(beadVRad * 2.5, 0.015), passed);
                        const float beadT = clamp((beadCenterY - startY) / spanY, 0.0, 1.0);
                        const float beadXJ = lensHash21(vec2(cSeed * 67.3 + 23.1, yi + 59.3));
                        const float beadX = cx + wobbleAmp * sin(beadCenterY * wobbleFreq + wobblePh) +
                            headLeanCol * leadFade * beadT + (beadXJ - 0.5) * (hxCol * 0.75);
                        const vec2 bdp = vec2((fx - beadX) / max(beadColW, 1e-4),
                            (p.y - beadCenterY) / beadVRad);
                        const float br2 = dot(bdp, bdp);
                        if (br2 < 1.0) {
                            const float bh = sqrt(max(1.0 - br2, 0.0));
                            const float bcover = smoothstep(0.0, 0.15, 1.0 - br2) *
                                beadFade * appear * trackLife;
                            normalSum += bdp * bh * 0.45 * bcover;
                            dropMask = max(dropMask, bcover * 0.55);
                            rimSum = max(rimSum, smoothstep(0.60, 0.95, sqrt(br2)) * bcover * 0.45);
                        }
                    }
                }

                const float filmT = clamp((p.y - startY) / spanY, 0.0, 1.0);
                const float filmCx = cx + wobbleAmp * sin(p.y * wobbleFreq + wobblePh) +
                    headLeanCol * leadFade * filmT;
                const float filmX = (fx - filmCx) / max(hxCol * 0.65, 1e-4);
                const float filmFade = 1.0 - smoothstep(0.72, 0.97, phase);
                if (abs(filmX) < 1.0 && filmFade > 0.001) {
                    const float filmTop = smoothstep(startY - hy * 0.35, startY + hy * 0.15, p.y);
                    const float filmBot = 1.0 - smoothstep(cy - hyEff * 0.30, cy + hyEff * 0.15, p.y);
                    const float film = (1.0 - filmX * filmX) * filmTop * filmBot * filmFade * trackLife;
                    wipeMask = max(wipeMask, film * 0.7);
                    normalSum += vec2(filmX * 0.05, 0.0) * film * 0.35;
                }
            }
        }
    }

    // Layer 2: two staggered micro-bead sheets that shift on shake and drain off at different speeds.
    evalMicroBeadSheet(p, shakeOffset, microSlide, 22.0 * lensScale, drainY * 1.25,
                       0.0, 0.06, 0.18, 0.58, beadSupply, shakeVel, shakeStretch,
                       normalSum, dropMask, rimSum);
    evalMicroBeadSheet(p, shakeOffset, microSlide, 34.0 * lensScale, drainY * 0.72,
                       19.3, 0.045, 0.135, 0.42, beadSupply, shakeVel, shakeStretch,
                       normalSum, dropMask, rimSum);

    // Clamp combined normals where neighbors or layers overlap.
    const float nLen = length(normalSum);
    if (nLen > 1.0) {
        normalSum /= nLen;
    }

    const float condensation = clamp(1.0 - dropMask - wipeMask, 0.0, 1.0);
    // Blur clears smoothly with wetness while remaining drops stay crisp as they slide off.
    const float blurAmount = blurStrength * effectiveStrength * wetness * condensation;
    vec3 base = baseHdr;
    if (blurAmount > 0.001) {
        const vec2 blurStep = vec2(1.6 / max(frame.screenOutput.x, 1.0),
            1.6 / max(frame.screenOutput.y, 1.0)) * (0.5 + blurStrength);
        const vec3 blurHdr = 0.40 * baseHdr +
            0.15 * sampleFinalHdr(mapOpticsUv(uv + vec2(blurStep.x, 0.0), aspect), useTaa) +
            0.15 * sampleFinalHdr(mapOpticsUv(uv - vec2(blurStep.x, 0.0), aspect), useTaa) +
            0.15 * sampleFinalHdr(mapOpticsUv(uv + vec2(0.0, blurStep.y), aspect), useTaa) +
            0.15 * sampleFinalHdr(mapOpticsUv(uv - vec2(0.0, blurStep.y), aspect), useTaa);
        base = mix(baseHdr, blurHdr, clamp(blurAmount, 0.0, 1.0));
    }

    // Negative offset gives convex water-drop magnification/inversion.
    const vec2 refractUv = clamp(uv - (normalSum / aspectVec) * refraction * effectiveStrength,
        vec2(0.0), vec2(1.0));
    const vec3 refracted = sampleFinalHdr(mapOpticsUv(refractUv, aspect), useTaa);
    const float dropBlend = clamp(dropMask * effectiveStrength * 2.2, 0.0, 1.0);
    vec3 col = mix(base, refracted, dropBlend);
    col += refracted * (0.16 * rimSum * dropBlend);
    col *= 1.0 - 0.08 * rimSum * dropBlend;
    col += base * (0.05 * rimSum * effectiveStrength);
    return max(col, vec3(0.0));
}

float photoCocPixels(float viewZ, float focus, float fstop, float resY) {
    const float z = max(viewZ, 0.05);
    const float coc = abs(z - focus) / z * (focus * 4.0 / max(fstop, 0.7));
    return clamp(coc * (resY / 1080.0), 0.0, 28.0);
}

vec3 applyPhotoDof(vec2 uv, float aspect, float resY, bool useTaa, vec3 sharp) {
    const float focus = max(optics.pad0, 0.1);
    const float fstop = max(optics.pad1, 0.7);
    const float centerZ = texture(viewZTex, uv).r;
    const float centerCoc = photoCocPixels(centerZ, focus, fstop, resY);
    if (centerCoc < 0.35) {
        return sharp;
    }
    const int kTaps = 28;
    const float golden = 2.39996323;
    vec3 acc = vec3(0.0);
    float wsum = 0.0;
    for (int i = 0; i < kTaps; ++i) {
        const float t = sqrt((float(i) + 0.5) / float(kTaps));
        const float a = float(i) * golden;
        const float rPx = t * centerCoc;
        const vec2 off = vec2(cos(a) / aspect, sin(a)) * (rPx / resY);
        const vec2 suv = clamp(uv + off, vec2(0.0), vec2(1.0));
        const float tapZ = texture(viewZTex, suv).r;
        const float tapCoc = photoCocPixels(tapZ, focus, fstop, resY);
        float w = 1.0;
        if (tapZ < centerZ && tapCoc < rPx * 0.5) {
            w = 0.15;
        }
        acc += sampleFinalHdr(suv, useTaa) * w;
        wsum += w;
    }
    const vec3 blurred = acc / max(wsum, 1e-4);
    return mix(sharp, blurred, smoothstep(0.35, 1.5, centerCoc));
}

vec3 applyPhotoGrade(vec3 color, uint grade) {
    const vec3 luma = vec3(0.2126, 0.7152, 0.0722);
    if (grade == 1u) {
        vec3 c = color * vec3(1.08, 1.01, 0.90);
        c = pow(max(c, vec3(0.0)), vec3(0.96, 1.0, 1.04));
        return mix(vec3(dot(c, luma)), c, 1.08);
    }
    if (grade == 2u) {
        vec3 c = color * vec3(0.92, 0.99, 1.10);
        c = pow(max(c, vec3(0.0)), vec3(1.04, 1.0, 0.96));
        return mix(vec3(dot(c, luma)), c, 0.92);
    }
    if (grade == 3u) {
        vec3 s = smoothstep(vec3(0.0), vec3(1.0), color);
        vec3 c = mix(color, s, 0.45);
        c = c * vec3(1.06, 1.00, 0.93) + vec3(0.012, 0.006, 0.018) * (1.0 - c);
        return mix(vec3(dot(c, luma)), c, 1.05);
    }
    if (grade == 4u) {
        float l = dot(color, luma);
        l = l * 0.4 + smoothstep(0.0, 1.0, l) * 0.6;
        return vec3(l) * vec3(0.98, 1.0, 1.03);
    }
    return color;
}

vec3 sampleScene(vec2 uv, float aspect, bool useTaa) {
    const vec2 p = mapOpticsPos(uv, aspect);
    const vec2 uvBase = clamp(vec2(p.x / aspect, p.y) * 0.5 + 0.5, vec2(0.0), vec2(1.0));
    if ((optics.flags & kFlagChromatic) != 0u) {
        const float r2 = dot(p, p);
        const float ca = optics.chromaticAberration * r2;
        const vec2 pR = p * (1.0 + ca);
        const vec2 pB = p * (1.0 - ca);
        const vec2 uvR = clamp(vec2(pR.x / aspect, pR.y) * 0.5 + 0.5, vec2(0.0), vec2(1.0));
        const vec2 uvB = clamp(vec2(pB.x / aspect, pB.y) * 0.5 + 0.5, vec2(0.0), vec2(1.0));
        return vec3(texture(rainHdrTex, uvR).r, texture(rainHdrTex, uvBase).g,
            texture(rainHdrTex, uvB).b);
    }
    return texture(rainHdrTex, uvBase).rgb;
}

void main() {
    const vec2 resolution = frame.screenOutput.xy;
    const float aspect = resolution.x / max(resolution.y, 1.0);
    const vec2 uv = gl_FragCoord.xy / resolution;

    // Reflections-only debug view (optics flag bit 7): composite output holds
    // the denoised specular GI contribution; display it exposure-normalised.
    if ((optics.flags & (1u << 7u)) != 0u) {
        const vec3 refl = texture(hdrTex, uv).rgb;
        const float dbgExposure = max(exposureState.exposure, 0.01);
        outColor = vec4(clamp(1.0 - exp(-max(refl, vec3(0.0)) * dbgExposure * 2.0),
            vec3(0.0), vec3(1.0)), 1.0);
        return;
    }

    // Bounce-only debug view (E22, optics flag bit 18): composite output holds
    // only the diffuse GI contribution; display it exposure-normalised.
    if ((optics.flags & (1u << 18u)) != 0u) {
        const vec3 bounce = texture(hdrTex, uv).rgb;
        const float dbgExposure = max(exposureState.exposure, 0.01);
        outColor = vec4(clamp(1.0 - exp(-max(bounce, vec3(0.0)) * dbgExposure * 2.0),
            vec3(0.0), vec3(1.0)), 1.0);
        return;
    }

    // Texture density debug view (E22, optics flag bit 19): resolve writes the
    // false-colour texels-per-metre map into the HDR target; show it as-is.
    if ((optics.flags & (1u << 19u)) != 0u) {
        outColor = vec4(clamp(texture(hdrTex, uv).rgb, vec3(0.0), vec3(1.0)), 1.0);
        return;
    }

    // Debug visualization modes (bits 8-10 of optics.flags):
    // 1 = motion vectors, 2 = linear view depth, 3 = normal + roughness,
    // 4 = SHaRC occupancy, 5 = SHaRC resolved radiance.
    // Bypasses exposure, tonemap and all lens/motion optics.
    const uint debugView = (optics.flags >> 8u) & 7u;
    if (debugView != 0u) {
        vec3 dbg = vec3(0.0);
        if (debugView == 4u || debugView == 5u) {
            dbg = texture(hdrTex, uv).rgb;
            outColor = vec4(dbg, 1.0);
            return;
        }
        if (debugView == 6u) {
            // False-colour exposure: shaded linear scene mapped by stops.
            const vec3 sceneHdr = sampleFinalHdr(uv, true) * exposureState.exposure;
            const float lum = max(dot(sceneHdr, vec3(0.2126, 0.7152, 0.0722)), 1e-5);
            const float stops = log2(lum);
            vec3 c;
            if (stops < -5.0) c = vec3(0.05, 0.10, 0.65);
            else if (stops < -3.0) c = mix(vec3(0.05, 0.10, 0.65), vec3(0.0, 0.60, 0.85), (stops + 5.0) * 0.5);
            else if (stops < -1.5) c = mix(vec3(0.0, 0.60, 0.85), vec3(0.05, 0.75, 0.25), (stops + 3.0) / 1.5);
            else if (stops < -0.3) c = mix(vec3(0.05, 0.75, 0.25), vec3(0.95, 0.90, 0.10), (stops + 1.5) / 1.2);
            else if (stops < 1.0) c = mix(vec3(0.95, 0.90, 0.10), vec3(0.95, 0.25, 0.05), (stops + 0.3) / 1.3);
            else if (stops < 2.5) c = mix(vec3(0.95, 0.25, 0.05), vec3(1.0, 0.95, 0.95), (stops - 1.0) / 1.5);
            else c = vec3(1.0);
            outColor = vec4(c, 1.0);
            return;
        }
        if (debugView == 7u) {
            const vec4 am = texture(albedoMetalTex, uv);
            dbg = mix(am.rgb, vec3(1.0, 0.18, 0.72), clamp(am.a, 0.0, 1.0));
            outColor = vec4(dbg, 1.0);
            return;
        }
        if (debugView == 1u) {
            const vec2 mv = texture(motionVectorsTex, uv).xy;
            dbg = vec3(clamp(0.5 + mv.x * 30.0, 0.0, 1.0),
                       clamp(0.5 + mv.y * 30.0, 0.0, 1.0), 0.5);
        } else if (debugView == 2u) {
            const float z = texture(viewZTex, uv).r;
            const float nearZ = max(frame.screen.z, 1e-4);
            const float farZ = max(frame.screen.w, nearZ + 1e-3);
            const float t = clamp(log2(max(z, nearZ) / nearZ) /
                max(log2(farZ / nearZ), 1e-3), 0.0, 1.0);
            dbg = vec3(1.0 - t);
        } else {
            const vec4 nr = texture(normalRoughnessTex, uv);
            dbg = nr.xyz * 0.5 + 0.5;
        }
        outColor = vec4(dbg, 1.0);
        return;
    }

    vec2 velocity = vec2(0.0);
    if ((optics.flags & kFlagMotionBlur) != 0u) {
        const float depth = texelFetch(depthTex, ivec2(gl_FragCoord.xy), 0).x;
        const vec2 ndc = uv * 2.0 - 1.0;
        const vec4 worldClip = frame.invViewProj * vec4(ndc, depth, 1.0);
        const vec3 world = worldClip.xyz / worldClip.w;
        const vec4 prevClip = frame.prevViewProj * vec4(world, 1.0);
        if (prevClip.w > 1e-4) {
            const vec2 prevUv = (prevClip.xy / prevClip.w) * 0.5 + 0.5;
            vec2 velocityPixels = (uv - prevUv) * resolution;
            const float lengthPixels = length(velocityPixels);
            if (lengthPixels > 48.0) {
                velocityPixels *= 48.0 / lengthPixels;
            }
            velocity = velocityPixels / resolution * optics.motionBlurStrength;
        }
    }

    const int sampleCount = ((optics.flags & kFlagMotionBlur) != 0u)
        ? clamp(optics.motionBlurSamples, 1, 16)
        : 1;
    vec3 hdr = vec3(0.0);
    for (int i = 0; i < 16; ++i) {
        if (i >= sampleCount) {
            break;
        }
        const float t = (sampleCount > 1) ? float(i) / float(sampleCount - 1) : 0.0;
        hdr += sampleScene(uv - velocity * t, aspect, (lighting.flags & 32u) != 0u);
    }
    hdr /= float(sampleCount);
    if ((optics.flags & kFlagDof) != 0u) {
        hdr = applyPhotoDof(uv, aspect, resolution.y, (lighting.flags & 32u) != 0u, hdr);
    }
    if ((optics.flags & kFlagBloom) != 0u && optics.bloomStrength > 0.0) {
        // Energy-conserving bloom: a small share of the full HDR image spread
        // by the quarter-res gaussian chain, added before lens and exposure.
        hdr += texture(bloomTex, uv).rgb * optics.bloomStrength;
    }
    const bool lensActive = frame.lensParams1.z > 0.5 && frame.lensParams0.x > 0.001;
    if (lensActive) {
        hdr = applyLensDrops(uv, aspect, (lighting.flags & 32u) != 0u, hdr);
    }
    hdr *= max(exposureState.exposure, 0.0001);
    const bool gradeActive = (optics.flags & kFlagGrade) != 0u;
    const vec3 gradeGain = vec3(optics.gradeGainR, optics.gradeGainG, optics.gradeGainB);
    if (gradeActive) {
        hdr *= gradeGain;
    }

    vec3 color;
    if ((optics.flags & kFlagAgx) != 0u) {
        color = agxTonemap(hdr);
    } else {
        color = acesFilm(hdr);
    }
    if (gradeActive) {
        const float gradeLum = clamp(dot(color, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
        color = mix(vec3(gradeLum), color, max(optics.gradeSaturation, 0.0));
        color = max((color - 0.18) * max(optics.gradeContrast, 0.0) + 0.18, vec3(0.0));
        color += (gradeGain - vec3(1.0)) * max(optics.gradeLift, 0.0) * (1.0 - gradeLum);
    }

    // Optional 32^3 3D LUT grade applied after AgX (display space).
    const float lutStrength = clamp(frame.weatherFog.w, 0.0, 1.0);
    if (lutStrength > 0.001) {
        const vec3 lutColor = texture(lut3DTex, clamp(color, vec3(0.0), vec3(1.0))).rgb;
        color = mix(color, lutColor, lutStrength);
    }

    // No black-point subtraction here: `color` is linear and the swapchain is sRGB, so
    // the former 0.012 cut mapped everything below sRGB 28/255 to pure black (trunks,
    // house walls, undergrowth). The AgX toe already reaches zero by itself.
    const uint photoGrade = (optics.flags >> kFlagGradeShift) & 7u;
    if ((optics.flags & kFlagPhotoMode) != 0u && photoGrade != 0u) {
        color = clamp(applyPhotoGrade(color, photoGrade), vec3(0.0), vec3(1.0));
    }

    if ((optics.flags & kFlagVignette) != 0u) {
        vec2 q = uv * 2.0 - 1.0;
        q.x *= aspect;
        const float r2 = dot(q, q);
        const float vignette = 1.0 - optics.vignetteStrength * smoothstep(0.2, 1.5, r2);
        color *= clamp(vignette, 0.0, 1.0);
    }

    if ((optics.flags & kFlagGrain) != 0u) {
        const float noise = hash12(gl_FragCoord.xy +
            vec2(exposureState.time * 137.0, exposureState.time * 73.0)) - 0.5;
        color += noise * optics.grainStrength;
    }

    outColor = vec4(clamp(color, vec3(0.0), vec3(1.0)), 1.0);
}
