#include "LuaKeyBindApi.h"
#include "LuaVmSet.h"

#include "LuaVMStub.h"

#include "lua.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <strings.h>
#include <unordered_set>

namespace WorldRPG::Script {
namespace {

// CScriptKeyBinds.cpp:16-122 (g_bkKeys). F8 is the desktop console key and is not bindable.
constexpr const char* kKeys[] = {
    "mouse1", "mouse2", "mouse3", "mouse_wheel_up", "mouse_wheel_down", "mouse4", "mouse5",
    "backspace", "tab", "lshift", "rshift", "lctrl", "rctrl", "lalt", "ralt", "pause", "capslock",
    "enter", "space", "pgup", "pgdn", "end", "home", "arrow_l", "arrow_u", "arrow_r", "arrow_d",
    "insert", "delete", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m",
    "n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z",
    "num_0", "num_1", "num_2", "num_3", "num_4", "num_5", "num_6", "num_7", "num_8", "num_9",
    "num_mul", "num_add", "num_enter", "num_sep", "num_sub", "num_dec", "num_div",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F9", "F10", "F11", "F12",
    "scroll", ";", "=", ",", "-", ".", "/", "'", "[", "\\", "]", "#",
};

// CScriptKeyBinds.cpp:124-169 (g_bcControls).
constexpr const char* kControls[] = {
    "fire", "next_weapon", "previous_weapon", "forwards", "backwards", "left", "right", "zoom_in",
    "zoom_out", "enter_exit", "change_camera", "jump", "sprint", "look_behind", "crouch", "action",
    "walk", "vehicle_fire", "vehicle_secondary_fire", "vehicle_left", "vehicle_right",
    "steer_forward", "steer_back", "accelerate", "brake_reverse", "radio_next", "radio_previous",
    "radio_user_track_skip", "horn", "sub_mission", "handbrake", "vehicle_look_left",
    "vehicle_look_right", "vehicle_look_behind", "vehicle_mouse_look", "special_control_left",
    "special_control_right", "special_control_down", "special_control_up", "aim_weapon",
    "conversation_yes", "conversation_no", "group_control_forwards", "group_control_back",
};

// CScriptKeyBinds::GetBindableFromKey / GetBindableFromControl: case-insensitive, table spelling.
template <size_t N>
const char* Find(const char* const (&table)[N], const char* name) {
    if (!name) return nullptr;
    for (const char* entry : table)
        if (strcasecmp(entry, name) == 0) return entry;
    return nullptr;
}

struct FunctionBind {
    uint64_t id = 0;
    const char* name = nullptr;  // points into kKeys or kControls
    bool control = false;
    bool down = true;
    int ref = LUA_NOREF;
    std::vector<int> args;
    std::string owner;
    uint16_t netId = 0;
    uint32_t generation = 0;
};

struct CommandBind {
    const char* key = nullptr;
    std::string command;
    std::string arguments;
    bool down = true;
    std::string resource;
    // The instance that bound it, so stopping an old start keeps the binds of a newer one.
    uint16_t netId = 0;
    uint32_t generation = 0;
    // Bound by the server (BIND_COMMAND): dropped with the session, not with a resource instance.
    bool server = false;
};

// VM thread only.
std::vector<FunctionBind> g_functions;
uint64_t g_nextBindId = 1;
std::vector<CommandBind> g_commands;
std::unordered_set<std::string> g_pressed;

struct KeyEvent {
    const char* key;
    bool down;
};
std::mutex g_queueMutex;
std::vector<KeyEvent> g_queue;

// Copy of the bound key names for the UI thread (KeyBindsBoundKeys).
// Kept split between VM binds, server command binds, and server function binds so KeyBindsServerReset
// can clear server keys from any thread without touching VM-only containers.
// When a server calls setMobileShortcutKeys({...}), g_shortcutOverrideSet is true and the Android
// shortcut bar shows only those keys in the order given (prefixed with '@' on the wire to Java).
std::mutex g_boundMutex;
std::vector<const char*> g_vmBoundKeys;
std::vector<const char*> g_serverCmdBoundKeys;
std::vector<const char*> g_serverFuncBoundKeys;
bool g_shortcutOverrideSet = false;
std::vector<const char*> g_shortcutOverrideKeys;
std::string g_boundKeys;

// Server-owned function binds (CInputRPCs::BindKey adds CClientGame::StaticProcessServerKeyBind and
// StaticProcessServerControlBind to CKeyBinds). They hold no Lua function: a press is reported to the server.
struct ServerBind {
    const char* name = nullptr;  // points into kKeys or kControls
    bool control = false;
    bool down = true;
};
std::mutex g_serverMutex;
std::vector<ServerBind> g_serverBinds;
std::vector<ServerKeyEvent> g_serverEvents;
std::atomic<bool> g_pendingServerCommandReset{false};

bool IsMouseKey(const char* key) {
    return key && std::strncmp(key, "mouse", 5) == 0;
}

void RebuildBoundKeysLocked() {
    std::string out;
    if (g_shortcutOverrideSet) {
        out.push_back('@');
        for (const char* key : g_shortcutOverrideKeys) {
            if (out.size() > 1) out.push_back('|');
            out += key;
        }
        g_boundKeys = std::move(out);
        return;
    }
    for (const char* key : kKeys) {
        if (IsMouseKey(key)) continue;
        const bool bound =
            std::find(g_vmBoundKeys.begin(), g_vmBoundKeys.end(), key) != g_vmBoundKeys.end() ||
            std::find(g_serverCmdBoundKeys.begin(), g_serverCmdBoundKeys.end(), key) != g_serverCmdBoundKeys.end() ||
            std::find(g_serverFuncBoundKeys.begin(), g_serverFuncBoundKeys.end(), key) != g_serverFuncBoundKeys.end();
        if (!bound) continue;
        if (!out.empty()) out.push_back('|');
        out += key;
    }
    g_boundKeys = std::move(out);
}

// Call after every change to g_functions or g_commands (VM thread).
void RefreshBoundKeys() {
    std::vector<const char*> vmKeys;
    std::vector<const char*> serverCmdKeys;
    for (const FunctionBind& bind : g_functions) {
        if (!bind.control) vmKeys.push_back(bind.name);
    }
    for (const CommandBind& bind : g_commands) {
        if (bind.server) serverCmdKeys.push_back(bind.key);
        else vmKeys.push_back(bind.key);
    }
    std::lock_guard<std::mutex> lock(g_boundMutex);
    g_vmBoundKeys = std::move(vmKeys);
    g_serverCmdBoundKeys = std::move(serverCmdKeys);
    RebuildBoundKeysLocked();
}

void ApplyPendingServerCommandReset() {
    if (!g_pendingServerCommandReset.exchange(false, std::memory_order_acq_rel)) return;
    g_commands.erase(std::remove_if(g_commands.begin(), g_commands.end(),
                                    [](const CommandBind& bind) { return bind.server; }),
                     g_commands.end());
    RefreshBoundKeys();
}

void Unref(lua_State* L, const FunctionBind& bind) {
    (void)L;
    WorldRPG::Script::Vms::Unref(bind.ref);
    for (int ref : bind.args) WorldRPG::Script::Vms::Unref(ref);
}

bool SameInstance(const FunctionBind& bind) {
    return bind.owner == ActiveVmOwner() && bind.netId == ActiveVmOwnerNet() &&
           bind.generation == ActiveVmOwnerGeneration();
}

bool SameFunction(lua_State* L, int ref, int index) {
    WorldRPG::Script::Vms::PushRef(L, ref);
    const bool same = lua_rawequal(L, -1, index) != 0;
    lua_pop(L, 1);
    return same;
}

// CScriptArgReader::ReadString / NextIsString: a string or a number.
bool IsStringArg(lua_State* L, int index) {
    const int type = lua_type(L, index);
    return type == LUA_TSTRING || type == LUA_TNUMBER;
}

int Fail(lua_State* L, const char* function, const char* expected, int index) {
    LUA_LOGI("WARNING: Bad argument @ '%s' [Expected %s at argument %d, got %s]", function, expected, index,
             lua_isnone(L, index) ? "none" : luaL_typename(L, index));
    lua_pushboolean(L, 0);
    return 1;
}

// "down" / "up" filter of unbindKey and the getters: any other text checks no state.
void HitFilter(const char* state, bool& check, bool& down) {
    check = false;
    down = true;
    if (!state) return;
    if (strcasecmp(state, "down") == 0) check = true;
    else if (strcasecmp(state, "up") == 0) {
        check = true;
        down = false;
    }
}

// CKeyBinds::CommandExists with key, state, arguments and resource checked.
bool CommandExists(const char* key, const char* command, bool down, const char* arguments, const std::string& resource) {
    for (const CommandBind& bind : g_commands) {
        if (bind.key == key && bind.down == down && bind.command == command && bind.arguments == arguments &&
            bind.resource == resource)
            return true;
    }
    return false;
}

// CStaticFunctionDefinitions::BindKey, command form (CStaticFunctionDefinitions.cpp:7278-7320).
bool BindCommand(const char* key, const char* state, const char* command, const char* arguments,
                 const std::string& resource, bool server = false) {
    bool success = false;
    const uint16_t netId = server ? 0 : ActiveVmOwnerNet();
    const uint32_t generation = server ? 0 : ActiveVmOwnerGeneration();
    if (CommandExists(key, command, true, arguments, resource)) return true;
    if (strcasecmp(state, "down") == 0 || strcasecmp(state, "both") == 0) {
        g_commands.push_back(CommandBind{key, command, arguments, true, resource, netId, generation, server});
        success = true;
    }
    if (CommandExists(key, command, false, arguments, resource)) return true;
    if (strcasecmp(state, "up") == 0 || strcasecmp(state, "both") == 0) {
        g_commands.push_back(CommandBind{key, command, arguments, false, resource, netId, generation, server});
        success = true;
    }
    return success;
}

// CStaticFunctionDefinitions::UnbindKey, command form (CStaticFunctionDefinitions.cpp:7361-7401). Shared by the Lua
// function and the UNBIND_COMMAND RPC, which pass their own resource.
bool UnbindCommand(const char* key, const char* state, const std::string& command, const std::string& resource) {
    bool check = false, down = true;
    HitFilter(state, check, down);
    bool success = false;
    auto remove = [&](bool hitState) {
        const auto before = g_commands.size();
        g_commands.erase(std::remove_if(g_commands.begin(), g_commands.end(), [&](const CommandBind& bind) {
            return bind.key == key && bind.command == command && bind.resource == resource &&
                   (!check || bind.down == hitState);
        }), g_commands.end());
        return g_commands.size() != before;
    };
    if (key) {
        if ((strcasecmp(state, "down") == 0 || strcasecmp(state, "both") == 0) && remove(down)) success = true;
        if ((strcasecmp(state, "up") == 0 || strcasecmp(state, "both") == 0) && remove(false)) success = true;
    }
    return success;
}

// CLuaFunctionDefs::BindKey (lua/CLuaFunctionDefs.Input.cpp 148-200).
int BindKey(lua_State* L) {
    ApplyPendingServerCommandReset();
    if (!IsStringArg(L, 1)) return Fail(L, "bindKey", "string", 1);
    if (!IsStringArg(L, 2)) return Fail(L, "bindKey", "string", 2);
    const char* name = lua_tostring(L, 1);
    const char* state = lua_tostring(L, 2);
    const char* key = Find(kKeys, name);

    if (IsStringArg(L, 3)) {
        // bindKey ( string key, string keyState, string commandName, [ string arguments ] )
        if (!lua_isnoneornil(L, 4) && !IsStringArg(L, 4)) return Fail(L, "bindKey", "string", 4);
        const char* arguments = lua_isnoneornil(L, 4) ? "" : lua_tostring(L, 4);
        const bool bound = key && BindCommand(key, state, lua_tostring(L, 3), arguments, ActiveVmOwner());
        RefreshBoundKeys();
        lua_pushboolean(L, bound ? 1 : 0);
        return 1;
    }

    // bindKey ( string key, string keyState, function handlerFunction, [ var arguments, ... ] )
    if (!lua_isfunction(L, 3)) return Fail(L, "bindKey", "function", 3);
    // CStaticFunctionDefinitions::BindKey (CStaticFunctionDefinitions.cpp:7229-7276): a key, else a control.
    const char* control = key ? nullptr : Find(kControls, name);
    const char* target = key ? key : control;
    const bool both = strcasecmp(state, "both") == 0;
    const bool wantDown = both || strcasecmp(state, "down") == 0;
    const bool wantUp = both || strcasecmp(state, "up") == 0;
    if (!target || (!wantDown && !wantUp)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const int top = lua_gettop(L);
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 0 ? !wantDown : !wantUp) continue;
        FunctionBind bind;
        bind.id = g_nextBindId++;
        bind.name = target;
        bind.control = control != nullptr;
        bind.down = pass == 0;
        lua_pushvalue(L, 3);
        bind.ref = WorldRPG::Script::Vms::Ref(L);
        for (int i = 4; i <= top; ++i) {
            lua_pushvalue(L, i);
            bind.args.push_back(WorldRPG::Script::Vms::Ref(L));
        }
        bind.owner = ActiveVmOwner();
        bind.netId = ActiveVmOwnerNet();
        bind.generation = ActiveVmOwnerGeneration();
        g_functions.push_back(std::move(bind));
    }
    RefreshBoundKeys();
    lua_pushboolean(L, 1);
    return 1;
}

// CLuaFunctionDefs::UnbindKey (lua/CLuaFunctionDefs.Input.cpp 202-254).
int UnbindKey(lua_State* L) {
    ApplyPendingServerCommandReset();
    if (!IsStringArg(L, 1)) return Fail(L, "unbindKey", "string", 1);
    const char* name = lua_tostring(L, 1);
    const char* key = Find(kKeys, name);

    if (IsStringArg(L, 3)) {
        // bool unbindKey ( string key, string keyState, string command )
        // CStaticFunctionDefinitions::UnbindKey (CStaticFunctionDefinitions.cpp:7361-7401).
        if (!IsStringArg(L, 2)) return Fail(L, "unbindKey", "string", 2);
        const char* state = lua_tostring(L, 2);
        const std::string command = lua_tostring(L, 3);
        const bool success = UnbindCommand(key, state, command, ActiveVmOwner());
        RefreshBoundKeys();
        lua_pushboolean(L, success ? 1 : 0);
        return 1;
    }

    // bool unbindKey ( string key, [ string keyState, function handler ] )
    // CStaticFunctionDefinitions::UnbindKey (7322-7359) and CScriptKeyBinds::RemoveKeyFunction.
    if (!lua_isnoneornil(L, 2) && !IsStringArg(L, 2)) return Fail(L, "unbindKey", "string", 2);
    if (!lua_isnoneornil(L, 3) && !lua_isfunction(L, 3)) return Fail(L, "unbindKey", "function", 3);
    const char* state = lua_isnoneornil(L, 2) ? nullptr : lua_tostring(L, 2);
    if (state && state[0] == '\0') state = nullptr;
    bool check = false, down = true;
    HitFilter(state, check, down);
    const bool anyFunction = lua_isnoneornil(L, 3);
    const char* control = key ? nullptr : Find(kControls, name);
    const char* target = key ? key : control;
    bool found = false;
    if (target) {
        g_functions.erase(std::remove_if(g_functions.begin(), g_functions.end(), [&](const FunctionBind& bind) {
            if (bind.name != target || !SameInstance(bind)) return false;
            if (check && bind.down != down) return false;
            if (!anyFunction && !SameFunction(L, bind.ref, 3)) return false;
            Unref(L, bind);
            found = true;
            return true;
        }), g_functions.end());
    }
    RefreshBoundKeys();
    lua_pushboolean(L, found ? 1 : 0);
    return 1;
}

// CLuaFunctionDefs::GetKeyState (256-276) and CKeyBinds::GetKeyStateByName: false for an unknown key.
int GetKeyState(lua_State* L) {
    if (!IsStringArg(L, 1)) return Fail(L, "getKeyState", "string", 1);
    const char* key = Find(kKeys, lua_tostring(L, 1));
    lua_pushboolean(L, key && g_pressed.count(key) != 0 ? 1 : 0);
    return 1;
}

// Default GTA SA PC control-to-key mappings (CKeyBinds::LoadControlsFromGTA, CKeyBinds.cpp:2367-2416).
// Desktop scripts (e.g. MTA race: next(getBoundKeys("enter_exit"))) rely on standard GTA controls
// resolving to a non-empty { [key] = "down" } table rather than false.
struct DefaultControlKeys {
    const char* control;
    const char* keys[3];
};

constexpr DefaultControlKeys kDefaultControlKeys[] = {
    {"fire", {"mouse1", "lctrl", nullptr}},
    {"next_weapon", {"mouse_wheel_up", "e", nullptr}},
    {"previous_weapon", {"mouse_wheel_down", "q", nullptr}},
    {"forwards", {"w", "arrow_u", nullptr}},
    {"backwards", {"s", "arrow_d", nullptr}},
    {"left", {"a", "arrow_l", nullptr}},
    {"right", {"d", "arrow_r", nullptr}},
    {"zoom_in", {"mouse_wheel_up", "x", nullptr}},
    {"zoom_out", {"mouse_wheel_down", "z", nullptr}},
    {"enter_exit", {"f", "enter", nullptr}},
    {"change_camera", {"v", "home", nullptr}},
    {"jump", {"lshift", "rctrl", nullptr}},
    {"sprint", {"space", nullptr, nullptr}},
    {"look_behind", {"mouse3", "num_1", nullptr}},
    {"crouch", {"c", nullptr, nullptr}},
    {"action", {"tab", nullptr, nullptr}},
    {"walk", {"lalt", nullptr, nullptr}},
    {"vehicle_fire", {"lalt", "lctrl", "mouse1"}},
    {"vehicle_secondary_fire", {"lctrl", "num_0", nullptr}},
    {"vehicle_left", {"a", "arrow_l", nullptr}},
    {"vehicle_right", {"d", "arrow_r", nullptr}},
    {"steer_forward", {"arrow_u", nullptr, nullptr}},
    {"steer_back", {"arrow_d", nullptr, nullptr}},
    {"accelerate", {"w", nullptr, nullptr}},
    {"brake_reverse", {"s", nullptr, nullptr}},
    {"radio_next", {"r", "mouse_wheel_up", nullptr}},
    {"radio_previous", {"mouse_wheel_down", nullptr, nullptr}},
    {"radio_user_track_skip", {"F5", nullptr, nullptr}},
    {"horn", {"h", "capslock", nullptr}},
    {"sub_mission", {"2", "num_add", nullptr}},
    {"handbrake", {"space", "rctrl", nullptr}},
    {"vehicle_look_left", {"q", nullptr, nullptr}},
    {"vehicle_look_right", {"e", nullptr, nullptr}},
    {"vehicle_look_behind", {"mouse3", nullptr, nullptr}},
    {"special_control_left", {"num_4", nullptr, nullptr}},
    {"special_control_right", {"num_6", nullptr, nullptr}},
    {"special_control_down", {"num_2", nullptr, nullptr}},
    {"special_control_up", {"num_8", nullptr, nullptr}},
    {"aim_weapon", {"mouse2", "delete", nullptr}},
    {"conversation_yes", {"y", nullptr, nullptr}},
    {"conversation_no", {"n", nullptr, nullptr}},
    {"group_control_forwards", {"g", nullptr, nullptr}},
    {"group_control_back", {"h", nullptr, nullptr}},
};

// CLuaFunctionDefs.Input.cpp:363-418 and CKeyBinds.cpp:1030-1046, 1388-1405, 2367-2416.
int GetBoundKeys(lua_State* L) {
    ApplyPendingServerCommandReset();
    if (!IsStringArg(L, 1)) return Fail(L, "getBoundKeys", "string", 1);
    const char* name = lua_tostring(L, 1);
    // A control name takes precedence over a command of the same name, as on desktop.
    if (const char* control = Find(kControls, name)) {
        for (const DefaultControlKeys& entry : kDefaultControlKeys) {
            if (strcmp(entry.control, control) != 0) continue;
            lua_newtable(L);
            for (const char* key : entry.keys) {
                if (!key) break;
                lua_pushstring(L, key);
                lua_pushstring(L, "down");
                lua_settable(L, -3);
            }
            return 1;
        }
        lua_pushboolean(L, 0);
        return 1;
    }

    bool found = false;
    lua_newtable(L);
    for (const CommandBind& bind : g_commands) {
        if (strcasecmp(bind.command.c_str(), name) != 0) continue;
        // Deliberately not filtered by owner: desktop queries all command binds.
        // Later binds overwrite earlier states of the same key (including both).
        lua_pushstring(L, bind.key);
        lua_pushstring(L, bind.down ? "down" : "up");
        lua_settable(L, -3);
        found = true;
    }
    if (!found) {
        lua_pop(L, 1);
        lua_pushboolean(L, 0);
    }
    return 1;
}

// CLuaFunctionDefs::GetFunctionsBoundToKey (420-497). The name is compared in table spelling.
int GetFunctionsBoundToKey(lua_State* L) {
    if (!IsStringArg(L, 1)) return Fail(L, "getFunctionsBoundToKey", "string", 1);
    if (!lua_isnoneornil(L, 2) && !IsStringArg(L, 2)) return Fail(L, "getFunctionsBoundToKey", "string", 2);
    const std::string name = lua_tostring(L, 1);
    bool check = false, down = true;
    HitFilter(lua_isnoneornil(L, 2) ? nullptr : lua_tostring(L, 2), check, down);
    lua_newtable(L);
    int index = 0;
    for (const FunctionBind& bind : g_functions) {
        if (check && bind.down != down) continue;
        if (name != bind.name) continue;
        if (WorldRPG::Script::Vms::RefVm(bind.ref) != WorldRPG::Script::Vms::MainOf(L)) continue;  // functions of the other VM
        lua_pushinteger(L, ++index);
        WorldRPG::Script::Vms::PushRef(L, bind.ref);
        lua_settable(L, -3);
    }
    return 1;
}

// CLuaFunctionDefs::GetKeyBoundToFunction (499-554).
int GetKeyBoundToFunction(lua_State* L) {
    if (!lua_isfunction(L, 1)) return Fail(L, "getKeyBoundToFunction", "function", 1);
    for (const FunctionBind& bind : g_functions) {
        if (!SameFunction(L, bind.ref, 1)) continue;
        lua_pushstring(L, bind.name);
        return 1;
    }
    lua_pushboolean(L, 0);
    return 1;
}

// CLuaFunctionDefs::GetCommandsBoundToKey (556-617): command name to arguments.
int GetCommandsBoundToKey(lua_State* L) {
    ApplyPendingServerCommandReset();
    if (!IsStringArg(L, 1)) return Fail(L, "getCommandsBoundToKey", "string", 1);
    if (!lua_isnoneornil(L, 2) && !IsStringArg(L, 2)) return Fail(L, "getCommandsBoundToKey", "string", 2);
    const std::string name = lua_tostring(L, 1);
    bool check = false, down = true;
    HitFilter(lua_isnoneornil(L, 2) ? nullptr : lua_tostring(L, 2), check, down);
    lua_newtable(L);
    for (const CommandBind& bind : g_commands) {
        if (check && bind.down != down) continue;
        if (name != bind.key) continue;
        lua_pushstring(L, bind.command.c_str());
        lua_pushstring(L, bind.arguments.c_str());
        lua_settable(L, -3);
    }
    return 1;
}

// CLuaFunctionDefs::GetKeyBoundToCommand (619-655).
int GetKeyBoundToCommand(lua_State* L) {
    ApplyPendingServerCommandReset();
    if (!IsStringArg(L, 1)) return Fail(L, "getKeyBoundToCommand", "string", 1);
    const std::string command = lua_tostring(L, 1);
    for (const CommandBind& bind : g_commands) {
        if (bind.command != command) continue;
        lua_pushstring(L, bind.key);
        return 1;
    }
    lua_pushboolean(L, 0);
    return 1;
}

// Android-only extension (no desktop counterpart): setMobileShortcutKeys({"e", "f", "i", "z"})
// lets a server choose the exact keys shown in the Android ">>" shortcut bar, in order.
// Passing false or nil restores the automatic list of bound keys.
int SetMobileShortcutKeys(lua_State* L) {
    if (lua_isnoneornil(L, 1) || (lua_isboolean(L, 1) && !lua_toboolean(L, 1))) {
        std::lock_guard<std::mutex> lock(g_boundMutex);
        g_shortcutOverrideSet = false;
        g_shortcutOverrideKeys.clear();
        RebuildBoundKeysLocked();
        lua_pushboolean(L, 1);
        return 1;
    }
    if (!lua_istable(L, 1)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    std::vector<const char*> chosen;
    const size_t n = lua_rawlen(L, 1);
    for (size_t i = 1; i <= n; ++i) {
        lua_rawgeti(L, 1, static_cast<int>(i));
        const char* raw = lua_isstring(L, -1) ? lua_tostring(L, -1) : nullptr;
        const char* entry = raw ? Find(kKeys, raw) : nullptr;
        lua_pop(L, 1);
        if (!entry || IsMouseKey(entry)) continue;
        if (std::find(chosen.begin(), chosen.end(), entry) == chosen.end()) chosen.push_back(entry);
    }
    {
        std::lock_guard<std::mutex> lock(g_boundMutex);
        g_shortcutOverrideSet = true;
        g_shortcutOverrideKeys = std::move(chosen);
        RebuildBoundKeysLocked();
    }
    lua_pushboolean(L, 1);
    return 1;
}

}  // namespace

void KeyBindsDropResource(lua_State* L, const std::string& owner, uint16_t netId, uint32_t generation) {
    ApplyPendingServerCommandReset();
    g_functions.erase(std::remove_if(g_functions.begin(), g_functions.end(), [&](const FunctionBind& bind) {
        if (bind.owner != owner) return false;
        if (netId != 0 && bind.netId != 0 && bind.netId != netId) return false;
        if (generation != 0 && bind.generation != 0 && bind.generation != generation) return false;
        Unref(L, bind);
        return true;
    }), g_functions.end());
    g_commands.erase(std::remove_if(g_commands.begin(), g_commands.end(), [&](const CommandBind& bind) {
        if (bind.server || bind.resource != owner) return false;
        if (netId != 0 && bind.netId != 0 && bind.netId != netId) return false;
        if (generation != 0 && bind.generation != 0 && bind.generation != generation) return false;
        return true;
    }), g_commands.end());
    RefreshBoundKeys();
}

std::string KeyBindsBoundKeys() {
    std::lock_guard<std::mutex> lock(g_boundMutex);
    return g_boundKeys;
}

void KeyBindsQueueKey(const char* key, bool down) {
    const char* entry = Find(kKeys, key);
    if (!entry) return;
    std::lock_guard<std::mutex> lock(g_queueMutex);
    if (g_queue.size() < 256) g_queue.push_back(KeyEvent{entry, down});
}

bool KeyBindsNextKey(std::string& key, bool& down) {
    KeyEvent event{};
    {
        std::lock_guard<std::mutex> lock(g_queueMutex);
        if (g_queue.empty()) return false;
        event = g_queue.front();
        g_queue.erase(g_queue.begin());
    }
    key = event.key;
    down = event.down;
    if (down) g_pressed.insert(key);
    else g_pressed.erase(key);
    return true;
}

void KeyBindsCollect(const std::string& key, bool down, std::vector<KeyBindCall>& calls,
                     std::vector<KeyBindCommand>& commands) {
    ApplyPendingServerCommandReset();
    for (const FunctionBind& bind : g_functions) {
        if (bind.control || bind.down != down || key != bind.name) continue;
        calls.push_back(KeyBindCall{bind.id, bind.ref, bind.args, bind.owner, bind.netId, bind.generation});
    }
    for (const CommandBind& bind : g_commands) {
        if (bind.down != down || key != bind.key) continue;
        commands.push_back(KeyBindCommand{bind.command, bind.arguments});
    }
}

bool KeyBindLive(uint64_t id) {
    for (const FunctionBind& bind : g_functions)
        if (bind.id == id) return true;
    return false;
}

bool KeyBindsServerBindFunction(const std::string& name, bool down) {
    const char* key = Find(kKeys, name.c_str());
    const char* control = key ? nullptr : Find(kControls, name.c_str());
    if (!key && !control) return false;
    std::vector<const char*> serverFuncKeys;
    {
        std::lock_guard<std::mutex> lock(g_serverMutex);
        // "Make sure we only have it once" (CInputRPCs.cpp:46-62).
        for (const ServerBind& bind : g_serverBinds)
            if (bind.name == (key ? key : control) && bind.down == down) return true;
        g_serverBinds.push_back(ServerBind{key ? key : control, control != nullptr, down});
        for (const ServerBind& bind : g_serverBinds)
            if (!bind.control) serverFuncKeys.push_back(bind.name);
    }
    {
        std::lock_guard<std::mutex> lock(g_boundMutex);
        g_serverFuncBoundKeys = std::move(serverFuncKeys);
        RebuildBoundKeysLocked();
    }
    return true;
}

bool KeyBindsServerUnbindFunction(const std::string& name, bool down) {
    const char* key = Find(kKeys, name.c_str());
    const char* control = key ? nullptr : Find(kControls, name.c_str());
    const char* target = key ? key : control;
    if (!target) return false;
    bool removed = false;
    std::vector<const char*> serverFuncKeys;
    {
        std::lock_guard<std::mutex> lock(g_serverMutex);
        const auto before = g_serverBinds.size();
        g_serverBinds.erase(std::remove_if(g_serverBinds.begin(), g_serverBinds.end(), [&](const ServerBind& bind) {
            return bind.name == target && bind.down == down;
        }), g_serverBinds.end());
        removed = g_serverBinds.size() != before;
        if (removed) {
            for (const ServerBind& bind : g_serverBinds)
                if (!bind.control) serverFuncKeys.push_back(bind.name);
        }
    }
    if (removed) {
        std::lock_guard<std::mutex> lock(g_boundMutex);
        g_serverFuncBoundKeys = std::move(serverFuncKeys);
        RebuildBoundKeysLocked();
    }
    return removed;
}

bool KeyBindsServerBound(const std::string& name, bool down) {
    std::lock_guard<std::mutex> lock(g_serverMutex);
    for (const ServerBind& bind : g_serverBinds)
        if (name == bind.name && bind.down == down) return true;
    return false;
}

bool KeyBindsServerBindCommand(const std::string& key, const std::string& hitState, const std::string& command,
                               const std::string& arguments, const std::string& resource) {
    ApplyPendingServerCommandReset();
    const char* entry = Find(kKeys, key.c_str());
    const bool bound = entry && BindCommand(entry, hitState.c_str(), command.c_str(), arguments.c_str(), resource, true);
    RefreshBoundKeys();
    return bound;
}

bool KeyBindsServerUnbindCommand(const std::string& key, const std::string& hitState, const std::string& command,
                                 const std::string& resource) {
    ApplyPendingServerCommandReset();
    const bool removed = UnbindCommand(Find(kKeys, key.c_str()), hitState.c_str(), command, resource);
    RefreshBoundKeys();
    return removed;
}

void KeyBindsServerFire(const std::string& key, bool down) {
    std::lock_guard<std::mutex> lock(g_serverMutex);
    for (const ServerBind& bind : g_serverBinds) {
        // Control binds fire when the key mapped to the control is pressed. The phone has no GTA_CONTROL keyboard
        // mapping, so only key binds are reported.
        if (bind.control || bind.down != down || key != bind.name) continue;
        if (g_serverEvents.size() < 64) g_serverEvents.push_back(ServerKeyEvent{bind.name, false, down});
    }
}

std::vector<ServerKeyEvent> KeyBindsTakeServerEvents() {
    std::vector<ServerKeyEvent> out;
    std::lock_guard<std::mutex> lock(g_serverMutex);
    out.swap(g_serverEvents);
    return out;
}

void KeyBindsServerReset() {
    {
        std::lock_guard<std::mutex> lock(g_serverMutex);
        g_serverBinds.clear();
        g_serverEvents.clear();
    }
    g_pendingServerCommandReset.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(g_boundMutex);
        g_serverFuncBoundKeys.clear();
        g_serverCmdBoundKeys.clear();
        g_shortcutOverrideSet = false;
        g_shortcutOverrideKeys.clear();
        RebuildBoundKeysLocked();
    }
}

