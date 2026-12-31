#include "asset_contract.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<JsonValue> array;
    std::map<std::string, JsonValue> object;

    bool isObject() const { return type == Type::Object; }
    bool isArray() const { return type == Type::Array; }
    bool isNumber() const { return type == Type::Number; }
    bool isString() const { return type == Type::String; }
    bool isBool() const { return type == Type::Bool; }

    const JsonValue* find(const char* key) const {
        if (type != Type::Object) return nullptr;
        auto it = object.find(key);
        return it == object.end() ? nullptr : &it->second;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : text_(text) {}

    bool parse(JsonValue& out, std::string& error) {
        skipWs();
        if (!parseValue(out, error)) {
            return false;
        }
        skipWs();
        if (pos_ != text_.size()) {
            error = "unexpected trailing JSON data";
            return false;
        }
        return true;
    }

private:
    const std::string& text_;
    size_t pos_ = 0;

    void skipWs() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool parseValue(JsonValue& out, std::string& error) {
        skipWs();
        if (pos_ >= text_.size()) {
            error = "unexpected end of JSON";
            return false;
        }
        const char c = text_[pos_];
        if (c == '{') return parseObject(out, error);
        if (c == '[') return parseArray(out, error);
        if (c == '"') {
            out.type = JsonValue::Type::String;
            return parseString(out.string, error);
        }
        if (c == 't' || c == 'f') {
            if (text_.compare(pos_, 4, "true") == 0) {
                pos_ += 4;
                out.type = JsonValue::Type::Bool;
                out.boolean = true;
                return true;
            }
            if (text_.compare(pos_, 5, "false") == 0) {
                pos_ += 5;
                out.type = JsonValue::Type::Bool;
                out.boolean = false;
                return true;
            }
            error = "invalid JSON literal";
            return false;
        }
        if (c == 'n') {
            if (text_.compare(pos_, 4, "null") == 0) {
                pos_ += 4;
                out.type = JsonValue::Type::Null;
                return true;
            }
            error = "invalid JSON literal";
            return false;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const char* start = text_.c_str() + pos_;
            char* end = nullptr;
            const double v = std::strtod(start, &end);
            if (end == start) {
                error = "invalid JSON number";
                return false;
            }
            pos_ += static_cast<size_t>(end - start);
            out.type = JsonValue::Type::Number;
            out.number = v;
            return true;
        }
        error = "unexpected JSON token";
        return false;
    }

    bool parseString(std::string& out, std::string& error) {
        if (text_[pos_] != '"') {
            error = "expected JSON string";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= text_.size()) {
                    error = "unterminated JSON escape";
                    return false;
                }
                const char e = text_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > text_.size()) {
                            error = "invalid unicode escape";
                            return false;
                        }
                        unsigned value = 0;
                        for (int i = 0; i < 4; ++i) {
                            const char h = text_[pos_++];
                            value <<= 4;
                            if (h >= '0' && h <= '9') value |= static_cast<unsigned>(h - '0');
                            else if (h >= 'a' && h <= 'f') value |= static_cast<unsigned>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') value |= static_cast<unsigned>(h - 'A' + 10);
                            else {
                                error = "invalid unicode escape";
                                return false;
                            }
                        }
                        out.push_back(static_cast<char>(value & 0xFFu));
                        break;
                    }
                    default:
                        error = "unknown JSON escape";
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        error = "unterminated JSON string";
        return false;
    }

    bool parseArray(JsonValue& out, std::string& error) {
        out.type = JsonValue::Type::Array;
        ++pos_;
        skipWs();
        if (pos_ < text_.size() && text_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < text_.size()) {
            JsonValue element;
            if (!parseValue(element, error)) return false;
            out.array.push_back(std::move(element));
            skipWs();
            if (pos_ >= text_.size()) {
                error = "unterminated JSON array";
                return false;
            }
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == ']') {
                ++pos_;
                return true;
            }
            error = "expected ',' or ']' in JSON array";
            return false;
        }
        error = "unterminated JSON array";
        return false;
    }

    bool parseObject(JsonValue& out, std::string& error) {
        out.type = JsonValue::Type::Object;
        ++pos_;
        skipWs();
        if (pos_ < text_.size() && text_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < text_.size()) {
            skipWs();
            std::string key;
            if (!parseString(key, error)) return false;
            skipWs();
            if (pos_ >= text_.size() || text_[pos_] != ':') {
                error = "expected ':' in JSON object";
                return false;
            }
            ++pos_;
            JsonValue value;
            if (!parseValue(value, error)) return false;
            out.object.emplace(std::move(key), std::move(value));
            skipWs();
            if (pos_ >= text_.size()) {
                error = "unterminated JSON object";
                return false;
            }
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == '}') {
                ++pos_;
                return true;
            }
            error = "expected ',' or '}' in JSON object";
            return false;
        }
        error = "unterminated JSON object";
        return false;
    }
};

bool readTextFile(const std::string& path, std::string& out, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot open " + path;
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

constexpr int kSceneManifestVersion = 2;

uint64_t manifestTextHash(const char* data, size_t size) {
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < size; ++i) {
        h ^= static_cast<uint8_t>(data[i]);
        h *= 1099511628211ull;
    }
    return h;
}

// Verifies the optional trailing "checksum" line: FNV-1a 64 of the file text
// with that line removed. Files written before the checksum existed (no such
// line) still load; when the line is present it must parse and match.
bool verifyManifestChecksum(const std::string& path, const std::string& text,
                            std::string& error) {
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t newline = text.find('\n', pos);
        const size_t next = (newline == std::string::npos) ? text.size() : newline + 1;
        size_t trimmed = pos;
        while (trimmed < text.size() && (text[trimmed] == ' ' || text[trimmed] == '\t')) ++trimmed;
        const bool atKey = text.compare(trimmed, 10, "\"checksum\"") == 0 &&
            (trimmed + 10 >= text.size() || text[trimmed + 10] == ':' ||
                text[trimmed + 10] == ' ' || text[trimmed + 10] == '\t');
        if (atKey) {
            const std::string line = text.substr(pos, next - pos);
            char hex[32] = {};
            int consumed = 0;
            const int got = std::sscanf(line.c_str(), " \"checksum\" : \"%16[0-9a-fA-F]\"%n",
                hex, &consumed);
            bool wellFormed = got == 1 && std::strlen(hex) == 16 && consumed > 0;
            if (wellFormed) {
                for (size_t k = static_cast<size_t>(consumed); k < line.size(); ++k) {
                    const char c = line[k];
                    if (c != ',' && c != ' ' && c != '\t' && c != '\r' && c != '\n') {
                        wellFormed = false;
                        break;
                    }
                }
            }
            if (!wellFormed) {
                error = "manifest checksum field is malformed: " + path;
                return false;
            }
            const uint64_t stored = static_cast<uint64_t>(std::strtoull(hex, nullptr, 16));
            std::string without;
            without.reserve(text.size() - (next - pos));
            without.append(text, 0, pos);
            without.append(text, next, std::string::npos);
            if (manifestTextHash(without.data(), without.size()) != stored) {
                error = "manifest checksum mismatch: " + path;
                return false;
            }
        }
        pos = next;
    }
    return true;
}

double jsonNumber(const JsonValue* v, double fallback) {
    return (v && v->isNumber()) ? v->number : fallback;
}

bool jsonBool(const JsonValue* v, bool fallback) {
    return (v && v->isBool()) ? v->boolean : fallback;
}

std::string jsonString(const JsonValue* v, const std::string& fallback) {
    return (v && v->isString()) ? v->string : fallback;
}

bool readVec3(const JsonValue* v, glm::vec3& out) {
    if (!v || !v->isArray() || v->array.size() != 3) return false;
    for (int i = 0; i < 3; ++i) {
        if (!v->array[i].isNumber()) return false;
    }
    out = glm::vec3(static_cast<float>(v->array[0].number),
        static_cast<float>(v->array[1].number), static_cast<float>(v->array[2].number));
    return true;
}

void writeVec3(std::ostream& out, const glm::vec3& v) {
    out << "[" << v.x << ", " << v.y << ", " << v.z << "]";
}

void computeBounds(MeshAsset& mesh) {
    if (mesh.vertices.empty()) {
        mesh.boundsMin = glm::vec3(0.0f);
        mesh.boundsMax = glm::vec3(0.0f);
        return;
    }
    mesh.boundsMin = glm::vec3(1e30f);
    mesh.boundsMax = glm::vec3(-1e30f);
    for (const Vertex& v : mesh.vertices) {
        const glm::vec3 p(v.position[0], v.position[1], v.position[2]);
        mesh.boundsMin = glm::min(mesh.boundsMin, p);
        mesh.boundsMax = glm::max(mesh.boundsMax, p);
    }
}

Vertex makeVertex(const glm::vec3& p, const glm::vec3& n, const glm::vec2& uv) {
    Vertex v{};
    v.position[0] = p.x; v.position[1] = p.y; v.position[2] = p.z;
    v.normal[0] = n.x; v.normal[1] = n.y; v.normal[2] = n.z;
    v.uv[0] = uv.x; v.uv[1] = uv.y;
    return v;
}

} // namespace

const char* colliderTypeName(ColliderType type) {
    switch (type) {
        case ColliderType::Box: return "box";
        case ColliderType::Capsule: return "capsule";
        case ColliderType::Convex: return "convex";
        case ColliderType::Mesh: return "mesh";
        case ColliderType::NodeCol: return "node_col";
    }
    return "box";
}

ColliderType parseColliderType(const std::string& text) {
    if (text == "capsule") return ColliderType::Capsule;
    if (text == "convex") return ColliderType::Convex;
    if (text == "mesh") return ColliderType::Mesh;
    if (text == "node_col") return ColliderType::NodeCol;
    return ColliderType::Box;
}

bool loadAssetMeta(const std::string& path, AssetMeta& out, std::string& error) {
    std::string text;
    if (!readTextFile(path, text, error)) {
        return false;
    }
    JsonValue root;
    JsonParser parser(text);
    if (!parser.parse(root, error) || !root.isObject()) {
        if (error.empty()) error = "asset meta root must be an object";
        return false;
    }
    AssetMeta meta;
    meta.colliderType = parseColliderType(jsonString(root.find("colliderType"), "box"));
    meta.mass = static_cast<float>(jsonNumber(root.find("mass"), meta.mass));
    meta.friction = static_cast<float>(jsonNumber(root.find("friction"), meta.friction));
    meta.restitution = static_cast<float>(jsonNumber(root.find("restitution"), meta.restitution));
    meta.destructible = jsonBool(root.find("destructible"), meta.destructible);
    meta.snapGridMeters = static_cast<float>(jsonNumber(root.find("snapGridMeters"), meta.snapGridMeters));
    meta.supportTag = jsonString(root.find("supportTag"), meta.supportTag);
    meta.maxTriangles = static_cast<int>(jsonNumber(root.find("maxTriangles"), meta.maxTriangles));
    meta.maxTextureSize = static_cast<int>(jsonNumber(root.find("maxTextureSize"), meta.maxTextureSize));
    meta.breakStageAssetId = jsonString(root.find("breakStageAssetId"), "");
    meta.rigged = jsonBool(root.find("rigged"), meta.rigged);
    meta.proceduralHumanoid = jsonBool(root.find("proceduralHumanoid"), meta.proceduralHumanoid);
    meta.animIdle = jsonString(root.find("animIdle"), "");
    meta.animWalk = jsonString(root.find("animWalk"), "");
    meta.animRun = jsonString(root.find("animRun"), "");
    meta.animEat = jsonString(root.find("animEat"), "");
    meta.animLibrary = jsonBool(root.find("animLibrary"), meta.animLibrary);
    const JsonValue* material = root.find("material");
    const JsonValue* matObj = (material && material->isObject()) ? material : &root;
    meta.porosity = static_cast<float>(jsonNumber(matObj->find("porosity"), meta.porosity));
    meta.pomScaleOverride = static_cast<float>(
        jsonNumber(matObj->find("pomScaleOverride"), meta.pomScaleOverride));
    meta.isFoliageOrFabric = jsonBool(matObj->find("isFoliageOrFabric"), meta.isFoliageOrFabric);
    meta.normalFlipY = jsonBool(root.find("normalFlipY"), meta.normalFlipY);
    meta.stableAssetId = static_cast<AssetID>(jsonNumber(root.find("assetId"), 0.0));
    meta.slicedScanId = jsonString(root.find("slicedScanId"), "");
    meta.slicedChunkIndex = static_cast<int>(jsonNumber(root.find("slicedChunkIndex"), -1.0));
    meta.slicedTier = static_cast<int>(jsonNumber(root.find("slicedTier"), 0.0));
    meta.grounded = jsonBool(root.find("grounded"), false);
    meta.character = jsonString(root.find("character"), "");
    meta.partCategory = jsonString(root.find("partCategory"), "");
    meta.equipSlot = jsonString(root.find("equipSlot"), "");
    meta.itemId = jsonString(root.find("itemId"), "");
    meta.displayName = jsonString(root.find("displayName"), "");
    meta.defaultEquipped = jsonBool(root.find("defaultEquipped"), false);
    meta.partTriangles = static_cast<int>(jsonNumber(root.find("triangles"), 0.0));
    if (const JsonValue* equip = root.find("equip"); equip != nullptr && equip->isObject()) {
        meta.wearable = true;
        const auto text = [&](const char* a, const char* b, const std::string& kept) {
            return jsonString(equip->find(a), jsonString(equip->find(b), kept));
        };
        meta.character = text("character", "owner", meta.character);
        meta.equipSlot = text("slot", "equipSlot", meta.equipSlot);
        meta.itemId = text("item", "itemId", meta.itemId);
        meta.displayName = text("label", "displayName", meta.displayName);
        meta.equipYaw = static_cast<float>(jsonNumber(equip->find("yaw"), 0.0));
        meta.equipSize = static_cast<float>(jsonNumber(equip->find("size"), 1.0));
        meta.equipLift = static_cast<float>(jsonNumber(equip->find("lift"), 0.0));
    }
    out = std::move(meta);
    return true;
}

namespace {

std::string lowerAssetName(const std::string& name) {
    std::string n = name;
    for (char& c : n) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return n;
}

bool nameContainsAny(const std::string& n, const char* const* words, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (n.find(words[i]) != std::string::npos) return true;
    }
    return false;
}

