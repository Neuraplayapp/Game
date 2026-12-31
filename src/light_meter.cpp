// E22: calibrated photographic light meter and room lighting check.
#include "light_meter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace light_meter {
namespace {

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

std::string fmt(const char* format, double a, double b = 0.0, double c = 0.0) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), format, a, b, c);
    return std::string(buf);
}

std::string fmt(const char* format, double a, double b, double c, double d) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), format, a, b, c, d);
    return std::string(buf);
}

} // namespace

double ev100FromLuminance(double luminanceCdM2, double iso, double K) {
    if (!(luminanceCdM2 > 0.0) || !(iso > 0.0) || !(K > 0.0)) {
        return -10.0;
    }
    return std::log2(luminanceCdM2 * iso / K);
}

double luminanceFromEv100(double ev100, double iso, double K) {
    if (!(iso > 0.0) || !(K > 0.0)) {
        return 0.0;
    }
    return K * std::pow(2.0, ev100) / iso;
}

double luxFromEv100(double ev100, double iso, double C) {
    if (!(iso > 0.0) || !(C > 0.0)) {
        return 0.0;
    }
    return C * std::pow(2.0, ev100) / iso;
}

double ev100FromLux(double lux, double iso, double C) {
    if (!(lux > 0.0) || !(iso > 0.0) || !(C > 0.0)) {
        return -10.0;
    }
    return std::log2(lux * iso / C);
}

double candelaFromLumens(double lumens) {
    return lumens > 0.0 ? lumens / (4.0 * kPi) : 0.0;
}

double luxFromCandelaAtDistance(double candela, double distanceM) {
    if (!(candela > 0.0) || !(distanceM > 1e-6)) {
        return 0.0;
    }
    return candela / (distanceM * distanceM);
}

double illuminanceAt(const std::vector<Lamp>& lamps, const Vec3& probe, const Vec3& normal) {
    const double nlen = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
    if (!(nlen > 1e-9)) {
        return 0.0;
    }
    const Vec3 n{normal.x / nlen, normal.y / nlen, normal.z / nlen};
    double lux = 0.0;
    for (const Lamp& lamp : lamps) {
        if (!lamp.on || !(lamp.candela > 0.0)) {
            continue;
        }
        const double dx = lamp.position.x - probe.x;
        const double dy = lamp.position.y - probe.y;
        const double dz = lamp.position.z - probe.z;
        const double dist2 = dx * dx + dy * dy + dz * dz;
        if (!(dist2 > 1e-12)) {
            continue;
        }
        const double dist = std::sqrt(dist2);
        const double cosIncidence = (dx * n.x + dy * n.y + dz * n.z) / dist;
        if (cosIncidence <= 0.0) {
            continue;
        }
        double weight = 1.0;
        if (lamp.cosOuter > -0.5) {
            const Vec3 toProbe{-dx / dist, -dy / dist, -dz / dist};
            const double dlen = std::sqrt(lamp.direction.x * lamp.direction.x +
                lamp.direction.y * lamp.direction.y + lamp.direction.z * lamp.direction.z);
            double cosAngle = -1.0;
            if (dlen > 1e-9) {
                cosAngle = (toProbe.x * lamp.direction.x + toProbe.y * lamp.direction.y +
                    toProbe.z * lamp.direction.z) / dlen;
            }
            const double outer = lamp.cosOuter;
            const double inner = lamp.cosInner > outer ? lamp.cosInner : outer + 1e-6;
            weight = clamp01((cosAngle - outer) / std::max(inner - outer, 1e-6));
            weight = weight * weight * (3.0 - 2.0 * weight);
            if (weight <= 0.0) {
                continue;
            }
        }
        lux += lamp.candela * weight * cosIncidence / dist2;
    }
    return lux;
}

Reading incidentReading(double lux, double iso) {
    Reading r;
    r.lux = lux > 0.0 ? lux : 0.0;
    r.ev100 = ev100FromLux(r.lux, iso);
    r.greyCardLuminance = r.lux * kGreyReflectance / kPi;
    return r;
}