void KeyBindsSyncServerReset() { ApplyPendingServerCommandReset(); }

void InstallKeyBindLua(lua_State* L) {
    // The refs belonged to the previous Lua state, which is already closed.
    g_functions.clear();
    // The server's BIND_COMMAND binds belong to the session, not to this VM, unless a new session cleared them.
    const bool dropServerCommands = g_pendingServerCommandReset.exchange(false, std::memory_order_acq_rel);
    g_commands.erase(std::remove_if(g_commands.begin(), g_commands.end(),
                                    [dropServerCommands](const CommandBind& bind) {
                                        return !bind.server || dropServerCommands;
                                    }),
                     g_commands.end());
    g_pressed.clear();
    RefreshBoundKeys();
    {
        std::lock_guard<std::mutex> lock(g_queueMutex);
        g_queue.clear();
    }
    static const struct { const char* name; lua_CFunction fn; } binds[] = {
        {"bindKey", BindKey},
        {"unbindKey", UnbindKey},
        {"getKeyState", GetKeyState},
        {"getBoundKeys", GetBoundKeys},
        {"getFunctionsBoundToKey", GetFunctionsBoundToKey},
        {"getKeyBoundToFunction", GetKeyBoundToFunction},
        {"getCommandsBoundToKey", GetCommandsBoundToKey},
        {"getKeyBoundToCommand", GetKeyBoundToCommand},
        {"setMobileShortcutKeys", SetMobileShortcutKeys},
    };
    for (const auto& bind : binds) {
        lua_pushcfunction(L, bind.fn);
        lua_setglobal(L, bind.name);
    }
}

}  // namespace WorldRPG::Script