// Token-aware match: "fir_tree_01" matches "tree", but "street_rat" does not.
bool nameHasTokenPrefix(const std::string& n, const char* const* words, size_t count) {
    size_t i = 0;
    while (i < n.size()) {
        while (i < n.size() && !std::isalnum(static_cast<unsigned char>(n[i]))) ++i;
        const size_t start = i;
        while (i < n.size() && std::isalnum(static_cast<unsigned char>(n[i]))) ++i;
        if (i == start) continue;
        const size_t len = i - start;
        for (size_t w = 0; w < count; ++w) {
            const size_t wl = std::strlen(words[w]);
            if (len < wl) continue;
            if (n.compare(start, wl, words[w]) != 0) continue;
            if (len == wl || (len == wl + 1u && n[start + wl] == 's')) return true;
        }
    }
    return false;
}

} // namespace

bool assetIsLooseBuildingPart(const std::string& name) {
    const std::string n = lowerAssetName(name);
    if (n.find("shard") != std::string::npos) return true;
    if (n.rfind("fractured_", 0) == 0) return true;
    static const char* const kParts[] = {"stone_foundation", "stone_wall", "stone_pillar",
        "wood_floor", "timber_beam", "wood_stairs", "roof_slope", "battlement", "cobble_slab"};
    for (const char* p : kParts) {
        if (n == p) return true;
    }
    return false;
}

bool assetIsPrefabStructure(const std::string& name) {
    const std::string n = lowerAssetName(name);
    if (assetIsLooseBuildingPart(name)) return false;
    if (n.rfind("scan_sliced_", 0) == 0) return false;
    if (n.rfind("scan_", 0) == 0) return true;
    static const char* const kWords[] = {"castle", "monastery", "cathedral", "church", "abbey",
        "prefab", "ruin", "fortress", "keep", "gatehouse", "manor", "tower", "barn", "hall",
        "house", "mill"};
    return nameContainsAny(n, kWords, sizeof(kWords) / sizeof(kWords[0]));
}

bool assetIsTreeFlora(const std::string& name) {
    const std::string n = lowerAssetName(name);
    // Stumps, roots and leaf/branch debris are ground flora, not standing trees.
    if (n.find("stump") != std::string::npos || n.find("root") != std::string::npos ||
        n.find("branch") != std::string::npos || n.find("leaves") != std::string::npos) {
        return false;
    }
    static const char* const kTrees[] = {"tree", "oak", "pine", "fir", "jacaranda", "cypress", "birch",
        "willow", "spruce", "hemlock", "maple", "trunk"};
    return nameHasTokenPrefix(n, kTrees, sizeof(kTrees) / sizeof(kTrees[0]));
}

AssetPlacementClass classifyAssetForWorldgen(const std::string& name, const AssetMeta& meta) {
    const std::string n = lowerAssetName(name);
    if (meta.supportTag == "fauna" || n.find("fauna") != std::string::npos ||
        n.find("animal") != std::string::npos) {
        return AssetPlacementClass::Fauna;
    }
    if (meta.supportTag == "character" || n.find("character") != std::string::npos) {
        return AssetPlacementClass::Character;
    }
    // Banquet hall packs are interior set pieces: cohesive, but never scattered
    // outdoors as building prefabs.
    if (n.rfind("zzz_banquet", 0) == 0) return AssetPlacementClass::IndoorProp;
    if (assetIsLooseBuildingPart(name)) return AssetPlacementClass::LoosePart;
    if (assetIsPrefabStructure(name)) return AssetPlacementClass::Prefab;
    if (meta.isFoliageOrFabric || assetIsTreeFlora(name)) return AssetPlacementClass::Flora;
    static const char* const kFlora[] = {"fern", "grass", "tuft", "bush", "shrub", "plant",
        "flower", "foliage", "ivy", "vine", "stump", "root", "moss_patch", "celandine",
        "dandelion", "branch", "bark", "debris", "leaves", "seedling", "twig"};
    if (nameContainsAny(n, kFlora, sizeof(kFlora) / sizeof(kFlora[0]))) {
        return AssetPlacementClass::Flora;
    }
    static const char* const kRocks[] = {"boulder", "rock", "cliff", "pebble", "crag", "outcrop"};
    if (nameContainsAny(n, kRocks, sizeof(kRocks) / sizeof(kRocks[0]))) {
        return AssetPlacementClass::Rock;
    }
    static const char* const kIndoor[] = {"stool", "chair", "table", "bed", "cabinet", "bench",
        "shelf", "goblet", "bowl", "banana", "candle", "candelabra", "meat", "bread", "food",
        "plate", "mug", "chest", "book", "carpet"};
    if (nameContainsAny(n, kIndoor, sizeof(kIndoor) / sizeof(kIndoor[0]))) {
        return AssetPlacementClass::IndoorProp;
    }
    static const char* const kOutdoor[] = {"barrel", "crate", "cart", "lantern", "torch", "brazier",
        "fire", "bucket", "hammer", "picke", "pickaxe", "axe", "spade", "shovel", "tool",
        "sack", "basket", "wheel", "sign", "fence", "log"};
    if (nameContainsAny(n, kOutdoor, sizeof(kOutdoor) / sizeof(kOutdoor[0]))) {
        return AssetPlacementClass::OutdoorProp;
    }
    return AssetPlacementClass::Unclassified;
}

MeshHandle AssetRegistry::addMesh(const std::string& name, std::vector<Vertex> vertices,
                                  std::vector<uint32_t> indices, uint32_t materialIndex,
                                  const std::string& sourcePath) {
    MeshAsset mesh;
    mesh.handle = nextMesh_++;
    mesh.name = name;
    mesh.sourcePath = sourcePath;
    mesh.vertices = std::move(vertices);
    mesh.indices = std::move(indices);
    mesh.materialIndex = materialIndex;
    mesh.blasKey = mesh.handle;
    computeBounds(mesh);
    meshes_.push_back(std::move(mesh));
    meshIndex_[meshes_.back().handle] = meshes_.size() - 1u;
    return meshes_.back().handle;
}

AssetID AssetRegistry::addAsset(AssetID requestedId, const std::string& name, MeshHandle mesh,
                                const AssetMeta& meta, const std::string& sidecarPath) {
    AssetRecord record;
    record.id = requestedId != kInvalidAssetId ? requestedId : nextAsset_++;
    if (record.id >= nextAsset_) {
        nextAsset_ = record.id + 1u;
    }
    record.name = name;
    record.mesh = mesh;
    record.meta = meta;
    record.sidecarPath = sidecarPath;
    assets_.push_back(std::move(record));
    assetIndex_[assets_.back().id] = assets_.size() - 1u;
    return assets_.back().id;
}

AssetID AssetRegistry::addRuntimeAsset(const std::string& name, MeshHandle mesh, const AssetMeta& meta) {
    AssetRecord record;
    record.id = nextRuntimeAsset_++;
    record.name = name;
    record.mesh = mesh;
    record.meta = meta;
    record.runtime = true;
    assets_.push_back(std::move(record));
    assetIndex_[assets_.back().id] = assets_.size() - 1u;
    return assets_.back().id;
}

AssetRecord* AssetRegistry::findAssetMutable(AssetID id) {
    const auto it = assetIndex_.find(id);
    if (it == assetIndex_.end() || it->second >= assets_.size()) return nullptr;
    return &assets_[it->second];
}

const MeshAsset* AssetRegistry::findMesh(MeshHandle handle) const {
    const auto it = meshIndex_.find(handle);
    if (it == meshIndex_.end() || it->second >= meshes_.size()) return nullptr;
    return &meshes_[it->second];
}

const AssetRecord* AssetRegistry::findAsset(AssetID id) const {
    const auto it = assetIndex_.find(id);
    if (it == assetIndex_.end() || it->second >= assets_.size()) return nullptr;
    return &assets_[it->second];
}

MeshAsset* AssetRegistry::findMeshMutable(MeshHandle handle) {
    const auto it = meshIndex_.find(handle);
    if (it == meshIndex_.end() || it->second >= meshes_.size()) return nullptr;
    ++meshes_[it->second].revision;
    return &meshes_[it->second];
}

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"' || c == '\\') { out.push_back('\\'); out.push_back(c); }
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}

