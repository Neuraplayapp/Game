    // Included inside class App (main.cpp): the player as one person in every world.
    //   - the character file: looks, gear, bag, belt and skills, shared by all worlds
    //   - attributes and skills in use
    //   - where the player stands: spawn check, edge of the map, falling out
    //   - what E does, with the hand reaching out before anything happens

    motion::Player motion_;
    stats::Sheet sheet_;
    std::array<std::string, 9> belt_{};
    bool characterLoaded_ = false;
    bool characterChanged_ = false;
    bool worldEntered_ = false;      // false right after a world was built
    glm::vec3 safeFoot_{0.0f};
    bool safeFootValid_ = false;
    float safeClock_ = 0.0f;
    float edgeNoticeClock_ = 0.0f;
    float fallSpeed_ = 0.0f;
    bool stoodOnGround_ = true;
    glm::vec3 beforeFoot_{0.0f};

    // ------------------------------------------------------------ character file
    bool characterFileOn() const {
        return renderSettings_.characterFile > 1 || (renderSettings_.characterFile == 1 && maxFrames_ == 0);
    }

    static const char* characterPath() { return "saves/character.txt"; }

    void saveCharacter() {
        if (!characterFileOn() || !characterLoaded_) return;
        const bool seeded = survivalSeeded_ && playerInvSeeded_; // chosen in the menu, never played yet
        std::error_code ec;
        std::filesystem::create_directories("saves", ec);
        const std::string path = characterPath();
        {
            std::ofstream out(path + ".tmp", std::ios::trunc);
            if (!out) return;
            out << "model " << renderSettings_.playerModel << '\n';
            out << "character " << charCreationCharacter_ << '\n';
            out << "paint " << charCreationPaint_ << '\n';
            out << "weapon " << charCreationWeapon_ << '\n';
            if (seeded) out << "played 1\n";
            for (const PlayerInvItem& it : playerInv_) out << "item " << it.name << ' ' << it.count << '\n';
            for (int k = 0; k < kArmorSlotCount; ++k) {
                if (!playerArmorSlots_[k].empty()) out << "worn " << k << ' ' << playerArmorSlots_[k] << '\n';
                else if (playerArmorSlotTouched_[k]) out << "bare " << k << '\n'; // taken off on purpose
            }
            for (size_t k = 0; k < belt_.size(); ++k) {
                if (!belt_[k].empty()) out << "belt " << k << ' ' << belt_[k] << '\n';
            }
            if (!heldItem_.empty()) out << "held " << heldItem_ << '\n';
            if (shieldOn_) out << "shield " << shieldItem_ << '\n';
            if (bucketFull_ > 0) out << "bucket " << bucketFull_ << '\n';
            stats::write(out, sheet_);
            if (!out) return;
        }
        std::filesystem::rename(path + ".tmp", path, ec); // never leaves half a file
        if (ec) std::printf("[character] %s: %s\n", path.c_str(), ec.message().c_str());
        characterChanged_ = false;
    }

    // Before the first world is built, so the right body stands in it from the start.
    void loadCharacter() {
        if (characterLoaded_) return;
        characterLoaded_ = true;
        // The body set in the configuration decides who this is until the player chooses.
        for (const CharacterCreationCharacter& c : charCreation_.characters) {
            const CharacterCreationCategory* body = c.findCategory("body");
            if (body == nullptr) continue;
            for (const CharacterCreationOption& o : body->options) {
                if (o.asset == renderSettings_.playerModel) charCreationCharacter_ = c.id;
            }
        }
        sheet_ = stats::presetFor(gameProfile_.characterStats, charCreationCharacter_);
        if (!characterFileOn()) return;
        std::string path = characterPath();
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            // Worlds used to keep a bag each: take over the one played last.
            path.clear();
            std::filesystem::file_time_type newest{};
            for (const auto& e : std::filesystem::directory_iterator("saves", ec)) {
                const std::string name = e.path().filename().string();
                if (name.size() < 11u || name.compare(name.size() - 11u, 11u, ".player.txt") != 0) continue;
                const auto when = e.last_write_time(ec);
                if (path.empty() || when > newest) {
                    newest = when;
                    path = e.path().string();
                }
            }
            if (path.empty()) return;
        }
        std::ifstream in(path);
        if (!in) return;
        std::string line;
        bool sheet = false;
        bool played = path != characterPath(); // the old per-world files were only written in play
        std::string model;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (stats::readLine(line, sheet_)) {
                sheet = true;
                continue;
            }
            const size_t space = line.find(' ');
            if (space == std::string::npos) continue;
            const std::string kind = line.substr(0, space);
            const std::string rest = line.substr(space + 1u);
            std::istringstream row(rest);
            std::string name;
            int n = 0;
            if (kind == "played") played = true;
            else if (kind == "model") model = rest;
            else if (kind == "character") charCreationCharacter_ = rest;
            else if (kind == "paint") {
                charCreationPaint_ = rest;
                charCreationPaintTouched_ = true;
            } else if (kind == "weapon") charCreationWeapon_ = rest;
            else if (kind == "item") {
                if (row >> name >> n) addPlayerInvItem(name, std::clamp(n, 0, 9999));
            } else if (kind == "worn") {
                if (row >> n >> name && n >= 0 && n < kArmorSlotCount) {
                    playerArmorSlots_[n] = name;
                    playerArmorSlotTouched_[n] = true;
                }
            } else if (kind == "bare") {
                if (row >> n && n >= 0 && n < kArmorSlotCount) playerArmorSlotTouched_[n] = true;
            } else if (kind == "belt") {
                if (row >> n >> name && n >= 0 && n < static_cast<int>(belt_.size())) belt_[static_cast<size_t>(n)] = name;
            } else if (kind == "held") heldItem_ = rest;
            else if (kind == "shield") {
                shieldOn_ = true;
                if (rest != "1") shieldItem_ = rest;
            }
            else if (kind == "bucket" && row >> n) bucketFull_ = std::clamp(n, 0, 5);
        }
        sheet_.talent = stats::presetFor(gameProfile_.characterStats, charCreationCharacter_).talent;
        (void)sheet;
        if (!model.empty()) renderSettings_.playerModel = model;
        survivalSeeded_ = played;  // no starting kit on top
        playerInvSeeded_ = played;
        characterChanged_ = false;
        std::printf("[character] %s (%s) from %s: %zu kinds of things, %d worn\n", charCreationCharacter_.c_str(),
            renderSettings_.playerModel.c_str(), path.c_str(), playerInv_.size(), equippedArmorCount());
    }

    // Another body from the character page: its own strength, what was learned stays.
    void characterChosen(const std::string& id) {
        const stats::Sheet fresh = stats::presetFor(gameProfile_.characterStats, id);
        for (int i = 0; i < stats::kStats; ++i) {
            const size_t k = static_cast<size_t>(i);
            sheet_.talent[k] = fresh.talent[k]; // what was learned stays, how fast one learns is the body's
        }
        characterChanged_ = true;
    }

    // The world was rebuilt: everything that pointed into the old one is gone.
    void forgetWorld() {
        l8Doors_.clear();
        l8Ladders_.clear();
        playerDrops_.clear();
        carriedBody_ = -1;
        carriedBodyId_ = 0;
        combat::stopCarry(playerCarry_);
        for (survival::Plot& p : farm_.plots) {
            p.body = 0;
            p.stage = -1;
        }
        if (mounted_) {
            mounted_ = false;
            meshlet_.setPlayerMounted(false);
            meshlet_.setPlayerPoseLock(false);
        }
        l8Climb_.active = false;
        meshlet_.setPlayerClimbing(false);
        motion_.reset();
        viewmodelSwingActive_ = false;
        npcStewardReset();
        forgetThings();
        survivalScene_ = "?"; // what is kept about this world is read from its file
        safeFootValid_ = false;
        worldEntered_ = false;
    }

    // First step into a freshly built world: the same person, on their feet.
    void enterWorld() {
        worldEntered_ = true;
        raiseBuilt();
        if (!heldItem_.empty()) holdItem(heldItem_, true);
        meshlet_.setPlayerShieldItem(shieldItem_);
        renderSettings_.armorEquipped = !renderSettings_.armorEquipped; // tell the renderer again
        syncPlayerArmorHands();
        standSomewhereSensible();
    }

    // ------------------------------------------------------------ skills
    void practise(int stat, float amount) {
        const int level = stats::practise(sheet_, stat, amount);
        characterChanged_ = true;
        if (level <= 0) return;
        showPickupNotice(std::string(stats::label(stat)) + "  " + std::to_string(level) + (level % stats::kLevelsPerPoint == 0 ? "   a new knack awaits" : ""));
        foleyAudioPlay(FoleyKind::LevelUp, 0.35f, nullptr);
        std::printf("[stats] %s is now %d\n", stats::key(stat), level);
    }

    int toolSkill() const {
        const std::string& t = renderSettings_.breakTool;
        if (t == "axe") return stats::Woodcutting;
        return t == "hands" || t == "stick" || t == "bucket" ? -1 : static_cast<int>(stats::Mining);
    }

    void tireFromSwing() {
        if (renderSettings_.playerMode != "walk") return;
        playerCombat_.stamina = std::max(0.0f, playerCombat_.stamina - stats::staminaCost(sheet_, renderSettings_.breakTool) * (1.0f - knack("stamina")));
    }

    void practiseBlow(int brokenMaterial) {
        practise(stats::Strength, renderSettings_.breakTool == "sledgehammer" ? 1.0f : 0.5f);
        practise(stats::Endurance, 0.35f);
        if (brokenMaterial < 0) return;
        const BreakMaterial m = static_cast<BreakMaterial>(brokenMaterial);
        const bool wood = m == BreakMaterial::TimberBeam || m == BreakMaterial::PlankDoor || m == BreakMaterial::Foliage;
        practise(wood ? stats::Woodcutting : stats::Mining, 1.0f);
    }

    // ------------------------------------------------------------ standing in the world
    float eyeHeight() const {
        const float tall = meshlet_.playerModelHeight();
        return tall > 0.5f ? std::clamp(tall * 0.93f, 1.25f, 1.72f) : 1.62f;
    }

    bool insideWorld(const glm::vec3& p, float margin) const {
        const SdfWorld& w = meshlet_.sandboxWorld();
        return p.x > w.boundsMin().x + margin && p.x < w.boundsMax().x - margin &&
            p.z > w.boundsMin().z + margin && p.z < w.boundsMax().z - margin;
    }

    // Room for a person at x/z near height y? Moves p.y onto the ground there.
    bool roomToStand(glm::vec3& p) const {
        if (!insideWorld(p, 1.5f)) return false;
        const glm::vec3 down(0.0f, -1.0f, 0.0f);
        const glm::vec3 up(0.0f, 1.0f, 0.0f);
        const float ground = meshlet_.sandboxTerrainHeightAt(p.x, p.z);
        glm::vec3 hit(0.0f);
        glm::vec3 normal(0.0f, 1.0f, 0.0f);
        float y = ground;
        if (meshlet_.sandboxRaycastSolid(glm::vec3(p.x, p.y + 1.0f, p.z), down, 40.0f, hit, normal) && hit.y > ground - 0.25f) y = hit.y;
        else normal = up;
        if (normal.y < 0.6f) return false;
        if (gWaterEnabled && y < gWaterLevel - 0.35f) return false;
        const glm::vec3 foot(p.x, y, p.z);
        glm::vec3 h2(0.0f), n2(0.0f);
        if (meshlet_.sandboxRaycastSolid(foot + up * 0.25f, up, 1.7f, h2, n2)) return false;
        for (int i = 0; i < 8; ++i) {
            const float a = 0.785398f * static_cast<float>(i);
            const glm::vec3 d(std::cos(a), 0.0f, std::sin(a));
            for (float e : {0.45f, 1.2f}) {
                if (meshlet_.sandboxRaycastSolid(foot + up * e, d, 0.45f, h2, n2)) return false;
                // From outside in as well: a ray that starts inside a solid sees nothing.
                if (meshlet_.sandboxRaycastSolid(foot + up * e + d * 0.45f, -d, 0.45f, h2, n2)) return false;
            }
        }
        p.y = y;
        return true;
    }

    float clearWay(const glm::vec3& foot, float yaw) const {
        glm::vec3 hit(0.0f), normal(0.0f);
        const glm::vec3 eye = foot + glm::vec3(0.0f, 1.3f, 0.0f);
        const glm::vec3 d(std::sin(yaw), 0.0f, -std::cos(yaw));
        return meshlet_.sandboxRaycastSolid(eye, d, 25.0f, hit, normal) ? glm::distance(eye, hit) : 25.0f;
    }

    // The scene says where the player starts. When that spot is inside something, under the
    // ground, in the air or in deep water, the nearest good one is used instead.
    void standSomewhereSensible() {
        const glm::vec3 wanted = walkFootPos_;
        glm::vec3 best = wanted;
        bool found = roomToStand(best);
        for (int ring = 1; ring <= 30 && !found; ++ring) {
            const float r = 0.6f * static_cast<float>(ring);
            for (int i = 0; i < 16 && !found; ++i) {
                const float a = 0.392699f * static_cast<float>(i) + 0.2f * static_cast<float>(ring);
                best = wanted + glm::vec3(std::cos(a) * r, 0.0f, std::sin(a) * r);
                found = roomToStand(best);
                if (!found) { // the wanted height may be far off, for a camera saved high up
                    best.y = meshlet_.sandboxTerrainHeightAt(best.x, best.z);
                    found = roomToStand(best);
                }
            }
        }
        if (!found) {
            best = wanted;
            best.y = meshlet_.sandboxTerrainHeightAt(wanted.x, wanted.z) + 0.05f;
        }
        if (clearWay(best, flyYaw_) < 2.5f) { // not nose to a wall
            float bestScore = -1.0f;
            const float start = flyYaw_;
            for (int i = 0; i < 16; ++i) {
                const float yaw = start + 0.392699f * static_cast<float>(i);
                const float score = std::min(clearWay(best, yaw), 12.0f) - 0.4f * static_cast<float>(std::min(i, 16 - i));
                if (score > bestScore) {
                    bestScore = score;
                    flyYaw_ = yaw;
                }
            }
        }
        flyPitch_ = std::clamp(flyPitch_, -0.35f, 0.35f);
        walkFootPos_ = best;
        playerYaw_ = 3.14159265f - flyYaw_;
        flyPos_ = walkFootPos_ + glm::vec3(0.0f, eyeHeight(), 0.0f);
        playerSpawnFoot_ = walkFootPos_;
        playerSpawnValid_ = true;
        safeFoot_ = walkFootPos_;
        safeFootValid_ = true;
        walkResetPending_ = true;
        const float moved = glm::distance(best, wanted);
        std::printf("[spawn] at (%.2f %.2f %.2f) yaw %.0f%s\n", static_cast<double>(best.x), static_cast<double>(best.y),
            static_cast<double>(best.z), static_cast<double>(glm::degrees(flyYaw_)),
            !found ? " (no free spot nearby)" : moved > 0.3f ? " (moved to a free spot)" : "");
    }

    // The map ends where its ground ends; the hills beyond are scenery without a floor.
    glm::vec3 keepOnMap(const glm::vec3& foot, glm::vec3 v) {
        const SdfWorld& w = meshlet_.sandboxWorld();
        const float m = 1.6f;
        const glm::vec3 was = v;
        if ((foot.x < w.boundsMin().x + m && v.x < 0.0f) || (foot.x > w.boundsMax().x - m && v.x > 0.0f)) v.x = 0.0f;
        if ((foot.z < w.boundsMin().z + m && v.z < 0.0f) || (foot.z > w.boundsMax().z - m && v.z > 0.0f)) v.z = 0.0f;
        if (v != was && edgeNoticeClock_ <= 0.0f) {
            edgeNoticeClock_ = 6.0f;
            showPickupNotice("The way ends here");
        }
        return v;
    }

    // Remembers the last good footing and goes back to it when the player falls out of the world.
    void watchFooting(float dt) {
        edgeNoticeClock_ = std::max(0.0f, edgeNoticeClock_ - dt);
        const SdfWorld& w = meshlet_.sandboxWorld();
        const float ground = meshlet_.sandboxTerrainHeightAt(walkFootPos_.x, walkFootPos_.z);
        const bool out = !insideWorld(walkFootPos_, -0.5f) || walkFootPos_.y < w.boundsMin().y + 0.5f ||
            walkFootPos_.y < ground - 2.5f;
        if (out && safeFootValid_ && std::isfinite(safeFoot_.y)) {
            std::printf("[spawn] fell out of the world at (%.1f %.1f %.1f): back to (%.1f %.1f %.1f)\n",
                static_cast<double>(walkFootPos_.x), static_cast<double>(walkFootPos_.y), static_cast<double>(walkFootPos_.z),
                static_cast<double>(safeFoot_.x), static_cast<double>(safeFoot_.y), static_cast<double>(safeFoot_.z));
            walkFootPos_ = safeFoot_ + glm::vec3(0.0f, 0.1f, 0.0f);
            walkResetPending_ = true;
            return;
        }
        safeClock_ += dt;
        if (safeClock_ > 0.7f && playerGrounded_ && !out && insideWorld(walkFootPos_, 1.0f)) {
            safeClock_ = 0.0f;
            safeFoot_ = walkFootPos_;
            safeFootValid_ = true;
        }
    }

    // ------------------------------------------------------------ the body, for both views
    void updateBody(float dt, bool crouching) {
        // Take-off and landing: how hard depends on how fast the ground came.
        const float vy = dt > 1e-4f ? (walkFootPos_.y - beforeFoot_.y) / dt : 0.0f;
        beforeFoot_ = walkFootPos_;
        if (!playerGrounded_) fallSpeed_ = std::max(fallSpeed_ * 0.98f, -vy);
        if (playerGrounded_ && !stoodOnGround_) {
            motion_.landed(std::clamp(fallSpeed_, 0.0f, 14.0f));
            landingImpulse_ = std::clamp(fallSpeed_ / 6.0f, 0.15f, 1.4f);
            if (fallSpeed_ > 2.0f) {
                footstepSound(std::min(0.5f + fallSpeed_ * 0.06f, 1.0f), walkFootPos_);
                meshlet_.spawnDustCloud(walkFootPos_, 0.3f + 0.05f * fallSpeed_, 3, 2u);
            }
            fallSpeed_ = 0.0f;
        }
        if (!playerGrounded_ && stoodOnGround_ && vy > 1.0f) {
            motion_.jumped();
            practise(stats::Agility, 0.4f);
        }
        stoodOnGround_ = playerGrounded_;
        motion_.update(dt, crouching && playerGrounded_);

        motion::Body b;
        b.crouch = motion_.crouch();
        b.knees = motion_.knees();
        b.reach = motion_.reach();
        b.bend = motion_.bend();
        b.reachAt = motion_.target();
        b.guard = playerCombat_.blocking;
        const bool inAction = interactiveElapsed_ < playerCombat_.actionEndsAt;
        if (playerCombat_.action == combat::Action::Dodge && inAction) {
            b.roll = std::clamp(dodgeVisualTime_ / combat::kDodgeActionTime, 0.0f, 1.0f);
        }
        const fph::ToolSpec& spec = fph::toolSpec(meshlet_.viewmodelToolKey());
        b.windup = spec.windupFrac;
        b.strike = spec.strikeFrac;
        b.settle = spec.holdFrac;
        if (viewmodelSwingActive_) b.swing = viewmodelSwingTime_ / std::max(viewmodelSwingDuration_, 0.05f);
        else if (playerCombat_.action == combat::Action::Attack && inAction) {
            b.swing = std::clamp((interactiveElapsed_ - playerCombat_.actionStartedAt) / combat::kAttackActionTime, 0.0f, 1.0f);
            b.strike = std::clamp(combat::kAttackImpactDelay / combat::kAttackActionTime, 0.15f, 0.8f);
            b.windup = b.strike * 0.5f;
            b.settle = std::min(b.strike + 0.15f, 0.95f);
        }
        meshlet_.setPlayerBody(b);
    }

    // Where the first-person hand goes, seen from the camera.
    glm::vec3 reachInView(const glm::vec3& camPos, const glm::vec3& right, const glm::vec3& up, const glm::vec3& fwd) const {
        const glm::vec3 d = motion_.target() - camPos;
        glm::vec3 v(glm::dot(d, right), glm::dot(d, up), -glm::dot(d, fwd));
        // Kept in the picture: a hand below the edge of the screen shows nothing.
        v.z = std::clamp(v.z, -0.62f, -0.40f);
        v.x = std::clamp(v.x, -0.24f, 0.10f);
        v.y = std::clamp(v.y, -0.26f, 0.02f);
        return v;
    }

    // ------------------------------------------------------------ E
    void turnBodyTo(const glm::vec3& at) {
        const glm::vec3 d(at.x - walkFootPos_.x, 0.0f, at.z - walkFootPos_.z);
        if (glm::length(d) > 0.15f) playerYaw_ += std::remainder(std::atan2(d.x, d.z) - playerYaw_, 6.2831853f) * 0.6f;
    }

    void reachFor(motion::Act act, const glm::vec3& at, std::function<void()> effect) {
        turnBodyTo(at);
        motion_.start(act, at, std::move(effect));
    }

    // One key for everything near: what the crosshair is on comes first, then doors and
    // ladders, then things to carry, then the horse.
    bool interact() {
        if (motion_.busy() && motion_.reach() > 0.5f) return true;
        if (carriedBody_ >= 0) return tryCarryAction();
        if (interactPerson()) return true;
        if (openPile()) return true;
        if (tryHarvestOrSleep() || tryPickupDrop()) return true;
        if (interactThing()) return true;
        if (tryTraversalInteract()) return true;
        return tryCarryAction();
    }

