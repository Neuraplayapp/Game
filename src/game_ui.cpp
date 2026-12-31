// L10b game interface core: strings EN/SV, prompts, conflicts, settings.
#include "game_ui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace game_ui {
namespace {

std::string lowerTrim(const std::string& in) {
    size_t a = 0;
    size_t b = in.size();
    while (a < b && std::isspace(static_cast<unsigned char>(in[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(in[b - 1]))) --b;
    std::string out = in.substr(a, b - a);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string trim(const std::string& in) {
    size_t a = 0;
    size_t b = in.size();
    while (a < b && std::isspace(static_cast<unsigned char>(in[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(in[b - 1]))) --b;
    return in.substr(a, b - a);
}

std::string formatPromptText(const char* fmt, const std::string& target) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), fmt, target.c_str());
    return std::string(buf);
}

std::string normaliseShortcut(const std::string& in) {
    return lowerTrim(in);
}

} // namespace

const char* langCode(Lang lang) {
    return lang == Lang::Sv ? "sv" : "en";
}

const char* nativeName(Lang lang) {
    return lang == Lang::Sv ? "Svenska" : "English";
}

bool parseLang(const std::string& text, Lang& out) {
    const std::string t = lowerTrim(text);
    if (t == "en" || t == "english" || t == "eng") {
        out = Lang::En;
        return true;
    }
    if (t == "sv" || t == "svenska" || t == "swedish" || t == "se") {
        out = Lang::Sv;
        return true;
    }
    return false;
}

void loadBuiltinStrings(Lang lang, Strings& out) {
    out.clear();
    struct Entry { const char* key; const char* en; const char* sv; };
    static const Entry kTable[] = {
        {"pause.title", "Paused", "Pausad"},
        {"pause.resume", "Resume", "Fortsätt"},
        {"pause.save", "Save", "Spara"},
        {"pause.load", "Load", "Ladda"},
        {"pause.settings", "Settings", "Inställningar"},
        {"pause.launcher", "Main menu", "Huvudmeny"},
        {"pause.quit", "Quit", "Avsluta"},
        {"hud.autosave", "Autosaving", "Autosparar"},
        {"hud.saved", "Game saved", "Spelet sparat"},
        {"hud.loaded", "Game loaded", "Spelet laddat"},
        {"settings.graphics", "Graphics", "Grafik"},
        {"settings.display", "Display mode", "Visningsläge"},
        {"settings.display.windowed", "Windowed", "Fönster"},
        {"settings.display.borderless", "Borderless", "Ramfri"},
        {"settings.display.fullscreen", "Fullscreen", "Fullskärm"},
        {"settings.framelimit", "Frame limit", "Bildfrekvensgräns"},
        {"settings.dlss", "DLSS mode", "DLSS-läge"},
        {"settings.cost", "Estimated frame time", "Beräknad bildtid"},
        {"settings.language", "Language", "Språk"},
        {"settings.colorblind", "Colour-blind mode", "Färgblindhetsläge"},
        {"settings.colorblind.off", "Off", "Av"},
        {"settings.colorblind.protanopia", "Protanopia", "Protanopi"},
        {"settings.colorblind.deuteranopia", "Deuteranopia", "Deuteranopi"},
        {"settings.colorblind.tritanopia", "Tritanopia", "Tritanopi"},
        {"settings.subtitles", "Text size", "Textstorlek"},
        {"settings.camera_shake", "Camera shake", "Kameraskakning"},
        {"controls.rebind", "Rebind keys", "Byt tangenter"},
        {"controls.reset", "Reset bindings", "Återställ tangenter"},
        {"controls.conflict", "Conflict", "Konflikt"},
        {"prompt.pickup", "Pick up %s [E]", "Plocka upp %s [E]"},
        {"prompt.break", "Break %s [LMB]", "Bryt %s [VMB]"},
        {"prompt.open", "Open %s [E]", "Öppna %s [E]"},
        {"prompt.repair", "Repair %s [F10]", "Reparera %s [F10]"},
        {"prompt.climb", "Climb %s [E]", "Klättra %s [E]"},
        {"prompt.mount", "Mount %s [E]", "Sitt upp på %s [E]"},
        {"prompt.talk", "Talk to %s [Y]", "Prata med %s [Y]"},
    };
    for (const Entry& e : kTable) {
        out.emplace_back(e.key, lang == Lang::Sv ? e.sv : e.en);
    }
}

bool parseLanguageText(const std::string& text, Strings& out, int* lineCount) {
    int parsed = 0;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        const size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = lowerTrim(t.substr(0, eq));
        if (key.empty()) continue;
        const std::string value = trim(t.substr(eq + 1));
        bool replaced = false;
        for (auto& kv : out) {
            if (kv.first == key) {
                kv.second = value;
                replaced = true;
                break;
            }
        }
        if (!replaced) out.emplace_back(key, value);
        ++parsed;
    }
    if (lineCount != nullptr) *lineCount = parsed;
    return parsed > 0;
}

bool loadLanguageFile(const std::string& path, Strings& out, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open language file " + path;
        return false;
    }
    std::ostringstream buf;
    buf << file.rdbuf();
    int lines = 0;
    if (!parseLanguageText(buf.str(), out, &lines)) {
        error = "no key=value lines in " + path;
        return false;
    }
    return true;
}