bool saveSceneManifest(const std::string& path, const SceneManifest& manifest, std::string& error) {
    const std::string tmpPath = path + ".tmp";
    std::ostringstream out;
    out.precision(9);
    out << "{\n";
    out << "  \"version\": " << kSceneManifestVersion << ",\n";
    out << "  \"terrainSeed\": " << manifest.terrainSeed << ",\n";
    out << "  \"chunkGridSize\": [" << manifest.chunkGridSize.x << ", "
        << manifest.chunkGridSize.y << ", " << manifest.chunkGridSize.z << "],\n";
    out << "  \"chunkSize\": " << manifest.chunkSize << ",\n";
    out << "  \"voxelSize\": " << manifest.voxelSize << ",\n";
    out << "  \"terrainPreset\": \"" << jsonEscape(manifest.terrainPreset) << "\",\n";
    out << "  \"heightmapPath\": \"" << jsonEscape(manifest.heightmapPath) << "\",\n";
    out << "  \"heightmapMinY\": " << manifest.heightmapMinY << ", \"heightmapMaxY\": "
        << manifest.heightmapMaxY << ",\n";
    out << "  \"csgOps\": [\n";
    for (size_t i = 0; i < manifest.csgOps.size(); ++i) {
        const CsgOp& op = manifest.csgOps[i];
        const char* type = "carveSphere";
        if (op.type == CsgOpType::AddSphere) type = "addSphere";
        else if (op.type == CsgOpType::CarveBox) type = "carveBox";
        else if (op.type == CsgOpType::FlattenPad) type = "flattenPad";
        else if (op.type == CsgOpType::PaintLayer) type = "paintLayer";
        out << "    {\"type\": \"" << type << "\", \"center\": ";
        writeVec3(out, op.center);
        out << ", \"radius\": " << op.radius;
        out << ", \"bmin\": ";
        writeVec3(out, op.bmin);
        out << ", \"bmax\": ";
        writeVec3(out, op.bmax);
        if (op.type == CsgOpType::PaintLayer) {
            out << ", \"layer\": " << op.layer << ", \"strength\": " << op.strength;
        }
        out << "}";
        if (i + 1 < manifest.csgOps.size()) out << ",";
        out << "\n";
    }
    out << "  ],\n";
    out << "  \"instances\": [\n";
    for (size_t i = 0; i < manifest.instances.size(); ++i) {
        const ManifestInstance& inst = manifest.instances[i];
        out << "    {\"id\": \"" << inst.persistentId << "\", \"assetId\": " << inst.assetId
            << ", \"transform\": [";
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) {
                const int index = c * 4 + r;
                if (index > 0) out << ", ";
                out << inst.transform[c][r];
            }
        }
        out << "], \"anchored\": " << (inst.anchored ? "true" : "false");
        out << ", \"materialOverrideId\": " << inst.materialOverrideId;
        if (inst.fractureMaterial != -1 || inst.fractureDensity != 1.0f || inst.fractureSeed != 0 ||
            inst.fractureLockBits != 0 || !inst.fractureStrongHex.empty() ||
            !inst.fractureDenseHex.empty()) {
            out << ", \"fractureMaterial\": " << inst.fractureMaterial
                << ", \"fractureDensity\": " << inst.fractureDensity
                << ", \"fractureSeed\": " << inst.fractureSeed;
            if (inst.fractureLockBits != 0) {
                std::string lockHex;
                uint64_t v = inst.fractureLockBits;
                while (v != 0) {
                    const int d = static_cast<int>(v & 0xFu);
                    lockHex.insert(lockHex.begin(),
                        static_cast<char>(d < 10 ? ('0' + d) : ('a' + d - 10)));
                    v >>= 4;
                }
                out << ", \"fractureLock\": \"" << lockHex << "\"";
            }
            if (!inst.fractureStrongHex.empty()) {
                out << ", \"fractureStrong\": \"" << jsonEscape(inst.fractureStrongHex) << "\"";
            }
            if (!inst.fractureDenseHex.empty()) {
                out << ", \"fractureDense\": \"" << jsonEscape(inst.fractureDenseHex) << "\"";
            }
        }
        if (!inst.breakRecipe.empty()) {
            out << ", \"breakRecipe\": \"" << jsonEscape(inst.breakRecipe) << "\"";
        }
        if (!inst.destructBondsHex.empty()) {
            out << ", \"destructBonds\": \"" << jsonEscape(inst.destructBondsHex) << "\"";
        }
        out << ", \"damage\": " << inst.damage << ", \"health\": " << inst.health
            << ", \"lightExtinguished\": " << (inst.lightExtinguished ? "true" : "false");
        if (!inst.customName.empty() || inst.locked) {
            out << ", \"customName\": \"" << jsonEscape(inst.customName) << "\""
                << ", \"locked\": " << (inst.locked ? "true" : "false");
        }
        if (!inst.group.empty()) {
            out << ", \"group\": \"" << jsonEscape(inst.group) << "\"";
        }
        if (inst.prefabSourceId != 0) {
            out << ", \"prefabSourceId\": \"" << inst.prefabSourceId << "\"";
        }
        if (inst.lightType != 0 || inst.lightLumens > 0.0f || inst.lightKelvin > 0.0f ||
            inst.lightRadius > 0.0f || inst.lightConeDeg > 0.0f || inst.lightFlicker >= 0.0f ||
            !inst.lightCastShadow || inst.lightIesProfile != 0) {
            out << ", \"lightType\": " << inst.lightType
                << ", \"lightLumens\": " << inst.lightLumens
                << ", \"lightKelvin\": " << inst.lightKelvin
                << ", \"lightRadius\": " << inst.lightRadius
                << ", \"lightConeDeg\": " << inst.lightConeDeg
                << ", \"lightFlicker\": " << inst.lightFlicker
                << ", \"lightCastShadow\": " << (inst.lightCastShadow ? "true" : "false");
            if (inst.lightIesProfile != 0) {
                out << ", \"lightIesProfile\": " << inst.lightIesProfile;
            }
        }
        if (inst.decalOwnerPid != 0) {
            out << ", \"decalOwnerPid\": \"" << inst.decalOwnerPid << "\"";
        }
        out << ", \"physicsState\": {\"linearVelocity\": ";
        writeVec3(out, inst.linearVelocity);
        out << ", \"angularVelocity\": ";
        writeVec3(out, inst.angularVelocity);
        out << ", \"sleeping\": " << ((inst.sleeping || !inst.awake) ? "true" : "false");
        out << ", \"awake\": " << (inst.awake ? "true" : "false") << "}}";
        if (i + 1 < manifest.instances.size()) out << ",";
        out << "\n";
    }
    out << "  ],\n";
    out << "  \"customAssets\": [\n";
    for (size_t i = 0; i < manifest.customAssets.size(); ++i) {
        const CustomAssetDecl& a = manifest.customAssets[i];
        out << "    {\"assetId\": " << a.assetId << ", \"sourcePath\": \""
            << jsonEscape(a.sourcePath) << "\", \"metaPath\": \""
            << jsonEscape(a.metaPath) << "\", \"unitScale\": " << a.unitScale << "}";
        if (i + 1 < manifest.customAssets.size()) out << ",";
        out << "\n";
    }
    out << "  ],\n";
    out << "  \"customTextures\": [";
    for (size_t i = 0; i < manifest.customTextures.size(); ++i) {
        if (i > 0) out << ", ";
        out << "\"" << jsonEscape(manifest.customTextures[i]) << "\"";
    }
    out << "],\n";
    out << "  \"materialOverrides\": [\n";
    for (size_t i = 0; i < manifest.materialOverrides.size(); ++i) {
        const MaterialOverride& m = manifest.materialOverrides[i];
        out << "    {\"target\": \"" << jsonEscape(m.target) << "\", \"albedo\": \""
            << jsonEscape(m.albedo) << "\", \"normal\": \"" << jsonEscape(m.normal)
            << "\", \"roughness\": \"" << jsonEscape(m.roughness)
            << "\", \"metallic\": \"" << jsonEscape(m.metallic)
            << "\", \"height\": \"" << jsonEscape(m.height)
            << "\", \"pomScale\": " << m.pomScale << ", \"porosity\": " << m.porosity
            << ", \"triplanarScale\": " << m.triplanarScale
            << ", \"isFoliageOrFabric\": " << (m.isFoliageOrFabric ? "true" : "false") << "}";
        if (i + 1 < manifest.materialOverrides.size()) out << ",";
        out << "\n";
    }
    out << "  ],\n";
    out << "  \"environment\": {\"present\": " << (manifest.hasEnvironment ? "true" : "false")
        << ", \"skyPath\": \"" << jsonEscape(manifest.skyPath) << "\""
        << ", \"shoreTexture\": \"" << jsonEscape(manifest.shoreTexture) << "\""
        << ", \"sunElevation\": " << manifest.sunElevation
        << ", \"sunAzimuth\": " << manifest.sunAzimuth
        << ", \"wetness\": " << manifest.wetness
        << ", \"rainIntensity\": " << manifest.rainIntensity
        << ", \"puddleAmount\": " << manifest.puddleAmount
        << ", \"cloudCoverage\": " << manifest.cloudCoverage
        << ", \"cloudDensity\": " << manifest.cloudDensity
        << ", \"fogDensity\": " << manifest.fogDensity
        << ", \"physicalSky\": " << (manifest.physicalSky ? "true" : "false")
        << ", \"fogStartDist\": " << manifest.fogStartDist
        << ", \"sunIntensity\": " << manifest.sunIntensity
        << ", \"volumetricDensity\": " << manifest.volumetricDensity;
    if (!manifest.primaryGroundTexture.empty()) {
        out << ", \"primaryGroundTexture\": \"" << jsonEscape(manifest.primaryGroundTexture) << "\"";
    }
    if (manifest.exposureKey > 0.0f) {
        out << ", \"exposureKey\": " << manifest.exposureKey;
    }
    out << "},\n";
    if (!manifest.roads.empty()) {
        out << "  \"roads\": [";
        for (size_t i = 0; i < manifest.roads.size(); ++i) {
            const RoadDecl& r = manifest.roads[i];
            out << (i == 0 ? "\n" : ",\n") << "    {\"name\": \"" << jsonEscape(r.name)
                << "\", \"surface\": \"" << jsonEscape(r.surface) << "\", \"surfaceAsset\": " << r.surfaceAsset << ", \"width\": " << r.width
                << ", \"uvMeters\": " << r.uvMeters << ", \"points\": [";
            for (size_t k = 0; k < r.points.size(); ++k) {
                out << (k == 0 ? "" : ", ") << "[" << r.points[k].x << ", " << r.points[k].y << "]";
            }
            out << "]}";
        }
        out << "\n  ],\n";
    }
    if (!manifest.dressing.empty()) {
        out << "  \"dressing\": [";
        for (size_t i = 0; i < manifest.dressing.size(); ++i) {
            const DressingDecl& d = manifest.dressing[i];
            out << (i == 0 ? "\n" : ",\n") << "    {\"asset\": \"" << jsonEscape(d.asset) << "\", \"at\": ["
                << d.at.x << ", " << d.at.y << "]";
            if (d.line) out << ", \"to\": [" << d.to.x << ", " << d.to.y << "]";
            out << ", \"yaw\": " << d.yaw << ", \"scale\": " << d.scale << ", \"height\": " << d.height
                << ", \"sink\": " << d.sink << ", \"lift\": " << d.lift << ", \"pitch\": " << d.pitch << ", \"above\": " << d.above
                << ", \"solid\": " << (d.solid ? "true" : "false");
            if (d.middle > -1e5f) out << ", \"middle\": " << d.middle;
            for (size_t p = 0; p < d.parts.size(); ++p) {
                const DressingPart& q = d.parts[p];
                out << (p == 0 ? ", \"parts\": [" : ", ") << "{\"asset\": \"" << jsonEscape(q.asset)
                    << "\", \"offset\": [" << q.offset.x << ", " << q.offset.y << ", " << q.offset.z
                    << "], \"yaw\": " << q.yaw << "}" << (p + 1u == d.parts.size() ? "]" : "");
            }
            out << "}";
        }
        out << "\n  ],\n";
    }
    if (!manifest.people.empty()) {
        out << "  \"people\": [";
        for (size_t i = 0; i < manifest.people.size(); ++i) {
            const PersonDecl& p = manifest.people[i];
            out << (i == 0 ? "\n" : ",\n") << "    {\"role\": \"" << jsonEscape(p.role) << "\", \"model\": \""
                << jsonEscape(p.model) << "\", \"name\": \"" << jsonEscape(p.name) << "\", \"about\": \""
                << jsonEscape(p.about) << "\", \"at\": [" << p.at.x << ", " << p.at.y << "], \"yaw\": " << p.yaw
                << ", \"roam\": " << p.roam;
            if (p.floor > -1e5f) out << ", \"floor\": " << p.floor;
            for (size_t k = 0; k < p.path.size(); ++k) {
                out << (k == 0 ? ", \"path\": [" : ", ") << "[" << p.path[k].x << ", " << p.path[k].y << "]"
                    << (k + 1u == p.path.size() ? "]" : "");
            }
            out << "}";
        }
        out << "\n  ],\n";
    }
    out << "  \"playerPose\": {\"present\": " << (manifest.playerPose.present ? "true" : "false")
        << ", \"position\": ";
    writeVec3(out, manifest.playerPose.position);
    out << ", \"yaw\": " << manifest.playerPose.yaw
        << ", \"pitch\": " << manifest.playerPose.pitch
        << ", \"mode\": \"" << jsonEscape(manifest.playerPose.mode) << "\"},\n";
    std::string text = out.str();
    std::string hashed = text;
    hashed += "}\n";
    const uint64_t checksum = manifestTextHash(hashed.data(), hashed.size());
    char checksumLine[48];
    std::snprintf(checksumLine, sizeof(checksumLine), "  \"checksum\": \"%016llx\"\n",
        static_cast<unsigned long long>(checksum));
    text += checksumLine;
    text += "}\n";
    {
        std::ofstream file(tmpPath, std::ios::binary | std::ios::trunc);
        if (!file) {
            error = "cannot open manifest temp file for writing: " + tmpPath;
            return false;
        }
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        file.close();
        if (!file) {
            error = "failed while writing manifest: " + tmpPath;
            std::error_code ecRemove;
            std::filesystem::remove(tmpPath, ecRemove);
            return false;
        }
    }
    std::error_code ec;
    const auto tmpSize = std::filesystem::file_size(tmpPath, ec);
    if (ec || tmpSize < 8) {
        error = "manifest temp verification failed: " + tmpPath;
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    // Read the temp file back through the loader before publishing it; a write
    // or truncation problem fails the save while the previous manifest stays
    // intact at the destination.
    SceneManifest verify;
    std::string verifyError;
    if (!loadSceneManifest(tmpPath, verify, verifyError)) {
        error = "manifest read-back failed: " + verifyError;
        std::error_code ecRemove;
        std::filesystem::remove(tmpPath, ecRemove);
        return false;
    }
    if (verify.instances.size() != manifest.instances.size() ||
        verify.csgOps.size() != manifest.csgOps.size() ||
        verify.terrainSeed != manifest.terrainSeed) {
        error = "manifest read-back mismatch";
        std::error_code ecRemove;
        std::filesystem::remove(tmpPath, ecRemove);
        return false;
    }
#ifdef _WIN32
    const std::wstring tmpW = std::filesystem::path(tmpPath).wstring();
    const std::wstring dstW = std::filesystem::path(path).wstring();
    if (!MoveFileExW(tmpW.c_str(), dstW.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const unsigned long code = static_cast<unsigned long>(GetLastError());
        error = "manifest atomic replace failed (" + std::to_string(code) + "): " + path;
        std::error_code ecRemove;
        std::filesystem::remove(tmpPath, ecRemove);
        return false;
    }
#else
    std::filesystem::rename(tmpPath, path, ec);
    if (ec) {
        error = "manifest atomic replace failed: " + ec.message();
        std::error_code ecRemove;
        std::filesystem::remove(tmpPath, ecRemove);
        return false;
    }
#endif
    return true;
}

bool loadSceneManifest(const std::string& path, SceneManifest& manifest, std::string& error) {
    std::string text;
    if (!readTextFile(path, text, error)) {
        return false;
    }
    if (!verifyManifestChecksum(path, text, error)) {
        return false;
    }
    JsonValue root;
    JsonParser parser(text);
    if (!parser.parse(root, error) || !root.isObject()) {
        if (error.empty()) error = "manifest root must be an object";
        return false;
    }
    const JsonValue* versionValue = root.find("version");
    if (versionValue == nullptr || !versionValue->isNumber()) {
        error = "manifest missing numeric version: " + path;
        return false;
    }
    const int version = static_cast<int>(versionValue->number);
    if (version < 1 || version > kSceneManifestVersion) {
        error = "unsupported manifest version " + std::to_string(version) + ": " + path;
        return false;
    }
    SceneManifest loaded;
    loaded.terrainSeed = static_cast<int>(jsonNumber(root.find("terrainSeed"), loaded.terrainSeed));
    if (const JsonValue* grid = root.find("chunkGridSize")) {
        if (grid->isArray() && grid->array.size() == 3 &&
            grid->array[0].isNumber() && grid->array[1].isNumber() && grid->array[2].isNumber()) {
            loaded.chunkGridSize = glm::ivec3(static_cast<int>(grid->array[0].number),
                static_cast<int>(grid->array[1].number), static_cast<int>(grid->array[2].number));
        }
    }
    loaded.chunkSize = static_cast<int>(jsonNumber(root.find("chunkSize"), loaded.chunkSize));
    loaded.voxelSize = static_cast<float>(jsonNumber(root.find("voxelSize"), loaded.voxelSize));
    loaded.terrainPreset = jsonString(root.find("terrainPreset"), loaded.terrainPreset);
    loaded.heightmapPath = jsonString(root.find("heightmapPath"), "");
    loaded.heightmapMinY = static_cast<float>(jsonNumber(root.find("heightmapMinY"), loaded.heightmapMinY));
    loaded.heightmapMaxY = static_cast<float>(jsonNumber(root.find("heightmapMaxY"), loaded.heightmapMaxY));
    if (const JsonValue* ops = root.find("csgOps"); ops && ops->isArray()) {
        for (const JsonValue& item : ops->array) {
            if (!item.isObject()) continue;
            CsgOp op;
            const std::string type = jsonString(item.find("type"), "carveSphere");
            if (type == "addSphere") op.type = CsgOpType::AddSphere;
            else if (type == "carveBox") op.type = CsgOpType::CarveBox;
            else if (type == "flattenPad") op.type = CsgOpType::FlattenPad;
            else if (type == "paintLayer") op.type = CsgOpType::PaintLayer;
            else op.type = CsgOpType::CarveSphere;
            readVec3(item.find("center"), op.center);
            op.radius = static_cast<float>(jsonNumber(item.find("radius"), 0.0));
            readVec3(item.find("bmin"), op.bmin);
            readVec3(item.find("bmax"), op.bmax);
            op.layer = static_cast<int>(jsonNumber(item.find("layer"), 0.0));
            op.strength = static_cast<float>(jsonNumber(item.find("strength"), 1.0));
            loaded.csgOps.push_back(op);
        }
    }
    if (const JsonValue* instances = root.find("instances"); instances && instances->isArray()) {
        for (const JsonValue& item : instances->array) {
            if (!item.isObject()) continue;
            ManifestInstance inst;
            const std::string idText = jsonString(item.find("id"), "0");
            inst.persistentId = static_cast<uint64_t>(std::strtoull(idText.c_str(), nullptr, 10));
            inst.assetId = static_cast<AssetID>(jsonNumber(item.find("assetId"), 0.0));
            if (const JsonValue* tr = item.find("transform"); tr && tr->isArray() && tr->array.size() == 16) {
                int idx = 0;
                for (int c = 0; c < 4; ++c) {
                    for (int r = 0; r < 4; ++r) {
                        inst.transform[c][r] = static_cast<float>(tr->array[idx++].number);
                    }
                }
            }
            inst.anchored = jsonBool(item.find("anchored"), false);
            inst.materialOverrideId = static_cast<int>(jsonNumber(item.find("materialOverrideId"), -1.0));
            inst.fractureMaterial = static_cast<int>(jsonNumber(item.find("fractureMaterial"), -1.0));
            inst.fractureDensity = static_cast<float>(jsonNumber(item.find("fractureDensity"), 1.0));
            inst.fractureSeed = static_cast<uint32_t>(jsonNumber(item.find("fractureSeed"), 0.0));
            {
                const std::string lockHex = jsonString(item.find("fractureLock"), "");
                uint64_t bits = 0;
                for (char c : lockHex) {
                    int d = -1;
                    if (c >= '0' && c <= '9') d = c - '0';
                    else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                    else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
                    if (d < 0) break;
                    bits = (bits << 4) | static_cast<uint64_t>(d);
                }
                inst.fractureLockBits = bits;
                inst.fractureStrongHex = jsonString(item.find("fractureStrong"), "");
                inst.fractureDenseHex = jsonString(item.find("fractureDense"), "");
            }
            inst.destructBondsHex = jsonString(item.find("destructBonds"), "");
            inst.breakRecipe = jsonString(item.find("breakRecipe"), "");
            inst.damage = static_cast<float>(jsonNumber(item.find("damage"), 0.0));
            inst.health = static_cast<int>(jsonNumber(item.find("health"), -1.0));
            inst.lightExtinguished = jsonBool(item.find("lightExtinguished"), false);
            inst.customName = jsonString(item.find("customName"), "");
            inst.group = jsonString(item.find("group"), "");
            inst.prefabSourceId = std::strtoull(
                jsonString(item.find("prefabSourceId"), "0").c_str(), nullptr, 10);
            inst.locked = jsonBool(item.find("locked"), false);
            inst.lightType = static_cast<int>(jsonNumber(item.find("lightType"), 0.0));
            inst.lightLumens = static_cast<float>(jsonNumber(item.find("lightLumens"), 0.0));
            inst.lightKelvin = static_cast<float>(jsonNumber(item.find("lightKelvin"), 0.0));
            inst.lightRadius = static_cast<float>(jsonNumber(item.find("lightRadius"), 0.0));
            inst.lightConeDeg = static_cast<float>(jsonNumber(item.find("lightConeDeg"), 0.0));
            inst.lightFlicker = static_cast<float>(jsonNumber(item.find("lightFlicker"), -1.0));
            inst.lightCastShadow = jsonBool(item.find("lightCastShadow"), true);
            inst.lightIesProfile = static_cast<int>(jsonNumber(item.find("lightIesProfile"), 0.0));
            inst.decalOwnerPid = std::strtoull(
                jsonString(item.find("decalOwnerPid"), "0").c_str(), nullptr, 10);
            if (const JsonValue* ps = item.find("physicsState"); ps && ps->isObject()) {
                readVec3(ps->find("linearVelocity"), inst.linearVelocity);
                readVec3(ps->find("angularVelocity"), inst.angularVelocity);
                if (ps->find("sleeping") && ps->find("sleeping")->isBool()) {
                    inst.sleeping = ps->find("sleeping")->boolean;
                    inst.awake = !inst.sleeping;
                } else {
                    inst.awake = jsonBool(ps->find("awake"), true);
                    inst.sleeping = !inst.awake;
                }
            }
            loaded.instances.push_back(inst);
        }
    }
    if (const JsonValue* assets = root.find("customAssets"); assets && assets->isArray()) {
        for (const JsonValue& item : assets->array) {
            if (!item.isObject()) continue;
            CustomAssetDecl a;
            a.assetId = static_cast<AssetID>(jsonNumber(item.find("assetId"), 0.0));
            a.sourcePath = jsonString(item.find("sourcePath"), "");
            a.metaPath = jsonString(item.find("metaPath"), "");
            a.unitScale = static_cast<float>(jsonNumber(item.find("unitScale"), 1.0));
            loaded.customAssets.push_back(std::move(a));
        }
    }
    if (const JsonValue* textures = root.find("customTextures"); textures && textures->isArray()) {
        for (const JsonValue& item : textures->array) {
            if (item.isString()) loaded.customTextures.push_back(item.string);
        }
    }
    if (const JsonValue* overrides = root.find("materialOverrides"); overrides && overrides->isArray()) {
        for (const JsonValue& item : overrides->array) {
            if (!item.isObject()) continue;
            MaterialOverride m;
            m.target = jsonString(item.find("target"), "");
            m.albedo = jsonString(item.find("albedo"), "");
            m.normal = jsonString(item.find("normal"), "");
            m.roughness = jsonString(item.find("roughness"), "");
            m.metallic = jsonString(item.find("metallic"), "");
            m.height = jsonString(item.find("height"), "");
            m.pomScale = static_cast<float>(jsonNumber(item.find("pomScale"), -1.0));
            m.porosity = static_cast<float>(jsonNumber(item.find("porosity"), -1.0));
            m.triplanarScale = static_cast<float>(jsonNumber(item.find("triplanarScale"), -1.0));
            m.isFoliageOrFabric = jsonBool(item.find("isFoliageOrFabric"), false);
            loaded.materialOverrides.push_back(std::move(m));
        }
    }
    if (const JsonValue* env = root.find("environment"); env && env->isObject()) {
        loaded.hasEnvironment = jsonBool(env->find("present"), false);
        loaded.skyPath = jsonString(env->find("skyPath"), "");
        loaded.shoreTexture = jsonString(env->find("shoreTexture"), "");
        loaded.sunElevation = static_cast<float>(jsonNumber(env->find("sunElevation"), 0.0));
        loaded.sunAzimuth = static_cast<float>(jsonNumber(env->find("sunAzimuth"), 0.0));
        loaded.wetness = static_cast<float>(jsonNumber(env->find("wetness"), 0.0));
        loaded.rainIntensity = static_cast<float>(jsonNumber(env->find("rainIntensity"), 0.0));
        loaded.puddleAmount = static_cast<float>(jsonNumber(env->find("puddleAmount"), 0.0));
        loaded.cloudCoverage = static_cast<float>(jsonNumber(env->find("cloudCoverage"), 0.0));
        loaded.cloudDensity = static_cast<float>(jsonNumber(env->find("cloudDensity"), 0.0));
        loaded.fogDensity = static_cast<float>(jsonNumber(env->find("fogDensity"), 0.0));
        loaded.physicalSky = jsonBool(env->find("physicalSky"), false);
        loaded.fogStartDist = static_cast<float>(jsonNumber(env->find("fogStartDist"), 18.0));
        loaded.sunIntensity = static_cast<float>(jsonNumber(env->find("sunIntensity"), 0.0));
        loaded.volumetricDensity = static_cast<float>(jsonNumber(env->find("volumetricDensity"), 0.0));
        loaded.primaryGroundTexture = jsonString(env->find("primaryGroundTexture"), "");
        loaded.exposureKey = static_cast<float>(jsonNumber(env->find("exposureKey"), 0.0));
    }
    if (const JsonValue* roads = root.find("roads"); roads && roads->isArray()) {
        for (const JsonValue& item : roads->array) {
            if (!item.isObject()) continue;
            RoadDecl r;
            r.name = jsonString(item.find("name"), "road");
            r.surface = jsonString(item.find("surface"), "");
            r.surfaceAsset = static_cast<AssetID>(jsonNumber(item.find("surfaceAsset"), 0.0));
            r.width = static_cast<float>(jsonNumber(item.find("width"), r.width));
            r.uvMeters = static_cast<float>(jsonNumber(item.find("uvMeters"), r.uvMeters));
            if (const JsonValue* pts = item.find("points"); pts && pts->isArray()) {
                for (const JsonValue& p : pts->array) {
                    if (!p.isArray() || p.array.size() < 2u) continue;
                    r.points.emplace_back(static_cast<float>(jsonNumber(&p.array[0], 0.0)),
                        static_cast<float>(jsonNumber(&p.array[1], 0.0)));
                }
            }
            if (r.points.size() >= 2u) loaded.roads.push_back(std::move(r));
        }
    }
    if (const JsonValue* list = root.find("dressing"); list && list->isArray()) {
        const auto readPoint = [](const JsonValue* p, glm::vec2& v) {
            if (p == nullptr || !p->isArray() || p->array.size() < 2u) return false;
            v = glm::vec2(static_cast<float>(jsonNumber(&p->array[0], 0.0)),
                static_cast<float>(jsonNumber(&p->array[1], 0.0)));
            return true;
        };
        for (const JsonValue& item : list->array) {
            if (!item.isObject()) continue;
            DressingDecl d;
            d.asset = jsonString(item.find("asset"), "");
            if (d.asset.empty() || !readPoint(item.find("at"), d.at)) continue;
            d.line = readPoint(item.find("to"), d.to);
            d.yaw = static_cast<float>(jsonNumber(item.find("yaw"), d.yaw));
            d.scale = static_cast<float>(jsonNumber(item.find("scale"), d.scale));
            d.height = static_cast<float>(jsonNumber(item.find("height"), d.height));
            d.sink = static_cast<float>(jsonNumber(item.find("sink"), d.sink));
            d.lift = static_cast<float>(jsonNumber(item.find("lift"), d.lift));
            d.pitch = static_cast<float>(jsonNumber(item.find("pitch"), d.pitch));
            d.above = static_cast<float>(jsonNumber(item.find("above"), d.above));
            d.middle = static_cast<float>(jsonNumber(item.find("middle"), d.middle));
            d.solid = jsonBool(item.find("solid"), d.solid);
            if (const JsonValue* parts = item.find("parts"); parts && parts->isArray()) {
                for (const JsonValue& q : parts->array) {
                    if (!q.isObject()) continue;
                    DressingPart part;
                    part.asset = jsonString(q.find("asset"), "");
                    readVec3(q.find("offset"), part.offset);
                    part.yaw = static_cast<float>(jsonNumber(q.find("yaw"), 0.0));
                    if (!part.asset.empty()) d.parts.push_back(std::move(part));
                }
            }
            loaded.dressing.push_back(std::move(d));
        }
    }
    if (const JsonValue* list = root.find("people"); list && list->isArray()) {
        const auto readPoint = [](const JsonValue* p, glm::vec2& v) {
            if (p == nullptr || !p->isArray() || p->array.size() < 2u) return false;
            v = glm::vec2(static_cast<float>(jsonNumber(&p->array[0], 0.0)),
                static_cast<float>(jsonNumber(&p->array[1], 0.0)));
            return true;
        };
        for (const JsonValue& item : list->array) {
            PersonDecl p;
            if (!item.isObject() || !readPoint(item.find("at"), p.at)) continue;
            p.role = jsonString(item.find("role"), p.role);
            p.model = jsonString(item.find("model"), "");
            p.name = jsonString(item.find("name"), "");
            p.about = jsonString(item.find("about"), "");
            p.floor = static_cast<float>(jsonNumber(item.find("floor"), p.floor));
            p.yaw = static_cast<float>(jsonNumber(item.find("yaw"), p.yaw));
            p.roam = static_cast<float>(jsonNumber(item.find("roam"), p.roam));
            if (const JsonValue* path = item.find("path"); path && path->isArray()) {
                for (const JsonValue& q : path->array) {
                    glm::vec2 v(0.0f);
                    if (readPoint(&q, v)) p.path.push_back(v);
                }
            }
            loaded.people.push_back(std::move(p));
        }
    }
    if (const JsonValue* pose = root.find("playerPose"); pose && pose->isObject()) {
        loaded.playerPose.present = jsonBool(pose->find("present"), true);
        readVec3(pose->find("position"), loaded.playerPose.position);
        loaded.playerPose.yaw = static_cast<float>(jsonNumber(pose->find("yaw"), 0.0));
        loaded.playerPose.pitch = static_cast<float>(jsonNumber(pose->find("pitch"), 0.0));
        loaded.playerPose.mode = jsonString(pose->find("mode"), "fly");
    }
    manifest = std::move(loaded);
    return true;
}

uint64_t sceneManifestHash(const SceneManifest& manifest) {
    uint64_t h = 1469598103934665603ull;
    auto mixByte = [&](uint8_t b) {
        h ^= b;
        h *= 1099511628211ull;
    };
    auto mixU32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) mixByte(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    };
    auto mixFloat = [&](float f) {
        uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        mixU32(bits);
    };
    auto mixVec3 = [&](const glm::vec3& v) {
        mixFloat(v.x); mixFloat(v.y); mixFloat(v.z);
    };
    auto mixMat4 = [&](const glm::mat4& m) {
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) mixFloat(m[c][r]);
        }
    };
    mixU32(static_cast<uint32_t>(manifest.terrainSeed));
    mixU32(static_cast<uint32_t>(manifest.chunkGridSize.x));
    mixU32(static_cast<uint32_t>(manifest.chunkGridSize.y));
    mixU32(static_cast<uint32_t>(manifest.chunkGridSize.z));
    mixU32(static_cast<uint32_t>(manifest.chunkSize));
    mixFloat(manifest.voxelSize);
    for (char c : manifest.terrainPreset) {
        mixByte(static_cast<uint8_t>(c));
    }
    mixByte(0u);
    for (char c : manifest.heightmapPath) {
        mixByte(static_cast<uint8_t>(c));
    }
    mixByte(0u);
    mixFloat(manifest.heightmapMinY);
    mixFloat(manifest.heightmapMaxY);
    mixU32(static_cast<uint32_t>(manifest.csgOps.size()));
    for (const CsgOp& op : manifest.csgOps) {
        mixU32(static_cast<uint32_t>(op.type));
        mixVec3(op.center);
        mixFloat(op.radius);
        mixVec3(op.bmin);
        mixVec3(op.bmax);
        mixU32(static_cast<uint32_t>(op.layer));
        mixFloat(op.strength);
    }
    mixU32(static_cast<uint32_t>(manifest.instances.size()));
    for (const ManifestInstance& inst : manifest.instances) {
        mixU32(inst.assetId);
        mixMat4(inst.transform);
        mixVec3(inst.linearVelocity);
        mixVec3(inst.angularVelocity);
        mixByte((inst.awake && !inst.sleeping) ? 1u : 0u);
        mixByte(inst.anchored ? 1u : 0u);
        mixU32(static_cast<uint32_t>(inst.materialOverrideId));
        if (inst.fractureMaterial != -1 || inst.fractureDensity != 1.0f || inst.fractureSeed != 0 ||
            inst.fractureLockBits != 0 || !inst.fractureStrongHex.empty() ||
            !inst.fractureDenseHex.empty()) {
            mixByte(4u);
            mixU32(static_cast<uint32_t>(inst.fractureMaterial));
            mixFloat(inst.fractureDensity);
            mixU32(inst.fractureSeed);
            mixU32(static_cast<uint32_t>(inst.fractureLockBits & 0xFFFFFFFFull));
            mixU32(static_cast<uint32_t>(inst.fractureLockBits >> 32));
            for (char c : inst.fractureStrongHex) mixByte(static_cast<uint8_t>(c));
            mixByte(0u);
            for (char c : inst.fractureDenseHex) mixByte(static_cast<uint8_t>(c));
            mixByte(0u);
        }
        if (!inst.group.empty()) {
            mixByte(1u);
            for (char c : inst.group) mixByte(static_cast<uint8_t>(c));
            mixByte(0u);
        }
        if (inst.prefabSourceId != 0) {
            mixByte(2u);
            mixU32(static_cast<uint32_t>(inst.prefabSourceId & 0xFFFFFFFFull));
            mixU32(static_cast<uint32_t>(inst.prefabSourceId >> 32));
        }
        if (inst.lightType != 0 || inst.lightLumens > 0.0f || inst.lightKelvin > 0.0f ||
            inst.lightRadius > 0.0f || inst.lightConeDeg > 0.0f || inst.lightFlicker >= 0.0f ||
            !inst.lightCastShadow || inst.lightIesProfile != 0) {
            mixByte(3u);
            mixU32(static_cast<uint32_t>(inst.lightType));
            mixFloat(inst.lightLumens);
            mixFloat(inst.lightKelvin);
            mixFloat(inst.lightRadius);
            mixFloat(inst.lightConeDeg);
            mixFloat(inst.lightFlicker);
            mixByte(inst.lightCastShadow ? 1u : 0u);
            mixU32(static_cast<uint32_t>(inst.lightIesProfile));
        }
        if (inst.decalOwnerPid != 0) {
            mixByte(7u);
            mixU32(static_cast<uint32_t>(inst.decalOwnerPid & 0xFFFFFFFFull));
            mixU32(static_cast<uint32_t>(inst.decalOwnerPid >> 32));
        }
        for (char c : inst.breakRecipe) mixByte(static_cast<uint8_t>(c));
        if (!inst.destructBondsHex.empty()) {
            mixByte(5u);
            for (char c : inst.destructBondsHex) mixByte(static_cast<uint8_t>(c));
            mixByte(0u);
        }
    }
    mixU32(static_cast<uint32_t>(manifest.customAssets.size()));
    for (const CustomAssetDecl& a : manifest.customAssets) {
        mixU32(a.assetId);
        for (char c : a.sourcePath) mixByte(static_cast<uint8_t>(c));
        for (char c : a.metaPath) mixByte(static_cast<uint8_t>(c));
        mixFloat(a.unitScale);
    }
    mixU32(static_cast<uint32_t>(manifest.customTextures.size()));
    for (const std::string& t : manifest.customTextures) {
        for (char c : t) mixByte(static_cast<uint8_t>(c));
    }
    mixU32(static_cast<uint32_t>(manifest.materialOverrides.size()));
    for (const MaterialOverride& m : manifest.materialOverrides) {
        for (char c : m.target) mixByte(static_cast<uint8_t>(c));
        for (char c : m.albedo) mixByte(static_cast<uint8_t>(c));
        for (char c : m.normal) mixByte(static_cast<uint8_t>(c));
        for (char c : m.roughness) mixByte(static_cast<uint8_t>(c));
        for (char c : m.metallic) mixByte(static_cast<uint8_t>(c));
        for (char c : m.height) mixByte(static_cast<uint8_t>(c));
        mixFloat(m.pomScale); mixFloat(m.porosity); mixFloat(m.triplanarScale);
        mixByte(m.isFoliageOrFabric ? 1u : 0u);
    }
    mixByte(manifest.hasEnvironment ? 1u : 0u);
    for (char c : manifest.skyPath) mixByte(static_cast<uint8_t>(c));
    for (char c : manifest.shoreTexture) mixByte(static_cast<uint8_t>(c));
    mixFloat(manifest.sunElevation);
    mixFloat(manifest.sunAzimuth);
    mixFloat(manifest.wetness);
    mixFloat(manifest.rainIntensity);
    mixFloat(manifest.puddleAmount);
    mixFloat(manifest.cloudCoverage);
    mixFloat(manifest.cloudDensity);
    mixFloat(manifest.fogDensity);
    // Optional look fields are hashed only when non-default so older manifests keep their hash.
    if (manifest.physicalSky) mixByte(1u);
    if (manifest.fogStartDist != 18.0f) mixFloat(manifest.fogStartDist);
    if (manifest.sunIntensity > 0.0f) mixFloat(manifest.sunIntensity);
    if (manifest.volumetricDensity > 0.0f) mixFloat(manifest.volumetricDensity);
    for (const RoadDecl& r : manifest.roads) {
        for (char ch : r.name) mixByte(static_cast<uint8_t>(ch));
        for (char ch : r.surface) mixByte(static_cast<uint8_t>(ch));
        mixFloat(static_cast<float>(r.surfaceAsset));
        mixFloat(r.width);
        mixFloat(r.uvMeters);
        for (const glm::vec2& p : r.points) {
            mixFloat(p.x);
            mixFloat(p.y);
        }
    }
    for (const DressingDecl& d : manifest.dressing) {
        for (char ch : d.asset) mixByte(static_cast<uint8_t>(ch));
        for (float v : {d.at.x, d.at.y, d.to.x, d.to.y, d.yaw, d.scale, d.height, d.sink, d.above, d.lift, d.pitch, d.middle}) mixFloat(v);
        mixByte(static_cast<uint8_t>((d.line ? 1u : 0u) | (d.solid ? 2u : 0u)));
        for (const DressingPart& q : d.parts) {
            for (char ch : q.asset) mixByte(static_cast<uint8_t>(ch));
            mixVec3(q.offset);
            mixFloat(q.yaw);
        }
    }
    for (const PersonDecl& p : manifest.people) {
        for (const std::string* s : {&p.role, &p.model, &p.name, &p.about}) {
            for (char ch : *s) mixByte(static_cast<uint8_t>(ch));
        }
        for (float v : {p.at.x, p.at.y, p.floor, p.yaw, p.roam}) mixFloat(v);
        for (const glm::vec2& q : p.path) {
            mixFloat(q.x);
            mixFloat(q.y);
        }
    }
    mixByte(manifest.playerPose.present ? 1u : 0u);
    mixVec3(manifest.playerPose.position);
    mixFloat(manifest.playerPose.yaw);
    mixFloat(manifest.playerPose.pitch);
    for (char c : manifest.playerPose.mode) mixByte(static_cast<uint8_t>(c));
    return h;
}

