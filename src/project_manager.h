// World editor project management: named worlds stored under projects/worlds/.
// Each project is one scene manifest (<slug>.scene.json) plus a small metadata
// sidecar (<slug>.project.json) holding the display name, description, timestamps
// and the world summary shown in the editor's Projects tab.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct ProjectInfo {
    std::string slug;
    std::string name;
    std::string description;
    std::string scenePath; // projects/worlds/<slug>.scene.json
    std::string metaPath;  // projects/worlds/<slug>.project.json
    uint64_t createdEpoch = 0;
    uint64_t modifiedEpoch = 0;
    uint64_t formatVersion = 1;
    uint32_t bodies = 0;
    std::string terrainPreset;
    int terrainSeed = 0;
    float worldSizeMeters = 0.0f;
};

class ProjectStore {
public:
    explicit ProjectStore(std::string rootDir = "projects/worlds");

    const std::string& rootDir() const { return rootDir_; }

    // Lowercase ASCII slug: letters, digits and single underscores; never empty.
    static std::string slugify(const std::string& name);
    static std::string displayNameFromSlug(const std::string& slug);
    static uint64_t nowEpochSeconds();
    static std::string formatTime(uint64_t epochSeconds);

    std::string scenePath(const std::string& slug) const;
    std::string metaPath(const std::string& slug) const;
    std::string foliageSidecarPath(const std::string& slug) const;
    std::string commandLogPath(const std::string& slug) const;

    bool exists(const std::string& slug) const;
    // Lists projects ordered by slug (name); timestamps are exposed per entry.
    bool list(std::vector<ProjectInfo>& out, std::string* error = nullptr) const;
    bool read(const std::string& slug, ProjectInfo& out, std::string* error = nullptr) const;
    bool writeMeta(const ProjectInfo& info, std::string& error) const;
    bool remove(const std::string& slug, std::string& error) const;
    bool rename(const std::string& slug, const std::string& newName, std::string& outSlug,
                std::string& error) const;
    bool duplicate(const std::string& slug, const std::string& newName, std::string& outSlug,
                   std::string& error) const;

    static std::string metaToJson(const ProjectInfo& info);
    static bool metaFromJson(const std::string& text, ProjectInfo& out, std::string& error);

private:
    std::string rootDir_;
};
