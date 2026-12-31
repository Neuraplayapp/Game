// What is in chests, barrels and on the dead. Pure rules; which models can be opened and what
// may be found in them is in game.json ("survival" / "containers").
#pragma once

#include "survival.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace stash {

using Stacks = std::vector<std::pair<std::string, int>>;

struct Box {
    std::string label;
    int slots = 20;
    Stacks things;
};

// Which rule fits a model of this name; -1 none.
int ruleFor(const std::vector<survival::Container>& rules, const std::string& model);
// The same box always holds the same things: the seed is where it stands.
Box fill(const survival::Container& rule, uint32_t seed, float luck);

int count(const Stacks& s, const std::string& item);
bool put(Box& box, const std::string& item, int n);          // false when it is full
int take(Box& box, const std::string& item, int n);          // how many there were

std::string write(const Stacks& s);                          // "item n item n"
Stacks read(const std::string& text);

} // namespace stash