MeshAsset makeBoxMesh(uint32_t materialIndex) {
    MeshAsset mesh;
    mesh.name = "box";
    mesh.materialIndex = materialIndex;
    const glm::vec3 n[6] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
    };
    const glm::vec3 u[6] = {
        {0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}
    };
    const glm::vec3 v[6] = {
        {0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}
    };
    for (int face = 0; face < 6; ++face) {
        const glm::vec3 c = n[face] * 0.5f;
        const glm::vec3 tu = u[face] * 0.5f;
        const glm::vec3 tv = v[face] * 0.5f;
        const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back(makeVertex(c - tu - tv, n[face], {0, 1}));
        mesh.vertices.push_back(makeVertex(c + tu - tv, n[face], {1, 1}));
        mesh.vertices.push_back(makeVertex(c + tu + tv, n[face], {1, 0}));
        mesh.vertices.push_back(makeVertex(c - tu + tv, n[face], {0, 0}));
        mesh.indices.push_back(base + 0);
        mesh.indices.push_back(base + 1);
        mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base + 0);
        mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base + 3);
    }
    computeBounds(mesh);
    return mesh;
}

MeshAsset makeSphereMesh(uint32_t materialIndex) {
    MeshAsset mesh;
    mesh.name = "sphere";
    mesh.materialIndex = materialIndex;
    const int slices = 16;
    const int stacks = 10;
    const float radius = 0.5f;
    for (int st = 0; st <= stacks; ++st) {
        const float v = static_cast<float>(st) / static_cast<float>(stacks);
        const float phi = v * glm::pi<float>();
        const float y = std::cos(phi);
        const float r = std::sin(phi);
        for (int sl = 0; sl <= slices; ++sl) {
            const float u = static_cast<float>(sl) / static_cast<float>(slices);
            const float theta = u * glm::two_pi<float>();
            const glm::vec3 n(r * std::cos(theta), y, r * std::sin(theta));
            mesh.vertices.push_back(makeVertex(n * radius, n, {u, v}));
        }
    }
    const uint32_t row = static_cast<uint32_t>(slices + 1);
    for (int st = 0; st < stacks; ++st) {
        for (int sl = 0; sl < slices; ++sl) {
            const uint32_t a = static_cast<uint32_t>(st) * row + static_cast<uint32_t>(sl);
            const uint32_t b = a + row;
            mesh.indices.push_back(a);
            mesh.indices.push_back(b);
            mesh.indices.push_back(a + 1);
            mesh.indices.push_back(a + 1);
            mesh.indices.push_back(b);
            mesh.indices.push_back(b + 1);
        }
    }
    computeBounds(mesh);
    return mesh;
}

