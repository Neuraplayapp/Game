    // Included inside class App (main.cpp): what the player's steps and the world around sound
    // like, settled snow, and footprints in ground that takes them.

    enum class Ground { Soft, Mud, Snow, Grass, Gravel, Sand, Leaves, Water, Stone, Cobble, Wood, Straw, Count };

    struct Footprint {
        glm::vec3 pos{0.0f};
        float size = 0.15f; // half length
        float yaw = 0.0f;
        float side = 1.0f;
        float depth = 0.5f;
        float at = 0.0f;
        bool hoof = false;
    };
    static constexpr uint32_t kMaxFootprints = 96;
    std::vector<Footprint> footprints_;
    float snowCover_ = 0.0f;
    bool leftFoot_ = false;
    float landingImpulse_ = 0.0f;
    Ground ground_ = Ground::Soft;

    // Around the listener, looked up once a second.
    struct Soundscape {
        float fire = 0.0f;
        float forest = 0.0f;
        float shelter = 0.0f; // a roof overhead
        glm::vec3 water{0.0f};
        float waterNear = 0.0f; // 0..1
        std::vector<glm::vec3> animals;
        float clock = 0.0f;
        float waterClock = 0.0f;
        float animalClock = 6.0f;
        float waveClock = 1.0f;
    };
    Soundscape around_;

    static float footprintLife() { return 90.0f; }

    static bool nameHas(const std::string& name, std::initializer_list<const char*> words) {
        for (const char* w : words) {
            if (name.find(w) != std::string::npos) return true;
        }
        return false;
    }

    Ground groundFromTexture(const std::string& t) const {
        if (nameHas(t, {"snow"})) return Ground::Snow;
        if (nameHas(t, {"mud"})) return Ground::Mud;
        if (nameHas(t, {"sand"})) return Ground::Sand;
        if (nameHas(t, {"leaves", "leaf", "forest", "forrest"})) return Ground::Leaves;
        if (nameHas(t, {"gravel", "pebble"})) return Ground::Gravel;
        if (nameHas(t, {"grass", "moss"})) return Ground::Grass;
        if (nameHas(t, {"cobble", "path"})) return Ground::Cobble;
        if (nameHas(t, {"rock", "cliff", "stone", "marble", "brick"})) return Ground::Stone;
        if (nameHas(t, {"oak", "wood", "plank"})) return Ground::Wood;
        return Ground::Soft;
    }

    // What is under this foot. Looks at the thing stood on, then at the terrain's own layers.
    Ground groundUnder(const glm::vec3& foot) const {
        const float earth = meshlet_.sandboxTerrainHeightAt(foot.x, foot.z);
        if (gWaterEnabled && gWaterLevel > foot.y + 0.04f) return Ground::Water;
        const int body = meshlet_.sandboxRaycastBodyIndex(foot + glm::vec3(0.0f, 0.35f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 0.75f);
        const bool snowed = snowCover_ > 0.45f && around_.shelter < 0.5f;
        if (body >= 0) {
            const std::string name = meshlet_.sandboxBodyAssetName(static_cast<uint32_t>(body));
            if (nameHas(name, {"water"})) return Ground::Water;
            if (snowed) return Ground::Snow;
            if (nameHas(name, {"straw", "hay", "thatch"})) return Ground::Straw;
            if (nameHas(name, {"ground_plate"})) return Ground::Soft;
            if (nameHas(name, {"road_dirt", "road_mud"})) return Ground::Soft;
            switch (classifyBreakMaterial(name, "")) {
                case BreakMaterial::TimberBeam:
                case BreakMaterial::PlankDoor: return Ground::Wood;
                case BreakMaterial::CobblePaving: return Ground::Cobble;
                case BreakMaterial::Foliage: return Ground::Leaves;
                case BreakMaterial::Thatch: return Ground::Straw;
                case BreakMaterial::Earth: return Ground::Soft;
                default:
                    if (foot.y > earth + 0.10f || !nameHas(name, {"rock_moss", "grass"})) return Ground::Stone;
                    break;
            }
        }
        if (snowed) return Ground::Snow;
        if (farm_.nearest(foot, 0.8f) >= 0) return Ground::Soft;
        const float wet = std::max(renderSettings_.weather.wetness, renderSettings_.weather.rainIntensity);
        const auto& ops = meshlet_.sandboxWorld().csgOps();
        for (size_t i = ops.size(); i-- > 0;) { // the last thing done to this spot decides
            const CsgOp& op = ops[i];
            const float d = glm::length(glm::vec2(op.center.x - foot.x, op.center.z - foot.z));
            if (d > op.radius * 0.8f || std::fabs(op.center.y - foot.y) > op.radius + 1.0f) continue;
            if (op.type == CsgOpType::CarveSphere && op.radius < 1.2f) return wet > 0.5f ? Ground::Mud : Ground::Soft; // dug
            if (op.type != CsgOpType::PaintLayer) continue;
            if (op.layer == 1) return Ground::Stone;
            if (op.layer == 2) return Ground::Gravel;
            if (op.layer == 2 && !renderSettings_.shoreTexture.empty()) return Ground::Sand;
            if (op.layer == 3) return wet > 0.4f ? Ground::Mud : Ground::Soft;
            break;
        }
        const Ground g = groundFromTexture(renderSettings_.primaryGroundTexture);
        if (wet > 0.55f && (g == Ground::Soft || g == Ground::Leaves)) return Ground::Mud;
        if (g == Ground::Soft && around_.forest > 0.55f) return Ground::Leaves;
        return g;
    }

    static FoleyKind stepKind(Ground g, int gear) {
        switch (g) {
            case Ground::Soft: return FoleyKind::StepSoft;
            case Ground::Mud: return FoleyKind::StepMud;
            case Ground::Snow: return FoleyKind::StepSnow;
            case Ground::Grass: return FoleyKind::StepGrass;
            case Ground::Gravel: return FoleyKind::StepGravel;
            case Ground::Sand: return FoleyKind::StepSand;
            case Ground::Leaves: return FoleyKind::StepLeaves;
            case Ground::Straw: return FoleyKind::StepGrass;
            case Ground::Water: return FoleyKind::StepWater;
            case Ground::Wood: return FoleyKind::FootstepWood;
            case Ground::Cobble: return gear == 0 ? FoleyKind::FootstepBare : FoleyKind::FootstepCobble;
            default: return gear == 0 ? FoleyKind::FootstepBare : FoleyKind::FootstepStone;
        }
    }

    static const char* groundName(Ground g) {
        static const char* const names[] = {"soft soil", "mud", "snow", "grass", "gravel", "sand", "leaves", "water",
            "stone", "cobble", "wood", "straw"};
        return names[static_cast<size_t>(g)];
    }

    void footstepSound(float strength, const glm::vec3& foot) {
        const int gear = footstepGearClass();
        const Ground g = groundUnder(foot);
        if (g != ground_) {
            ground_ = g;
            std::printf("[foley] walking on %s\n", groundName(g));
        }
        const FoleyKind k = stepKind(g, gear);
        lastFootstepKind_ = foleyAudioName(k);
        foleyAudioPlay(k, 0.52f * strength * (gear == 0 ? 0.80f : 1.0f), &foot);
        if (gear == 1 && (g == Ground::Stone || g == Ground::Cobble)) foleyAudioPlay(FoleyKind::FootstepBoot, 0.30f * strength, &foot);
        if (gear == 2) { // the weight of the armour under everything, and its rattle
            foleyAudioPlay(FoleyKind::FootstepArmor, 0.34f * strength, &foot);
            foleyAudioPlay(FoleyKind::Armour, 0.24f * strength, &foot);
        } else if (gear == 1) {
            foleyAudioPlay(FoleyKind::Armour, 0.10f * strength, &foot);
        }
        if (gear == 0) ++footstepCountBare_;
        else if (gear == 1) ++footstepCountBoot_;
        else ++footstepCountArmor_;
    }

    void leaveFootprint(const glm::vec3& at, float yaw, float side, bool hoof) {
        const Ground g = hoof ? groundUnder(at) : ground_;
        float depth = 0.0f;
        if (g == Ground::Snow) depth = 0.95f;
        else if (g == Ground::Mud) depth = 0.85f;
        else if (g == Ground::Soft) depth = 0.60f;
        else if (g == Ground::Sand) depth = 0.70f;
        if (depth <= 0.0f) return;
        Footprint p;
        const glm::vec3 across(std::cos(yaw), 0.0f, -std::sin(yaw));
        p.pos = at + across * (hoof ? 0.16f : 0.085f) * side;
        p.pos.y = meshlet_.sandboxTerrainHeightAt(p.pos.x, p.pos.z);
        p.size = hoof ? 0.085f : 0.145f * std::clamp(eyeHeight() / 1.62f, 0.8f, 1.1f);
        p.yaw = yaw;
        p.side = side;
        p.depth = depth;
        p.at = interactiveElapsed_;
        p.hoof = hoof;
        while (!footprints_.empty() && (footprints_.size() >= kMaxFootprints ||
            interactiveElapsed_ - footprints_.front().at > footprintLife())) footprints_.erase(footprints_.begin());
        footprints_.push_back(p);
    }

    void footstepFoleyStep(float clampedDt, float speed, bool grounded, bool sneaking, const glm::vec3& footPos) {
        if (!(grounded && speed > 0.35f)) {
            footstepAccum_ = 0.0f;
            return;
        }
        footstepAccum_ += speed * clampedDt;
        const float legs = std::clamp(eyeHeight() / 1.62f, 0.75f, 1.1f);
        const float stride = (speed > 2.6f ? 1.25f : sneaking ? 0.62f : 0.80f) * legs;
        if (footstepAccum_ < stride) return;
        footstepAccum_ -= stride;
        const float loud = (speed > 2.6f ? 1.0f : 0.74f) * (sneaking ? 0.38f : 1.0f);
        footstepSound(loud, footPos);
        leftFoot_ = !leftFoot_;
        leaveFootprint(footPos, playerYaw_, leftFoot_ ? 1.0f : -1.0f, false);
    }

    void scanSoundscape(const glm::vec3& at) {
        const Soundscape was = around_;
        around_ = Soundscape{};
        around_.waterClock = was.waterClock;
        around_.animalClock = was.animalClock;
        around_.waveClock = was.waveClock;
        float nearestWater = 40.0f;
        const uint32_t n = meshlet_.sandboxBodyCount();
        float trees = 0.0f;
        for (uint32_t i = 0; i < n; ++i) {
            glm::mat4 xf(1.0f);
            if (!meshlet_.sandboxGetBodyTransform(i, xf)) continue;
            const glm::vec3 p(xf[3]);
            const float d = glm::distance(p, at);
            if (d > 45.0f) continue;
            const std::string name = meshlet_.sandboxBodyAssetName(i);
            if (d < 10.0f && nameHas(name, {"fire_pit", "campfire", "bonfire", "brazier", "torch", "fireplace", "fire_light"})) {
                around_.fire = std::max(around_.fire, 1.0f - d / 10.0f);
            } else if (d < 22.0f && nameHas(name, {"tree", "hemlock", "_fir", "pine", "birch", "oak_0"}) && !nameHas(name, {"stump", "log"})) {
                trees += 1.0f;
            } else if (nameHas(name, {"water", "river", "shore_wave"})) {
                // Long bodies: the nearest point of the box, not its middle.
                glm::vec3 lo(0.0f), hi(0.0f);
                glm::vec3 q = p;
                if (meshlet_.sandboxBodyLocalBounds(i, lo, hi)) {
                    q = glm::vec3(xf * glm::vec4(glm::clamp(glm::vec3(glm::inverse(xf) * glm::vec4(at, 1.0f)), lo, hi), 1.0f));
                }
                const float dw = glm::distance(q, at);
                if (dw < nearestWater) {
                    nearestWater = dw;
                    around_.water = q;
                }
            } else if (nameHas(name, {"horse", "deer", "chicken", "cow", "sheep", "goat", "dog"})) {
                around_.animals.push_back(p);
            }
        }
        if (gWaterEnabled) { // the lake or the sea: the closest place where the ground goes under
            for (int k = 0; k < 24; ++k) {
                const float a = 0.2618f * static_cast<float>(k);
                for (float r = 2.0f; r < nearestWater; r += 4.0f) {
                    const float x = at.x + std::cos(a) * r, z = at.z + std::sin(a) * r;
                    if (!insideWorld(glm::vec3(x, 0.0f, z), 0.5f) || meshlet_.sandboxTerrainHeightAt(x, z) > gWaterLevel - 0.02f) continue;
                    nearestWater = r;
                    around_.water = glm::vec3(x, gWaterLevel, z);
                    break;
                }
            }
        }
        around_.waterNear = std::clamp(1.0f - nearestWater / 38.0f, 0.0f, 1.0f);
        around_.forest = std::clamp(trees / 9.0f, 0.0f, 1.0f);
        glm::vec3 hit(0.0f), normal(0.0f);
        int covered = 0;
        for (const glm::vec2& o : {glm::vec2(0.0f), glm::vec2(0.9f, 0.0f), glm::vec2(-0.9f, 0.0f), glm::vec2(0.0f, 0.9f), glm::vec2(0.0f, -0.9f)}) {
            const int over = meshlet_.sandboxRaycastBodyIndex(at + glm::vec3(o.x, 0.2f, o.y), glm::vec3(0.0f, 1.0f, 0.0f), 30.0f);
            if (over >= 0 && !nameHas(meshlet_.sandboxBodyAssetName(static_cast<uint32_t>(over)), {"tree", "hemlock", "_fir", "pine"})) ++covered;
        }
        around_.shelter = static_cast<float>(covered) / 5.0f;
    }

    void updateSoundscape(float dt, const glm::vec3& listener) {
        around_.clock += dt;
        if (around_.clock > 1.0f) {
            scanSoundscape(listener);
            around_.clock = 0.0f;
        }
        // Snow settles while it falls and stays a good while after.
        const bool snowing = renderSettings_.weather.rainIntensity > 0.05f && renderSettings_.weather.rainFallSpeed < 3.0f;
        const float to = snowing || groundFromTexture(renderSettings_.primaryGroundTexture) == Ground::Snow ? 1.0f : 0.0f;
        const float rate = to > snowCover_ ? 1.0f / 45.0f : 1.0f / 240.0f;
        snowCover_ = to > snowCover_ ? std::min(to, snowCover_ + dt * rate) : std::max(to, snowCover_ - dt * rate);
        around_.waveClock -= dt;
        if (gWaterEnabled && around_.waterNear > 0.05f && around_.waveClock <= 0.0f) {
            around_.waveClock = 4.4f + 0.45f * static_cast<float>(static_cast<int>(interactiveElapsed_ * 3.0f) % 5);
            foleyAudioPlay(FoleyKind::Wave, 0.25f + 0.75f * around_.waterNear, &around_.water);
        }
        around_.waterClock -= dt;
        if (!gWaterEnabled && around_.waterNear > 0.05f && around_.waterClock <= 0.0f) {
            around_.waterClock = 1.6f;
            ambienceAudioEmitPoint(AmbiencePointKind::RunningWater, around_.water, 0.25f + 0.75f * around_.waterNear);
        }
        around_.animalClock -= dt;
        if (!around_.animals.empty() && around_.animalClock <= 0.0f) {
            const size_t pick = static_cast<size_t>(interactiveElapsed_ * 7.0f) % around_.animals.size();
            around_.animalClock = 7.0f + 1.7f * static_cast<float>(pick % 7u);
            ambienceAudioEmitPoint(AmbiencePointKind::Animal, around_.animals[pick], 0.6f);
        }
    }
