// Falling water. The sheet mesh (asset "waterfall_sheet") only gives the shape of the curtain;
// the strands, their gaps and their speed come from here, shared by the visibility pass
// (which cuts the gaps) and the resolve pass (which shades what is left).
// uv: x 0..1 across, y 0 (lip) .. 1 (pool). size: width and height in metres.
#ifndef WATERFALL_GLSL
#define WATERFALL_GLSL

const uint MAT_WATERFALL = 1024u; // GpuMaterial.pad2 bit

float wfHash(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

float wfNoise(vec2 p) {
    const vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(wfHash(i), wfHash(i + vec2(1.0, 0.0)), f.x),
        mix(wfHash(i + vec2(0.0, 1.0)), wfHash(i + vec2(1.0, 1.0)), f.x), f.y);
}

// 0 = gap, 1 = solid white water.
float waterfallDensity(vec2 uv, vec2 size, float time, float seed) {
    const float x = uv.x * size.x + seed * 7.3;
    const float fallen = uv.y * size.y;
    // Water speeds up as it falls: distance along the flow grows with the square root.
    const float along = sqrt(fallen + 0.35) * 2.6 - time * 3.4;
    const float drift = (wfNoise(vec2(x * 0.7, along * 0.5)) - 0.5) * 0.5;
    const float ropes = wfNoise(vec2((x + drift) * 3.1, along * 0.85 + seed));
    const float strands = wfNoise(vec2((x + drift) * 13.0, along * 1.9 + 11.0));
    const float spray = wfNoise(vec2(x * 34.0, along * 5.5 + 3.0));
    float d = ropes * 0.62 + strands * 0.30 + spray * 0.14;
    // Whole at the lip, torn further down, thin at the sides.
    d += mix(0.42, -0.02, smoothstep(0.0, 0.35, uv.y));
    d *= smoothstep(0.0, 0.16, uv.x) * smoothstep(1.0, 0.84, uv.x);
    d += 0.22 * smoothstep(0.86, 1.0, uv.y); // broken foam where it lands
    return clamp(d, 0.0, 1.0);
}

#endif