Strings buildStrings(Lang lang, const Strings& overlay) {
    Strings out;
    loadBuiltinStrings(lang, out);
    for (const auto& kv : overlay) {
        bool replaced = false;
        for (auto& existing : out) {
            if (existing.first == kv.first) {
                existing.second = kv.second;
                replaced = true;
                break;
            }
        }
        if (!replaced) out.push_back(kv);
    }
    return out;
}

std::string tr(const Strings& table, const std::string& key) {
    for (const auto& kv : table) {
        if (kv.first == key) return kv.second;
    }
    return key;
}

const char* promptActionName(PromptAction action) {
    switch (action) {
        case PromptAction::PickUp: return "pickup";
        case PromptAction::Break: return "break";
        case PromptAction::Talk: return "talk";
        case PromptAction::Climb: return "climb";
        case PromptAction::Mount: return "mount";
        case PromptAction::Open: return "open";
        case PromptAction::Repair: return "repair";
        default: return "none";
    }
}

Prompt choosePrompt(const PromptState& s) {
    Prompt p;
    const std::string name = s.targetName.empty() ? std::string("object") : s.targetName;
    if (s.hasTarget) {
        if (!s.anchored && s.massKg > 0.0f && s.massKg <= kCarryLimitKg) {
            p.visible = true;
            p.action = PromptAction::PickUp;
            p.key = "prompt.pickup";
            p.text = formatPromptText("Pick up %s [E]", name);
        } else if (s.breakable) {
            p.visible = true;
            p.action = PromptAction::Break;
            p.key = "prompt.break";
            p.text = formatPromptText("Break %s [LMB]", name);
        } else if (s.canOpen) {
            p.visible = true;
            p.action = PromptAction::Open;
            p.key = "prompt.open";
            p.text = formatPromptText("Open %s [E]", name);
        } else if (s.canRepair) {
            p.visible = true;
            p.action = PromptAction::Repair;
            p.key = "prompt.repair";
            p.text = formatPromptText("Repair %s [F10]", name);
        } else if (s.canClimb) {
            p.visible = true;
            p.action = PromptAction::Climb;
            p.key = "prompt.climb";
            p.text = formatPromptText("Climb %s [E]", name);
        } else if (s.canMount) {
            p.visible = true;
            p.action = PromptAction::Mount;
            p.key = "prompt.mount";
            p.text = formatPromptText("Mount %s [E]", name);
        }
    }
    if (!p.visible && s.npcNear && s.npcDistance <= kTalkNear) {
        const std::string npc = s.targetName.empty() ? std::string("steward") : s.targetName;
        p.visible = true;
        p.action = PromptAction::Talk;
        p.key = "prompt.talk";
        p.text = formatPromptText("Talk to %s [Y]", npc);
    }
    return p;
}

std::string localisedPrompt(const Prompt& p, const Strings& table,
                            const std::string& targetName) {
    if (!p.visible) return std::string();
    std::string fmt = tr(table, p.key);
    if (fmt == p.key) return p.text; // not in the table: English fallback
    const std::string name = targetName.empty() ? std::string("object") : targetName;
    const size_t pos = fmt.find("%s");
    if (pos != std::string::npos) {
        fmt.replace(pos, 2, name);
    }
    return fmt;
}

