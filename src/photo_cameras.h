// E24: twelve fixed reference cameras and live/reference image comparison.
// Pure camera rig + image comparison helpers with no renderer dependency.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace photo {

struct FixedCamera {
    std::string name;
    glm::vec3 eye{0.0f};
    glm::vec3 look{0.0f};
};

struct CameraRig {
    glm::vec3 focus{2.0f, 1.5f, 3.0f};
    float radius = 8.0f;
    float height = 1.6f;
    std::vector<FixedCamera> cameras;

    // Build the twelve deterministic cameras around focus/radius/height.
    void buildDefault(const glm::vec3& focusIn = glm::vec3(2.0f, 1.5f, 3.0f),
                      float radiusIn = 8.0f, float heightIn = 1.6f);
    bool loadFile(const std::string& path, std::string& error);
    bool saveFile(const std::string& path, std::string& error) const;
};

int cameraCount();
bool applyCamera(const CameraRig& rig, int index1Based, glm::vec3& eye, glm::vec3& look);
bool selfTest(std::string& report);

struct Image {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
    bool valid() const { return width > 0 && height > 0 && rgba.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 4u; }
};

bool loadImage(const std::string& path, Image& out, std::string& error);

struct CompareResult {
    bool valid = false;
    int width = 0;
    int height = 0;
    double meanAbs = 0.0;   // 0..255 mean absolute RGB difference
    double maxAbs = 0.0;
    double psnr = 0.0;      // dB, 99 for identical
    double percentOver8 = 0.0;
};
CompareResult compareImages(const Image& live, const Image& reference);

} // namespace photo
