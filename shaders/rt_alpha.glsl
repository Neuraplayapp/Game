// Alpha-aware ray-query traversal shared by the resolve, GI and point-light passes.
//
// TLAS instances that carry alpha-cutout materials (leaf / needle / fern cards) or an
// active impact crack are built WITHOUT the FORCE_OPAQUE instance flag (see
// AccelTlasInstance::nonOpaque). For those instances the traversal reports candidate
// hits, and this file decides whether the candidate texel is solid. Fully opaque
// instances stay FORCE_OPAQUE and never enter the candidate loop.
//
// Never pass gl_RayFlagsOpaqueEXT to a query that uses RT_TRAVERSE: the ray flag
// overrides the instance flag and turns every leaf card back into a solid quad.
//
// Include after: textures, materials, instances, vertices, indices, triangleMaterials,
// lighting, tlas and local_damage.glsl.
#ifndef RT_ALPHA_GLSL
#define RT_ALPHA_GLSL

// TLAS instance mask bits, mirrored in src/accel_struct_manager.h.
const uint RT_MASK_ALL = 0xFFu;
const uint RT_MASK_TERRAIN = 0x20u;
const uint RT_MASK_ROAD = 0x40u;
const uint RT_MASK_NO_WATER = 0x7Fu; // everything except water surfaces

bool rtInstanceCracked(uint instanceIndex, vec3 worldPos) {
    if (instances[instanceIndex].crackB.w > 0.5 &&
        localCrackedAt(worldPos, instances[instanceIndex].crackA.xyz,
            instances[instanceIndex].crackE.xyz, instances[instanceIndex].crackA.w,
            instances[instanceIndex].crackB.x, instances[instanceIndex].crackB.y)) {
        return true;
    }
    if (instances[instanceIndex].crackD.w > 0.5 &&
        localCrackedAt(worldPos, instances[instanceIndex].crackC.xyz,
            instances[instanceIndex].crackF.xyz, instances[instanceIndex].crackC.w,
            instances[instanceIndex].crackD.x, instances[instanceIndex].crackD.y)) {
        return true;
    }
    return false;
}

// True when the candidate triangle hit is solid (same cutoff rule as visibility.frag.glsl).
bool rtCandidateSolid(uint instanceIndex, uint primitive, vec2 bary, vec3 worldPos) {
    if ((lighting.flags & 512u) != 0u && rtInstanceCracked(instanceIndex, worldPos)) {
        return false;
    }
    const uint tri = instances[instanceIndex].triangleBase + primitive;
    const uint mat = triangleMaterials[tri];
    const uint alphaInfo = materials[mat].reserved;
    if ((alphaInfo & 1u) == 0u) {
        return true;
    }
    const uint i0 = indices[tri * 3u + 0u];
    const uint i1 = indices[tri * 3u + 1u];
    const uint i2 = indices[tri * 3u + 2u];
    const vec2 uv = vec2(vertices[i0].u, vertices[i0].v) * (1.0 - bary.x - bary.y) +
        vec2(vertices[i1].u, vertices[i1].v) * bary.x +
        vec2(vertices[i2].u, vertices[i2].v) * bary.y;
    const float alpha = materials[mat].baseColorFactor.a *
        textureLod(textures[nonuniformEXT(materials[mat].baseColorTexture)], uv, 1.0).a;
    return alpha >= float(alphaInfo >> 1u) / 100000.0;
}

// Runs an initialised ray query to completion, skipping cut-out texels.
#define RT_TRAVERSE(rq, rayO, rayD)                                                        \
    while (rayQueryProceedEXT(rq)) {                                                       \
        if (rayQueryGetIntersectionTypeEXT(rq, false) ==                                   \
                gl_RayQueryCandidateIntersectionTriangleEXT &&                             \
            rtCandidateSolid(                                                              \
                uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, false)),            \
                uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, false)),                 \
                rayQueryGetIntersectionBarycentricsEXT(rq, false),                         \
                (rayO) + (rayD) * rayQueryGetIntersectionTEXT(rq, false))) {               \
            rayQueryConfirmIntersectionEXT(rq);                                            \
        }                                                                                  \
    }

// Normals transform with the cofactor matrix (inverse-transpose up to scale). mat3(model)
// alone tilts normals on non-uniformly scaled walls and props.
mat3 normalMatrix(mat3 m) {
    return mat3(cross(m[1], m[2]), cross(m[2], m[0]), cross(m[0], m[1]));
}

#endif
