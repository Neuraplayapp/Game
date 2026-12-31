    // Included inside class App (main.cpp): the people of the world in the game.
    //   - builds the crowd from the scene and moves it every frame (rules: people.h)
    //   - blows in both directions, the dead and what they carried
    //   - talking: guards and villagers have their lines, stewards answer through the
    //     language model (Gemma 4) and do what they say
    //   - names, health and speech above their heads

    people::Crowd crowd_;
    bool crowdReady_ = false;
    int talkTo_ = -1;                 // person id
    int asked_ = -1;                  // whose answer is on its way
    std::unordered_map<int, std::deque<std::string>> talkMemory_;
    struct Saying {
        std::string text;
        float left = 0.0f;
    };
    std::unordered_map<int, Saying> sayings_;
    int banditsAtStart_ = 0;
    bool banditsTold_ = false;
    float quietClock_ = 0.0f;         // since the player last fought
    int talkLine_ = 0;
    bool talkFocus_ = false;
    route::Map routes_;
    std::vector<people::Spot> spots_;
    float strikeNoise_ = 0.0f;        // metres, fades: blows and breaking are heard

    void npcStewardReset() {
        crowd_.clear();
        crowdReady_ = false;
        talkTo_ = asked_ = -1;
        talkMemory_.clear();
        sayings_.clear();
        banditsAtStart_ = 0;
        banditsTold_ = false;
        routes_.clear();
        spots_.clear();
        llmLast_ = LlmResponse{};
    }

    // Floor under x/z, looked for from a little above y: works on terrain, stairs and in halls.
    bool floorAt(float x, float z, float y, float& out) const {
        const glm::vec3 from(x, y + 1.1f, z);
        glm::vec3 hit(0.0f), n(0.0f);
        const float land = meshlet_.sandboxTerrainHeightAt(x, z);
        if (meshlet_.sandboxRaycastSolid(from, glm::vec3(0.0f, -1.0f, 0.0f), 3.2f, hit, n)) out = hit.y;
        else if (land > y - 2.2f && land < y + 1.1f) out = land;
        else return false;
        if (gWaterEnabled && out < gWaterLevel - 0.45f) return false; // they do not wade out
        return insideWorld(glm::vec3(x, out, z), 1.5f);
    }

    // What the people of this place have to do with: read from the models that stand here.
    void findSpots() {
        spots_.clear();
        struct Word { const char* part; people::Spot::Kind kind; };
        static const Word words[] = {{"well_", people::Spot::Kind::Water}, {"trough", people::Spot::Kind::Water}, {"table", people::Spot::Kind::Table},
            {"bench", people::Spot::Kind::Table}, {"fire_pit", people::Spot::Kind::Fire}, {"campfire", people::Spot::Kind::Fire},
            {"cart", people::Spot::Kind::Work}, {"firewood", people::Spot::Kind::Work}, {"crate", people::Spot::Kind::Work},
            {"barrel", people::Spot::Kind::Work}, {"anvil", people::Spot::Kind::Work}, {"chest", people::Spot::Kind::Work},
            {"shelter", people::Spot::Kind::Work}, {"tallgrass", people::Spot::Kind::Field}, {"talldrygrass", people::Spot::Kind::Field}};
        int fields = 0;
        meshlet_.sandboxThings([&](const MeshletRenderer::Thing& t) {
            const glm::vec3 size = t.hi - t.lo;
            if (std::max(size.x, size.z) > 9.0f) return;
            for (const Word& w : words) {
                if (t.name->find(w.part) == std::string::npos) continue;
                if (w.kind == people::Spot::Kind::Field && ++fields % 23 != 0) return; // a few of a whole field
                people::Spot s;
                s.kind = w.kind;
                s.pos = glm::vec3(t.middle().x, t.lo.y, t.middle().z);
                s.radius = w.kind == people::Spot::Kind::Field ? 0.2f : 0.35f * (size.x + size.z);
                spots_.push_back(s);
                return;
            }
        });
        if (spots_.size() > 160u) spots_.resize(160u);
    }

    people::World crowdWorld() {
        people::World w;
        w.routes = &routes_;
        w.spots = spots_;
        w.hour = std::fmod(renderSettings_.weather.timeOfDay + 48.0f, 24.0f);
        w.ground = [this](float x, float z, float y, float& g) { return floorAt(x, z, y, g); };
        w.clear = [this](const glm::vec3& a, const glm::vec3& b) {
            const glm::vec3 d = b - a;
            const float l = glm::length(d);
            glm::vec3 hit(0.0f), n(0.0f);
            return l < 1e-3f || !meshlet_.sandboxRaycastSolid(a, d / l, l, hit, n);
        };
        return w;
    }

    people::Player crowdPlayer() const {
        people::Player p;
        p.pos = walkFootPos_;
        p.forward = glm::vec3(std::sin(flyYaw_), 0.0f, -std::cos(flyYaw_));
        p.alive = playerCombat_.alive && !playerDown_ && renderSettings_.playerMode == "walk";
        p.striking = playerCombat_.action == combat::Action::Attack && playerCombat_.impactPending;
        p.sneaking = playerSneaking_;
        p.blocking = playerCombat_.blocking;
        const float quiet = 1.0f - knack("quiet");
        p.noise = std::max(strikeNoise_, (playerSpeed_ < 0.4f ? 0.0f : playerSneaking_ ? 1.0f : playerSpeed_ > 3.0f ? 9.0f : 4.0f) * quiet);
        if (renderSettings_.playerMode != "walk") p.pos = flyPos_;
        return p;
    }

    // A place for a pair of feet: on the ground or a floor, not on a table, in a pillar or down a well.
    bool freeToStand(glm::vec3& t, float wanted, bool indoors) const {
        float g = t.y;
        if (!floorAt(t.x, t.z, t.y, g) || std::fabs(g - wanted) > 1.2f) return false;
        const float land = meshlet_.sandboxTerrainHeightAt(t.x, t.z);
        if (!indoors && std::fabs(g - land) > 0.45f) return false; // on top of something
        t.y = g;
        glm::vec3 hit(0.0f), n(0.0f);
        const auto stopped = [&](const glm::vec3& from, const glm::vec3& way, float reach) { return meshlet_.sandboxRaycastSolid(from, way, reach, hit, n); };
        if (stopped(t + glm::vec3(0.0f, 0.2f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), 1.7f)) return false;
        int around = 0;
        for (int q = 0; q < 12; ++q) {
            const float b = 0.5236f * static_cast<float>(q);
            const glm::vec3 way(std::cos(b), 0.0f, std::sin(b));
            for (float h : {0.45f, 1.2f}) {
                const glm::vec3 from = t + glm::vec3(0.0f, h, 0.0f);
                // From outside in as well: a line that starts inside a pillar sees nothing of it.
                if (stopped(from, way, 0.42f) || stopped(from + way * 0.42f, -way, 0.42f)) return false;
            }
            if (stopped(t + glm::vec3(0.0f, 0.5f, 0.0f), way, 1.7f)) ++around;
        }
        return around < 10; // walled in on all sides: a well, a cart
    }

    void gatherCrowd() {
        findSpots();
        crowd_.clear();
        crowdReady_ = true;
        const std::vector<PersonDecl>& list = meshlet_.people();
        for (size_t i = 0; i < list.size(); ++i) {
            const PersonDecl& d = list[i];
            people::Decl p;
            p.role = people::roleFrom(d.role);
            p.model = d.model;
            p.name = d.name;
            p.about = d.about;
            p.at = d.at;
            p.yaw = glm::radians(d.yaw);
            p.roam = d.roam;
            p.path = d.path;
            const float land = meshlet_.sandboxTerrainHeightAt(d.at.x, d.at.y);
            // Not inside something that turned out to stand there: the nearest free spot.
            glm::vec3 at(d.at.x, d.floor > -1e5f ? d.floor : land, d.at.y);
            bool placed = false;
            for (int k = 0; k < 60 && !placed; ++k) {
                const float a = 2.4f * static_cast<float>(k), r = 0.6f * std::sqrt(static_cast<float>(k)) * 1.3f;
                glm::vec3 t(at.x + std::cos(a) * r, at.y, at.z + std::sin(a) * r);
                placed = freeToStand(t, at.y, d.floor > -1e5f);
                if (placed) at = t;
            }
            if (!placed) std::printf("[people] no free ground for %s at (%.1f %.1f)\n", d.role.c_str(), static_cast<double>(d.at.x), static_cast<double>(d.at.y));
            crowd_.add(p, at);
            if (p.role == people::Role::Bandit && meshlet_.hasActor(i)) ++banditsAtStart_;
            if (!meshlet_.hasActor(i)) crowd_.all.back().health = -1.0f; // no model for it: not there
        }
        if (!list.empty()) {
            std::printf("[people] %zu in this world, %d of them bandits\n", list.size(), banditsAtStart_);
        }
    }

    std::string personName(const people::Person& p) const {
        if (!p.decl.name.empty()) return p.decl.name;
        static const char* const kRole[] = {"Villager", "Guard", "Steward", "Bandit"};
        return kRole[static_cast<int>(p.decl.role)];
    }

    bool personThere(const people::Person& p) const { return p.health >= 0.0f; }

    void say(int who, const std::string& text, float seconds = 5.0f) { sayings_[who] = Saying{text, seconds}; }

    void updateCrowd(float dt) {
        if (!isSandboxMode() || launcherOpen_) return;
        if (!crowdReady_) gatherCrowd();
        if (crowd_.all.empty()) return;
        const people::Player me = crowdPlayer();
        const people::World world = crowdWorld();
        strikeNoise_ = std::max(0.0f, strikeNoise_ - dt * 22.0f);
        std::vector<people::Event> events = crowd_.update(std::min(dt, 0.1f), me, world);
        handleCrowdEvents(events);
        quietClock_ += dt;
        // Rest heals, once the fighting is over.
        if (quietClock_ > 7.0f && playerCombat_.alive && playerCombat_.health < combat::kMaxHealth) {
            playerCombat_.health = std::min(combat::kMaxHealth, playerCombat_.health + 2.5f * dt);
        }
        for (auto it = sayings_.begin(); it != sayings_.end();) {
            it->second.left -= dt;
            it = it->second.left <= 0.0f ? sayings_.erase(it) : std::next(it);
        }
        // Two bodies do not share one place.
        if (renderSettings_.playerMode == "walk" && !mounted_ && playerCombat_.alive) {
            for (const people::Person& p : crowd_.all) {
                if (!p.alive() || std::fabs(p.pos.y - walkFootPos_.y) > 1.5f) continue;
                const glm::vec3 d(walkFootPos_.x - p.pos.x, 0.0f, walkFootPos_.z - p.pos.z);
                const float l = glm::length(d);
                if (l < 0.62f && l > 1e-3f) walkFootPos_ += d / l * (0.62f - l) * std::min(1.0f, dt * 12.0f);
            }
        }
        for (size_t i = 0; i < crowd_.all.size(); ++i) {
            const people::Person& p = crowd_.all[i];
            MeshletRenderer::ActorDraw a;
            a.pos = personThere(p) ? p.pos : glm::vec3(0.0f, -1000.0f, 0.0f);
            a.yaw = p.yaw;
            a.speed = p.speed;
            a.body = people::bodyOf(p, me);
            const bool fighting = p.foe != -2 || p.swing >= 0.0f || !p.alive();
            a.blade = p.armed() && !(p.looted) && (fighting || p.decl.role == people::Role::Guard);
            a.shield = p.decl.role == people::Role::Guard;
            a.fall = p.fall;
            a.fallYaw = p.fallYaw;
            meshlet_.setActor(i, a);
        }
        if (banditsAtStart_ > 0 && !banditsTold_) {
            int left = 0;
            for (const people::Person& p : crowd_.all) left += p.alive() && p.decl.role == people::Role::Bandit ? 1 : 0;
            if (left == 0) {
                banditsTold_ = true;
                showPickupNotice("The roads are safe again");
                foleyAudioPlay(FoleyKind::LevelUp, 0.6f, nullptr);
                practise(stats::Strength, 40.0f);
                practise(stats::Endurance, 40.0f);
                std::printf("[people] the last bandit is down\n");
            }
        }
        if (talkTo_ >= 0) {
            const people::Person* p = crowd_.find(talkTo_);
            if (p == nullptr || !p->alive() || glm::distance(p->pos, walkFootPos_) > 5.0f) endTalk();
        }
    }

    void handleCrowdEvents(const std::vector<people::Event>& events) {
        const float now = combatNow();
        for (const people::Event& e : events) {
            const float away = glm::distance(e.at, walkFootPos_);
            switch (e.kind) {
                case people::Event::Kind::Whoosh:
                    if (away < 25.0f) foleyAudioPlay(FoleyKind::Whoosh, 0.45f, &e.at);
                    break;
                case people::Event::Kind::Shout: {
                    const people::Person* p = crowd_.find(e.who);
                    static const char* const kBandit[] = {"Your purse or your blood!", "Take them!", "Over here! Fresh coin!"};
                    static const char* const kGuard[] = {"To arms!", "Halt, by order of the vale!", "Steel out! Bandits!"};
                    static const char* const kGone[] = {"Where did he go?", "Gone. For now.", "Must have been the wind. With boots on."};
                    static const char* const kHelp[] = {"Guards! Over there!", "Help! They are killing him!", "Come quickly!"};
                    static const char* const kEnough[] = {"Not worth it!", "Enough! I am leaving!", "Every man for himself!"};
                    static const char* const kWhat[] = {"What was that?", "Who is there?", "Did you hear something?"};
                    if (p != nullptr && away < 34.0f) {
                        const char* const* lines = e.amount == people::kLost ? kGone : e.amount == people::kAlarm ? kHelp
                            : e.amount == people::kGivesUp ? kEnough : e.amount == people::kHeard ? kWhat
                            : p->decl.role == people::Role::Bandit ? kBandit : kGuard;
                        say(e.who, lines[(e.who + talkLine_++) % 3], 2.6f);
                    }
                    break;
                }
                case people::Event::Kind::StrikesPlayer: {
                    quietClock_ = 0.0f;
                    const glm::vec3 to(-e.dir.x, 0.0f, -e.dir.z);
                    // A guard only covers what the player looks at.
                    const bool wasBlocking = playerCombat_.blocking;
                    if (glm::dot(crowdPlayer().forward, to) < 0.2f) playerCombat_.blocking = false;
                    const float tough = stats::woundShare(sheet_) * (1.0f - knack("armour"));
                    // The slow blow with everything behind it goes through a guard that only stands there.
                    if (e.heavy && playerCombat_.blocking) {
                        playerCombat_.stamina = std::max(0.0f, playerCombat_.stamina - 34.0f * (1.0f - knack("guard")));
                        if (playerCombat_.stamina < 1.0f || !shieldOn_) playerCombat_.blocking = false;
                        combatCameraKick_ = std::max(combatCameraKick_, 0.08f);
                    }
                    const combat::IncomingResult r = combat::applyIncomingAttack(playerCombat_, e.amount * tough, true, now);
                    if (playerCombat_.alive && !r.guardBroken) playerCombat_.blocking = wasBlocking;
                    const glm::vec3 clash = walkFootPos_ + glm::vec3(0.0f, 1.2f, 0.0f) + to * 0.6f;
                    if (r.parried) {
                        if (people::Person* p = crowd_.find(e.who)) {
                            p->swing = -1.0f;
                            p->mood = people::Mood::Hurt;
                            p->clock = -0.7f; // off balance for longer
                            p->hurt = 1.0f;
                        }
                        spawnClashAt(clash, -to);
                        foleyAudioPlay(FoleyKind::ParryRing, 0.8f, &clash);
                        practise(stats::Agility, 1.5f);
                        practise(stats::Defence, 6.0f);
                    } else if (r.blocked) {
                        spawnClashAt(clash, -to);
                        foleyAudioPlay(shieldOn_ ? FoleyKind::ShieldThud : FoleyKind::ParryRing, 0.6f, &clash);
                        practise(stats::Defence, 3.0f);
                    } else if (r.hit) {
                        foleyAudioPlay(FoleyKind::Punch, 0.7f, &clash);
                        combatCameraKick_ = std::max(combatCameraKick_, 0.06f);
                        hurtFlash_ = 1.0f;
                        practise(stats::Endurance, 0.6f);
                    }
                    std::printf("[people] %d strikes the player: hit=%d blocked=%d parried=%d dodged=%d, health %.0f\n", e.who,
                        r.hit ? 1 : 0, r.blocked ? 1 : 0, r.parried ? 1 : 0, r.dodged ? 1 : 0, static_cast<double>(playerCombat_.health));
                    break;
                }
                case people::Event::Kind::Hit:
                    if (away > 40.0f) break;
                    if (e.amount <= 0.0f) {
                        meshlet_.spawnClashSparks(e.at, e.dir, 12);
                        foleyAudioPlay(FoleyKind::ParryRing, 0.55f, &e.at);
                    } else {
                        foleyAudioPlay(FoleyKind::Punch, 0.65f, &e.at);
                    }
                    break;
                case people::Event::Kind::Died:
                    for (size_t i = 0; i < crowd_.all.size(); ++i) {
                        if (crowd_.all[i].id == e.who) meshlet_.setPersonGone(i);
                    }
                    if (away < 40.0f) foleyAudioPlay(FoleyKind::ClothRoll, 0.8f, &e.at);
                    std::printf("[people] %d is down at (%.1f %.1f)\n", e.who, static_cast<double>(e.at.x), static_cast<double>(e.at.z));
                    break;
                case people::Event::Kind::Step: break;
            }
        }
    }

    // The player's blow with whatever is in hand. True when somebody was in the way of it.
    bool strikePeople(float reach) {
        if (renderSettings_.playerMode != "walk") return false;
        const bool sword = meshlet_.playerSwordEquipped();
        const std::string& tool = renderSettings_.breakTool;
        const survival::Item* held = rules().item(heldItem_);
        float damage = sword ? (held != nullptr && held->damage > 0.0f ? held->damage : 27.0f) : tool == "sledgehammer" ? 26.0f
            : tool == "axe" ? 22.0f : tool == "pickaxe" ? 20.0f : tool == "spade" || tool == "hoe" ? 14.0f : tool == "stick" ? 9.0f : 7.0f;
        damage *= 0.70f + 0.75f * sheet_.grade(stats::Strength);
        damage *= sword ? (0.80f + 0.70f * sheet_.grade(stats::Blades)) * (1.0f + knack("weapon_damage")) : 1.0f;
        if (held != nullptr) damage *= handlingOf(*held);
        damage *= 0.6f + 0.4f * std::clamp(playerCombat_.stamina / combat::kMaxStamina * 2.0f, 0.0f, 1.0f);
        if (strikeAnimal(reach, damage)) return true;
        if (crowd_.all.empty()) return false;
        std::vector<people::Event> events;
        const people::Player me = crowdPlayer();
        // From behind and unseen: one good blow is enough for most.
        if (const people::Person* p = crowd_.nearestTo(me.pos + me.forward * 1.1f, 1.4f, true); p != nullptr && me.sneaking &&
            p->foe == -2 && glm::dot(glm::vec3(std::sin(p->yaw), 0.0f, std::cos(p->yaw)), me.forward) > 0.4f) {
            damage *= 3.0f + 2.0f * knack("sneak_damage");
        }
        const int who = crowd_.playerStrikes(me, reach, damage, crowdWorld(), events);
        if (who < 0) return false;
        quietClock_ = 0.0f;
        combatCameraKick_ = std::max(combatCameraKick_, 0.03f);
        playerCombat_.hitStopUntil = std::max(playerCombat_.hitStopUntil, combatNow() + 0.05f);
        strikeNoise_ = 15.0f;
        practise(stats::Strength, 1.2f);
        practise(stats::Agility, 0.6f);
        if (sword) practise(stats::Blades, 0.15f * damage);
        handleCrowdEvents(events);
        if (const people::Person* p = crowd_.find(who)) {
            std::printf("[people] player hits %d for %.0f, %.0f left\n", who, static_cast<double>(damage), static_cast<double>(p->health));
        }
        return true;
    }

    // ------------------------------------------------------------ E on a person
    people::Person* personInReach() {
        const people::Player me = crowdPlayer();
        people::Person* best = nullptr;
        float bestScore = 1e9f;
        for (people::Person& p : crowd_.all) {
            if (!personThere(p) || std::fabs(p.pos.y - me.pos.y) > 1.6f || p.looted) continue;
            const glm::vec3 d(p.pos.x - me.pos.x, 0.0f, p.pos.z - me.pos.z);
            const float l = glm::length(d);
            if (l > 2.7f || (l > 0.6f && glm::dot(d / l, me.forward) < 0.55f)) continue;
            if (l < bestScore) {
                bestScore = l;
                best = &p;
            }
        }
        return best;
    }

    bool interactPerson() {
        people::Person* p = personInReach();
        if (p == nullptr) return false;
        if (!p->alive()) {
            const int id = p->id;
            const glm::vec3 at = p->pos + glm::vec3(0.0f, 0.2f, 0.0f);
            reachFor(motion::Act::PickUp, at, [this, id]() { openBody(id); });
            return true;
        }
        if (p->foe != -2 || p->decl.role == people::Role::Bandit) return false;
        beginTalk(*p);
        return true;
    }

    const survival::Item* survivalItem(const std::string& id) { return rules().item(id); }

    // ------------------------------------------------------------ talking
    void beginTalk(people::Person& p) {
        turnBodyTo(p.pos + glm::vec3(0.0f, 1.3f, 0.0f));
        if (p.decl.role != people::Role::Steward) {
            static const char* const kVillager[] = {
                "Mild weather. The wheat likes it.", "Mind the bridge after rain, it is slippery.",
                "They say there is a library in the woods. All those books and nobody to read them.",
                "If you find herbs by the stream, I would not say no.", "Have you been down to the sea? The gulls own it now.",
                "Knock before you enter. And do not knock with that pickaxe.",
            };
            static const char* const kGuard[] = {
                "Keep to the road after dark.", "All quiet. Which is how I like it.",
                "Bandits, up past the ruins. Bring a shield.", "Move along, friend.",
            };
            const bool guard = p.decl.role == people::Role::Guard;
            const int n = guard ? 4 : 6;
            say(p.id, (guard ? kGuard : kVillager)[(p.id * 3 + talkLine_++) % n]);
            return;
        }
        talkTo_ = p.id;
        llmChatOpen_ = true;
        talkFocus_ = true;
        llmInput_[0] = '\0';
        if (talkMemory_[p.id].empty()) say(p.id, "Well met. What can I do for you?", 8.0f);
    }

    void endTalk() {
        talkTo_ = -1;
        llmChatOpen_ = false;
    }

    void askPerson(const std::string& text) {
        const people::Person* p = crowd_.find(talkTo_);
        if (p == nullptr || text.empty() || llmClient_.busy()) return;
        std::string others;
        int bandits = 0;
        for (const people::Person& o : crowd_.all) {
            if (!o.alive()) continue;
            if (o.decl.role == people::Role::Bandit) ++bandits;
            else if (o.id != p->id && !o.decl.name.empty() && others.size() < 160u) others += (others.empty() ? "" : ", ") + o.decl.name;
        }
        std::string actions, emotions;
        for (const std::string& a : llmgrammar::actions()) actions += (actions.empty() ? "" : ", ") + a;
        for (const std::string& e : llmgrammar::emotions()) emotions += (emotions.empty() ? "" : ", ") + e;
        std::string scene = std::filesystem::path(renderSettings_.sceneManifestPath).stem().stem().string();
        std::replace(scene.begin(), scene.end(), '_', ' ');
        std::string system = "You are " + personName(*p) + ", " +
            (p->decl.about.empty() ? std::string("a steward who looks after this place") : p->decl.about) +
            ". You live in a medieval world, at a place called " + scene + ". You know nothing of later times and you never "
            "say that you are a program. Speak plainly, in character, in the language the traveller uses. "
            "People you know: " + (others.empty() ? "few" : others) + ". Bandits still at large nearby: " + std::to_string(bandits) +
            ". The traveller carries " + (heldItem_.empty() ? std::string("nothing in the hands") : invDisplayName(heldItem_)) +
            " and is " + (playerCombat_.health < 40.0f ? "badly hurt" : playerCombat_.health < 80.0f ? "hurt" : "well") + ". "
            "Reply ONLY with compact JSON: {\"speech\":\"...\",\"emotion\":\"...\",\"action\":\"...\",\"target\":\"...\"}. "
            "speech: under 40 words. action: one of " + actions + ". Use move_to with target 'player' to come along with the "
            "traveller, stop to stay or go home, talk when nothing needs doing. emotion: one of " + emotions + ".";
        std::deque<std::string>& memory = talkMemory_[p->id];
        if (!memory.empty()) {
            system += " So far:";
            for (const std::string& line : memory) system += " " + line;
        }
        asked_ = p->id;
        askedText_ = text;
        llmClient_.submit(system, text);
        memory.push_back("Traveller: " + text);
        while (memory.size() > 10u) memory.pop_front();
    }

    std::string askedText_;

    // Without a language model running they still answer, shortly.
    static std::string plainAnswer(const std::string& text, std::string& action) {
        std::string t = text;
        for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const auto has = [&](std::initializer_list<const char*> words) {
            for (const char* w : words) {
                if (t.find(w) != std::string::npos) return true;
            }
            return false;
        };
        if (has({"follow", "come with", "come along", "kom med", "f\xC3\xB6lj"})) {
            action = "move_to";
            return "Lead on, then. I will keep close.";
        }
        if (has({"stay", "wait", "stop", "go home", "stanna", "v\xC3\xA4nta", "g\xC3\xA5 hem"})) {
            action = "stop";
            return "As you wish. You know where to find me.";
        }
        if (has({"bandit", "danger", "r\xC3\xB6vare"})) return "They keep to the ruins and the old camp. Go with a shield, or with a guard.";
        if (has({"library", "book", "bibliotek"})) return "The library stands in its own woods. Quietest place in the vale.";
        if (has({"castle", "borg"})) return "Up on the hill. Follow the road until it stops being polite.";
        if (has({"sea", "coast", "pier", "harbour", "hav", "brygga"})) return "Follow the river. It knows the way to the sea better than I do.";
        if (has({"help", "work", "hj\xC3\xA4lp", "arbete"})) return "Bring in some wheat, mend a fence, or rid us of those bandits. All three would be welcome.";
        return "Hm. I would have to think about that one.";
    }

    // The answer has come. True when it was for one of the scene's people.
    bool answerFromModel(const LlmResponse& resp) {
        if (asked_ < 0) return false;
        const int who = asked_;
        asked_ = -1;
        people::Person* p = crowd_.find(who);
        if (p == nullptr || !p->alive()) return true;
        std::string action = resp.action, speech = resp.speech;
        if (resp.mock || !resp.ok || speech.empty()) {
            action = "talk";
            speech = plainAnswer(askedText_, action);
        }
        say(who, speech, std::clamp(3.0f + 0.07f * static_cast<float>(speech.size()), 5.0f, 14.0f));
        std::deque<std::string>& memory = talkMemory_[who];
        memory.push_back("You: " + speech);
        while (memory.size() > 10u) memory.pop_front();
        if (action == "move_to" || action == "run_to") p->follow = true;
        else if (action == "stop") p->follow = false;
        std::printf("[people] %s: \"%s\" action=%s%s\n", personName(*p).c_str(), speech.c_str(), action.c_str(),
            resp.mock ? " (no language model running)" : "");
        return true;
    }

    // ------------------------------------------------------------ on the screen
    bool overHead(const glm::vec3& at, ImVec2& out) const {
        const glm::vec4 clip = overlayViewProj() * glm::vec4(at, 1.0f);
        if (clip.w < 0.1f) return false;
        const ImVec2 vp = ImGui::GetMainViewport()->Size;
        out = ImVec2((clip.x / clip.w * 0.5f + 0.5f) * vp.x, (clip.y / clip.w * 0.5f + 0.5f) * vp.y);
        return out.x > -200.0f && out.x < vp.x + 200.0f && out.y > -100.0f && out.y < vp.y + 60.0f;
    }

    std::vector<std::string> wrapped(const std::string& text, float size, float width) const {
        ImFont* font = uiFont_ != nullptr ? uiFont_ : ImGui::GetFont();
        std::vector<std::string> lines(1);
        size_t i = 0;
        while (i < text.size()) {
            size_t j = text.find(' ', i);
            if (j == std::string::npos) j = text.size();
            const std::string word = text.substr(i, j - i);
            const std::string with = lines.back().empty() ? word : lines.back() + " " + word;
            if (!lines.back().empty() && font->CalcTextSizeA(size, FLT_MAX, 0.0f, with.c_str()).x > width) lines.push_back(word);
            else lines.back() = with;
            i = j + 1;
        }
        return lines;
    }

    void drawPeople() {
        const float s = std::max(imguiUiScale_, 1.0f);
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        const ImVec2 vp = ImGui::GetMainViewport()->Size;
        if (hurtFlash_ > 0.01f) { // struck: the edges go red for a moment
            const float a = hurtFlash_ * hurtFlash_;
            const ImU32 on = IM_COL32(120, 10, 6, static_cast<int>(150.0f * a)), off = IM_COL32(120, 10, 6, 0);
            const float w = vp.x * 0.16f, h = vp.y * 0.18f;
            dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(w, vp.y), on, off, off, on);
            dl->AddRectFilledMultiColor(ImVec2(vp.x - w, 0), vp, off, on, on, off);
            dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(vp.x, h), on, on, off, off);
            dl->AddRectFilledMultiColor(ImVec2(0, vp.y - h), vp, off, off, on, on);
            hurtFlash_ = std::max(0.0f, hurtFlash_ - ImGui::GetIO().DeltaTime * 1.8f);
        }
        if (playerDown_) {
            dl->AddRectFilled(ImVec2(0, 0), vp, IM_COL32(8, 5, 4, 170));
            sayText(dl, ImVec2(vp.x * 0.5f, vp.y * 0.44f), 34.0f * s, ScreenLook::kCream, "You have fallen", true, 0.5f);
            sayText(dl, ImVec2(vp.x * 0.5f, vp.y * 0.44f + 44.0f * s), 17.0f * s, ScreenLook::kDim, "Somebody drags you to safety", false, 0.5f);
        }
        if (crowd_.all.empty()) return;
        glm::vec3 eye(0.0f), look(0.0f);
        getActiveCameraVectors(eye, look);
        const people::Person* close = talkTo_ < 0 ? personInReach() : nullptr;
        for (const people::Person& p : crowd_.all) {
            if (!personThere(p)) continue;
            const float d = glm::distance(p.pos, eye);
            const auto said = sayings_.find(p.id);
            const bool fight = p.alive() && p.foe == -1;
            if (d > 26.0f || (said == sayings_.end() && !fight && close != &p)) continue;
            ImVec2 at;
            if (!overHead(p.pos + glm::vec3(0.0f, p.alive() ? 2.02f : 0.7f, 0.0f), at)) continue;
            glm::vec3 hit(0.0f), n(0.0f);
            const glm::vec3 head = p.pos + glm::vec3(0.0f, 1.6f, 0.0f);
            const float hl = glm::distance(head, eye);
            if (p.alive() && hl > 0.8f && meshlet_.sandboxRaycastSolid(eye, (head - eye) / hl, hl - 0.4f, hit, n)) continue; // behind a wall
            float y = at.y;
            if (fight) {
                const float w = 74.0f * s, h = 6.0f * s;
                const float full = p.decl.role == people::Role::Guard ? 130.0f : 110.0f;
                dl->AddRectFilled(ImVec2(at.x - w * 0.5f, y - h), ImVec2(at.x + w * 0.5f, y), IM_COL32(16, 14, 11, 190), h * 0.5f);
                dl->AddRectFilled(ImVec2(at.x - w * 0.5f, y - h), ImVec2(at.x - w * 0.5f + w * std::clamp(p.health / full, 0.0f, 1.0f), y),
                    IM_COL32(186, 62, 48, 235), h * 0.5f);
                y -= h + 5.0f * s;
            }
            if (said != sayings_.end() && p.id != talkTo_) {
                const float size = 16.0f * s;
                const std::vector<std::string> lines = wrapped(said->second.text, size, 300.0f * s);
                float w = 0.0f;
                ImFont* font = uiFont_ != nullptr ? uiFont_ : ImGui::GetFont();
                for (const std::string& l : lines) w = std::max(w, font->CalcTextSizeA(size, FLT_MAX, 0.0f, l.c_str()).x);
                const float h = static_cast<float>(lines.size()) * (size + 3.0f * s);
                const ImVec2 a(at.x - w * 0.5f - 12.0f * s, y - h - 18.0f * s), b(at.x + w * 0.5f + 12.0f * s, y - 4.0f * s);
                dl->AddRectFilled(a, b, ScreenLook::kPanel, 6.0f * s);
                dl->AddRect(a, b, ScreenLook::kEdge, 6.0f * s, 0, s);
                for (size_t k = 0; k < lines.size(); ++k) {
                    sayText(dl, ImVec2(at.x, a.y + 7.0f * s + static_cast<float>(k) * (size + 3.0f * s)), size, ScreenLook::kCream, lines[k], false, 0.5f);
                }
            } else if (close == &p && !fight && p.id != talkTo_) {
                const std::string hint = p.alive() ? personName(p) + "    E  talk" : "E  search";
                sayText(dl, ImVec2(at.x + s, y - 22.0f * s + s), 16.0f * s, IM_COL32(0, 0, 0, 200), hint, true, 0.5f);
                sayText(dl, ImVec2(at.x, y - 22.0f * s), 16.0f * s, ScreenLook::kCream, hint, true, 0.5f);
            }
        }
        if (talkTo_ >= 0) drawTalk(s, vp);
    }

    void drawTalk(float s, const ImVec2& vp) {
        const people::Person* p = crowd_.find(talkTo_);
        if (p == nullptr) return;
        const float w = std::min(760.0f * s, vp.x - 40.0f * s);
        ImGui::SetNextWindowPos(ImVec2(vp.x * 0.5f, vp.y - 26.0f * s), ImGuiCond_Always, ImVec2(0.5f, 1.0f));
        ImGui::SetNextWindowSize(ImVec2(w, 0.0f), ImGuiCond_Always);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertU32ToFloat4(ScreenLook::kPanel));
        ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(ScreenLook::kEdge));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(ScreenLook::kSlot));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f * s, 16.0f * s));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f * s);
        if (ImGui::Begin("##talk", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
            if (uiFontBold_ != nullptr) ImGui::PushFont(uiFontBold_, 20.0f * s);
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ScreenLook::kGold), "%s", personName(*p).c_str());
            if (uiFontBold_ != nullptr) ImGui::PopFont();
            std::string text;
            if (const auto it = sayings_.find(p->id); it != sayings_.end()) text = it->second.text;
            if (asked_ == p->id) {
                text = llmBubbleText();
                if (text.empty() || text == llmLast_.speech) text = "...";
            } else if (text.empty()) {
                for (const std::string& l : talkMemory_[p->id]) {
                    if (l.rfind("You: ", 0) == 0) text = l.substr(5);
                }
            }
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopTextWrapPos();
            ImGui::Dummy(ImVec2(1.0f, 6.0f * s));
            ImGui::SetNextItemWidth(-1.0f);
            if (talkFocus_) {
                ImGui::SetKeyboardFocusHere();
                talkFocus_ = false;
            }
            if (ImGui::InputTextWithHint("##say", "Say something, or press Esc to leave", llmInput_, sizeof(llmInput_),
                    ImGuiInputTextFlags_EnterReturnsTrue)) {
                askPerson(llmInput_);
                llmInput_[0] = '\0';
                talkFocus_ = true;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) endTalk();
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(3);
    }

    float hurtFlash_ = 0.0f;
