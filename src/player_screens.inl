    // Included inside class App (main.cpp): what the player sees of their own things.
    //   - the belt at the bottom of the screen, with health and stamina
    //   - the pack (I): bag, worn gear on the character, crafting and skills

    struct ScreenLook {
        static constexpr ImU32 kPanel = IM_COL32(20, 17, 14, 252);
        static constexpr ImU32 kPanelTop = IM_COL32(34, 28, 22, 252);
        static constexpr ImU32 kEdge = IM_COL32(148, 116, 68, 150);
        static constexpr ImU32 kGold = IM_COL32(224, 186, 112, 255);
        static constexpr ImU32 kCream = IM_COL32(240, 230, 208, 255);
        static constexpr ImU32 kDim = IM_COL32(172, 160, 140, 255);
        static constexpr ImU32 kSlot = IM_COL32(36, 31, 26, 252);
        static constexpr ImU32 kSlotHover = IM_COL32(66, 54, 38, 245);
        static constexpr ImU32 kSlotOn = IM_COL32(104, 78, 40, 250);
        static constexpr ImU32 kGood = IM_COL32(158, 202, 120, 255);
        static constexpr ImU32 kBad = IM_COL32(222, 118, 96, 255);
    };

    int bagGroup_ = 0;          // 0 all, else kBagGroups
    int craftGroup_ = 0;
    int craftPick_ = -1;
    int craftAmount_ = 1;
    int packTab_ = 0;           // 0 crafting, 1 character, 2 knacks
    std::string bagPick_;
    std::vector<std::pair<std::string, int>> iconOf_; // item -> palette index, -1 = drawn
    size_t iconPalette_ = 0;
    std::string craftWhyScene_;
    std::vector<std::string> craftWhy_;
    float craftWhyClock_ = 0.0f;
    float barsShown_ = 0.0f;

    float burnRisk(const survival::Recipe& r) const {
        return std::max(0.0f, stats::burnChance(sheet_.whole(stats::Cooking), r.level) - knack("cook_care"));
    }

    static constexpr const char* kBagGroups[7] = {"", "tools", "arms", "materials", "food", "home", "build"};

    void sayText(ImDrawList* dl, const ImVec2& at, float size, ImU32 color, const std::string& text, bool bold = false,
                 float alignX = 0.0f) const {
        ImFont* font = bold ? (uiFontBold_ != nullptr ? uiFontBold_ : ImGui::GetFont())
                            : (uiFont_ != nullptr ? uiFont_ : ImGui::GetFont());
        const float w = alignX > 0.0f ? font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x : 0.0f;
        dl->AddText(font, size, ImVec2(std::floor(at.x - w * alignX), std::floor(at.y)), color, text.c_str());
    }

    void panelBack(ImDrawList* dl, const ImVec2& a, const ImVec2& b, float s) const {
        dl->AddRectFilled(a, b, ScreenLook::kPanel, 6.0f * s);
        dl->AddRectFilledMultiColor(ImVec2(a.x + 3.0f * s, a.y + 3.0f * s), ImVec2(b.x - 3.0f * s, a.y + 58.0f * s),
            ScreenLook::kPanelTop, ScreenLook::kPanelTop, IM_COL32(34, 28, 22, 0), IM_COL32(34, 28, 22, 0));
        dl->AddRect(a, b, ScreenLook::kEdge, 6.0f * s, 0, 1.0f * s);
        // Little nails in the corners.
        for (const ImVec2& c : {ImVec2(a.x + 9.0f * s, a.y + 9.0f * s), ImVec2(b.x - 9.0f * s, a.y + 9.0f * s),
                 ImVec2(a.x + 9.0f * s, b.y - 9.0f * s), ImVec2(b.x - 9.0f * s, b.y - 9.0f * s)}) {
            dl->AddCircleFilled(c, 2.2f * s, IM_COL32(150, 120, 74, 200), 10);
        }
    }

    // ------------------------------------------------------------ pictures of things
    int iconIndex(const std::string& name) {
        const auto& palette = meshlet_.sandboxPalette();
        if (iconPalette_ != palette.size()) {
            iconPalette_ = palette.size();
            iconOf_.clear();
        }
        for (const auto& [n, i] : iconOf_) {
            if (n == name) return i;
        }
        int found = -1;
        const survival::Item* item = rules().item(name);
        std::string part = item != nullptr ? (item->icon.empty() ? item->model : item->icon) : std::string();
        if (item == nullptr && armorSlotForItem(name) < 0) part = name; // a placed thing taken back
        if (part.empty() && item != nullptr) part = "item_" + name; // a model made just for this picture
        if (!part.empty()) {
            for (size_t i = 0; i < palette.size(); ++i) {
                std::string n = palette[i].first;
                for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (n == part) {
                    found = static_cast<int>(i);
                    break;
                }
                if (found < 0 && n.find(part) != std::string::npos) found = static_cast<int>(i);
            }
        }
        iconOf_.emplace_back(name, found);
        return found;
    }

    // Things without a model of their own are drawn: materials, seeds and gear.
    static void drawGlyph(ImDrawList* dl, const ImVec2& c, float r, const std::string& name, ImU32 tint) {
        const auto P = [&](float x, float y) { return ImVec2(c.x + x * r, c.y + y * r); };
        const auto shade = [&](float k) {
            const ImVec4 v = ImGui::ColorConvertU32ToFloat4(tint);
            return ImGui::ColorConvertFloat4ToU32(ImVec4(std::min(v.x * k, 1.0f), std::min(v.y * k, 1.0f), std::min(v.z * k, 1.0f), v.w));
        };
        const auto poly = [&](std::initializer_list<ImVec2> pts, ImU32 col) {
            const std::vector<ImVec2> v(pts);
            dl->AddConvexPolyFilled(v.data(), static_cast<int>(v.size()), col);
        };
        const auto has = [&](const char* w) { return name.find(w) != std::string::npos; };
        const float line = std::max(1.0f, r * 0.10f);
        const auto oval = [&](float x, float y, float rx, float ry, ImU32 col) { dl->AddEllipseFilled(P(x, y), ImVec2(r * rx, r * ry), col); };
        if (has("pickaxe") || has("axe") || has("dagger") || has("sword") || has("mace") || has("hammer") || has("spade") || has("hoe") || has("stick")) {
            const ImU32 wood = IM_COL32(140, 98, 58, 255);
            const ImU32 iron = has("steel") ? IM_COL32(196, 206, 216, 255) : has("iron_") || has("sword") || has("dagger") || has("mace") ? IM_COL32(150, 158, 168, 255) : IM_COL32(134, 128, 118, 255);
            if (has("sword") || has("dagger")) {
                const float tip = has("dagger") ? 0.35f : 0.74f;
                poly({P(-0.34f, 0.20f), P(-0.20f, 0.34f), P(tip, -tip + 0.10f), P(tip + 0.06f, -tip - 0.06f), P(tip - 0.10f, -tip)}, iron);
                dl->AddLine(P(-0.52f, 0.06f), P(-0.06f, 0.52f), wood, line * 2.0f);
                dl->AddLine(P(-0.28f, 0.28f), P(-0.62f, 0.62f), wood, line * 2.2f);
                dl->AddCircleFilled(P(-0.66f, 0.66f), r * 0.09f, iron, 10);
            } else {
                dl->AddLine(P(-0.62f, 0.72f), P(0.42f, -0.46f), wood, line * 2.0f);
                if (has("pickaxe")) poly({P(-0.22f, -0.72f), P(0.36f, -0.58f), P(0.62f, -0.34f), P(0.76f, 0.24f), P(0.46f, -0.18f), P(0.24f, -0.40f)}, iron);
                else if (has("axe")) poly({P(0.16f, -0.62f), P(0.56f, -0.76f), P(0.86f, -0.34f), P(0.70f, -0.02f), P(0.46f, -0.24f)}, iron);
                else if (has("mace")) dl->AddNgonFilled(P(0.44f, -0.50f), r * 0.30f, iron, 6);
                else if (has("hammer")) poly({P(0.04f, -0.54f), P(0.30f, -0.80f), P(0.80f, -0.30f), P(0.54f, -0.04f)}, iron);
                else if (has("spade")) poly({P(0.24f, -0.52f), P(0.48f, -0.78f), P(0.82f, -0.72f), P(0.80f, -0.38f), P(0.54f, -0.16f)}, iron);
                else if (has("hoe")) poly({P(0.30f, -0.62f), P(0.44f, -0.70f), P(0.80f, -0.22f), P(0.66f, -0.10f)}, iron);
            }
        } else if (has("shield")) {
            poly({P(-0.56f, -0.58f), P(0.56f, -0.58f), P(0.50f, 0.10f), P(0.0f, 0.74f), P(-0.50f, 0.10f)}, IM_COL32(132, 92, 56, 255));
            dl->AddLine(P(0.0f, -0.58f), P(0.0f, 0.70f), IM_COL32(168, 176, 186, 255), line * 1.6f);
            dl->AddLine(P(-0.54f, -0.16f), P(0.54f, -0.16f), IM_COL32(168, 176, 186, 255), line * 1.6f);
        } else if (has("bread")) {
            oval(0.0f, 0.08f, 0.74f, 0.44f, tint);
            oval(0.0f, -0.02f, 0.62f, 0.28f, shade(1.18f));
            for (float x : {-0.30f, 0.0f, 0.30f}) dl->AddLine(P(x - 0.08f, -0.18f), P(x + 0.08f, 0.10f), shade(0.62f), line * 1.4f);
        } else if (has("egg")) {
            if (has("fried")) {
                oval(0.02f, 0.10f, 0.72f, 0.50f, IM_COL32(244, 240, 230, 255));
                oval(-0.36f, 0.24f, 0.34f, 0.26f, IM_COL32(244, 240, 230, 255));
                dl->AddCircleFilled(P(0.06f, 0.04f), r * 0.25f, IM_COL32(240, 176, 44, 255), 20);
            } else {
                oval(0.0f, 0.06f, 0.44f, 0.58f, tint);
                oval(-0.12f, -0.14f, 0.14f, 0.20f, shade(1.25f));
            }
        } else if (has("chicken")) {
            oval(-0.10f, -0.08f, 0.52f, 0.44f, tint);
            oval(-0.20f, -0.20f, 0.24f, 0.16f, shade(1.25f));
            dl->AddLine(P(0.28f, 0.22f), P(0.62f, 0.58f), IM_COL32(236, 228, 208, 255), line * 2.6f);
            dl->AddCircleFilled(P(0.68f, 0.54f), r * 0.11f, IM_COL32(236, 228, 208, 255), 10);
            dl->AddCircleFilled(P(0.58f, 0.66f), r * 0.11f, IM_COL32(236, 228, 208, 255), 10);
        } else if (has("venison") || has("meat")) {
            poly({P(-0.70f, 0.10f), P(-0.50f, -0.40f), P(0.10f, -0.58f), P(0.64f, -0.30f), P(0.70f, 0.18f), P(0.24f, 0.52f), P(-0.40f, 0.48f)}, tint);
            poly({P(-0.46f, 0.06f), P(-0.30f, -0.24f), P(0.10f, -0.36f), P(0.42f, -0.18f), P(0.42f, 0.12f), P(0.10f, 0.32f), P(-0.26f, 0.28f)}, shade(1.22f));
            dl->AddCircleFilled(P(0.16f, -0.02f), r * 0.13f, IM_COL32(238, 226, 204, 255), 14);
            dl->AddCircle(P(0.16f, -0.02f), r * 0.13f, shade(0.6f), 14, line);
        } else if (has("milk") || has("broth") || has("stew")) {
            if (has("milk")) {
                poly({P(-0.30f, -0.62f), P(0.30f, -0.62f), P(0.44f, 0.64f), P(-0.44f, 0.64f)}, IM_COL32(150, 120, 84, 255));
                oval(0.0f, -0.56f, 0.30f, 0.12f, IM_COL32(244, 242, 236, 255));
            } else {
                poly({P(-0.76f, -0.06f), P(0.76f, -0.06f), P(0.46f, 0.56f), P(-0.46f, 0.56f)}, IM_COL32(120, 82, 50, 255));
                oval(0.0f, -0.06f, 0.76f, 0.24f, tint);
                for (int i = 0; i < 5; ++i) dl->AddCircleFilled(P(-0.44f + 0.22f * i, -0.08f + 0.06f * (i % 2 ? 1.0f : -1.0f)), r * 0.07f, shade(i % 2 ? 0.7f : 1.4f), 8);
            }
        } else if (has("hide") || (has("leather") && !has("boot") && !has("jerkin"))) {
            poly({P(-0.42f, -0.66f), P(0.42f, -0.66f), P(0.76f, -0.40f), P(0.50f, 0.0f), P(0.74f, 0.52f), P(0.24f, 0.44f), P(0.0f, 0.74f), P(-0.24f, 0.44f), P(-0.74f, 0.52f), P(-0.50f, 0.0f), P(-0.76f, -0.40f)}, tint);
            dl->AddLine(P(0.0f, -0.50f), P(0.0f, 0.50f), shade(0.72f), line);
        } else if (has("feather")) {
            dl->AddLine(P(-0.60f, 0.70f), P(0.52f, -0.60f), shade(0.6f), line);
            poly({P(-0.34f, 0.36f), P(-0.26f, -0.10f), P(0.20f, -0.62f), P(0.56f, -0.66f), P(0.50f, -0.24f), P(0.06f, 0.20f)}, tint);
        } else if (has("wool")) {
            for (int i = 0; i < 7; ++i) {
                const float a = 0.9f * static_cast<float>(i);
                dl->AddCircleFilled(P(0.36f * std::cos(a), 0.30f * std::sin(a)), r * 0.30f, shade(i % 2 ? 1.0f : 0.90f), 16);
            }
        } else if (has("charcoal")) {
            poly({P(-0.66f, 0.36f), P(-0.50f, -0.14f), P(-0.08f, -0.24f), P(0.08f, 0.22f), P(-0.20f, 0.52f)}, IM_COL32(46, 42, 40, 255));
            poly({P(-0.02f, 0.46f), P(0.14f, -0.12f), P(0.52f, -0.20f), P(0.72f, 0.24f), P(0.44f, 0.54f)}, IM_COL32(60, 55, 52, 255));
            poly({P(-0.26f, -0.20f), P(-0.02f, -0.60f), P(0.34f, -0.52f), P(0.30f, -0.16f)}, IM_COL32(74, 68, 64, 255));
        } else if (has("ore")) {
            poly({P(-0.70f, 0.40f), P(-0.54f, -0.24f), P(-0.02f, -0.60f), P(0.52f, -0.34f), P(0.72f, 0.26f), P(0.30f, 0.58f), P(-0.36f, 0.58f)}, IM_COL32(112, 104, 98, 255));
            for (const auto& [x, y] : {std::pair<float, float>{-0.26f, -0.06f}, {0.18f, -0.22f}, {0.30f, 0.18f}, {-0.10f, 0.28f}}) {
                poly({P(x - 0.14f, y), P(x, y - 0.13f), P(x + 0.16f, y + 0.02f), P(x, y + 0.13f)}, IM_COL32(186, 88, 48, 255));
            }
        } else if (has("seed")) {
            for (int i = 0; i < 7; ++i) {
                const float a = 0.9f * static_cast<float>(i);
                const ImVec2 q = P(0.52f * std::cos(a) * (i % 2 ? 1.0f : 0.5f), 0.46f * std::sin(a));
                dl->AddCircleFilled(q, r * 0.15f, i % 2 ? tint : shade(0.72f), 12);
                dl->AddCircleFilled(ImVec2(q.x - r * 0.04f, q.y - r * 0.05f), r * 0.05f, shade(1.5f), 8);
            }
        } else if (has("wheat") || has("herb") || has("fibre") || has("straw")) {
            const bool ears = has("wheat");
            for (int i = -2; i <= 2; ++i) {
                const float x = 0.17f * static_cast<float>(i);
                dl->AddBezierQuadratic(P(x * 0.35f, 0.82f), P(x * 0.6f, 0.1f), P(x * 2.1f, -0.52f), shade(0.8f), line);
                if (ears) {
                    for (int k = 0; k < 4; ++k) dl->AddCircleFilled(P(x * (2.1f - 0.12f * k), -0.70f + 0.15f * k), r * 0.085f, k % 2 ? tint : shade(1.25f), 8);
                } else if (has("herb")) {
                    poly({P(x * 2.1f, -0.80f), P(x * 2.1f + 0.13f, -0.55f), P(x * 2.1f, -0.36f), P(x * 2.1f - 0.13f, -0.55f)}, i % 2 ? tint : shade(1.2f));
                }
            }
            dl->AddRectFilled(P(-0.20f, 0.30f), P(0.20f, 0.44f), shade(0.55f), r * 0.05f);
        } else if (has("wood") || has("plank")) {
            for (int i = 0; i < 3; ++i) {
                const float y = -0.42f + 0.36f * static_cast<float>(i), x = i == 1 ? 0.10f : 0.0f;
                dl->AddRectFilled(P(-0.74f + x, y), P(0.52f + x, y + 0.30f), i == 1 ? tint : shade(0.82f), r * 0.10f);
                dl->AddCircleFilled(P(0.54f + x, y + 0.15f), r * 0.155f, shade(1.35f), 16);
                dl->AddCircle(P(0.54f + x, y + 0.15f), r * 0.085f, shade(0.8f), 12, line * 0.6f);
            }
        } else if ((has("iron") && has("scrap")) || has("_bar")) {
            for (int i = 0; i < 3; ++i) {
                const float x = i == 2 ? 0.0f : (i == 0 ? -0.34f : 0.34f), y = i == 2 ? -0.36f : 0.18f;
                poly({P(x - 0.34f, y + 0.30f), P(x - 0.24f, y), P(x + 0.24f, y), P(x + 0.34f, y + 0.30f)}, tint);
                poly({P(x - 0.24f, y), P(x - 0.17f, y - 0.10f), P(x + 0.17f, y - 0.10f), P(x + 0.24f, y)}, shade(1.4f));
            }
        } else if (has("earth") || has("clod")) {
            poly({P(-0.82f, 0.50f), P(-0.50f, -0.02f), P(-0.10f, -0.36f), P(0.28f, -0.22f), P(0.62f, 0.12f), P(0.84f, 0.50f)}, tint);
            for (int i = 0; i < 6; ++i) dl->AddCircleFilled(P(-0.42f + 0.19f * i, 0.30f - 0.14f * static_cast<float>(i % 3)), r * 0.055f, shade(i % 2 ? 1.5f : 0.6f), 8);
        } else if (has("glass") || has("slate")) {
            poly({P(-0.60f, 0.48f), P(-0.16f, -0.72f), P(0.12f, 0.36f)}, tint);
            poly({P(0.02f, 0.56f), P(0.34f, -0.42f), P(0.66f, 0.42f)}, shade(1.3f));
            dl->AddLine(P(-0.30f, 0.12f), P(-0.14f, -0.42f), shade(1.7f), line * 0.7f);
        } else if (has("helm") || has("hair") || has("hood")) {
            poly({P(-0.56f, 0.40f), P(-0.56f, -0.12f), P(-0.32f, -0.56f), P(0.0f, -0.70f), P(0.32f, -0.56f), P(0.56f, -0.12f), P(0.56f, 0.40f)}, tint);
            dl->AddRectFilled(P(-0.42f, -0.06f), P(0.42f, 0.08f), shade(0.32f), r * 0.04f);
            dl->AddRectFilled(P(-0.07f, -0.66f), P(0.07f, 0.56f), shade(1.35f), r * 0.03f);
        } else if (has("pauldron")) {
            for (float m : {-1.0f, 1.0f}) {
                dl->AddEllipseFilled(P(0.40f * m, -0.06f), ImVec2(r * 0.36f, r * 0.42f), tint);
                dl->AddEllipse(P(0.40f * m, 0.06f), ImVec2(r * 0.34f, r * 0.30f), shade(1.4f), 0.0f, 0, line);
            }
        } else if (has("glove") || has("bracelet") || has("gauntlet")) {
            dl->AddRectFilled(P(-0.34f, -0.10f), P(0.30f, 0.66f), tint, r * 0.10f);
            for (int i = 0; i < 4; ++i) dl->AddRectFilled(P(-0.34f + 0.165f * i, -0.62f + 0.05f * std::fabs(i - 1.5f)), P(-0.20f + 0.165f * i, 0.0f), shade(1.15f), r * 0.07f);
            dl->AddRectFilled(P(0.28f, -0.10f), P(0.50f, 0.18f), shade(1.05f), r * 0.08f);
            dl->AddLine(P(-0.34f, 0.40f), P(0.30f, 0.40f), shade(0.5f), line);
        } else if (has("greave") || has("pants") || has("trouser")) {
            poly({P(-0.44f, -0.66f), P(0.44f, -0.66f), P(0.50f, 0.70f), P(0.12f, 0.70f), P(0.02f, -0.10f), P(-0.02f, -0.10f)}, tint);
            poly({P(-0.44f, -0.66f), P(0.02f, -0.66f), P(-0.02f, -0.10f), P(-0.12f, 0.70f), P(-0.50f, 0.70f)}, shade(0.86f));
        } else if (has("boot")) {
            poly({P(-0.34f, -0.66f), P(0.12f, -0.66f), P(0.16f, 0.16f), P(-0.36f, 0.50f)}, tint);
            poly({P(-0.36f, 0.12f), P(0.16f, 0.10f), P(0.62f, 0.32f), P(0.64f, 0.52f), P(-0.36f, 0.52f)}, shade(1.1f));
            dl->AddRectFilled(P(-0.40f, 0.52f), P(0.68f, 0.64f), shade(0.45f), r * 0.03f);
        } else if (has("belt") || has("bag") || has("pouch")) {
            dl->AddRectFilled(P(-0.78f, -0.14f), P(0.78f, 0.16f), tint, r * 0.05f);
            dl->AddRect(P(-0.20f, -0.24f), P(0.20f, 0.26f), shade(1.7f), r * 0.05f, 0, line * 1.2f);
            if (!has("belt")) dl->AddRectFilled(P(0.30f, -0.04f), P(0.70f, 0.52f), shade(0.8f), r * 0.10f);
        } else if (has("cuirass") || has("jerkin") || has("fabric") || has("tabard") || has("plate_")) {
            poly({P(-0.60f, -0.54f), P(-0.22f, -0.62f), P(0.0f, -0.40f), P(0.22f, -0.62f), P(0.60f, -0.54f), P(0.48f, 0.10f), P(0.40f, 0.68f), P(-0.40f, 0.68f), P(-0.48f, 0.10f)}, tint);
            dl->AddLine(P(0.0f, -0.40f), P(0.0f, 0.66f), shade(1.4f), line);
            dl->AddLine(P(-0.44f, 0.30f), P(0.44f, 0.30f), shade(0.6f), line);
        } else { // broken stone, brick, plaster
            poly({P(-0.70f, 0.42f), P(-0.62f, -0.08f), P(-0.26f, -0.34f), P(0.06f, -0.10f), P(0.02f, 0.48f)}, tint);
            poly({P(-0.02f, 0.50f), P(0.10f, 0.02f), P(0.48f, -0.08f), P(0.76f, 0.24f), P(0.66f, 0.52f)}, shade(0.80f));
            poly({P(-0.22f, -0.30f), P(0.08f, -0.64f), P(0.42f, -0.48f), P(0.44f, -0.12f), P(0.08f, -0.06f)}, shade(1.18f));
        }
    }

    static ImU32 glyphTint(const std::string& n) {
        const auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
        if (has("burnt")) return IM_COL32(58, 50, 46, 255);
        if (has("bread")) return IM_COL32(196, 136, 72, 255);
        if (has("_raw")) return IM_COL32(190, 84, 78, 255);
        if (has("venison") || has("roast") || has("stew")) return IM_COL32(146, 84, 46, 255);
        if (has("egg")) return IM_COL32(230, 206, 176, 255);
        if (has("broth")) return IM_COL32(132, 158, 76, 255);
        if (has("hide")) return IM_COL32(156, 116, 76, 255);
        if (has("feather") || has("wool")) return IM_COL32(226, 218, 204, 255);
        if (has("steel_bar")) return IM_COL32(192, 204, 218, 255);
        if (has("brick")) return IM_COL32(168, 92, 66, 255);
        if (has("plaster")) return IM_COL32(206, 196, 176, 255);
        if (has("slate")) return IM_COL32(96, 106, 120, 255);
        if (has("glass")) return IM_COL32(150, 196, 200, 220);
        if (has("wheat") || has("straw")) return IM_COL32(214, 176, 88, 255);
        if (has("herb") || has("fibre")) return IM_COL32(124, 164, 82, 255);
        if (has("earth") || has("cobble")) return IM_COL32(122, 92, 66, 255);
        if (has("wood")) return IM_COL32(152, 108, 66, 255);
        if (has("leather") || has("dwarf") || has("hair") || has("belt") || has("bag")) return IM_COL32(140, 92, 56, 255);
        if (has("iron") || has("steel") || has("knight")) return IM_COL32(156, 164, 174, 255);
        return IM_COL32(150, 146, 138, 255);
    }

    void drawItemPicture(ImDrawList* dl, const ImVec2& a, const ImVec2& b, const std::string& name, float alpha = 1.0f) {
        const int i = iconIndex(name);
        const float w = b.x - a.x;
        const float pad = w * 0.07f;
        if (i >= 0 && static_cast<size_t>(i) < paletteThumbs_.size() && paletteThumbs_[static_cast<size_t>(i)].valid) {
            dl->AddImage(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(paletteThumbs_[static_cast<size_t>(i)].descriptor)),
                ImVec2(a.x + pad, a.y + pad), ImVec2(b.x - pad, b.y - pad), ImVec2(0, 0), ImVec2(1, 1),
                IM_COL32(255, 255, 255, static_cast<int>(255.0f * alpha)));
            return;
        }
        ImU32 tint = glyphTint(name);
        tint = (tint & 0x00FFFFFFu) | (static_cast<ImU32>(static_cast<float>(tint >> 24u) * alpha) << 24u);
        drawGlyph(dl, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), w * 0.36f, name, tint);
    }

    std::string aboutItem(const std::string& name) const {
        const survival::Item* item = rules().item(name);
        if (item != nullptr && !item->about.empty()) {
            std::string text = item->about;
            if (item->heal > 0.0f) text += "  Heals " + std::to_string(static_cast<int>(item->heal)) + ".";
            if (item->damage > 0.0f) text += "  Damage " + std::to_string(static_cast<int>(item->damage)) + ".";
            if (const int k = stats::find(item->skill); k >= 0 && item->level > 1) {
                text += "  " + std::string(stats::label(k)) + " " + std::to_string(item->level) + (sheet_.whole(k) < item->level ? ": clumsy in your hands for now." : ".");
            }
            return text;
        }
        const int slot = armorSlotForItem(name);
        return slot >= 0 ? std::string("Worn: ") + armorSlotLabel(slot) + "." : std::string("Found in the world. Can be put back.");
    }

    void itemTip(const std::string& name, const char* hint) const {
        const float s = std::max(imguiUiScale_, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.09f, 0.075f, 0.06f, 0.98f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.58f, 0.45f, 0.27f, 0.8f));
        ImGui::BeginTooltip();
        if (uiFontBold_ != nullptr) ImGui::PushFont(uiFontBold_, 0.0f);
        ImGui::TextColored(ImVec4(0.94f, 0.90f, 0.82f, 1.0f), "%s", invDisplayName(name).c_str());
        if (uiFontBold_ != nullptr) ImGui::PopFont();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 270.0f * s);
        ImGui::TextUnformatted(aboutItem(name).c_str());
        ImGui::PopTextWrapPos();
        if (hint != nullptr && hint[0] != '\0') ImGui::TextColored(ImVec4(0.80f, 0.67f, 0.42f, 1.0f), "%s", hint);
        ImGui::EndTooltip();
        ImGui::PopStyleColor(2);
    }

    // One square with a thing in it. Returns true on a click; double and right clicks go to act.
    bool itemSlot(const char* id, const ImVec2& at, float size, const std::string& name, int count, bool on, const char* hint,
                  int* act, bool dimmed = false) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float s = std::max(imguiUiScale_, 1.0f);
        const ImVec2 b(at.x + size, at.y + size);
        ImGui::SetCursorScreenPos(at);
        ImGui::PushID(id);
        const bool clicked = ImGui::InvisibleButton("##slot", ImVec2(size, size));
        const bool hover = ImGui::IsItemHovered();
        dl->AddRectFilled(at, b, on ? ScreenLook::kSlotOn : hover ? ScreenLook::kSlotHover : ScreenLook::kSlot, 4.0f * s);
        dl->AddRect(at, b, on ? ScreenLook::kGold : IM_COL32(120, 98, 64, hover ? 200 : 90), 4.0f * s, 0, (on ? 1.6f : 1.0f) * s);
        if (!name.empty()) {
            drawItemPicture(dl, at, b, name, dimmed ? 0.42f : 1.0f);
            if (count > 1) {
                const std::string n = std::to_string(count);
                sayText(dl, ImVec2(b.x - 5.0f * s + 1.0f, b.y - 19.0f * s + 1.0f), 15.0f * s, IM_COL32(0, 0, 0, 220), n, true, 1.0f);
                sayText(dl, ImVec2(b.x - 5.0f * s, b.y - 19.0f * s), 15.0f * s, ScreenLook::kCream, n, true, 1.0f);
            }
            if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                ImGui::SetDragDropPayload("ITEM", name.c_str(), name.size() + 1u);
                const ImVec2 m = ImGui::GetMousePos();
                drawItemPicture(ImGui::GetForegroundDrawList(), ImVec2(m.x - size * 0.4f, m.y - size * 0.4f),
                    ImVec2(m.x + size * 0.4f, m.y + size * 0.4f), name, 0.9f);
                ImGui::EndDragDropSource();
            } else if (hover) {
                itemTip(name, hint);
                if (act != nullptr && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) *act = 1;
                if (act != nullptr && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) *act = 2;
            }
        }
        ImGui::PopID();
        return clicked;
    }

    static std::string droppedItem() {
        std::string name;
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("ITEM")) name = static_cast<const char*>(p->Data);
            ImGui::EndDragDropTarget();
        }
        return name;
    }

    bool chip(const char* label, bool on, float height) {
        const float s = std::max(imguiUiScale_, 1.0f);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const ImVec2 ts = ImGui::CalcTextSize(label);
        const ImVec2 size(ts.x + 20.0f * s, height);
        const bool clicked = ImGui::InvisibleButton(label, size);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const bool hover = ImGui::IsItemHovered();
        dl->AddRectFilled(at, ImVec2(at.x + size.x, at.y + size.y), on ? ScreenLook::kSlotOn : hover ? ScreenLook::kSlotHover : IM_COL32(40, 34, 28, 200), height * 0.5f);
        dl->AddText(ImVec2(at.x + 10.0f * s, at.y + (height - ts.y) * 0.5f), on ? ScreenLook::kCream : ScreenLook::kDim, label);
        return clicked;
    }

    void setBelt(size_t slot, const std::string& name) {
        const survival::Item* item = rules().item(name);
        if (item == nullptr || item->use.empty() || slot >= belt_.size()) {
            showPickupNotice(invDisplayName(name) + " is not used from the hand");
            return;
        }
        const auto was = std::find(belt_.begin(), belt_.end(), name);
        if (was != belt_.end()) std::swap(*was, belt_[slot]);
        else belt_[slot] = name;
        characterChanged_ = true;
    }

    // What a thing is for: worn, held, set down.
    void useFromBag(const std::string& name) {
        if (armorSlotForItem(name) >= 0) {
            equipArmorFromInventory(name);
            foleyAudioPlay(FoleyKind::Armour, 0.4f, nullptr);
            characterChanged_ = true;
            return;
        }
        const survival::Item* item = rules().item(name);
        if (item != nullptr && item->use == "food") {
            eat(name);
            return;
        }
        if (item != nullptr && !item->use.empty()) {
            if (holdItem(name) && item->use == "place") setPlayerInventoryOpen(false);
            return;
        }
        placeFromInventory(name);
    }

    const char* useHint(const std::string& name) const {
        if (armorSlotForItem(name) >= 0) return "Double click to wear";
        const survival::Item* item = rules().item(name);
        if (item == nullptr || item->use.empty()) return "Right click to drop";
        if (item->use == "place") return "Double click to build";
        if (item->use == "food") return "Double click to eat, drag to the belt";
        return "Double click to take in hand, drag to the belt";
    }

    // ------------------------------------------------------------ the belt
    void drawBeltSlots(ImDrawList* dl, const ImVec2& at, float size, float gap, bool live) {
        const float s = std::max(imguiUiScale_, 1.0f);
        for (size_t i = 0; i < belt_.size(); ++i) {
            const ImVec2 a(at.x + static_cast<float>(i) * (size + gap), at.y);
            const ImVec2 b(a.x + size, a.y + size);
            const std::string& name = belt_[i];
            const int have = name.empty() ? 0 : playerInvCount(name);
            const survival::Item* item = name.empty() ? nullptr : rules().item(name);
            const bool on = have > 0 && (name == heldItem_ || (item != nullptr && item->use == "shield" && shieldOn_) || name == placingItem_);
            if (live) {
                int act = 0;
                const std::string id = "belt" + std::to_string(i);
                if (itemSlot(id.c_str(), a, size, have > 0 ? name : std::string(), have, on, "Drag to move, right click to clear", &act) && have > 0) holdItem(name);
                const std::string put = droppedItem();
                if (!put.empty()) setBelt(i, put);
                else if (act == 2) {
                    belt_[i].clear();
                    characterChanged_ = true;
                }
            } else {
                dl->AddRectFilled(a, b, on ? IM_COL32(92, 70, 38, 225) : IM_COL32(18, 16, 13, have > 0 ? 165 : 105), 4.0f * s);
                dl->AddRect(a, b, on ? ScreenLook::kGold : IM_COL32(150, 122, 78, 90), 4.0f * s, 0, (on ? 1.8f : 1.0f) * s);
                if (have > 0) {
                    drawItemPicture(dl, a, b, name);
                    if (have > 1) sayText(dl, ImVec2(b.x - 4.0f * s, b.y - 17.0f * s), 14.0f * s, ScreenLook::kCream, std::to_string(have), true, 1.0f);
                    if (name == "bucket" && bucketFull_ > 0) { // how full it is
                        dl->AddRectFilled(ImVec2(a.x + 5.0f * s, b.y - 5.0f * s), ImVec2(a.x + 5.0f * s + (size - 10.0f * s) * static_cast<float>(bucketFull_) / 5.0f, b.y - 2.5f * s), IM_COL32(110, 170, 210, 240));
                    }
                }
            }
            sayText(dl, ImVec2(a.x + 5.0f * s, a.y + 2.0f * s), 12.0f * s, on ? ScreenLook::kCream : ScreenLook::kDim, std::to_string(i + 1), true);
        }
    }

    bool beltWanted() const {
        return renderSettings_.playerMode == "walk" && !launcherOpen_ && !imguiMenuOpen_ && !imguiInventoryOpen_ &&
            (!buildModeActive_ || !placingItem_.empty());
    }

    void drawBelt() {
        const float s = std::max(imguiUiScale_, 1.0f);
        const ImVec2 vp = ImGui::GetMainViewport()->Size;
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        const float size = 54.0f * s, gap = 5.0f * s;
        const float w = size * 9.0f + gap * 8.0f;
        const ImVec2 at((vp.x - w) * 0.5f, vp.y - size - 16.0f * s);
        drawBeltSlots(dl, at, size, gap, false);
        // Health and stamina: there while they matter.
        const float health = std::clamp(playerCombat_.health / combat::kMaxHealth, 0.0f, 1.0f);
        const float breath = std::clamp(playerCombat_.stamina / combat::kMaxStamina, 0.0f, 1.0f);
        const float dt = ImGui::GetIO().DeltaTime;
        barsShown_ = health < 0.995f || breath < 0.985f ? 1.0f : std::max(0.0f, barsShown_ - dt * 0.5f);
        if (barsShown_ > 0.01f) {
            const float a = std::min(barsShown_ * 1.5f, 1.0f);
            const float half = w * 0.5f - 8.0f * s, h = 6.0f * s, y = at.y - 14.0f * s;
            const auto bar = [&](float x, float v, ImU32 col) {
                dl->AddRectFilled(ImVec2(x, y), ImVec2(x + half, y + h), IM_COL32(16, 14, 11, static_cast<int>(180 * a)), h * 0.5f);
                if (v > 0.01f) dl->AddRectFilled(ImVec2(x, y), ImVec2(x + half * v, y + h), (col & 0x00FFFFFFu) | (static_cast<ImU32>(235.0f * a) << 24u), h * 0.5f);
            };
            bar(at.x, health, IM_COL32(186, 62, 48, 255));
            bar(at.x + w - half, breath, breath < 0.25f ? IM_COL32(150, 110, 60, 255) : IM_COL32(206, 172, 92, 255));
        }
        if (!placingItem_.empty()) {
            sayText(dl, ImVec2(vp.x * 0.5f, at.y - 42.0f * s), 18.0f * s, ScreenLook::kCream,
                "Click to build,  wheel turns,  B stops", false, 0.5f);
        }
    }

    // ------------------------------------------------------------ the pack
    void refreshCraftReasons() {
        craftWhyClock_ -= ImGui::GetIO().DeltaTime;
        if (craftWhyClock_ > 0.0f && craftWhy_.size() == rules().recipes.size()) return;
        craftWhyClock_ = 0.4f; // looks around for a work place, so not every frame
        craftWhy_.clear();
        for (const survival::Recipe& r : rules().recipes) craftWhy_.push_back(whyNotCraft(r));
    }

    void drawBagPanel(const ImVec2& a, const ImVec2& b, float s) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        panelBack(dl, a, b, s);
        if (uiFontTitle_ != nullptr) dl->AddText(uiFontTitle_, 27.0f * s, ImVec2(a.x + 22.0f * s, a.y + 14.0f * s), ScreenLook::kGold, "Pack");
        ImGui::SetCursorScreenPos(ImVec2(a.x + 20.0f * s, a.y + 54.0f * s));
        static const char* const names[7] = {"All", "Tools", "Arms", "Materials", "Food", "Home", "Build"};
        ImGui::PushID("bagchips");
        for (int g = 0; g < 7; ++g) {
            const float want = ImGui::CalcTextSize(names[g]).x + 20.0f * s;
            if (g > 0) {
                ImGui::SameLine(0.0f, 5.0f * s);
                if (ImGui::GetCursorScreenPos().x + want > b.x - 14.0f * s) {
                    ImGui::NewLine();
                    ImGui::SetCursorScreenPos(ImVec2(a.x + 20.0f * s, ImGui::GetCursorScreenPos().y));
                }
            }
            if (chip(names[g], bagGroup_ == g, 25.0f * s)) bagGroup_ = g;
        }
        ImGui::PopID();
        const float top = ImGui::GetCursorScreenPos().y + 6.0f * s;
        const float footer = 86.0f * s;
        ImGui::SetCursorScreenPos(ImVec2(a.x + 18.0f * s, top));
        ImGui::BeginChild("##baggrid", ImVec2(b.x - a.x - 30.0f * s, b.y - footer - top), 0, ImGuiWindowFlags_NoBackground);
        const float size = 62.0f * s, gap = 7.0f * s;
        const int columns = std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + gap) / (size + gap)));
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        int shown = 0;
        std::string use, drop;
        const auto cell = [&](int i) { return ImVec2(origin.x + static_cast<float>(i % columns) * (size + gap), origin.y + static_cast<float>(i / columns) * (size + gap)); };
        for (const PlayerInvItem& it : playerInv_) {
            const survival::Item* item = rules().item(it.name);
            const std::string group = item != nullptr ? item->group : armorSlotForItem(it.name) >= 0 ? "arms" : "build";
            if (bagGroup_ > 0 && group != kBagGroups[bagGroup_]) continue;
            int act = 0;
            const bool held = it.name == heldItem_ || (shieldOn_ && item != nullptr && item->use == "shield");
            if (itemSlot(("bag" + it.name).c_str(), cell(shown), size, it.name, it.count, bagPick_ == it.name, useHint(it.name), &act)) bagPick_ = it.name;
            if (held) ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(cell(shown).x + size - 8.0f * s, cell(shown).y + 8.0f * s), 3.6f * s, ScreenLook::kGold, 12);
            if (act == 1) use = it.name;
            if (act == 2) drop = it.name;
            ++shown;
        }
        const int rows = std::max((shown + columns - 1) / columns, static_cast<int>((b.y - footer - top) / (size + gap)));
        for (int i = shown; i < rows * columns; ++i) { // empty places
            const ImVec2 p = cell(i);
            ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + size, p.y + size), IM_COL32(30, 26, 22, 120), 4.0f * s);
        }
        ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + static_cast<float>(rows) * (size + gap) - gap - 1.0f));
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        ImGui::EndChild();
        // Gear dragged off the body comes back here.
        const std::string back = droppedItem();
        for (int k = 0; !back.empty() && k < kArmorSlotCount; ++k) {
            if (playerArmorSlots_[k] == back) removeArmorFromSlot(k);
        }
        // What is picked: what it is and what to do with it.
        dl->AddLine(ImVec2(a.x + 18.0f * s, b.y - footer + 6.0f * s), ImVec2(b.x - 18.0f * s, b.y - footer + 6.0f * s), IM_COL32(148, 116, 68, 80), 1.0f * s);
        if (!bagPick_.empty() && playerInvCount(bagPick_) <= 0) bagPick_.clear();
        if (bagPick_.empty()) {
            sayText(dl, ImVec2(a.x + 22.0f * s, b.y - footer + 20.0f * s), 15.0f * s, ScreenLook::kDim,
                playerInv_.empty() ? "Nothing yet. Break things and pick up the pieces with E." : "Choose something to see what it is for.");
        } else {
            sayText(dl, ImVec2(a.x + 22.0f * s, b.y - footer + 14.0f * s), 18.0f * s, ScreenLook::kCream, invDisplayName(bagPick_), true);
            ImFont* font = uiFont_ != nullptr ? uiFont_ : ImGui::GetFont();
            dl->AddText(font, 14.5f * s, ImVec2(a.x + 22.0f * s, b.y - footer + 38.0f * s), ScreenLook::kDim, aboutItem(bagPick_).c_str(), nullptr, b.x - a.x - 170.0f * s);
            const survival::Item* item = rules().item(bagPick_);
            const char* verb = armorSlotForItem(bagPick_) >= 0 ? "Wear" : item == nullptr || item->use.empty() ? "Drop"
                : item->use == "place" ? "Build" : item->use == "food" ? "Eat" : item->use == "shield" ? (shieldOn_ ? "Take off" : "Put on") : "Hold";
            ImGui::SetCursorScreenPos(ImVec2(b.x - 122.0f * s, b.y - footer + 24.0f * s));
            if (bigButton(verb, ImVec2(100.0f * s, 38.0f * s), true)) use = bagPick_;
        }
        if (!use.empty()) useFromBag(use);
        else if (!drop.empty() && armorSlotForItem(drop) < 0) placeFromInventory(drop);
    }

    bool bigButton(const char* label, const ImVec2& size, bool enabled) {
        const float s = std::max(imguiUiScale_, 1.0f);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::InvisibleButton(label, size) && enabled;
        const bool hover = enabled && ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 b(at.x + size.x, at.y + size.y);
        dl->AddRectFilled(at, b, !enabled ? IM_COL32(44, 39, 33, 220) : hover ? IM_COL32(164, 122, 60, 255) : IM_COL32(122, 90, 44, 255), 4.0f * s);
        dl->AddRect(at, b, enabled ? ScreenLook::kGold : IM_COL32(110, 94, 70, 110), 4.0f * s, 0, 1.0f * s);
        sayText(dl, ImVec2((at.x + b.x) * 0.5f, at.y + size.y * 0.5f - 9.5f * s), 17.0f * s, enabled ? ScreenLook::kCream : ScreenLook::kDim, label, true, 0.5f);
        return clicked;
    }

    void drawWornPanel(const ImVec2& a, const ImVec2& b, float s) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float size = 60.0f * s;
        // The character itself: drag to turn, wheel to come closer.
        ImGui::SetCursorScreenPos(ImVec2(a.x + size + 26.0f * s, a.y));
        ImGui::InvisibleButton("##turn", ImVec2(std::max(b.x - a.x - 2.0f * size - 52.0f * s, 20.0f), std::max(b.y - a.y, 20.0f)));
        if (ImGui::IsItemActive()) playerInvOrbit_ += ImGui::GetIO().MouseDelta.x * 0.012f;
        if (ImGui::IsItemHovered()) playerInvDist_ = std::clamp(playerInvDist_ - ImGui::GetIO().MouseWheel * 0.25f, 1.7f, 4.6f);
        const std::string on = droppedItem();
        if (!on.empty() && armorSlotForItem(on) >= 0 && playerInvCount(on) > 0) useFromBag(on);
        const float step = std::min((b.y - a.y) / 4.0f, size + 48.0f * s);
        for (int slot = 0; slot < kArmorSlotCount; ++slot) {
            const bool left = slot < 4;
            const float y = a.y + static_cast<float>(slot % 4) * step + 10.0f * s;
            const ImVec2 at(left ? a.x + 8.0f * s : b.x - size - 8.0f * s, y);
            int act = 0;
            const std::string worn = playerArmorSlots_[slot];
            itemSlot(("worn" + std::to_string(slot)).c_str(), at, size, worn, 1, false, "Double click to take off", &act);
            const std::string put = droppedItem();
            if (!put.empty() && armorSlotForItem(put) == slot && playerInvCount(put) > 0) useFromBag(put);
            sayText(dl, ImVec2(at.x + size * 0.5f + 1.0f, at.y + size + 4.0f * s + 1.0f), 13.5f * s, IM_COL32(0, 0, 0, 200), armorSlotLabel(slot), false, 0.5f);
            sayText(dl, ImVec2(at.x + size * 0.5f, at.y + size + 4.0f * s), 13.5f * s, worn.empty() ? ScreenLook::kDim : ScreenLook::kCream, armorSlotLabel(slot), false, 0.5f);
            if (act != 0) {
                removeArmorFromSlot(slot);
                characterChanged_ = true;
            }
        }
    }

    void drawCraftPanel(const ImVec2& a, const ImVec2& b, float top, float s) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        refreshCraftReasons();
        const auto& recipes = rules().recipes;
        ImGui::SetCursorScreenPos(ImVec2(a.x + 20.0f * s, top));
        static const char* const names[6] = {"All", "Can make", "Tools", "Home", "Build", "Food"};
        ImGui::PushID("craftchips");
        for (int g = 0; g < 6; ++g) {
            if (g > 0) ImGui::SameLine(0.0f, 5.0f * s);
            if (chip(names[g], craftGroup_ == g, 25.0f * s)) craftGroup_ = g;
        }
        ImGui::PopID();
        const float gridTop = top + 36.0f * s;
        const float detail = 262.0f * s;
        ImGui::SetCursorScreenPos(ImVec2(a.x + 18.0f * s, gridTop));
        ImGui::BeginChild("##recipes", ImVec2(b.x - a.x - 30.0f * s, std::max(b.y - detail - gridTop, 60.0f * s)), 0, ImGuiWindowFlags_NoBackground);
        const float size = 62.0f * s, gap = 7.0f * s;
        const int columns = std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + gap) / (size + gap)));
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        int shown = 0;
        for (size_t i = 0; i < recipes.size(); ++i) {
            const survival::Item* item = rules().item(recipes[i].makes);
            const std::string group = item != nullptr ? item->group : std::string("materials");
            const bool can = craftWhy_[i].empty();
            if (!craftStation_.empty() && recipes[i].station != craftStation_) continue;
            if (craftGroup_ == 1 && !can) continue;
            if (craftGroup_ == 5 && group != "food") continue;
            if (craftGroup_ == 2 && group != "tools" && group != "arms" && group != "materials") continue;
            if (craftGroup_ == 3 && group != "home") continue;
            if (craftGroup_ == 4 && group != "build") continue;
            if (craftPick_ < 0) craftPick_ = static_cast<int>(i);
            const ImVec2 p(origin.x + static_cast<float>(shown % columns) * (size + gap), origin.y + static_cast<float>(shown / columns) * (size + gap));
            if (itemSlot(("make" + std::to_string(i)).c_str(), p, size, recipes[i].makes, recipes[i].count, craftPick_ == static_cast<int>(i),
                    can ? "Ready to make" : craftWhy_[i].c_str(), nullptr, !can)) {
                craftPick_ = static_cast<int>(i);
                craftAmount_ = 1;
            }
            if (can) ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + size - 8.0f * s, p.y + 8.0f * s), 3.6f * s, ScreenLook::kGood, 12);
            ++shown;
        }
        if (shown == 0) ImGui::TextDisabled("Nothing here yet.");
        else {
            ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + static_cast<float>((shown + columns - 1) / columns) * (size + gap) - gap - 1.0f));
            ImGui::Dummy(ImVec2(1.0f, 1.0f));
        }
        ImGui::EndChild();
        if (craftPick_ < 0 || craftPick_ >= static_cast<int>(recipes.size())) return;
        const survival::Recipe& r = recipes[static_cast<size_t>(craftPick_)];
        const float y0 = b.y - detail + 8.0f * s;
        dl->AddLine(ImVec2(a.x + 18.0f * s, y0), ImVec2(b.x - 18.0f * s, y0), IM_COL32(148, 116, 68, 80), 1.0f * s);
        const ImVec2 pic(a.x + 20.0f * s, y0 + 12.0f * s);
        const float big = 76.0f * s;
        dl->AddRectFilled(pic, ImVec2(pic.x + big, pic.y + big), ScreenLook::kSlot, 4.0f * s);
        drawItemPicture(dl, pic, ImVec2(pic.x + big, pic.y + big), r.makes);
        std::string title = invDisplayName(r.makes);
        if (r.count > 1) title += "  x" + std::to_string(r.count);
        sayText(dl, ImVec2(pic.x + big + 14.0f * s, pic.y + 2.0f * s), 20.0f * s, ScreenLook::kCream, title, true);
        ImFont* font = uiFont_ != nullptr ? uiFont_ : ImGui::GetFont();
        dl->AddText(font, 14.5f * s, ImVec2(pic.x + big + 14.0f * s, pic.y + 28.0f * s), ScreenLook::kDim, aboutItem(r.makes).c_str(), nullptr, b.x - pic.x - big - 36.0f * s);
        // What it takes.
        int most = 99;
        float x = a.x + 20.0f * s;
        const float ny = pic.y + big + 14.0f * s, nsize = 46.0f * s;
        for (const auto& [name, n] : r.needs) {
            const int have = playerInvCount(name);
            most = std::min(most, n > 0 ? have / n : 99);
            const ImVec2 p(x, ny);
            ImGui::SetCursorScreenPos(p);
            ImGui::PushID(name.c_str());
            ImGui::InvisibleButton("##need", ImVec2(nsize, nsize));
            if (ImGui::IsItemHovered()) itemTip(name, "");
            ImGui::PopID();
            const bool enough = have >= n * craftAmount_;
            dl->AddRectFilled(p, ImVec2(p.x + nsize, p.y + nsize), ScreenLook::kSlot, 4.0f * s);
            dl->AddRect(p, ImVec2(p.x + nsize, p.y + nsize), enough ? IM_COL32(120, 98, 64, 110) : IM_COL32(200, 96, 76, 190), 4.0f * s, 0, 1.0f * s);
            drawItemPicture(dl, p, ImVec2(p.x + nsize, p.y + nsize), name);
            sayText(dl, ImVec2(p.x + nsize + 7.0f * s, p.y + 5.0f * s), 14.0f * s, ScreenLook::kDim, invDisplayName(name));
            sayText(dl, ImVec2(p.x + nsize + 7.0f * s, p.y + 23.0f * s), 15.0f * s, enough ? ScreenLook::kGood : ScreenLook::kBad,
                std::to_string(have) + " of " + std::to_string(n * craftAmount_), true);
            const float label = std::max(ImGui::CalcTextSize(invDisplayName(name).c_str()).x, 60.0f * s);
            x += nsize + label + 18.0f * s;
        }
        // What it takes in the head and hands.
        if (const int trade = stats::find(r.skill); trade >= 0) {
            const bool able = sheet_.whole(trade) >= r.level;
            std::string text = std::string(stats::label(trade)) + " " + std::to_string(r.level) + "    +" + std::to_string(static_cast<int>(std::lround(r.xp))) + " practice";
            if (!r.burns.empty() && able) {
                text += "    " + std::to_string(static_cast<int>(std::lround(100.0f * burnRisk(r)))) + "% burnt";
            }
            sayText(dl, ImVec2(b.x - 22.0f * s, b.y - 80.0f * s), 14.5f * s, able ? ScreenLook::kGood : ScreenLook::kBad, text, true, 1.0f);
        }
        // Where, how many, and do it.
        const float by = b.y - 56.0f * s;
        const std::string& why = craftWhy_[static_cast<size_t>(craftPick_)];
        const bool placeMissing = why.rfind("stand by", 0) == 0;
        if (!r.station.empty()) {
            std::string station = r.station;
            for (char& c : station) c = c == '_' ? ' ' : c;
            sayText(dl, ImVec2(a.x + 22.0f * s, by - 24.0f * s), 14.5f * s, placeMissing ? ScreenLook::kBad : ScreenLook::kGood,
                (placeMissing ? "Needs a " : "At the ") + station + (placeMissing ? " close by" : ""));
        }
        const int limit = std::max(1, most);
        craftAmount_ = std::clamp(craftAmount_, 1, std::max(limit, 1));
        ImGui::SetCursorScreenPos(ImVec2(a.x + 20.0f * s, by));
        if (bigButton("-", ImVec2(36.0f * s, 38.0f * s), craftAmount_ > 1)) --craftAmount_;
        sayText(dl, ImVec2(a.x + 78.0f * s, by + 9.0f * s), 19.0f * s, ScreenLook::kCream, std::to_string(craftAmount_), true, 0.5f);
        ImGui::SetCursorScreenPos(ImVec2(a.x + 100.0f * s, by));
        if (bigButton("+", ImVec2(36.0f * s, 38.0f * s), craftAmount_ < limit)) ++craftAmount_;
        ImGui::SetCursorScreenPos(ImVec2(a.x + 152.0f * s, by));
        const ImVec2 wide(b.x - a.x - 172.0f * s, 38.0f * s);
        if (craftJob_.left > 0) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            if (bigButton("Stop", wide, true)) craftJob_.left = 0;
            dl->AddRectFilled(ImVec2(p.x + 2.0f * s, p.y + wide.y - 7.0f * s), ImVec2(p.x + 2.0f * s + (wide.x - 4.0f * s) * std::clamp(craftJob_.t, 0.0f, 1.0f), p.y + wide.y - 3.0f * s),
                ScreenLook::kGood, 2.0f * s);
            if (craftJob_.left > 1) sayText(dl, ImVec2(p.x + wide.x - 12.0f * s, p.y + 9.0f * s), 16.0f * s, ScreenLook::kCream, std::to_string(craftJob_.left) + " left", false, 1.0f);
        } else if (bigButton(r.skill == "cooking" ? "Cook" : r.skill == "smithing" ? "Forge" : "Make", wide, why.empty() && most >= craftAmount_)) {
            startCraft(r, craftAmount_);
            craftAmount_ = 1;
        }
    }

    void drawSkillPanel(const ImVec2& a, const ImVec2& b, float top, float s) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        std::string who = charCreationCharacter_;
        if (const CharacterCreationCharacter* c = charCreation_.findCharacter(charCreationCharacter_)) who = c->name;
        sayText(dl, ImVec2(a.x + 22.0f * s, top + 2.0f * s), 20.0f * s, ScreenLook::kCream, who, true);
        sayText(dl, ImVec2(b.x - 24.0f * s, top + 4.0f * s), 15.0f * s, ScreenLook::kDim, "total " + std::to_string(sheet_.total()), false, 1.0f);
        float y = top + 36.0f * s;
        const float room = b.y - y - 14.0f * s;
        const float row = std::min(room / (static_cast<float>(stats::kStats) + 1.3f), 48.0f * s);
        const auto heading = [&](const char* t) {
            sayText(dl, ImVec2(a.x + 22.0f * s, y), 14.0f * s, ScreenLook::kGold, t, true);
            y += row * 0.62f;
        };
        int tip = -1;
        for (int i = 0; i < stats::kStats; ++i) {
            if (i == 0) heading("The body");
            if (i == stats::kAttributes) heading("Trades");
            const int level = sheet_.whole(i);
            const float gift = sheet_.talent[static_cast<size_t>(i)];
            const ImVec2 p0(a.x + 18.0f * s, y - 3.0f * s), p1(b.x - 18.0f * s, y + row - 6.0f * s);
            if (ImGui::IsMouseHoveringRect(p0, p1)) {
                dl->AddRectFilled(p0, p1, IM_COL32(66, 54, 38, 120), 4.0f * s);
                tip = i;
            }
            sayText(dl, ImVec2(a.x + 24.0f * s, y), 16.0f * s, ScreenLook::kCream, stats::label(i), true);
            if (gift > 1.04f || gift < 0.96f) { // born to it, or not
                ImFont* font = uiFontBold_ != nullptr ? uiFontBold_ : ImGui::GetFont();
                const float w = font->CalcTextSizeA(16.0f * s, FLT_MAX, 0.0f, stats::label(i)).x;
                sayText(dl, ImVec2(a.x + 32.0f * s + w, y + 2.0f * s), 12.5f * s, gift > 1.0f ? ScreenLook::kGood : ScreenLook::kBad, gift > 1.0f ? "gifted" : "slow");
            }
            sayText(dl, ImVec2(b.x - 24.0f * s, y - 2.0f * s), 20.0f * s, level > 1 ? ScreenLook::kGold : ScreenLook::kDim, std::to_string(level), true, 1.0f);
            const float x0 = a.x + 24.0f * s, x1 = b.x - 62.0f * s, py = y + 20.0f * s;
            dl->AddRectFilled(ImVec2(x0, py), ImVec2(x1, py + 5.0f * s), IM_COL32(52, 45, 37, 255), 2.5f * s);
            const float fill = sheet_.progress(i);
            if (fill > 0.01f) dl->AddRectFilled(ImVec2(x0, py), ImVec2(x0 + (x1 - x0) * fill, py + 5.0f * s), IM_COL32(196, 154, 82, 255), 2.5f * s);
            y += row;
        }
        if (tip >= 0) {
            ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.09f, 0.075f, 0.06f, 0.98f));
            ImGui::BeginTooltip();
            ImGui::TextUnformatted(stats::effect(tip));
            if (sheet_.whole(tip) < stats::kMaxLevel) {
                ImGui::TextDisabled("%.0f%% of the way to %d", static_cast<double>(sheet_.progress(tip) * 100.0f), sheet_.whole(tip) + 1);
            }
            const std::string next = opensNext(tip);
            if (!next.empty()) ImGui::TextColored(ImVec4(0.80f, 0.67f, 0.42f, 1.0f), "%s", next.c_str());
            ImGui::EndTooltip();
            ImGui::PopStyleColor();
        }
    }

    // What the next levels of a trade open up.
    std::string opensNext(int stat) const {
        const int have = sheet_.whole(stat);
        std::vector<std::pair<int, std::string>> ahead;
        for (const survival::Recipe& r : rules().recipes) {
            if (stats::find(r.skill) == stat && r.level > have) ahead.emplace_back(r.level, "make " + invDisplayName(r.makes));
        }
        for (const survival::Item& i : rules().items) {
            if (stats::find(i.skill) == stat && i.level > have) ahead.emplace_back(i.level, "handle " + i.label);
        }
        for (const herd::Kind& k : gameProfile_.animals) {
            if (stat == stats::Taming && k.level > have) ahead.emplace_back(k.level, "tame " + k.label);
        }
        std::sort(ahead.begin(), ahead.end());
        std::string text;
        for (size_t i = 0; i < ahead.size() && i < 4; ++i) text += (i > 0 ? "\n" : "") + std::to_string(ahead[i].first) + "  " + ahead[i].second;
        return text;
    }

    void drawPlayerInventoryUI() {
        if (!playerInventoryOpen_) return;
        seedPlayerArmor();
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const ImVec2 o = vp->Pos, d = vp->Size;
        // Fits any window: the whole screen shrinks before anything is cut off.
        const float s = std::min(std::max(imguiUiScale_, 1.0f), std::min(d.x / 1180.0f, d.y / 690.0f));
        const float keep = imguiUiScale_;
        imguiUiScale_ = s;
        ImGui::SetNextWindowPos(o, ImGuiCond_Always);
        ImGui::SetNextWindowSize(d, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ImVec4(0.42f, 0.33f, 0.20f, 0.8f));
        ImGui::Begin("##pack", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::SetWindowFontScale(s / std::max(keep, 1.0f));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float side = std::clamp(d.x * 0.315f, 372.0f * s, 520.0f * s);
        const float margin = 22.0f * s, belt = 58.0f * s;
        const float bottom = o.y + d.y - margin - belt - 20.0f * s;
        const float topY = o.y + margin;
        // A shade at both sides so the character stands in the light.
        dl->AddRectFilledMultiColor(o, ImVec2(o.x + side + 120.0f * s, o.y + d.y), IM_COL32(8, 7, 6, 190), IM_COL32(8, 7, 6, 0), IM_COL32(8, 7, 6, 0), IM_COL32(8, 7, 6, 190));
        dl->AddRectFilledMultiColor(ImVec2(o.x + d.x - side - 120.0f * s, o.y), ImVec2(o.x + d.x, o.y + d.y), IM_COL32(8, 7, 6, 0), IM_COL32(8, 7, 6, 190), IM_COL32(8, 7, 6, 190), IM_COL32(8, 7, 6, 0));
        const ImVec2 la(o.x + margin, topY), lb(o.x + margin + side, bottom);
        const ImVec2 ra(o.x + d.x - margin - side, topY), rb(o.x + d.x - margin, bottom);
        drawBagPanel(la, lb, s);
        drawWornPanel(ImVec2(lb.x + 14.0f * s, topY + 40.0f * s), ImVec2(ra.x - 14.0f * s, bottom - 10.0f * s), s);
        panelBack(dl, ra, rb, s);
        float x = ra.x + 22.0f * s;
        static const char* const tabs[3] = {"Crafting", "Skills", "Knacks"};
        for (int t = 0; t < 3; ++t) {
            ImFont* font = uiFontTitle_ != nullptr ? uiFontTitle_ : ImGui::GetFont();
            const ImVec2 ts = font->CalcTextSizeA(27.0f * s, FLT_MAX, 0.0f, tabs[t]);
            ImGui::SetCursorScreenPos(ImVec2(x, ra.y + 12.0f * s));
            if (ImGui::InvisibleButton(tabs[t], ImVec2(ts.x, 34.0f * s))) packTab_ = t;
            const bool hover = ImGui::IsItemHovered();
            dl->AddText(font, 27.0f * s, ImVec2(x, ra.y + 14.0f * s), packTab_ == t ? ScreenLook::kGold : hover ? ScreenLook::kCream : ScreenLook::kDim, tabs[t]);
            if (packTab_ == t) dl->AddRectFilled(ImVec2(x, ra.y + 46.0f * s), ImVec2(x + ts.x, ra.y + 48.0f * s), ScreenLook::kGold);
            if (t == 2 && stats::pointsLeft(sheet_) > 0) dl->AddCircleFilled(ImVec2(x + ts.x + 7.0f * s, ra.y + 20.0f * s), 4.0f * s, ScreenLook::kGood, 12);
            x += ts.x + 24.0f * s;
        }
        if (packTab_ == 0) drawCraftPanel(ra, rb, ra.y + 58.0f * s, s);
        else if (packTab_ == 2) drawPerkPanel(ra, rb, ra.y + 60.0f * s, s);
        else drawSkillPanel(ra, rb, ra.y + 60.0f * s, s);
        const float gap = 6.0f * s, w = belt * 9.0f + gap * 8.0f;
        drawBeltSlots(dl, ImVec2(o.x + (d.x - w) * 0.5f, o.y + d.y - margin - belt), belt, gap, true);
        sayText(dl, ImVec2(o.x + d.x * 0.5f, topY + 6.0f * s), 14.0f * s, ScreenLook::kDim, "I or Esc closes.  Drag to turn, wheel to zoom.", false, 0.5f);
        ImGui::End();
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
        imguiUiScale_ = keep;
    }
