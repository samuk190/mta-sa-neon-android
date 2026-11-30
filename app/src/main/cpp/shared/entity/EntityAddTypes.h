#pragma once

// ENTITY_ADD (game packet 50) element parsing: shared types and bit helpers.
// Layout follows mta_neon_source Client/mods/deathmatch/logic/CPacketHandler.cpp
// Packet_EntityAdd, for the 0x0030 peer bitstream that NeonJoinProtocol pins.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../../net/raknet/RakNetWrapper.h"
#include "PedSpawn.h"
#include "../VehicleColors.h"
#include "../SpatialWorld.h"
#include "WeaponSpawn.h"

#ifdef __ANDROID__
#include <android/log.h>
#define ENTITY_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "WorldRPGNeon", __VA_ARGS__)
#else
#define ENTITY_LOGI(...) do { std::printf(__VA_ARGS__); std::printf("\n"); } while (0)
#endif

#define DIAG(...) ENTITY_LOGI("DIAG " __VA_ARGS__)

// Use inside a function that has `reader` and `common` in scope.
#define ENTITY_BODY_FAIL() do { DIAG("ENTITY_ADD fail line=%d id=%u type=%u bit=%zu", __LINE__, common.id, static_cast<unsigned>(common.type), reader.GetReadOffsetBits()); return false; } while (0)

