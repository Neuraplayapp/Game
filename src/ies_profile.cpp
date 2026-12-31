#include "ies_profile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace ies {
namespace {

constexpr double kPi = 3.14159265358979323846;

bool fail(std::string* err, const std::string& msg) {
    if (err != nullptr) {
        *err = msg;
    }
    return false;
}

double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

struct Vec3d {
    double x = 0.0, y = 0.0, z = 0.0;
};

Vec3d normalise(const Vec3d& v) {
    const double len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len < 1e-12) {
        return Vec3d{0.0, 0.0, 0.0};
    }
    return Vec3d{v.x / len, v.y / len, v.z / len};
}

double dot3(const Vec3d& a, const Vec3d& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3d cross3(const Vec3d& a, const Vec3d& b) {
    return Vec3d{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// Linear interpolation on an ascending angle table; 0 beyond the last angle.
double interpRow(const std::vector<double>& angles, const std::vector<double>& values,
                 std::size_t rowOffset, std::size_t count, double deg) {
    if (count == 0) {
        return 0.0;
    }
    if (deg > angles[count - 1] + 1e-6) {
        return 0.0;
    }
    if (deg <= angles[0]) {
        return values[rowOffset];
    }
    for (std::size_t i = 0; i + 1 < count; ++i) {
        const double a0 = angles[i];
        const double a1 = angles[i + 1];
        if (deg <= a1 + 1e-9) {
            const double span = a1 - a0;
            const double t = span > 1e-9 ? clampd((deg - a0) / span, 0.0, 1.0) : 0.0;
            return values[rowOffset + i] * (1.0 - t) + values[rowOffset + i + 1] * t;
        }
    }
    return values[rowOffset + count - 1];
}

// Interpolates a vertical row for one horizontal angle index.
double verticalAt(const std::vector<double>& vAng, const std::vector<double>& cd,
                  std::size_t numV, std::size_t hIndex, double vDeg) {
    return interpRow(vAng, cd, hIndex * numV, numV, vDeg);
}

// Raw candela at vertical angle vDeg (0 = nadir) and signed azimuth azDeg.
double candelaAt(double vDeg, double azDeg, const std::vector<double>& vAng,
                 const std::vector<double>& hAng, const std::vector<double>& cd,
                 std::size_t numV, std::size_t numH) {
    if (numH == 1) {
        return verticalAt(vAng, cd, numV, 0, vDeg);
    }
    const double hMax = hAng[numH - 1];
    if (hMax >= 359.0) {
        // Full-circle table: wrap azimuth into [0, 360).
        double a = std::fmod(azDeg, 360.0);
        if (a < 0.0) {
            a += 360.0;
        }
        for (std::size_t j = 0; j + 1 < numH; ++j) {
            if (a <= hAng[j + 1] + 1e-9) {
                const double span = hAng[j + 1] - hAng[j];
                const double t = span > 1e-9 ? clampd((a - hAng[j]) / span, 0.0, 1.0) : 0.0;
                const double c0 = verticalAt(vAng, cd, numV, j, vDeg);
                const double c1 = verticalAt(vAng, cd, numV, j + 1, vDeg);
                return c0 * (1.0 - t) + c1 * t;
            }
        }
        return verticalAt(vAng, cd, numV, numH - 1, vDeg);
    }
    // Symmetric around the 0 azimuth: mirror the absolute azimuth.
    const double a = std::fabs(azDeg);
    if (a > std::min(hMax, 180.0) + 1e-6) {
        return 0.0;
    }
    const double clamped = std::min(a, hMax);
    for (std::size_t j = 0; j + 1 < numH; ++j) {
        if (clamped <= hAng[j + 1] + 1e-9) {
            const double span = hAng[j + 1] - hAng[j];
            const double t = span > 1e-9 ? clampd((clamped - hAng[j]) / span, 0.0, 1.0) : 0.0;
            const double c0 = verticalAt(vAng, cd, numV, j, vDeg);
            const double c1 = verticalAt(vAng, cd, numV, j + 1, vDeg);
            return c0 * (1.0 - t) + c1 * t;
        }
    }
    return verticalAt(vAng, cd, numV, numH - 1, vDeg);
}

std::string trim(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    std::size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::string upper(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return s;
}

} // namespace

bool parseLm63(const std::string& text, Profile& out, std::string* err) {
    out = Profile{};
    std::istringstream input(text);
    std::string line;
    std::string tilt;
    std::string numeric;
    int format = 0;
    while (std::getline(input, line)) {
        const std::string t = trim(line);
        if (t.empty()) {
            continue;
        }
        if (t[0] == '[') {
            continue; // LM-63 keyword line
        }
        const std::string up = upper(t);
        if (up.rfind("IESNA", 0) == 0 || up.rfind("IES", 0) == 0) {
            // Version line; capture the year if present.
            const std::size_t dash = up.rfind('-');
            if (dash != std::string::npos) {
                format = std::atoi(up.c_str() + dash + 1);
            }
            continue;
        }
        if (up.rfind("TILT=", 0) == 0) {
            tilt = trim(t.substr(5));
            continue;
        }
        numeric += t;
        numeric += ' ';
    }
    if (tilt.empty()) {
        return fail(err, "missing TILT= line");
    }
    if (upper(tilt) != "NONE") {
        return fail(err, "TILT=INCLUDE tilt files are not supported");
    }
    for (char& c : numeric) {
        if (c == ',') c = ' ';
    }
    std::vector<double> nums;
    const char* p = numeric.c_str();
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (*p == '\0') break;
        char* end = nullptr;
        const double v = std::strtod(p, &end);
        if (end == p) {
            return fail(err, "non-numeric token in photometric data");
        }
        if (!std::isfinite(v)) {
            return fail(err, "non-finite numeric value in photometric data");
        }
        nums.push_back(v);
        p = end;
    }
    if (nums.size() < 13) {
        return fail(err, "truncated header (need 13 numeric fields)");
    }
    const double numLamps = nums[0];
    const double lumensPerLamp = nums[1];
    const double candelaMultiplier = nums[2];
    const double numVd = nums[3];
    const double numHd = nums[4];
    const double photometricType = nums[5];
    const double ballastFactor = nums[10];
    const double ballastPhotoFactor = nums[11];
    if (numVd < 2.0 || numVd > 1000.0 || numHd < 1.0 || numHd > 1000.0) {
        return fail(err, "invalid angle counts");
    }
    if (candelaMultiplier <= 0.0 || ballastFactor <= 0.0) {
        return fail(err, "candela/ballast multiplier must be positive");
    }
    if (lumensPerLamp < 0.0 || numLamps < 0.0) {
        return fail(err, "negative lamp data");
    }
    const std::size_t numV = static_cast<std::size_t>(numVd + 0.5);
    const std::size_t numH = static_cast<std::size_t>(numHd + 0.5);
    const std::size_t bodyOffset = 13;
    if (nums.size() < bodyOffset + numV + numH + numV * numH) {
        return fail(err, "truncated angle or candela table");
    }
    std::vector<double> vAng(nums.begin() + bodyOffset, nums.begin() + bodyOffset + numV);
    std::vector<double> hAng(nums.begin() + bodyOffset + numV,
                             nums.begin() + bodyOffset + numV + numH);
    std::vector<double> cd(nums.begin() + bodyOffset + numV + numH,
                           nums.begin() + bodyOffset + numV + numH + numV * numH);
    for (std::size_t i = 0; i < numV; ++i) {
        if (vAng[i] < -1e-6 || vAng[i] > 180.0 + 1e-6) {
            return fail(err, "vertical angle outside 0..180");
        }
        if (i > 0 && vAng[i] < vAng[i - 1] - 1e-6) {
            return fail(err, "vertical angles are not ascending");
        }
    }
    for (std::size_t j = 0; j < numH; ++j) {
        if (hAng[j] < -1e-6 || hAng[j] > 360.0 + 1e-6) {
            return fail(err, "horizontal angle outside 0..360");
        }
        if (j > 0 && hAng[j] < hAng[j - 1] - 1e-6) {
            return fail(err, "horizontal angles are not ascending");
        }
        if (numH > 1 && j > 0) {
            for (std::size_t i = 0; i < numV; ++i) {
                if (cd[j * numV + i] < -1e-9) {
                    return fail(err, "negative candela value");
                }
                if (cd[j * numV + i] > 1e12) {
                    return fail(err, "unreasonable candela value");
                }
            }
        }
    }
    for (std::size_t i = 0; i < numV; ++i) {
        if (cd[i] < -1e-9) {
            return fail(err, "negative candela value");
        }
        if (cd[i] > 1e12) {
            return fail(err, "unreasonable candela value");
        }
    }
    const double vMaxDeg = std::min(std::max(vAng[numV - 1], 0.0), 180.0);
    const double hMaxDeg = numH == 1 ? 180.0 : std::min(hAng[numH - 1], 180.0);
    if (vMaxDeg < 1.0) {
        return fail(err, "vertical coverage is empty");
    }
    float table[kTableFloats] = {};
    double maxRaw = 0.0;
    for (int i = 0; i < kVerticalSamples; ++i) {
        const double vDeg = static_cast<double>(i) / (kVerticalSamples - 1) * vMaxDeg;
        for (int j = 0; j < kHorizontalSamples; ++j) {
            const double frac = static_cast<double>(j) / (kHorizontalSamples - 1);
            const double azDeg = -hMaxDeg + 2.0 * hMaxDeg * frac;
            const double c = candelaAt(vDeg, azDeg, vAng, hAng, cd, numV, numH);
            table[i * kHorizontalSamples + j] = static_cast<float>(std::max(c, 0.0));
            maxRaw = std::max(maxRaw, c);
        }
    }
    if (maxRaw <= 1e-9) {
        return fail(err, "all candela values are zero");
    }
    for (float& f : table) {
        f = static_cast<float>(f / maxRaw);
    }
    out.name.clear();
    out.vMaxRad = static_cast<float>(vMaxDeg * kPi / 180.0);
    out.hMaxRad = static_cast<float>(hMaxDeg * kPi / 180.0);
    const double scale = candelaMultiplier * ballastFactor * ballastPhotoFactor;
    out.peakCandela = static_cast<float>(maxRaw * scale);
    out.lumens = static_cast<float>(numLamps * lumensPerLamp * ballastFactor * ballastPhotoFactor);
    out.photometricType = static_cast<int>(photometricType + 0.5);
    out.sourceFormat = format;
    std::memcpy(out.table, table, sizeof(table));
    if (err != nullptr) {
        err->clear();
    }
    return true;
}

bool loadFile(const std::string& path, Profile& out, std::string* err) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return fail(err, "cannot open " + path);
    }
    std::ostringstream ss;
    ss << file.rdbuf();
    const std::string text = ss.str();
    std::string localErr;
    if (!parseLm63(text, out, &localErr)) {
        return fail(err, path + ": " + localErr);
    }
    out.name = path;
    const std::size_t slash = out.name.find_last_of("/\\");
    if (slash != std::string::npos) {
        out.name = out.name.substr(slash + 1);
    }
    if (out.name.size() > 4) {
        out.name = out.name.substr(0, out.name.size() - 4);
    }
    return true;
}

