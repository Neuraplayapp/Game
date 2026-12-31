#include "survival.h"

#include <algorithm>
#include <cmath>

namespace survival {

const Item* Data::item(const std::string& id) const {
    for (const Item& i : items) {
        if (i.id == id) return &i;
    }
    return nullptr;
}

const Crop* Data::crop(const std::string& id) const {
    for (const Crop& c : crops) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

bool canCraft(const Recipe& recipe, const CountFn& have) {
    return std::all_of(recipe.needs.begin(), recipe.needs.end(),
        [&](const std::pair<std::string, int>& n) { return have(n.first) >= n.second; });
}

int stageOf(float growth) {
    if (growth >= 1.0f) return kStages - 1;
    return std::clamp(static_cast<int>(growth * static_cast<float>(kStages - 1)), 0, kStages - 2);
}

float stageHeight(const Crop& crop, int stage) {
    static const float share[kStages] = {0.16f, 0.42f, 0.74f, 1.0f};
    return crop.height * share[std::clamp(stage, 0, kStages - 1)];
}

int Farm::nearest(const glm::vec3& p, float radius) const {
    int best = -1;
    float bestD = radius;
    for (size_t i = 0; i < plots.size(); ++i) {
        const float d = glm::length(glm::vec2(plots[i].pos.x - p.x, plots[i].pos.z - p.z));
        if (d > bestD || std::fabs(plots[i].pos.y - p.y) > 1.2f) continue;
        bestD = d;
        best = static_cast<int>(i);
    }
    return best;
}

int Farm::till(const glm::vec3& p) {
    if (nearest(p, 0.65f) >= 0) return -1;
    Plot plot;
    plot.pos = p;
    plots.push_back(plot);
    return static_cast<int>(plots.size()) - 1;
}

bool Farm::sow(int plot, const Crop& crop) {
    if (plot < 0 || plot >= static_cast<int>(plots.size()) || !plots[static_cast<size_t>(plot)].crop.empty()) return false;
    Plot& p = plots[static_cast<size_t>(plot)];
    p.crop = crop.id;
    p.growth = 0.0f;
    p.stage = -1;
    return true;
}

void Farm::water(const glm::vec3& p, float radius) {
    for (Plot& plot : plots) {
        if (glm::length(glm::vec2(plot.pos.x - p.x, plot.pos.z - p.z)) <= radius) plot.water = 1.0f;
    }
}

std::vector<int> Farm::grow(float seconds, const Data& data) {
    std::vector<int> changed;
    for (size_t i = 0; i < plots.size(); ++i) {
        Plot& p = plots[i];
        const Crop* crop = data.crop(p.crop);
        // One watering lasts a third of the time a crop needs; dry soil still grows, slowly.
        const float need = crop != nullptr ? std::max(crop->seconds, 1.0f) : 600.0f;
        const float wet = std::min(seconds, p.water * need / 3.0f);
        p.water = std::max(0.0f, p.water - seconds * 3.0f / need);
        if (crop == nullptr) continue;
        p.growth = std::min(1.0f, p.growth + (wet + (seconds - wet) * 0.3f) / need);
        if (stageOf(p.growth) == p.stage) continue;
        p.stage = stageOf(p.growth);
        changed.push_back(static_cast<int>(i));
    }
    return changed;
}

bool Farm::ripe(int plot) const {
    return plot >= 0 && plot < static_cast<int>(plots.size()) && !plots[static_cast<size_t>(plot)].crop.empty() &&
        plots[static_cast<size_t>(plot)].growth >= 1.0f;
}

void Farm::clear(int plot) {
    if (plot < 0 || plot >= static_cast<int>(plots.size())) return;
    Plot& p = plots[static_cast<size_t>(plot)];
    p.crop.clear();
    p.growth = 0.0f;
    p.stage = -1;
    p.body = 0;
}

} // namespace survival