Reading reflectedReadingFromSceneLuminance(double engineSceneLuminance, double iso,
                                           double engineLightScale) {
    const double scale = engineLightScale > 1e-6 ? engineLightScale : 1.0;
    const double luminance = engineSceneLuminance > 0.0 ? engineSceneLuminance / scale : 0.0;
    Reading r;
    r.ev100 = ev100FromLuminance(luminance, iso);
    r.lux = luminance > 0.0 ? luxFromEv100(r.ev100, iso) : 0.0;
    r.greyCardLuminance = luminance;
    return r;
}

RoomReport checkRoom(const RoomInputs& in) {
    RoomReport report;
    const int grid = std::clamp(in.grid, 1, 9);
    report.probes = grid * grid;
    const double half = std::max(in.halfExtent, 0.0);
    double sum = 0.0;
    double minLit = 1e30;
    double maxLit = 0.0;
    for (int iz = 0; iz < grid; ++iz) {
        for (int ix = 0; ix < grid; ++ix) {
            const double fx = grid > 1 ? (static_cast<double>(ix) / (grid - 1)) * 2.0 - 1.0 : 0.0;
            const double fz = grid > 1 ? (static_cast<double>(iz) / (grid - 1)) * 2.0 - 1.0 : 0.0;
            const Vec3 probe{in.center.x + fx * half, in.center.y, in.center.z + fz * half};
            const double lux = illuminanceAt(in.lamps, probe, in.normal);
            sum += lux;
            if (lux >= in.litFloorLux) {
                ++report.litProbes;
                minLit = std::min(minLit, lux);
                maxLit = std::max(maxLit, lux);
            }
            if (ix == grid / 2 && iz == grid / 2) {
                report.centerLux = lux;
            }
        }
    }
    report.avgLux = report.probes > 0 ? sum / report.probes : 0.0;
    report.minLux = report.litProbes > 0 ? minLit : 0.0;
    report.maxLux = report.litProbes > 0 ? maxLit : 0.0;
    report.uniformity = (report.litProbes > 0 && maxLit > 1e-12) ? minLit / maxLit : 0.0;
    report.center = incidentReading(report.centerLux);
    report.litOk = report.litProbes == report.probes && report.litProbes > 0;
    report.rangeOk = report.avgLux >= in.minLux && report.avgLux <= in.maxLux;
    report.uniformOk = report.litProbes > 0 && report.uniformity >= in.uniformityMin;
    report.calibratedOk = in.uncalibratedLamps == 0;
    report.ok = report.litOk && report.rangeOk && report.uniformOk && report.calibratedOk;
    return report;
}