std::vector<Conflict> findConflicts(const std::vector<BindingEntry>& bindings) {
    std::vector<Conflict> out;
    for (size_t i = 0; i < bindings.size(); ++i) {
        const std::string sa = normaliseShortcut(bindings[i].shortcut);
        if (sa.empty()) continue;
        for (size_t j = i + 1; j < bindings.size(); ++j) {
            if (normaliseShortcut(bindings[j].shortcut) != sa) continue;
            const InputContext ca = bindings[i].context;
            const InputContext cb = bindings[j].context;
            const bool overlaps = ca == InputContext::Global || cb == InputContext::Global || ca == cb;
            if (!overlaps) continue;
            Conflict c;
            c.commandA = bindings[i].command;
            c.nameA = bindings[i].name;
            c.commandB = bindings[j].command;
            c.nameB = bindings[j].name;
            c.shortcut = bindings[i].shortcut;
            out.push_back(c);
        }
    }
    return out;
}

std::string conflictText(const Conflict& c) {
    return c.commandA + " (" + c.nameA + ") and " + c.commandB + " (" + c.nameB +
        ") share " + c.shortcut;
}

const char* colorBlindName(ColorBlindMode mode) {
    switch (mode) {
        case ColorBlindMode::Protanopia: return "protanopia";
        case ColorBlindMode::Deuteranopia: return "deuteranopia";
        case ColorBlindMode::Tritanopia: return "tritanopia";
        default: return "off";
    }
}

bool parseColorBlindMode(const std::string& text, ColorBlindMode& out) {
    const std::string t = lowerTrim(text);
    if (t == "off" || t == "0" || t == "none") {
        out = ColorBlindMode::Off;
        return true;
    }
    if (t == "protanopia" || t == "protan" || t == "1") {
        out = ColorBlindMode::Protanopia;
        return true;
    }
    if (t == "deuteranopia" || t == "deutan" || t == "2") {
        out = ColorBlindMode::Deuteranopia;
        return true;
    }
    if (t == "tritanopia" || t == "tritan" || t == "3") {
        out = ColorBlindMode::Tritanopia;
        return true;
    }
    return false;
}

void hudColor(HrColor c, ColorBlindMode mode, float& r, float& g, float& b) {
    struct Rgb { float r, g, b; };
    // [mode][colour]
    static const Rgb kPalette[4][static_cast<int>(HrColor::Count)] = {
        // Off
        {{0.92f, 0.92f, 0.92f}, {0.90f, 0.18f, 0.16f}, {0.20f, 0.78f, 0.32f},
         {0.95f, 0.75f, 0.15f}, {0.35f, 0.68f, 0.98f}},
        // Protanopia: danger -> orange, good -> blue, warning -> bright yellow.
        {{0.92f, 0.92f, 0.92f}, {1.00f, 0.55f, 0.00f}, {0.30f, 0.62f, 1.00f},
         {1.00f, 0.90f, 0.20f}, {0.75f, 0.80f, 1.00f}},
        // Deuteranopia: danger -> amber, good -> sky blue, warning -> pale yellow.
        {{0.92f, 0.92f, 0.92f}, {1.00f, 0.50f, 0.05f}, {0.35f, 0.65f, 1.00f},
         {0.98f, 0.88f, 0.25f}, {0.70f, 0.82f, 1.00f}},
        // Tritanopia: danger -> crimson, good -> teal, warning -> pale sand, info -> violet.
        {{0.92f, 0.92f, 0.92f}, {0.95f, 0.20f, 0.25f}, {0.15f, 0.75f, 0.55f},
         {0.98f, 0.90f, 0.55f}, {0.60f, 0.55f, 0.95f}},
    };
    const int m = std::clamp(static_cast<int>(mode), 0, 3);
    const Rgb& c3 = kPalette[m][std::clamp(static_cast<int>(c), 0, static_cast<int>(HrColor::Count) - 1)];
    r = c3.r; g = c3.g; b = c3.b;
}

bool validDisplayMode(const std::string& mode) {
    return mode == "windowed" || mode == "borderless" || mode == "fullscreen";
}

bool validDlssMode(const std::string& mode) {
    return mode == "off" || mode == "dlss" || mode == "dlaa" || mode == "rr";
}

bool validFrameLimit(int limit) {
    return limit == 0 || limit == 30 || limit == 60 || limit == 120 || limit == 144 || limit == 240;
}

