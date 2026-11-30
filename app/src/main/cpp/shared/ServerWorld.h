#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "entity/PedSpawn.h"
#include "VehicleColors.h"
#include "SpatialWorld.h"
#include "entity/WeaponSpawn.h"

namespace WorldRPG::Net {
struct ResourceStartInfo;
class BitStreamReader;
}

namespace WorldRPG::ServerWorld {

// Reconnect: forgets every element, its custom data and the resource root of the old session. Radar blips of the
// old session are cleared on the next Tick (game thread). Call before the new session's first packet.
void ResetSession();
// Drops a resource-root placeholder (kind 0) stored by OnResourceStart. A real
// player, ped, vehicle, marker or blip is left alone.
void ForgetPlaceholder(uint32_t id);

void SetLocalPlayer(uint32_t id);
uint32_t LocalPlayer();
void NotePlayerSkin(uint32_t id, int model);

// -1 until PLAYER_LIST or ENTITY_ADD names a model.
int ModelOf(uint32_t id);

// isBoolean (optional) is set when the server sent a Lua boolean; number is then 1 or 0.
uint64_t LuaHandleGeneration(uint32_t id);
bool GetData(uint32_t id, const char* key, double& number, std::string& text, bool& isNumber,
             bool* isBoolean = nullptr, bool* isElement = nullptr);

// One custom-data value as GetData reports it (number, or text when number is false).
struct ElementDataValue {
    bool number = false;
    bool boolean = false;
    double value = 0;
    std::string text;
    bool element = false;
};

// Own custom data for one element. Empty when the element has none.
void CopyElementData(uint32_t id, std::vector<std::pair<std::string, ElementDataValue>>& out);

// Nick from the join or from PLAYER_LIST. False when this id has no nick yet.
bool CopyPlayerNick(uint32_t id, std::string& out);
void NotePlayerNick(uint32_t id, const std::string& nick);
// Case-insensitive nick match among players (CClientPlayerManager::Get, default insensitive).
bool FindPlayerByNick(const std::string& nick, uint32_t& id);

void ConfigureEntityAdd(bool currentWaterFlags, bool preferExtendedHeader);
void OnEntityAdd(const uint8_t* body, size_t length, size_t bits);
void OnEntityRemove(const uint8_t* body, size_t length, size_t bits);
void OnCustomData(const uint8_t* body, size_t length, size_t bits);
// CElementRPCs::SetElementData (CElementRPCs.cpp:84-102): compressed u16 name length, the name, one CLuaArgument.
// Reads from the RPC body after the element id. False on a malformed body.
bool ReadSetElementDataRpc(uint32_t id, Net::BitStreamReader& reader);
// CElementRPCs::RemoveElementData (104-120): compressed u16 name length, the name, one bit (recursive, unused).
bool ReadRemoveElementDataRpc(uint32_t id, Net::BitStreamReader& reader);
void OnPlayerList(const uint8_t* body, size_t length, size_t bits);
void OnResourceStart(const WorldRPG::Net::ResourceStartInfo& info);
uint32_t LastResourceRoot();

struct ActorSpawn {
    uint32_t id = 0;
    int kind = 0;
    int model = -1;
    float x = 0, y = 0, z = 0, heading = 0;
    // Vehicles only (see Entity::Visual): roll and pitch in degrees, and health (< 0 when unknown).
    float rotX = 0, rotY = 0;
    float health = -1.f;
    bool hosted = false;
    // ENTITY_ADD interior (CPacketHandler common header). Outdoor traffic is 0.
    uint8_t interior = 0;
    int vehicleDoorLock = 1;
    bool vehicleFrozen = false;
    bool vehicleEngineOn = false;
    uint8_t vehicleAlpha = 255;
    uint16_t nitroUpgrade = 0;
    uint64_t nitroRevision = 0;
    std::optional<VehicleColors> vehicleColors;
};
// Copies peds (kind 14) and vehicles (kind 2).
// Both limits negative: the two kinds share `capacity` (a run of vehicles can fill it).
// Otherwise each kind stops at its own limit and peds are copied first, so a full vehicle
// quota cannot take a ped slot. `capacity` is the size of `out`.
int CopyActors(ActorSpawn* out, int capacity, int pedLimit = -1, int vehicleLimit = -1);
// Copies known remote player element ids (kind 1 or PLAYER_LIST nick), excluding the local player.
int CopyPlayers(uint32_t* out, int capacity);
void SetActorHost(uint32_t id, bool host);
bool ActorHosted(uint32_t id);
bool ElementPose(uint32_t id, float& x, float& y, float& z);
bool CopyVisual(uint32_t id, ActorSpawn& out);
void CopySpatialElements(std::vector<Spatial::Element>& out);
uint64_t ElementGeneration(uint32_t id);
bool CopyColshape(uint32_t id,Spatial::Element& out);
bool UpdateColshape(uint32_t id, const std::function<bool(Spatial::Geometry&)>& update);
const char* ElementKindName(uint32_t id);
// Exact element type string, preserving custom CClientDummy type names (CPacketHandler.cpp:4190-4198).
bool CopyElementTypeName(uint32_t id, std::string& out);
// Copies all server element IDs whose element type matches typeName (CLuaElementDefs::GetElementsByType).
void CopyElementsByType(const char* typeName, std::vector<uint32_t>& out);
int CountKind(int kind);
// ENTITY_ADD marker body fields that Packet_EntityAdd stores on the client marker.
struct MarkerFields {
    int type = 2;
    float x = 0, y = 0, z = 0, size = 1;
    int r = 255, g = 255, b = 255, a = 255;
    int icon = 0;
    bool ignoreAlpha = false;
    bool hasTarget = false;
    float targetX = 0, targetY = 0, targetZ = 0;
    int arrowR = 255, arrowG = 64, arrowB = 64, arrowA = 255;
    float arrowSize = 0.625f;
};
bool CopyMarkerFields(uint32_t id, MarkerFields& out);
struct RadarFields {
    float x = 0, y = 0, w = 0, h = 0;
    int r = 255, g = 0, b = 0, a = 255;
    bool flashing = false;
};
bool CopyRadarFields(uint32_t id, RadarFields& out);
struct BlipFields {
    float x = 0, y = 0, z = 0;
    int icon = 0;
    int size = 2;
    int r = 255, g = 0, b = 0, a = 255;
    int16_t ordering = 0;
    uint16_t visibleDistance = 16383;
    uint32_t attached = 0xFFFFFFFFu;
};
bool CopyBlipFields(uint32_t id, BlipFields& out);
struct PickupFields {
    float x = 0, y = 0, z = 0;
    uint8_t type = 0;
    float amount = 0.f;
    uint8_t weapon = 0;
    uint16_t ammo = 0;
    int model = 1240;
    bool visible = true;
};
bool CopyPickupFields(uint32_t id, PickupFields& out);
struct ObjectFields {
    int model = 0;
    float x = 0, y = 0, z = 0;
    float rotX = 0, rotY = 0, rotZ = 0;
    float scaleX = 1.f, scaleY = 1.f, scaleZ = 1.f;
    float health = 1000.f;
    bool lowLod = false;
    uint32_t lowLodId = 0xFFFFFFFFu;
    bool doubleSided = false;
    bool breakable = true;
    bool broken = false;
    bool respawnable = true;
    bool frozen = false;
    bool allDimensions = false;
};
bool CopyObjectFields(uint32_t id, ObjectFields& out);
void UpdateObjectScale(uint32_t id, float sx, float sy, float sz);
// CClientObject::SetVisibleInAllDimensions (CClientObject.cpp:1173-1189).
void UpdateObjectAllDimensions(uint32_t id, bool visible, uint16_t newDimension);
struct TeamFields {
    uint32_t id = 0;
    std::string name;
    int r = 0, g = 0, b = 0;
    bool friendlyFire = false;
    std::vector<uint32_t> players;
};
void CopyTeams(std::vector<TeamFields>& out);
bool CopyTeam(uint32_t id, TeamFields& out);
// Sync time context from ENTITY_ADD (0 when this id has none). Desktop CClientEntity::GetSyncTimeContext.
uint8_t SyncTimeContext(uint32_t id);
bool CanUpdateSync(uint32_t id, uint8_t received);
// The ENTITY_ADD ped body beyond pose and model (PedSpawn.h). False when the id is not a ped from ENTITY_ADD.
bool CopyPedSpawn(uint32_t id, Entity::PedSpawn& out);
// Last ENTITY_ADD weapon snapshot. False for removed elements and other types.
bool CopyWeaponSpawn(uint32_t id, Entity::WeaponSpawn& out);
// Attachment metadata received in ENTITY_ADD. This does not move a GTA body.
struct Attachment {
    uint32_t parent = 0xFFFFFFFFu;
    float position[3] = {}, rotation[3] = {}; // Lua-facing rotation in degrees.
    // Android extension (attachElementToBone): GTA bone tag on the parent ped, or -1 for a plain attachElements link.
    int32_t bone = -1;
};
bool CopyAttachment(uint32_t id, Attachment& out);
// setElementAttachedOffsets. Rotation stays in degrees, the same units CopyAttachment returns.
// A missing record is created unattached. An existing parent is left in place.
void NoteAttachedOffsets(uint32_t id, float x, float y, float z, float rx, float ry, float rz);
// CClientEntity::AttachTo (CClientEntity.cpp:632-665): links id under parent, or unlinks it when parent is
// 0xFFFFFFFF. The offsets stay, as on desktop. An element is never attached to itself.
void NoteAttachTo(uint32_t id, uint32_t parent);
// Android extension: the bone of the parent ped the attachment follows (-1 clears it). Detaching also clears it.
void NoteAttachBone(uint32_t id, int32_t bone);
std::vector<uint32_t> CopyAttachedElements(uint32_t parent);
bool HasAnyAttachments();
// Desktop Utils::AttachedMatrix + CClientEntity::DoAttaching (CClientEntity.cpp:1185-1197,
// Shared/sdk/CMatrix.h:83-102, 237-278). Rotation angles are in degrees.
void ComposeAttachedTransform(const float parentPos[3], const float parentRotDeg[3],
                              const float offsetPos[3], const float offsetRotDeg[3],
                              float outPos[3], float outRotDeg[3]);
// Android extension following worldrpg_pattach/client.lua:320-395 (onPedsProcessed): the attached element's matrix is
// offsetRotation * bone rotation, positioned at bonePosition + offset expressed in the bone axes. boneMat is the 16 floats
// getElementBoneMatrix returns (rows right, forward, up, position). Angles are in degrees.
void ComposeBoneAttachedTransform(const float boneMat[16], const float offsetPos[3], const float offsetRotDeg[3],
                                  float outPos[3], float outRotDeg[3]);
// Resolves world pose of an attached element by walking its parent chain (cycle-safe, max depth 8).
// Returns false if id is not attached or the root ancestor pose cannot be resolved.
// boneMatrixGetter reads the world bone matrix of a ped for a link made with attachElementToBone. Without one, or when it
// fails, that link is composed with the plain parent pose, as attachElements does.
using BoneMatrixGetter = std::function<bool(uint32_t pedId, int32_t bone, float outMat[16])>;
bool ResolveAttachedTransform(
    uint32_t id,
    const std::function<bool(uint32_t, float[3], float[3])>& basePoseGetter,
    float outPos[3], float outRotDeg[3],
    const BoneMatrixGetter& boneMatrixGetter = {});
// PLAYER_QUIT (5): CPacketHandler::Packet_PlayerQuit -> CClientGame::QuitPlayer deletes the player element.
// reason is CClientGame::QuitPlayer's text ("Quit", "Kicked", ... "Unknown").
void OnPlayerQuit(uint32_t id, const char* reason = "Unknown");

// One server-side custom data change: SetCustomData / DeleteCustomData (CClientEntity.cpp 473-521).
struct ElementDataChange {
    uint32_t id = 0;
    std::string key;
    bool hadOld = false;
    ElementDataValue oldValue;
    bool hasNew = false;  // false: the key was removed
    ElementDataValue newValue;
};

// Script events for what the server changes: onClientPlayerJoin (Packet_PlayerList, bJustJoined),
// onClientPlayerQuit (QuitPlayer), onClientElementDestroy (CElementDeleter::Delete) and
// onClientElementDataChange. Called on the network pulse thread, which also runs the VM, outside
// the world lock, while the element is still known (desktop fires before deleting).
struct LifecycleHooks {
    void (*playerJoin)(uint32_t id) = nullptr;
    void (*playerQuit)(uint32_t id, const char* reason) = nullptr;
    void (*elementDestroy)(uint32_t id) = nullptr;
    void (*dataChange)(const ElementDataChange& change) = nullptr;
};
void SetLifecycleHooks(const LifecycleHooks& hooks);
// A remote player this session knows (PLAYER_LIST nick, PLAYER_SPAWN skin, or a body record of kind 1).
bool IsKnownPlayer(uint32_t id);
// A PLAYER_PURESYNC came from this id: it is a player (kind 1) even without a PLAYER_LIST or PLAYER_SPAWN record.
void NotePlayerSeen(uint32_t id);
// CClientPlayer::SetPing / GetPing (CNetAPI.cpp:855, 1347, 2147): remote player latency in ms.
void NotePlayerPing(uint32_t id, uint16_t pingMs);
uint16_t PlayerPing(uint32_t id);
// CClientEntity::SetSyncTimeContext from an RPC (SET_ELEMENT_POSITION, SET_ELEMENT_HEALTH, SET_PED_ARMOR, ...).
void SetSyncTimeContext(uint32_t id, uint8_t context);
// Element record updates from RPCs, so the per-frame actor copy does not undo them.
void NoteElementPosition(uint32_t id, float x, float y, float z);
void NoteElementHeading(uint32_t id, float headingRad);
void NoteElementHealth(uint32_t id, float health);
void NoteElementInterior(uint32_t id, uint8_t interior);
void NoteElementModel(uint32_t id, int model);
// Pickup visibility/model updates from PICKUP_HIDESHOW (52) and PICKUP_HIT_CONFIRM (53).
void NotePickupHideShow(uint32_t id, bool visible, uint16_t model);
void NotePickupVisible(uint32_t id, bool visible);
bool CopyPickupState(uint32_t id, bool& visible, int& model);
// Vehicle pose/health updates from LIGHTSYNC (34), VEHICLE_RESYNC (35), VEHICLE_SPAWN (57), VEHICLE_TRAILER (60).
void NoteVehiclePose(uint32_t id, bool hasPos, const float pos[3], bool hasRot, const float rotDeg[3],
                     bool hasHealth, float health);
// Object sync updates from OBJECT_STARTSYNC (86), OBJECT_STOPSYNC (87), OBJECT_SYNC (88).
void NoteObjectSync(uint32_t id, bool hasPos, const float pos[3], bool hasRot, const float rotRad[3],
                    bool hasHealth, float health);
void SetObjectSyncHosted(uint32_t id, bool hosted);
bool ObjectSyncHosted(uint32_t id);
// Building LowLodObjectID from ENTITY_ADD (23). False when id is not a building.
bool CopyBuildingLowLod(uint32_t id, uint32_t& outLowLod);
// A vehicle element for script state. Does not replace a player, ped, or other live kind.
void NoteVehicle(uint32_t id, int model);
bool SetVehicleColors(uint32_t id, const VehicleColors& colors);
int VehicleDoorLockMode(uint32_t id);
bool SetVehicleDoorLockMode(uint32_t id, int mode);
uint16_t VehicleNitroUpgrade(uint32_t id);
bool SetVehicleNitroUpgrade(uint32_t id, uint16_t upgrade, bool installed);
// CClientEntity::SetDimension and CClientGame::SetAllDimensions. A ped whose dimension is not the local one is streamed
// out (no body). DimensionOf returns the local dimension for an element this session has no record of.
void NoteElementDimension(uint32_t id, uint16_t dimension);
uint16_t DimensionOf(uint32_t id);
uint8_t InteriorOf(uint32_t id);
void SetLocalDimension(uint16_t dimension);
uint16_t LocalDimension();

// Server info sync (PACKET_ID_SERVER_INFO_SYNC = 106) and entity RPC updates (CBlipRPCs, CRadarRPCs,
// CMarkerRPCs, CPickupRPCs, CTeamRPCs, CVehicleRPCs/CObjectRPCs DestroyAll*).
void SetMaxPlayers(uint32_t maxPlayers);
uint32_t MaxPlayers();

// CWorldRPCs::SetSyncIntervals (CWorldRPCs.cpp:594-606) / CTickRateSettings (CTickRateSettings.h:14-48).
struct SyncIntervals {
    int32_t pureSync = 100;
    int32_t lightSync = 1500;
    int32_t camSync = 500;
    int32_t pedSync = 400;
    int32_t unoccupiedVehicle = 400;
    int32_t objectSync = 500;
    int32_t keySyncRotation = 100;
    int32_t keySyncAnalogMove = 100;
    int32_t pedSyncerDistance = 100;
    int32_t unoccupiedVehicleSyncerDistance = 130;
};
void SetSyncIntervals(const SyncIntervals& intervals);
SyncIntervals GetSyncIntervals();
void UpdateBlip(uint32_t id, const int* icon, const int* size, const uint8_t* rgba4,
                const int16_t* ordering, const uint16_t* visibleDistance);
void UpdateRadarArea(uint32_t id, const float* sizeXY, const uint8_t* rgba4, const bool* flashing);
void UpdateMarker(uint32_t id, const int* type, const uint8_t* rgba4, const float* size,
                  const int* icon, const bool* hasTarget, const float* targetXYZ);
void UpdateMarkerArrow(uint32_t id, const uint8_t* rgba4, const float* size);
void UpdatePickupType(uint32_t id, uint8_t type, float amount, uint8_t weapon, uint16_t ammo, uint16_t model);
void UpdateTeam(uint32_t id, const std::string* name, const uint8_t* rgb3, const bool* friendlyFire);
void NotePlayerTeam(uint32_t playerId, uint32_t teamId);
void DestroyAllOfKind(int kind);

// Radar blips and the F11 snapshot. Call on the game thread.
void Tick(float playerX, float playerY, float playerZ);
std::string MapSnapshot(float playerX, float playerY, float playerHeading);

} // namespace WorldRPG::ServerWorld
