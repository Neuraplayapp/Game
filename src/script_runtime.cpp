#include "script_runtime.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}

namespace script {
namespace {

constexpr int kInstructionBudget = 500000; // instructions per callback call
constexpr const char* kImplRegistryKey = "zed_script_impl";

struct Trigger {
    int id = 0;
    std::string name;
    std::string script; // owning script display name
    TriggerShape shape = TriggerShape::Box;
    glm::vec3 min{0.0f};
    glm::vec3 max{0.0f};
    glm::vec3 center{0.0f};
    float radius = 1.0f;
    int cbEnter = LUA_NOREF;
    int cbLeave = LUA_NOREF;
    int cbBreak = LUA_NOREF;
    int cbBurn = LUA_NOREF;
    int cbFlood = LUA_NOREF;
    int cbNoise = LUA_NOREF;
    bool playerInside = false;
    bool disabled = false;

    bool contains(const glm::vec3& p) const {
        if (shape == TriggerShape::Sphere) {
            const glm::vec3 d = p - center;
            return glm::dot(d, d) <= radius * radius;
        }
        return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y &&
            p.z >= min.z && p.z <= max.z;
    }

    int callbackFor(const std::string& eventName) const {
        if (eventName == "break") return cbBreak;
        if (eventName == "burn") return cbBurn;
        if (eventName == "flood") return cbFlood;
        if (eventName == "noise") return cbNoise;
        return LUA_NOREF;
    }
};

void instructionHook(lua_State* L, lua_Debug*) {
    luaL_error(L, "time limit per frame exceeded");
}

} // namespace

struct Runtime::Impl {
    lua_State* L = nullptr;
    HostCallbacks host;
    std::vector<Trigger> triggers;
    std::vector<std::string> fileList;      // every path passed to runFile (reload order)
    std::vector<std::string> loadedFiles;   // files that loaded in the latest pass
    std::vector<std::string> brokenFiles;
    int errorCount = 0;
    std::string lastError;
    std::string currentScript = "init";
    int triggersFired = 0;
    int nextTriggerId = 1;
    double time = 0.0;
    double lastFrameMs = 0.0;
    int budget = kInstructionBudget;

    ~Impl() {
        if (L != nullptr) {
            lua_close(L);
            L = nullptr;
        }
    }

    void logLine(const std::string& line) {
        if (host.log) host.log(line);
    }

    bool isBroken(const std::string& name) const {
        return std::find(brokenFiles.begin(), brokenFiles.end(), name) != brokenFiles.end();
    }

    void markBroken(const std::string& name) {
        if (!isBroken(name)) brokenFiles.push_back(name);
        for (Trigger& t : triggers) {
            if (t.script == name) t.disabled = true;
        }
    }

    void reportError(const std::string& scriptName, const std::string& msg,
                     const std::string& triggerName, const std::string& eventName,
                     const std::string& objectName) {
        ++errorCount;
        lastError = msg;
        markBroken(scriptName);
        char line[1200];
        if (!triggerName.empty()) {
            std::snprintf(line, sizeof(line),
                "[script] error %s (trigger=%s event=%s object=%s, script %s disabled)",
                msg.c_str(), triggerName.c_str(), eventName.c_str(), objectName.c_str(),
                scriptName.c_str());
        } else {
            std::snprintf(line, sizeof(line), "[script] error %s (script %s disabled)",
                msg.c_str(), scriptName.c_str());
        }
        logLine(line);
    }

    bool pcallWithLimit(int nargs, int nresults) {
        lua_sethook(L, instructionHook, LUA_MASKCOUNT, budget);
        const int rc = lua_pcall(L, nargs, nresults, 0);
        lua_sethook(L, nullptr, 0, 0);
        return rc == LUA_OK;
    }

    std::string popErrorString() {
        const char* s = lua_tostring(L, -1);
        std::string msg = (s != nullptr) ? s : "unknown script error";
        lua_pop(L, 1);
        return msg;
    }

