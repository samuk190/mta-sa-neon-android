#include "RemoteVehicle.h"

#include "GameEngine.h"
#include "../shared/LuaApiExtra.h"
#include "../shared/ServerWorld.h"

#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace WorldRPG::RemoteVehicle {
namespace {

struct Occupant {
    uint32_t vehicleId = 0xFFFFFFFFu;
    uint8_t seat = 0;
};

std::mutex g_mutex;
std::unordered_map<uint32_t, Occupant> g_occupants;

} // namespace

void SetOccupant(uint32_t playerId, uint32_t vehicleId, uint8_t seat) {
    uint32_t displaced = 0;
    {
        std::lock_guard lock(g_mutex);
        const auto current = g_occupants.find(playerId);
        if (current != g_occupants.end() && current->second.vehicleId == vehicleId && current->second.seat == seat) return;
        for (auto it = g_occupants.begin(); it != g_occupants.end(); ++it) {
            if (it->second.vehicleId == vehicleId && it->second.seat == seat) {
                displaced = it->first;
                g_occupants.erase(it);
                break;
            }
        }
        g_occupants[playerId] = Occupant{vehicleId, seat};
    }
    if (displaced) Game::NoteRemoteUnseat(displaced);
}

void ClearOccupant(uint32_t playerId) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_occupants.erase(playerId);
}

bool ClearMatchingSeat(uint32_t playerId, uint32_t vehicleId, uint8_t seat) {
    std::lock_guard lock(g_mutex);
    auto it = g_occupants.find(playerId);
    if (it == g_occupants.end() || it->second.vehicleId != vehicleId || it->second.seat != seat) return false;
    g_occupants.erase(it);
    return true;
}

void ResetSession() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_occupants.clear();
}

bool FindOccupant(uint32_t playerId, uint32_t& vehicleId, uint8_t& seat) {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto found = g_occupants.find(playerId);
    if (found == g_occupants.end()) return false;
    vehicleId = found->second.vehicleId;
    seat = found->second.seat;
    return true;
}

void ForgetElement(uint32_t id) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_occupants.erase(id);
    for (auto it = g_occupants.begin(); it != g_occupants.end();) {
        it = it->second.vehicleId == id ? g_occupants.erase(it) : std::next(it);
    }
}

bool FindSeatOccupant(uint32_t vehicleId, uint8_t seat, uint32_t& playerId) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const auto& [id, occupant] : g_occupants) {
        if (occupant.vehicleId != vehicleId || occupant.seat != seat) continue;
        playerId = id;
        return true;
    }
    return false;
}

std::vector<uint32_t> OccupantsOf(uint32_t vehicleId) {
    std::vector<uint32_t> result;
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const auto& [id, occupant] : g_occupants) {
        if (occupant.vehicleId == vehicleId) result.push_back(id);
    }
    return result;
}

// CUnoccupiedVehicleSync.cpp:178-208. Read the whole packet entry before checking
// whether this vehicle or its sync time context is still current.
void ApplyUnoccupied(const VehicleSync::UnoccupiedUpdate& update) {
    if (std::strcmp(ServerWorld::ElementKindName(update.vehicleId), "vehicle") != 0) return;
    if (!ServerWorld::CanUpdateSync(update.vehicleId, update.timeContext)) return;
    if (update.syncPosition && (!std::isfinite(update.position.x) || !std::isfinite(update.position.y) ||
                                !std::isfinite(update.position.z))) return;
    if (update.syncRotation && (!std::isfinite(update.rotation.x) || !std::isfinite(update.rotation.y) ||
                                !std::isfinite(update.rotation.z))) return;
    if (update.syncHealth && !std::isfinite(update.health)) return;
    const float pos[3] = {update.position.x, update.position.y, update.position.z};
    const float rot[3] = {update.rotation.x, update.rotation.y, update.rotation.z};
    ServerWorld::NoteVehiclePose(update.vehicleId, update.syncPosition, pos,
                                 update.syncRotation, rot, update.syncHealth, update.health);
    Script::VehicleApplyUnoccupiedSync(update.vehicleId, update.engineOn, update.derailed);
    Game::NoteUnoccupiedVehicleSync(update);
}