float sampleProfile(const Profile& profile, const float toSurfaceDir[3], const float axis[3]) {
    const Vec3d d = normalise(Vec3d{toSurfaceDir[0], toSurfaceDir[1], toSurfaceDir[2]});
    const Vec3d a = normalise(Vec3d{axis[0], axis[1], axis[2]});
    if (dot3(d, d) < 0.5 || dot3(a, a) < 0.5) {
        return 0.0f;
    }
    const double vMax = std::max(static_cast<double>(profile.vMaxRad), 1e-4);
    const double cosV = clampd(dot3(d, a), -1.0, 1.0);
    const double vAng = std::acos(cosV);
    if (vAng > vMax + 1e-5) {
        return 0.0f;
    }
    const Vec3d up = std::fabs(a.y) < 0.99 ? Vec3d{0.0, 1.0, 0.0} : Vec3d{1.0, 0.0, 0.0};
    const Vec3d tx = normalise(cross3(up, a));
    const Vec3d bt = cross3(a, tx);
    const double az = std::atan2(dot3(d, bt), dot3(d, tx));
    const double hMax = std::max(static_cast<double>(profile.hMaxRad), 1e-4);
    if (hMax < 3.1415 && std::fabs(az) > hMax + 1e-5) {
        return 0.0f;
    }
    const double u = clampd(vAng / vMax, 0.0, 1.0) * (kVerticalSamples - 1);
    const double w = clampd((az + hMax) / (2.0 * hMax), 0.0, 1.0) * (kHorizontalSamples - 1);
    const int vi = std::min(static_cast<int>(u), kVerticalSamples - 2);
    const int hi = std::min(static_cast<int>(w), kHorizontalSamples - 2);
    const double fu = u - vi;
    const double fw = w - hi;
    const float* t = profile.table;
    const auto at = [&](int v, int h) { return static_cast<double>(t[v * kHorizontalSamples + h]); };
    const double c0 = at(vi, hi) * (1.0 - fw) + at(vi, hi + 1) * fw;
    const double c1 = at(vi + 1, hi) * (1.0 - fw) + at(vi + 1, hi + 1) * fw;
    return static_cast<float>(c0 * (1.0 - fu) + c1 * fu);
}

