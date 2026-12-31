#include "stash.h"

#include <algorithm>
#include <sstream>

namespace stash {

int ruleFor(const std::vector<survival::Container>& rules, const std::string& model) {
    for (size_t i = 0; i < rules.size(); ++i) {
        for (const std::string& m : rules[i].match) {
            if (!m.empty() && model.find(m) != std::string::npos) return static_cast<int>(i);
        }
    }
    return -1;
}

Box fill(const survival::Container& rule, uint32_t seed, float luck) {
    Box b;
    b.label = rule.label;
    b.slots = rule.slots;
    uint32_t dice = seed * 2654435761u + 12345u;
    const auto roll = [&]() {
        dice = dice * 1664525u + 1013904223u;
        return static_cast<float>(dice >> 8u) / 16777216.0f;
    };
    roll();
    for (const survival::Find& f : rule.loot) {
        const float chance = roll(), size = roll();
        if (chance > f.chance * (1.0f + luck)) continue;
        put(b, f.item, f.least + static_cast<int>(size * static_cast<float>(f.most - f.least + 1) * 0.999f));
    }
    return b;
}

int count(const Stacks& s, const std::string& item) {
    for (const auto& [name, n] : s) {
        if (name == item) return n;
    }
    return 0;
}

bool put(Box& box, const std::string& item, int n) {
    if (n <= 0 || item.empty()) return false;
    for (auto& [name, have] : box.things) {
        if (name != item) continue;
        have += n;
        return true;
    }
    if (static_cast<int>(box.things.size()) >= box.slots) return false;
    box.things.emplace_back(item, n);
    return true;
}

int take(Box& box, const std::string& item, int n) {
    for (size_t i = 0; i < box.things.size(); ++i) {
        if (box.things[i].first != item) continue;
        const int got = std::min(n, box.things[i].second);
        box.things[i].second -= got;
        if (box.things[i].second <= 0) box.things.erase(box.things.begin() + static_cast<std::ptrdiff_t>(i));
        return got;
    }
    return 0;
}

std::string write(const Stacks& s) {
    std::ostringstream out;
    for (const auto& [name, n] : s) out << name << ' ' << n << ' ';
    return out.str();
}

Stacks read(const std::string& text) {
    std::istringstream in(text);
    Stacks s;
    std::string name;
    int n = 0;
    while (in >> name >> n) {
        if (n > 0) s.emplace_back(name, std::min(n, 9999));
    }
    return s;
}

} // namespace stash
