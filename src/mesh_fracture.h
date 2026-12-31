// Breaks any mesh, using nothing but its triangles.
//
// carve()    cuts a bite out of a mesh and returns what is left standing plus the pieces
//            that came out of the hole.
// shatter()  breaks a whole mesh into pieces.
//
// Pieces keep the original surface (texture, UVs, materials) and get raw inner faces with
// their own material. Closed meshes give closed pieces. Walls and roofs modelled as a single
// sheet get a thickness where they break. Open tubes and inside-out imports still work. Results depend only on the
// input and the seed, so damage can be saved as a list of bites and replayed.
#pragma once

#include "scene.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace fracture {

// How the material comes apart. The stretch axis is the grain (longest side of the asset).
enum class Style {
    Blocks,    // masonry: chunky, slightly flat pieces
    Splinters, // wood: long along the grain
    Plates,    // plaster, slate, thatch: thin along the surface normal
    Shards,    // glass: many flat slivers
    Rubble,    // rock and anything unknown
};

struct SourceMesh {
    const std::vector<Vertex>* vertices = nullptr;
    const std::vector<uint32_t>* indices = nullptr;
    const std::vector<uint32_t>* triangleMaterials = nullptr; // empty = materialIndex
    uint32_t materialIndex = 0;
    // By material index: 1 = leaves, needles, cloth. These are cut without inner faces, hold
    // nothing up and go along with whatever carries them.
    const std::vector<uint8_t>* thinMaterials = nullptr;
};

struct MeshPart {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> triangleMaterials;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    bool empty() const { return indices.empty(); }
};

struct Piece {
    MeshPart mesh;          // relative to center
    glm::vec3 center{0.0f}; // in source space
    float volume = 0.0f;
};

struct Bite {
    glm::vec3 center{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f}; // surface normal at the hit
    float radius = 0.4f;
    uint32_t seed = 1;
    Style style = Style::Rubble;
    uint32_t innerMaterial = 0;
    float uvPerUnit = 0.0f; // texture repeats per source unit on inner faces; 0 = measure
};

struct CarveResult {
    MeshPart rest;                // what stays; empty when everything came off
    std::vector<Piece> pieces;    // out of the bite
    std::vector<Piece> islands;   // parts of the rest that lost their connection
    bool changed = false;
    std::vector<int> loose;       // which parts of the rest came off; feed back in to repeat it
};

// anchor(p) says whether a point of the source is held in place (touches the ground or its
// neighbours). Parts of the rest without any held point come back as islands.
using AnchorFn = bool (*)(const glm::vec3& p, const void* user);
CarveResult carve(const SourceMesh& source, const Bite& bite, AnchorFn anchored, const void* user);
// Same cut as an earlier carve() whose result listed these loose parts.
CarveResult recarve(const SourceMesh& source, const Bite& bite, const std::vector<int>& loose);

// Cuts a standing thing in two at "at", across "up". Leaves stay with the half they grow on.
struct FellResult {
    MeshPart stump;
    Piece top;
    bool ok = false;
};
FellResult fell(const SourceMesh& source, const glm::vec3& at, const glm::vec3& up,
                uint32_t innerMaterial, float uvPerUnit);

std::vector<Piece> shatter(const SourceMesh& source, int pieceCount, Style style, uint32_t seed,
                           uint32_t innerMaterial);

} // namespace fracture
