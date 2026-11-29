#pragma once

#include <cstdint>
#include <utility>
#include <vector>

struct lua_State;

namespace WorldRPG::Models {

// CCoronasSA.cpp:250-258 and 907-957. Capacity is MAX_DISTANT_LIGHT_CORONAS.
constexpr float kDistantLightDistance = 2000.f;
constexpr std::uint32_t kDistantLightCapacity = 25000;
constexpr float kDistantLightMin = 300.f;
constexpr float kDistantLightMax = 5000.f;

struct DistantLights {
    bool enabled = false;
    float distance = kDistantLightDistance;
    bool automatic = true;
};

const DistantLights& GetDistantLights();
bool SetDistantLightDistance(float distance);
void SetDistantLightsEnabled(bool enabled);
void SetDistantLightsAutomatic(bool enabled);

// CMultiplayer.h:226-237 and Common.h:34-36.
constexpr std::uint32_t kVisibleEntityCapacity = 8192;
constexpr std::uint32_t kVisibleLodCapacity = 8192;
constexpr std::uint32_t kStreamingObjectCapacity = 30000;

struct RendererStats {
    std::uint32_t visibleEntities = 0;
    std::uint32_t visibleEntityHighWater = 0;
    std::uint32_t visibleLods = 0;
    std::uint32_t visibleLodHighWater = 0;
    std::uint32_t streamingRwObjects = 0;
    std::uint32_t streamingRwObjectHighWater = 0;
};

RendererStats GetRendererStats();
void ResetRendererStats();

}  // namespace WorldRPG::Models

namespace WorldRPG::Script {
void BindEngineRendererLua(lua_State* L);
// Extended radar tile registry lifecycle (desktop CRadarSA.cpp:628-696).
void RemoveRadarMapTilesForSource(uint32_t txdId);
void RemoveRadarMapTilesForOwner(uint32_t ownerGeneration);
void ResetRadarMapTiles();
uint32_t GetRadarMapRevision();
// EXTENDED_RADAR.md:92-98 — square F11 world bounds unioning stock SA [-3000, 3000]
// with all registered extended tiles, plus the registered (col, row) coordinates.
void CopyRadarMapSnapshotInfo(float& minX, float& maxX, float& minY, float& maxY,
                              std::vector<std::pair<int, int>>& outTiles);
}
