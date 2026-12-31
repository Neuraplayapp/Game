#version 460

layout(set = 1, binding = 26) uniform sampler2D viewZTex;

layout(location = 0) in float vAlpha;
layout(location = 1) in float vAlong;
layout(location = 2) in float vSide;
layout(location = 3) in vec3 vColor;
layout(location = 4) in float vViewDepth;
layout(location = 0) out vec4 outColor;

void main() {
    // Depth-test the streak against the resolved scene depth so rain in open
    // air behind walls, roofs or hills never draws over sheltered interiors.
    const float sceneZ = texelFetch(viewZTex, ivec2(gl_FragCoord.xy), 0).r;
    if (vViewDepth > sceneZ + 0.04) {
        discard;
    }
    const float across = 1.0 - abs(vSide);
    const float sideFade = smoothstep(0.0, 0.55, across);
    const float tailFade = mix(0.25, 1.0, smoothstep(0.0, 0.45, vAlong)) *
        (1.0 - smoothstep(0.80, 1.0, vAlong));
    const float alpha = vAlpha * sideFade * tailFade;
    const vec3 col = vColor * (0.78 + 0.22 * across);
    outColor = vec4(col, alpha);
}
