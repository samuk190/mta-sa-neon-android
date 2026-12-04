#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct lua_State;

#ifdef __ANDROID__
#include <android/log.h>
#define LUA_LOG_TAG "WorldRPGNeon"
#define LUA_LOGI(...) __android_log_print(ANDROID_LOG_INFO, LUA_LOG_TAG, __VA_ARGS__)
#define LUA_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LUA_LOG_TAG, __VA_ARGS__)
#else
#include <cstdio>
#define LUA_LOGI(...) do { printf(__VA_ARGS__); printf("\n"); } while(0)
#define LUA_LOGE(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } while(0)
#endif

namespace WorldRPG::Net {
struct ResourceStartInfo;
}

namespace WorldRPG::Script {

/// Lua script execution result
struct LuaExecResult {
    bool success = false;
    std::string errorMessage;
    int returnCode = 0;
};

/// Callback for Lua print/output redirection
using LuaOutputCallback = std::function<void(const char* message)>;

/// Stub Lua VM interface for server-side resource script execution.
/// Provides the API surface that will be backed by an actual Lua 5.1/5.3
/// interpreter in a future phase. Currently logs all calls for protocol
/// validation and integration testing without executing scripts.
class LuaVMStub {
public:
    LuaVMStub();
    ~LuaVMStub();

    LuaVMStub(const LuaVMStub&) = delete;
    LuaVMStub& operator=(const LuaVMStub&) = delete;

    /// Initialize the Lua VM (stub: logs initialization)
    bool initialize();

    /// Check if VM is initialized
    bool isReady() const;

    /// Load and execute a Lua script from memory buffer
    LuaExecResult executeBuffer(const char* code, size_t length, const char* chunkName = "script");

    /// Load and execute a Lua script from file path
    LuaExecResult executeFile(const char* filePath);

    /// Register a C function callable from Lua scripts
    void registerFunction(const char* name, std::function<int()> handler);

    /// Set output callback for Lua print() redirection
    void setOutputCallback(LuaOutputCallback callback);

    /// Get list of registered MTA client-side functions (stub)
    std::vector<std::string> getRegisteredFunctions() const;

    /// Reset the VM state (clear globals, loaded scripts)
    void reset();

    /// Shutdown and release resources
    void shutdown();

    /// Logical UI pixels the client scripts see from guiGetScreenSize.
    void setScreenSize(int width, int height);

    /// Delivers a CHAT_ECHO into onClientChatMessage when a resource
    /// registered one. Returns false when the Java chat should show it.
    // Desktop CPacketHandler::Packet_ChatEcho: source element + messageType as 5th arg.
    bool onChatMessage(const char* text, int red, int green, int blue, uint8_t messageType = 0,
                       uint32_t sourceElement = 0);

    /// Runs timers and onClientRender. The result is one frame of
    /// "R x y w h argb" and "T x y size argb text" commands.
    std::string pumpDx(bool renderFrame = true);

