    // Included inside class App (main.cpp): what the player does with things and animals.
    //   - chests, barrels, crates and the dead: opened, emptied, filled, remembered per world
    //   - broken ones cannot be opened; what was in them lies on the ground
    //   - animals: hunted, fed, led home, penned, milked (rules: herd.h)
    //   - food, making things over time, sleeping
    //   - what takes skill: tools and weapons for better hands, work that is too much yet

    enum class PlayWindow { None, Box, Sleep };
    PlayWindow playWindow_ = PlayWindow::None;

    // ------------------------------------------------------------ skill
    float knack(const char* what) const { return stats::bonus(sheet_, gameProfile_.perks, what); }

    float handlingOf(const survival::Item& item) const {
        const int skill = stats::find(item.skill);
        return skill < 0 || item.level <= 0 ? 1.0f : stats::handling(sheet_.whole(skill), item.level);
    }

    float toldTooHard_ = 0.0f;
    // How much of a blow counts against this: the arm, the tool, and whether one knows how yet.
    float blowPower(const std::string& target) {
        const int skill = toolSkill();
        float power = stats::strikePower(sheet_, skill, playerCombat_.stamina / combat::kMaxStamina);
        if (const survival::Item* held = rules().item(heldItem_)) power *= held->power * handlingOf(*held);
        const bool tree = assetIsTreeFlora(target) || target.find("log") != std::string::npos;
        power *= 1.0f + knack(tree ? "tree_blows" : "stone_blows");
        for (const survival::Gate& g : rules().gates) {
            if (target.empty() || target.find(g.match) == std::string::npos) continue;
            const int need = stats::find(g.skill);
            if (need < 0 || sheet_.whole(need) >= g.level) continue;
            power *= 0.10f;
            if (interactiveElapsed_ > toldTooHard_) {
                toldTooHard_ = interactiveElapsed_ + 3.0f;
                showPickupNotice(std::string("Too much for you yet:  ") + stats::label(need) + " " + std::to_string(g.level));
            }
            break;
        }
        return power;
    }

    float luckDraw() {
        craftLuck_ = craftLuck_ * 1664525u + 1013904223u;
        return static_cast<float>(craftLuck_ >> 8u) / 16777216.0f;
    }

    // Natural rock sometimes holds more than stone, for who can see it.
    void lookForOre(const std::string& target, int material, const glm::vec3& at) {
        if (material < 0 || renderSettings_.breakTool != "pickaxe") return;
        const BreakMaterial m = static_cast<BreakMaterial>(material);
        if (m == BreakMaterial::TimberBeam || m == BreakMaterial::PlankDoor || m == BreakMaterial::Foliage || m == BreakMaterial::Earth) return;
        if (target.find("rock") == std::string::npos && target.find("boulder") == std::string::npos && target.find("cliff") == std::string::npos) return;
        for (const survival::Vein& v : rules().veins) {
            const int have = sheet_.whole(stats::Mining);
            if (have < v.level) continue;
            const float chance = v.chance * (1.0f + 1.5f * sheet_.grade(stats::Mining) + knack("ore"));
            if (luckDraw() >= chance) continue;
            addPlayerInvItem(v.item, 1);
            practise(stats::Mining, v.xp);
            showPickupNotice(invDisplayName(v.item) + "  +1");
            foleyAudioPlay(FoleyKind::ParryRing, 0.3f, &at);
        }
    }

    // ------------------------------------------------------------ boxes
    struct Pile {
        glm::vec3 at{0.0f};
        stash::Box box;
    };
    struct Built {
        std::string item;
        uint64_t id = 0;
    };
    std::unordered_map<std::string, stash::Box> boxes_;   // by model and place
    std::unordered_map<uint64_t, std::string> boxKeys_;   // body -> key, for those opened so far
    std::unordered_map<int, stash::Box> bodyBoxes_;       // people by id, animals by -1 - id
    std::vector<Pile> piles_;
    std::vector<Built> built_;                            // what the player has set up here
    struct SavedBuilt {
        std::string item;
        glm::vec3 at{0.0f};
        float yaw = 0.0f, scale = 1.0f;
    };
    std::vector<SavedBuilt> builtBefore_;                 // read from the file, not standing yet
    stash::Box* openBox_ = nullptr;
    uint64_t openBody_ = 0;
    glm::vec3 openAt_{0.0f};
    bool openTakesIn_ = false;
    int openAnimal_ = -1, openPerson_ = -1, openPile_ = -1;
    float boxClock_ = 0.0f;

    static std::string placeKey(const std::string& model, const glm::vec3& at) {
        return model + "@" + std::to_string(static_cast<int>(std::lround(at.x * 5.0f))) + "_" + std::to_string(static_cast<int>(std::lround(at.y * 2.0f))) +
            "_" + std::to_string(static_cast<int>(std::lround(at.z * 5.0f)));
    }

    bool isBuilt(uint64_t id) const {
        return std::any_of(built_.begin(), built_.end(), [&](const Built& b) { return b.id == id; });
    }

    // The contents of a box, made up the first time anybody looks.
    stash::Box& boxOf(const MeshletRenderer::Thing& t, int rule) {
        std::string& key = boxKeys_[t.id];
        if (key.empty()) key = placeKey(*t.name, t.middle());
        const auto it = boxes_.find(key);
        if (it != boxes_.end()) {
            if (it->second.label.empty()) { // came from the file: only the things
                it->second.label = rules().containers[static_cast<size_t>(rule)].label;
                it->second.slots = rules().containers[static_cast<size_t>(rule)].slots;
            }
            return it->second;
        }
        survival::Container c = rules().containers[static_cast<size_t>(rule)];
        if (isBuilt(t.id)) c.loot.clear(); // one's own starts empty
        return boxes_.emplace(key, stash::fill(c, static_cast<uint32_t>(std::hash<std::string>{}(key)), knack("luck"))).first->second;
    }

    void openPlayWindow(PlayWindow w) {
        playWindow_ = w;
        playerSpeed_ = 0.0f;
        meshlet_.setPlayerState(walkFootPos_, playerYaw_, 0.0f, true);
    }

    void closePlayWindow() {
        if (playWindow_ == PlayWindow::Box) {
            foleyAudioPlay(FoleyKind::DoorLatch, 0.35f, &openAt_);
            if (openPile_ >= 0 && openPile_ < static_cast<int>(piles_.size()) && piles_[static_cast<size_t>(openPile_)].box.things.empty()) {
                piles_.erase(piles_.begin() + openPile_);
            }
            if (openPerson_ >= 0) {
                if (people::Person* p = crowd_.find(openPerson_)) p->looted = openBox_ == nullptr || openBox_->things.empty();
            }
            characterChanged_ = true;
        }
        playWindow_ = PlayWindow::None;
        openBox_ = nullptr;
        openBody_ = 0;
        openAnimal_ = openPerson_ = openPile_ = -1;
    }

    bool openThing(const MeshletRenderer::Thing& t) {
        const int rule = stash::ruleFor(rules().containers, *t.name);
        if (rule < 0) return false;
        if (!t.whole) {
            showPickupNotice("It is broken. Nothing in it any more");
            return true;
        }
        const uint64_t id = t.id;
        const glm::vec3 at(t.middle().x, t.hi.y, t.middle().z);
        reachFor(motion::Act::PickUp, at, [this, id, rule, at]() {
            const int index = meshlet_.sandboxFindBodyIndex(id);
            MeshletRenderer::Thing now;
            if (index < 0 || !meshlet_.sandboxThing(static_cast<uint32_t>(index), now) || !now.whole) return;
            openBox_ = &boxOf(now, rule);
            openBody_ = id;
            openAt_ = at;
            openTakesIn_ = true;
            foleyAudioPlay(FoleyKind::DoorCreak, 0.40f, &at);
            openPlayWindow(PlayWindow::Box);
            std::printf("[box] opened %s: %zu kinds of things\n", now.name->c_str(), openBox_->things.size());
        });
        return true;
    }

    // Somebody who lies there.
    void openBody(int id) {
        people::Person* p = crowd_.find(id);
        if (p == nullptr || p->alive()) return;
        auto it = bodyBoxes_.find(id);
        if (it == bodyBoxes_.end()) {
            const int rule = stash::ruleFor(rules().containers, std::string("body:") + people::roleName(p->decl.role));
            stash::Box box;
            if (rule >= 0) box = stash::fill(rules().containers[static_cast<size_t>(rule)], static_cast<uint32_t>(id * 7919 + 13), knack("luck"));
            box.label = personName(*p);
            it = bodyBoxes_.emplace(id, std::move(box)).first;
        }
        openBox_ = &it->second;
        openPerson_ = id;
        openAt_ = p->pos;
        openTakesIn_ = false;
        foleyAudioPlay(FoleyKind::ClothRoll, 0.4f, &openAt_);
        openPlayWindow(PlayWindow::Box);
    }

    // It broke with things in it: they lie where it stood.
    void spill(stash::Box&& box, const glm::vec3& at) {
        if (box.things.empty()) return;
        glm::vec3 p = at;
        float g = at.y;
        if (floorAt(at.x, at.z, at.y, g)) p.y = g;
        std::string what;
        for (const auto& [name, n] : box.things) {
            if (what.size() < 40u) what += (what.empty() ? "" : ", ") + invDisplayName(name);
        }
        showPickupNotice("It breaks open:  " + what);
        box.label = "Spilled goods";
        piles_.push_back({p, std::move(box)});
        std::printf("[box] spilled at (%.1f %.1f %.1f)\n", static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.z));
    }

    // A box that is being hit is watched from now on (updateThings): when it gives, a moment
    // later, what it held comes out.
    void watchBox(int body) {
        MeshletRenderer::Thing t;
        if (body < 0 || !meshlet_.sandboxThing(static_cast<uint32_t>(body), t) || !t.whole) return;
        if (stash::ruleFor(rules().containers, *t.name) < 0) return;
        std::string& key = boxKeys_[t.id];
        if (key.empty()) key = placeKey(*t.name, t.middle());
    }
    void spillKey(const std::string& key, uint64_t id, int rule, const glm::vec3& at) {
        stash::Box box;
        const auto it = boxes_.find(key);
        if (it != boxes_.end()) box = it->second;
        else if (!isBuilt(id)) box = stash::fill(rules().containers[static_cast<size_t>(rule)], static_cast<uint32_t>(std::hash<std::string>{}(key)), knack("luck"));
        boxes_[key] = stash::Box{"", 0, {}}; // empty from now on, also after loading
        boxKeys_.erase(id);
        if (openBody_ == id && playWindow_ == PlayWindow::Box) closePlayWindow();
        spill(std::move(box), at);
    }

    // ------------------------------------------------------------ animals
    herd::Herd herd_;
    bool herdReady_ = false;
    std::vector<uint64_t> herdBody_;            // body of herd_.all[i]
    struct SavedAnimal {
        std::string kind;
        glm::vec3 at{0.0f};
    };
    std::vector<SavedAnimal> animalsBefore_;    // tame ones, read from the file

    void gatherHerd() {
        herdReady_ = true;
        herd_ = herd::Herd{};
        herd_.kinds = gameProfile_.animals;
        herdBody_.clear();
        for (const MeshletRenderer::AnimalInfo& a : meshlet_.sandboxAnimals()) {
            const int kind = herd_.kindOf(a.model);
            if (kind < 0) continue;
            glm::vec3 at(a.pos.x, meshlet_.sandboxTerrainHeightAt(a.pos.x, a.pos.z), a.pos.z);
            herd_.add(kind, at, a.yaw);
            herdBody_.push_back(a.id);
        }
        for (const SavedAnimal& s : animalsBefore_) { // the nearest wild one of its kind takes its place
            herd::Animal* best = nullptr;
            float bestD = 1e9f;
            for (herd::Animal& a : herd_.all) {
                if (a.tame || herd_.of(a).id != s.kind) continue;
                const float d = glm::distance(a.pos, s.at);
                if (d < bestD) {
                    bestD = d;
                    best = &a;
                }
            }
            if (best == nullptr) continue;
            best->pos = best->home = best->goal = s.at;
            best->tame = true;
            best->trust = 1.0f;
        }
        if (!herd_.all.empty()) std::printf("[animals] %zu alive here, %zu of them tame\n", herd_.all.size(), animalsBefore_.size());
    }

    void updateHerd(float dt) {
        if (!isSandboxMode() || launcherOpen_) return;
        if (!herdReady_) gatherHerd();
        if (herd_.all.empty()) return;
        herd::Visitor me;
        me.pos = renderSettings_.playerMode == "walk" ? walkFootPos_ : flyPos_ + glm::vec3(0.0f, 500.0f, 0.0f);
        if (renderSettings_.playerMode != "walk") me.pos = flyPos_; // drawn, not frightened: see below
        me.speed = renderSettings_.playerMode == "walk" ? (mounted_ ? 5.0f : playerSpeed_) : 0.0f;
        me.sneaking = playerSneaking_ || renderSettings_.playerMode != "walk";
        me.holds = heldItem_;
        me.calm = 1.0f + 0.8f * sheet_.grade(stats::Taming) + knack("calm");
        std::vector<glm::vec3> others;
        for (const people::Person& p : crowd_.all) {
            if (p.alive() && p.speed > 2.0f) others.push_back(p.pos);
        }
        herd::World w;
        const people::World c = crowdWorld();
        w.probe = {c.ground, c.clear};
        w.routes = &routes_;
        std::vector<herd::Event> events = herd_.update(std::min(dt, 0.1f), me, others, w);
        if (strikeNoise_ > 14.0f) herd_.scare(walkFootPos_, 13.0f, events);
        for (const herd::Event& e : events) {
            const herd::Animal* a = herd_.find(e.who);
            if (a == nullptr || glm::distance(a->pos, walkFootPos_) > 40.0f) continue;
            if (e.kind == herd::Event::Kind::Gave) showPickupNotice(herd_.of(*a).label + ":  " + invDisplayName(herd_.of(*a).gives) + " ready");
        }
        for (size_t i = 0; i < herd_.all.size(); ++i) {
            const herd::Animal& a = herd_.all[i];
            MeshletRenderer::AnimalDraw d;
            d.pos = a.looted && openAnimal_ != a.id ? glm::vec3(0.0f, -1000.0f, 0.0f) : a.pos;
            d.yaw = a.yaw;
            d.speed = a.speed;
            d.eating = a.mood == herd::Mood::Eat || (a.mood == herd::Mood::Graze && std::fmod(a.clock, 7.0f) > 2.0f);
            d.fall = a.fall;
            meshlet_.setAnimal(herdBody_[i], d);
        }
    }

    herd::Animal* animalInReach(float reach = 2.6f) {
        const people::Player me = crowdPlayer();
        herd::Animal* best = nullptr;
        float bestD = 1e9f;
        for (herd::Animal& a : herd_.all) {
            if (a.looted || std::fabs(a.pos.y - me.pos.y) > 1.6f) continue;
            const glm::vec3 d(a.pos.x - me.pos.x, 0.0f, a.pos.z - me.pos.z);
            const float l = glm::length(d);
            if (l > reach + herd_.of(a).width || (l > 0.5f && glm::dot(d / l, me.forward) < 0.5f) || l > bestD) continue;
            bestD = l;
            best = &a;
        }
        return best;
    }

    bool strikeAnimal(float reach, float damage) {
        std::vector<herd::Event> events;
        const people::Player me = crowdPlayer();
        const int id = herd_.strike(me.pos, me.forward, reach, damage * (me.sneaking ? 2.0f + knack("sneak_damage") : 1.0f), events);
        if (id < 0) return false;
        const herd::Animal* a = herd_.find(id);
        const glm::vec3 at = a->pos + glm::vec3(0.0f, 0.5f, 0.0f);
        foleyAudioPlay(FoleyKind::Punch, 0.6f, &at);
        combatCameraKick_ = std::max(combatCameraKick_, 0.03f);
        practise(stats::Strength, 0.8f);
        if (meshlet_.playerSwordEquipped()) practise(stats::Blades, 0.10f * damage);
        if (!a->alive()) {
            foleyAudioPlay(FoleyKind::ClothRoll, 0.7f, &at);
            showPickupNotice(herd_.of(*a).label + " down.  E takes what it has");
        }
        std::printf("[animals] %s hit for %.0f, %.0f left\n", herd_.of(*a).label.c_str(), static_cast<double>(damage), static_cast<double>(a->health));
        return true;
    }

    bool interactAnimal() {
        herd::Animal* a = animalInReach();
        if (a == nullptr) return false;
        const int id = a->id;
        const herd::Kind& kind = herd_.of(*a);
        const glm::vec3 at = a->pos + glm::vec3(0.0f, 0.3f, 0.0f);
        if (!a->alive()) {
            reachFor(motion::Act::Harvest, at, [this, id]() {
                herd::Animal* dead = herd_.find(id);
                if (dead == nullptr || dead->looted) return;
                stash::Box box;
                box.label = herd_.of(*dead).label;
                for (const auto& [item, n] : herd_.butcher(id, 0.6f * sheet_.grade(stats::Cooking) + knack("animal_loot"))) stash::put(box, item, n);
                openBox_ = &(bodyBoxes_[-1 - id] = std::move(box));
                openAnimal_ = id;
                openAt_ = dead->pos;
                openTakesIn_ = false;
                foleyAudioPlay(FoleyKind::Reap, 0.5f, &openAt_);
                practise(stats::Cooking, 4.0f);
                openPlayWindow(PlayWindow::Box);
            });
            return true;
        }
        if (!a->tame) return false;
        if (a->ready > 0) {
            const std::string gives = kind.gives;
            reachFor(motion::Act::PickUp, at, [this, id, gives]() {
                herd::Animal* q = herd_.find(id);
                if (q == nullptr || q->ready <= 0) return;
                addPlayerInvItem(gives, q->ready);
                showPickupNotice(invDisplayName(gives) + "  +" + std::to_string(q->ready));
                q->ready = 0;
                practise(stats::Taming, 5.0f);
            });
            return true;
        }
        a->follow = !a->follow;
        if (!a->follow) a->home = a->pos;
        showPickupNotice(kind.label + (a->follow ? " comes along" : " stays here"));
        characterChanged_ = true;
        return true;
    }

    // Food in the hand and an animal in front: give it. True when something was done.
    bool offerFood() {
        const survival::Item* item = rules().item(heldItem_);
        if (item == nullptr || playerInvCount(heldItem_) <= 0) return false;
        herd::Animal* a = animalInReach(2.9f);
        if (a == nullptr || !a->alive()) return false;
        const int id = a->id;
        std::vector<herd::Event> events;
        const std::string food = heldItem_;
        const herd::Kind kind = herd_.of(*a);
        const herd::Fed fed = herd_.feed(id, food, sheet_.whole(stats::Taming), 0.8f + 0.9f * sheet_.grade(stats::Taming) + knack("tame_ease"), events);
        if (fed == herd::Fed::WrongFood) return false;
        if (fed == herd::Fed::Yes) {
            takePlayerInvItem(food);
            const glm::vec3 at = a->pos + glm::vec3(0.0f, 0.5f, 0.0f);
            motion_.start(motion::Act::PickUp, at, []() {});
            foleyAudioPlay(FoleyKind::StepLeaves, 0.4f, &at);
            practise(stats::Taming, a->tame && events.empty() ? 2.0f : kind.xp);
            showPickupNotice(a->tame ? events.empty() ? kind.label + " eats" : kind.label + " is yours now.  E: come along or stay"
                : kind.label + " trusts you a little more");
            characterChanged_ = true;
        } else {
            showPickupNotice(fed == herd::Fed::NotYet ? "It does not trust you:  Taming " + std::to_string(kind.level)
                : fed == herd::Fed::NotHungry ? kind.label + " is still chewing" : "Too frightened. Wait, or sneak");
        }
        return true;
    }

    // ------------------------------------------------------------ eating and making
    bool eat(const std::string& name) {
        const survival::Item* item = rules().item(name);
        if (item == nullptr || item->use != "food" || playerInvCount(name) <= 0) return false;
        const float good = 1.0f + knack("food_heal");
        playerCombat_.health = std::min(combat::kMaxHealth, playerCombat_.health + item->heal * good);
        playerCombat_.stamina = std::min(combat::kMaxStamina, playerCombat_.stamina + item->stamina * good);
        takePlayerInvItem(name);
        foleyAudioPlay(FoleyKind::StepLeaves, 0.35f, nullptr);
        showPickupNotice(item->label + ":  +" + std::to_string(static_cast<int>(std::lround(item->heal * good))) + " health");
        return true;
    }

    struct CraftJob {
        survival::Recipe recipe;
        int left = 0;
        float t = 0.0f;
        float sound = 0.0f;
    } craftJob_;
    std::string craftStation_; // opened at a fire: only what is made there

    float craftPace(const survival::Recipe& r) const {
        const int skill = std::max(stats::find(r.skill), 0);
        return (1.0f + 0.8f * sheet_.grade(skill)) * (1.0f + knack("craft_speed"));
    }

    void startCraft(const survival::Recipe& r, int count) {
        if (!whyNotCraft(r).empty()) return;
        craftJob_ = {r, count, 0.0f, 0.0f};
    }

    void updateCraft(float dt) {
        if (craftJob_.left <= 0) return;
        const survival::Recipe& r = craftJob_.recipe;
        if (!playerInventoryOpen_ || !whyNotCraft(r).empty()) {
            craftJob_.left = 0;
            return;
        }
        craftJob_.t += dt * craftPace(r) / r.seconds;
        craftJob_.sound -= dt;
        if (craftJob_.sound <= 0.0f) {
            craftJob_.sound = 0.55f;
            foleyAudioPlay(r.skill == "cooking" ? FoleyKind::Pour : r.skill == "smithing" ? FoleyKind::ParryRing : FoleyKind::Hammering, 0.25f, &walkFootPos_);
        }
        if (craftJob_.t < 1.0f) return;
        craftJob_.t = 0.0f;
        const survival::Recipe one = r;
        craft(one);
        --craftJob_.left;
        craftWhyClock_ = 0.0f;
    }

    // ------------------------------------------------------------ sleep
    struct Sleep {
        bool on = false;
        float t = 0.0f;
        float dark = 0.0f;      // seconds with the eyes closed
        int hours = 0;
        float from = 0.0f;
        float healed = 0.0f;
        glm::vec3 pillow{0.0f};
        glm::vec3 eye{0.0f};    // where the player looked from before lying down
        float yaw = 0.0f, yawBefore = 0.0f, pitchBefore = 0.0f;
    } sleep_;
    int sleepHours_ = 8;
    glm::vec3 bedMiddle_{0.0f};
    float bedYaw_ = 0.0f;
    static constexpr float kLieDown = 1.7f;

    void askSleep(const MeshletRenderer::Thing& bed) {
        if (quietClock_ < 6.0f) {
            showPickupNotice("Not with somebody after you");
            return;
        }
        bedMiddle_ = glm::vec3(bed.middle().x, std::min(bed.hi.y, bed.lo.y + 0.75f), bed.middle().z);
        const glm::vec3 size = bed.hi - bed.lo;
        bedYaw_ = size.z >= size.x ? 0.0f : 1.5708f;
        const float now = renderSettings_.weather.timeOfDay;
        sleepHours_ = std::clamp(static_cast<int>(std::lround(std::fmod(7.0f - now + 48.0f, 24.0f))), 1, 12);
        openPlayWindow(PlayWindow::Sleep);
    }

    void goToSleep(int hours) {
        closePlayWindow();
        sleep_ = Sleep{};
        sleep_.on = true;
        sleep_.hours = std::clamp(hours, 1, 12);
        sleep_.dark = 0.9f + 0.32f * static_cast<float>(sleep_.hours);
        sleep_.from = renderSettings_.weather.timeOfDay;
        sleep_.eye = flyPos_;
        sleep_.yawBefore = flyYaw_;
        sleep_.pitchBefore = flyPitch_;
        // Head at the end that has a wall behind it, if either has.
        const glm::vec3 along(std::sin(bedYaw_), 0.0f, std::cos(bedYaw_));
        glm::vec3 hit(0.0f), n(0.0f);
        const glm::vec3 up(0.0f, 0.35f, 0.0f);
        const float ahead = meshlet_.sandboxRaycastSolid(bedMiddle_ + up, along, 4.0f, hit, n) ? glm::distance(hit, bedMiddle_) : 4.0f;
        const float behind = meshlet_.sandboxRaycastSolid(bedMiddle_ + up, -along, 4.0f, hit, n) ? glm::distance(hit, bedMiddle_) : 4.0f;
        const glm::vec3 head = ahead <= behind ? along : -along;
        sleep_.pillow = bedMiddle_ + head * 0.62f + glm::vec3(0.0f, 0.28f, 0.0f);
        sleep_.yaw = std::atan2(-head.x, head.z); // looks along the body, toward the feet
        foleyAudioPlay(FoleyKind::ClothRoll, 0.5f, &bedMiddle_);
        std::printf("[sleep] %d hours from %.1f\n", sleep_.hours, static_cast<double>(sleep_.from));
    }

    void updateSleep(float dt) {
        if (!sleep_.on) return;
        const float before = sleep_.t;
        sleep_.t += dt;
        const float total = 2.0f * kLieDown + sleep_.dark;
        // The hours pass while the eyes are closed.
        const float a = std::clamp((before - kLieDown) / sleep_.dark, 0.0f, 1.0f), b = std::clamp((sleep_.t - kLieDown) / sleep_.dark, 0.0f, 1.0f);
        if (b > a) {
            const float hours = (b - a) * static_cast<float>(sleep_.hours);
            renderSettings_.weather.timeOfDay = std::fmod(sleep_.from + b * static_cast<float>(sleep_.hours), 24.0f);
            refreshPlots(hours * 60.0f); // an hour of sleep is a minute of play for the crops
            const float heal = std::min(100.0f, hours * 14.0f);
            playerCombat_.health = std::min(combat::kMaxHealth, playerCombat_.health + heal);
            playerCombat_.stamina = combat::kMaxStamina;
            for (herd::Animal& h : herd_.all) h.gift += h.tame ? hours * 45.0f : 0.0f;
        }
        const auto smooth = [](float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); };
        const float down = smooth(sleep_.t / kLieDown) * (1.0f - smooth((sleep_.t - kLieDown - sleep_.dark) / kLieDown));
        const float breath = 0.012f * std::sin(sleep_.t * 1.9f);
        // Over the edge of the bed and back onto the pillow, not through the bed.
        glm::vec3 eye = glm::mix(sleep_.eye, sleep_.pillow, down);
        eye.y += 0.22f * std::sin(3.14159f * down) + breath * down;
        flyPos_ = eye;
        flyYaw_ = sleep_.yawBefore + std::remainder(sleep_.yaw - sleep_.yawBefore, 6.2831853f) * down;
        flyPitch_ = glm::mix(sleep_.pitchBefore, 0.85f, down);
        meshlet_.setPlayerHidden(true);
        meshlet_.setPlayerState(walkFootPos_, playerYaw_, 0.0f, true);
        if (sleep_.t >= total) {
            sleep_.on = false;
            flyPos_ = sleep_.eye;
            flyYaw_ = sleep_.yawBefore;
            flyPitch_ = sleep_.pitchBefore;
            characterChanged_ = true;
            char text[64];
            const float now = renderSettings_.weather.timeOfDay;
            std::snprintf(text, sizeof(text), "You wake at %02d:%02d", static_cast<int>(now), static_cast<int>(now * 60.0f) % 60);
            showPickupNotice(text);
            std::printf("[sleep] %s\n", text);
        }
    }

    // How far the lids are closed, 0..1; a couple of slow blinks at either end.
    float lids() const {
        if (!sleep_.on) return 0.0f;
        const auto smooth = [](float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); };
        const float t = sleep_.t;
        const float closing = smooth((t - 0.55f * kLieDown) / (0.45f * kLieDown));
        const float opening = smooth((t - kLieDown - sleep_.dark) / (0.55f * kLieDown));
        const float blink = 0.55f * std::exp(-60.0f * (t - 0.35f * kLieDown) * (t - 0.35f * kLieDown)) +
            0.7f * std::exp(-50.0f * (t - kLieDown - sleep_.dark - 0.8f * kLieDown) * (t - kLieDown - sleep_.dark - 0.8f * kLieDown));
        return std::clamp(std::max(closing * (1.0f - opening), blink), 0.0f, 1.0f);
    }

    bool playFrozen() const { return playWindow_ != PlayWindow::None || sleep_.on; }

    // ------------------------------------------------------------ E
    // What stands under the crosshair and is good for something.
    bool lookingAt(MeshletRenderer::Thing& out, float reach = 3.4f) const {
        glm::vec3 eye(0.0f), target(0.0f);
        getActiveCameraVectors(eye, target);
        const glm::vec3 ahead = glm::normalize(target - eye);
        const glm::vec3 right = glm::normalize(glm::cross(ahead, glm::vec3(0.0f, 1.0f, 1e-4f))), up = glm::cross(right, ahead);
        const float length = reach + (renderSettings_.cameraMode == "third" ? cameraDistance_ : 0.0f);
        const glm::vec3 chest = walkFootPos_ + glm::vec3(0.0f, 1.0f, 0.0f);
        // The middle first, then a little round it: nobody aims at a chest like at a target.
        for (const glm::vec2& o : {glm::vec2(0, 0), glm::vec2(0, -0.12f), glm::vec2(0, 0.12f), glm::vec2(0.12f, 0), glm::vec2(-0.12f, 0)}) {
            const int body = meshlet_.sandboxRaycastBodyIndex(eye, glm::normalize(ahead + right * o.x + up * o.y), length);
            if (body < 0 || !meshlet_.sandboxThing(static_cast<uint32_t>(body), out)) continue;
            if (glm::distance(glm::clamp(chest, out.lo, out.hi), chest) > 2.4f) continue;
            if (stash::ruleFor(rules().containers, *out.name) >= 0 || isBed(*out.name) || !stationIn(*out.name).empty()) return true;
        }
        return false;
    }

    static bool isBed(const std::string& name) {
        return name == "straw_bed" || name.find("_bed") != std::string::npos || name.rfind("bed_", 0) == 0;
    }

    std::string stationIn(const std::string& name) const {
        for (const survival::Recipe& r : rules().recipes) {
            if (!r.station.empty() && name.find(r.station) != std::string::npos) return r.station;
        }
        return {};
    }

    int pileInReach() const {
        int best = -1;
        float bestD = 1.9f;
        for (size_t i = 0; i < piles_.size(); ++i) {
            const float d = glm::distance(piles_[i].at, walkFootPos_);
            if (d < bestD) {
                bestD = d;
                best = static_cast<int>(i);
            }
        }
        return best;
    }

    // What came out of a broken box, before the splinters it lies among.
    bool openPile() {
        if (const int pile = pileInReach(); pile >= 0) {
            const glm::vec3 at = piles_[static_cast<size_t>(pile)].at;
            reachFor(motion::Act::PickUp, at, [this, at]() {
                const int i = pileInReach();
                if (i < 0) return;
                openPile_ = i;
                openBox_ = &piles_[static_cast<size_t>(i)].box;
                openAt_ = at;
                openTakesIn_ = false;
                openPlayWindow(PlayWindow::Box);
            });
            return true;
        }
        return false;
    }

    bool interactThing() {
        if (interactAnimal()) return true;
        MeshletRenderer::Thing t;
        if (lookingAt(t)) {
            if (openThing(t)) return true;
            if (isBed(*t.name)) {
                if (t.whole) askSleep(t);
                else showPickupNotice("Nobody sleeps in that any more");
                return true;
            }
            if (const std::string station = stationIn(*t.name); !station.empty()) {
                craftStation_ = station;
                craftPick_ = -1;
                packTab_ = 0;
                setPlayerInventoryOpen(true);
                return true;
            }
        }
        return false;
    }

    // The line that says what E does here.
    std::string thingHint(glm::vec3& at) {
        if (herd::Animal* a = animalInReach()) {
            const herd::Kind& k = herd_.of(*a);
            at = a->pos + glm::vec3(0.0f, a->alive() ? 1.25f : 0.6f, 0.0f);
            if (!a->alive()) return "E  cut up the " + lowerText(k.label);
            if (a->tame) return k.label + (a->ready > 0 ? "    E  take " + lowerText(invDisplayName(k.gives)) : a->follow ? "    E  stay" : "    E  come along") + (a->penned ? "    in its pen" : "");
            const bool food = std::find(k.food.begin(), k.food.end(), heldItem_) != k.food.end();
            if (food) return k.label + "    Click to feed    trust " + std::to_string(static_cast<int>(a->trust * 100.0f)) + "%";
            return {};
        }
        MeshletRenderer::Thing t;
        if (lookingAt(t)) {
            at = glm::vec3(t.middle().x, t.hi.y + 0.15f, t.middle().z);
            const int rule = stash::ruleFor(rules().containers, *t.name);
            if (rule >= 0) return t.whole ? "E  open  " + lowerText(rules().containers[static_cast<size_t>(rule)].label) : std::string();
            if (isBed(*t.name) && t.whole) return "E  sleep";
            if (const std::string s = stationIn(*t.name); !s.empty()) return s == "fire_pit" ? "E  cook and smelt" : "E  work here";
        }
        if (const int pile = pileInReach(); pile >= 0) {
            at = piles_[static_cast<size_t>(pile)].at + glm::vec3(0.0f, 0.4f, 0.0f);
            return "E  gather up";
        }
        return {};
    }

    static std::string lowerText(std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    // ------------------------------------------------------------ every frame, and the file
    void forgetThings() {
        boxes_.clear();
        boxKeys_.clear();
        bodyBoxes_.clear();
        piles_.clear();
        built_.clear();
        builtBefore_.clear();
        animalsBefore_.clear();
        herdReady_ = false;
        herd_ = herd::Herd{};
        herdBody_.clear();
        playWindow_ = PlayWindow::None;
        openBox_ = nullptr;
        openBody_ = 0;
        openAnimal_ = openPerson_ = openPile_ = -1;
        sleep_.on = false;
        craftJob_.left = 0;
    }

    void updateThings(float dt) {
        updateCraft(dt);
        updateSleep(dt);
        boxClock_ += dt;
        if (boxClock_ < 0.3f) return;
        boxClock_ = 0.0f;
        // Boxes that somebody else broke: a falling tree, a wall, fire.
        std::vector<std::pair<uint64_t, std::string>> lost;
        for (const auto& [id, key] : boxKeys_) {
            const int index = meshlet_.sandboxFindBodyIndex(id);
            MeshletRenderer::Thing t;
            if (index < 0 || (meshlet_.sandboxThing(static_cast<uint32_t>(index), t) && !t.whole)) lost.emplace_back(id, key);
        }
        for (const auto& [id, key] : lost) {
            const int rule = stash::ruleFor(rules().containers, key);
            const size_t cut = key.rfind('@');
            glm::vec3 at = walkFootPos_;
            int x = 0, y = 0, z = 0;
            if (cut != std::string::npos && std::sscanf(key.c_str() + cut, "@%d_%d_%d", &x, &y, &z) == 3) {
                at = glm::vec3(static_cast<float>(x) / 5.0f, static_cast<float>(y) / 2.0f, static_cast<float>(z) / 5.0f);
            }
            if (rule >= 0) spillKey(key, id, rule, at);
        }
        if (playWindow_ == PlayWindow::Box && glm::distance(openAt_, walkFootPos_) > 4.5f) closePlayWindow();
    }

    void builtSomething(const std::string& item) {
        const uint32_t n = meshlet_.sandboxBodyCount();
        if (n > 0) built_.push_back({item, meshlet_.sandboxBodyPersistentId(n - 1u)});
        practise(stats::Crafting, 2.0f);
    }

    void writeThings(std::ostream& out) {
        for (const Built& b : built_) {
            const int index = meshlet_.sandboxFindBodyIndex(b.id);
            MeshletRenderer::Thing t;
            if (index < 0 || !meshlet_.sandboxThing(static_cast<uint32_t>(index), t) || !t.whole) continue;
            out << "built " << b.item << ' ' << t.middle().x << ' ' << t.lo.y << ' ' << t.middle().z << ' ' << glm::degrees(t.yaw) << ' ' << t.scale << '\n';
            // It will stand where it stands now, so its contents are filed under that place.
            const auto key = boxKeys_.find(b.id);
            if (key == boxKeys_.end()) continue;
            const std::string now = placeKey(*t.name, t.middle());
            if (now == key->second) continue;
            const auto box = boxes_.find(key->second);
            if (box == boxes_.end()) continue;
            stash::Box moved = box->second;
            if (openBox_ == &box->second) continue; // being looked into: next time
            boxes_.erase(box);
            boxes_[now] = std::move(moved);
            key->second = now;
        }
        for (const auto& [key, box] : boxes_) out << "box " << key << ' ' << stash::write(box.things) << '\n';
        for (const herd::Animal& a : herd_.all) {
            if (a.tame && a.alive()) out << "animal " << herd_.of(a).id << ' ' << a.pos.x << ' ' << a.pos.y << ' ' << a.pos.z << '\n';
        }
        for (const Pile& p : piles_) out << "pile " << p.at.x << ' ' << p.at.y << ' ' << p.at.z << ' ' << stash::write(p.box.things) << '\n';
    }

    bool anythingToRemember() const {
        if (!built_.empty() || !boxes_.empty() || !piles_.empty()) return true;
        return std::any_of(herd_.all.begin(), herd_.all.end(), [](const herd::Animal& a) { return a.tame; });
    }

    void readThing(const std::string& line) {
        std::istringstream row(line);
        std::string kind, name;
        row >> kind;
        if (kind == "built") {
            SavedBuilt b;
            if (row >> b.item >> b.at.x >> b.at.y >> b.at.z >> b.yaw >> b.scale) builtBefore_.push_back(b);
        } else if (kind == "box") {
            std::string rest;
            row >> name;
            std::getline(row, rest);
            if (!name.empty()) boxes_[name] = stash::Box{"", 0, stash::read(rest)};
        } else if (kind == "animal") {
            SavedAnimal a;
            if (row >> a.kind >> a.at.x >> a.at.y >> a.at.z) animalsBefore_.push_back(a);
        } else if (kind == "pile") {
            Pile p;
            std::string rest;
            if (row >> p.at.x >> p.at.y >> p.at.z) {
                std::getline(row, rest);
                p.box = stash::Box{"Spilled goods", 40, stash::read(rest)};
                if (!p.box.things.empty()) piles_.push_back(std::move(p));
            }
        }
    }

    // The player's own walls and chests, set up again unless the saved world already has them.
    void raiseBuilt() {
        for (const SavedBuilt& b : builtBefore_) {
            const survival::Item* item = rules().item(b.item);
            if (item == nullptr || item->model.empty() || meshlet_.sandboxAssetHeight(item->model) <= 0.0f) continue;
            uint64_t there = 0;
            meshlet_.sandboxThings([&](const MeshletRenderer::Thing& t) {
                if (*t.name == item->model && glm::distance(glm::vec3(t.middle().x, t.lo.y, t.middle().z), b.at) < 0.4f) there = t.id;
            });
            if (there == 0 && meshlet_.sandboxPlaceExact(item->model, b.at, b.yaw, 0.0f, 0.0f, b.scale)) {
                there = meshlet_.sandboxBodyPersistentId(meshlet_.sandboxBodyCount() - 1u);
            }
            if (there != 0) built_.push_back({b.item, there});
        }
        if (!builtBefore_.empty()) std::printf("[save] %zu of %zu things you built stand again\n", built_.size(), builtBefore_.size());
        builtBefore_.clear();
    }
