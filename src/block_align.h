// Building-block alignment: face-to-face snapping, flush bay rows, yaw
// quantisation and footprint ground snapping.
//
// World axes: right-handed, +Y up, +Z forward (yaw 0). A block's local +X is
// its width (bays along a wall), +Y up, +Z its wall normal / thickness.
#pragma once

#include <glm/glm.hpp>

#include <vector>

namespace blockalign {

glm::mat3 rotationY(float yawRad);
float wrapRad(float a);
float quantizeYaw(float yawRad, float stepDeg = 90.0f);
glm::vec3 forwardFromYaw(float yawRad);
float yawFromForward(const glm::vec3& forward);

struct BlockBox {
    glm::vec3 center{0.0f};
    glm::vec3 halfExtents{0.5f};
    float yawRad = 0.0f;
};

// Half extent of a yaw-rotated box projected on a world direction.
float halfExtentAlong(const BlockBox& box, const glm::vec3& worldDir);

// Face normal in world space; targetLocalFaceNormal is the outward normal of
// the target face in target local space (for example (0, 1, 0) for its top).
glm::vec3 faceNormalWorld(const BlockBox& box, const glm::vec3& localFaceNormal);

struct FaceSnap {
    bool valid = false;
    glm::vec3 position{0.0f};
    float yawRad = 0.0f;
    glm::vec3 contactPoint{0.0f};
    float gap = 0.0f; // surface-to-surface distance along the face normal
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
};

// Moves the moving block so its opposite face meets the target face flush at
// the requested epsilon gap; the moving block inherits the target yaw.
FaceSnap snapFaceToFace(const BlockBox& moving, const BlockBox& target,
                        const glm::vec3& targetLocalFaceNormal, float epsilon = 0.002f);

struct RowSpec {
    int count = 4;
    float bayWidth = 2.0f;  // local X extent per bay
    float bayDepth = 0.4f;  // local Z extent
    float bayHeight = 3.0f; // local Y extent
    float epsilon = 0.002f; // along-line gap between neighbouring faces
    glm::vec3 lineStart{0.0f}; // world x/z centre of the first bay
    glm::vec3 lineDir{1.0f, 0.0f, 0.0f}; // horizontal row direction
    float baseBottomY = 0.0f;
};

// Even row of flush bays: local +X follows lineDir, local +Z is the wall
// normal, every bay shares the same bottom-face Y.
std::vector<BlockBox> alignBaysAlongLine(const RowSpec& spec);

struct GroundSnap {
    bool ok = false;
    float lowestSample = 0.0f;
    float highestSample = 0.0f;
    float slope = 0.0f;
    float sinkMargin = 0.0f;
    float baseY = 0.0f; // world Y for the block bottom face
};

// Takes terrain/floor samples under the footprint (lowest under the visible
// base) and returns the bottom-face Y with a slope sink margin so a downhill
// rim never floats.
GroundSnap snapBaseToGround(const float* samples, int count, float footprintRadius,
                            float minSink = 0.02f);

} // namespace blockalign
