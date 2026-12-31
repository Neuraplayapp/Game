#include "project_manager.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace {

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(c);
                }
                break;
        }
    }
    return out;
}

bool readTextFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

// Minimal flat-object JSON reader for the project metadata sidecar.
class FlatJson {
public:
    explicit FlatJson(const std::string& text) : text_(text) {}

    bool parse(std::vector<std::pair<std::string, std::string>>& stringFields,
               std::vector<std::pair<std::string, double>>& numberFields, std::string& error) {
        skipWs();
        if (!consume('{')) {
            error = "metadata is not a JSON object";
            return false;
        }
        skipWs();
        if (peek() == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < text_.size()) {
            skipWs();
            std::string key;
            if (!parseString(key)) {
                error = "invalid metadata key";
                return false;
            }
            skipWs();
            if (!consume(':')) {
                error = "missing ':' after metadata key";
                return false;
            }
            skipWs();
            if (peek() == '"') {
                std::string value;
                if (!parseString(value)) {
                    error = "invalid metadata string";
                    return false;
                }
                stringFields.emplace_back(key, value);
            } else if (peek() == '{' || peek() == '[') {
                if (!skipComposite()) {
                    error = "invalid nested metadata value";
                    return false;
                }
            } else {
                std::string token;
                while (pos_ < text_.size()) {
                    const char c = text_[pos_];
                    if (c == ',' || c == '}' || c == ' ' || c == '\t' || c == '\r' || c == '\n') break;
                    token.push_back(c);
                    ++pos_;
                }
                if (token == "true") token = "1";
                else if (token == "false") token = "0";
                else if (token == "null") token = "0";
                numberFields.emplace_back(key, token.empty() ? 0.0 : std::strtod(token.c_str(), nullptr));
            }
            skipWs();
            if (consume(',')) continue;
            if (consume('}')) return true;
            error = "expected ',' or '}' in metadata";
            return false;
        }
        error = "unterminated metadata object";
        return false;
    }

private:
    const std::string& text_;
    size_t pos_ = 0;

    char peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }
    bool consume(char c) {
        if (peek() == c) {
            ++pos_;
            return true;
        }
        return false;
    }
    void skipWs() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }
    bool parseString(std::string& out) {
        if (peek() != '"') return false;
        ++pos_;
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') return true;
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= text_.size()) return false;
            const char e = text_[pos_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'u': {
                    if (pos_ + 4 > text_.size()) return false;
                    unsigned code = 0;
                    for (int i = 0; i < 4; ++i) {
                        const char h = text_[pos_++];
                        code <<= 4;
                        if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
                        else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
                        else return false;
                    }
                    if (code < 0x80u) out.push_back(static_cast<char>(code));
                    else out.push_back('?');
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool skipComposite() {
        const char open = peek();
        const char close = open == '{' ? '}' : ']';
        int depth = 0;
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') {
                std::string ignored;
                if (!parseString(ignored)) return false;
                continue;
            }
            if (c == '{' || c == '[') ++depth;
            else if (c == '}' || c == ']') {
                --depth;
                if (depth == 0) return c == close;
            }
        }
        return false;
    }
};

uint64_t fileModifiedEpoch(const std::filesystem::path& p) {
    std::error_code ec;
    const auto ft = std::filesystem::last_write_time(p, ec);
    if (ec) return 0;
    const auto nowFs = std::filesystem::file_time_type::clock::now();
    const auto nowSys = std::chrono::system_clock::now();
    const auto sys = std::chrono::time_point_cast<std::chrono::seconds>(ft - nowFs + nowSys);
    const long long v = sys.time_since_epoch().count();
    return v > 0 ? static_cast<uint64_t>(v) : 0;
}

} // namespace

ProjectStore::ProjectStore(std::string rootDir) : rootDir_(std::move(rootDir)) {
    if (rootDir_.empty()) rootDir_ = "projects/worlds";
}