namespace WorldRPG::Entity {

// Per-entity ENTITY_ADD DIAG logging is disabled for bulk join packets (> 32 entities)
// so multi-thousand-entity bursts do not stall mta-net on logd writes. Failure logs always run.
inline thread_local bool g_entityAddVerbose = true;

#define ENTITY_DETAIL(...) do { if (::WorldRPG::Entity::g_entityAddVerbose) DIAG(__VA_ARGS__); } while (0)

// Advertised peer bitstream for the baseline sync fields.
constexpr uint16_t kServerEntityBitStream = 0x0030;

// Element type ids (CClientGame.h enum). Only the values S1 touches are named.
enum ElementType : uint8_t {
    kTypeDummy = 0,
    kTypePlayer = 1,
    kTypeVehicle = 2,
    kTypeObject = 3,
    kTypeMarker = 4,
    kTypeBlip = 5,
    kTypePickup = 6,
    kTypeRadarArea = 7,
    kTypeSpawnpointDeprecated = 8,
    kTypeRemoteClient = 9,
    kTypeConsole = 10,
    kTypePathNode = 11,
    kTypeWorldMesh = 12,
    kTypeTeam = 13,
    kTypePed = 14,
    kTypeColshape = 15,
    kTypeScriptFile = 16,
    kTypeWater = 17,
    kTypeWeapon = 18,
    kTypeBuilding = 23,
};

struct TeamSpawn {
    std::string name;
    bool friendlyFire = false;
    std::vector<uint32_t> players;
};

struct WaterPolygon {
    struct Vertex { int16_t x, y; float z; };
    std::vector<Vertex> vertices;
    bool shallow = false;
    bool visible = true;
};

// SVehicleHandlingSync payload (Shared/sdk/net/SyncStructures.h:1981-2002, CHandlingEntry.h:69-89).
struct VehicleHandlingSync {
    float mass = 1500.f;
    float turnMass = 3000.f;
    float dragCoeff = 2.f;
    float centerOfMassX = 0.f;
    float centerOfMassY = 0.f;
    float centerOfMassZ = 0.f;
    uint32_t percentSubmerged = 75;
    float tractionMultiplier = 0.7f;
    uint8_t driveType = 'R';   // CHandlingEntry::RWD ('R'), FWD ('F'), FOURWHEEL ('4')
    uint8_t engineType = 'P';  // CHandlingEntry::PETROL ('P'), DIESEL ('D'), ELECTRIC ('E')
    uint8_t numberOfGears = 5;
    float engineAcceleration = 10.f;
    float engineInertia = 10.f;
    float maxVelocity = 160.f;
    float brakeDeceleration = 10.f;
    float brakeBias = 0.5f;
    bool abs = false;
    float steeringLock = 30.f;
    float tractionLoss = 0.85f;
    float tractionBias = 0.5f;
    float suspensionForceLevel = 1.2f;
    float suspensionDamping = 0.1f;
    float suspensionHighSpeedDamping = 0.f;
    float suspensionUpperLimit = 0.25f;
    float suspensionLowerLimit = -0.15f;
    float suspensionFrontRearBias = 0.5f;
    float suspensionAntiDiveMultiplier = 0.f;
    float collisionDamageMultiplier = 0.5f;
    uint32_t modelFlags = 0;
    uint32_t handlingFlags = 0;
    float seatOffsetDistance = 0.2f;
    uint32_t monetary = 25000;
    uint8_t headLight = 1;  // CHandlingEntry::SMALL
    uint8_t tailLight = 1;  // CHandlingEntry::SMALL
    uint8_t animGroup = 0;
};

// ENTITY_ADD vehicle body beyond pose/model/colors (CPacketHandler.cpp:3428-3773).
struct VehicleSpawn {
    uint8_t blowState = 0;
    uint8_t paintjob = 3;
    uint8_t doors[6] = {};
    uint8_t wheels[4] = {};
    uint8_t panels[7] = {};
    uint8_t lights[4] = {};
    uint8_t variant = 255;
    uint8_t variant2 = 255;
    bool hasTurret = false;
    float turretX = 0.f;
    float turretY = 0.f;
    bool hasAdjustable = false;
    uint16_t adjustable = 0;
    bool hasDoorRatios = false;
    float doorRatios[6] = {};
    std::vector<uint16_t> upgrades;
    std::string plate;
    uint8_t overrideLights = 0;
    bool landingGearDown = true;
    bool sirensOn = false;
    bool fuelTankExplodable = false;
    bool doorsUndamageable = false;
    bool damageProof = false;
    bool derailed = false;
    bool derailable = true;
    bool trainDirection = false;
    bool taxiLightOn = false;
    bool hasHeadlightColor = false;
    uint8_t headR = 255, headG = 255, headB = 255;
    bool hasHandling = false;
    VehicleHandlingSync handling;
    bool hasSirens = false;
    uint8_t sirenCount = 0;
    uint8_t sirenType = 0;
    struct SirenPoint {
        uint8_t id = 0;
        float x = 0.f, y = 0.f, z = 0.f;
        uint8_t r = 0, g = 0, b = 0, a = 255;
        uint32_t minAlpha = 0;
        bool f360 = false, losCheck = true, randomiser = true, silent = false;
    };
    std::vector<SirenPoint> sirenPoints;
};

struct Visual {
    std::shared_ptr<WaterPolygon> water;
    uint64_t generation = 0, shapeRevision = 0;
    std::shared_ptr<const Spatial::Geometry> colshape;
    std::string dummyType;  // CClientDummy::m_strTypeName (CPacketHandler.cpp:4190-4198)
    int kind = 0; // 0 dummy, 4 marker, 5 blip, 7 area, 14 ped, 1 player
    int model = -1;
    float x = 0, y = 0, z = 0, w = 0, h = 0, size = 1;
    int icon = 0;
    int r = 255, g = 255, b = 255, a = 255;
    int markerType = 2;
    bool markerIgnoreAlpha = false;
    bool radarFlashing = false;
    bool markerHasTarget = false;
    float markerTargetX = 0, markerTargetY = 0, markerTargetZ = 0;
    int markerArrowR = 255, markerArrowG = 64, markerArrowB = 64, markerArrowA = 255;
    float markerArrowSize = 0.625f;
    float heading = 0;
    // Vehicles (kind 2): roll and pitch in degrees, from the ENTITY_ADD body, and SVehicleHealthSync.
    // Objects (kind 3): rotation x and y in radians (heading is z).
    // health < 0 means the body did not carry one.
    float rotX = 0, rotY = 0;
    // Objects (kind 3): CObject flags and scale from the ENTITY_ADD body (CPacketHandler.cpp:3167-3252).
    bool objectLowLod = false, objectAllDimensions = false, objectFrozen = false;
    bool objectDoubleSided = false, objectBreakable = true, objectBroken = false, objectRespawnable = true;
    float objectScaleX = 1.f, objectScaleY = 1.f, objectScaleZ = 1.f;
    // Objects (kind 3) & Buildings (kind 23): LowLodObjectID from CPacketHandler::Packet_EntityAdd.
    uint32_t lowLodId = 0xFFFFFFFFu;
    // Pickups (kind 6): state from ENTITY_ADD / SET_PICKUP_TYPE / PICKUP_HIDESHOW / PICKUP_HIT_CONFIRM.
    bool pickupVisible = true;
    uint8_t pickupType = 0;
    float pickupAmount = 0.f;
    uint8_t pickupWeapon = 0;
    uint16_t pickupAmmo = 0;
    float health = -1.f;
    int vehicleDoorLock = 1;
    bool vehicleFrozen = false;
    bool vehicleEngineOn = false;
    uint8_t vehicleAlpha = 255;
    uint16_t nitroUpgrade = 0;
    uint64_t nitroRevision = 0;
    std::optional<VehicleColors> vehicleColors;
    bool hosted = false;
    // ENTITY_ADD common header. CClientPed::SetInterior / RequestCollision use it.
    uint8_t interior = 0;
    // ENTITY_ADD sync time context (CPacketHandler::Packet_EntityAdd sets it on the element).
    uint8_t syncTimeContext = 0;
    // ENTITY_ADD common header / PLAYER_LIST / SET_ELEMENT_DIMENSION (CClientEntity::m_usDimension).
    uint16_t dimension = 0;
    uint32_t attached = 0xFFFFFFFFu;
    int blipHandle = -1;
    bool blipLive = false;
    int16_t blipOrdering = 0;
    uint16_t blipVisibleDistance = 16383;
    // Peds (kind 14) only: the rest of the ENTITY_ADD ped body. Shared so copies of Visual stay cheap.
    std::shared_ptr<const PedSpawn> ped;
    std::shared_ptr<const WeaponSpawn> weapon;
    std::shared_ptr<const TeamSpawn> team;
    std::shared_ptr<const VehicleSpawn> vehicle;
};

struct Datum {
    bool number = false;
    // Lua boolean (LUA_TBOOLEAN, CLuaArgument::ReadFromBitStream): value is 1 or 0 and number is true,
    // so readers that want a number keep working; getElementData returns true/false as desktop does.
    bool boolean = false;
    double value = 0;
    std::string text;
    bool element = false;
};

// Output of the common ENTITY_ADD header (reference order), including custom data and name.
struct EntityCommon {
    uint32_t id = 0;
    uint8_t type = 0;
    uint32_t parent = 0;
    uint8_t interior = 0;
    uint32_t dimension = 0;
    bool attached = false;
    uint32_t attachedTo = 0;
    float attachedX = 0, attachedY = 0, attachedZ = 0;
    float attachedRotX = 0, attachedRotY = 0, attachedRotZ = 0; // degrees
    bool collisions = false;
    bool callProp = true;     // default true, as in the reference
    // One byte after the name. Desktop stores it with SetSyncTimeContext (CPacketHandler.cpp 4420).
    uint8_t syncTimeContext = 0;
    std::string name;
    std::vector<std::pair<std::string, Datum>> customData;
};

// ---- Bit helpers (widths verified against SyncStructures.h / bitstream.h) ----

inline bool ReadFlag(Net::BitStreamReader& reader, bool& out) {
    uint8_t bit = 0;
    if (!reader.ReadBits(&bit, 1)) return false;
    out = (bit & 1u) != 0;
    return true;
}

// ElementID: 17 bits, all-ones means INVALID_ELEMENT_ID.
inline bool ReadElementId(Net::BitStreamReader& reader, uint32_t& out) {
    uint8_t bytes[4] = {};
    if (!reader.ReadBits(bytes, 17)) return false;
    uint32_t value = 0;
    std::memcpy(&value, bytes, 4);
    out = value == ((1u << 17) - 1) ? 0xFFFFFFFFu : value;
    return true;
}

// NetBitStream ReadCompressed for an integer of `bytes` width (1-4).
inline bool ReadCompressed(Net::BitStreamReader& reader, int bytes, uint32_t& out) {
    out = 0;
    if (bytes < 1 || bytes > 4) return false;
    for (int i = bytes - 1; i > 0; --i) {
        bool empty = false;
        if (!ReadFlag(reader, empty)) return false;
        if (!empty) {
            uint8_t buf[4] = {};
            if (!reader.ReadBits(buf, static_cast<size_t>((i + 1) * 8))) return false;
            for (int b = 0; b <= i; ++b) out |= static_cast<uint32_t>(buf[b]) << (8 * b);
            return true;
        }
    }
    bool highNibbleEmpty = false;
    if (!ReadFlag(reader, highNibbleEmpty)) return false;
    if (!highNibbleEmpty) {
        uint8_t low = 0;
        if (!reader.Read(low)) return false;
        out = low;
        return true;
    }
    uint8_t nibble = 0;
    if (!reader.ReadBits(&nibble, 4)) return false;
    out = nibble & 0x0Fu;
    return true;
}

// SPositionComponentSync at 0x0030: SFloatSync<14, 10> = 24 signed bits, value / 1024.
inline bool ReadFixed24(Net::BitStreamReader& reader, float& out) {
    uint8_t bytes[4] = {};
    if (!reader.ReadBits(bytes, 24)) return false;
    int32_t raw = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16);
    if (raw & 0x800000) raw |= ~0xFFFFFF;
    out = static_cast<float>(raw) / 1024.f;
    return true;
}

