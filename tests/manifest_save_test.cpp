// Atomic save, read-back validation and fault-injection test for scene manifests.
#include "asset_contract.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

int main(int argc, char** argv) {
    const std::filesystem::path dir = argc > 1 ? std::filesystem::path(argv[1])
                                               : std::filesystem::path("build/tests/manifest_save");
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    bool ok = true;
    int cases = 0;
    auto check = [&](const char* name, bool cond) {
        ++cases;
        std::printf("[manifest-save] %s -> %s\n", name, cond ? "PASS" : "FAIL");
        if (!cond) ok = false;
    };
    auto readAll = [](const std::string& p, std::string& out) {
        std::ifstream in(p, std::ios::binary);
        if (!in) return false;
        std::ostringstream ss;
        ss << in.rdbuf();
        out = ss.str();
        return true;
    };
    auto writeAll = [](const std::string& p, const std::string& s) {
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(s.data(), static_cast<std::streamsize>(s.size()));
        out.close();
        return static_cast<bool>(out);
    };
    auto dropLines = [](const std::string& text, bool dropChecksum, bool dropVersion) {
        std::string out;
        size_t pos = 0;
        while (pos < text.size()) {
            const size_t nl = text.find('\n', pos);
            const size_t next = (nl == std::string::npos) ? text.size() : nl + 1;
            const std::string line = text.substr(pos, next - pos);
            size_t t = 0;
            while (t < line.size() && (line[t] == ' ' || line[t] == '\t')) ++t;
            const bool isChecksum = line.compare(t, 10, "\"checksum\"") == 0;
            const bool isVersion = line.compare(t, 9, "\"version\"") == 0;
            if (!(dropChecksum && isChecksum) && !(dropVersion && isVersion)) out += line;
            pos = next;
        }
        if (dropChecksum) {
            // The checksum is a normal last JSON member now; dropping its line must also
            // drop the comma that separated it from the previous member.
            const size_t comma = out.rfind(",\n");
            if (comma != std::string::npos) out.erase(comma, 1);
        }
        return out;
    };

    SceneManifest m;
    m.terrainSeed = 4242;
    m.terrainPreset = "flat";
    m.hasEnvironment = true;
    m.skyPath = "assets/sky.hdr";
    m.sunElevation = 35.0f;
    m.sunAzimuth = 120.0f;
    m.wetness = 1.0f;
    m.rainIntensity = 0.8f;
    m.puddleAmount = 0.6f;
    m.cloudCoverage = 0.4f;
    m.cloudDensity = 0.5f;
    m.fogDensity = 0.02f;
    m.playerPose.present = true;
    m.playerPose.position = {1.0f, 2.0f, 3.0f};
    m.playerPose.yaw = 45.0f;
    m.playerPose.pitch = -10.0f;
    m.playerPose.mode = "walk";
    CsgOp op;
    op.type = CsgOpType::CarveSphere;
    op.center = {1.0f, 2.0f, 3.0f};
    op.radius = 2.5f;
    m.csgOps.push_back(op);
    ManifestInstance inst;
    inst.persistentId = 301;
    inst.assetId = 3002;
    inst.transform = glm::translate(glm::mat4(1.0f), glm::vec3(2.0f, 1.5f, 3.0f));
    inst.anchored = true;
    inst.materialOverrideId = 6;
    inst.customName = "Wall \"one\"";
    inst.locked = true;
    inst.group = "walls";
    inst.lightType = 2;
    inst.lightLumens = 250.0f;
    inst.lightKelvin = 1900.0f;
    inst.lightRadius = 9.0f;
    inst.lightConeDeg = 45.0f;
    inst.lightFlicker = 0.35f;
    inst.lightCastShadow = true;
    m.instances.push_back(inst);
    CustomAssetDecl ca;
    ca.assetId = 8120;
    ca.sourcePath = "assets_src/packs/zz/classic.glb";
    ca.metaPath = "meta.json";
    ca.unitScale = 1.0f;
    m.customAssets.push_back(ca);
    MaterialOverride mo;
    mo.target = "wall";
    mo.albedo = "a";
    mo.pomScale = 0.5f;
    m.materialOverrides.push_back(mo);

    const std::string path = (dir / "save.scene.json").string();
    std::string err;
    check("save_initial", saveSceneManifest(path, m, err));
    SceneManifest loaded;
    check("load_initial", loadSceneManifest(path, loaded, err));
    check("roundtrip_fields", loaded.terrainSeed == 4242 && loaded.csgOps.size() == 1 &&
        loaded.instances.size() == 1 && loaded.instances[0].customName == inst.customName &&
        loaded.instances[0].locked && loaded.instances[0].group == "walls" &&
        loaded.instances[0].materialOverrideId == 6 && loaded.instances[0].lightType == 2 &&
        loaded.customAssets.size() == 1 && loaded.materialOverrides.size() == 1 &&
        loaded.hasEnvironment && loaded.playerPose.present && loaded.playerPose.mode == "walk");

    SceneManifest m2 = m;
    m2.terrainSeed = 9999;
    m2.instances[0].customName = "Renamed";
    ManifestInstance second = inst;
    second.persistentId = 302;
    m2.instances.push_back(second);
    check("save_replace", saveSceneManifest(path, m2, err));
    SceneManifest l2;
    check("load_replace", loadSceneManifest(path, l2, err) && l2.terrainSeed == 9999 &&
        l2.instances.size() == 2 && l2.instances[0].customName == "Renamed");
    check("no_tmp_left", !std::filesystem::exists(path + ".tmp"));

    // Fault injection 1: destination is a directory. The atomic replace must fail
    // without deleting the destination.
    const std::string dstDir = (dir / "destdir").string();
    std::filesystem::create_directories(dstDir, ec);
    check("replace_into_dir_fails", !saveSceneManifest(dstDir, m, err));
    check("dst_dir_preserved", std::filesystem::is_directory(dstDir, ec));
    check("no_tmp_after_dir_failure", !std::filesystem::exists(dstDir + ".tmp"));

    // Fault injection 2: the temp path is blocked by a directory. The save must fail
    // and leave the previously saved destination untouched.
    const std::string blocked = (dir / "blocked.scene.json").string();
    check("save_baseline_before_block", saveSceneManifest(blocked, m, err));
    std::filesystem::create_directories(blocked + ".tmp", ec);
    check("save_with_blocked_tmp_fails", !saveSceneManifest(blocked, m2, err));
    SceneManifest l3;
    check("existing_preserved_after_failure", loadSceneManifest(blocked, l3, err) &&
        l3.terrainSeed == 4242 && l3.instances.size() == 1);

    // Integrity checksum and manifest version validation (audit P1-4 remainder).
    std::string savedText;
    check("saved_file_readable", readAll(path, savedText) && !savedText.empty());
    check("checksum_line_present", savedText.find("\"checksum\": \"") != std::string::npos);
    const std::string legacyPath = (dir / "legacy_no_checksum.scene.json").string();
    const std::string legacyText = dropLines(savedText, true, false);
    check("legacy_fixture_written", legacyText != savedText && writeAll(legacyPath, legacyText));
    SceneManifest legacyOut;
    check("legacy_without_checksum_loads", loadSceneManifest(legacyPath, legacyOut, err) &&
        legacyOut.terrainSeed == 9999 && legacyOut.instances.size() == 2);

    const std::string tamperPath = (dir / "tampered.scene.json").string();
    std::string tampered = savedText;
    const std::string seedNeedle = "\"terrainSeed\": 9999";
    const size_t seedAt = tampered.find(seedNeedle);
    check("tamper_fixture_found", seedAt != std::string::npos);
    if (seedAt != std::string::npos) {
        tampered.replace(seedAt, seedNeedle.size(), "\"terrainSeed\": 9998");
    }
    check("tamper_fixture_written", writeAll(tamperPath, tampered));
    SceneManifest tamperOut;
    std::string tamperErr;
    check("tampered_manifest_rejected", !loadSceneManifest(tamperPath, tamperOut, tamperErr) &&
        tamperErr.find("checksum mismatch") != std::string::npos);

    const std::string badMacPath = (dir / "malformed_checksum.scene.json").string();
    std::string badMac = savedText;
    const size_t macKey = badMac.find("\"checksum\": \"");
    if (macKey != std::string::npos) {
        const size_t hexStart = macKey + 13;
        for (size_t k = 0; k < 16 && hexStart + k < badMac.size(); ++k) badMac[hexStart + k] = 'z';
    }
    check("malformed_checksum_fixture_written", macKey != std::string::npos &&
        writeAll(badMacPath, badMac));
    SceneManifest badMacOut;
    std::string badMacErr;
    check("malformed_checksum_rejected", !loadSceneManifest(badMacPath, badMacOut, badMacErr) &&
        badMacErr.find("malformed") != std::string::npos);

    const std::string futurePath = (dir / "future_version.scene.json").string();
    std::string futureText = legacyText;
    const size_t versionAt = futureText.find("\"version\": 2");
    check("future_version_fixture_found", versionAt != std::string::npos);
    if (versionAt != std::string::npos) futureText.replace(versionAt, 12, "\"version\": 3");
    check("future_version_fixture_written", writeAll(futurePath, futureText));
    SceneManifest futureOut;
    std::string futureErr;
    check("future_version_rejected", !loadSceneManifest(futurePath, futureOut, futureErr) &&
        futureErr.find("unsupported manifest version 3") != std::string::npos);

    const std::string noVersionPath = (dir / "missing_version.scene.json").string();
    const std::string noVersionText = dropLines(legacyText, false, true);
    check("missing_version_fixture_written", noVersionText != legacyText &&
        writeAll(noVersionPath, noVersionText));
    SceneManifest noVersionOut;
    std::string noVersionErr;
    check("missing_version_rejected", !loadSceneManifest(noVersionPath, noVersionOut, noVersionErr) &&
        noVersionErr.find("missing numeric version") != std::string::npos);

    std::printf("[manifest-save] cases=%d failures=%d -> %s\n", cases, ok ? 0 : 1,
        ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
