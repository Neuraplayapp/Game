// L10a: embedded Lua scripting core: sandboxed scripts, triggers, the editor
// command bridge and per-frame time limits. Headlessly testable: no renderer
// or SDL dependencies; the host supplies callbacks for editor commands, logs
// and object lookup.
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace script {

enum class TriggerShape { Box, Sphere };

struct HostCallbacks {
    // Runs an editor command by registry token ("undo", "save", "drop_to_surface", ...).
    // Returns an empty string on success, else the failure/unavailable reason.
    std::function<std::string(const std::string& token)> runCommand;
    // Engine log sink; each message is a complete line without trailing newline.
    std::function<void(const std::string&)> log;
    // Object lookup for safe script access by object id (0 = not found).
    std::function<uint64_t(const std::string& name)> findObject;
    std::function<bool(uint64_t id, glm::vec3& outPosition)> objectPosition;
};

class Runtime {
public:
    struct Impl;
    Runtime();
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    void setHost(HostCallbacks host);
    // Creates the sandboxed VM (base, string, table, math only). Idempotent.
    void init();

    // Loads and runs a script file. On failure the error is reported (file:line:
    // message) and the script is disabled; the VM and all other scripts keep running.
    bool runFile(const std::string& path);
    // Loads and runs a source string; `name` is used as the chunk name in errors.
    bool runString(const std::string& name, const std::string& code);

    // Re-runs every successfully loaded file in order. Triggers are cleared first;
    // a broken script stays disabled until the next reload succeeds.
    bool reloadAll();

    // Advances the clock and fires enter/leave callbacks for the player position.
    void update(float dt, const glm::vec3& playerPos);
    // Fires break/burn/flood/noise callbacks for triggers containing `position`.
    void emit(const std::string& eventName, const glm::vec3& position,
              const std::string& objectName);

    size_t triggerCount() const;
    size_t loadedFileCount() const;
    const std::vector<std::string>& loadedFiles() const;
    int errorCount() const;
    const std::string& lastError() const;
    bool scriptBroken(const std::string& name) const;
    int triggersFired() const;
    double scriptTime() const;

    // Self-contained test: sandbox, triggers, commands, error stop, time limit, recovery.
    static bool selfTest(std::string& report);

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace script