// SPositionSync(false): two fixed24 components, then a float Z.
inline bool ReadPosition(Net::BitStreamReader& reader, float& x, float& y, float& z) {
    return ReadFixed24(reader, x) && ReadFixed24(reader, y) && reader.Read(z) && std::isfinite(z);
}

// SPosition2DSync(false): two fixed24 components.
inline bool ReadPosition2(Net::BitStreamReader& reader, float& x, float& y) {
    return ReadFixed24(reader, x) && ReadFixed24(reader, y);
}

inline bool SkipBytes(Net::BitStreamReader& reader, uint32_t count) {
    if (count > 1024 * 1024) return false;
    std::vector<uint8_t> dump(count);
    return count == 0 || reader.ReadBits(dump.data(), count * 8);
}

// Reads a ReadCompressed(ushort) length followed by that many raw bytes.
inline bool ReadSizedName(Net::BitStreamReader& reader, std::string& out, uint32_t maxLength) {
    uint32_t length = 0;
    out.clear();
    if (!ReadCompressed(reader, 2, length) || length > maxLength) return false;
    std::vector<uint8_t> bytes(length);
    if (length && !reader.ReadBits(bytes.data(), length * 8)) return false;
    out.assign(bytes.begin(), bytes.end());
    return true;
}

// CLuaArgument::ReadFromBitStream equivalent. Defined in EntityAddCore.cpp.
bool ReadLuaValue(Net::BitStreamReader& reader, Datum& out);