MeshAsset makeCapsuleMesh(uint32_t materialIndex) {
    MeshAsset mesh;
    mesh.name = "capsule";
    mesh.materialIndex = materialIndex;
    const int slices = 16;
    const int capRings = 4;
    const float radius = 0.35f;
    const float halfHeight = 0.5f;
    struct Ring { float y; float radial; float ny; };
    std::vector<Ring> rings;
    for (int i = 0; i <= capRings; ++i) {
        const float theta = (static_cast<float>(i) / static_cast<float>(capRings)) * (glm::pi<float>() * 0.5f);
        rings.push_back({halfHeight + radius * std::cos(theta), radius * std::sin(theta), std::cos(theta)});
    }
    for (int i = 0; i <= capRings; ++i) {
        const float theta = (glm::pi<float>() * 0.5f) +
            (static_cast<float>(i) / static_cast<float>(capRings)) * (glm::pi<float>() * 0.5f);
        rings.push_back({-halfHeight + radius * std::cos(theta), radius * std::sin(theta), std::cos(theta)});
    }
    for (size_t ri = 0; ri < rings.size(); ++ri) {
        const Ring& ring = rings[ri];
        const float v = static_cast<float>(ri) / static_cast<float>(rings.size() - 1);
        for (int sl = 0; sl <= slices; ++sl) {
            const float u = static_cast<float>(sl) / static_cast<float>(slices);
            const float theta = u * glm::two_pi<float>();
            const float cx = std::cos(theta);
            const float sz = std::sin(theta);
            const glm::vec3 p(ring.radial * cx, ring.y, ring.radial * sz);
            glm::vec3 n(ring.radial * cx, ring.ny, ring.radial * sz);
            if (glm::length(n) < 1e-5f) n = glm::vec3(0.0f, ring.ny < 0.0f ? -1.0f : 1.0f, 0.0f);
            n = glm::normalize(n);
            mesh.vertices.push_back(makeVertex(p, n, {u, v}));
        }
    }
    const uint32_t row = static_cast<uint32_t>(slices + 1);
    for (uint32_t ri = 0; ri + 1 < static_cast<uint32_t>(rings.size()); ++ri) {
        for (int sl = 0; sl < slices; ++sl) {
            const uint32_t a = ri * row + static_cast<uint32_t>(sl);
            const uint32_t b = a + row;
            mesh.indices.push_back(a);
            mesh.indices.push_back(b);
            mesh.indices.push_back(a + 1);
            mesh.indices.push_back(a + 1);
            mesh.indices.push_back(b);
            mesh.indices.push_back(b + 1);
        }
    }
    computeBounds(mesh);
    return mesh;
}

namespace {

void appendBox(MeshAsset& mesh, const glm::vec3& center, const glm::vec3& half,
               float uvScale = 1.0f) {
    struct Face { glm::vec3 n; glm::vec3 u; glm::vec3 v; };
    const Face faces[6] = {
        {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},
        {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
        {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},
        {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
        {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},
        {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
    };
    for (const Face& f : faces) {
        const glm::vec3 c = center + f.n * glm::dot(glm::abs(f.n), half);
        const glm::vec3 tu = f.u * glm::dot(glm::abs(f.u), half);
        const glm::vec3 tv = f.v * glm::dot(glm::abs(f.v), half);
        const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
        const float su = glm::length(tu) * 2.0f * uvScale;
        const float sv = glm::length(tv) * 2.0f * uvScale;
        mesh.vertices.push_back(makeVertex(c - tu - tv, f.n, {0.0f, sv}));
        mesh.vertices.push_back(makeVertex(c + tu - tv, f.n, {su, sv}));
        mesh.vertices.push_back(makeVertex(c + tu + tv, f.n, {su, 0.0f}));
        mesh.vertices.push_back(makeVertex(c - tu + tv, f.n, {0.0f, 0.0f}));
        mesh.indices.push_back(base + 0);
        mesh.indices.push_back(base + 1);
        mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base + 0);
        mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base + 3);
    }
}

void appendQuad(MeshAsset& mesh, const glm::vec3& p0, const glm::vec3& p1,
                const glm::vec3& p2, const glm::vec3& p3, float uvScale = 1.0f) {
    glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
    if (glm::dot(n, n) < 1e-10f) n = glm::vec3(0.0f, 1.0f, 0.0f);
    n = glm::normalize(n);
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    const float u = glm::length(p1 - p0) * uvScale;
    const float v = glm::length(p3 - p0) * uvScale;
    mesh.vertices.push_back(makeVertex(p0, n, {0.0f, v}));
    mesh.vertices.push_back(makeVertex(p1, n, {u, v}));
    mesh.vertices.push_back(makeVertex(p2, n, {u, 0.0f}));
    mesh.vertices.push_back(makeVertex(p3, n, {0.0f, 0.0f}));
    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 1);
    mesh.indices.push_back(base + 2);
    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 2);
    mesh.indices.push_back(base + 3);
}

void appendTriangle(MeshAsset& mesh, const glm::vec3& p0, const glm::vec3& p1,
                    const glm::vec3& p2) {
    glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
    if (glm::dot(n, n) < 1e-10f) n = glm::vec3(0.0f, 1.0f, 0.0f);
    n = glm::normalize(n);
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back(makeVertex(p0, n, {0.0f, 0.0f}));
    mesh.vertices.push_back(makeVertex(p1, n, {1.0f, 0.0f}));
    mesh.vertices.push_back(makeVertex(p2, n, {0.5f, 1.0f}));
    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 1);
    mesh.indices.push_back(base + 2);
}

glm::vec2 planarBoxUv(const glm::vec3& p, const glm::vec3& n, float uvScale) {
    const glm::vec3 an = glm::abs(n);
    if (an.y >= an.x && an.y >= an.z) {
        return {p.x * uvScale, p.z * uvScale};
    }
    if (an.x >= an.z) {
        return {p.z * uvScale, -p.y * uvScale};
    }
    return {p.x * uvScale, -p.y * uvScale};
}

void appendFlatQuad(MeshAsset& mesh, glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3,
                    const glm::vec3& outwardRef, float uvScale) {
    glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
    const glm::vec3 centroid = (p0 + p1 + p2 + p3) * 0.25f;
    if (glm::dot(n, centroid - outwardRef) < 0.0f) {
        std::swap(p1, p3);
        n = -n;
    }
    if (glm::dot(n, n) < 1e-12f) {
        n = centroid - outwardRef;
    }
    n = glm::normalize(n);
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back(makeVertex(p0, n, planarBoxUv(p0, n, uvScale)));
    mesh.vertices.push_back(makeVertex(p1, n, planarBoxUv(p1, n, uvScale)));
    mesh.vertices.push_back(makeVertex(p2, n, planarBoxUv(p2, n, uvScale)));
    mesh.vertices.push_back(makeVertex(p3, n, planarBoxUv(p3, n, uvScale)));
    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 1);
    mesh.indices.push_back(base + 2);
    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 2);
    mesh.indices.push_back(base + 3);
}