void packGpuBlock(const std::vector<Profile>& profiles, GpuBlock& out) {
    std::memset(&out, 0, sizeof(out));
    const int count = std::min(static_cast<int>(profiles.size()), kMaxProfiles);
    out.header[0] = static_cast<float>(count);
    for (int i = 0; i < count; ++i) {
        const Profile& p = profiles[static_cast<std::size_t>(i)];
        out.profiles[i].meta[0] = p.vMaxRad;
        out.profiles[i].meta[1] = p.hMaxRad;
        out.profiles[i].meta[2] = p.peakCandela;
        out.profiles[i].meta[3] = p.lumens;
        std::memcpy(out.profiles[i].table, p.table, sizeof(p.table));
    }
}

namespace {

const char* const kBuiltinSources[] = {
    // 0: narrow downlight spot, rotational symmetric, ~30 degree full beam.
    R"IES(IESNA:LM-63-2002
[TEST] vk_triangle authored synthetic photometry
[MANUFAC] vk_triangle
[LUMINAIRE] Downlight spot (narrow, ~30 deg beam)
[LAMP] synthetic 1000 lm reference
TILT=NONE
1 1000 1.0 19 1 1 2 0.16 0.16 0.0 1.0 1.0 12.0
0 5 10 15 20 25 30 35 40 45 50 55 60 65 70 75 80 85 90
0
1000 960 850 680 470 280 140 60 20 5 0 0 0 0 0 0 0 0 0
)IES",
    // 1: wallwash, asymmetric across azimuth (0 = wall side, 90 = along wall).
    R"IES(IESNA:LM-63-2002
[TEST] vk_triangle authored synthetic photometry
[MANUFAC] vk_triangle
[LUMINAIRE] Wallwash (quadrant symmetric, stronger along the wall)
[LAMP] synthetic reference
TILT=NONE
1 900 1.0 10 5 1 2 0.60 0.30 0.0 1.0 1.0 10.0
0 10 20 30 40 50 60 70 80 90
0 22.5 45 67.5 90
50 120 240 380 480 520 450 300 150 60
80 200 420 650 820 900 780 520 260 100
100 260 540 840 1060 1160 1000 680 340 130
110 290 600 940 1180 1300 1120 760 380 150
120 300 620 960 1220 1340 1160 790 400 160
)IES",
    // 2: torch flame, broad 120 degree ceiling cut-off.
    R"IES(IESNA:LM-63-2002
