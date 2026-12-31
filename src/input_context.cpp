#include "input_context.h"

const char* inputContextName(InputContext c) {
    switch (c) {
        case InputContext::Global: return "Global";
        case InputContext::Launcher: return "Launcher";
        case InputContext::Menu: return "Menu";
        case InputContext::Chat: return "Chat";
        case InputContext::Build: return "Build";
        case InputContext::Terrain: return "Terrain";
        case InputContext::Walk: return "Walk";
        case InputContext::Mounted: return "Mounted";
    }
    return "Unknown";
}

const BindingHelpRow* inputBindingRows(size_t& count) {
    static const BindingHelpRow kRows[] = {
        {"Global", "Esc", "Pause/settings menu (closes inventory first)"},
        {"Global", "F1 / `", "Toggle HUD control panel"},
        {"Global", "Tab", "Walk: toggle slow walk; editor: inventory drawer"},
        {"Global", "F2 / F3 / F4", "Open inventory tabs Assets / Terrain / Break"},
        {"Global", "1-9 / 0", "Hotbar: Place, Terrain, Pickaxe, pinned assets"},
        {"Global", "F5", "Reload optics/lighting config"},
        {"Global", "F6 / F7 / F8", "Save manifest / load manifest / reset starter site"},
        {"Global", "F11", "Fullscreen toggle"},
        {"Global", "T", "Toggle walk / fly mode"},
        {"Global", "V", "Toggle first / third camera"},
        {"Global", "Y", "Toggle local LLM chat (Ctrl+Y is redo)"},
        {"Global", "Ctrl+Z / Ctrl+Y", "Unified editor undo / redo (terrain, place, delete, transform)"},
        {"Global", "Ctrl+Shift+Z", "Undo last deleted body"},
        {"Global", "Delete / Backspace", "Delete selected body"},
        {"Build", "LMB / RMB", "Place selected asset / secondary tool"},
        {"Build", "R / X / Z", "Rotate yaw / pitch / roll 90 deg (Shift reverses)"},
        {"Build", "F", "Flip build piece 180 deg"},
        {"Build", "Wheel", "Step-rotate placement yaw"},
        {"Build", "Alt", "Free the OS cursor while held in Build"},
        {"Build", "WASD / Space / Ctrl", "Move / ascend / descend in fly"},
        {"Terrain", "LMB", "Sculpt or paint at crosshair (fly or walk)"},
        {"Terrain", "Wheel", "Adjust brush radius"},
        {"Walk", "WASD", "Walk; default speed"},
        {"Walk", "Shift", "Run / sprint"},
        {"Walk", "Ctrl", "Crouch (low speed, crouch animation)"},
        {"Walk", "Tab", "Toggle slow walk"},
        {"Walk", "B", "Toggle build grid and placement"},
        {"Walk", "Space", "Jump"},
        {"Walk", "LMB", "Pickaxe swing (or sword combo when armed)"},
        {"Walk", "RMB", "Hold block when sword is equipped"},
        {"Walk", "H", "Equip / unequip sword and shield"},
        {"Walk", "F", "Sword kick guard-break when armed"},
        {"Walk", "Alt", "Dodge roll in walk mode"},
        {"Walk", "E", "Mount / dismount horse when in range"},
        {"Walk", "Wheel", "Third-person camera zoom"},
        {"Mounted", "W / S", "Horse pace forward / back"},
        {"Mounted", "A / D", "Steer"},
        {"Mounted", "Shift", "Gallop"},
        {"Mounted", "E", "Dismount"},
    };
    count = sizeof(kRows) / sizeof(kRows[0]);
    return kRows;
}