void appendFlatTriangle(MeshAsset& mesh, glm::vec3 p0, glm::vec3 p1, glm::vec3 p2,
                        const glm::vec3& outwardRef, float uvScale) {
    glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
    const glm::vec3 centroid = (p0 + p1 + p2) / 3.0f;
    if (glm::dot(n, centroid - outwardRef) < 0.0f) {
        std::swap(p1, p2);
        n = -n;
    }
    if (glm::dot(n, n) < 1e-12f) {
        n = centroid - outwardRef;
    }
    n = glm::normalize(n);
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back(makeVertex(p0, n, planarBoxUv(p0, n, uvScale)));
    mesh.vertices.push_back(makeVertex(p1, n, planarBoxUv(p1, n, uvScale)));
    mesh.vertices.push_back(makeVertex(p2, n, planarBoxUv(p2, n, uvScale)));
    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 1);
    mesh.indices.push_back(base + 2);
}

// Chamfered box: 6 inset faces + 12 edge bevels + 8 corner triangles, all flat
// shaded with world-scale planar UVs (constant texel density in meters).
void appendBeveledBox(MeshAsset& mesh, const glm::vec3& center, const glm::vec3& half,
                      float uvScale, float bevel) {
    const float b = std::clamp(bevel, 0.0f,
        std::min(half.x, std::min(half.y, half.z)) * 0.45f);
    if (b < 1e-4f) {
        appendBox(mesh, center, half, uvScale);
        return;
    }
    for (int axis = 0; axis < 3; ++axis) {
        const int a1 = (axis + 1) % 3;
        const int a2 = (axis + 2) % 3;
        for (int s = -1; s <= 1; s += 2) {
            glm::vec3 c = center;
            c[axis] += static_cast<float>(s) * half[axis];
            glm::vec3 u(0.0f);
            u[a1] = half[a1] - b;
            glm::vec3 v(0.0f);
            v[a2] = half[a2] - b;
            appendFlatQuad(mesh, c - u - v, c + u - v, c + u + v, c - u + v, center, uvScale);
        }
    }
    for (int a = 0; a < 3; ++a) {
        for (int bAx = a + 1; bAx < 3; ++bAx) {
            const int cAx = 3 - a - bAx;
            for (int sa = -1; sa <= 1; sa += 2) {
                for (int sb = -1; sb <= 1; sb += 2) {
                    glm::vec3 edgeA0(0.0f), edgeA1(0.0f), edgeB0(0.0f), edgeB1(0.0f);
                    edgeA0[a] = static_cast<float>(sa) * half[a];
                    edgeA0[bAx] = static_cast<float>(sb) * (half[bAx] - b);
                    edgeB0[a] = static_cast<float>(sa) * (half[a] - b);
                    edgeB0[bAx] = static_cast<float>(sb) * half[bAx];
                    edgeA1 = edgeA0;
                    edgeB1 = edgeB0;
                    edgeA0[cAx] = -(half[cAx] - b);
                    edgeA1[cAx] = half[cAx] - b;
                    edgeB0[cAx] = -(half[cAx] - b);
                    edgeB1[cAx] = half[cAx] - b;
                    appendFlatQuad(mesh, center + edgeA0, center + edgeA1, center + edgeB1,
                        center + edgeB0, center, uvScale);
                }
            }
        }
    }
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sy = -1; sy <= 1; sy += 2) {
            for (int sz = -1; sz <= 1; sz += 2) {
                const float fx = static_cast<float>(sx);
                const float fy = static_cast<float>(sy);
                const float fz = static_cast<float>(sz);
                const glm::vec3 px = center + glm::vec3(fx * half.x, fy * (half.y - b), fz * (half.z - b));
                const glm::vec3 py = center + glm::vec3(fx * (half.x - b), fy * half.y, fz * (half.z - b));
                const glm::vec3 pz = center + glm::vec3(fx * (half.x - b), fy * (half.y - b), fz * half.z);
                appendFlatTriangle(mesh, px, py, pz, center, uvScale);
            }
        }
    }
}

// World-scale UV density per kit material: 1 UV tile = the source texture's
// physical tile size in meters (Poly Haven asset dimensions).
float medievalUvScale(uint32_t materialIndex) {
    switch (materialIndex) {
        case 4u: return 0.5f;        // ashlar_stone: uniform 1 UV = 2.0 m world density
        case 5u: return 1.0f / 1.8f; // aged_oak (old_wood_floor, tightened 3.0 -> 1.8 m repeat)
        case 6u: return 1.0f / 3.0f; // slate_roof (roof_slates_02, 3.0 m)
        case 7u: return 0.5f;        // cobblestone (1 UV = 2.0 m world density)
        default: return 0.5f;
    }
}

// Revolves a bottom-to-top (radius, y) profile around the Y axis with smooth
// profile normals and world-scale UVs. Used for courtyard/brazier props.
void appendLathe(MeshAsset& mesh, const std::vector<glm::vec2>& profile, int segments,
                 float uvScale) {
    if (profile.size() < 2 || segments < 3) {
        return;
    }
    const size_t rings = profile.size();
    std::vector<glm::vec2> profileN(rings);
    float maxRadius = 0.0f;
    for (size_t i = 0; i < rings; ++i) {
        const glm::vec2 prev = profile[i > 0 ? i - 1 : i];
        const glm::vec2 next = profile[i + 1 < rings ? i + 1 : i];
        const glm::vec2 tangent = next - prev;
        glm::vec2 normal(tangent.y, -tangent.x);
        const float len = glm::length(normal);
        profileN[i] = (len > 1e-6f) ? (normal / len) : glm::vec2(1.0f, 0.0f);
        maxRadius = std::max(maxRadius, profile[i].x);
    }
    const float uRepeat = std::max(6.2831853f * maxRadius * uvScale, 0.25f);
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    for (size_t i = 0; i < rings; ++i) {
        const float r = profile[i].x;
        const float y = profile[i].y;
        for (int s = 0; s <= segments; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(segments);
            const float theta = u * 6.2831853f;
            const float c = std::cos(theta);
            const float sn = std::sin(theta);
            glm::vec3 n(profileN[i].x * c, profileN[i].y, profileN[i].x * sn);
            if (glm::dot(n, n) < 1e-8f) {
                n = glm::vec3(0.0f, profileN[i].y < 0.0f ? -1.0f : 1.0f, 0.0f);
            }
            n = glm::normalize(n);
            mesh.vertices.push_back(makeVertex(glm::vec3(r * c, y, r * sn), n,
                {u * uRepeat, y * uvScale}));
        }
    }
    const uint32_t row = static_cast<uint32_t>(segments + 1);
    for (uint32_t i = 0; i + 1 < static_cast<uint32_t>(rings); ++i) {
        if (profile[i].x <= 1e-5f && profile[i + 1].x <= 1e-5f) {
            continue;
        }
        for (int s = 0; s < segments; ++s) {
            const uint32_t a = base + i * row + static_cast<uint32_t>(s);
            const uint32_t b = a + row;
            const uint32_t c = a + 1u;
            const uint32_t d = b + 1u;
            mesh.indices.push_back(a);
            mesh.indices.push_back(b);
            mesh.indices.push_back(c);
            mesh.indices.push_back(c);
            mesh.indices.push_back(b);
            mesh.indices.push_back(d);
        }
    }
}

} // namespace

