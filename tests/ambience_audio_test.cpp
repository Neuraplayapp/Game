// L11c ambience/music/point sound pure self-test (no Vulkan, no audio device).
#include "ambience_audio.h"
#include "music_assets.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

int main() {
    bool namesOk = true;
    const char* bedNames[7];
    for (int i = 0; i < 7; ++i) {
        bedNames[i] = ambienceBedName(i);
        if (bedNames[i] == nullptr || bedNames[i][0] == '\0') namesOk = false;
    }
    for (int i = 0; i < 7 && namesOk; ++i) {
        for (int j = i + 1; j < 7; ++j) {
            if (std::strcmp(bedNames[i], bedNames[j]) == 0) namesOk = false;
        }
    }
    const char* musicNames[3];
    for (int i = 0; i < 3; ++i) {
        musicNames[i] = ambienceMusicLayerName(i);
        if (musicNames[i] == nullptr || musicNames[i][0] == '\0') namesOk = false;
    }
    for (int i = 0; i < 3 && namesOk; ++i) {
        for (int j = i + 1; j < 3; ++j) {
            if (std::strcmp(musicNames[i], musicNames[j]) == 0) namesOk = false;
        }
    }
    const char* pointNames[4] = {
        ambiencePointName(AmbiencePointKind::Birds),
        ambiencePointName(AmbiencePointKind::SignCreak),
        ambiencePointName(AmbiencePointKind::RunningWater),
        ambiencePointName(AmbiencePointKind::Animal),
    };
    for (int i = 0; i < 4; ++i) {
        if (pointNames[i] == nullptr || pointNames[i][0] == '\0') namesOk = false;
        for (int j = i + 1; j < 4; ++j) {
            if (std::strcmp(pointNames[i], pointNames[j]) == 0) namesOk = false;
        }
    }

    // Cooked crusader score loops: exact 8-bar length, non-silent, distinct levelled RMS.
    float assetRms[3] = {0.0f, 0.0f, 0.0f};
    bool assetsOk = true;
    for (int layer = 0; layer < 3; ++layer) {
        std::vector<float> samples;
        std::string used;
        std::string err;
        if (!music_assets::loadCrusaderLayer(layer, samples, used, err)) {
            std::printf("[music-assets] layer=%s load failed: %s\n",
                music_assets::layerName(layer), err.c_str());
            assetsOk = false;
            continue;
        }
        double sum2 = 0.0;
        float peak = 0.0f;
        for (float v : samples) {
            sum2 += static_cast<double>(v) * static_cast<double>(v);
            peak = std::max(peak, std::fabs(v));
        }
        assetRms[layer] = static_cast<float>(std::sqrt(
            sum2 / static_cast<double>(std::max<size_t>(1, samples.size()))));
        const bool frameOk = samples.size() == static_cast<size_t>(music_assets::kLoopSamples);
        const bool levelOk = assetRms[layer] > 0.01f && peak >= 0.05f && peak <= 0.98f;
        const bool layerOk = frameOk && levelOk;
        assetsOk = assetsOk && layerOk;
        std::printf("[music-assets] layer=%s file=%s frames=%zu loop=%.2fs rms=%.3f peak=%.3f -> %s\n",
            music_assets::layerName(layer), used.c_str(), samples.size(),
            static_cast<double>(samples.size()) / static_cast<double>(music_assets::kSampleRate),
            static_cast<double>(assetRms[layer]), static_cast<double>(peak),
            layerOk ? "PASS" : "FAIL");
    }
    const bool rmsDistinct = std::fabs(assetRms[0] - assetRms[1]) > 0.012f &&
        std::fabs(assetRms[1] - assetRms[2]) > 0.012f;
    assetsOk = assetsOk && rmsDistinct;

    std::string report;
    const bool ok = ambienceAudioSelfTest(report);
    std::string windReport;
    const bool windOk = ambienceWindLoopCheck(windReport);
    std::printf("[ambience-wind] %s\n", windReport.c_str());
    std::string loopsReport;
    const bool loopsOk = ambienceBedLoopsCheck(loopsReport);
    std::printf("[ambience-bedloops] %s\n", loopsReport.c_str());
    const AmbienceMusicInfo mi = ambienceMusicInfo();
    const bool musicInfoOk = mi.bpm == 72.0f && mi.beatsPerBar == 4 && mi.bars == 8 &&
        mi.stems == 5 && mi.loopSeconds > 26.0f && mi.loopSeconds < 27.0f;
    std::printf("[ambience-test] %s\n", report.c_str());
    std::printf("[ambience-music] bpm=%.0f beatsPerBar=%d bars=%d stems=%d loop=%.2fs "
                "layers=calm,tension,danger -> %s\n",
        static_cast<double>(mi.bpm), mi.beatsPerBar, mi.bars, mi.stems,
        static_cast<double>(mi.loopSeconds), musicInfoOk ? "PASS" : "FAIL");
    std::printf("[ambience-names] beds=7 music=3 point=4 unique=%d -> %s\n",
        namesOk ? 1 : 0, namesOk ? "PASS" : "FAIL");
    std::printf("[music-assets-suite] layers=3 loop_samples=%d rms_distinct=%d -> %s\n",
        music_assets::kLoopSamples, rmsDistinct ? 1 : 0, assetsOk ? "PASS" : "FAIL");
    std::printf("[ambience-suite] %s\n",
        (ok && windOk && loopsOk && namesOk && musicInfoOk && assetsOk) ? "PASS" : "FAIL");
    return (ok && windOk && loopsOk && namesOk && musicInfoOk && assetsOk) ? 0 : 1;
}
