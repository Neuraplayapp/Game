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

void main() {
    const uint entryIndex = gl_GlobalInvocationID.x;
    if (entryIndex >= sharcBlock.capacity) {
        return;
    }
    SharcParameters p = sharcMakeParameters();
    SharcResolveParameters resolveParams;
    resolveParams.cameraPositionPrev = sharcBlock.cameraPosPrev.xyz;
    resolveParams.accumulationFrameNum = sharcBlock.accumulationFrameNum;
    resolveParams.staleFrameNumMax = sharcBlock.staleFrameNumMax;
    resolveParams.frameIndex = sharcBlock.frameIndex;
    SharcResolveEntry(entryIndex, p, resolveParams);
}
