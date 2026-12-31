// Standalone bounds/validation test for the cooked asset pack reader.
// Usage: asset_pack_bounds_test <directory-with-vkasset-fixtures>
// Fixture names encode the expectation:
//   ok_<label>_t<type>_<width>x<height>__<plaintext>.vkasset
//   reject_<label>.vkasset
#include "asset_pack.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

bool parseCount(const std::string& s, uint32_t& out) {
    if (s.empty()) return false;
    uint64_t value = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        value = value * 10u + static_cast<uint64_t>(c - '0');
        if (value > 0xffffffffull) return false;
    }
    out = static_cast<uint32_t>(value);
    return true;
}

bool checkOk(const std::string& stem, const std::string& path, std::string& detail) {
    const size_t sep = stem.find("__");
    if (sep == std::string::npos) {
        detail = "ok fixture missing __payload suffix";
        return false;
    }
    const std::string spec = stem.substr(0, sep);
    const std::string expectedPlain = stem.substr(sep + 2);
    const size_t tpos = spec.rfind("_t");
    if (tpos == std::string::npos || tpos + 4 > spec.size()) {
        detail = "ok fixture missing _t<digit>_<w>x<h>";
        return false;
    }
    const char typeChar = spec[tpos + 2];
    if (typeChar < '0' || typeChar > '9' || spec[tpos + 3] != '_') {
        detail = "ok fixture has malformed type spec";
        return false;
    }
    const size_t dpos = spec.find('x', tpos + 4);
    if (dpos == std::string::npos) {
        detail = "ok fixture missing <w>x<h>";
        return false;
    }
    uint32_t expType = static_cast<uint32_t>(typeChar - '0'), expW = 0, expH = 0;
    if (!parseCount(spec.substr(tpos + 4, dpos - (tpos + 4)), expW) ||
        !parseCount(spec.substr(dpos + 1), expH)) {
        detail = "ok fixture has malformed dims spec";
        return false;
    }
    assetpack::PackType type = assetpack::PackType::Blob;
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> payload;
    std::string error;
    if (!assetpack::readPayload(path, type, width, height, payload, error)) {
        detail = "unexpected reject: " + error;
        return false;
    }
    if (static_cast<uint32_t>(type) != expType || width != expW || height != expH) {
        detail = "header mismatch type=" + std::to_string(static_cast<uint32_t>(type)) +
            " dims=" + std::to_string(width) + "x" + std::to_string(height);
        return false;
    }
    const std::string plain(payload.begin(), payload.end());
    if (plain != expectedPlain) {
        detail = "payload mismatch size=" + std::to_string(payload.size());
        return false;
    }
    if (!error.empty()) {
        detail = "error string not cleared";
        return false;
    }
    detail = "type=" + std::to_string(static_cast<uint32_t>(type)) +
        " dims=" + std::to_string(width) + "x" + std::to_string(height) +
        " bytes=" + std::to_string(payload.size());
    return true;
}

bool checkReject(const std::string& path, std::string& detail) {
    assetpack::PackType type = assetpack::PackType::Blob;
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> payload;
    std::string error;
    if (assetpack::readPayload(path, type, width, height, payload, error)) {
        detail = "unexpected accept payload=" + std::to_string(payload.size());
        return false;
    }
    if (error.empty()) {
        detail = "reject without error message";
        return false;
    }
    if (!payload.empty()) {
        detail = "payload not cleared on failure";
        return false;
    }
    detail = error;
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: asset_pack_bounds_test <fixture-dir>\n");
        return 2;
    }
    const std::filesystem::path dir(argv[1]);
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        std::fprintf(stderr, "[pack-bounds] fixture directory missing: %s\n", argv[1]);
        return 2;
    }
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".vkasset") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
        std::fprintf(stderr, "[pack-bounds] no .vkasset fixtures in %s\n", argv[1]);
        return 2;
    }
    int failures = 0;
    int okCount = 0;
    int rejectCount = 0;
    for (const auto& file : files) {
        const std::string stem = file.stem().string();
        const std::string path = file.string();
        std::string detail;
        bool pass = false;
        if (stem.rfind("ok_", 0) == 0) {
            pass = checkOk(stem, path, detail);
            ++okCount;
        } else if (stem.rfind("reject_", 0) == 0) {
            pass = checkReject(path, detail);
            ++rejectCount;
        } else {
            detail = "unknown fixture prefix";
        }
        std::printf("[pack-bounds] %s -> %s (%s)\n", stem.c_str(),
            pass ? "PASS" : "FAIL", detail.c_str());
        if (!pass) ++failures;
    }
    std::printf("[pack-bounds] cases=%d ok=%d reject=%d failures=%d -> %s\n",
        okCount + rejectCount, okCount, rejectCount, failures,
        failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
