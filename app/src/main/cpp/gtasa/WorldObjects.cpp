// Server and client objects as CObjects in GTA's world, streamed by distance
// from WorldObjectFeed. Desktop: CClientObject::Create / Destroy
// (CClientObject.cpp 656-718) with CObjectSA::CObjectSA / ~CObjectSA
// (game_sa/CObjectSA.cpp 31-167), streamed by CClientStreamer.
//
// libGTASA 2.10 arm64 (every entry from dlsym; a missing one is a DIAG and no objects):
//   CObject::Create(int, bool)          _ZN7CObject6CreateEib (0x53c19c)
//   CWorld::Add / Remove                _ZN6CWorld3AddEP7CEntity / _ZN6CWorld6RemoveEP7CEntity
//   CPlaceable::SetMatrix               _ZN10CPlaceable9SetMatrixERK7CMatrix
//   CMatrix::SetRotate(x, y, z)         _ZN7CMatrix9SetRotateEfff
//   CEntity::CreateRwObject             _ZN7CEntity14CreateRwObjectEv
// Fixed offsets (each read or written by libGTASA 2.10):
//   CEntity +0x18 CMatrix*, +0x20 RwObject*, +0x32 m_nModelIndex,
//   +0x28 entity flags (CObject::SetIsStatic writes bit 2; bit 0 bUsesCollision,
//   bit 7 bIsVisible, bit 10 bStreamingDontDelete as on PC), +0x4B area (interior);
//   CObject +0x1A0 m_nObjectType (CObject::CanBeDeleted reads it; desktop writes 6),
//   object pool stride 0x220 (CObject::Create).
#include "WorldObjects.h"

#include "GameEngine.h"
#include "WorldNativeHooks.h"
#include "../shared/WorldObjectFeed.h"
#include "../shared/ServerWorld.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

#ifdef __ANDROID__
#include <android/log.h>
#include <dlfcn.h>
#define WO_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "WorldRPGNeon", __VA_ARGS__)
#else
#include <cstdio>
#define WO_LOGI(...) (std::printf(__VA_ARGS__), std::printf("\n"))
#endif