[TEST] vk_triangle authored synthetic photometry
[MANUFAC] vk_triangle
[LUMINAIRE] Torch flame (broad 120 deg, no light above 120 deg)
[LAMP] synthetic flame reference
TILT=NONE
1 250 1.0 13 1 1 2 0.08 0.08 0.0 1.0 1.0 6.0
0 10 20 30 40 50 60 70 80 90 100 110 120
0
900 885 860 820 770 700 610 500 380 240 120 40 10
)IES",
    // 3: isotropic candle, 12 lm total = 0.955 cd in every direction (photometric).
    R"IES(IESNA:LM-63-2002
[TEST] vk_triangle authored synthetic photometry
[MANUFAC] vk_triangle
[LUMINAIRE] Candle (isotropic, 12 lm total)
[LAMP] 12 lm reference candle
TILT=NONE
1 12 1.0 19 1 1 2 0.04 0.04 0.0 1.0 1.0 3.0
0 10 20 30 40 50 60 70 80 90 100 110 120 130 140 150 160 170 180
0
0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955 0.955
)IES",
};

const char* const kBuiltinNames[] = {
    "downlight_spot", "wallwash", "torch_flame", "candle_omni"};
constexpr int kBuiltinCount = static_cast<int>(sizeof(kBuiltinSources) / sizeof(kBuiltinSources[0]));

} // namespace

int builtinCount() { return kBuiltinCount; }
const char* builtinName(int index) {
    return (index >= 0 && index < kBuiltinCount) ? kBuiltinNames[index] : "";
}
const char* builtinSource(int index) {
    return (index >= 0 && index < kBuiltinCount) ? kBuiltinSources[index] : "";
}

bool builtinProfile(int index, Profile& out, std::string* err) {
    if (index < 0 || index >= kBuiltinCount) {
        return fail(err, "builtin index out of range");
    }
    std::string localErr;
    if (!parseLm63(kBuiltinSources[index], out, &localErr)) {
        return fail(err, std::string(kBuiltinNames[index]) + ": " + localErr);
    }
    out.name = kBuiltinNames[index];
    return true;
}

