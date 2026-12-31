#version 460
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require
#extension GL_EXT_shader_atomic_int64 : require
#extension GL_KHR_shader_subgroup_ballot : require
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_control_flow_attributes : require

#define SHARC_ENABLE_GLSL 1
#define SHARC_ENABLE_64_BIT_ATOMICS 1
#define SHARC_UPDATE 0
#define SHARC_QUERY 0

#include "SharcGlsl.h"
#include "SharcCommon.h"
#include "sharc_common.glsl"

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
layout(push_constant) uniform InvalidatePush {
    vec4 bmin;
    vec4 bmax;
} inv;

void main() {
    const uint entryIndex = gl_GlobalInvocationID.x;
    if (entryIndex >= sharcBlock.capacity) {
        return;
    }
    SharcParameters p = sharcMakeParameters();
    const HashGridKey key = BUFFER_AT_OFFSET(p.hashMapData.hashEntriesBuffer, entryIndex);
    if (key == HASH_GRID_INVALID_HASH_KEY) {
        return;
    }
    const vec3 voxelCenter = HashGridGetPositionFromKey(key, p.gridParameters);
    const uint level = uint((key >> (HASH_GRID_POSITION_BIT_NUM * 3)) & HASH_GRID_LEVEL_BIT_MASK);
    const float voxelSize = HashGridGetVoxelSize(level, p.gridParameters);
    const vec3 lo = inv.bmin.xyz - vec3(voxelSize);
    const vec3 hi = inv.bmax.xyz + vec3(voxelSize);
    if (all(greaterThanEqual(voxelCenter, lo)) && all(lessThanEqual(voxelCenter, hi))) {
        SharcAccumulationData zeroAccumulation;
        zeroAccumulation.data = uint4(0u);
        SharcPackedData zeroPacked;
        zeroPacked.radianceData = float16_t4(0.0);
        zeroPacked.sampleData = 0u;
        zeroPacked.sampleDataExt = 0u;
        BUFFER_AT_OFFSET(p.hashMapData.hashEntriesBuffer, entryIndex) = HASH_GRID_INVALID_HASH_KEY;
        BUFFER_AT_OFFSET(p.accumulationBuffer, entryIndex) = zeroAccumulation;
        BUFFER_AT_OFFSET(p.resolvedBuffer, entryIndex) = zeroPacked;
    }
}