std::string ProjectStore::slugify(const std::string& name) {
    std::string out;
    out.reserve(name.size());
    bool lastUnderscore = false;
    for (char ch : name) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (std::isalnum(c)) {
            out.push_back(static_cast<char>(std::tolower(c)));
            lastUnderscore = false;
        } else if (c == '-' || c == ' ' || c == '_' || c == '.' || c == '/' || c == '\\') {
            if (!out.empty() && !lastUnderscore) {
                out.push_back('_');
                lastUnderscore = true;
            }
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.size() > 48u) {
        out.resize(48u);
        while (!out.empty() && out.back() == '_') out.pop_back();
    }
    if (out.empty()) out = "world";
    return out;
}

std::string ProjectStore::displayNameFromSlug(const std::string& slug) {
    std::string out = slug;
    bool start = true;
    for (char& ch : out) {
        if (ch == '_' || ch == '-') {
            ch = ' ';
            start = true;
        } else if (start) {
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            start = false;
        }
    }
    return out;
}

uint64_t ProjectStore::nowEpochSeconds() {
    const auto now = std::chrono::system_clock::now();
    const auto secs = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    return secs > 0 ? static_cast<uint64_t>(secs) : 0;
}

std::string ProjectStore::formatTime(uint64_t epochSeconds) {
    if (epochSeconds == 0) return "-";
    const std::time_t t = static_cast<std::time_t>(epochSeconds);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &t);
#else
    localtime_r(&t, &tmBuf);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d", tmBuf.tm_year + 1900,
        tmBuf.tm_mon + 1, tmBuf.tm_mday, tmBuf.tm_hour, tmBuf.tm_min);
    return buf;
}

std::string ProjectStore::scenePath(const std::string& slug) const {
    return rootDir_ + "/" + slug + ".scene.json";
}

std::string ProjectStore::metaPath(const std::string& slug) const {
    return rootDir_ + "/" + slug + ".project.json";
}

std::string ProjectStore::foliageSidecarPath(const std::string& slug) const {
    return scenePath(slug) + ".foliage.json";
}

std::string ProjectStore::commandLogPath(const std::string& slug) const {
    return scenePath(slug) + ".commands.json";
}

bool ProjectStore::exists(const std::string& slug) const {
    if (slug.empty()) return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(scenePath(slug), ec);
}

std::string ProjectStore::metaToJson(const ProjectInfo& info) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"formatVersion\": " << info.formatVersion << ",\n";
    out << "  \"name\": \"" << jsonEscape(info.name) << "\",\n";
    out << "  \"description\": \"" << jsonEscape(info.description) << "\",\n";
    out << "  \"sceneFile\": \"" << jsonEscape(info.slug + ".scene.json") << "\",\n";
    out << "  \"createdEpoch\": " << info.createdEpoch << ",\n";
    out << "  \"modifiedEpoch\": " << info.modifiedEpoch << ",\n";
    out << "  \"bodies\": " << info.bodies << ",\n";
    out << "  \"terrainPreset\": \"" << jsonEscape(info.terrainPreset) << "\",\n";
    out << "  \"terrainSeed\": " << info.terrainSeed << ",\n";
    out << "  \"worldSizeMeters\": " << info.worldSizeMeters << "\n";
    out << "}\n";
    return out.str();
}

bool ProjectStore::metaFromJson(const std::string& text, ProjectInfo& out, std::string& error) {
    std::vector<std::pair<std::string, std::string>> strings;
    std::vector<std::pair<std::string, double>> numbers;
    FlatJson parser(text);
    if (!parser.parse(strings, numbers, error)) return false;
    for (const auto& kv : strings) {
        if (kv.first == "name") out.name = kv.second;
        else if (kv.first == "description") out.description = kv.second;
        else if (kv.first == "terrainPreset") out.terrainPreset = kv.second;
    }
    for (const auto& kv : numbers) {
        if (kv.first == "formatVersion") out.formatVersion = static_cast<uint64_t>(std::max(0.0, kv.second));
        else if (kv.first == "createdEpoch") out.createdEpoch = static_cast<uint64_t>(std::max(0.0, kv.second));
        else if (kv.first == "modifiedEpoch") out.modifiedEpoch = static_cast<uint64_t>(std::max(0.0, kv.second));
        else if (kv.first == "bodies") out.bodies = static_cast<uint32_t>(std::max(0.0, kv.second));
        else if (kv.first == "terrainSeed") out.terrainSeed = static_cast<int>(kv.second);
        else if (kv.first == "worldSizeMeters") out.worldSizeMeters = static_cast<float>(kv.second);
    }
    return true;
}