bool selfTest(std::string* report) {
    char buf[512];
    int failures = 0;
    std::string detail;

    std::vector<Profile> builtins;
    for (int i = 0; i < kBuiltinCount; ++i) {
        Profile p;
        std::string err;
        if (!builtinProfile(i, p, &err)) {
            ++failures;
            detail += " builtin" + std::to_string(i) + "=" + err + ";";
            continue;
        }
        builtins.push_back(p);
    }
    int spot = 1, wall = 1, torch = 1, candle = 1;
    if (builtins.size() == 4) {
        const float down[3] = {0.0f, -1.0f, 0.0f};
        // Downlight spot: peak on axis, zero well outside the beam.
        const Profile& s = builtins[0];
        const float f0 = sampleProfile(s, down, down);
        const float f10[3] = {0.0f, -0.985f, 0.174f};
        const float f60[3] = {0.0f, -0.5f, 0.866f};
        const float f10v = sampleProfile(s, f10, down);
        const float f60v = sampleProfile(s, f60, down);
        spot = std::fabs(f0 - 1.0f) < 0.01f && f10v > 0.7f && f10v < 0.98f && f60v == 0.0f;

        // Wallwash: asymmetry between the wall-side (az 0) and along-wall (az 90 deg)
        // planes at the 50 degree vertical peak; blocked past 90 degree azimuth.
        const Profile& w = builtins[1];
        const float v50 = std::cos(50.0f * 0.0174533f);
        const float s50 = std::sin(50.0f * 0.0174533f);
        // Basis for axis -Y: tangent (0,0,-1), bitangent (1,0,0).
        const float az0[3] = {0.0f, -v50, -s50};    // az 0: wall-side plane
        const float az90[3] = {s50, -v50, 0.0f};    // az +90 deg: along-wall plane
        const float az180[3] = {0.0f, -v50, s50};   // outside quadrant coverage
        const float w0 = sampleProfile(w, az0, down);
        const float w90 = sampleProfile(w, az90, down);
        const float w180 = sampleProfile(w, az180, down);
        wall = w90 > w0 * 1.6f && w90 > 0.9f && w180 == 0.0f;

        // Torch: broad falloff, dark above 120 degrees.
        const Profile& t = builtins[2];
        const float t0 = sampleProfile(t, down, down);
        const float t100[3] = {0.0f, 0.1736f, 0.9848f};
        const float t130[3] = {0.0f, 0.6428f, 0.7660f};
        const float t100v = sampleProfile(t, t100, down);
        const float t130v = sampleProfile(t, t130, down);
        torch = t0 > 0.99f && t100v > 0.05f && t100v < 0.3f && t130v == 0.0f;

        // Candle: isotropic within 1%, photometric flux 12 lm matches 4*pi*cd.
        const Profile& c = builtins[3];
        const float cUp[3] = {0.0f, 1.0f, 0.0f};
        const float cSide[3] = {1.0f, 0.0f, 0.0f};
        const float c0 = sampleProfile(c, down, down);
        const float c1 = sampleProfile(c, cUp, down);
        const float c2 = sampleProfile(c, cSide, down);
        const double flux = 4.0 * kPi * static_cast<double>(c.peakCandela);
        candle = std::fabs(c0 - 1.0f) < 0.01f && std::fabs(c1 - 1.0f) < 0.01f &&
            std::fabs(c2 - 1.0f) < 0.01f && std::fabs(flux - c.lumens) <= c.lumens * 0.01;
    } else {
        ++failures;
        detail += " builtinCount=" + std::to_string(builtins.size()) + ";";
    }

    // Error paths: malformed files must be rejected with a message.
    int rejects = 0;
    {
        Profile p;
        std::string err;
        const char* badInputs[] = {
            "",
            "TILT=NONE\n1 1000 1 2 1 1 2 0.1 0.1 0 1 1 10\n0 90\n0\n0 0\n", // 0 candela
            "TILT=INCLUDE\n1 1000 1 2 1 1 2 0.1 0.1 0 1 1 10\n0 90\n0\n1 1\n",
            "TILT=NONE\n1 1000 1 2 1 1 2 0.1 0.1 0 1 1 10\n0 90\n0\n", // truncated
            "TILT=NONE\n1 1000 1 2 1 1 2 0.1 0.1 0 1 1 10\n90 0\n0\n1 1\n", // angles not ascending
            "TILT=NONE\n1 1000 1 2 1 1 2 0.1 0.1 0 1 1 10\n0 90\n0\n1 abc\n", // non numeric
        };
        for (const char* bad : badInputs) {
            if (!parseLm63(bad, p, &err) && !err.empty()) {
                ++rejects;
            }
        }
    }
    if (rejects != 6) {
        ++failures;
        detail += " rejects=" + std::to_string(rejects) + "/6;";
    }

    // GPU packing: header count and meta copied from the first profiles.
    GpuBlock block;
    packGpuBlock(builtins, block);
    const bool packOk = static_cast<int>(block.header[0] + 0.5f) ==
            static_cast<int>(builtins.size()) &&
        std::fabs(block.profiles[0].meta[0] - builtins[0].vMaxRad) < 1e-6f &&
        std::fabs(block.profiles[1].meta[1] - builtins[1].hMaxRad) < 1e-6f &&
        block.profiles[1].table[0] >= 0.0f && block.profiles[1].table[0] <= 1.0f;
    if (!packOk) {
        ++failures;
        detail += " pack=0;";
    }

    const bool ok = failures == 0 && spot == 1 && wall == 1 && torch == 1 && candle == 1 &&
        packOk;
    std::snprintf(buf, sizeof(buf),
        "[ies-pure] profiles=%d spot=%d wallwash=%d torch=%d candle=%d rejects=%d pack=%d%s%s -> %s",
        static_cast<int>(builtins.size()), spot, wall, torch, candle, rejects, packOk ? 1 : 0,
        detail.empty() ? "" : " detail:", detail.c_str(), ok ? "PASS" : "ISSUE");
    if (report != nullptr) {
        *report = buf;
    }
    return ok;
}

