#version 460

layout(local_size_x = 16, local_size_y = 16) in;

layout(set = 1, binding = 12) uniform sampler2D hdrTex;
layout(set = 1, binding = 25) uniform sampler2D motionVectorsTex;
layout(set = 1, binding = 26) uniform sampler2D viewZTex;
layout(set = 1, binding = 28) uniform sampler2D historyTex;
layout(set = 1, binding = 29, rgba16f) uniform writeonly image2D taaOut;

layout(push_constant) uniform Push {
    float blend;   // new-frame weight (>= 0.10, so history weight <= 0.90)
    float reset;   // 1 on first frame / history invalidation
    float gamma;   // YCoCg variance clip sigma multiplier (1.0 - 1.25)
} pc;

// Temporal AA: unjittered UV motion vectors, 3x3 neighborhood YCoCg variance
// clipping, closest-depth velocity dilation, sharp (Catmull-Rom) history, and
// fast-rotation history shortening (history weight never exceeds 0.90).
vec3 toYCoCg(vec3 c) {
    return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b,
                0.5 * c.r - 0.5 * c.b,
                -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}
vec3 fromYCoCg(vec3 c) {
    return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}


// 5-tap Catmull-Rom history fetch: bilinear history blurs a little more every frame.
vec3 sampleHistory(vec2 uv, vec2 size) {
    const vec2 pos = uv * size;
    const vec2 c = floor(pos - 0.5) + 0.5;
    const vec2 f = pos - c;
    const vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    const vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    const vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    const vec2 w3 = f * f * (-0.5 + 0.5 * f);
    const vec2 w12 = w1 + w2;
    const vec2 t0 = (c - 1.0) / size;
    const vec2 t12 = (c + w2 / w12) / size;
    const vec2 t3 = (c + 2.0) / size;
    vec3 sum = textureLod(historyTex, vec2(t12.x, t0.y), 0.0).rgb * (w12.x * w0.y) +
        textureLod(historyTex, vec2(t0.x, t12.y), 0.0).rgb * (w0.x * w12.y) +
        textureLod(historyTex, vec2(t12.x, t12.y), 0.0).rgb * (w12.x * w12.y) +
        textureLod(historyTex, vec2(t3.x, t12.y), 0.0).rgb * (w3.x * w12.y) +
        textureLod(historyTex, vec2(t12.x, t3.y), 0.0).rgb * (w12.x * w3.y);
    const float wsum = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return max(sum / wsum, vec3(0.0));
}

float lumaWeight(vec3 c) {
    return 1.0 / (1.0 + dot(c, vec3(0.2126, 0.7152, 0.0722)));
}

// Previous-frame linear depth is packed into the unused history alpha channel
// (log2 encoding keeps ~1% relative precision from 4 mm to 64 km).
float encodeDepth(float z) {
    if (z >= 1e5) return 1.0;
    return clamp((log2(max(z, 0.004)) + 8.0) / 24.0, 0.0, 0.999);
}
float decodeDepth(float e) {
    return exp2(clamp(e, 0.0, 0.999) * 24.0 - 8.0);
}

void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size = imageSize(taaOut);
    if (p.x >= size.x || p.y >= size.y) {
        return;
    }
    const vec3 curr = texelFetch(hdrTex, p, 0).rgb;

    // One 3x3 pass: variance statistics plus the closest surface, whose motion vector is
    // used so silhouettes move with the foreground object.
    vec3 sum = vec3(0.0);
    vec3 sumSq = vec3(0.0);
    vec3 mn = vec3(1e30);
    vec3 mx = vec3(-1e30);
    float closestZ = 1e30;
    ivec2 closestP = p;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const ivec2 q = clamp(p + ivec2(dx, dy), ivec2(0), size - 1);
            const vec3 c = toYCoCg(texelFetch(hdrTex, q, 0).rgb);
            sum += c;
            sumSq += c * c;
            mn = min(mn, c);
            mx = max(mx, c);
            const float z = texelFetch(viewZTex, q, 0).r;
            if (z < closestZ) {
                closestZ = z;
                closestP = q;
            }
        }
    }

    const vec2 uv = (vec2(p) + 0.5) / vec2(size);
    const vec2 mv = texelFetch(motionVectorsTex, closestP, 0).xy;
    const vec2 prevUv = uv + mv;
    bool reject = pc.reset > 0.5 ||
        any(lessThan(prevUv, vec2(0.0))) || any(greaterThan(prevUv, vec2(1.0)));
    if (!reject) {
        // Real depth disocclusion test against the previous frame's stored viewZ.
        const float currZ = texelFetch(viewZTex, p, 0).r;
        const float prevEnc = textureLod(historyTex, prevUv, 0.0).a;
        if (currZ >= 1e5) {
            reject = prevEnc < 0.9995;
        } else {
            const float prevZ = decodeDepth(prevEnc);
            reject = prevEnc >= 0.9995 || abs(currZ - prevZ) > 0.05 * currZ + 0.10;
        }
    }

    vec3 outColor = curr;
    if (!reject) {
        const vec3 mean = sum / 9.0;
        const vec3 sigma = sqrt(max(sumSq / 9.0 - mean * mean, vec3(0.0)));
        const float g = clamp(pc.gamma, 1.0, 1.25);
        const vec3 clipMin = max(mean - sigma * g, mn);
        const vec3 clipMax = min(mean + sigma * g, mx);
        const vec3 histY = clamp(toYCoCg(sampleHistory(prevUv, vec2(size))), clipMin, clipMax);
        const vec3 hist = max(fromYCoCg(histY), vec3(0.0));
        // Fast camera rotation widens the reprojection offset across the whole
        // image: shorten history to avoid stepped multi-frame trails, while
        // never letting history exceed 0.90 (new weight stays >= 0.10).
        const float mvPixels = length(mv * vec2(size));
        const float baseBlend = clamp(pc.blend, 0.10, 1.0);
        const float blend = clamp(baseBlend * (1.0 + mvPixels * 0.08), 0.10, 0.60);
        // Luminance weighting keeps single bright HDR samples from flickering.
        const float wc = blend * lumaWeight(curr);
        const float wh = (1.0 - blend) * lumaWeight(hist);
        outColor = (curr * wc + hist * wh) / max(wc + wh, 1e-6);
    }
    const float currZOut = texelFetch(viewZTex, p, 0).r;
    imageStore(taaOut, p, vec4(outColor, encodeDepth(currZOut)));
}