bool ProjectStore::read(const std::string& slug, ProjectInfo& out, std::string* error) const {
    out = ProjectInfo{};
    if (slug.empty()) {
        if (error) *error = "empty project name";
        return false;
    }
    out.slug = slug;
    out.name = displayNameFromSlug(slug);
    out.scenePath = scenePath(slug);
    out.metaPath = metaPath(slug);
    std::error_code ec;
    bool haveScene = std::filesystem::is_regular_file(out.scenePath, ec);
    std::string text;
    if (readTextFile(out.metaPath, text)) {
        ProjectInfo parsed;
        std::string parseErr;
        if (metaFromJson(text, parsed, parseErr)) {
            out.name = parsed.name.empty() ? out.name : parsed.name;
            out.description = parsed.description;
            out.createdEpoch = parsed.createdEpoch;
            out.modifiedEpoch = parsed.modifiedEpoch;
            out.formatVersion = parsed.formatVersion > 0 ? parsed.formatVersion : 1;
            out.bodies = parsed.bodies;
            out.terrainPreset = parsed.terrainPreset;
            out.terrainSeed = parsed.terrainSeed;
            out.worldSizeMeters = parsed.worldSizeMeters;
            if (out.modifiedEpoch == 0 && haveScene) out.modifiedEpoch = fileModifiedEpoch(out.scenePath);
            if (out.createdEpoch == 0) out.createdEpoch = out.modifiedEpoch;
            return true;
        }
        if (error) *error = parseErr.empty() ? std::string("invalid project metadata") : parseErr;
        if (!haveScene) return false;
    }
    if (!haveScene) {
        if (error) *error = "project scene not found";
        return false;
    }
    // Scene exists without a sidecar: derive everything from the file itself.
    out.modifiedEpoch = fileModifiedEpoch(out.scenePath);
    out.createdEpoch = out.modifiedEpoch;
    return true;
}

bool ProjectStore::writeMeta(const ProjectInfo& info, std::string& error) const {
    std::error_code ec;
    std::filesystem::create_directories(rootDir_, ec);
    if (ec) {
        error = "cannot create project directory: " + ec.message();
        return false;
    }
    const std::string path = metaPath(info.slug);
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "cannot open project metadata for writing";
            return false;
        }
        out << metaToJson(info);
        if (!out.good()) {
            error = "failed while writing project metadata";
            return false;
        }
    }
    std::filesystem::remove(path, ec);
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        error = "cannot finalize project metadata: " + ec.message();
        return false;
    }
    return true;
}

bool ProjectStore::list(std::vector<ProjectInfo>& out, std::string* error) const {
    out.clear();
    std::error_code ec;
    std::filesystem::create_directories(rootDir_, ec);
    if (ec) {
        if (error) *error = "cannot open project directory: " + ec.message();
        return false;
    }
    std::vector<std::string> slugs;
    for (const auto& entry : std::filesystem::directory_iterator(rootDir_, ec)) {
        if (!entry.is_regular_file()) continue;
        const std::string file = entry.path().filename().string();
        const std::string metaSuffix = ".project.json";
        const std::string sceneSuffix = ".scene.json";
        if (file.size() > metaSuffix.size() &&
            file.compare(file.size() - metaSuffix.size(), metaSuffix.size(), metaSuffix) == 0) {
            slugs.push_back(file.substr(0, file.size() - metaSuffix.size()));
        } else if (file.size() > sceneSuffix.size() &&
                   file.compare(file.size() - sceneSuffix.size(), sceneSuffix.size(), sceneSuffix) == 0) {
            slugs.push_back(file.substr(0, file.size() - sceneSuffix.size()));
        }
    }
    std::sort(slugs.begin(), slugs.end());
    slugs.erase(std::unique(slugs.begin(), slugs.end()), slugs.end());
    for (const std::string& slug : slugs) {
        ProjectInfo info;
        if (read(slug, info, nullptr)) out.push_back(std::move(info));
    }
    // Deterministic order: project slug (name) ascending. The UI shows timestamps.
    std::sort(out.begin(), out.end(), [](const ProjectInfo& a, const ProjectInfo& b) {
        return a.slug < b.slug;
    });
    return true;
}

