// E12 follow-up: IESNA LM-63 photometric web lookup (set 1, binding 74).
// Buffer layout (std430): header vec4 (x = profile count) followed by
// kMaxProfiles records of { vec4 meta; float table[16 * 8]; }:
//   meta.x = max vertical angle (rad from the luminaire down axis)
//   meta.y = max horizontal half-angle (rad around the reference azimuth)
//   meta.z = peak candela (photometric, informational)
//   meta.w = rated lumens (informational)
// table is normalized candela, row-major [vertical 0..15][horizontal 0..7],
// matching src/ies_profile.{h,cpp} (ies::packGpuBlock). Profiles are 1-based in
// GpuPointLight.params.z (0 = no profile).

const int kIesMaxProfiles = 8;
const int kIesVerticalSamples = 16;
const int kIesHorizontalSamples = 8;

struct GpuIesProfile {
    vec4 meta;
    float table[128];
};

layout(std430, set = 1, binding = 74) readonly buffer IesProfileBuffer {
    vec4 header;
    GpuIesProfile profiles[];
} iesProfiles;

// Returns the normalized candela factor for a light pointing along `axis`
// (unit vector, luminaire down) toward the surface at direction `toSurface`.
float iesLookup(int profileIndex, vec3 toSurface, vec3 axis) {
    if (profileIndex <= 0) {
        return 1.0;
    }
    const int count = clamp(int(iesProfiles.header.x + 0.5), 0, kIesMaxProfiles);
    if (profileIndex > count) {
        return 1.0;
    }
    // Index the buffer in place: copying the 528-byte GpuIesProfile into a local
    // struct on every call is wasteful in the per-pixel and per-march-step loops.
    const int pi = profileIndex - 1;
    const vec4 meta = iesProfiles.profiles[pi].meta;
    const vec3 d = normalize(toSurface);
    const vec3 a = normalize(axis);
    const float vMax = max(meta.x, 1e-4);
    const float cosV = clamp(dot(d, a), -1.0, 1.0);
    const float vAng = acos(cosV);
    if (vAng > vMax + 1e-4) {
        return 0.0;
    }
    // Signed azimuth around the luminaire axis, same basis as ies::sampleProfile.
    const vec3 up = abs(a.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    const vec3 tx = normalize(cross(up, a));
    const vec3 bt = cross(a, tx);
    const float az = atan(dot(d, bt), dot(d, tx));
    const float hMax = max(meta.y, 1e-4);
    if (hMax < 3.1415 && abs(az) > hMax + 1e-4) {
        return 0.0;
    }
    const float u = clamp(vAng / vMax, 0.0, 1.0) * float(kIesVerticalSamples - 1);
    const float w = clamp((az + hMax) / (2.0 * hMax), 0.0, 1.0) * float(kIesHorizontalSamples - 1);
    const int vi = min(int(u), kIesVerticalSamples - 2);
    const int hi = min(int(w), kIesHorizontalSamples - 2);
    const float fu = u - float(vi);
    const float fw = w - float(hi);
    const int base = vi * kIesHorizontalSamples + hi;
    const float c00 = iesProfiles.profiles[pi].table[base];
    const float c01 = iesProfiles.profiles[pi].table[base + 1];
    const float c10 = iesProfiles.profiles[pi].table[base + kIesHorizontalSamples];
    const float c11 = iesProfiles.profiles[pi].table[base + kIesHorizontalSamples + 1];
    return mix(mix(c00, c01, fw), mix(c10, c11, fw), fu);
}
