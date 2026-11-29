#pragma once
#include <array>
#include <cstdint>
#include <vector>
#include <utility>
#include "entity/PedSpawn.h"

namespace WorldRPG::Game { struct PedRpcOp; }
namespace WorldRPG::PedQueries {
constexpr unsigned Slots = 13;
struct Weapon {
    uint32_t type = 0, total = 0, clip = 0;
};
struct Snapshot {
    uint64_t generation = 0, revision = 0;
    bool player = false, streamed = false, dead = false, networkDead = false;
    bool onFire = false, inWater = false, ducked = false, choking = false;
    bool aim = false;
    float aimX = 0.f, aimY = 0.f, aimZ = 0.f;
    float health = 100.f;
    int taskType = -1; // no event-response-nontemp task
    unsigned currentSlot = 0;
    std::array<Weapon, Slots> weapons{};
    std::array<uint16_t, Slots> cachedAmmo{};
};
// Client state survives stream-out, but not element deletion or session reset.
void Ensure(uint32_t id, bool player);
void Create(uint32_t id, bool player, const Entity::PedSpawn* spawn = nullptr);
void Forget(uint32_t id);
void Reset();
bool Copy(uint32_t id, Snapshot& out);
// A completed game frame supplies native state for weapon and death queries.
// A changed inventory, respawn or expired frame requires a synchronous read.
using Frame = std::vector<std::pair<uint32_t, Snapshot>>;
void PublishFrame(Frame& frame);
bool CopyFrame(uint32_t id, Snapshot& out);
void InvalidateNative(uint32_t id);
bool Current(uint32_t id, uint64_t generation);
uint64_t Generation(uint32_t id);
uint64_t WeaponRpc(uint32_t id, const Game::PedRpcOp& op);
void Health(uint32_t id, float health, bool clearDead = true);
// PED_SYNC on-fire / in-water bits and the keysync duck, choke and aim origin.
void OnFire(uint32_t id, bool onFire);
void InWater(uint32_t id, bool inWater);
void Jetpack(uint32_t id, bool hasJetpack);
void Keys(uint32_t id, bool ducked, bool choking);
void Aim(uint32_t id, float x, float y, float z);
// CNetAPI::ReadPlayerPuresync (CNetAPI.cpp:830-1021): synced SPlayerPuresyncFlags + contact element.
void SyncFlags(uint32_t id, bool inWater, bool onGround, bool jetpack, bool ducked, bool choking, bool onFire,
               uint32_t contactElement);
// Fire, water, duck, choke, ground, jetpack, contact element and aim origin. Empty when not reported.
// Kept off the weapon snapshot so a keysync cannot invent an inventory.
struct Presentation {
    bool onFire = false, inWater = false, ducked = false, choking = false, aim = false;
    bool onGround = true, hasOnGround = false;
    bool jetpack = false, hasJetpack = false;
    uint32_t contactElement = 0;
    float aimX = 0.f, aimY = 0.f, aimZ = 0.f;
};
Presentation ReadPresentation(uint32_t id);
void Wasted(uint32_t id);
void Spawn(uint32_t id);
// Base inventory for a new GTA body, after offscreen RPCs updated the client cache.
bool CopyRestore(uint32_t id, Snapshot& out);
void StreamOut(uint32_t id, const Snapshot& native);
int WeaponSlot(unsigned type);
bool IsDead(const Snapshot& state);
bool Ammo(const Snapshot& state, unsigned slot, bool clip, uint16_t& out);
// Updates the client weapon slot when the ped already has a snapshot, or creates one for this call.
bool SetCurrentSlot(uint32_t id, unsigned slot, bool player);
}