MeshAsset makeMedievalPieceMesh(const std::string& name, uint32_t materialIndex) {
    MeshAsset mesh;
    mesh.name = name;
    mesh.materialIndex = materialIndex;
    const float uv = medievalUvScale(materialIndex);
    constexpr float kBevel = 0.02f;
    if (name == "stone_foundation") {
        appendBeveledBox(mesh, {0, 0, 0}, {0.93f, 0.50f, 0.93f}, uv, 0.025f);
        appendBeveledBox(mesh, {0, -0.40f, 0}, {1.0f, 0.10f, 1.0f}, uv, 0.02f);
        appendBeveledBox(mesh, {0, 0.42f, 0}, {1.0f, 0.08f, 1.0f}, uv, 0.02f);
    } else if (name == "stone_wall") {
        appendBeveledBox(mesh, {0, 0.04f, 0}, {0.96f, 1.22f, 0.18f}, uv, kBevel);
        appendBeveledBox(mesh, {0, -1.34f, 0}, {1.0f, 0.16f, 0.20f}, uv, kBevel);
        appendBeveledBox(mesh, {0, 1.38f, 0}, {1.0f, 0.12f, 0.20f}, uv, kBevel);
    } else if (name == "stone_wall_door") {
        appendBeveledBox(mesh, {-0.75f, 0, 0}, {0.25f, 1.5f, 0.2f}, uv, kBevel);
        appendBeveledBox(mesh, {0.75f, 0, 0}, {0.25f, 1.5f, 0.2f}, uv, kBevel);
        appendBeveledBox(mesh, {0, 1.1f, 0}, {0.5f, 0.4f, 0.2f}, uv, kBevel);
    } else if (name == "stone_wall_window") {
        appendBeveledBox(mesh, {-0.675f, 0, 0}, {0.325f, 1.5f, 0.2f}, uv, kBevel);
        appendBeveledBox(mesh, {0.675f, 0, 0}, {0.325f, 1.5f, 0.2f}, uv, kBevel);
        appendBeveledBox(mesh, {0, -0.8f, 0}, {0.35f, 0.7f, 0.2f}, uv, kBevel);
        appendBeveledBox(mesh, {0, 1.2f, 0}, {0.35f, 0.3f, 0.2f}, uv, kBevel);
    } else if (name == "stone_pillar") {
        appendBeveledBox(mesh, {0, 0.02f, 0}, {0.16f, 1.34f, 0.16f}, uv, kBevel);
        appendBeveledBox(mesh, {0, -1.41f, 0}, {0.2f, 0.09f, 0.2f}, uv, kBevel);
        appendBeveledBox(mesh, {0, 1.43f, 0}, {0.2f, 0.07f, 0.2f}, uv, kBevel);
    } else if (name == "wood_floor") {
        appendBeveledBox(mesh, {0, 0, 0}, {1.0f, 0.125f, 1.0f}, uv, 0.025f);
    } else if (name == "timber_beam") {
        appendBeveledBox(mesh, {0, 0, 0}, {1.0f, 0.175f, 0.175f}, uv, 0.03f);
    } else if (name == "wood_stairs") {
        const int steps = 10;
        for (int i = 0; i < steps; ++i) {
            const float yTop = -1.5f + (static_cast<float>(i) + 1.0f) * 0.3f;
            const float z0 = -1.0f + static_cast<float>(i) * 0.2f;
            const float z1 = 1.0f;
            const float y0 = -1.5f;
            appendBeveledBox(mesh, {0.0f, (y0 + yTop) * 0.5f, (z0 + z1) * 0.5f},
                {1.0f, (yTop - y0) * 0.5f, (z1 - z0) * 0.5f}, uv, kBevel);
        }
    } else if (name == "roof_slope") {
        const glm::vec3 le0(-1.0f, -0.75f, 1.0f);
        const glm::vec3 le1(-1.0f, -0.75f, -1.0f);
        const glm::vec3 re0(1.0f, -0.75f, 1.0f);
        const glm::vec3 re1(1.0f, -0.75f, -1.0f);
        const glm::vec3 r0(0.0f, 0.75f, 1.0f);
        const glm::vec3 r1(0.0f, 0.75f, -1.0f);
        appendQuad(mesh, le0, r0, r1, le1, uv);
        appendQuad(mesh, re0, re1, r1, r0, uv);
        appendTriangle(mesh, le0, re0, r0);
        appendTriangle(mesh, le1, r1, re1);
        appendQuad(mesh, le0, le1, re1, re0, uv);
        appendBeveledBox(mesh, {0.0f, 0.76f, 0.0f}, {0.10f, 0.05f, 1.02f}, uv, 0.02f);
        // Phase 4 (L1c): beveled eave fascia boards give the roof edge real
        // thickness (24 cm) instead of a knife-edge shell.
        appendBeveledBox(mesh, {-1.015f, -0.78f, 0.0f}, {0.055f, 0.12f, 1.02f}, uv, 0.014f);
        appendBeveledBox(mesh, {1.015f, -0.78f, 0.0f}, {0.055f, 0.12f, 1.02f}, uv, 0.014f);
    } else if (name == "battlement") {
        appendBeveledBox(mesh, {0, -0.175f, 0}, {1.0f, 0.325f, 0.2f}, uv, kBevel);
        for (int i = -1; i <= 1; ++i) {
            appendBeveledBox(mesh, {static_cast<float>(i) * 0.65f, 0.325f, 0},
                {0.2f, 0.175f, 0.2f}, uv, kBevel);
        }
    } else if (name == "cobble_slab") {
        // Subdivided top surface with low-frequency undulation (+-4-8 cm) so the
        // courtyard reads as physical cobble relief, not a dead-flat plane. The
        // bump is windowed to zero at the slab rim so neighbours stay flush.
        const float half = 1.0f;
        const float halfH = 0.06f;
        const int cells = 10;
        const int n = cells + 1;
        auto bumpAt = [&](float x, float z) -> float {
            const float wx = std::max(1.0f - std::pow(std::fabs(x) / half, 4.0f), 0.0f);
            const float wz = std::max(1.0f - std::pow(std::fabs(z) / half, 4.0f), 0.0f);
            const float win = wx * wz;
            const float n1 = std::sin(x * 1.9f + 0.7f) * std::cos(z * 1.6f + 1.3f);
            const float n2 = std::sin(x * 3.7f - z * 2.9f + 2.1f) * 0.45f;
            const float n3 = std::cos(x * 6.1f + z * 5.3f + 0.4f) * 0.18f;
            return (n1 * 0.55f + n2 * 0.30f + n3 * 0.15f) * 0.058f * win;
        };
        auto bumpNormal = [&](float x, float z) -> glm::vec3 {
            const float e = 0.025f;
            const float hL = bumpAt(x - e, z);
            const float hR = bumpAt(x + e, z);
            const float hD = bumpAt(x, z - e);
            const float hU = bumpAt(x, z + e);
            const glm::vec3 nrm(-(hR - hL) / (2.0f * e), 1.0f, -(hU - hD) / (2.0f * e));
            return glm::normalize(nrm);
        };
        const uint32_t topBase = static_cast<uint32_t>(mesh.vertices.size());
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < n; ++i) {
                const float x = -half + 2.0f * half * static_cast<float>(i) / static_cast<float>(cells);
                const float z = -half + 2.0f * half * static_cast<float>(j) / static_cast<float>(cells);
                const float y = halfH + bumpAt(x, z);
                mesh.vertices.push_back(makeVertex(glm::vec3(x, y, z), bumpNormal(x, z),
                    {x * uv, z * uv}));
            }
        }
        for (int j = 0; j < cells; ++j) {
            for (int i = 0; i < cells; ++i) {
                const uint32_t a = topBase + static_cast<uint32_t>(j * n + i);
                const uint32_t b = a + 1u;
                const uint32_t c = a + static_cast<uint32_t>(n);
                const uint32_t d = c + 1u;
                // CCW from above (+Y) so the top surface faces the sky.
                mesh.indices.push_back(a); mesh.indices.push_back(c); mesh.indices.push_back(b);
                mesh.indices.push_back(b); mesh.indices.push_back(c); mesh.indices.push_back(d);
            }
        }
        // Rim skirt (edges are bump-free = halfH) down to the flat base. The rim
        // is subdivided to match the top grid so no T-junctions open the shell.
        const float lo = -halfH;
        const glm::vec3 ctr(0.0f);
        std::vector<glm::vec2> ring;
        ring.reserve(static_cast<size_t>(cells) * 4u);
        for (int i = 0; i < cells; ++i) ring.push_back({-half + 2.0f * half * static_cast<float>(i) / static_cast<float>(cells), -half});
        for (int i = 0; i < cells; ++i) ring.push_back({half, -half + 2.0f * half * static_cast<float>(i) / static_cast<float>(cells)});
        for (int i = 0; i < cells; ++i) ring.push_back({half - 2.0f * half * static_cast<float>(i) / static_cast<float>(cells), half});
        for (int i = 0; i < cells; ++i) ring.push_back({-half, half - 2.0f * half * static_cast<float>(i) / static_cast<float>(cells)});
        for (size_t i = 0; i < ring.size(); ++i) {
            const glm::vec2 a = ring[i];
            const glm::vec2 b = ring[(i + 1u) % ring.size()];
            appendFlatQuad(mesh, {a.x, halfH, a.y}, {b.x, halfH, b.y}, {b.x, lo, b.y},
                {a.x, lo, a.y}, ctr, uv);
        }
        const glm::vec3 bottomCtr(0.0f, lo, 0.0f);
        for (size_t i = 0; i < ring.size(); ++i) {
            const glm::vec2 a = ring[i];
            const glm::vec2 b = ring[(i + 1u) % ring.size()];
            appendTriangle(mesh, bottomCtr, {a.x, lo, a.y}, {b.x, lo, b.y});
        }
    } else if (name == "stone_kerb") {
        // Courtyard edging / threshold curb: 2.0 m x 0.22 m x 0.30 m ashlar block.
        appendBeveledBox(mesh, {0.0f, 0.0f, 0.0f}, {1.0f, 0.11f, 0.15f}, uv, 0.025f);
    } else if (name == "wooden_door") {
        // L8 breakable plank door leaf: 1.0 m x 2.2 m x 0.10 m, origin centre.
        for (int i = 0; i < 4; ++i) {
            const float x = -0.375f + static_cast<float>(i) * 0.25f;
            appendBeveledBox(mesh, {x, 0.0f, 0.0f}, {0.115f, 1.10f, 0.045f}, uv, 0.015f);
        }
        appendBeveledBox(mesh, {0.0f, 0.74f, 0.055f}, {0.47f, 0.055f, 0.018f}, uv, 0.01f);
        appendBeveledBox(mesh, {0.0f, -0.74f, 0.055f}, {0.47f, 0.055f, 0.018f}, uv, 0.01f);
        appendBeveledBox(mesh, {0.0f, 0.0f, 0.055f}, {0.06f, 1.03f, 0.016f}, uv, 0.01f);
        appendBeveledBox(mesh, {0.38f, -0.05f, 0.085f}, {0.035f, 0.10f, 0.035f}, uv, 0.008f);
    } else if (name == "wooden_ladder") {
        // L8 climbable ladder: 0.55 m wide, 3.2 m tall, origin centre.
        appendBeveledBox(mesh, {-0.25f, 0.0f, 0.0f}, {0.035f, 1.60f, 0.035f}, uv, 0.012f);
        appendBeveledBox(mesh, {0.25f, 0.0f, 0.0f}, {0.035f, 1.60f, 0.035f}, uv, 0.012f);
        for (int r = 0; r < 10; ++r) {
            const float y = -1.44f + static_cast<float>(r) * 0.32f;
            appendBeveledBox(mesh, {0.0f, y, 0.0f}, {0.24f, 0.025f, 0.028f}, uv, 0.008f);
        }
    } else if (name == "window_shutters") {
        // Phase 4 (L1c): pair of beveled timber shutters sized for the
        // stone_wall_window opening (0.74 x 0.96 m, 11 cm deep incl. battens).
        for (int s = -1; s <= 1; s += 2) {
            const float cx = static_cast<float>(s) * 0.185f;
            for (int i = 0; i < 3; ++i) {
                const float x = cx + (static_cast<float>(i) - 1.0f) * 0.112f;
                appendBeveledBox(mesh, {x, 0.40f, 0.0f}, {0.053f, 0.48f, 0.028f}, uv, 0.006f);
            }
            appendBeveledBox(mesh, {cx, 0.66f, 0.038f}, {0.16f, 0.045f, 0.018f}, uv, 0.006f);
            appendBeveledBox(mesh, {cx, 0.14f, 0.038f}, {0.16f, 0.045f, 0.018f}, uv, 0.006f);
        }
    } else if (name == "brick_wall") {
        // Phase 4 (L1f): coursed brick wall bay (2.0 m x 3.0 m x 0.36 m), 4 x 8
        // beveled bricks with mortar gaps so the brick break profile has real geometry.
        for (int r = 0; r < 8; ++r) {
            const float y = -1.5f + (static_cast<float>(r) + 0.5f) * 0.375f;
            const float xoff = (r & 1) ? 0.06f : -0.06f;
            for (int c = 0; c < 4; ++c) {
                const float x = -0.75f + static_cast<float>(c) * 0.5f + xoff * 0.25f;
                appendBeveledBox(mesh, {x, y, 0.0f}, {0.235f, 0.172f, 0.18f}, uv, 0.012f);
            }
        }
    } else if (name == "plaster_wall") {
        // Phase 4 (L1f): plaster infill panel (2.0 m x 2.7 m x 0.17 m) with
        // beveled edges and raised top/bottom lath bands.
        appendBeveledBox(mesh, {0.0f, 0.0f, 0.0f}, {0.96f, 1.35f, 0.085f}, uv, 0.02f);
        appendBeveledBox(mesh, {0.0f, 1.18f, 0.0f}, {1.0f, 0.12f, 0.10f}, uv, 0.02f);
        appendBeveledBox(mesh, {0.0f, -1.24f, 0.0f}, {1.0f, 0.12f, 0.10f}, uv, 0.02f);
    } else if (name == "thatch_roof") {
        // Phase 4 (L1f): thatched gable roof bay with thick eave bundles and a
        // rounded ridge roll (35-50 mm bevels).
        const glm::vec3 le0(-1.0f, -0.75f, 1.0f);
        const glm::vec3 le1(-1.0f, -0.75f, -1.0f);
        const glm::vec3 re0(1.0f, -0.75f, 1.0f);
        const glm::vec3 re1(1.0f, -0.75f, -1.0f);
        const glm::vec3 r0(0.0f, 0.75f, 1.0f);
        const glm::vec3 r1(0.0f, 0.75f, -1.0f);
        appendQuad(mesh, le0, r0, r1, le1, uv);
        appendQuad(mesh, re0, re1, r1, r0, uv);
        appendTriangle(mesh, le0, re0, r0);
        appendTriangle(mesh, le1, r1, re1);
        appendQuad(mesh, le0, le1, re1, re0, uv);
        appendBeveledBox(mesh, {-1.02f, -0.72f, 0.0f}, {0.10f, 0.16f, 1.02f}, uv, 0.035f);
        appendBeveledBox(mesh, {1.02f, -0.72f, 0.0f}, {0.10f, 0.16f, 1.02f}, uv, 0.035f);
        appendBeveledBox(mesh, {0.0f, 0.78f, 0.0f}, {0.18f, 0.12f, 1.03f}, uv, 0.05f);
    } else if (name == "glass_pane") {
        // Phase 4 (L1f): small leaded glass pane (0.8 m x 1.0 m x 24 mm).
        appendBeveledBox(mesh, {0.0f, 0.0f, 0.0f}, {0.40f, 0.50f, 0.012f}, uv, 0.004f);
    } else if (name == "banner_cloth") {
        // L6b: wind-driven heraldic banner standing on an oak T-pole (2.86 m tall).
        // Authored centred on the origin like every other kit piece: pole runs from
        // y = -1.43 (ground) to +1.43, crossbar at y = 1.23. The hanging cloth
        // panel carries the cloth material (24) so visibility.vert can sway it with
        // the live wind; the pole, crossbar and finials keep aged oak (5) through
        // per-triangle materials. Cloth spans y = -0.38..+1.17 with a swallowtail
        // bottom cut.
        constexpr uint32_t kClothMat = 24u;
        constexpr uint32_t kWoodMat = 5u;
        const float yBase = -1.43f;
        const int cols = 8;
        const int rows = 10;
        const float topY = 2.60f + yBase;
        const float bottomY = 1.05f + yBase;
        const float halfW = 0.49f;
        std::vector<glm::vec3> grid(static_cast<size_t>((cols + 1) * (rows + 1)));
        for (int r = 0; r <= rows; ++r) {
            for (int c = 0; c <= cols; ++c) {
                const float u = static_cast<float>(c) / cols;
                const float v = static_cast<float>(r) / rows;
                const float x = -halfW + 2.0f * halfW * u;
                const float tail = 0.38f * std::max(0.0f, 1.0f - std::fabs(x) / 0.42f);
                const float y0 = bottomY + tail;
                const float y = y0 + (topY - y0) * v;
                const float fold = 0.02f + 0.018f * std::sin(u * 6.2831853f * 1.5f) *
                    std::sin(v * 3.14159265f);
                grid[static_cast<size_t>(r * (cols + 1) + c)] = glm::vec3(x, y, fold);
            }
        }
        const size_t clothStartTri = mesh.indices.size() / 3u;
        for (int face = 0; face < 2; ++face) {
            const float dir = face == 0 ? 1.0f : -1.0f;
            const uint32_t vbase = static_cast<uint32_t>(mesh.vertices.size());
            for (int r = 0; r <= rows; ++r) {
                for (int c = 0; c <= cols; ++c) {
                    const glm::vec3 base = grid[static_cast<size_t>(r * (cols + 1) + c)];
                    const glm::vec3 p(base.x, base.y, base.z + 0.006f * dir);
                    mesh.vertices.push_back(makeVertex(p, glm::vec3(0.0f, 0.0f, dir),
                        {static_cast<float>(c) / cols, static_cast<float>(r) / rows}));
                }
            }
            for (int r = 0; r < rows; ++r) {
                for (int c = 0; c < cols; ++c) {
                    const uint32_t a = vbase + static_cast<uint32_t>(r * (cols + 1) + c);
                    const uint32_t b = a + 1u;
                    const uint32_t d = a + static_cast<uint32_t>(cols + 1);
                    const uint32_t e = d + 1u;
                    if (face == 0) {
                        mesh.indices.push_back(a); mesh.indices.push_back(b); mesh.indices.push_back(e);
                        mesh.indices.push_back(a); mesh.indices.push_back(e); mesh.indices.push_back(d);
                    } else {
                        mesh.indices.push_back(a); mesh.indices.push_back(e); mesh.indices.push_back(b);
                        mesh.indices.push_back(a); mesh.indices.push_back(d); mesh.indices.push_back(e);
                    }
                }
            }
        }
        const size_t clothEndTri = mesh.indices.size() / 3u;
        mesh.triangleMaterials.resize(clothEndTri, kWoodMat);
        for (size_t t = clothStartTri; t < clothEndTri; ++t) mesh.triangleMaterials[t] = kClothMat;
        appendBeveledBox(mesh, {0.0f, 0.0f, 0.0f}, {0.035f, 1.43f, 0.035f}, uv, 0.008f);
        appendBeveledBox(mesh, {0.0f, 2.66f + yBase, 0.0f}, {0.60f, 0.035f, 0.04f}, uv, 0.008f);
        appendBeveledBox(mesh, {-0.60f, 2.66f + yBase, 0.0f}, {0.05f, 0.05f, 0.05f}, uv, 0.012f);
        appendBeveledBox(mesh, {0.60f, 2.66f + yBase, 0.0f}, {0.05f, 0.05f, 0.05f}, uv, 0.012f);
        appendBeveledBox(mesh, {0.0f, 0.05f + yBase, 0.0f}, {0.14f, 0.05f, 0.14f}, uv, 0.014f);
        mesh.triangleMaterials.resize(mesh.indices.size() / 3u, kWoodMat);
    } else if (name == "climbing_rope") {
        // L6b: hemp climbing rope, 4.5 m tall, 3.4 cm radius with six knots.
        // Authored centred on the origin like every other kit piece: the rope runs
        // from y = -2.25 (ground) to +2.25 on the centre axis.
        const float height = 4.5f;
        const float halfH = height * 0.5f;
        std::vector<glm::vec2> profile;
        profile.push_back({0.0f, -halfH});
        const int steps = 48;
        for (int i = 0; i <= steps; ++i) {
            const float t = static_cast<float>(i) / steps;
            const float y = height * t - halfH;
            float r = 0.034f;
            for (int k = 0; k < 6; ++k) {
                const float ky = -halfH + 0.5f + 0.75f * static_cast<float>(k);
                const float d = (y - ky) / 0.05f;
                r += 0.022f * std::exp(-d * d);
            }
            profile.push_back({r, y});
        }
        profile.push_back({0.0f, halfH});
        appendLathe(mesh, profile, 10, 0.5f);
    } else if (name == "timber_fence") {
        // E21: 1 m post-and-rail fence panel for spline fences. Base sits at y=0 and
        // the length runs along local X so pieces tile edge to edge along a spline.
        appendBeveledBox(mesh, {-0.46f, 0.55f, 0.0f}, {0.045f, 0.55f, 0.045f}, uv, 0.008f);
        appendBeveledBox(mesh, {0.46f, 0.55f, 0.0f}, {0.045f, 0.55f, 0.045f}, uv, 0.008f);
        appendBeveledBox(mesh, {0.0f, 0.86f, 0.0f}, {0.50f, 0.055f, 0.028f}, uv, 0.008f);
        appendBeveledBox(mesh, {0.0f, 0.44f, 0.0f}, {0.50f, 0.055f, 0.028f}, uv, 0.008f);
    } else {
        appendBeveledBox(mesh, {0, 0, 0}, {1.0f, 1.0f, 1.0f}, uv, kBevel);
    }
    computeBounds(mesh);
    return mesh;
}

