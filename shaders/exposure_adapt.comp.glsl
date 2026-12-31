#version 460

layout(local_size_x = 1, local_size_y = 1) in;

layout(set = 1, binding = 19) readonly buffer HistogramBuffer { uint bins[256]; } histogram;
layout(set = 1, binding = 20) buffer ExposureBuffer {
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
    vec2 pad;
} optics;

layout(push_constant) uniform Push {
    float deltaTime;
    float pad0;
    float pad1;
    float pad2;
} pc;

void main() {
    const float range = max(optics.histMaxLog - optics.histMinLog, 0.001);
    float totalWeight = 0.0;
    for (int i = 1; i < 256; ++i) {
        totalWeight += float(histogram.bins[i]);
    }
    // Percentile trim: ignore darkest 10% (shadowed corners / black pixels)
    // and brightest 5% (sun disc / sky) when computing average luminance.
    const float lowCut = totalWeight * 0.10;
    const float highCut = totalWeight * 0.95;
    float midWeight = 0.0;
    float logSum = 0.0;
    float cumBefore = 0.0;
    for (int i = 1; i < 256; ++i) {
        const float count = float(histogram.bins[i]);
        if (count <= 0.0) {
            continue;
        }
        const float cumAfter = cumBefore + count;
        const float lo = max(cumBefore, lowCut);
        const float hi = min(cumAfter, highCut);
        if (hi > lo) {
            const float t = (float(i) + 0.5) / 256.0;
            const float logLuminance = optics.histMinLog + t * range;
            const float w = hi - lo;
            logSum += logLuminance * w;
            midWeight += w;
        }
        cumBefore = cumAfter;
    }
    const float avgLog = (midWeight > 0.0) ? (logSum / midWeight) : log2(0.5);
    const float avgLuminance = exp2(avgLog);
    exposureState.avgLuminance = avgLuminance;

    const float dt = max(pc.deltaTime, 0.0001);
    exposureState.time += dt;

    if ((optics.flags & 1u) != 0u) {
        float target = optics.exposureKey / max(avgLuminance, 1e-4) * optics.exposureBias;
        target = clamp(target, 0.05, 50.0);
        // Snap to the target on the very first frame so captures are exposed
        // immediately instead of ramping from the hardcoded initial value.
        const bool firstFrame = exposureState.time <= dt * 1.0001;
        if (firstFrame) {
            exposureState.exposure = target;
        } else {
            const float speed = (target > exposureState.exposure) ? optics.adaptDarkSpeed
                                                                  : optics.adaptBrightSpeed;
            const float factor = clamp(1.0 - exp(-max(speed, 0.0) * dt), 0.0, 1.0);
            exposureState.exposure = mix(exposureState.exposure, target, factor);
        }
    } else {
        exposureState.exposure = max(optics.exposureBias, 0.001);
    }
}