namespace WorldRPG::Game::WorldObjects {
namespace {

using WorldRPG::WorldObjects::State;

constexpr float kStreamIn = 250.f;   // CClientStreamer default for objects
constexpr float kStreamOut = 275.f;  // hysteresis so a border object does not flicker
constexpr size_t kMinMaxLive = 250;  // stock CObject pool fallback (RenderGuard expands to 1200)
constexpr size_t kMaxMaxLive = 800;  // leave headroom in the expanded 1200-slot CObject pool
constexpr size_t kPoolHeadroom = 200;
constexpr int kCreatesPerFrame = 4;
constexpr int kMaxModel = 19999;

struct Api {
    bool resolved = false;
    bool ok = false;
    void* (*create)(int, bool) = nullptr;
    void (*add)(void*) = nullptr;
    void (*remove)(void*) = nullptr;
    void (*setMatrix)(void*, const void*) = nullptr;
    void (*setRotate)(void*, float, float, float) = nullptr;
    void (*createRwObject)(void*) = nullptr;
    void (*requestModel)(int, int) = nullptr;
    unsigned char* streamingInfo = nullptr;
    void* placeableVtable = nullptr;
    void** objectPool = nullptr;        // CPools::ms_pObjectPool (CPool<CObject>*)
    unsigned char* camera = nullptr;    // TheCamera (a CPlaceable)
    void (*setAlpha)(void*, int) = nullptr;
    void (*objectDamage)(void*, float, void*, void*, void*, int) = nullptr;
};

Api& Engine() {
    static Api api;
    if (api.resolved) return api;
    api.resolved = true;
#ifdef __ANDROID__
    void* lib = dlopen("libGTASA.so", RTLD_NOLOAD | RTLD_GLOBAL);
    if (!lib) return api;
    auto sym = [&](const char* name) { return dlsym(lib, name); };
    api.create = reinterpret_cast<void* (*)(int, bool)>(sym("_ZN7CObject6CreateEib"));
    api.add = reinterpret_cast<void (*)(void*)>(sym("_ZN6CWorld3AddEP7CEntity"));
    api.remove = reinterpret_cast<void (*)(void*)>(sym("_ZN6CWorld6RemoveEP7CEntity"));
    api.setMatrix = reinterpret_cast<void (*)(void*, const void*)>(sym("_ZN10CPlaceable9SetMatrixERK7CMatrix"));
    api.setRotate = reinterpret_cast<void (*)(void*, float, float, float)>(sym("_ZN7CMatrix9SetRotateEfff"));
    api.createRwObject = reinterpret_cast<void (*)(void*)>(sym("_ZN7CEntity14CreateRwObjectEv"));
    api.requestModel = reinterpret_cast<void (*)(int, int)>(sym("_ZN10CStreaming12RequestModelEii"));
    api.streamingInfo = static_cast<unsigned char*>(sym("_ZN10CStreaming16ms_aInfoForModelE"));
    if (auto* vtable = static_cast<unsigned char*>(sym("_ZTV10CPlaceable"))) api.placeableVtable = vtable + 16;
    api.objectPool = static_cast<void**>(sym("_ZN6CPools14ms_pObjectPoolE"));
    api.camera = static_cast<unsigned char*>(sym("TheCamera"));
    api.setAlpha = reinterpret_cast<void (*)(void*, int)>(sym("_ZN7CEntity16SetRwObjectAlphaEi"));
    api.objectDamage = reinterpret_cast<void (*)(void*, float, void*, void*, void*, int)>(
        sym("_ZN7CObject12ObjectDamageEfP7CVectorS1_P7CEntity11eWeaponType"));
    api.ok = api.create && api.add && api.remove && api.setMatrix && api.setRotate && api.createRwObject &&
             api.requestModel && api.streamingInfo && api.objectPool;
    if (!api.ok) WO_LOGI("DIAG WorldObjects: a libGTASA entry is missing; objects are not created");
#endif
    return api;
}

// CStreaming::ms_aInfoForModel stride 0x14, load state at +0x10 (1 = loaded), as GameEngine reads it.
bool ModelLoaded(const Api& api, int model) {
    return model >= 0 && model <= kMaxModel && api.streamingInfo[static_cast<size_t>(model) * 0x14u + 0x10u] == 1;
}

// CMatrix laid out as RwMatrix (right, flags, up, pad, at, pad, pos, pad), then the
// attach pointer and owner flag; zeroed space beyond what SetRotate writes.
struct MatrixBuffer {
    alignas(16) unsigned char bytes[0x80];
};

bool HasUniformScale(const State& s) {
    return std::fabs(s.scaleX - s.scaleY) < 1e-4f && std::fabs(s.scaleX - s.scaleZ) < 1e-4f;
}

void BuildMatrix(const Api& api, const State& s, MatrixBuffer& out) {
    std::memset(out.bytes, 0, sizeof(out.bytes));
    api.setRotate(out.bytes, s.rx, s.ry, s.rz);
    if (!HasUniformScale(s)) {
        // Non-uniform scale: scale the right/up/at basis vectors directly in CMatrix
        // (uniform scale uses CObject::m_fScale at +0x1C0 in PreRender).
        auto scaleVec = [&](size_t off, float k) {
            float v[3];
            std::memcpy(v, out.bytes + off, 12);
            v[0] *= k;
            v[1] *= k;
            v[2] *= k;
            std::memcpy(out.bytes + off, v, 12);
        };
        scaleVec(0x00, s.scaleX);
        scaleVec(0x10, s.scaleY);
        scaleVec(0x20, s.scaleZ);
    }
    std::memcpy(out.bytes + 0x30, &s.x, 4);
    std::memcpy(out.bytes + 0x34, &s.y, 4);
    std::memcpy(out.bytes + 0x38, &s.z, 4);
}

template <typename T>
T& Field(void* object, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<unsigned char*>(object) + offset);
}

struct Live {
    void* entity = nullptr;
    State state;
};

constexpr size_t kObjectStride = 0x220;  // CObject::Create's pool stride
constexpr uint8_t kStreamedType = 6;     // m_nObjectType this streamer writes (CObjectSA.cpp:126)

// The pointer is still the object this streamer created: its CPool<CObject> slot
// (objects, byte map: bit 7 = free) is in use and it carries our type and model.
// A slot GTA freed or reused for another object fails, and is only forgotten.
bool StillOurs(const Api& api, void* entity, int model) {
    auto* pool = static_cast<unsigned char*>(*api.objectPool);
    if (!pool || !entity) return false;
    auto* objects = *reinterpret_cast<unsigned char**>(pool);
    auto* byteMap = *reinterpret_cast<unsigned char**>(pool + 8);
    const int size = *reinterpret_cast<int*>(pool + 16);
    const auto at = static_cast<unsigned char*>(entity);
    if (!objects || !byteMap || at < objects) return false;
    const size_t offset = static_cast<size_t>(at - objects);
    if (offset % kObjectStride || offset / kObjectStride >= static_cast<size_t>(size)) return false;
    if (byteMap[offset / kObjectStride] & 0x80) return false;
    if (api.placeableVtable && *reinterpret_cast<void**>(entity) == api.placeableVtable) return false;
    // CEntity +0x32 m_nModelIndex in libGTASA 2.10 arm64 (CEntity::SetModelIndexNoCreate
    // 0x4ca7e0 `strh w1, [x19, #0x32]`, CEntity::IsVisible 0x4cd2e0, CObject::Init 0x53b8c8).
    return Field<uint8_t>(entity, 0x1A0) == kStreamedType && Field<int16_t>(entity, 0x32) == model;
}

// CPhysicalSA::SetFrozen: CPhysical +0x64 flag word, bit 13 bDontApplySpeed, bit 2
// bDisableFriction (as GameEngine's SetPhysicalFrozen for peds).
void SetFrozen(void* entity, bool frozen) {
    auto& flags = Field<uint32_t>(entity, 0x64);
    constexpr uint32_t kDontApplySpeed = 1u << 13, kDisableFriction = 1u << 2;
    if (frozen) flags |= kDontApplySpeed | kDisableFriction;
    else flags &= ~(kDontApplySpeed | kDisableFriction);
}

// The streaming position: the camera (CClientStreamer follows it), else the given point.
void StreamCenter(const Api& api, float& x, float& y, float& z) {
    if (!api.camera) return;
    const auto* matrix = Field<unsigned char*>(api.camera, 0x18);
    const auto* pos = matrix ? matrix + 0x30 : api.camera + 0x08;  // CPlaceable matrix or placement
    std::memcpy(&x, pos, 4);
    std::memcpy(&y, pos + 4, 4);
    std::memcpy(&z, pos + 8, 4);
}

std::unordered_map<uint32_t, Live> g_live;
std::unordered_map<void*, uint32_t> g_byEntity;
std::vector<State> g_states;
uint64_t g_revision = 0;
int g_frame = 0;
// Local pose lead, see Pulse. Game thread only. Used only until the post-PreRender hook runs.
float g_prevPoseX = 0.f, g_prevPoseY = 0.f, g_prevPoseZ = 0.f;
float g_leadX = 0.f, g_leadY = 0.f, g_leadZ = 0.f;
bool g_havePrevPose = false;
// Objects PostPedsAfterPreRender placed last frame. Pulse leaves their transform to it.
std::unordered_map<uint32_t, bool> g_postPlaced;
bool g_postHookRan = false;

bool SameTransform(const State& a, const State& b) {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.rx == b.rx && a.ry == b.ry && a.rz == b.rz &&
           a.scaleX == b.scaleX && a.scaleY == b.scaleY && a.scaleZ == b.scaleZ;
}

void ApplyFlags(const Api& api, void* entity, const State& s, bool updateAlpha) {
    auto& flags = Field<uint64_t>(entity, 0x28);
    flags = s.collisions ? (flags | 1u) : (flags & ~uint64_t{1});
    flags |= uint64_t{1} << 10;  // bStreamingDontDelete (CObjectSA.cpp:139)
    // Alpha 0 hides the object and keeps its collision (bIsVisible, bit 7).
    flags = s.alpha == 0 ? (flags & ~(uint64_t{1} << 7)) : (flags | (uint64_t{1} << 7));
    Field<uint8_t>(entity, 0x4B) = s.interior;
    // CObject::m_fScale at +0x1C0 (verified libGTASA 2.10 arm64: CObject::Init 0x53bbe4 store 1.0f,
    // CObject::PreRender 0x53e04c load + RwMatrixScale). Non-uniform scale is baked into CMatrix.
    Field<float>(entity, 0x1C0) = HasUniformScale(s) ? s.scaleX : 1.0f;
    SetFrozen(entity, s.frozen);
    if (updateAlpha && api.setAlpha && Field<void*>(entity, 0x20) && s.alpha > 0) api.setAlpha(entity, s.alpha);
}

void Destroy(const Api& api, Live& live) {
    void* entity = live.entity;
    live.entity = nullptr;
    if (!entity) return;
    g_byEntity.erase(entity);
    // ~CObjectSA: a body already torn down to CPlaceable is neither removed nor deleted
    // (CWorld::Remove calls a vtable slot CPlaceable does not have).
    if (api.placeableVtable && *reinterpret_cast<void**>(entity) == api.placeableVtable) return;
    api.remove(entity);
    auto** vtable = *reinterpret_cast<void (***)(void*)>(entity);
    vtable[1](entity);  // deleting destructor (CObject::Create's own cleanup uses slot +0x8)
}

void* Create(const Api& api, const State& s) {
    if (!ModelLoaded(api, s.model)) {
        api.requestModel(s.model, 0x12);
        return nullptr;
    }
    void* entity = api.create(s.model, true);
    if (!entity) return nullptr;
    MatrixBuffer matrix;
    BuildMatrix(api, s, matrix);
    api.setMatrix(entity, matrix.bytes);
    Field<uint8_t>(entity, 0x1A0) = kStreamedType;  // CObjectSA.cpp:126
    // Create the RW clump before CWorld::Add so CWorld::Add updates RwMatrix + RwFrame immediately.
    if (!Field<void*>(entity, 0x20)) api.createRwObject(entity);
    api.add(entity);
    ApplyFlags(api, entity, s, true);
    return entity;
}

void Move(const Api& api, Live& live, const State& s) {
    const bool transformChanged = !SameTransform(live.state, s);
    const bool alphaChanged = live.state.alpha != s.alpha;
    if (transformChanged) {
        MatrixBuffer matrix;
        BuildMatrix(api, s, matrix);
        // CEntitySA::SetMatrix / SetPosition (CEntitySA.cpp 380-405): out of the world,
        // new matrix, back in (CWorld::Add runs CMatrix::UpdateRwMatrix + CEntity::UpdateRwFrame).
        api.remove(live.entity);
        api.setMatrix(live.entity, matrix.bytes);
        api.add(live.entity);
    }
    ApplyFlags(api, live.entity, s, alphaChanged);
}

}  // namespace

