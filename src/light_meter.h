// E22: calibrated photographic light meter and room lighting check.
//
// The meter works in real photographic units. Point light bodies carry lumens
// and the renderer maps them to GPU intensity as lumens * kEngineLightScale /
// (4*pi) (see updatePointLights), so one candela of physical luminous
// intensity is kEngineLightScale units of scene-referred lighting. Incident
// illuminance comes from the photometric lamp list (inverse square, cosine
// falloff, optional spot cone), and EV100 / lux follow ISO 2720: EV100 =
// log2(L * S / K) for reflected light and E = C * 2^EV100 / S for incident
// light, with K = 12.5, C = 250 and S = ISO 100. The same constants reproduce
// the E12 calibration numbers (12 lm candle at 1 m = 0.955 lux = EV100 -1.39).
#pragma once

#include <string>
#include <vector>

namespace light_meter {

constexpr double kEngineLightScale = 10.0; // artistic scale shared with E12
constexpr double kCalibrationK = 12.5;     // reflected-light constant (ISO 2720)
constexpr double kMeterConstantC = 250.0;  // incident-light constant (ISO 2720)
constexpr double kIso = 100.0;
constexpr double kGreyReflectance = 0.18;
constexpr double kPi = 3.14159265358979323846;

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

// One photometric lamp. Point lamps and fire lamps are omnidirectional
// (cosOuter < -0.5); spot lamps weight rays by smoothstep(cosOuter, cosInner, dot).
struct Lamp {
    Vec3 position;                  // luminous centre (m)
    Vec3 direction{0.0, 0.0, -1.0}; // spot axis, pointing away from the lamp
    double candela = 0.0;           // luminous intensity (cd)
    double cosOuter = -1.0;
    double cosInner = -1.0;
    bool on = true;
};

// Photometric conversions.
double ev100FromLuminance(double luminanceCdM2, double iso = kIso,
                          double K = kCalibrationK);
double luminanceFromEv100(double ev100, double iso = kIso, double K = kCalibrationK);
double luxFromEv100(double ev100, double iso = kIso, double C = kMeterConstantC);
double ev100FromLux(double lux, double iso = kIso, double C = kMeterConstantC);
double candelaFromLumens(double lumens);
double luxFromCandelaAtDistance(double candela, double distanceM);

// Illuminance (lux) on a surface with unit normal `normal` at `probe`.
double illuminanceAt(const std::vector<Lamp>& lamps, const Vec3& probe, const Vec3& normal);

struct Reading {
    double lux = 0.0;
    double ev100 = -10.0;
    double greyCardLuminance = 0.0; // 18% card luminance under this light (cd/m^2)
};
Reading incidentReading(double lux, double iso = kIso);

// Reflected-light reading from the engine's scene-referred frame luminance:
// divides out the artistic light scale, then reports EV100 and the incident
// lux equivalent from the reflected-light calibration.
Reading reflectedReadingFromSceneLuminance(double engineSceneLuminance,
                                           double iso = kIso,
                                           double engineLightScale = kEngineLightScale);

struct RoomInputs {
    std::vector<Lamp> lamps;
    Vec3 center;
    Vec3 normal{0.0, 1.0, 0.0};
    double halfExtent = 3.0;     // grid probes span center +- halfExtent in X and Z
    int grid = 3;                // probes per axis
    double minLux = 1.0;         // interior photographic range for the room average
    double maxLux = 500.0;
    double uniformityMin = 0.25; // min/max illuminance over the lit probes
    double litFloorLux = 0.05;   // a probe below this counts as unlit
    int uncalibratedLamps = 0;   // on lamps that do not carry photometric lumens
};

struct RoomReport {
    int probes = 0;
    int litProbes = 0;
    double centerLux = 0.0;
    double avgLux = 0.0;
    double minLux = 0.0;
    double maxLux = 0.0;
    double uniformity = 0.0;
    Reading center;
    bool litOk = false;
    bool rangeOk = false;
    bool uniformOk = false;
    bool calibratedOk = false;
    bool ok = false;
};

// Samples a probe grid over the floor area and checks four clauses: every
// probe lit, average illuminance inside the photographic range, uniformity
// above the minimum, and no uncalibrated lamps contributing.
RoomReport checkRoom(const RoomInputs& in);

// Pure self-test; prints a report and returns false on any failed check.
bool selfTest(std::string& report);

} // namespace light_meter
