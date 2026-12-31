#version 460

layout(local_size_x = 16, local_size_y = 16) in;

layout(set = 1, binding = 12) uniform sampler2D hdrTex;
layout(set = 1, binding = 26) uniform sampler2D viewZTex;
layout(set = 1, binding = 19) buffer HistogramBuffer { uint bins[256]; } histogram;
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

shared uint localBins[256];

void main() {
    const int tid = int(gl_LocalInvocationIndex);
    localBins[tid] = 0u;
    barrier();
    const ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size = textureSize(hdrTex, 0);
    if (pixel.x < size.x && pixel.y < size.y) {
        const vec3 color = texelFetch(hdrTex, pixel, 0).rgb;
        const float luminance = max(dot(color, vec3(0.2126, 0.7152, 0.0722)), 1e-6);
        const float range = max(optics.histMaxLog - optics.histMinLog, 0.001);
        const float t = clamp((log2(luminance) - optics.histMinLog) / range, 0.0, 0.9999);
        const int bin = int(t * 255.0);
        // Workgroup-local histogram first (avoids 2M contended global atomics).
        // Meter mostly on the scene: a bright sky filling half the frame must not push
        // the ground, trees and buildings down into black.
        const vec2 uv = (vec2(pixel) + 0.5) / vec2(size);
        const bool skyPixel = textureLod(viewZTex, uv, 0.0).r > 1e5;
        atomicAdd(localBins[bin], skyPixel ? 1u : 4u);
    }
    barrier();
    const uint count = localBins[tid];
    if (count > 0u) {
        atomicAdd(histogram.bins[tid], count);
    }
}