void Pulse(float cameraX, float cameraY, float cameraZ) {
    Api& api = Engine();
    if (!api.ok) return;
    ++g_frame;
    // The local pose is sampled in the script hook, before this frame's physics step. The ped is drawn one
    // step further on, so a bone-less attachment (holster, bandolier) trailed behind a walking player.
    // Lead the local base pose by the step measured between the last two samples. A warp is not a step.
    g_leadX = g_leadY = g_leadZ = 0.f;
    if (g_havePrevPose && !g_postHookRan) {
        const float dx = cameraX - g_prevPoseX, dy = cameraY - g_prevPoseY, dz = cameraZ - g_prevPoseZ;
        if (dx * dx + dy * dy + dz * dz <= 1.f) {
            g_leadX = dx;
            g_leadY = dy;
            g_leadZ = dz;
        }
    }
    g_prevPoseX = cameraX;
    g_prevPoseY = cameraY;
    g_prevPoseZ = cameraZ;
    g_havePrevPose = true;
    StreamCenter(api, cameraX, cameraY, cameraZ);
    // Objects GTA deleted or reused under us are forgotten, never touched again.
    for (auto it = g_live.begin(); it != g_live.end();) {
        if (StillOurs(api, it->second.entity, it->second.state.model)) {
            ++it;
            continue;
        }
        g_byEntity.erase(it->second.entity);
        it = g_live.erase(it);
    }
    const uint64_t revision = WorldRPG::WorldObjects::Revision();
    const bool changed = revision != g_revision;
    const bool hasAttachments = WorldRPG::ServerWorld::HasAnyAttachments();
    if (!changed && !hasAttachments && g_frame % 10) return;
    if (changed) {
        WorldRPG::WorldObjects::Copy(g_states);
        g_revision = revision;
    }
    const uint16_t dimension = WorldRPG::ServerWorld::LocalDimension();
    // Wanted: in the local dimension and near the camera, nearest first, at most kMaxLive.
    std::vector<std::pair<float, State>> wanted;
    // One state per element; Copy lists the client source last, so a script's own
    // transform of a server object wins over the server's.
    std::unordered_map<uint32_t, const State*> latest;
    for (const State& s : g_states) latest[s.id] = &s;
    auto resolveBasePose = [&](uint32_t rootId, float pos[3], float rotDeg[3]) -> bool {
        constexpr float kRadToDeg = 57.29577951308232f;
        pos[0] = pos[1] = pos[2] = 0.f;
        rotDeg[0] = rotDeg[1] = rotDeg[2] = 0.f;
        float heading = 0.f;
        if (rootId == WorldRPG::ServerWorld::LocalPlayer()) {
            WorldRPG::Game::CopyPose(pos[0], pos[1], pos[2], heading);
            pos[0] += g_leadX;
            pos[1] += g_leadY;
            pos[2] += g_leadZ;
            rotDeg[2] = heading * kRadToDeg;
            return true;
        }
        WorldRPG::Game::LocalCarState car;
        if (WorldRPG::Game::CopyLocalCar(car) && car.vehicleId == rootId) {
            pos[0] = car.x; pos[1] = car.y; pos[2] = car.z;
            rotDeg[0] = car.rotX; rotDeg[1] = car.rotY; rotDeg[2] = car.rotZ;
            return true;
        }
        WorldRPG::Game::HostedCar traffic;
        if (WorldRPG::Game::CopyTrafficVehicleState(rootId, traffic)) {
            pos[0] = traffic.x; pos[1] = traffic.y; pos[2] = traffic.z;
            rotDeg[0] = traffic.rotX; rotDeg[1] = traffic.rotY; rotDeg[2] = traffic.rotZ;
            return true;
        }
        auto objIt = latest.find(rootId);
        if (objIt != latest.end()) {
            pos[0] = objIt->second->x; pos[1] = objIt->second->y; pos[2] = objIt->second->z;
            rotDeg[0] = objIt->second->rx * kRadToDeg;
            rotDeg[1] = objIt->second->ry * kRadToDeg;
            rotDeg[2] = objIt->second->rz * kRadToDeg;
            return true;
        }
        WorldRPG::ServerWorld::ActorSpawn vis;
        if (WorldRPG::ServerWorld::CopyVisual(rootId, vis)) {
            pos[0] = vis.x; pos[1] = vis.y; pos[2] = vis.z;
            float rx = 0.f, ry = 0.f, rz = 0.f;
            if (WorldRPG::Game::CopyRemotePose(rootId, rx, ry, rz)) {
                pos[0] = rx; pos[1] = ry; pos[2] = rz;
            }
            int scriptModel = 0;
            float liveHeadingRad = 0.f;
            bool scriptFrozen = false;
            float vx = 0.f, vy = 0.f, vz = 0.f;
            if (WorldRPG::Game::CopyScriptPedFacts(rootId, scriptModel, liveHeadingRad, scriptFrozen) ||
                WorldRPG::Game::CopyRemotePedMotion(rootId, liveHeadingRad, vx, vy, vz)) {
                rotDeg[2] = liveHeadingRad * kRadToDeg;
            } else if (vis.kind == 2) {
                rotDeg[0] = vis.rotX;
                rotDeg[1] = vis.rotY;
                rotDeg[2] = vis.heading * kRadToDeg;
            } else {
                rotDeg[0] = vis.rotX * kRadToDeg;
                rotDeg[1] = vis.rotY * kRadToDeg;
                rotDeg[2] = vis.heading * kRadToDeg;
            }
            return true;
        }
        return WorldRPG::ServerWorld::ElementPose(rootId, pos[0], pos[1], pos[2]);
    };
    for (const auto& entry : latest) {
        State s = *entry.second;
        if (hasAttachments) {
            float attPos[3] = {}, attRotDeg[3] = {};
            if (WorldRPG::ServerWorld::ResolveAttachedTransform(s.id, resolveBasePose, attPos, attRotDeg,
                                                                &WorldRPG::Gta::ReadElementBoneMatrixOnGameThread)) {
                constexpr float kDegToRad = 0.017453292519943295f;
                s.x = attPos[0];
                s.y = attPos[1];
                s.z = attPos[2];
                s.rx = attRotDeg[0] * kDegToRad;
                s.ry = attRotDeg[1] * kDegToRad;
                s.rz = attRotDeg[2] * kDegToRad;
            }
        }
        if (!s.visible || (!s.allDimensions && s.dimension != dimension) || s.model < 0 || s.model > kMaxModel) continue;
        const float dx = s.x - cameraX, dy = s.y - cameraY, dz = s.z - cameraZ;
        const float d2 = dx * dx + dy * dy + dz * dz;
        const auto current = g_live.find(s.id);
        const bool live = current != g_live.end() && current->second.entity;
        const float limit = live ? kStreamOut : kStreamIn;
        if (d2 <= limit * limit) wanted.emplace_back(d2, s);
    }
    std::sort(wanted.begin(), wanted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    size_t maxLive = kMinMaxLive;
    if (auto* pool = static_cast<unsigned char*>(*api.objectPool)) {
        const int poolSize = *reinterpret_cast<int*>(pool + 16);
        if (poolSize > static_cast<int>(kPoolHeadroom)) {
            maxLive = std::clamp(static_cast<size_t>(poolSize) - kPoolHeadroom, kMinMaxLive, kMaxMaxLive);
        }
    }
    if (wanted.size() > maxLive) wanted.resize(maxLive);
    std::unordered_map<uint32_t, const State*> keep;
    for (const auto& [d2, s] : wanted) keep[s.id] = &s;
    // Stream out what is gone, far, or changed model.
    for (auto it = g_live.begin(); it != g_live.end();) {
        const auto found = keep.find(it->first);
        if (found == keep.end() || found->second->model != it->second.state.model) {
            Destroy(api, it->second);
            it = g_live.erase(it);
        } else {
            ++it;
        }
    }
    // Move what changed; create what is new, a few per frame.
    int creates = 0;
    for (const auto& [d2, s0] : wanted) {
        auto found = g_live.find(s0.id);
        if (found != g_live.end() && found->second.entity) {
            const State& was = found->second.state;
            State s = s0;
            // PostPedsAfterPreRender places an object attached to a ped body from the live CPed, after this
            // frame's physics step. Keep its transform and apply only the flag and alpha changes here.
            if (g_postPlaced.count(s.id)) {
                s.x = was.x; s.y = was.y; s.z = was.z;
                s.rx = was.rx; s.ry = was.ry; s.rz = was.rz;
            }
            if (!SameTransform(was, s) || was.collisions != s.collisions || was.interior != s.interior ||
                was.frozen != s.frozen || was.alpha != s.alpha) {
                Move(api, found->second, s);
                found->second.state = s;
            }
            continue;
        }
        const State& s = s0;
        if (creates >= kCreatesPerFrame) continue;
        ++creates;
        if (void* entity = Create(api, s)) {
            g_live[s.id] = {entity, s};
            g_byEntity[entity] = s.id;
        }
    }
}

namespace {
// The pose GTA draws for a CPed: matrix position at +0x30 and the forward row's heading
// (FindPlayerHeading, libGTASA 2.10 0x4f0720: atan2(-forward.x, forward.y); 0 is north, west is +90 degrees,
// the MTA rotation). Anything that is not a live ped body returns false and keeps the Pulse placement.
bool LivePedBasePose(void* entity, float pos[3], float rotDeg[3]) {
    auto* ped = static_cast<unsigned char*>(entity);
    const auto pedAddr = reinterpret_cast<uintptr_t>(ped);
    if (!ped || (pedAddr & 7u) != 0 || pedAddr < 0x10000u) return false;
    if ((ped[0x5A] & 7u) != 3u) return false;  // CEntity::m_nType, 3 = ped
    const auto* matrix = *reinterpret_cast<unsigned char* const*>(ped + 0x18);
    const auto matrixAddr = reinterpret_cast<uintptr_t>(matrix);
    if (!matrix || (matrixAddr & 3u) != 0 || matrixAddr < 0x10000u) return false;
    const float fx = *reinterpret_cast<const float*>(matrix + 0x10);
    const float fy = *reinterpret_cast<const float*>(matrix + 0x14);
    pos[0] = *reinterpret_cast<const float*>(matrix + 0x30);
    pos[1] = *reinterpret_cast<const float*>(matrix + 0x34);
    pos[2] = *reinterpret_cast<const float*>(matrix + 0x38);
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2]) || !std::isfinite(fx) ||
        !std::isfinite(fy) || (fx == 0.f && fy == 0.f))
        return false;
    constexpr float kRadToDeg = 57.29577951308232f;
    rotDeg[0] = rotDeg[1] = 0.f;
    rotDeg[2] = std::atan2(-fx, fy) * kRadToDeg;
    return true;
}