// ---- Element parsing ----

// Common header, custom data and name. Defined in EntityAddCore.cpp.
bool ReadEntityCommon(Net::BitStreamReader& reader, EntityCommon& out, bool extendedHeader);

// Dispatch on common.type. Defined in EntityAddCore.cpp.
// Returns false on a parse failure (DIAG already logged); the caller stops the packet.
// Resolver runs under the caller's element-table lock; -1 means unknown.
using ElementKindResolver = std::function<int(uint32_t)>;
bool ReadEntityBody(Net::BitStreamReader& reader, const EntityCommon& common, Visual& visual,
                    const ElementKindResolver& resolveKind = {}, bool currentWaterFlags = true);

// Per-type bodies.
bool ReadEntityBodyPed(Net::BitStreamReader& reader, const EntityCommon& common, Visual& visual);      // EntityAddPed.cpp (stub)
bool ReadEntityBodyVehicle(Net::BitStreamReader& reader, const EntityCommon& common, Visual& visual);  // EntityAddVehicle.cpp (stub)
bool ReadEntityBodyObject(Net::BitStreamReader& reader, const EntityCommon& common, Visual& visual,
                          const ElementKindResolver& resolveKind = {}); // EntityAddObject.cpp
bool ReadEntityBodyDummy(Net::BitStreamReader& reader, const EntityCommon& common, Visual& visual);   // EntityAddDummy.cpp
bool ReadEntityBodyMarker(Net::BitStreamReader& reader, const EntityCommon& common, Visual& visual);  // EntityAddMarker.cpp
bool ReadEntityBodyOther(Net::BitStreamReader& reader, const EntityCommon& common, Visual& visual);   // EntityAddOther.cpp: BLIP, PICKUP, RADAR_AREA, COLSHAPE, PATH_NODE, TEAM, ...

} // namespace WorldRPG::Entity
