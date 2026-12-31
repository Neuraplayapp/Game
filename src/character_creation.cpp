#include "character_creation.h"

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
    bool boolOr(const char* key, bool fallback) const {
        const JVal* v = get(key);
        return (v != nullptr && v->type == Type::Bool) ? v->b : fallback;
    }
    double numOr(const char* key, double fallback) const {
        const JVal* v = get(key);
        return (v != nullptr && v->type == Type::Num) ? v->num : fallback;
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
        while (pos_ < s_.size()) {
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
        return false;
    }
    bool array(JVal& out) {
        out.type = JVal::Type::Arr;
        ++pos_;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < s_.size()) {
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
        return false;
    }
};

} // namespace

const CharacterCreationCategory* CharacterCreationCharacter::findCategory(const std::string& id) const {
    for (const CharacterCreationCategory& c : categories) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

const CharacterCreationCharacter* CharacterCreationProfile::findCharacter(const std::string& id) const {
    for (const CharacterCreationCharacter& c : characters) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

size_t CharacterCreationProfile::optionCount() const {
    size_t n = 0;
    for (const CharacterCreationCharacter& c : characters) {
        for (const CharacterCreationCategory& cat : c.categories) n += cat.options.size();
    }
    return n;
}

bool loadCharacterCreationProfile(const std::string& path, CharacterCreationProfile& out,
                                  std::string& error) {
    out = CharacterCreationProfile{};
    std::ifstream in(path);
    if (!in) {
        error = "character creation profile not found: " + path;
        return false;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();
    JVal root;
    Parser parser(text);
    if (!parser.parse(root) || root.type != JVal::Type::Obj) {
        error = "invalid JSON in " + path;
        return false;
    }
    out.title = root.strOr("title", out.title);
    out.version = static_cast<int>(root.numOr("version", 1));
    const JVal* chars = root.get("characters");
    if (chars == nullptr || chars->type != JVal::Type::Arr || chars->arr.empty()) {
        error = path + ": missing characters[]";
        return false;
    }
    for (const JVal& cj : chars->arr) {
        if (cj.type != JVal::Type::Obj) continue;
        CharacterCreationCharacter ch;
        ch.id = cj.strOr("id", "");
        ch.name = cj.strOr("name", ch.id);
        ch.description = cj.strOr("description", "");
        if (ch.id.empty()) {
            error = path + ": character without id";
            return false;
        }
        if (const JVal* cats = cj.get("categories"); cats != nullptr &&
            cats->type == JVal::Type::Arr) {
            for (const JVal& gj : cats->arr) {
                if (gj.type != JVal::Type::Obj) continue;
                CharacterCreationCategory cat;
                cat.id = gj.strOr("id", "");
                cat.label = gj.strOr("label", cat.id);
                cat.available = gj.boolOr("available", true);
                cat.reason = gj.strOr("reason", "");
                if (cat.id.empty()) continue;
                if (const JVal* opts = gj.get("options"); opts != nullptr &&
                    opts->type == JVal::Type::Arr) {
                    for (const JVal& oj : opts->arr) {
                        if (oj.type != JVal::Type::Obj) continue;
                        CharacterCreationOption o;
                        o.item = oj.strOr("item", "");
                        o.label = oj.strOr("label", o.item);
                        o.asset = oj.strOr("asset", "");
                        o.slot = oj.strOr("slot", "");
                        o.kind = oj.strOr("kind", "part");
                        o.isDefault = oj.boolOr("default", false);
                        // Option availability is per option; category.available is
                        // only the note that the category is missing art (a 'None'
                        // option can still be usable inside an unavailable category).
                        o.available = oj.boolOr("available", true);
                        o.reason = oj.strOr("reason", cat.reason);
                        if (o.label.empty()) continue;
                        cat.options.push_back(std::move(o));
                    }
                }
                ch.categories.push_back(std::move(cat));
            }
        }
        out.characters.push_back(std::move(ch));
    }
    if (out.characters.empty()) {
        error = path + ": no valid characters";
        return false;
    }
    return true;
}
