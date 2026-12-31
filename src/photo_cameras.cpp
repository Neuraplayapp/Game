#include "photo_cameras.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#include <stb_image.h>

namespace photo {

namespace {
constexpr float kPi = 3.14159265358979323846f;

bool finiteVec(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
} // namespace

int cameraCount() { return 12; }

void CameraRig::buildDefault(const glm::vec3& focusIn, float radiusIn, float heightIn) {
    focus = focusIn;
    radius = radiusIn;
    height = heightIn;
    cameras.clear();
    cameras.reserve(static_cast<size_t>(cameraCount()));
    auto orbit = [&](const char* name, float azDeg, float distScale, float heightOffset,
                     float lookLift) {
        FixedCamera c;
        c.name = name;
        const float az = glm::radians(azDeg);
        c.eye = focus + glm::vec3(std::sin(az), 0.0f, std::cos(az)) * (radius * distScale);
        c.eye.y = focus.y + height * heightOffset;
        c.look = focus + glm::vec3(0.0f, lookLift, 0.0f);
        cameras.push_back(c);
    };
    orbit("front wide", 0.0f, 1.00f, 1.0f, 0.30f);
    orbit("front right", 30.0f, 1.00f, 1.0f, 0.25f);
    orbit("right", 60.0f, 1.00f, 1.0f, 0.25f);
    orbit("rear right", 90.0f, 1.00f, 1.0f, 0.25f);
    orbit("rear wide", 120.0f, 1.00f, 1.0f, 0.30f);
    orbit("rear left", 150.0f, 1.00f, 1.0f, 0.25f);
    orbit("left", 180.0f, 1.00f, 1.0f, 0.25f);
    orbit("front left", 210.0f, 1.00f, 1.0f, 0.25f);
    orbit("high front", 330.0f, 0.90f, 1.60f, 0.10f);
    orbit("high rear", 150.0f, 0.90f, 1.60f, 0.10f);
    orbit("low front", 30.0f, 0.80f, 0.35f, 0.45f);
    orbit("close detail", 0.0f, 0.40f, 1.00f, 0.15f);
}

bool CameraRig::loadFile(const std::string& path, std::string& error) {
    error.clear();
    std::ifstream in(path);
    if (!in) {
        error = "cannot open camera file: " + path;
        return false;
    }
    CameraRig loaded;
    loaded.cameras.clear();
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string key;
        ls >> key;
        if (key == "focus") {
            if (!(ls >> loaded.focus.x >> loaded.focus.y >> loaded.focus.z) ||
                !finiteVec(loaded.focus)) {
                error = "bad focus line " + std::to_string(lineNo);
                return false;
            }
        } else if (key == "radius") {
            if (!(ls >> loaded.radius) || !std::isfinite(loaded.radius) ||
                loaded.radius < 0.25f || loaded.radius > 1000.0f) {
                error = "bad radius line " + std::to_string(lineNo);
                return false;
            }
        } else if (key == "height") {
            if (!(ls >> loaded.height) || !std::isfinite(loaded.height)) {
                error = "bad height line " + std::to_string(lineNo);
                return false;
            }
        } else if (key == "camera") {
            FixedCamera c;
            if (!(ls >> c.name >> c.eye.x >> c.eye.y >> c.eye.z >> c.look.x >> c.look.y >>
                  c.look.z) ||
                !finiteVec(c.eye) || !finiteVec(c.look)) {
                error = "bad camera line " + std::to_string(lineNo);
                return false;
            }
            for (char& ch : c.name) {
                if (ch == '_') ch = ' ';
            }
            loaded.cameras.push_back(c);
        }
    }
    if (static_cast<int>(loaded.cameras.size()) != cameraCount()) {
        error = "camera file must define exactly " + std::to_string(cameraCount()) +
            " cameras (found " + std::to_string(loaded.cameras.size()) + ")";
        return false;
    }
    *this = loaded;
    return true;
}

bool CameraRig::saveFile(const std::string& path, std::string& error) const {
    error.clear();
    std::ofstream out(path, std::ios::trunc);
    if (!out) {
        error = "cannot write camera file: " + path;
        return false;
    }
    out.precision(6);
    out << "# E24 fixed reference cameras\n";
    out << "focus " << focus.x << " " << focus.y << " " << focus.z << "\n";
    out << "radius " << radius << "\n";
    out << "height " << height << "\n";
    for (const FixedCamera& c : cameras) {
        std::string nameToken = c.name;
        for (char& ch : nameToken) {
            if (ch == ' ') ch = '_';
        }
        out << "camera " << nameToken << " " << c.eye.x << " " << c.eye.y << " " << c.eye.z <<
            " " << c.look.x << " " << c.look.y << " " << c.look.z << "\n";
    }
    return static_cast<bool>(out);
}

bool applyCamera(const CameraRig& rig, int index1Based, glm::vec3& eye, glm::vec3& look) {
    if (index1Based < 1 || index1Based > static_cast<int>(rig.cameras.size())) return false;
    const FixedCamera& c = rig.cameras[static_cast<size_t>(index1Based - 1)];
    eye = c.eye;
    look = c.look;
    return true;
}

bool selfTest(std::string& report) {
    CameraRig rig;
    rig.buildDefault();
    bool countOk = static_cast<int>(rig.cameras.size()) == cameraCount();
    bool namesOk = true;
    bool finiteOk = true;
    bool distinctOk = true;
    bool forwardOk = true;
    for (size_t i = 0; i < rig.cameras.size(); ++i) {
        const FixedCamera& c = rig.cameras[i];
        if (c.name.empty()) namesOk = false;
        if (!finiteVec(c.eye) || !finiteVec(c.look)) finiteOk = false;
        if (glm::length(c.look - c.eye) < 0.5f) forwardOk = false;
        for (size_t j = 0; j < i; ++j) {
            if (rig.cameras[j].name == c.name) namesOk = false;
            if (glm::length(rig.cameras[j].eye - c.eye) < 0.25f) distinctOk = false;
        }
    }
    auto parseRoundTrip = [&]() -> bool {
        const std::string tmp = "build/tests/e24_cameras_selftest.txt";
        std::string err;
        if (!rig.saveFile(tmp, err)) return false;
        CameraRig back;
        if (!back.loadFile(tmp, err)) return false;
        if (back.cameras.size() != rig.cameras.size()) return false;
        for (size_t i = 0; i < rig.cameras.size(); ++i) {
            if (glm::length(back.cameras[i].eye - rig.cameras[i].eye) > 1e-3f) return false;
            if (glm::length(back.cameras[i].look - rig.cameras[i].look) > 1e-3f) return false;
        }
        return true;
    };
    const bool roundTrip = parseRoundTrip();
    glm::vec3 eye, look;
    const bool applyOk = applyCamera(rig, 1, eye, look) && applyCamera(rig, cameraCount(), eye, look) &&
        !applyCamera(rig, 0, eye, look) && !applyCamera(rig, cameraCount() + 1, eye, look);
    const bool pass = countOk && namesOk && finiteOk && distinctOk && forwardOk && roundTrip &&
        applyOk;
    report = "cameras=" + std::to_string(rig.cameras.size()) +
        " names=" + std::to_string(namesOk ? 1 : 0) +
        " finite=" + std::to_string(finiteOk ? 1 : 0) +
        " distinct=" + std::to_string(distinctOk ? 1 : 0) +
        " forward=" + std::to_string(forwardOk ? 1 : 0) +
        " roundtrip=" + std::to_string(roundTrip ? 1 : 0) +
        " apply=" + std::to_string(applyOk ? 1 : 0) +
        " -> " + (pass ? "PASS" : "FAIL");
    return pass;
}

bool loadImage(const std::string& path, Image& out, std::string& error) {
    error.clear();
    out = Image{};
    int w = 0, h = 0, channels = 0;
    stbi_uc* pixels = stbi_load(path.c_str(), &w, &h, &channels, 4);
    if (pixels == nullptr || w <= 0 || h <= 0) {
        error = "cannot load image " + path + ": " +
            (stbi_failure_reason() ? stbi_failure_reason() : "unknown");
        if (pixels != nullptr) stbi_image_free(pixels);
        return false;
    }
    out.width = w;
    out.height = h;
    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
    out.rgba.assign(pixels, pixels + count);
    stbi_image_free(pixels);
    return true;
}

CompareResult compareImages(const Image& live, const Image& reference) {
    CompareResult r;
    if (!live.valid() || !reference.valid()) return r;
    r.valid = true;
    r.width = live.width;
    r.height = live.height;
    double sum = 0.0;
    double maxAbs = 0.0;
    double over = 0.0;
    const size_t count = static_cast<size_t>(live.width) * static_cast<size_t>(live.height);
    for (int y = 0; y < live.height; ++y) {
        const int ry = (reference.height == live.height)
            ? y : static_cast<int>((static_cast<long long>(y) * reference.height) / live.height);
        for (int x = 0; x < live.width; ++x) {
            const int rx = (reference.width == live.width)
                ? x : static_cast<int>((static_cast<long long>(x) * reference.width) / live.width);
            const size_t li = (static_cast<size_t>(y) * static_cast<size_t>(live.width) +
                static_cast<size_t>(x)) * 4u;
            const size_t ri = (static_cast<size_t>(ry) * static_cast<size_t>(reference.width) +
                static_cast<size_t>(rx)) * 4u;
            for (int c = 0; c < 3; ++c) {
                const double d = std::fabs(static_cast<double>(live.rgba[li + c]) -
                    static_cast<double>(reference.rgba[ri + c]));
                sum += d;
                maxAbs = std::max(maxAbs, d);
                if (d > 8.0) over += 1.0;
            }
        }
    }
    const double n = static_cast<double>(count) * 3.0;
    r.meanAbs = n > 0.0 ? sum / n : 0.0;
    r.maxAbs = maxAbs;
    r.percentOver8 = n > 0.0 ? 100.0 * over / n : 0.0;
    r.psnr = r.meanAbs <= 1e-9 ? 99.0 : 20.0 * std::log10(255.0 / r.meanAbs);
    return r;
}

} // namespace photo