MeshAsset makeChunkBoxMesh(uint32_t materialIndex, float sx, float sy, float sz,
                           uint32_t interiorMaterialIndex) {
    MeshAsset mesh;
    mesh.name = "chunk_box";
    mesh.materialIndex = materialIndex;
    const float uv = (materialIndex == 5u) ? (1.0f / 1.8f)
        : (materialIndex == 6u ? (1.0f / 3.0f) : 0.5f);
    const float bevel = std::min(0.028f, std::min(sx, std::min(sy, sz)) * 0.16f);
    appendBeveledBox(mesh, glm::vec3(0.0f), glm::vec3(sx * 0.5f, sy * 0.5f, sz * 0.5f), uv, bevel);
    computeBounds(mesh);
    if (interiorMaterialIndex != 0xFFFFFFFFu && !mesh.indices.empty()) {
        const size_t triCount = mesh.indices.size() / 3u;
        mesh.triangleMaterials.resize(triCount);
        for (size_t t = 0; t < triCount; ++t) {
            const Vertex& a = mesh.vertices[mesh.indices[t * 3u]];
            const Vertex& b = mesh.vertices[mesh.indices[t * 3u + 1u]];
            const Vertex& c = mesh.vertices[mesh.indices[t * 3u + 2u]];
            glm::vec3 n(a.normal[0] + b.normal[0] + c.normal[0],
                a.normal[1] + b.normal[1] + c.normal[1],
                a.normal[2] + b.normal[2] + c.normal[2]);
            const float len = glm::length(n);
            n = (len > 1e-6f) ? (n / len) : glm::vec3(0.0f, 1.0f, 0.0f);
            const float ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
            int dom = 0;
            bool axisAligned = false;
            if (ax >= ay && ax >= az) { dom = 0; axisAligned = ax > 0.995f; }
            else if (ay >= ax && ay >= az) { dom = 1; axisAligned = ay > 0.995f; }
            else { dom = 2; axisAligned = az > 0.995f; }
            bool skin = false;
            if (axisAligned) {
                switch (materialIndex) {
                    case 4u: skin = (dom == 2); break; // masonry: thick skin faces are +-Z
                    case 5u: skin = (dom != 0); break; // timber: long faces, cut ends +-X
                    case 6u: skin = (dom == 1); break; // slate: top/bottom faces
                    case 7u: skin = (dom == 1); break; // cobble: top/bottom faces
                    default: skin = true; break;
                }
            }
            mesh.triangleMaterials[t] = skin ? materialIndex : interiorMaterialIndex;
        }
    }
    return mesh;
}

const std::vector<MedievalKitPiece>& medievalKitPieces() {
    static const std::vector<MedievalKitPiece> kPieces = {
        {"stone_foundation", 4u, "ashlar_stone"},
        {"stone_wall", 4u, "ashlar_stone"},
        {"stone_wall_door", 4u, "ashlar_stone"},
        {"stone_wall_window", 4u, "ashlar_stone"},
        {"stone_pillar", 4u, "ashlar_stone"},
        {"wood_floor", 5u, "aged_oak"},
        {"timber_beam", 5u, "aged_oak"},
        {"wood_stairs", 5u, "aged_oak"},
        {"roof_slope", 6u, "slate_roof"},
        {"battlement", 4u, "ashlar_stone"},
        {"cobble_slab", 7u, "cobblestone"},
        {"stone_kerb", 4u, "ashlar_stone"},
        {"window_shutters", 5u, "aged_oak"},
        {"brick_wall", 18u, "castle_brick_02_red"},
        {"thatch_roof", 19u, "thatch_roof_angled"},
        {"plaster_wall", 20u, "lime_plaster"},
        {"glass_pane", 21u, "glass"},
        {"timber_fence", 5u, "aged_oak"},
        {"banner_cloth", 24u, "banner_cloth_procedural"},
        {"climbing_rope", 25u, "rope_hemp_procedural"},
    };
    return kPieces;
}

bool writeMeshAssetGlb(const MeshAsset& mesh, const std::string& path, const std::string& materialName) {
    if (mesh.vertices.empty() || mesh.indices.empty()) return false;
    const size_t vcount = mesh.vertices.size();
    const size_t icount = mesh.indices.size();
    std::vector<float> pos(vcount * 3u);
    std::vector<float> nrm(vcount * 3u);
    std::vector<float> uv(vcount * 2u);
    float minv[3] = {1e30f, 1e30f, 1e30f};
    float maxv[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < vcount; ++i) {
        const Vertex& v = mesh.vertices[i];
        for (int c = 0; c < 3; ++c) {
            pos[i * 3u + static_cast<size_t>(c)] = v.position[c];
            nrm[i * 3u + static_cast<size_t>(c)] = v.normal[c];
            minv[c] = std::min(minv[c], v.position[c]);
            maxv[c] = std::max(maxv[c], v.position[c]);
        }
        uv[i * 2u] = v.uv[0];
        uv[i * 2u + 1u] = v.uv[1];
    }
    const size_t posOff = 0;
    const size_t nrmOff = posOff + vcount * 12u;
    const size_t uvOff = nrmOff + vcount * 12u;
    const size_t idxOff = uvOff + vcount * 8u;
    const size_t rawBytes = idxOff + icount * 4u;
    const size_t binLen = (rawBytes + 3u) & ~static_cast<size_t>(3u);
    std::vector<unsigned char> bin(binLen, 0u);
    std::memcpy(bin.data() + posOff, pos.data(), vcount * 12u);
    std::memcpy(bin.data() + nrmOff, nrm.data(), vcount * 12u);
    std::memcpy(bin.data() + uvOff, uv.data(), vcount * 8u);
    std::memcpy(bin.data() + idxOff, mesh.indices.data(), icount * 4u);

    std::ostringstream j;
    j.imbue(std::locale::classic());
    j << std::setprecision(9);
    auto esc = [](const std::string& s) {
        std::string out;
        for (char c : s) {
            if (c == '"' || c == '\\') out.push_back('\\');
            out.push_back(c);
        }
        return out;
    };
    const std::string meshName = esc(mesh.name);
    const std::string matName = esc(materialName);
    j << "{\"asset\":{\"version\":\"2.0\",\"generator\":\"vk_triangle kit export\"},"
      << "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
      << "\"nodes\":[{\"mesh\":0,\"name\":\"" << meshName << "\"}],"
      << "\"meshes\":[{\"name\":\"" << meshName << "\",\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":0}]}],"
      << "\"materials\":[{\"name\":\"" << matName << "\"}],"
      << "\"buffers\":[{\"byteLength\":" << binLen << "}],"
      << "\"bufferViews\":["
      << "{\"buffer\":0,\"byteOffset\":" << posOff << ",\"byteLength\":" << vcount * 12u << ",\"target\":34962},"
      << "{\"buffer\":0,\"byteOffset\":" << nrmOff << ",\"byteLength\":" << vcount * 12u << ",\"target\":34962},"
      << "{\"buffer\":0,\"byteOffset\":" << uvOff << ",\"byteLength\":" << vcount * 8u << ",\"target\":34962},"
      << "{\"buffer\":0,\"byteOffset\":" << idxOff << ",\"byteLength\":" << icount * 4u << ",\"target\":34963}],"
      << "\"accessors\":["
      << "{\"bufferView\":0,\"componentType\":5126,\"count\":" << vcount << ",\"type\":\"VEC3\",\"min\":[" << minv[0] << "," << minv[1] << "," << minv[2] << "],\"max\":[" << maxv[0] << "," << maxv[1] << "," << maxv[2] << "]},"
      << "{\"bufferView\":1,\"componentType\":5126,\"count\":" << vcount << ",\"type\":\"VEC3\"},"
      << "{\"bufferView\":2,\"componentType\":5126,\"count\":" << vcount << ",\"type\":\"VEC2\"},"
      << "{\"bufferView\":3,\"componentType\":5125,\"count\":" << icount << ",\"type\":\"SCALAR\"}]}";
    std::string json = j.str();
    while ((json.size() & 3u) != 0u) json.push_back(' ');
    const uint32_t totalLen = static_cast<uint32_t>(12u + 8u + json.size() + 8u + binLen);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    auto writeU32 = [&out](uint32_t v) {
        unsigned char b[4] = {static_cast<unsigned char>(v & 0xFFu),
            static_cast<unsigned char>((v >> 8) & 0xFFu),
            static_cast<unsigned char>((v >> 16) & 0xFFu),
            static_cast<unsigned char>((v >> 24) & 0xFFu)};
        out.write(reinterpret_cast<const char*>(b), 4);
    };
    writeU32(0x46546C67u);
    writeU32(2u);
    writeU32(totalLen);
    writeU32(static_cast<uint32_t>(json.size()));
    writeU32(0x4E4F534Au);
    out.write(json.data(), static_cast<std::streamsize>(json.size()));
    writeU32(static_cast<uint32_t>(binLen));
    writeU32(0x004E4942u);
    out.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(binLen));
    return static_cast<bool>(out);
}

// ---------------------------------------------------------------------------
// Phase 1: logical 6-tier ordering of the Poly Haven 4K texture sets.
// ---------------------------------------------------------------------------
const char* textureTierName(TextureTier tier) {
    switch (tier) {
        case TextureTier::Soil: return "Soil";
        case TextureTier::Rock: return "Rock";
        case TextureTier::Paving: return "Paving";
        case TextureTier::Masonry: return "Masonry";
        case TextureTier::Roofing: return "Roofing";
        case TextureTier::Timber: return "Timber";
    }
    return "Soil";
}

TextureTierInfo textureSetTierInfo(const std::string& setName) {
    struct Entry { const char* name; TextureTier tier; };
    static const Entry kTable[] = {
        // Tier 1: Soil, Forest & Sand (7)
        {"terrain_ground", TextureTier::Soil}, {"forrest_ground_01", TextureTier::Soil},
        {"forest_leaves_02", TextureTier::Soil}, {"forrest_sand_01", TextureTier::Soil},
        {"brown_mud_03", TextureTier::Soil}, {"sand_01", TextureTier::Soil},
        {"playground_sand", TextureTier::Soil},
        // Tier 2: Cliffs, Rock & Scree (8)
        {"aerial_grass_rock", TextureTier::Rock}, {"aerial_rocks_01", TextureTier::Rock},
        {"aerial_rocks_02", TextureTier::Rock}, {"aerial_rocks_04", TextureTier::Rock},
        {"mossy_cliff", TextureTier::Rock}, {"rock_face_03", TextureTier::Rock},
        {"marble_cliff_04", TextureTier::Rock}, {"marble_rock_03", TextureTier::Rock},
        // Tier 3: Paths, Paving & Floors (11)
        {"cobblestone", TextureTier::Paving}, {"cobblestone_floor_04", TextureTier::Paving},
        {"cobblestone_floor_08", TextureTier::Paving}, {"stone_pathway", TextureTier::Paving},
        {"wood_stone_pathway", TextureTier::Paving}, {"multicolored_pebble_floor", TextureTier::Paving},
        {"rock_tile_floor", TextureTier::Paving}, {"square_floor", TextureTier::Paving},
        {"marble_01", TextureTier::Paving}, {"grey_cartago_01", TextureTier::Paving},
        {"grey_cartago_03", TextureTier::Paving},
        // Tier 4: Masonry, Brick & Fortress Walls (8)
        {"ashlar_stone", TextureTier::Masonry}, {"medieval_blocks_06", TextureTier::Masonry},
        {"stacked_stone_wall", TextureTier::Masonry}, {"rock_wall_06", TextureTier::Masonry},
        {"rock_wall_13", TextureTier::Masonry}, {"castle_brick_02_red", TextureTier::Masonry},
        {"dark_brick_wall", TextureTier::Masonry}, {"wood_inlaid_stone_wall", TextureTier::Masonry},
        // Tier 5: Roofing (6)
        {"slate_roof", TextureTier::Roofing}, {"grey_roof_01", TextureTier::Roofing},
        {"grey_roof_tiles_02", TextureTier::Roofing}, {"clay_roof_tiles_02", TextureTier::Roofing},
        {"reed_roof_04", TextureTier::Roofing}, {"thatch_roof_angled", TextureTier::Roofing},
        // Tier 6: Timber & Wood (1)
        {"aged_oak", TextureTier::Timber},
    };
    std::string n = setName;
    for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    TextureTierInfo info{};
    bool matched = false;
    for (const Entry& e : kTable) {
        if (n == e.name) {
            info.tier = e.tier;
            matched = true;
            break;
        }
    }
    // Fallback classification only for future sets outside the curated table.
    if (!matched) {
        if (n.find("roof") != std::string::npos || n.find("thatch") != std::string::npos ||
            n.find("reed") != std::string::npos) {
            info.tier = TextureTier::Roofing;
        } else if (n.find("brick") != std::string::npos || n.find("wall") != std::string::npos ||
            n.find("ashlar") != std::string::npos || n.find("stone_wall") != std::string::npos) {
            info.tier = TextureTier::Masonry;
        } else if (n.find("cobble") != std::string::npos || n.find("pathway") != std::string::npos ||
            n.find("floor") != std::string::npos || n.find("tile") != std::string::npos ||
            n.find("pebble") != std::string::npos || n.find("marble") != std::string::npos ||
            n.find("cartago") != std::string::npos) {
            info.tier = TextureTier::Paving;
        } else if (n.find("rock") != std::string::npos || n.find("cliff") != std::string::npos) {
            info.tier = TextureTier::Rock;
        } else if (n.find("oak") != std::string::npos || n.find("wood") != std::string::npos) {
            info.tier = TextureTier::Timber;
        } else {
            info.tier = TextureTier::Soil;
        }
    }
    info.name = textureTierName(info.tier);
    switch (info.tier) {
        case TextureTier::Soil:    info.porosity = 0.90f; info.pomScale = 0.022f; info.wetnessGain = 1.00f; break;
        case TextureTier::Rock:    info.porosity = 0.55f; info.pomScale = 0.030f; info.wetnessGain = 0.85f; break;
        case TextureTier::Paving:  info.porosity = 0.25f; info.pomScale = 0.040f; info.wetnessGain = 1.25f; break;
        case TextureTier::Masonry: info.porosity = 0.45f; info.pomScale = 0.038f; info.wetnessGain = 1.00f; break;
        case TextureTier::Roofing: info.porosity = 0.35f; info.pomScale = 0.030f; info.wetnessGain = 1.15f; break;
        case TextureTier::Timber:  info.porosity = 0.60f; info.pomScale = 0.025f; info.wetnessGain = 0.95f; break;
    }
    return info;
}

std::vector<std::string> sortTextureSetsByTier(const std::vector<std::string>& names) {
    std::vector<std::string> out = names;
    std::stable_sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        const TextureTierInfo ia = textureSetTierInfo(a);
        const TextureTierInfo ib = textureSetTierInfo(b);
        if (ia.tier != ib.tier) return static_cast<int>(ia.tier) < static_cast<int>(ib.tier);
        return a < b;
    });
    return out;
}