bool ProjectStore::remove(const std::string& slug, std::string& error) const {
    std::error_code ec;
    bool removedAny = false;
    for (const std::string& path : {scenePath(slug), metaPath(slug), foliageSidecarPath(slug),
             commandLogPath(slug)}) {
        if (!std::filesystem::exists(path, ec)) continue;
        if (std::filesystem::remove(path, ec)) removedAny = true;
    }
    if (!removedAny) {
        error = "project not found";
        return false;
    }
    if (ec) {
        error = "could not remove project: " + ec.message();
        return false;
    }
    return true;
}

bool ProjectStore::rename(const std::string& slug, const std::string& newName, std::string& outSlug,
                          std::string& error) const {
    ProjectInfo info;
    if (!read(slug, info, &error)) return false;
    const std::string newSlug = slugify(newName);
    outSlug = newSlug;
    info.name = newName.empty() ? displayNameFromSlug(newSlug) : newName;
    info.modifiedEpoch = nowEpochSeconds();
    if (newSlug == slug) {
        info.slug = slug;
        info.scenePath = scenePath(slug);
        info.metaPath = metaPath(slug);
        return writeMeta(info, error);
    }
    if (exists(newSlug)) {
        error = "a project named '" + newSlug + "' already exists";
        return false;
    }
    std::error_code ec;
    std::filesystem::rename(scenePath(slug), scenePath(newSlug), ec);
    if (ec) {
        error = "cannot rename project scene: " + ec.message();
        return false;
    }
    for (const auto& moveSidecar : {std::make_pair(foliageSidecarPath(slug), foliageSidecarPath(newSlug)),
             std::make_pair(commandLogPath(slug), commandLogPath(newSlug))}) {
        if (std::filesystem::exists(moveSidecar.first, ec)) {
            std::filesystem::rename(moveSidecar.first, moveSidecar.second, ec);
        }
    }
    std::filesystem::remove(metaPath(slug), ec);
    info.slug = newSlug;
    info.scenePath = scenePath(newSlug);
    info.metaPath = metaPath(newSlug);
    return writeMeta(info, error);
}

bool ProjectStore::duplicate(const std::string& slug, const std::string& newName,
                             std::string& outSlug, std::string& error) const {
    ProjectInfo info;
    if (!read(slug, info, &error)) return false;
    const std::string newSlug = slugify(newName);
    outSlug = newSlug;
    if (newSlug == slug || exists(newSlug)) {
        error = "a project named '" + newSlug + "' already exists";
        return false;
    }
    std::error_code ec;
    std::filesystem::copy_file(scenePath(slug), scenePath(newSlug),
        std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        error = "cannot copy project scene: " + ec.message();
        return false;
    }
    for (const auto& copySidecar : {std::make_pair(foliageSidecarPath(slug), foliageSidecarPath(newSlug)),
             std::make_pair(commandLogPath(slug), commandLogPath(newSlug))}) {
        if (std::filesystem::exists(copySidecar.first, ec)) {
            std::filesystem::copy_file(copySidecar.first, copySidecar.second,
                std::filesystem::copy_options::overwrite_existing, ec);
        }
    }
    const uint64_t now = nowEpochSeconds();
    info.slug = newSlug;
    info.name = newName.empty() ? displayNameFromSlug(newSlug) : newName;
    info.scenePath = scenePath(newSlug);
    info.metaPath = metaPath(newSlug);
    info.createdEpoch = now;
    info.modifiedEpoch = now;
    return writeMeta(info, error);
}