// TEMPORARY DIAG: confirms the matrix attachElementToBone places objects from is in world space. Logs the local
// ped's bone 3 matrix position against CPed::GetBonePosition for a few frames.
void DiagBoneMatrix() {
    static int lines = 0, tick = 0;
    if (lines >= 6 || (++tick % 120) != 0) return;
    using GetBone = void (*)(void*, float*, uint32_t, bool);
    static GetBone getBone = nullptr;
    static bool looked = false;
    if (!looked) {
        looked = true;
        if (void* handle = dlopen("libGTASA.so", RTLD_NOLOAD | RTLD_GLOBAL))
            getBone = reinterpret_cast<GetBone>(dlsym(handle, "_ZN4CPed15GetBonePositionER5RwV3djb"));
    }
    const uint32_t local = WorldRPG::ServerWorld::LocalPlayer();
    void* ped = WorldRPG::Game::ElementEntity(local);
    float root[3], rot[3], mat[16] = {}, ref[3] = {};
    if (!getBone || !LivePedBasePose(ped, root, rot) || !*reinterpret_cast<void**>(static_cast<unsigned char*>(ped) + 0x20) ||
        !WorldRPG::Gta::ReadElementBoneMatrixOnGameThread(local, 3, mat))
        return;
    getBone(ped, ref, 3, true);
    ++lines;
    WO_LOGI("DIAG bone3 matrix pos=%.2f,%.2f,%.2f GetBonePosition=%.2f,%.2f,%.2f root=%.2f,%.2f,%.2f", mat[12], mat[13],
            mat[14], ref[0], ref[1], ref[2], root[0], root[1], root[2]);
}
}  // namespace