    void pushContext(const char* eventName, const glm::vec3& pos, const std::string& objectName,
                     const Trigger& trig) {
        lua_createtable(L, 0, 9);
        lua_pushstring(L, eventName);
        lua_setfield(L, -2, "event");
        lua_pushnumber(L, pos.x);
        lua_setfield(L, -2, "x");
        lua_pushnumber(L, pos.y);
        lua_setfield(L, -2, "y");
        lua_pushnumber(L, pos.z);
        lua_setfield(L, -2, "z");
        lua_pushstring(L, objectName.c_str());
        lua_setfield(L, -2, "object");
        lua_pushinteger(L, trig.id);
        lua_setfield(L, -2, "trigger");
        lua_pushstring(L, trig.name.c_str());
        lua_setfield(L, -2, "name");
        lua_pushnumber(L, time);
        lua_setfield(L, -2, "time");
    }

    bool fireCallback(Trigger& trig, int ref, const char* eventName, const glm::vec3& pos,
                      const std::string& objectName) {
        if (ref == LUA_NOREF || ref == LUA_REFNIL || trig.disabled) return true;
        lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
        pushContext(eventName, pos, objectName, trig);
        const std::string triggerName = trig.name;
        const std::string triggerScript = trig.script;
        if (!pcallWithLimit(1, 0)) {
            const std::string msg = popErrorString();
            reportError(triggerScript, msg, triggerName, eventName, objectName);
            return false;
        }
        ++triggersFired;
        return true;
    }

    void emitInternal(const std::string& eventName, const glm::vec3& position,
                      const std::string& objectName) {
        if (L == nullptr) return;
        for (size_t i = 0; i < triggers.size(); ++i) {
            Trigger& trig = triggers[i];
            if (trig.disabled) continue;
            const int ref = trig.callbackFor(eventName);
            if (ref == LUA_NOREF || ref == LUA_REFNIL) continue;
            if (!trig.contains(position)) continue;
            fireCallback(trig, ref, eventName.c_str(), position, objectName);
        }
    }

