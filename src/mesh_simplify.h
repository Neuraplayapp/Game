// Mesh simplification with an error limit in metres.
//
// meshopt_simplify() takes its error relative to the size of the whole mesh. On a prop that
// is what you want; on a building it is not: 1% of an 80 m castle is 80 cm, enough to delete
// every separate stone panel of a round tower and leave a hole you can see into. Solid
// geometry therefore simplifies against an absolute error, keeps its open borders and
// respects shading normals. When no safe reduction exists the source triangles are kept.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <meshoptimizer.h>

namespace meshsimplify {

// Vertex must start with position[3] followed somewhere by normal[3].
template <typename VertexT>
size_t simplifySolid(std::vector<uint32_t>& out, const std::vector<uint32_t>& indices,
                     const std::vector<VertexT>& vertices, size_t targetIndexCount,
                     float maxErrorMeters) {
    out.resize(indices.size());
    const float normalWeights[3] = {0.5f, 0.5f, 0.5f};
    const size_t n = meshopt_simplifyWithAttributes(out.data(), indices.data(), indices.size(),
        &vertices[0].position[0], vertices.size(), sizeof(VertexT), &vertices[0].normal[0],
        sizeof(VertexT), normalWeights, 3u, nullptr, targetIndexCount, maxErrorMeters,
        meshopt_SimplifyErrorAbsolute | meshopt_SimplifyLockBorder, nullptr);
    out.resize(n);
    return n;
}

} // namespace meshsimplify