void clampSettings(Settings& s, std::string* notes) {
    auto note = [&](const std::string& text) {
        if (notes != nullptr) {
            if (!notes->empty()) *notes += "; ";
            *notes += text;
        }
    };
    if (!validDisplayMode(s.displayMode)) {
        note("displayMode '" + s.displayMode + "' -> windowed");
        s.displayMode = "windowed";
    }
    if (!validFrameLimit(s.frameLimit)) {
        const int before = s.frameLimit;
        static const int kLimits[] = {0, 30, 60, 120, 144, 240};
        int best = 0;
        int bestDiff = 1 << 30;
        for (int lim : kLimits) {
            const int d = std::abs(lim - s.frameLimit);
            if (d < bestDiff) {
                bestDiff = d;
                best = lim;
            }
        }
        s.frameLimit = best;
        note("frameLimit " + std::to_string(before) + " -> " + std::to_string(best));
    }
    if (!validDlssMode(s.dlssMode)) {
        note("dlssMode '" + s.dlssMode + "' -> off");
        s.dlssMode = "off";
    }
    if (static_cast<int>(s.colorBlind) < 0 || static_cast<int>(s.colorBlind) >= static_cast<int>(ColorBlindMode::Count)) {
        note("colorBlind -> off");
        s.colorBlind = ColorBlindMode::Off;
    }
    if (!(s.subtitleScale >= 0.75f && s.subtitleScale <= 2.0f)) {
        note("subtitleScale clamped");
        s.subtitleScale = std::clamp(std::isfinite(s.subtitleScale) ? s.subtitleScale : 1.0f, 0.75f, 2.0f);
    }
    if (!(s.cameraShake >= 0.0f && s.cameraShake <= 1.5f)) {
        note("cameraShake clamped");
        s.cameraShake = std::clamp(std::isfinite(s.cameraShake) ? s.cameraShake : 1.0f, 0.0f, 1.5f);
    }
}

double frameCostScale(const std::string& dlssMode) {
    if (dlssMode == "dlss") return 0.55;
    if (dlssMode == "dlaa") return 0.80;
    if (dlssMode == "rr") return 0.62;
    return 1.0;
}

double estimateFrameMs(double baseNativeMs, const std::string& dlssMode) {
    if (!(baseNativeMs > 0.0)) return 0.0;
    return baseNativeMs * frameCostScale(dlssMode);
}

double frameLimitSleepMs(int frameLimit, double frameMs) {
    if (frameLimit <= 0) return 0.0;
    const double target = 1000.0 / static_cast<double>(frameLimit);
    return std::max(0.0, target - std::max(frameMs, 0.0));
}