    void clearTriggers() {
        if (L != nullptr) {
            for (Trigger& t : triggers) {
                for (int* ref : {&t.cbEnter, &t.cbLeave, &t.cbBreak, &t.cbBurn, &t.cbFlood,
                         &t.cbNoise}) {
                    if (*ref != LUA_NOREF && *ref != LUA_REFNIL) {
                        luaL_unref(L, LUA_REGISTRYINDEX, *ref);
                    }
                    *ref = LUA_NOREF;
                }
            }
        }
        triggers.clear();
        nextTriggerId = 1;
    }
};

namespace {

Runtime::Impl& implOf(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, kImplRegistryKey);
    Runtime::Impl* im = static_cast<Runtime::Impl*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return *im;
}

std::string joinArgs(lua_State* L, int firstIndex, int count) {
    std::string out;
    for (int i = 0; i < count; ++i) {
        size_t len = 0;
        const char* s = luaL_tolstring(L, firstIndex + i, &len);
        if (i > 0) out += " ";
        if (s != nullptr) out.append(s, len);
        lua_pop(L, 1);
    }
    return out;
}

int l_log(lua_State* L) {
    Runtime::Impl& im = implOf(L);
    const std::string text = joinArgs(L, 1, lua_gettop(L));
    im.logLine("[script] " + text);
    return 0;
}

int l_world_log(lua_State* L) {
    Runtime::Impl& im = implOf(L);
    const std::string text = joinArgs(L, 1, lua_gettop(L));
    im.logLine("[script] " + text);
    return 0;
}

int l_world_command(lua_State* L) {
    Runtime::Impl& im = implOf(L);
    const char* token = luaL_checkstring(L, 1);
    std::string reason;
    if (im.host.runCommand) {
        reason = im.host.runCommand(token);
    } else {
        reason = "no command host";
    }
    if (reason.empty()) {
        lua_pushboolean(L, 1);
        lua_pushstring(L, "");
        return 2;
    }
    lua_pushboolean(L, 0);
    lua_pushstring(L, reason.c_str());
    return 2;
}

int l_world_time(lua_State* L) {
    Runtime::Impl& im = implOf(L);
    lua_pushnumber(L, im.time);
    return 1;
}

int l_world_object(lua_State* L) {
    Runtime::Impl& im = implOf(L);
    const char* name = luaL_checkstring(L, 1);
    uint64_t id = 0;
    if (im.host.findObject) id = im.host.findObject(name);
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    return 1;
}

int l_world_position(lua_State* L) {
    Runtime::Impl& im = implOf(L);
    const uint64_t id = static_cast<uint64_t>(luaL_checkinteger(L, 1));
    glm::vec3 pos(0.0f);
    if (!im.host.objectPosition || !im.host.objectPosition(id, pos)) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushnumber(L, pos.x);
    lua_pushnumber(L, pos.y);
    lua_pushnumber(L, pos.z);
    return 3;
}

int l_world_emit(lua_State* L) {
    Runtime::Impl& im = implOf(L);
    const char* eventName = luaL_checkstring(L, 1);
    const float x = static_cast<float>(luaL_checknumber(L, 2));
    const float y = static_cast<float>(luaL_checknumber(L, 3));
    const float z = static_cast<float>(luaL_checknumber(L, 4));
    const char* objectName = luaL_optstring(L, 5, "");
    im.emitInternal(eventName, glm::vec3(x, y, z), objectName);
    return 0;
}

bool readVec3Field(lua_State* L, int absTable, const char* field, glm::vec3& out) {
    lua_getfield(L, absTable, field);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        return false;
    }
    const int vecIdx = lua_absindex(L, -1);
    bool ok = true;
    float values[3] = {0.0f, 0.0f, 0.0f};
    for (int i = 0; i < 3; ++i) {
        lua_geti(L, vecIdx, i + 1);
        if (!lua_isnumber(L, -1)) ok = false;
        else values[i] = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    if (ok) out = glm::vec3(values[0], values[1], values[2]);
    return ok;
}

int grabFunction(lua_State* L, int absTable, const char* field) {
    lua_getfield(L, absTable, field);
    int ref = LUA_NOREF;
    if (lua_isfunction(L, -1)) {
        ref = luaL_ref(L, LUA_REGISTRYINDEX);
    } else {
        lua_pop(L, 1);
    }
    return ref;
}

int l_world_trigger(lua_State* L) {
    Runtime::Impl& im = implOf(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    const int table = lua_absindex(L, 1);

    Trigger t;
    t.id = im.nextTriggerId++;
    t.script = im.currentScript;

    lua_getfield(L, table, "name");
    t.name = lua_isstring(L, -1) ? lua_tostring(L, -1) : "trigger" + std::to_string(t.id);
    lua_pop(L, 1);

    const char* shape = "box";
    lua_getfield(L, table, "shape");
    if (lua_isstring(L, -1)) shape = lua_tostring(L, -1);
    const std::string shapeStr(shape);
    lua_pop(L, 1);

    if (shapeStr == "box") {
        t.shape = TriggerShape::Box;
        if (!readVec3Field(L, table, "min", t.min) || !readVec3Field(L, table, "max", t.max)) {
            return luaL_error(L, "box trigger '%s' needs min and max {x,y,z}",
                t.name.c_str());
        }
        if (t.min.x > t.max.x || t.min.y > t.max.y || t.min.z > t.max.z) {
            return luaL_error(L, "box trigger '%s' has min > max", t.name.c_str());
        }
    } else if (shapeStr == "sphere") {
        t.shape = TriggerShape::Sphere;
        if (!readVec3Field(L, table, "center", t.center)) {
            return luaL_error(L, "sphere trigger '%s' needs center {x,y,z}", t.name.c_str());
        }
        lua_getfield(L, table, "radius");
        if (!lua_isnumber(L, -1)) {
            lua_pop(L, 1);
            return luaL_error(L, "sphere trigger '%s' needs a radius", t.name.c_str());
        }
        t.radius = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        if (t.radius <= 0.0f) {
            return luaL_error(L, "sphere trigger '%s' radius must be > 0", t.name.c_str());
        }
    } else {
        return luaL_error(L, "unsupported trigger shape '%s' (supported: box, sphere)",
            shapeStr.c_str());
    }

    t.cbEnter = grabFunction(L, table, "on_enter");
    t.cbLeave = grabFunction(L, table, "on_leave");
    t.cbBreak = grabFunction(L, table, "on_break");
    t.cbBurn = grabFunction(L, table, "on_burn");
    t.cbFlood = grabFunction(L, table, "on_flood");
    t.cbNoise = grabFunction(L, table, "on_noise");
    if (t.cbEnter == LUA_NOREF && t.cbLeave == LUA_NOREF && t.cbBreak == LUA_NOREF &&
        t.cbBurn == LUA_NOREF && t.cbFlood == LUA_NOREF && t.cbNoise == LUA_NOREF) {
        return luaL_error(L, "trigger '%s' needs at least one callback", t.name.c_str());
    }

    const int id = t.id;
    const std::string registered = t.name;
    im.triggers.push_back(std::move(t));
    im.logLine("[script] trigger '" + registered + "' registered (" + shapeStr + ", script=" +
        im.currentScript + ")");
    lua_pushinteger(L, id);
    return 1;
}

} // namespace

Runtime::Runtime() : impl_(std::make_unique<Impl>()) {}
Runtime::~Runtime() = default;

void Runtime::setHost(HostCallbacks host) {
    impl_->host = std::move(host);
}

void Runtime::init() {
    if (impl_->L != nullptr) return;
    lua_State* L = luaL_newstate();
    impl_->L = L;
    lua_pushlightuserdata(L, impl_.get());
    lua_setfield(L, LUA_REGISTRYINDEX, kImplRegistryKey);

    // Sandboxed library set: base, string, table, math. No io, os, package,
    // require, debug, coroutine or utf8 (file/network/process access is absent).
    luaL_requiref(L, "_G", luaopen_base, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(L, 1);

    // Remove base functions that could read files or stall the frame.
    for (const char* name : {"dofile", "loadfile", "collectgarbage"}) {
        lua_pushnil(L);
        lua_setglobal(L, name);
    }
    lua_pushcfunction(L, l_log);
    lua_setglobal(L, "print");

    lua_newtable(L); // world
    lua_pushcfunction(L, l_world_log);
    lua_setfield(L, -2, "log");
    lua_pushcfunction(L, l_world_command);
    lua_setfield(L, -2, "command");
    lua_pushcfunction(L, l_world_time);
    lua_setfield(L, -2, "time");
    lua_pushcfunction(L, l_world_object);
    lua_setfield(L, -2, "object");
    lua_pushcfunction(L, l_world_position);
    lua_setfield(L, -2, "position");
    lua_pushcfunction(L, l_world_emit);
    lua_setfield(L, -2, "emit");
    lua_pushcfunction(L, l_world_trigger);
    lua_setfield(L, -2, "trigger");
    lua_setglobal(L, "world");
}

bool Runtime::runString(const std::string& name, const std::string& code) {
    init();
    Impl& im = *impl_;
    lua_State* L = im.L;
    im.currentScript = name;
    // A leading '=' makes Lua report errors as `name:line: message` instead of
    // wrapping the chunk name in `[string "..."]`.
    const std::string chunk = (!name.empty() && (name[0] == '@' || name[0] == '='))
        ? name : ("=" + name);
    if (luaL_loadbufferx(L, code.data(), code.size(), chunk.c_str(), "t") != LUA_OK) {
        const std::string msg = im.popErrorString();
        im.reportError(name, msg, "", "", "");
        return false;
    }
    if (!im.pcallWithLimit(0, 0)) {
        const std::string msg = im.popErrorString();
        im.reportError(name, msg, "", "", "");
        return false;
    }
    return true;
}

bool Runtime::runFile(const std::string& path) {
    init();
    Impl& im = *impl_;
    if (std::find(im.fileList.begin(), im.fileList.end(), path) == im.fileList.end()) {
        im.fileList.push_back(path);
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        im.reportError(path, path + ": cannot open script file", "", "", "");
        return false;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string code = buf.str();
    const std::string chunkName = "@" + path;
    lua_State* L = im.L;
    im.currentScript = path;
    if (luaL_loadbufferx(L, code.data(), code.size(), chunkName.c_str(), "t") != LUA_OK) {
        const std::string msg = im.popErrorString();
        im.reportError(path, msg, "", "", "");
        return false;
    }
    if (!im.pcallWithLimit(0, 0)) {
        const std::string msg = im.popErrorString();
        im.reportError(path, msg, "", "", "");
        return false;
    }
    if (std::find(im.loadedFiles.begin(), im.loadedFiles.end(), path) == im.loadedFiles.end()) {
        im.loadedFiles.push_back(path);
    }
    return true;
}

bool Runtime::reloadAll() {
    init();
    Impl& im = *impl_;
    im.clearTriggers();
    im.brokenFiles.clear();
    im.loadedFiles.clear();
    im.currentScript = "reload";
    bool allOk = true;
    const std::vector<std::string> files = im.fileList;
    for (const std::string& path : files) {
        if (!runFile(path)) allOk = false;
    }
    return allOk;
}

void Runtime::update(float dt, const glm::vec3& playerPos) {
    Impl& im = *impl_;
    if (im.L == nullptr) return;
    const auto start = std::chrono::steady_clock::now();
    im.time += static_cast<double>(dt);
    for (size_t i = 0; i < im.triggers.size(); ++i) {
        Trigger& trig = im.triggers[i];
        if (trig.disabled) continue;
        if (trig.cbEnter == LUA_NOREF && trig.cbLeave == LUA_NOREF) continue;
        const bool inside = trig.contains(playerPos);
        if (inside == trig.playerInside) continue;
        trig.playerInside = inside;
        if (inside) {
            if (trig.cbEnter != LUA_NOREF) {
                im.fireCallback(trig, trig.cbEnter, "enter", playerPos, "player");
            }
        } else if (trig.cbLeave != LUA_NOREF) {
            im.fireCallback(trig, trig.cbLeave, "leave", playerPos, "player");
        }
    }
    im.lastFrameMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
}

void Runtime::emit(const std::string& eventName, const glm::vec3& position,
                   const std::string& objectName) {
    Impl& im = *impl_;
    if (im.L == nullptr) return;
    im.emitInternal(eventName, position, objectName);
}

size_t Runtime::triggerCount() const { return impl_->triggers.size(); }
size_t Runtime::loadedFileCount() const { return impl_->loadedFiles.size(); }
const std::vector<std::string>& Runtime::loadedFiles() const { return impl_->loadedFiles; }
int Runtime::errorCount() const { return impl_->errorCount; }
const std::string& Runtime::lastError() const { return impl_->lastError; }
bool Runtime::scriptBroken(const std::string& name) const { return impl_->isBroken(name); }
int Runtime::triggersFired() const { return impl_->triggersFired; }
double Runtime::scriptTime() const { return impl_->time; }

bool Runtime::selfTest(std::string& report) {
    Runtime rt;
    std::vector<std::string> logs;
    std::vector<std::string> commands;
    HostCallbacks host;
    host.log = [&](const std::string& line) { logs.push_back(line); };
    host.runCommand = [&](const std::string& token) -> std::string {
        commands.push_back(token);
        if (token == "save" || token == "undo" || token == "place_water_plane") return "";
        return "unknown command: " + token;
    };
    host.findObject = [&](const std::string& name) -> uint64_t {
        return name == "stone_wall" ? 42u : 0u;
    };
    host.objectPosition = [&](uint64_t id, glm::vec3& out) -> bool {
        if (id != 42u) return false;
        out = glm::vec3(1.0f, 2.0f, 3.0f);
        return true;
    };
    rt.setHost(host);
    rt.init();

    const char* demo = R"LUA(
world.log('boot')
local okSandbox = (io == nil) and (os == nil) and (require == nil) and
    (dofile == nil) and (loadfile == nil) and (collectgarbage == nil)
assert(okSandbox, 'sandbox library leak')
local id = world.object('stone_wall')
assert(id == 42, 'object id lookup')
local x, y, z = world.position(id)
assert(x == 1 and y == 2 and z == 3, 'object position lookup')
world.trigger{name='gate', shape='box', min={-1,0,-1}, max={1,2,1},
  on_enter=function(c) world.log('enter:'..c.object..'@'..c.name) end,
  on_leave=function(c) world.log('leave:'..c.object..'@'..c.name) end}
world.trigger{name='lamp', shape='sphere', center={5,1,0}, radius=1.5,
  on_break=function(c) world.log('break:'..c.object)
    local ok, err = world.command('undo')
    assert(ok, err)
  end}
world.trigger{name='signal', shape='box', min={8,0,-1}, max={10,2,1},
  on_noise=function(c) world.log('noise:'..c.object..':'..string.format('%.1f', c.x))
  end}
)LUA";
    const bool loaded = rt.runString("selftest.lua", demo);
    const bool sandboxOk = [&]() {
        for (const std::string& l : logs) {
            if (l.find("sandbox library leak") != std::string::npos) return false;
        }
        return loaded;
    }();
    const bool objectsOk = loaded && rt.errorCount() == 0;

    rt.update(1.0f / 60.0f, glm::vec3(5.0f, 1.0f, 5.0f)); // outside
    rt.update(1.0f / 60.0f, glm::vec3(0.0f, 1.0f, 0.0f)); // enter gate
    rt.update(1.0f / 60.0f, glm::vec3(0.0f, 1.0f, 0.0f)); // still inside: no repeat
    rt.update(1.0f / 60.0f, glm::vec3(3.0f, 1.0f, 0.0f)); // leave gate
    rt.emit("break", glm::vec3(5.0f, 1.0f, 0.0f), "lantern");
    rt.emit("noise", glm::vec3(9.0f, 1.0f, 0.0f), "hammer");

    auto countLog = [&](const std::string& needle) {
        return std::count_if(logs.begin(), logs.end(), [&](const std::string& l) {
            return l.find(needle) != std::string::npos;
        });
    };
    const bool enterOk = countLog("enter:player@gate") == 1;
    const bool leaveOk = countLog("leave:player@gate") == 1;
    const bool breakOk = countLog("break:lantern") == 1;
    const bool noiseOk = countLog("noise:hammer:9.0") == 1;
    const bool commandOk = commands.size() == 1 && commands[0] == "undo";

    // Broken script: error inside a callback reports script:line + object and stops itself.
    const bool badLoaded = rt.runString("bad.lua",
        "world.trigger{name='trap', shape='box', min={20,0,20}, max={22,2,22},\n"
        "  on_enter=function(c) error('boom') end}");
    rt.update(1.0f / 60.0f, glm::vec3(21.0f, 1.0f, 21.0f));
    const int errorsAfterBreak = rt.errorCount();
    const bool errLineOk = rt.lastError().find("bad.lua:2:") != std::string::npos &&
        rt.lastError().find("boom") != std::string::npos;
    const bool stoppedOk = rt.scriptBroken("bad.lua") &&
        countLog("(trigger=trap event=enter object=player, script bad.lua disabled)") == 1;
    rt.update(1.0f / 60.0f, glm::vec3(21.0f, 1.0f, 21.0f));
    rt.emit("noise", glm::vec3(21.0f, 1.0f, 21.0f), "x");
    const bool noRepeatError = rt.errorCount() == errorsAfterBreak;

    // Infinite loop: time limit stops the script and the VM stays usable.
    const bool loopStopped = !rt.runString("loop.lua", "while true do end");
    const bool limitOk = rt.lastError().find("time limit per frame exceeded") != std::string::npos &&
        rt.scriptBroken("loop.lua");
    const bool aliveOk = rt.runString("ok.lua", "world.log('alive')") &&
        countLog("[script] alive") == 1;
    const bool shapeOk = !rt.runString("badshape.lua",
        "world.trigger{name='road', shape='spline', on_break=function() end}");
    // Other scripts keep firing after a neighbour broke.
    rt.update(1.0f / 60.0f, glm::vec3(0.0f, 1.0f, 0.0f));
    const bool neighboursOk = countLog("enter:player@gate") == 2;

    const bool ok = sandboxOk && objectsOk && enterOk && leaveOk && breakOk && noiseOk &&
        commandOk && badLoaded && errLineOk && stoppedOk && noRepeatError && loopStopped &&
        limitOk && aliveOk && shapeOk && neighboursOk;
    char buf[600];
    std::snprintf(buf, sizeof(buf),
        "sandbox=%d object=%d enter=%d leave=%d break=%d noise=%d command=%d "
        "errorline=%d stopped=%d norepeat=%d timelimit=%d recover=%d shape=%d neighbours=%d "
        "errors=%d fired=%d",
        sandboxOk ? 1 : 0, objectsOk ? 1 : 0, enterOk ? 1 : 0, leaveOk ? 1 : 0,
        breakOk ? 1 : 0, noiseOk ? 1 : 0, commandOk ? 1 : 0, errLineOk ? 1 : 0,
        stoppedOk ? 1 : 0, noRepeatError ? 1 : 0, limitOk ? 1 : 0, aliveOk ? 1 : 0,
        shapeOk ? 1 : 0, neighboursOk ? 1 : 0, rt.errorCount(), rt.triggersFired());
    report = buf;
    return ok;
}

} // namespace script
