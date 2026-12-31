    // Included inside class App (main.cpp): saving and loading whole worlds.
    // The storage is the project system (projects/worlds/<name>.scene.json); this is the part
    // people see: one window with a name, a save button, where the player starts, and the list.

    bool saveWorldOpen_ = false;
    std::string saveWorldNote_;
    std::string deleteAsked_;
    PlayerPose startPose_;               // where a visitor of the saved world begins
    std::string startPoseFor_;           // the scene it belongs to

    // The start the loaded scene came with, unless "Start here" changed it.
    const PlayerPose& worldStart() {
        if (startPoseFor_ != renderSettings_.sceneManifestPath) {
            startPoseFor_ = renderSettings_.sceneManifestPath;
            startPose_ = meshlet_.playerPose();
        }
        return startPose_;
    }

    void startHere() {
        worldStart();
        PlayerPose p;
        p.present = true;
        p.mode = "walk";
        glm::vec3 eye = flyPos_;
        if (renderSettings_.playerMode == "walk") {
            eye = walkFootPos_ + glm::vec3(0.0f, 1.62f, 0.0f);
        } else {
            glm::vec3 hit(0.0f), n(0.0f); // straight down from the camera
            if (meshlet_.sandboxRaycast(flyPos_, glm::vec3(0.0f, -1.0f, 0.0f), 200.0f, hit, n)) eye.y = hit.y + 1.64f;
            else eye.y = meshlet_.sandboxTerrainHeightAt(flyPos_.x, flyPos_.z) + 1.64f;
        }
        p.position = eye;
        p.yaw = flyYaw_;
        startPose_ = p;
        saveWorldNote_ = "The player will start here. Save to keep it.";
        std::printf("[world] start set to (%.1f %.1f %.1f)\n", static_cast<double>(eye.x), static_cast<double>(eye.y), static_cast<double>(eye.z));
    }

    // Saved while playing: go on from here. Saved from the editor: begin at the start.
    PlayerPose poseToSave() {
        PlayerPose p;
        p.present = true;
        p.mode = "walk";
        if (renderSettings_.playerMode == "walk") {
            p.position = walkFootPos_ + glm::vec3(0.0f, 1.62f, 0.0f);
            p.yaw = flyYaw_;
            p.pitch = flyPitch_;
            return p;
        }
        const PlayerPose& start = worldStart();
        if (start.present) {
            p.position = start.position;
            p.yaw = start.yaw;
            return p;
        }
        p.position = glm::vec3(flyPos_.x, meshlet_.sandboxTerrainHeightAt(flyPos_.x, flyPos_.z) + 1.64f, flyPos_.z);
        p.yaw = flyYaw_;
        return p;
    }

    // What belongs to the world under its old file moves along to the new one.
    void worldSavedAs(const std::string& path) {
        startPose_ = meshlet_.playerPose();
        startPoseFor_ = path;
        if (survivalScene_ == path) return;
        survivalScene_ = path; // the same ground, still being played: its fields stay
        savePlayerProgress();
    }

    std::string sceneTitle() const {
        for (const GameDemoScene& s : gameProfile_.demoScenes) {
            if (s.sceneFile == renderSettings_.sceneManifestPath) return s.title;
        }
        const std::string stem = std::filesystem::path(renderSettings_.sceneManifestPath).stem().stem().string();
        return stem.empty() ? std::string("My world") : ProjectStore::displayNameFromSlug(stem);
    }

    void openSaveWorld() {
        saveWorldOpen_ = true;
        saveWorldNote_.clear();
        deleteAsked_.clear();
        refreshProjectList();
        if (activeProjectSlug_.empty()) {
            std::string name = "My " + sceneTitle();
            for (int k = 2; projects_.exists(ProjectStore::slugify(name)) && k < 100; ++k) name = "My " + sceneTitle() + " " + std::to_string(k);
            std::snprintf(projectNameBuf_, sizeof(projectNameBuf_), "%s", name.c_str());
            projectDescBuf_[0] = '\0';
        }
    }

    void playSavedWorld(const ProjectInfo& p) {
        GameDemoScene s;
        s.id = p.slug;
        s.title = p.name;
        s.sceneFile = p.scenePath;
        startGameDemo(s);
        activeProjectSlug_ = p.slug; // F6 saves over it
        renderSettings_.quickSavePath = p.scenePath;
        std::snprintf(projectNameBuf_, sizeof(projectNameBuf_), "%s", p.name.c_str());
        std::snprintf(projectDescBuf_, sizeof(projectDescBuf_), "%s", p.description.c_str());
    }

    void drawSaveWorld() {
        if (!saveWorldOpen_) return;
        const float s = std::max(imguiUiScale_, 1.0f);
        const ImVec2 vp = ImGui::GetMainViewport()->Size;
        ImGui::SetNextWindowPos(ImVec2(vp.x * 0.5f, vp.y * 0.46f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(560.0f * s, 520.0f * s), ImGuiCond_Appearing);
        if (ImGui::Begin("Save world", &saveWorldOpen_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextUnformatted("Name");
            ImGui::SetNextItemWidth(-1.0f);
            const bool enter = ImGui::InputText("##worldname", projectNameBuf_, sizeof(projectNameBuf_), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::TextUnformatted("Note");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputText("##worldnote", projectDescBuf_, sizeof(projectDescBuf_));
            const std::string slug = ProjectStore::slugify(projectNameBuf_);
            const bool there = projects_.exists(slug);
            const bool named = projectNameBuf_[0] != '\0';
            ImGui::BeginDisabled(!named);
            if (ImGui::Button(there && slug == activeProjectSlug_ ? "Save" : there ? "Replace that world" : "Save world", ImVec2(170.0f * s, 34.0f * s)) || (enter && named)) {
                const bool ok = saveProjectByName(projectNameBuf_, projectDescBuf_, "window", false);
                saveWorldNote_ = ok ? "Saved as " + std::string(projectNameBuf_) : "Could not be saved. See the messages.";
                refreshProjectList();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Player starts here", ImVec2(170.0f * s, 34.0f * s))) startHere();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("The place below the camera, looking the same way");
            if (!saveWorldNote_.empty()) ImGui::TextColored(ImVec4(0.88f, 0.73f, 0.44f, 1.0f), "%s", saveWorldNote_.c_str());
            ImGui::Separator();
            ImGui::TextUnformatted("Saved worlds");
            if (ImGui::BeginChild("##worlds", ImVec2(0.0f, 0.0f))) {
                if (projectList_.empty()) ImGui::TextDisabled("None yet.");
                for (size_t i = 0; i < projectList_.size(); ++i) {
                    const ProjectInfo p = projectList_[i]; // a copy: the list may change below
                    ImGui::PushID(p.slug.c_str());
                    ImGui::Text("%s%s", p.name.c_str(), p.slug == activeProjectSlug_ ? "   (open)" : "");
                    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 190.0f * s);
                    if (ImGui::Button("Open", ImVec2(60.0f * s, 0.0f))) {
                        openProjectBySlug(p.slug, "window");
                        saveWorldNote_ = "Opened " + p.name;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button(deleteAsked_ == p.slug ? "Really delete" : "Delete", ImVec2(110.0f * s, 0.0f))) {
                        if (deleteAsked_ == p.slug) {
                            deleteProjectBySlug(p.slug, "window");
                            deleteAsked_.clear();
                            refreshProjectList();
                        } else {
                            deleteAsked_ = p.slug;
                        }
                    }
                    ImGui::TextDisabled("%s%s%s", ProjectStore::formatTime(p.modifiedEpoch).c_str(), p.description.empty() ? "" : "   ", p.description.c_str());
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
        }
        ImGui::End();
    }