bool selfTest(std::string& report) {
    bool ok = true;

    // 1. Strings: EN/SV tables complete, parseLang, overlay + fallback.
    int stringsOk = 1;
    {
        Strings en;
        Strings sv;
        loadBuiltinStrings(Lang::En, en);
        loadBuiltinStrings(Lang::Sv, sv);
        if (en.size() < 30 || en.size() != sv.size()) stringsOk = 0;
        for (size_t i = 0; i < en.size() && i < sv.size(); ++i) {
            if (en[i].first != sv[i].first || en[i].second.empty() || sv[i].second.empty()) stringsOk = 0;
        }
        int differing = 0;
        for (size_t i = 0; i < en.size() && i < sv.size(); ++i) {
            if (en[i].second != sv[i].second) ++differing;
        }
        if (differing < 25) stringsOk = 0;
        Lang l = Lang::En;
        if (!parseLang("sv", l) || l != Lang::Sv) stringsOk = 0;
        if (!parseLang("English", l) || l != Lang::En) stringsOk = 0;
        if (parseLang("de", l)) stringsOk = 0;
        if (tr(en, "pause.resume") != "Resume" || tr(sv, "pause.resume") != "Fortsätt") stringsOk = 0;
        if (tr(en, "missing.key") != "missing.key") stringsOk = 0;
        Strings overlay;
        int lines = 0;
        if (!parseLanguageText("# comment\npause.resume = Fortsatt\nprompt.pickup=Ta upp %s [E]\nbadline\n",
                overlay, &lines) || lines != 2) {
            stringsOk = 0;
        }
        Strings merged = buildStrings(Lang::Sv, overlay);
        if (tr(merged, "pause.resume") != "Fortsatt" ||
            tr(merged, "prompt.pickup") != "Ta upp %s [E]" ||
            tr(merged, "pause.quit") != "Avsluta") {
            stringsOk = 0;
        }
        std::string error;
        Strings badOverlay;
        if (loadLanguageFile("no/such/lang.txt", badOverlay, error) || error.empty()) stringsOk = 0;
    }
    if (!stringsOk) ok = false;

    // 2. Prompts: only when the action is possible; priority order; localisation.
    int promptOk = 1;
    {
        PromptState s;
        if (choosePrompt(s).visible) promptOk = 0; // nothing possible -> no prompt
        s.hasTarget = true;
        s.targetName = "wine_barrel_01";
        s.massKg = 12.0f;
        s.breakable = true;
        Prompt p = choosePrompt(s);
        if (!p.visible || p.action != PromptAction::PickUp || p.text != "Pick up wine_barrel_01 [E]") {
            promptOk = 0;
        }
        Strings sv;
        loadBuiltinStrings(Lang::Sv, sv);
        if (localisedPrompt(p, sv, s.targetName) != "Plocka upp wine_barrel_01 [E]") promptOk = 0;
        // Anchored or too heavy: pick up is not possible -> break instead.
        s.anchored = true;
        p = choosePrompt(s);
        if (!p.visible || p.action != PromptAction::Break || p.text != "Break wine_barrel_01 [LMB]") {
            promptOk = 0;
        }
        s.anchored = false;
        s.massKg = 200.0f;
        p = choosePrompt(s);
        if (p.action != PromptAction::Break) promptOk = 0;
        s.breakable = false;
        if (choosePrompt(s).visible) promptOk = 0; // heavy, unbreakable: nothing possible
        s.canOpen = true;
        s.canRepair = true;
        if (choosePrompt(s).action != PromptAction::Open) promptOk = 0;
        s.canOpen = false;
        if (choosePrompt(s).action != PromptAction::Repair) promptOk = 0;
        s.canRepair = false;
        s.canClimb = true;
        if (choosePrompt(s).action != PromptAction::Climb) promptOk = 0;
        s.canClimb = false;
        s.canMount = true;
        if (choosePrompt(s).action != PromptAction::Mount) promptOk = 0;
        // Talk only within kTalkNear and only when no closer target action exists.
        PromptState talk;
        talk.npcNear = true;
        talk.npcDistance = kTalkNear + 0.5f;
        if (choosePrompt(talk).visible) promptOk = 0;
        talk.npcDistance = kTalkNear - 0.2f;
        talk.targetName = "steward";
        Prompt tp = choosePrompt(talk);
        if (!tp.visible || tp.action != PromptAction::Talk || tp.text != "Talk to steward [Y]") {
            promptOk = 0;
        }
    }
    if (!promptOk) ok = false;

    // 3. Rebinding conflicts: same shortcut in overlapping contexts only.
    int conflictOk = 1;
    {
        std::vector<BindingEntry> b = {
            {"save", "Save scene", "F6", InputContext::Global},
            {"inventory_break", "Open Break tab", "F4", InputContext::Global},
            {"undo", "Undo", "Ctrl+Z", InputContext::Global},
            {"walk_step", "Step", "F4", InputContext::Walk},
            {"build_place", "Place", "Mouse1", InputContext::Build},
            {"terrain_paint", "Paint", "Mouse1", InputContext::Terrain},
        };
        std::vector<Conflict> c = findConflicts(b);
        if (c.size() != 1) conflictOk = 0; // F4 global (inventory_break) vs F4 walk (walk_step)
        bool foundF4 = false;
        for (const Conflict& cf : c) {
            if (cf.shortcut == "F4") foundF4 = true;
            if (cf.commandA == "build_place" || cf.commandB == "build_place") conflictOk = 0;
        }
        if (!foundF4) conflictOk = 0;
        if (conflictText(c[0]).find("share") == std::string::npos) conflictOk = 0;
        std::vector<BindingEntry> clean = {
            {"a", "A", "F1", InputContext::Global}, {"b", "B", "F2", InputContext::Global}};
        if (!findConflicts(clean).empty()) conflictOk = 0;
    }
    if (!conflictOk) ok = false;

    // 4. Settings clamp, cost preview, frame limit pacing.
    int settingsOk = 1;
    {
        Settings s;
        s.displayMode = "bogus";
        s.frameLimit = 47;
        s.dlssMode = "warpspeed";
        s.subtitleScale = 9.0f;
        s.cameraShake = -2.0f;
        s.colorBlind = static_cast<ColorBlindMode>(99);
        std::string notes;
        clampSettings(s, &notes);
        if (s.displayMode != "windowed" || s.frameLimit != 60 || s.dlssMode != "off" ||
            std::fabs(s.subtitleScale - 2.0f) > 1e-5f || s.cameraShake != 0.0f ||
            s.colorBlind != ColorBlindMode::Off || notes.empty()) {
            settingsOk = 0;
        }
        Settings good;
        good.frameLimit = 120;
        good.dlssMode = "dlss";
        good.subtitleScale = 1.25f;
        good.cameraShake = 1.2f;
        std::string noNotes;
        clampSettings(good, &noNotes);
        if (!noNotes.empty() || good.frameLimit != 120) settingsOk = 0;
        if (!(estimateFrameMs(16.0, "dlss") < estimateFrameMs(16.0, "off"))) settingsOk = 0;
        if (!(estimateFrameMs(16.0, "rr") < estimateFrameMs(16.0, "off"))) settingsOk = 0;
        if (!(estimateFrameMs(16.0, "dlaa") < estimateFrameMs(16.0, "off"))) settingsOk = 0;
        if (std::fabs(estimateFrameMs(10.0, "dlss") - 5.5) > 1e-6) settingsOk = 0;
        if (frameLimitSleepMs(0, 10.0) != 0.0) settingsOk = 0;
        if (std::fabs(frameLimitSleepMs(60, 10.0) - (1000.0 / 60.0 - 10.0)) > 1e-6) settingsOk = 0;
        if (frameLimitSleepMs(60, 25.0) != 0.0) settingsOk = 0;
        if (!validDisplayMode("fullscreen") || !validDlssMode("dlaa") ||
            validFrameLimit(61) || !validFrameLimit(144)) {
            settingsOk = 0;
        }
    }
    if (!settingsOk) ok = false;

    // 5. Colour-blind HUD palettes: semantic colours stay distinguishable.
    int colorOk = 1;
    {
        ColorBlindMode m = ColorBlindMode::Off;
        if (!parseColorBlindMode("deuteranopia", m) || m != ColorBlindMode::Deuteranopia) colorOk = 0;
        if (parseColorBlindMode("infrared", m)) colorOk = 0;
        for (int mode = 0; mode < static_cast<int>(ColorBlindMode::Count); ++mode) {
            float dr, dg, db, gr, gg, gb, wr, wg, wb, ir, ig, ib, nr, ng, nb;
            hudColor(HrColor::Danger, static_cast<ColorBlindMode>(mode), dr, dg, db);
            hudColor(HrColor::Good, static_cast<ColorBlindMode>(mode), gr, gg, gb);
            hudColor(HrColor::Warning, static_cast<ColorBlindMode>(mode), wr, wg, wb);
            hudColor(HrColor::Info, static_cast<ColorBlindMode>(mode), ir, ig, ib);
            hudColor(HrColor::Neutral, static_cast<ColorBlindMode>(mode), nr, ng, nb);
            auto dist = [](float r1, float g1, float b1, float r2, float g2, float b2) {
                return std::max(std::fabs(r1 - r2), std::max(std::fabs(g1 - g2), std::fabs(b1 - b2)));
            };
            if (dist(dr, dg, db, gr, gg, gb) < 0.30f) colorOk = 0; // danger vs good
            if (dist(dr, dg, db, wr, wg, wb) < 0.20f) colorOk = 0; // danger vs warning
            if (dist(gr, gg, gb, ir, ig, ib) < 0.15f) colorOk = 0; // good vs info
            if (dist(nr, ng, nb, wr, wg, wb) < 0.05f) colorOk = 0; // neutral vs warning
        }
    }
    if (!colorOk) ok = false;

    char buf[200];
    std::snprintf(buf, sizeof(buf), "strings=%d prompt=%d conflict=%d settings=%d color=%d",
        stringsOk, promptOk, conflictOk, settingsOk, colorOk);
    report = buf;
    return ok && stringsOk && promptOk && conflictOk && settingsOk && colorOk;
}

} // namespace game_ui
