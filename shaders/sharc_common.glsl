// Host-filled SHaRC parameters + buffer device addresses (set 1, binding 47).
// Must be included after SharcGlsl.h and SharcCommon.h.
layout(std430, set = 1, binding = 47) readonly buffer SharcParamsBuffer {
    vec4 cameraPos;
    vec4 cameraPosPrev;
    float logarithmBase;
    float sceneScale;
    float levelBias;
    float radianceScale;
    uint enableAntiFirefly;
    uint capacity;
    uint staleFrameNumMax;
    uint accumulationFrameNum;
    uint frameIndex;
    uint sharcEnabled;
    uint64_t hashEntriesAddress;
    uint64_t accumulationAddress;
    uint64_t resolvedAddress;
    uint64_t lockAddress;
    float specularRoughnessGate;
    float subSampleGi;
    uint updateTileSize;
    uint pad0;
} sharcBlock;

SharcParameters sharcMakeParameters() {
    SharcParameters p;
    p.gridParameters.cameraPosition = sharcBlock.cameraPos.xyz;
    p.gridParameters.logarithmBase = sharcBlock.logarithmBase;
    p.gridParameters.sceneScale = sharcBlock.sceneScale;
    p.gridParameters.levelBias = sharcBlock.levelBias;
    p.hashMapData.capacity = sharcBlock.capacity;
    p.hashMapData.hashEntriesBuffer = RWStructuredBuffer_uint64_t(sharcBlock.hashEntriesAddress);
#if !HASH_GRID_ENABLE_64_BIT_ATOMICS
    p.hashMapData.lockBuffer = RWStructuredBuffer_uint(sharcBlock.lockAddress);
#endif
    p.radianceScale = sharcBlock.radianceScale;
    p.enableAntiFireflyFilter = sharcBlock.enableAntiFirefly != 0u;
    p.accumulationBuffer = RWStructuredBuffer_SharcAccumulationData(sharcBlock.accumulationAddress);
    p.resolvedBuffer = RWStructuredBuffer_SharcPackedData(sharcBlock.resolvedAddress);
    return p;
}
