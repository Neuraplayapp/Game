#include "project_manager.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

int gChecks = 0;
int gFailures = 0;

void check(bool cond, const char* label) {
    ++gChecks;
    if (!cond) {
        ++gFailures;
        std::printf("  FAIL %s\n", label);
    }
}

void writeFile(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

bool fileExists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

} // namespace

int main() {
    const std::string root = "build/tests/project_manager_tmp";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);

    check(ProjectStore::slugify("My Great World!") == "my_great_world", "slugify words");
    check(ProjectStore::slugify("  --  ") == "world", "slugify fallback");
    check(ProjectStore::slugify("Hemlock Castle Town (v2)") == "hemlock_castle_town_v2",
        "slugify punctuation");
    check(ProjectStore::displayNameFromSlug("hemlock_castle") == "Hemlock Castle",
        "display name from slug");

    ProjectStore store(root);
    std::filesystem::create_directories(root, ec);
    ProjectInfo info;
    info.slug = "demo_world";
    info.name = "Demo World";
    info.description = "A test \"quoted\" world";
    info.scenePath = store.scenePath(info.slug);
    info.metaPath = store.metaPath(info.slug);
    info.createdEpoch = 1700000000ull;
    info.modifiedEpoch = 1700000100ull;
    info.bodies = 42;
    info.terrainPreset = "valley_ridge";
    info.terrainSeed = 1337;
    info.worldSizeMeters = 96.0f;

    writeFile(info.scenePath, "{\"version\": 2}\n");
    writeFile(store.foliageSidecarPath(info.slug), "{\"cells\": []}\n");
    std::string error;
    check(store.writeMeta(info, error), "writeMeta");
    check(fileExists(info.metaPath), "meta file exists");

    ProjectInfo back;
    check(store.read(info.slug, back, &error), "read metadata");
    check(back.name == "Demo World", "name round-trip");
    check(back.description == "A test \"quoted\" world", "description escape round-trip");
    check(back.bodies == 42u, "bodies round-trip");
    check(back.createdEpoch == 1700000000ull && back.modifiedEpoch == 1700000100ull,
        "timestamps round-trip");
    check(back.terrainPreset == "valley_ridge" && back.terrainSeed == 1337, "terrain round-trip");
    check(back.worldSizeMeters > 95.9f && back.worldSizeMeters < 96.1f, "world size round-trip");

    std::vector<ProjectInfo> listed;
    check(store.list(listed, &error), "list");
    check(listed.size() == 1u && listed[0].slug == "demo_world", "list contains demo_world");

    std::string dupSlug;
    error.clear();
    check(store.duplicate("demo_world", "Demo Copy", dupSlug, error), "duplicate");
    if (!error.empty()) std::printf("  duplicate error: %s\n", error.c_str());
    check(dupSlug == "demo_copy", "duplicate slug");
    check(fileExists(store.scenePath("demo_copy")), "duplicate scene copied");
    check(fileExists(store.foliageSidecarPath("demo_copy")), "duplicate sidecar copied");
    ProjectInfo dupInfo;
    check(store.read("demo_copy", dupInfo, &error), "duplicate metadata readable");
    check(dupInfo.name == "Demo Copy", "duplicate name");
    check(dupInfo.bodies == 42u, "duplicate keeps body summary");

    std::string renamedSlug;
    check(store.rename("demo_copy", "Renamed Place", renamedSlug, error), "rename");
    check(renamedSlug == "renamed_place", "rename slug");
    check(!store.exists("demo_copy"), "old slug gone after rename");
    check(store.exists("renamed_place"), "new slug exists after rename");
    check(fileExists(store.foliageSidecarPath("renamed_place")), "sidecar follows rename");

    check(store.rename("renamed_place", "Demo World", renamedSlug, error) == false,
        "rename collision rejected");

    // Scene without metadata falls back to the scene file.
    writeFile(store.scenePath("bare_scene"), "{\"version\": 2}\n");
    ProjectInfo bare;
    check(store.read("bare_scene", bare, &error), "bare scene read");
    check(bare.name == "Bare Scene", "bare scene display name");
    check(bare.modifiedEpoch != 0, "bare scene modified time");

    check(store.remove("renamed_place", error), "remove renamed");
    check(!store.exists("renamed_place"), "removed scene gone");
    check(!fileExists(store.metaPath("renamed_place")), "removed meta gone");
    check(store.remove("bare_scene", error), "remove bare");
    check(store.remove("demo_world", error), "remove demo");
    listed.clear();
    store.list(listed, &error);
    check(listed.empty(), "list empty after cleanup");

    std::filesystem::remove_all(root, ec);
    std::printf("[project-manager-test] checks=%d failures=%d -> %s\n", gChecks, gFailures,
        gFailures == 0 ? "PASS" : "FAIL");
    return gFailures == 0 ? 0 : 1;
}
