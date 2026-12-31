    // Included inside class App (main.cpp): windows in the middle of the game.
    //   - a box or a body beside the pack: take one, a stack or everything, put things in
    //   - going to sleep: how long, and the eyes that close
    //   - the tree of knacks (a page of the pack)
    //   - what E does with the thing in front

    void beginPlayWindow(const char* id, const ImVec2& size, float s, ImVec2& a, ImVec2& b) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::GetBackgroundDrawList()->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y), IM_COL32(8, 7, 6, 110));
        a = ImVec2(std::floor(vp->Pos.x + (vp->Size.x - size.x) * 0.5f), std::floor(vp->Pos.y + (vp->Size.y - size.y) * 0.46f));
        b = ImVec2(a.x + size.x, a.y + size.y);
        ImGui::SetNextWindowPos(a, ImGuiCond_Always);
        ImGui::SetNextWindowSize(size, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ImVec4(0.42f, 0.33f, 0.20f, 0.8f));
        ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
        panelBack(ImGui::GetWindowDrawList(), a, b, s);
    }
    static void endPlayWindow() {
        ImGui::End();
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
    }

    // A grid of stacks. Returns the stack that was clicked; how: 1 all of it, 2 a single one.
    std::string stackGrid(const char* id, const stash::Stacks& things, const ImVec2& a, const ImVec2& b, int empty, const char* hint, float s, int& how) {
        ImGui::SetCursorScreenPos(a);
        ImGui::BeginChild(id, ImVec2(b.x - a.x, b.y - a.y), 0, ImGuiWindowFlags_NoBackground);
        const float size = 60.0f * s, gap = 6.0f * s;
        const int columns = std::max(1, static_cast<int>((b.x - a.x - 8.0f * s + gap) / (size + gap)));
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const auto cell = [&](int i) { return ImVec2(origin.x + static_cast<float>(i % columns) * (size + gap), origin.y + static_cast<float>(i / columns) * (size + gap)); };
        std::string chosen;
        int shown = 0;
        for (const auto& [name, n] : things) {
            int act = 0;
            const bool clicked = itemSlot((std::string(id) + name).c_str(), cell(shown), size, name, n, false, hint, &act);
            if (act == 2) {
                chosen = name;
                how = 2;
            } else if (clicked) {
                chosen = name;
                how = 1;
            }
            ++shown;
        }
        const int places = std::max(empty, shown);
        for (int i = shown; i < places; ++i) {
            const ImVec2 p = cell(i);
            ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + size, p.y + size), IM_COL32(30, 26, 22, 120), 4.0f * s);
        }
        const int rows = (places + columns - 1) / columns;
        ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + static_cast<float>(std::max(rows, 1)) * (size + gap) - gap - 1.0f));
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        ImGui::EndChild();
        return chosen;
    }

    void takeFromBox(const std::string& name, int n) {
        const int got = stash::take(*openBox_, name, n);
        if (got <= 0) return;
        addPlayerInvItem(name, got);
        foleyAudioPlay(FoleyKind::PickUp, 0.35f, nullptr);
    }

    void drawBoxWindow() {
        if (openPile_ >= 0) openBox_ = openPile_ < static_cast<int>(piles_.size()) ? &piles_[static_cast<size_t>(openPile_)].box : nullptr;
        if (openBox_ == nullptr) {
            closePlayWindow();
            return;
        }
        const ImVec2 vp = ImGui::GetMainViewport()->Size;
        const float keep = imguiUiScale_;
        const float s = std::min(std::max(keep, 1.0f), std::min(vp.x / 900.0f, vp.y / 560.0f));
        imguiUiScale_ = s;
        ImVec2 a, b;
        beginPlayWindow("##box", ImVec2(820.0f * s, 470.0f * s), s, a, b);
        ImGui::SetWindowFontScale(s / std::max(keep, 1.0f));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float mid = a.x + 410.0f * s, top = a.y + 62.0f * s, low = b.y - 74.0f * s;
        ImFont* title = uiFontTitle_ != nullptr ? uiFontTitle_ : ImGui::GetFont();
        dl->AddText(title, 27.0f * s, ImVec2(a.x + 24.0f * s, a.y + 16.0f * s), ScreenLook::kGold, openBox_->label.c_str());
        dl->AddText(title, 27.0f * s, ImVec2(mid + 20.0f * s, a.y + 16.0f * s), ScreenLook::kDim, "Pack");
        dl->AddLine(ImVec2(mid, top - 6.0f * s), ImVec2(mid, low), IM_COL32(148, 116, 68, 80), s);
        int how = 0;
        const stash::Stacks inside = openBox_->things; // the grid must not change under its own feet
        const std::string out = stackGrid("##inside", inside, ImVec2(a.x + 22.0f * s, top), ImVec2(mid - 12.0f * s, low), std::min(openBox_->slots, 30),
            "Click takes the stack, right click takes one", s, how);
        if (inside.empty()) sayText(dl, ImVec2(a.x + 24.0f * s, low + 12.0f * s), 15.0f * s, ScreenLook::kDim, openTakesIn_ ? "Empty" : "Nothing left");
        if (!out.empty()) takeFromBox(out, how == 2 ? 1 : stash::count(inside, out));
        stash::Stacks mine;
        for (const PlayerInvItem& it : playerInv_) mine.emplace_back(it.name, it.count);
        how = 0;
        const std::string in = stackGrid("##mine", mine, ImVec2(mid + 18.0f * s, top), ImVec2(b.x - 14.0f * s, low), 30,
            openTakesIn_ ? "Click puts the stack in, right click puts one in" : "", s, how);
        if (!in.empty() && openTakesIn_) {
            const int n = how == 2 ? 1 : playerInvCount(in);
            if (!stash::put(*openBox_, in, n)) showPickupNotice("No room in it");
            else {
                for (int i = 0; i < n; ++i) takePlayerInvItem(in);
                if (in == heldItem_ && playerInvCount(in) <= 0) {
                    heldItem_.clear();
                    renderSettings_.breakTool = "hands";
                    meshlet_.setPlayerSwordEquipped(false);
                }
                foleyAudioPlay(FoleyKind::ClothRoll, 0.3f, nullptr);
            }
            characterChanged_ = true;
        }
        const float by = b.y - 56.0f * s;
        ImGui::SetCursorScreenPos(ImVec2(b.x - 306.0f * s, by));
        if (bigButton("Take all  (R)", ImVec2(150.0f * s, 38.0f * s), !openBox_->things.empty()) ||
            (ImGui::IsKeyPressed(ImGuiKey_R, false) && !openBox_->things.empty())) {
            for (const auto& [name, n] : stash::Stacks(openBox_->things)) takeFromBox(name, n);
            if (!openTakesIn_) boxDone_ = true;
        }
        ImGui::SetCursorScreenPos(ImVec2(b.x - 146.0f * s, by));
        if (bigButton("Close  (E)", ImVec2(124.0f * s, 38.0f * s), true)) boxDone_ = true;
        endPlayWindow();
        imguiUiScale_ = keep;
        if (boxDone_) {
            boxDone_ = false;
            closePlayWindow();
        }
    }
    bool boxDone_ = false;

    static std::string clockText(float hour) {
        hour = std::fmod(hour + 48.0f, 24.0f);
        char text[16];
        std::snprintf(text, sizeof(text), "%02d:%02d", static_cast<int>(hour), static_cast<int>(hour * 60.0f) % 60);
        return text;
    }

    void drawSleepWindow() {
        const float s = std::max(imguiUiScale_, 1.0f);
        ImVec2 a, b;
        beginPlayWindow("##sleep", ImVec2(470.0f * s, 262.0f * s), s, a, b);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float now = renderSettings_.weather.timeOfDay;
        const float centre = (a.x + b.x) * 0.5f;
        if (uiFontTitle_ != nullptr) dl->AddText(uiFontTitle_, 27.0f * s, ImVec2(a.x + 24.0f * s, a.y + 16.0f * s), ScreenLook::kGold, "Sleep");
        sayText(dl, ImVec2(centre, a.y + 62.0f * s), 30.0f * s, ScreenLook::kCream, std::to_string(sleepHours_) + (sleepHours_ == 1 ? " hour" : " hours"), true, 0.5f);
        sayText(dl, ImVec2(centre, a.y + 100.0f * s), 16.0f * s, ScreenLook::kDim, "from " + clockText(now) + " to " + clockText(now + static_cast<float>(sleepHours_)), false, 0.5f);
        // The slider: twelve notches, click or drag.
        const ImVec2 l(a.x + 40.0f * s, a.y + 146.0f * s), r(b.x - 40.0f * s, a.y + 146.0f * s);
        ImGui::SetCursorScreenPos(ImVec2(l.x - 12.0f * s, l.y - 16.0f * s));
        ImGui::InvisibleButton("##hours", ImVec2(r.x - l.x + 24.0f * s, 32.0f * s));
        if (ImGui::IsItemActive()) sleepHours_ = 1 + static_cast<int>(std::lround(std::clamp((ImGui::GetMousePos().x - l.x) / (r.x - l.x), 0.0f, 1.0f) * 11.0f));
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_A)) --sleepHours_;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_D)) ++sleepHours_;
        sleepHours_ = std::clamp(sleepHours_, 1, 12);
        const float x = l.x + (r.x - l.x) * static_cast<float>(sleepHours_ - 1) / 11.0f;
        dl->AddRectFilled(ImVec2(l.x, l.y - 3.0f * s), ImVec2(r.x, l.y + 3.0f * s), IM_COL32(52, 45, 37, 255), 3.0f * s);
        dl->AddRectFilled(ImVec2(l.x, l.y - 3.0f * s), ImVec2(x, l.y + 3.0f * s), IM_COL32(196, 154, 82, 255), 3.0f * s);
        for (int i = 0; i < 12; ++i) dl->AddCircleFilled(ImVec2(l.x + (r.x - l.x) * static_cast<float>(i) / 11.0f, l.y), 2.4f * s, IM_COL32(110, 90, 60, 255), 8);
        dl->AddCircleFilled(ImVec2(x, l.y), 10.0f * s, ScreenLook::kGold, 20);
        dl->AddCircle(ImVec2(x, l.y), 10.0f * s, IM_COL32(60, 44, 20, 255), 20, 1.5f * s);
        const float by = b.y - 58.0f * s;
        bool sleep = false, leave = false;
        ImGui::SetCursorScreenPos(ImVec2(a.x + 24.0f * s, by));
        const float to = std::fmod(7.0f - now + 48.0f, 24.0f); // nobody sleeps through a whole day
        if (bigButton("Until morning", ImVec2(140.0f * s, 38.0f * s), to < 12.5f)) {
            sleepHours_ = std::clamp(static_cast<int>(std::lround(to)), 1, 12);
        }
        ImGui::SetCursorScreenPos(ImVec2(b.x - 244.0f * s, by));
        leave = bigButton("Not now", ImVec2(100.0f * s, 38.0f * s), true);
        ImGui::SetCursorScreenPos(ImVec2(b.x - 134.0f * s, by));
        sleep = bigButton("Sleep", ImVec2(110.0f * s, 38.0f * s), true) || ImGui::IsKeyPressed(ImGuiKey_Enter, false);
        endPlayWindow();
        if (sleep) goToSleep(sleepHours_);
        else if (leave) closePlayWindow();
    }

    // The lids: two soft edges that meet in the middle.
    void drawLids() {
        const float shut = lids();
        if (shut <= 0.001f) return;
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        const ImVec2 vp = ImGui::GetMainViewport()->Size;
        const float s = std::max(imguiUiScale_, 1.0f);
        const float reach = vp.y * 0.52f * shut, soft = vp.y * 0.16f;
        const ImU32 on = IM_COL32(5, 4, 4, 255), off = IM_COL32(5, 4, 4, 0);
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(vp.x, reach), on);
        dl->AddRectFilled(ImVec2(0, vp.y - reach), vp, on);
        if (shut < 0.98f) {
            dl->AddRectFilledMultiColor(ImVec2(0, std::floor(reach) - 1.0f), ImVec2(vp.x, reach + soft), on, on, off, off);
            dl->AddRectFilledMultiColor(ImVec2(0, vp.y - reach - soft), ImVec2(vp.x, std::ceil(vp.y - reach) + 1.0f), off, off, on, on);
        }
        dl->AddRectFilled(ImVec2(0, 0), vp, IM_COL32(5, 4, 4, static_cast<int>(150.0f * shut)));
        const float t = sleep_.t - kLieDown;
        if (t > 0.15f && t < sleep_.dark) {
            const float a = std::clamp(std::min((t - 0.15f) / 0.4f, (sleep_.dark - t) / 0.4f), 0.0f, 1.0f);
            sayText(dl, ImVec2(vp.x * 0.5f, vp.y * 0.5f - 20.0f * s), 34.0f * s, IM_COL32(214, 190, 146, static_cast<int>(220.0f * a)),
                clockText(renderSettings_.weather.timeOfDay), true, 0.5f);
        }
    }

    void drawThingHint() {
        if (playFrozen() || playerInventoryOpen_ || talkTo_ >= 0 || !placingItem_.empty() || personInReach() != nullptr) return;
        for (const Pile& pile : piles_) { // seen from a little way off
            const float d = glm::distance(pile.at, walkFootPos_);
            ImVec2 q;
            if (d > 10.0f || d < 1.9f || !overHead(pile.at + glm::vec3(0.0f, 0.35f, 0.0f), q)) continue;
            ImDrawList* back = ImGui::GetBackgroundDrawList();
            const float k = std::max(imguiUiScale_, 1.0f);
            sayText(back, ImVec2(q.x + k, q.y + k), 14.0f * k, IM_COL32(0, 0, 0, 190), pile.box.label, false, 0.5f);
            sayText(back, q, 14.0f * k, ScreenLook::kGold, pile.box.label, false, 0.5f);
        }
        glm::vec3 at(0.0f);
        const std::string hint = thingHint(at);
        ImVec2 p;
        if (hint.empty() || !overHead(at, p)) return;
        const float s = std::max(imguiUiScale_, 1.0f);
        const ImVec2 vp = ImGui::GetMainViewport()->Size;
        p.x = std::clamp(p.x, 140.0f * s, vp.x - 140.0f * s);
        p.y = std::clamp(p.y, 40.0f * s, vp.y - 120.0f * s);
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        sayText(dl, ImVec2(p.x + s, p.y + s), 16.0f * s, IM_COL32(0, 0, 0, 210), hint, true, 0.5f);
        sayText(dl, p, 16.0f * s, ScreenLook::kCream, hint, true, 0.5f);
    }

    void drawPlayWindows() {
        drawThingHint();
        if (playWindow_ == PlayWindow::Box) drawBoxWindow();
        else if (playWindow_ == PlayWindow::Sleep) drawSleepWindow();
        drawLids();
    }

    // ------------------------------------------------------------ the tree
    std::string perkPick_;
    void drawPerkPanel(const ImVec2& a, const ImVec2& b, float top, float s) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const std::vector<stats::Perk>& tree = gameProfile_.perks;
        const int points = stats::pointsLeft(sheet_);
        sayText(dl, ImVec2(a.x + 22.0f * s, top + 2.0f * s), 17.0f * s, points > 0 ? ScreenLook::kGood : ScreenLook::kDim,
            points == 1 ? "1 point to spend" : std::to_string(points) + " points to spend", true);
        sayText(dl, ImVec2(b.x - 22.0f * s, top + 4.0f * s), 13.5f * s, ScreenLook::kDim, "a point for every fifth level", false, 1.0f);
        static const char* const branches[5] = {"body", "arms", "woods", "stone", "land"};
        static const char* const titles[5] = {"Body", "Arms", "Wood", "Stone", "Land"};
        const float detail = 118.0f * s;
        const float gridTop = top + 54.0f * s, gridLow = b.y - detail - 10.0f * s;
        const float column = (b.x - a.x - 32.0f * s) / 5.0f;
        int tallest = 1;
        std::array<std::vector<const stats::Perk*>, 5> in;
        for (int c = 0; c < 5; ++c) {
            for (const stats::Perk& p : tree) {
                if (p.branch == branches[c]) in[static_cast<size_t>(c)].push_back(&p);
            }
            std::stable_sort(in[static_cast<size_t>(c)].begin(), in[static_cast<size_t>(c)].end(), [](const stats::Perk* x, const stats::Perk* y) { return x->level < y->level; });
            tallest = std::max(tallest, static_cast<int>(in[static_cast<size_t>(c)].size()));
        }
        const float step = std::min((gridLow - gridTop) / static_cast<float>(tallest), 92.0f * s);
        const float size = std::min(step * 0.60f, 46.0f * s);
        // Each chain keeps to its own side of the column, so its line runs clear of the others.
        std::unordered_map<std::string, float> side;
        for (const auto& list : in) {
            int roots = 0;
            for (const stats::Perk* p : list) {
                const auto from = p->needs.empty() ? side.end() : side.find(p->needs.front());
                side[p->id] = from != side.end() ? from->second : (roots++ % 2 == 0 ? -1.0f : 1.0f);
            }
        }
        const auto spot = [&](int c, int row) {
            const float lean = 0.20f * column * side[in[static_cast<size_t>(c)][static_cast<size_t>(row)]->id];
            return ImVec2(a.x + 16.0f * s + column * (static_cast<float>(c) + 0.5f) + lean, gridLow - step * (static_cast<float>(row) + 0.5f));
        };
        const auto where = [&](const std::string& id, ImVec2& out) {
            for (int c = 0; c < 5; ++c) {
                for (size_t r = 0; r < in[static_cast<size_t>(c)].size(); ++r) {
                    if (in[static_cast<size_t>(c)][r]->id != id) continue;
                    out = spot(c, static_cast<int>(r));
                    return true;
                }
            }
            return false;
        };
        for (const stats::Perk& p : tree) { // branches first, leaves on top
            ImVec2 to, from;
            if (!where(p.id, to)) continue;
            for (const std::string& n : p.needs) {
                if (where(n, from)) dl->AddLine(from, to, sheet_.perks.count(n) != 0u ? IM_COL32(196, 154, 82, 230) : IM_COL32(92, 78, 58, 200), 3.0f * s);
            }
        }
        for (int c = 0; c < 5; ++c) {
            sayText(dl, ImVec2(a.x + 16.0f * s + column * (static_cast<float>(c) + 0.5f), top + 30.0f * s), 14.5f * s, ScreenLook::kGold, titles[c], true, 0.5f);
            for (size_t r = 0; r < in[static_cast<size_t>(c)].size(); ++r) {
                const stats::Perk& p = *in[static_cast<size_t>(c)][r];
                const ImVec2 m = spot(c, static_cast<int>(r));
                const bool known = sheet_.perks.count(p.id) != 0u;
                const std::string why = stats::whyNotLearn(sheet_, tree, p);
                ImGui::SetCursorScreenPos(ImVec2(m.x - size * 0.5f, m.y - size * 0.5f));
                ImGui::PushID(p.id.c_str());
                if (ImGui::InvisibleButton("##perk", ImVec2(size, size))) perkPick_ = p.id;
                const bool hover = ImGui::IsItemHovered();
                ImGui::PopID();
                const ImU32 fill = known ? IM_COL32(150, 112, 52, 255) : why.empty() ? IM_COL32(70, 82, 48, 255) : hover ? ScreenLook::kSlotHover : ScreenLook::kSlot;
                const float h = size * 0.5f;
                dl->AddQuadFilled(ImVec2(m.x, m.y - h), ImVec2(m.x + h, m.y), ImVec2(m.x, m.y + h), ImVec2(m.x - h, m.y), fill);
                dl->AddQuad(ImVec2(m.x, m.y - h), ImVec2(m.x + h, m.y), ImVec2(m.x, m.y + h), ImVec2(m.x - h, m.y),
                    perkPick_ == p.id ? ScreenLook::kCream : known ? ScreenLook::kGold : IM_COL32(130, 106, 70, 180), (perkPick_ == p.id ? 2.2f : 1.3f) * s);
                sayText(dl, ImVec2(m.x, m.y - 9.0f * s), 15.0f * s, known || why.empty() ? ScreenLook::kCream : ScreenLook::kDim, std::to_string(p.level), true, 0.5f);
                ImFont* small = uiFont_ != nullptr ? uiFont_ : ImGui::GetFont();
                const float lw = small->CalcTextSizeA(12.0f * s, FLT_MAX, 0.0f, p.label.c_str()).x;
                const float lx = a.x + 16.0f * s + column * (static_cast<float>(c) + 0.5f); // the words stay in the middle
                dl->AddRectFilled(ImVec2(lx - lw * 0.5f - 3.0f * s, m.y + h + 1.0f * s), ImVec2(lx + lw * 0.5f + 3.0f * s, m.y + h + 15.0f * s), IM_COL32(24, 20, 17, 235), 3.0f * s);
                sayText(dl, ImVec2(lx, m.y + h + 1.0f * s), 12.0f * s, known ? ScreenLook::kCream : ScreenLook::kDim, p.label, false, 0.5f);
            }
        }
        const float y0 = b.y - detail;
        dl->AddLine(ImVec2(a.x + 18.0f * s, y0), ImVec2(b.x - 18.0f * s, y0), IM_COL32(148, 116, 68, 80), s);
        const auto it = std::find_if(tree.begin(), tree.end(), [&](const stats::Perk& p) { return p.id == perkPick_; });
        if (it == tree.end()) {
            sayText(dl, ImVec2(a.x + 22.0f * s, y0 + 18.0f * s), 14.5f * s, ScreenLook::kDim, "Choose one to see what it does.");
            return;
        }
        const std::string why = stats::whyNotLearn(sheet_, tree, *it);
        sayText(dl, ImVec2(a.x + 22.0f * s, y0 + 10.0f * s), 19.0f * s, ScreenLook::kCream, it->label, true);
        ImFont* font = uiFont_ != nullptr ? uiFont_ : ImGui::GetFont();
        dl->AddText(font, 14.5f * s, ImVec2(a.x + 22.0f * s, y0 + 36.0f * s), ScreenLook::kDim, it->about.c_str(), nullptr, b.x - a.x - 170.0f * s);
        if (it->stat >= 0) {
            sayText(dl, ImVec2(a.x + 22.0f * s, b.y - 32.0f * s), 14.0f * s, sheet_.whole(it->stat) >= it->level ? ScreenLook::kGood : ScreenLook::kBad,
                std::string(stats::label(it->stat)) + " " + std::to_string(it->level));
        }
        ImGui::SetCursorScreenPos(ImVec2(b.x - 132.0f * s, y0 + 40.0f * s));
        if (bigButton(why == "known" ? "Known" : "Learn", ImVec2(110.0f * s, 38.0f * s), why.empty())) {
            sheet_.perks.insert(it->id);
            characterChanged_ = true;
            foleyAudioPlay(FoleyKind::LevelUp, 0.5f, nullptr);
            std::printf("[stats] learned %s\n", it->id.c_str());
        } else if (!why.empty() && why != "known") {
            sayText(dl, ImVec2(b.x - 22.0f * s, y0 + 84.0f * s), 13.0f * s, ScreenLook::kBad, why, false, 1.0f);
        }
    }