void ApplyOccupied(uint32_t playerId, uint32_t vehicleId, uint8_t seat, const VehicleSync::OccupiedSync& s) {
    if (playerId != 0 && playerId != 0xFFFFFFFFu && playerId != ServerWorld::LocalPlayer()) {
        ServerWorld::NotePlayerPing(playerId, s.latency);
    }
    if (vehicleId == 0 || vehicleId == 0xFFFFFFFFu) {
        DIAG("PLAYER_VEHICLE_PURESYNC player=%u invalid vehicle", playerId);
        return;
    }
    if (seat != 0 || !s.hasDriverBlock) {
        float vx = 0.f, vy = 0.f, vz = 0.f;
        if (ServerWorld::ElementPose(vehicleId, vx, vy, vz)) {
            ServerWorld::NoteElementPosition(playerId, vx, vy, vz);
        }
        DIAG("PLAYER_VEHICLE_PURESYNC player=%u veh=%u seat=%u hp=%.1f (passenger, no pose)", playerId, vehicleId,
             static_cast<unsigned>(seat), s.playerHealth);
        return;
    }
    // Desktop CNetAPI::ReadVehiclePuresync (CNetAPI.cpp:1306-1580) applies remote driver updates
    // whenever another player is the driver; only skip if the local player is the driver.
    if (playerId == ServerWorld::LocalPlayer()) return;

    const bool poseFinite = std::isfinite(s.position.x) && std::isfinite(s.position.y) && std::isfinite(s.position.z) &&
                            std::isfinite(s.rotation.x) && std::isfinite(s.rotation.y) && std::isfinite(s.rotation.z);
    const bool applyPose = poseFinite && !(s.trainBlock && !s.flags.derailed);
    const float pos[3] = {s.position.x, s.position.y, s.position.z};
    const float rot[3] = {s.rotation.x, s.rotation.y, s.rotation.z};
    if (applyPose) {
        ServerWorld::NoteElementPosition(playerId, pos[0], pos[1], pos[2]);
        // Desktop CNetAPI::ReadVehiclePuresync (CNetAPI.cpp:1408-1418): UpdatePedPositions moves
        // every other occupant with the driven vehicle so passenger positions stay current.
        for (uint32_t occId : OccupantsOf(vehicleId)) {
            if (occId != playerId && occId != ServerWorld::LocalPlayer()) {
                ServerWorld::NoteElementPosition(occId, pos[0], pos[1], pos[2]);
            }
        }
    }
    const bool healthFinite = std::isfinite(s.vehicleHealth);
    ServerWorld::NoteVehiclePose(vehicleId, applyPose, pos, applyPose, rot, healthFinite, s.vehicleHealth);
    Script::VehicleApplyOccupiedSync(vehicleId, s);

    if (!applyPose) {
        DIAG("PLAYER_VEHICLE_PURESYNC veh=%u train on track, pose not applied", vehicleId);
    } else {
        WorldRPG::Game::NoteRemoteVehicleSync(vehicleId, s.remoteModel, s.position, s.rotation, s.velocity,
                                              s.turnVelocity, s.vehicleHealth, true);
    }

    // Desktop CNetAPI::ReadVehiclePuresync (CNetAPI.cpp:1515-1545): towed trailer chain poses.
    for (const auto& trailer : s.trailers) {
        if (trailer.id == 0 || trailer.id == 0xFFFFFFFFu) continue;
        const float tPos[3] = {trailer.position.x, trailer.position.y, trailer.position.z};
        const float tRot[3] = {trailer.rotation.x, trailer.rotation.y, trailer.rotation.z};
        ServerWorld::NoteVehiclePose(trailer.id, true, tPos, true, tRot, false, 0.f);
        WorldRPG::Game::NoteRemoteVehicleSync(trailer.id, 0, trailer.position, trailer.rotation, s.velocity,
                                              s.turnVelocity, 0.f, false);
    }

    DIAG("occupied veh id=%u by player=%u pos=%.1f %.1f %.1f rot=%.1f,%.1f,%.1f hp=%.1f model=%d trailers=%u",
         vehicleId, playerId, s.position.x, s.position.y, s.position.z, s.rotation.x, s.rotation.y, s.rotation.z,
         s.vehicleHealth, s.remoteModel, static_cast<unsigned>(s.trailers.size()));
}

} // namespace WorldRPG::RemoteVehicle