// Desktop CClientGame::PostWorldProcessPedsAfterPreRenderHandler (CClientGame.cpp:4122-4157): attached
// elements are placed after the world step and the ped PreRender, from the parent's matrix of that frame.
// Pulse runs before the physics step, so a pose taken there trails a walking ped by one step.
void PostPedsAfterPreRender() {
    g_postHookRan = true;
    g_postPlaced.clear();
    if (g_live.empty() || !WorldRPG::ServerWorld::HasAnyAttachments()) return;
    Api& api = Engine();
    if (!api.ok) return;
    const auto base = [](uint32_t rootId, float pos[3], float rotDeg[3]) -> bool {
        return LivePedBasePose(WorldRPG::Game::ElementEntity(rootId), pos, rotDeg);
    };
    constexpr float kDegToRad = 0.017453292519943295f;
    for (auto& [id, live] : g_live) {
        if (!live.entity || !StillOurs(api, live.entity, live.state.model)) continue;
        float pos[3] = {}, rotDeg[3] = {};
        if (!WorldRPG::ServerWorld::ResolveAttachedTransform(id, base, pos, rotDeg,
                                                             &WorldRPG::Gta::ReadElementBoneMatrixOnGameThread)) continue;
        State s = live.state;
        s.x = pos[0];
        s.y = pos[1];
        s.z = pos[2];
        s.rx = rotDeg[0] * kDegToRad;
        s.ry = rotDeg[1] * kDegToRad;
        s.rz = rotDeg[2] * kDegToRad;
        g_postPlaced[id] = true;
        if (SameTransform(live.state, s)) continue;
        Move(api, live, s);
        live.state = s;
    }
    DiagBoneMatrix();
    static bool logged = false;
    if (!logged && !g_postPlaced.empty()) {
        logged = true;
        WO_LOGI("DIAG attach post-PreRender placed %zu object(s) from the live ped matrix", g_postPlaced.size());
    }
}

void* EntityOf(uint32_t id) {
    const auto found = g_live.find(id);
    return found == g_live.end() ? nullptr : found->second.entity;
}

uint32_t ElementOf(void* entity) {
    const auto found = g_byEntity.find(entity);
    return found == g_byEntity.end() ? 0xFFFFFFFFu : found->second;
}

bool BreakObject(uint32_t id) {
    Api& api = Engine();
    if (!api.objectDamage) return false;
    auto found = g_live.find(id);
    if (found == g_live.end() || !found->second.entity) return false;
    struct Vec3 { float x, y, z; };
    Vec3 fxPos{found->second.state.x, found->second.state.y, found->second.state.z};
    Vec3 fxDir{0.f, 0.f, 1.f};
    api.objectDamage(found->second.entity, 9999.f, &fxPos, &fxDir, nullptr, 0);
    return true;
}

void Reset() {
    Api& api = Engine();
    for (auto& [id, live] : g_live)
        if (api.ok) Destroy(api, live);
    g_live.clear();
    g_postPlaced.clear();
    g_byEntity.clear();
    g_states.clear();
    g_revision = 0;
}

}  // namespace WorldRPG::Game::WorldObjects