    // The Lua 5.1 VM for desktop MTA resources, created by initialize() with
    // desktop's libraries and sandbox and the same script API. Null when it
    // could not be created.
    lua_State* lua51();

private:
    struct Impl;
    std::unique_ptr<Impl> pImpl_;
};

// RESOURCE_START (82): records the resource and queues its client files and scripts.
void ActiveVmOnResourceStart(const WorldRPG::Net::ResourceStartInfo& info);
// RESOURCE_CLIENT_SCRIPTS (95): holds the no-cache scripts until the resource can start.
bool ActiveVmFeedScripts(const uint8_t* body, size_t length, size_t bits);
// Runs resources that became ready (downloads finished, scripts received). Call on the
// VM thread after each network pulse. Returns true when the chat hook became active.
bool ActiveVmPulseResources();
// New session: drops every resource and restarts the VM with a clean state.
void ActiveVmResetSession();
bool ActiveVmOnChat(const char* text, int red, int green, int blue, uint8_t messageType = 0,
                    uint32_t sourceElement = 0);
std::string ActiveVmPump(bool renderFrame = true);
// Appends draw lines ("L ...\n", "P ...\n") to the DX frame being built. VM thread.
void ActiveVmAppendDraw(const std::string& lines);
void ActiveVmAppendPostGuiDraw(const std::string& lines);
// Cache file of a resource path as dxDrawImage resolves it ("img/a.png" in the running
// resource, ":other/img/a.png" in another). Empty for a bad path or when no resource runs.
std::string ActiveVmResourceFile(const std::string& path);
// The Lua state of the running VM, or nullptr. VM thread.
lua_State* ActiveVmState();
void ActiveVmSetScreen(int width, int height);
// Touch on the DX overlay while the cursor is showing. Any thread. action: 0 down, 1 up, 2 move;
// x and y are in the logical pixels guiGetScreenSize reports.
void ActiveVmQueueCursor(int action, float x, float y);
// Mouse wheel tick on the DX overlay while the cursor is showing. Any thread.
void ActiveVmQueueMouseWheel(int upOrDown, float x, float y);
// Soft-keyboard edit from the UI thread. text is the characters inserted since the
// previous value, backspaces is how many characters were removed before that, and
// key is "enter" or empty. Applied on the VM thread in pumpDx.
void ActiveVmQueueScriptInput(const char* text, int backspaces, const char* key);
// Transfer box events on the root, VM thread (nativePulse). Desktop
// CResourceFileDownloadManager::DoPulse / AddDownloadSize (CResourceFileDownloadManager.cpp:205-210, 221-225, 259-263).
void ActiveVmFireTransferProgress(double downloadedBytes, double totalBytes);
void ActiveVmFireTransferVisibility(bool visible);
// MediaPlayer finished a playSound id. Any thread.
void ActiveVmNoteSoundEnded(uint32_t id);
// MediaPlayer prepared a sound. Seconds are zero while duration is unknown (streams).
void ActiveVmNoteSoundLength(uint32_t id, double seconds);
// MediaPlayer started/prepared/failed a sound or stream, or Visualizer delivered live analysis. Any thread.
void ActiveVmNoteSoundStarted(uint32_t id, const char* reason = "play");
void ActiveVmNoteSoundStream(uint32_t id, bool success, double length, const char* streamName = "",
                             const char* errorMsg = "");
void ActiveVmNoteSoundAnalysis(uint32_t id, int leftLevel, int rightLevel,
                               const float* fft, int fftCount,
                               const float* wave, int waveCount);
// True while that playSound id still has a player. isElement uses this, because the
// element-tree isElement binding runs after the sound binding and would otherwise
// say the login track is already gone.
bool SoundElementAlive(uint32_t id);
// Screen size scripts see (guiGetScreenSize), and the resource whose code is running.
void ActiveVmScreenSize(int& width, int& height);
const std::string& ActiveVmOwner();
// Net id of the resource whose code is running, or 0 outside a resource.
uint16_t ActiveVmOwnerNet();
uint32_t ActiveVmOwnerGeneration();
// Runs fn as that resource (OwnerScope), as timers and event handlers run. Used by
// callbacks that complete later on the VM thread, for example the crypt worker.
void ActiveVmRunAsOwner(const std::string& owner, uint16_t netId, uint32_t generation, const std::function<void()>& fn);
// Runs fn with vm as the current VM (the Lua 5.3 or 5.1 state a callback lives in).
void ActiveVmRunIn(lua_State* vm, const std::function<void()>& fn);
// Which VM resources started from now on run in: 0 Automatic (5.1 unless a
// script only parses as 5.3), 1 always Lua 5.3, 2 always Lua 5.1.
void ActiveVmSetResourceLua(int mode);
// The script errors resource code raised (load, run, event handlers, timers,
// binds, commands) since the last call, as "where: message". For tests.
std::vector<std::string> ActiveVmTakeScriptErrors();

// The VM a started resource runs in, or null when it has not started.
lua_State* ActiveVmResourceVm(uint32_t generation);
bool ActiveVmChatHooked();
// Client root id, or 0 before the element bindings are installed.
uint32_t ClientRootElement();
bool KnownClientElement(uint32_t id);
bool ClientDescendantOf(uint32_t id,uint32_t ancestor);
uint32_t CreateResourceElement(const char* type);
bool DestroyClientElement(uint32_t id);
// Marker and pickup collision elements cannot be destroyed by script (CClientColShape::CanBeDestroyed).
void SetClientElementDestroyable(uint32_t id, bool can);
bool DestroyClientElementForced(uint32_t id);
// Same string getElementType pushes, including createElement and script-ped types.
std::string ClientElementTypeName(uint32_t id);
// Direct children that are not mid-delete, and the call-propagation flag
// (CStaticFunctionDefinitions.cpp RUN_CHILDREN).
void CopyClientChildren(uint32_t id, std::vector<uint32_t>& out);
bool ClientCallPropagationEnabled(uint32_t id);
void ActiveVmFirePlayerNetworkStatus(uint32_t player, uint8_t type, uint32_t ticks);
void ActiveVmFireVehicleSeat(bool entered, uint32_t ped, uint32_t vehicle, uint8_t seat, uint32_t jacker = 0);
bool ActiveVmFireVehicleStartInOut(bool entering, uint32_t ped, uint32_t vehicle, uint8_t seat, uint8_t door);
void ActiveVmFireElementStream(uint32_t id, bool streamedIn);
// Fires name on source with the nargs values on top of L (popped), the source's
// parents and children called (CClientEntity::CallEvent bCallOnChildren). Sets
// and restores `source`. Returns false when a handler cancelled it.
bool ActiveVmFireElementEvent(lua_State* L, const char* name, uint32_t source, int nargs);
// onClientElementDestroy for id and each descendant that `deletes` says will go,
// parent first (CElementDeleter::Delete, DeleteClientChildren), then forgets their
// script data. Call before deleting.
void ActiveVmFireDestroySubtree(lua_State* L, uint32_t id, bool (*deletes)(uint32_t));
// onClientPlayerSpawn (Packet_PlayerSpawn) and onClientPlayerWasted / onClientPedWasted (Packet_PlayerWasted).
void ActiveVmFirePlayerSpawn(uint32_t player, uint32_t team);
void ActiveVmFireWasted(bool player, uint32_t ped, uint32_t killer, int weapon, int bodypart, bool stealth,
                        int animGroup, int animId);
void ActiveVmFireSpatialEvent(const char* name,uint32_t source,uint32_t other,bool matching);
// onClientBirdShot. True when the event was not cancelled.
struct NativeWeaponFire {
    uint32_t ped, hit;
    int weapon, total, clip;
    float x, y, z, sx, sy, sz;
    bool player;
};
void QueueNativeWeaponFire(NativeWeaponFire shot);
bool ActiveVmFireBirdShot(uint32_t bird, uint32_t attacker, int weapon, float x, float y, float z);
// Desktop CClientGame gameplay/GUI/input event dispatchers.
void ActiveVmOnMouseWheel(int upOrDown, float x, float y);
void ActiveVmOnPaste(const char* text);
bool ActiveVmOnCoreCommand(const char* command, const char* args);
void ActiveVmOnPlayerTarget(uint32_t targetId);
void ActiveVmOnPlayerStunt(bool start, const char* stuntType, int timeMs = 0, float distance = 0.0f);
bool ActiveVmOnNativeDamageAttempt(uint32_t pedId, bool isPlayer, uint32_t attackerId, int weapon, int bodypart,
                                   float loss);
bool ActiveVmOnWeaponReload(uint32_t pedId, bool isPlayer, int weapon, int ammoInClip);
bool ActiveVmOnPedChoke(uint32_t pedId, bool isPlayer, int weapon, uint32_t responsiblePedId);
bool ActiveVmOnPlayerStealthKill(uint32_t targetPedId);
bool ActiveVmOnHitByWaterCannon(uint32_t cannonVehId, uint32_t pedId, bool isPlayer);
bool ActiveVmOnHeliKilled(uint32_t pedId, bool isPlayer, uint32_t heliVehId);
bool ActiveVmOnPedNativeBikeJackAttempt(uint32_t jackerId, uint32_t vehicleId);
void ActiveVmOnPedCarryStateChange(uint32_t pedId, bool carrying, uint32_t objectId);
void ActiveVmOnPedStep(uint32_t pedId, bool leftFoot);
void ActiveVmOnVehicleCollision(uint32_t vehicleId, uint32_t hitElementId, float force, int bodyPart,
                                float x, float y, float z, float nx, float ny, float nz,
                                float hitForce, int model);
void ActiveVmOnVehicleWeaponHit(uint32_t vehicleId, int weaponType, uint32_t hitElementId,
                                float x, float y, float z, int model, int material);
// The element an event is triggered on, then each parent while call propagation
// is enabled. An element that is not in the tree still reaches the root.
// CClientEntity::CallParentEvent (CClientEntity.cpp 811-823).
void CollectEventChain(uint32_t base, std::vector<uint32_t>& out);
// The descendants of base in tree order (each child, then its children), for
// events called on children (CClientEntity::CallEventNoParent, CClientEntity.cpp 783-809).
void CollectEventDescendants(uint32_t base, std::vector<uint32_t>& out);
// True when id is an element of the client tree (server elements outside it
// count as children of the root, as in ClientDescendantOf).
bool ClientElementInTree(uint32_t id);
// An element a client script created (createObject, createElement, ...), not yet being deleted.
bool ClientCreatedElement(uint32_t id);
// Resource element under the client root. The dynamic map is a separate call so a
// root read does not invent the map before the resource is running.
void EnsureResourceNode(uint32_t resourceRoot, const std::string& name);
void EnsureDynamicNode(uint32_t resourceRoot, uint32_t dynamicRoot);
// Drops the nodes this client added for that resource. Server placeholders of kind 0
// are forgotten too, so isElement is false after the stop.
void ReleaseResourceElements(uint32_t resourceRoot, uint32_t dynamicRoot);
bool ActiveVmOnServerEvent(const uint8_t* body, size_t length, size_t bits);
// Runs the client command handlers of this command, each as the resource that registered it.
// False when none is registered. VM thread.
bool ActiveVmRunCommand(const char* name, const char* args);
// A command line the player entered in the chat box ("say hello", "panel open"), already sent to
// the server by the caller. The client handlers and onClientConsole run on the next pump. Any thread.
void ActiveVmQueueCommand(const char* line);
// Command lines that a key bind ran and that still have to go to the server (desktop
// COMMAND_Executed sends every command). Drained by the caller that owns the connection.
std::vector<std::string> ActiveVmTakeServerCommands();
// RESOURCE_STOP (83): removes the resource and stops its scripts (desktop Packet_ResourceStop).
void ActiveVmOnResourceStop(const uint8_t* body, size_t length, size_t bits);

} // namespace WorldRPG::Script
