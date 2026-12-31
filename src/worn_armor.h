// Armour that fits whoever wears it.
//
// Each piece is formed from the wearer's own skinned mesh: the area it covers is found through
// the skeleton (joint names in the common conventions, no fixed list), lifted off the body,
// evened out like beaten plate, given an edge and thickness, and it keeps the body's skin
// weights, so it bends with every animation. A modelled piece registered for the same item
// (supportTag "character_part") always wins over the formed one.
#pragma once

#include "rigged_model.h"
#include "scene.h"

#include <cstdint>
#include <string>
#include <vector>

namespace worn {

enum class Plate { None, Helm, Pauldrons, Cuirass, Jerkin, Gauntlets, Greaves, Boots };

// What an item id is, from the words in it ("iron_helm", "sabaton_left", "padded_jerkin").
Plate plateForItem(const std::string& item);
bool isLeather(const std::string& item);
// Equipment slot of an item, or an empty string: head, shoulders, chest, hands, legs, feet.
const char* slotForItem(const std::string& item);

struct Materials {
    uint32_t steel = 10;
    uint32_t leather = 10;
    uint32_t trim = 10;
};

struct Piece {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> triangleMaterials;
    std::vector<RigInfluence> influences;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
};

// body: bind pose vertices, parallel to rig.influences.
bool form(const RiggedModel& rig, const std::vector<Vertex>& body, const std::vector<uint32_t>& indices,
          const std::string& item, const Materials& materials, Piece& out, std::string& reason);

// Fits a finished model without a skeleton (a sculpted helm, a breastplate) to the wearer: size
// and place come from the body, skin weights from the piece form() would have made there.
// vertices/indices: +Y up, +Z front, any size. A helm stays rigid on the head.
struct Fit {
    float yaw = 0.0f;   // degrees
    float size = 1.0f;
    float lift = 0.0f;  // metres
};
bool fit(const RiggedModel& rig, const std::vector<Vertex>& body, const std::vector<uint32_t>& indices,
         const std::string& item, const std::vector<Vertex>& model, const std::vector<uint32_t>& modelIndices,
         const Fit& how, Piece& out, std::string& reason);

} // namespace worn
