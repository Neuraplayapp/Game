#pragma once

// E22 fidelity reference props: 18% grey card, chrome ball and a 24-patch colour
// chart, per-pixel / zone frame sampling and the full-room fidelity checklist.
// Headless: no renderer or Vulkan dependency, unit-tested by fidelity_chart_test.

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace fidelity_chart {

enum class Prop : int {
    GreyCard = 0,
    ChromeBall = 1,
    ColourChart = 2,
    Count = 3
};

constexpr int kPropCount = 3;
constexpr uint32_t kFirstAssetId = 3200; // 3200 grey card, 3201 chrome ball, 3202 colour chart
constexpr int kFirstMaterial = 32;       // 32 grey card, 33 chrome ball, 34 colour chart
constexpr float kGreyReflectance = 0.18f;
constexpr int kChartCols = 6;
constexpr int kChartRows = 4;
constexpr int kChartPatches = kChartCols * kChartRows;
constexpr int kChartCellPx = 64;         // cell size of the generated chart texture
constexpr int kChartTexW = kChartCols * kChartCellPx;
constexpr int kChartTexH = kChartRows * kChartCellPx;

struct Patch {
    const char* name;
    float sr, sg, sb; // sRGB 0..1 (classic 24-patch colour chart)
};

const Patch& chartPatch(int index);          // 0..23, row-major from top-left
glm::vec3 chartPatchLinear(int index);       // linear reflectance (unlit)

const char* propName(Prop prop);
bool parseProp(const std::string& text, Prop& out); // name or 0..2

// Procedural sRGB chart texture: 6x4 patches on a dark neutral surround.
void buildChartTexture(std::vector<uint8_t>& rgba); // kChartTexW x kChartTexH

struct Vert {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};

// Procedural prop meshes in metres, pivot at the base centre, front toward +Z.
//   GreyCard    0.60 x 0.60 x 0.012 m vertical card
//   ChromeBall  0.30 m diameter UV sphere resting on the ground
//   ColourChart 0.72 x 0.48 x 0.012 m vertical chart
void buildPropMesh(Prop prop, std::vector<Vert>& verts, std::vector<uint32_t>& indices);

// Photographic conversions.
double srgbFromLinear(double linear);
double linearFromSrgb(double srgb);
// Expected display-linear value of an 18% card lit by `incidentLux` under a
// camera set to `cameraEv100` (ISO 100): 0.18 * 2^(EV_card - EV_camera).
double expectedGreyLinear(double incidentLux, double cameraEv100);
double expectedGreySrgb8(double incidentLux, double cameraEv100);
// Camera EV100 implied by the engine's exposure multiplier: display linear =
// sceneReferred * exposure and sceneReferred = physicalLuminance * engineScale,
// so 2^EV = kGreyReflectance * ISO / (K * engineScale * exposure).
double cameraEv100FromExposure(double exposure, double engineLightScale = 10.0);

struct ZoneStats {
    int pixels = 0;
    double meanR = 0.0, meanG = 0.0, meanB = 0.0; // 0..255
    double meanLuma = 0.0;                        // Rec.709 on 0..255
    double minLuma = 0.0, maxLuma = 0.0;
    double stdLuma = 0.0;
    double meanSat = 0.0;                         // (max-min)/max channel, 0..1
};

// Inclusive [x0,x1] x [y0,y1] pixel rectangle of an RGBA8 frame (row 0 = top).
ZoneStats sampleZone(const uint8_t* rgba, int width, int height,
                     int x0, int y0, int x1, int y1);

// Single pixel sample; outRgba gets RGBA, luma the Rec.709 luma (0..255).
bool samplePixel(const uint8_t* rgba, int width, int height, int x, int y,
                 uint8_t outRgba[4], double& outLuma);

// Colour error of a chart zone sampled in `cols` x `rows` cell sub-rectangles
// (each cell's centre 60% is sampled). `referenceLuma` is the measured grey-card
// luma used to normalise; patches are compared in linear light as reflectance
// ratios r/g/b relative to the grey card (0.18).
struct ChartReport {
    int patches = 0;
    double meanError = 0.0; // mean absolute reflectance-ratio error over all patches
    double maxError = 0.0;
    double neutralError = 0.0; // mean error of the six neutral patches (row 3 + white)
    double measured[kChartPatches][3] = {};
    double expected[kChartPatches][3] = {};
};
ChartReport measureChart(const uint8_t* rgba, int width, int height,
                         int x0, int y0, int x1, int y1, double greyLinear);

// White balance of the grey card: R/G and B/G channel ratios (1.0 = neutral).
struct WhiteBalance {
    double rOverG = 1.0;
    double bOverG = 1.0;
    double deviation = 0.0; // max(|rOverG-1|, |bOverG-1|)
};
WhiteBalance greyCardWhiteBalance(const ZoneStats& grey);

// Full-room fidelity checklist. Each clause is a simple pass/fail fact; the
// engine fills the frame-sampled fields from the captured frame and the room
// fields from light_meter::checkRoom.
struct ChecklistInputs {
    bool captureSaved = false;
    double frameMeanLuma = -1.0;      // 0..255, -1 = not sampled
    bool roomLit = false;
    bool roomRange = false;
    bool roomUniform = false;
    bool roomCalibrated = false;
    bool greyFound = false;
    ZoneStats grey;
    double greyExpectedSrgb = 118.0; // expected 8-bit value under the metered lux
    bool chromeFound = false;
    ZoneStats chrome;
    bool chartFound = false;
    ChartReport chart;
};

struct ChecklistResult {
    bool capture = false;
    bool roomLighting = false;
    bool roomUniformity = false;
    bool exposure = false;
    bool whiteBalance = false;
    bool chrome = false;
    bool chart = false;
    bool calibrated = false;
    int passed = 0;
    int total = 8;
    bool ok = false;
};

ChecklistResult evaluateChecklist(const ChecklistInputs& in);

bool selfTest(std::string& report);

} // namespace fidelity_chart
