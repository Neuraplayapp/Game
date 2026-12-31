#pragma once

// L10b game interface core: English/Swedish text tables with external language
// file overrides, interaction prompts that only appear when the action is
// possible, rebinding conflict warnings, player-facing graphics settings with a
// live frame-cost preview, frame limit pacing and colour-blind HUD palettes.
// Headless: no renderer or SDL dependency, unit-tested by game_ui_test.

#include "input_context.h"

#include <string>
#include <utility>
#include <vector>

namespace game_ui {

enum class Lang : int { En = 0, Sv = 1, Count = 2 };
const char* langCode(Lang lang);
bool parseLang(const std::string& text, Lang& out);
const char* nativeName(Lang lang);

// key -> localised text, in file order.
using Strings = std::vector<std::pair<std::string, std::string>>;

// Built-in labels for the game-facing screens (pause, save/load, settings,
// prompts). Keys are stable lowercase ids; values never include markup.
void loadBuiltinStrings(Lang lang, Strings& out);
// Parses `key=value` lines (# comments and blank lines ignored) into `out`;
// later entries override earlier ones.
bool parseLanguageText(const std::string& text, Strings& out, int* lineCount = nullptr);
bool loadLanguageFile(const std::string& path, Strings& out, std::string& error);
// Base table overlaid with the external overrides.
Strings buildStrings(Lang lang, const Strings& overlay);
// Returns the localised key or the key itself when missing.
std::string tr(const Strings& table, const std::string& key);

// Interaction prompt: the action is chosen only when it is possible.
enum class PromptAction : int {
    None = 0,
    PickUp = 1,
    Break = 2,
    Talk = 3,
    Climb = 4,
    Mount = 5,
    Open = 6,
    Repair = 7
};
const char* promptActionName(PromptAction action);

constexpr float kCarryLimitKg = 38.0f; // L9c two-hand carry limit
constexpr float kTalkNear = 2.6f;      // L13b face-to-face distance
constexpr float kTalkFar = 8.0f;       // shout range

struct PromptState {
    bool hasTarget = false;
    std::string targetName;
    bool anchored = false;
    float massKg = 0.0f;
    bool breakable = false;
    bool canOpen = false;
    bool canClimb = false;
    bool canMount = false;
    bool canRepair = false;
    bool npcNear = false;
    float npcDistance = kTalkFar + 1.0f;
};

struct Prompt {
    bool visible = false;
    PromptAction action = PromptAction::None;
    std::string key;   // localisation key, e.g. "prompt.pickup"
    std::string text;  // English fallback text, e.g. "Pick up barrel [E]"
};

// Priority order when several actions are possible: PickUp > Break > Open >
// Repair > Climb > Mount > Talk. Anchored or too-heavy targets offer Break
// instead of PickUp; Talk only within kTalkNear.
Prompt choosePrompt(const PromptState& state);
// Localised prompt text from the string table (falls back to Prompt::text).
std::string localisedPrompt(const Prompt& p, const Strings& table,
                            const std::string& targetName);

struct BindingEntry {
    std::string command; // command idName
    std::string name;    // display name
    std::string shortcut;
    InputContext context = InputContext::Global;
};

struct Conflict {
    std::string commandA;
    std::string nameA;
    std::string commandB;
    std::string nameB;
    std::string shortcut;
};

// Pairs of commands sharing the same shortcut where at least one side is
// Global or both share the same input context.
std::vector<Conflict> findConflicts(const std::vector<BindingEntry>& bindings);
std::string conflictText(const Conflict& c);

enum class HrColor : int { Neutral = 0, Danger = 1, Good = 2, Warning = 3, Info = 4, Count = 5 };
enum class ColorBlindMode : int { Off = 0, Protanopia = 1, Deuteranopia = 2, Tritanopia = 3, Count = 4 };
const char* colorBlindName(ColorBlindMode mode);
bool parseColorBlindMode(const std::string& text, ColorBlindMode& out);
// Semantic HUD colour (0..1 RGB) remapped so the states stay distinguishable
// for each colour-vision deficiency.
void hudColor(HrColor c, ColorBlindMode mode, float& r, float& g, float& b);

struct Settings {
    std::string displayMode = "windowed"; // windowed | borderless | fullscreen
    int frameLimit = 0;                   // fps cap, 0 = unlimited
    std::string dlssMode = "off";         // off | dlss | dlaa | rr
    ColorBlindMode colorBlind = ColorBlindMode::Off;
    float subtitleScale = 1.0f;
    float cameraShake = 1.0f;
};

bool validDisplayMode(const std::string& mode);
bool validDlssMode(const std::string& mode);
bool validFrameLimit(int limit);
void clampSettings(Settings& s, std::string* notes = nullptr);
// Live cost preview: relative GPU frame cost for a DLSS mode (1.0 = native).
double frameCostScale(const std::string& dlssMode);
double estimateFrameMs(double baseNativeMs, const std::string& dlssMode);
// Extra milliseconds to sleep to hold the frame cap (0 when unlimited or fast).
double frameLimitSleepMs(int frameLimit, double frameMs);

bool selfTest(std::string& report);

} // namespace game_ui
