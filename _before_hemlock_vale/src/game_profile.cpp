#include "game_profile.h"

#include <algorithm>

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

namespace {

struct JVal {
    enum class Type { Null, Bool, Num, Str, Arr, Obj };
    Type type = Type::Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<JVal> arr;
    std::map<std::string, JVal> obj;

    const JVal* get(const char* key) const {
        if (type != Type::Obj) return nullptr;
        auto it = obj.find(key);
        return (it == obj.end()) ? nullptr : &it->second;
    }
    std::string strOr(const char* key, const std::string& fallback) const {
        const JVal* v = get(key);
        return (v != nullptr && v->type == Type::Str) ? v->str : fallback;
    }
    double numOr(const char* key, double fallback) const {
        const JVal* v = get(key);
        return (v != nullptr && v->type == Type::Num) ? v->num : fallback;
    }
    bool boolOr(const char* key, bool fallback) const {
        const JVal* v = get(key);
        return (v != nullptr && v->type == Type::Bool) ? v->b : fallback;
    }
};

class Parser {
public:
    explicit Parser(const std::string& text) : s_(text) {}

    bool parse(JVal& out) {
        skipWs();
        if (!value(out)) return false;
        skipWs();
        return pos_ >= s_.size();
    }

private:
    const std::string& s_;
    size_t pos_ = 0;

