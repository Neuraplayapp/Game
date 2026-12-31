// Spline tool (E21): one spline serves fences, walls, roads and paths.
// The pure math lives here so both the editor commands and the self-test use
// the same resampling, terrain-following and heading rules.
#pragma once

#include <glm/glm.hpp>

#include <functional>
#include <string>
#include <vector>

namespace spline_tool {

// One arc-length station along a Catmull-Rom spline in world XZ.
struct Sample {
    glm::vec2 pos{0.0f, 0.0f};     // world XZ on the curve
    glm::vec2 tangent{1.0f, 0.0f}; // unit direction of travel in XZ
    float distance = 0.0f;         // arc length from the start of the curve
};

// Resamples a Catmull-Rom curve through `points` (XZ control points, at least 2)
// at arc-length stations `startOffset`, `startOffset + spacing`, ... .
// Stations beyond the curve end are dropped. Returns an empty list for < 2 points.
std::vector<Sample> sampleSpline(const std::vector<glm::vec2>& points, float spacing,
                                 float startOffset = 0.0f);

// One repeating piece along the spline. Local +X of the piece (its length axis)
// is rotated to the spline tangent by yawDeg and tilted along the tangent by
// rollDeg so the piece follows rising or falling ground. The engine transform
// convention is R_y(yaw) * R_x(pitch) * R_z(roll), so +X maps to
// (cos(yaw), -sin(yaw)) in XZ and roll lifts the +X end.
struct PiecePlacement {
    glm::vec2 pos{0.0f, 0.0f}; // piece centre in world XZ
    float baseY = 0.0f;        // terrain height at the piece centre
    float yawDeg = 0.0f;       // heading of local +X along the spline tangent
    float rollDeg = 0.0f;      // slope tilt along the tangent (positive = rises ahead)
    float distance = 0.0f;     // arc length of the piece centre
};

// Stations for repeating pieces of `pieceLength` along the spline. The first
// piece centre sits half a piece after the start so pieces span the whole curve.
// `heightAt(x, z)` returns the walkable ground height used for baseY and the
// slope tilt (sampled at +-0.45 * pieceLength along the tangent).
std::vector<PiecePlacement> fencePlacements(const std::vector<glm::vec2>& points,
    float pieceLength, float spacing,
    const std::function<float(float, float)>& heightAt);

// One road stroke dab: centre on the terrain surface, world radius, arc length.
struct RoadDab {
    glm::vec3 center{0.0f}; // (x, terrain height, z)
    float radius = 1.0f;    // overlap radius so adjacent dabs form one strip
    float distance = 0.0f;
};

// Road stroke stations along the spline, centred on the terrain height field.
// `width` is the visible road width; dabs are wide enough to overlap along the
// curve so the strip has no gaps on straight sections.
std::vector<RoadDab> roadDabs(const std::vector<glm::vec2>& points, float width,
    float spacing, const std::function<float(float, float)>& heightAt);

// Tangent of the spline at the point closest to `pos` (XZ).
glm::vec2 nearestTangent(const std::vector<glm::vec2>& points, glm::vec2 pos);

// Pure self-test of resampling, heading, terrain-following and road overlap.
bool selfTest(std::string& report);

} // namespace spline_tool
