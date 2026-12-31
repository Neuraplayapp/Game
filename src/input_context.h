// Named input contexts + generated help binding table (split out of main.cpp).
#pragma once

#include <cstddef>

enum class InputContext {
    Global,
    Launcher,
    Menu,
    Chat,
    Build,
    Terrain,
    Walk,
    Mounted,
};

const char* inputContextName(InputContext c);

struct BindingHelpRow {
    const char* context;
    const char* keys;
    const char* action;
};

const BindingHelpRow* inputBindingRows(size_t& count);