    void skipWs() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }
    bool value(JVal& out) {
        skipWs();
        if (pos_ >= s_.size()) return false;
        const char c = s_[pos_];
        if (c == '{') return object(out);
        if (c == '[') return array(out);
        if (c == '"') {
            out.type = JVal::Type::Str;
            return string(out.str);
        }
        if (c == 't' || c == 'f') {
            out.type = JVal::Type::Bool;
            if (s_.compare(pos_, 4, "true") == 0) {
                out.b = true;
                pos_ += 4;
                return true;
            }
            if (s_.compare(pos_, 5, "false") == 0) {
                out.b = false;
                pos_ += 5;
                return true;
            }
            return false;
        }
        if (c == 'n') {
            if (s_.compare(pos_, 4, "null") == 0) {
                out.type = JVal::Type::Null;
                pos_ += 4;
                return true;
            }
            return false;
        }
        // number
        char* end = nullptr;
        out.type = JVal::Type::Num;
        out.num = std::strtod(s_.c_str() + pos_, &end);
        if (end == s_.c_str() + pos_) return false;
        pos_ = static_cast<size_t>(end - s_.c_str());
        return true;
    }
    bool string(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            const char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\' && pos_ < s_.size()) {
                const char e = s_[pos_++];
                switch (e) {
                case 'n': out.push_back('\n'); break;
                case 't': out.push_back('\t'); break;
                case 'r': out.push_back('\r'); break;
                default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    bool object(JVal& out) {
        out.type = JVal::Type::Obj;
        ++pos_;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        for (;;) {
            skipWs();
            std::string key;
            if (!string(key)) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return false;
            ++pos_;
            JVal v;
            if (!value(v)) return false;
            out.obj.emplace(std::move(key), std::move(v));
            skipWs();
            if (pos_ >= s_.size()) return false;
            if (s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (s_[pos_] == '}') {
                ++pos_;
                return true;
            }
            return false;
        }
    }
    bool array(JVal& out) {
        out.type = JVal::Type::Arr;
        ++pos_;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        for (;;) {
            JVal v;
            if (!value(v)) return false;
            out.arr.push_back(std::move(v));
            skipWs();
            if (pos_ >= s_.size()) return false;
            if (s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (s_[pos_] == ']') {
                ++pos_;
                return true;
            }
            return false;
        }
    }
};

} // namespace

const GameHandSet* GameProfile::findHandSet(const std::string& id) const {
    for (const GameHandSet& s : handSets) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

const GameHandSet* GameProfile::defaultHandSet() const {
    if (!handProgression.empty()) {
        if (const GameHandSet* s = findHandSet(handProgression.front())) return s;
    }
    return handSets.empty() ? nullptr : &handSets.front();
}

const GameDemoScene* GameProfile::findDemoScene(const std::string& id) const {
    for (const GameDemoScene& s : demoScenes) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

const GameHandSet* GameProfile::armorSet() const {
    if (!armorHandSet.empty()) {
        if (const GameHandSet* s = findHandSet(armorHandSet)) return s;
    }
    if (!handProgression.empty()) {
        if (const GameHandSet* s = findHandSet(handProgression.back())) return s;
    }
    return nullptr;
}

bool loadGameProfile(const std::string& dir, GameProfile& out, std::string& error) {
    out = GameProfile{};
    out.dir = dir;
    const std::string path = dir + "/game.json";
    std::ifstream in(path);
    if (!in) {
        error = "game profile not found: " + path;
        return false;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    JVal root;
    // Keep the text alive: Parser holds a reference into it.
    const std::string text = ss.str();
    Parser parser(text);
    if (!parser.parse(root) || root.type != JVal::Type::Obj) {
        error = "invalid JSON in " + path;
        return false;
    }
    out.name = root.strOr("name", out.name);
    out.version = static_cast<int>(root.numOr("version", 1));
    const JVal* hands = root.get("firstPersonHands");
    if (hands == nullptr || hands->type != JVal::Type::Obj) {
        error = "game.json: missing firstPersonHands";
        return false;
    }
    if (const JVal* s = root.get("survival"); s != nullptr && s->type == JVal::Type::Obj) {
        const auto each = [&](const char* key, auto&& fn) {
            const JVal* list = s->get(key);
            if (list == nullptr || list->type != JVal::Type::Arr) return;
            for (const JVal& v : list->arr) {
                if (v.type == JVal::Type::Obj) fn(v);
            }
        };
        const auto counts = [](const JVal* v, std::vector<std::pair<std::string, int>>& to) {
            if (v == nullptr || v->type != JVal::Type::Obj) return;
            for (const auto& [name, n] : v->obj) {
                if (n.type == JVal::Type::Num && n.num >= 1.0) to.emplace_back(name, static_cast<int>(n.num));
            }
        };
        counts(s->get("start"), out.survival.start);
        each("items", [&](const JVal& v) {
            survival::Item i;
            i.id = v.strOr("id", "");
            i.label = v.strOr("label", i.id);
            i.use = v.strOr("use", "");
            i.model = v.strOr("model", "");
            i.crop = v.strOr("crop", "");
            i.height = static_cast<float>(v.numOr("height", 0.0));
            if (!i.id.empty()) out.survival.items.push_back(std::move(i));
        });
        each("recipes", [&](const JVal& v) {
            survival::Recipe r;
            r.makes = v.strOr("makes", "");
            r.count = std::max(1, static_cast<int>(v.numOr("count", 1.0)));
            r.station = v.strOr("station", "");
            counts(v.get("needs"), r.needs);
            if (!r.makes.empty() && !r.needs.empty()) out.survival.recipes.push_back(std::move(r));
        });
        each("crops", [&](const JVal& v) {
            survival::Crop k;
            k.id = v.strOr("id", "");
            k.model = v.strOr("model", "");
            k.seed = v.strOr("seed", "");
            k.yields = v.strOr("yields", k.id);
            k.amount = static_cast<int>(v.numOr("amount", k.amount));
            k.seedsBack = static_cast<int>(v.numOr("seedsBack", k.seedsBack));
            k.height = static_cast<float>(v.numOr("height", static_cast<double>(k.height)));
            k.seconds = static_cast<float>(v.numOr("seconds", static_cast<double>(k.seconds)));
            if (!k.id.empty()) out.survival.crops.push_back(std::move(k));
        });
    }
    out.armorHandSet = hands->strOr("armorSet", "");
    out.handSource = hands->strOr("source", out.handSource);
    if (const JVal* items = root.get("armorItems"); items != nullptr && items->type == JVal::Type::Arr) {
        for (const JVal& v : items->arr) {
            if (v.type == JVal::Type::Str) out.armorItems.push_back(v.str);
        }
    }
    if (const JVal* prog = hands->get("progression"); prog != nullptr && prog->type == JVal::Type::Arr) {
        for (const JVal& v : prog->arr) {
            if (v.type == JVal::Type::Str) out.handProgression.push_back(v.str);
        }
    }
    const JVal* sets = hands->get("sets");
    if (sets == nullptr || sets->type != JVal::Type::Obj || sets->obj.empty()) {
        error = "game.json: missing firstPersonHands.sets";
        return false;
    }
    for (const auto& entry : sets->obj) {
        const JVal& s = entry.second;
        if (s.type != JVal::Type::Obj) continue;
        GameHandSet h;
        h.id = entry.first;
        h.label = s.strOr("label", entry.first);
        h.kind = s.strOr("kind", "gloves");
        h.rightMesh = s.strOr("rightMesh", "");
        h.leftMesh = s.strOr("leftMesh", "");
        h.sleeveRightMesh = s.strOr("sleeveRightMesh", "");
        h.sleeveLeftMesh = s.strOr("sleeveLeftMesh", "");
        h.textureSet = s.strOr("textureSet", "");
        h.sleeveTextureSet = s.strOr("sleeveTextureSet", "");
        h.roughness = static_cast<float>(s.numOr("roughness", 0.62));
        h.metallic = static_cast<float>(s.numOr("metallic", 0.0));
        h.sleeveRoughness = static_cast<float>(s.numOr("sleeveRoughness", 0.88));
        h.sleeveMetallic = static_cast<float>(s.numOr("sleeveMetallic", 0.0));
        h.scale = static_cast<float>(s.numOr("scale", 1.0));
        h.twoHanded = s.boolOr("twoHanded", true);
        h.mirroredGlove = s.boolOr("mirroredGlove", h.kind == "gloves" && h.leftMesh == h.rightMesh);
        if (h.rightMesh.empty()) {
            error = "game.json: hand set '" + h.id + "' has no rightMesh";
            return false;
        }
        out.handSets.push_back(std::move(h));
    }
    if (out.handProgression.empty()) {
        for (const GameHandSet& h : out.handSets) out.handProgression.push_back(h.id);
    }
    // Playable demo: finished scenes the demo creator can start.
    if (const JVal* demo = root.get("demo"); demo != nullptr && demo->type == JVal::Type::Obj) {
        out.demoTitle = demo->strOr("title", out.name);
        out.demoStartScene = demo->strOr("startScene", "");
        if (const JVal* scenes = demo->get("scenes"); scenes != nullptr &&
            scenes->type == JVal::Type::Arr) {
            for (const JVal& v : scenes->arr) {
                if (v.type != JVal::Type::Obj) continue;
                GameDemoScene ds;
                ds.id = v.strOr("id", "");
                ds.title = v.strOr("title", ds.id);
                ds.sceneFile = v.strOr("sceneFile", "");
                if (ds.id.empty() || ds.sceneFile.empty()) continue;
                out.demoScenes.push_back(std::move(ds));
            }
        }
        if (out.demoStartScene.empty() && !out.demoScenes.empty()) {
            out.demoStartScene = out.demoScenes.front().id;
        }
    }
    return true;
}