bool selfTest(std::string& report) {
    int checks = 0;
    int fails = 0;
    std::ostringstream out;
    auto check = [&](const char* name, bool ok, const std::string& detail) {
        ++checks;
        if (!ok) ++fails;
        out << "[light-meter-pure] " << name << ": " << detail << " -> " << (ok ? "PASS" : "FAIL") << "\n";
    };

    // 1. E12 photometric calibration: 12 lm candle at 1 m = 0.955 cd, 0.955 lux, EV100 -1.39.
    {
        const double cd = candelaFromLumens(12.0);
        const std::vector<Lamp> lamps = {{Vec3{0.0, 1.0, 0.0}, Vec3{0.0, -1.0, 0.0}, cd, -1.0, -1.0, true}};
        const double lux = illuminanceAt(lamps, Vec3{0.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0});
        const double ev = ev100FromLux(lux);
        const bool ok = std::fabs(cd - 0.955) < 0.001 && std::fabs(lux - 0.955) < 0.001 &&
            std::fabs(ev - (-1.39)) < 0.005;
        check("candle_calibration", ok, fmt("cd=%.4f lux=%.4f ev=%.3f", cd, lux, ev));
    }

    // 2. Inverse square law: 250 lm torch at 1 m vs 2 m.
    {
        const double cd = candelaFromLumens(250.0);
        const double l1 = luxFromCandelaAtDistance(cd, 1.0);
        const double l2 = luxFromCandelaAtDistance(cd, 2.0);
        const double ratio = l2 > 0.0 ? l1 / l2 : 0.0;
        const bool ok = std::fabs(l1 - 19.894) < 0.01 && std::fabs(ratio - 4.0) < 1e-6;
        check("inverse_square", ok, fmt("lux1=%.3f lux2=%.3f ratio=%.4f", l1, l2, ratio));
    }

    // 3. EV100 / lux / luminance round trips.
    {
        double worst = 0.0;
        for (double ev : {-6.0, -1.3885, 0.0, 2.355, 8.0, 15.0}) {
            const double lux = luxFromEv100(ev);
            worst = std::max(worst, std::fabs(ev100FromLux(lux) - ev));
            const double lum = luminanceFromEv100(ev);
            worst = std::max(worst, std::fabs(ev100FromLuminance(lum) - ev));
        }
        check("round_trip", worst < 1e-9, fmt("max_err=%.2e", worst));
    }

    // 4. Grey card reciprocity: reflected EV of an 18% card matches incident EV within 0.25 stop.
    {
        double lo = 1e9;
        double hi = -1e9;
        for (double E : {10.0, 100.0, 1000.0, 10000.0}) {
            const double cardLum = kGreyReflectance * E / kPi;
            const double diff = ev100FromLuminance(cardLum) - ev100FromLux(E);
            lo = std::min(lo, diff);
            hi = std::max(hi, diff);
        }
        const bool ok = lo > 0.15 && hi < 0.25 && (hi - lo) < 1e-6;
        check("grey_card_reciprocity", ok, fmt("diff_ev_lo=%.3f diff_ev_hi=%.3f span=%.4f", lo, hi, hi - lo));
    }

    // 5. Reflected reading removes the engine light scale: grey card under the candle.
    {
        const double cardLum = 0.18 * 0.955 / kPi;
        const Reading engineered = reflectedReadingFromSceneLuminance(cardLum * kEngineLightScale);
        const Reading direct = reflectedReadingFromSceneLuminance(cardLum, kIso, 1.0);
        const double stops = std::log2(engineered.lux / 0.955);
        const bool ok = std::fabs(engineered.lux - direct.lux) < 1e-9 &&
            std::fabs(stops) < 0.25;
        check("engine_scale", ok, fmt("engine_lux=%.4f direct_lux=%.4f stops=%.3f", engineered.lux, direct.lux, stops));
    }

    // 6. Cosine falloff and surface facing.
    {
        const std::vector<Lamp> lamps = {{Vec3{0.0, 1.0, 0.0}, Vec3{0.0, -1.0, 0.0}, 1.0, -1.0, -1.0, true}};
        const double side = illuminanceAt(lamps, Vec3{1.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0});
        const double up = illuminanceAt(lamps, Vec3{0.0, 0.0, 0.0}, Vec3{0.0, -1.0, 0.0});
        const double off = illuminanceAt(lamps, Vec3{0.0, 0.0, 0.0}, Vec3{1.0, 0.0, 0.0});
        const bool ok = std::fabs(side - 0.353553) < 1e-5 && up == 0.0 && std::fabs(off) < 1e-9;
        check("cosine_and_facing", ok, fmt("side=%.5f back=%.3f edge=%.6f", side, up, off));
    }

    // 7. Spot cone weight: inside full, outside zero, penumbra between.
    {
        Lamp spot;
        spot.position = Vec3{0.0, 2.0, 0.0};
        spot.direction = Vec3{0.0, -1.0, 0.0};
        spot.candela = candelaFromLumens(600.0);
        spot.cosOuter = std::cos(kPi / 180.0 * 32.0);
        spot.cosInner = std::cos(kPi / 180.0 * 17.6);
        const std::vector<Lamp> inside = {spot};
        const double full = illuminanceAt(inside, Vec3{0.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0});
        const double outside = illuminanceAt(inside, Vec3{2.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0});
        Lamp wide = spot;
        wide.cosOuter = std::cos(kPi / 180.0 * 60.0);
        wide.cosInner = std::cos(kPi / 180.0 * 33.0);
        const std::vector<Lamp> penumbra = {wide};
        const double partial = illuminanceAt(penumbra, Vec3{1.5, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0});
        const double fullWide = 600.0 / (4.0 * kPi) * (2.0 / 2.5) / 6.25;
        const bool ok = full > 11.0 && full < 12.5 && outside == 0.0 && partial > 0.0 &&
            partial < fullWide;
        check("spot_cone", ok, fmt("full=%.3f outside=%.3f penumbra=%.3f raw=%.3f", full, outside, partial, fullWide));
    }

    // 8. Room check: balanced 4-lamp room passes every clause.
    {
        RoomInputs in;
        in.center = Vec3{0.0, 0.0, 0.0};
        in.halfExtent = 3.0;
        in.grid = 3;
        const double cd = candelaFromLumens(600.0);
        for (double sx : {-1.5, 1.5}) {
            for (double sz : {-1.5, 1.5}) {
                in.lamps.push_back({Vec3{sx, 2.4, sz}, Vec3{0.0, -1.0, 0.0}, cd, -1.0, -1.0, true});
            }
        }
        const RoomReport r = checkRoom(in);
        const bool ok = r.ok && r.litOk && r.rangeOk && r.uniformOk && r.calibratedOk &&
            std::fabs(r.centerLux - 13.947) < 0.01 && std::fabs(r.uniformity - 0.385) < 0.005;
        check("room_balanced", ok, fmt("center=%.3f avg=%.3f unif=%.3f ok=%.0f", r.centerLux, r.avgLux, r.uniformity, r.ok ? 1.0 : 0.0));
    }

    // 9. Room check failures: dark room, single corner lamp, uncalibrated lamp.
    {
        RoomInputs dark;
        dark.center = Vec3{0.0, 0.0, 0.0};
        dark.halfExtent = 3.0;
        const RoomReport rd = checkRoom(dark);

        RoomInputs corner;
        corner.center = Vec3{0.0, 0.0, 0.0};
        corner.halfExtent = 3.0;
        corner.lamps.push_back({Vec3{-2.5, 2.4, -2.5}, Vec3{0.0, -1.0, 0.0}, candelaFromLumens(600.0), -1.0, -1.0, true});
        const RoomReport rc = checkRoom(corner);

        RoomInputs unc = corner;
        unc.uncalibratedLamps = 1;
        const RoomReport ru = checkRoom(unc);

        const bool ok = !rd.ok && !rd.litOk && rd.litProbes == 0 &&
            rc.litOk && rc.rangeOk && !rc.uniformOk && !rc.ok && rc.uniformity < 0.05 &&
            ru.calibratedOk == false && !ru.ok;
        check("room_failures", ok, fmt("dark_lit=%.0f corner_unif=%.3f uncal_ok=%.0f", rd.litProbes * 1.0, rc.uniformity, ru.ok ? 1.0 : 0.0));
    }

    // 10. One candle in a 6 m room: only the centre probe is lit and the room is below range.
    {
        RoomInputs in;
        in.center = Vec3{0.0, 0.0, 0.0};
        in.halfExtent = 3.0;
        in.lamps.push_back({Vec3{0.0, 3.0, 0.0}, Vec3{0.0, -1.0, 0.0}, candelaFromLumens(12.0), -1.0, -1.0, true});
        const RoomReport r = checkRoom(in);
        const bool ok = !r.litOk && r.litProbes == 1 && !r.rangeOk && !r.ok &&
            std::fabs(r.centerLux - 0.1061) < 0.0005;
        check("room_too_dim", ok, fmt("center=%.4f avg=%.4f lit=%.0f range_ok=%.0f", r.centerLux, r.avgLux, r.litProbes * 1.0, r.rangeOk ? 1.0 : 0.0));
    }

    out << "[light-meter-suite] checks=" << checks << " fails=" << fails << " -> "
        << (fails == 0 ? "PASS" : "FAIL");
    report = out.str();
    return fails == 0;
}

} // namespace light_meter