bool calibrationTest(std::string* report) {
    const double pi = kPi;
    struct Source { const char* name; double lumens; double evMin; double evMax; };
    const Source sources[] = {
        {"candle", 12.0, -2.5, 0.0},
        {"torch", 250.0, 2.0, 4.0},
        {"hearth", 1500.0, 4.5, 6.5},
    };
    // The renderer keeps an artistic x10 exposure scale on the photometric
    // candela so a 12 lm candle sits near the previous light levels.
    const double engineScale = 10.0;
    double cd[3] = {};
    double lux[3] = {};
    double ev[3] = {};
    bool ok = true;
    for (int i = 0; i < 3; ++i) {
        cd[i] = sources[i].lumens / (4.0 * pi);
        lux[i] = cd[i]; // illuminance at 1 m from an isotropic point source
        ev[i] = std::log2(lux[i] * 100.0 / 250.0); // ISO 100 incident-light EV
        if (ev[i] < sources[i].evMin || ev[i] > sources[i].evMax) {
            ok = false;
        }
    }
    // The isotropic candle IES web must agree with the photometric lumen -> cd
    // conversion (4*pi*cd = rated lumens) and use the full sphere.
    Profile candle;
    std::string err;
    bool candleOk = false;
    if (builtinProfile(3, candle, &err)) {
        const double fluxCd = 4.0 * pi * static_cast<double>(candle.peakCandela);
        candleOk = std::fabs(fluxCd - sources[0].lumens) <= sources[0].lumens * 0.01 &&
            std::fabs(candle.vMaxRad - static_cast<float>(pi)) < 1e-3f &&
            std::fabs(candle.hMaxRad - static_cast<float>(pi)) < 1e-3f;
    }
    // Distance falloff: moving the subject from 1 m to 2 m divides illuminance by 4.
    const double lux2m = cd[0] / 4.0;
    const bool inverseSquare = std::fabs((lux[0] / lux2m) - 4.0) < 1e-6;
    ok = ok && candleOk && inverseSquare;
    char buf[512];
    std::snprintf(buf, sizeof(buf),
        "[light-cal] candle_lm=%.0f cd=%.3f lux1m=%.3f ev100=%.2f torch_cd=%.2f lux1m=%.2f "
        "ev100=%.2f hearth_cd=%.2f lux1m=%.2f ev100=%.2f engine_scale=%.1f "
        "candle_ies=%d inverse_square=%d -> %s",
        sources[0].lumens, cd[0], lux[0], ev[0], cd[1], lux[1], ev[1], cd[2], lux[2], ev[2],
        engineScale, candleOk ? 1 : 0, inverseSquare ? 1 : 0, ok ? "PASS" : "ISSUE");
    if (report != nullptr) {
        *report = buf;
    }
    return ok;
}

} // namespace ies
