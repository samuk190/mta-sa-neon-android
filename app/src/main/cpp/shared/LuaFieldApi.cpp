// Element fields, world settings, and the getters that match them.
// Desktop: CLuaElementDefs.cpp Get/Set interior 850, 2069; dimension 1012, 2121;
//   alpha 1311, 2369; model 1402; rotation 497; frozen 1562; health 2394.
//   CStaticFunctionDefinitions.cpp interior 542 and 1298, dimension 1319,
//   alpha 692 and 1446, model 758, frozen 928, health 1487.
//   CLuaWorldDefs.cpp weather 1193, gravity 1238 and 1645, game speed 1251 and 1668,
//   minute duration 1264 and 1691, far clip 2333-2395, fog 2523-2556.
//   CStaticFunctionDefinitions.cpp 6800-6839 and 7113-7146.
// Engine writes that are not hooked stay as DIAG. The value is still stored.

#include "LuaFieldApi.h"
#include "CorePackets.h"
#include "LuaWorldObjectApi.h"
#include "LuaElementTree.h"
#include "LuaSpatialApi.h"
#include "LuaApiExtra.h"
#include "LuaVMStub.h"
#include "ServerWorld.h"
#include "WorldNativeBridge.h"
#include "../gtasa/GameEngine.h"

namespace WorldRPG::JniBridge {
void PostGameLine(int kind, const char* text);
}

extern "C" {
#include "lua.h"
#include "lauxlib.h"
}

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace WorldRPG::Script {
namespace {

uint64_t AreaGeneration(uint32_t id) {
    const auto generation=ServerWorld::ElementGeneration(id);
    return !generation&&Game::ScriptPedAlive(id)?id:generation;
}
struct Fields {
    uint64_t areaGeneration=0;
    bool alphaSet = false;
    unsigned char alpha = 255;
    bool interiorSet = false;
    unsigned char interior = 0;
    bool dimensionSet = false;
    unsigned short dimension = 0;
    bool frozenSet = false;
    bool frozen = false;
    bool healthSet = false;
    float health = 100.f;
    bool collisionsSet = false;
    bool collisions = true;
    bool doubleSided = false;
    // Desktop CLuaElementDefs::IsElementStreamable: true unless the element holds a stream reference.
    bool streamable = true;
    bool lightingSet = false;
    float lighting = 0.f;
};

std::unordered_map<uint32_t, Fields> g_fields;
float g_gravity = 0.008f;
float g_gameSpeed = 1.f;
unsigned g_minuteMs = 1000;
bool g_farSet = false;
float g_far = 800.f;
bool g_fogSet = false;
float g_fog = 150.f;
int g_weather = 0;
bool g_weatherSet = false;
bool g_diagAlpha = false;
bool g_diagInterior = false;
bool g_diagDimension = false;
bool g_diagGravity = false;
bool g_diagSpeed = false;
bool g_diagMinute = false;
bool g_diagFar = false;
bool g_diagFog = false;
bool g_diagCollision = false;
bool g_nearSet = false;
float g_near = 0.3f;
bool g_clouds = true;
bool g_showNametags = true;
bool g_showRadar = true;
bool g_birds = true;
float g_rain = 0.f;
int g_blur = 36;
int g_moon = 3;
float g_sunSize = 1.f;
bool g_sunColorSet = false;
int g_sunR = 0, g_sunG = 0, g_sunB = 0, g_sunA = 255;
bool g_skySet = false;
int g_sky[8] = {0, 0, 0, 0, 0, 0, 0, 0};
bool g_windSet = false;
float g_windX = 0.f, g_windY = 0.f, g_windZ = 0.f;
float g_wave = 0.f;
int g_fps = 0;
bool g_diagWorld = false;
float g_jetpack = 100.f;
float g_aircraft = 800.f;
bool g_occlusions = true;
bool g_interiorSounds = true;
bool g_furniture[5] = {true, true, true, true, true};
int g_grain = 0;
float g_grainMul = 1.f;
int g_water[4] = {0, 0, 0, 200};
bool g_waterSet = false;
float g_pedsLod = 500.f;
float g_vehiclesLod = 500.f;
float g_trainsLod = 500.f;
int g_cursorAlpha = 255;
struct WorldProp { const char* name; bool enabled; };
WorldProp g_worldProps[] = {
    {"hovercars", false}, {"aircars", false}, {"extrabunny", false}, {"extrajump", false}, {"randomfoliage", true},
    {"snipermoon", false}, {"extraairresistance", true}, {"underworldwarp", true}, {"vehiclesunglare", false},
    {"coronaztest", true}, {"watercreatures", true}, {"burnflippedcars", true}, {"fireballdestruct", true},
    {"roadsignstext", true}, {"extendedwatercannons", true}, {"tunnelweatherblend", true}, {"ignorefirestate", false},
    {"flyingcomponents", true}, {"vehicleburnexplosions", true},     {"vehicle_engine_autostart", true},
};
bool g_timeFrozen = false;
float g_aircraftVelocity = 200.f;
int g_traffic = 0;
bool g_trafficLocked = false;
int g_corona = 0;
bool g_dynamicShadows = true;
bool g_volumetric = false;
bool g_waterLast = false;
bool g_targetMarker = true;
bool g_blendSet = false;
int g_weatherBlend = 0;
int g_heat[8] = {0, 0, 12, 18, 75, 80, 80, 85};
bool g_heatInside = false;
int g_filter[8] = {};
bool g_garage[50] = {};
bool g_glitches[12] = {};
bool g_jetpackWeapons[47] = {
    false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false,
    false, false, true,  false, false, false, false, false, true,  false,
    false, false, true,  false, false, false, false, false, false, false,
    false, false, false, false, false, false, false,
};
struct PropValue { bool color = false; float v[3] = {}; };
std::unordered_map<std::string, PropValue> g_props;

void Diag(bool& once, const char* message) {
    if (once) return;
    once = true;
    LUA_LOGI("%s", message);
}

bool Number(lua_State* L, int index, float& out) {
    if (!lua_isnumber(L, index)) return false;
    out = static_cast<float>(lua_tonumber(L, index));
    return std::isfinite(out);
}

enum class Kind { None, Player, Ped, Vehicle, Marker, Object, Weapon, Building };

Kind KindOf(uint32_t id) {
    if (id == 0) return Kind::None;
    int model = 0;
    float heading = 0.f;
    bool frozen = false;
    if (Game::CopyScriptPedFacts(id, model, heading, frozen)) return Kind::Ped;
    if (id == ServerWorld::LocalPlayer()) return Kind::Player;
    ServerWorld::ActorSpawn visual;
    if (!ServerWorld::CopyVisual(id, visual)) {
        const std::string type = ClientElementTypeName(id);
        if (type == "weapon") return Kind::Weapon;
        if (type == "building") return Kind::Building;
        if (type == "marker") return Kind::Marker;
        return (type == "object" || IsWorldObject(id)) ? Kind::Object : Kind::None;
    }
    if (visual.kind == 1) return Kind::Player;
    if (visual.kind == 2) return Kind::Vehicle;
    if (visual.kind == 14) return Kind::Ped;
    if (visual.kind == 4) return Kind::Marker;
    if (visual.kind == 3) return Kind::Object;
    if (visual.kind == 18) return Kind::Weapon;
    if (visual.kind == 23) return Kind::Building;
    return Kind::None;
}

bool BodyKind(Kind kind) { return kind == Kind::Player || kind == Kind::Ped || kind == Kind::Vehicle; }

float Wrap360(float degrees) {
    degrees = std::fmod(degrees, 360.f);
    if (degrees < 0.f) degrees += 360.f;
    return degrees;
}

// Vehicle roll and pitch are degrees on the spawn record (ServerWorld.h ActorSpawn).
void VehicleTilt(uint32_t id, float& rx, float& ry) {
    rx = 0.f;
    ry = 0.f;
    ServerWorld::ActorSpawn visual;
    if (ServerWorld::CopyVisual(id, visual) && visual.kind == 2) {
        rx = visual.rotX;
        ry = visual.rotY;
    }
}

bool HeadingOf(uint32_t id, float& degrees) {
    int model = 0;
    float radians = 0.f;
    bool frozen = false;
    if (Game::CopyScriptPedFacts(id, model, radians, frozen)) {
        degrees = Wrap360(radians * (180.f / 3.14159265f));
        return true;
    }
    if (id == ServerWorld::LocalPlayer()) {
        float x = 0, y = 0, z = 0;
        Game::CopyPose(x, y, z, radians);
        degrees = Wrap360(radians * (180.f / 3.14159265f));
        return true;
    }
    float vx = 0, vy = 0, vz = 0;
    if (Game::CopyRemotePedMotion(id, radians, vx, vy, vz)) {
        degrees = Wrap360(radians * (180.f / 3.14159265f));
        return true;
    }
    ServerWorld::ActorSpawn visual;
    if (!ServerWorld::CopyVisual(id, visual)) return false;
    if (visual.kind != 1 && visual.kind != 2 && visual.kind != 14) return false;
    degrees = Wrap360(visual.heading * (180.f / 3.14159265f));
    return true;
}

int l_getElementModel(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    const Kind kind = KindOf(id);
    if (!BodyKind(kind) && kind != Kind::Marker && kind != Kind::Object && kind != Kind::Weapon &&
        kind != Kind::Building) {
        lua_pushboolean(L, 0);
        return 1;
    }
    if (const int objModel = ObjectModelOf(id); objModel >= 0) {
        lua_pushinteger(L, objModel);
        return 1;
    }
    int model = 0;
    float heading = 0.f;
    bool frozen = false;
    if (Game::CopyScriptPedFacts(id, model, heading, frozen)) {
        lua_pushinteger(L, model);
        return 1;
    }
    const int stored = ServerWorld::ModelOf(id);
    lua_pushinteger(L, stored >= 0 ? stored : 0);
    return 1;
}

// Desktop Shared/mods/deathmatch/logic/Utils.cpp:1012-1110 (ConvertEulerRotationOrder).
void ConvertEulerZXYToOrder(const char* order, float& rx, float& ry, float& rz) {
    if (!order || std::strcmp(order, "default") == 0 || std::strcmp(order, "ZXY") == 0) return;
    constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
    constexpr float kRadToDeg = 180.f / 3.14159265358979323846f;
    const float cx = std::cos(rx * kDegToRad), sx = std::sin(rx * kDegToRad);
    const float cy = std::cos(ry * kDegToRad), sy = std::sin(ry * kDegToRad);
    const float cz = std::cos(rz * kDegToRad), sz = std::sin(rz * kDegToRad);
    const float zyxX = std::atan2(sx, cx * cy) * kRadToDeg;
    const float zyxY = std::asin(std::clamp(cx * sy, -1.f, 1.f)) * kRadToDeg;
    const float zyxZ = std::atan2(cy * sz + sx * sy * cz, cy * cz - sx * sy * sz) * kRadToDeg;
    auto wrapDeg = [](float d) {
        d = std::fmod(d, 360.f);
        return d < 0.f ? d + 360.f : d;
    };
    if (std::strcmp(order, "ZYX") == 0) {
        rx = wrapDeg(zyxX);
        ry = wrapDeg(zyxY);
        rz = wrapDeg(zyxZ);
    } else if (std::strcmp(order, "-ZYX") == 0) {
        rx = wrapDeg(-zyxX);
        ry = wrapDeg(-zyxY);
        rz = wrapDeg(-zyxZ);
    }
}

// Resolves an unattached root element's world position and Euler ZXY rotation in degrees
// for ServerWorld::ResolveAttachedTransform (which expects degrees in rotDeg).
bool CopyAttachedRootTransform(uint32_t rootId, float pos[3], float rotDeg[3]) {
    constexpr float kRadToDeg = 57.29577951308232f;
    pos[0] = pos[1] = pos[2] = 0.f;
    rotDeg[0] = rotDeg[1] = rotDeg[2] = 0.f;
    Game::LocalCarState c;
    if (Game::CopyLocalCar(c) && c.vehicleId == rootId) {
        pos[0] = c.x; pos[1] = c.y; pos[2] = c.z;
        rotDeg[0] = c.rotX; rotDeg[1] = c.rotY; rotDeg[2] = c.rotZ;
        return true;
    }
    Game::HostedCar t;
    if (Game::CopyTrafficVehicleState(rootId, t)) {
        pos[0] = t.x; pos[1] = t.y; pos[2] = t.z;
        rotDeg[0] = t.rotX; rotDeg[1] = t.rotY; rotDeg[2] = t.rotZ;
        return true;
    }
    float objPos[3] = {}, objRotRad[3] = {}, objScale[3] = {};
    bool moving = false;
    if (CopyObjectState(rootId, objPos, objRotRad, objScale, moving)) {
        pos[0] = objPos[0]; pos[1] = objPos[1]; pos[2] = objPos[2];
        rotDeg[0] = objRotRad[0] * kRadToDeg;
        rotDeg[1] = objRotRad[1] * kRadToDeg;
        rotDeg[2] = objRotRad[2] * kRadToDeg;
        return true;
    }
    if (rootId == ServerWorld::LocalPlayer()) {
        float hRad = 0.f;
        Game::CopyPose(pos[0], pos[1], pos[2], hRad);
        rotDeg[2] = Wrap360(hRad * kRadToDeg);
        return true;
    }
    auto overlayRemotePose = [&](uint32_t id) {
        float rx = 0.f, ry = 0.f, rz = 0.f;
        if (Game::CopyRemotePose(id, rx, ry, rz)) {
            pos[0] = rx; pos[1] = ry; pos[2] = rz;
        }
    };
    ServerWorld::ActorSpawn vis;
    if (ServerWorld::CopyVisual(rootId, vis)) {
        pos[0] = vis.x; pos[1] = vis.y; pos[2] = vis.z;
        overlayRemotePose(rootId);
        float hDeg = 0.f;
        if (HeadingOf(rootId, hDeg)) {
            VehicleTilt(rootId, rotDeg[0], rotDeg[1]);
            rotDeg[2] = hDeg;
        } else if (vis.kind == 2) {
            rotDeg[0] = vis.rotX;
            rotDeg[1] = vis.rotY;
            rotDeg[2] = Wrap360(vis.heading * kRadToDeg);
        } else {
            rotDeg[0] = vis.rotX * kRadToDeg;
            rotDeg[1] = vis.rotY * kRadToDeg;
            rotDeg[2] = Wrap360(vis.heading * kRadToDeg);
        }
        return true;
    }
    float zHeading = 0.f;
    if (HeadingOf(rootId, zHeading)) {
        rotDeg[2] = zHeading;
        VehicleTilt(rootId, rotDeg[0], rotDeg[1]);
        ServerWorld::ElementPose(rootId, pos[0], pos[1], pos[2]);
        overlayRemotePose(rootId);
        return true;
    }
    if (ServerWorld::ElementPose(rootId, pos[0], pos[1], pos[2])) {
        overlayRemotePose(rootId);
        return true;
    }
    return false;
}

int l_getElementRotation(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    const char* order = "default";
    if (lua_type(L, 2) == LUA_TSTRING) {
        order = lua_tostring(L, 2);
        if (std::strcmp(order, "default") != 0 && std::strcmp(order, "ZXY") != 0 &&
            std::strcmp(order, "ZYX") != 0 && std::strcmp(order, "-ZYX") != 0) {
            lua_pushboolean(L, 0);
            return 1;
        }
    } else if (!lua_isnoneornil(L, 2)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    auto pushRot = [&](float rx, float ry, float rz) {
        ConvertEulerZXYToOrder(order, rx, ry, rz);
        lua_pushnumber(L, rx);
        lua_pushnumber(L, ry);
        lua_pushnumber(L, rz);
        return 3;
    };
    float attPos[3] = {}, attRot[3] = {};
    if (id != 0 && ServerWorld::ResolveAttachedTransform(id, CopyAttachedRootTransform, attPos, attRot)) {
        return pushRot(attRot[0], attRot[1], attRot[2]);
    }
    Game::LocalCarState car;
    if (Game::CopyLocalCar(car) && car.vehicleId == id) {
        return pushRot(car.rotX, car.rotY, car.rotZ);
    }
    Game::HostedCar traffic;
    if (Game::CopyTrafficVehicleState(id, traffic)) {
        return pushRot(traffic.rotX, traffic.rotY, traffic.rotZ);
    }
    float objPos[3] = {}, objRotRad[3] = {}, objScale[3] = {};
    bool objMoving = false;
    if (CopyObjectState(id, objPos, objRotRad, objScale, objMoving)) {
        constexpr float kRadToDeg = 57.29577951308232f;
        return pushRot(objRotRad[0] * kRadToDeg, objRotRad[1] * kRadToDeg, objRotRad[2] * kRadToDeg);
    }
    float z = 0.f;
    if (!HeadingOf(id, z)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    float rx = 0.f, ry = 0.f;
    VehicleTilt(id, rx, ry);
    return pushRot(rx, ry, z);
}

int l_getElementMatrix(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    float stored[4][3];
    if (CopyScriptMatrix(id, stored)) {
        // Same table shape as the heading path below. Desktop writes 1 in the
        // first three rows' W when the legacy flag is left at its default
        // (CLuaElementDefs.cpp 360-374). This getter already writes 0 there.
        const float rows[4][4] = {
            {stored[0][0], stored[0][1], stored[0][2], 0.f},
            {stored[1][0], stored[1][1], stored[1][2], 0.f},
            {stored[2][0], stored[2][1], stored[2][2], 0.f},
            {stored[3][0], stored[3][1], stored[3][2], 1.f},
        };
        lua_newtable(L);
        for (int row = 0; row < 4; ++row) {
            lua_pushinteger(L, row + 1);
            lua_newtable(L);
            for (int col = 0; col < 4; ++col) {
                lua_pushinteger(L, col + 1);
                lua_pushnumber(L, rows[row][col]);
                lua_settable(L, -3);
            }
            lua_settable(L, -3);
        }
        return 1;
    }
    float x = 0.f, y = 0.f, z = 0.f;
    float rx = 0.f, ry = 0.f, degrees = 0.f;
    bool havePose = false;
    float attPos[3] = {}, attRot[3] = {};
    if (id != 0 && ServerWorld::ResolveAttachedTransform(id, CopyAttachedRootTransform, attPos, attRot)) {
        x = attPos[0]; y = attPos[1]; z = attPos[2];
        rx = attRot[0]; ry = attRot[1]; degrees = attRot[2];
        havePose = true;
    }
    if (!havePose) {
        float objPos[3] = {}, objRotRad[3] = {}, objScale[3] = {};
        bool moving = false;
        if (CopyObjectState(id, objPos, objRotRad, objScale, moving)) {
            constexpr float kRadToDeg = 57.29577951308232f;
            x = objPos[0]; y = objPos[1]; z = objPos[2];
            rx = objRotRad[0] * kRadToDeg;
            ry = objRotRad[1] * kRadToDeg;
            degrees = objRotRad[2] * kRadToDeg;
            havePose = true;
        }
    }
    if (!havePose) {
        if (!HeadingOf(id, degrees)) {
            lua_pushboolean(L, 0);
            return 1;
        }
        float poseHeading = 0.f;
        if (id == ServerWorld::LocalPlayer()) Game::CopyPose(x, y, z, poseHeading);
        else ServerWorld::ElementPose(id, x, y, z);
        (void)poseHeading;
        VehicleTilt(id, rx, ry);
    }
    // CMatrix::SetRotation (Shared/sdk/CMatrix.h 253-278). Angles are radians, and X/Y are negated.
    const float toRad = 3.14159265f / 180.f;
    const float fCosX = std::cos(-rx * toRad);
    const float fCosY = std::cos(-ry * toRad);
    const float fCosZ = std::cos(degrees * toRad);
    const float fSinX = std::sin(-rx * toRad);
    const float fSinY = std::sin(-ry * toRad);
    const float fSinZ = std::sin(degrees * toRad);
    const float rows[4][4] = {
        {fCosY * fCosZ, fCosY * fSinZ, fSinY, 0.f},
        {fSinX * fSinY * fCosZ - fCosX * fSinZ, fSinX * fSinY * fSinZ + fCosX * fCosZ, -fSinX * fCosY, 0.f},
        {-(fCosX * fSinY * fCosZ + fSinX * fSinZ), fCosZ * fSinX - fCosX * fSinY * fSinZ, fCosX * fCosY, 0.f},
        {x, y, z, 1.f},
    };
    lua_newtable(L);
    for (int row = 0; row < 4; ++row) {
        lua_pushinteger(L, row + 1);
        lua_newtable(L);
        for (int col = 0; col < 4; ++col) {
            lua_pushinteger(L, col + 1);
            lua_pushnumber(L, rows[row][col]);
            lua_settable(L, -3);
        }
        lua_settable(L, -3);
    }
    return 1;
}

int l_getElementAlpha(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    const Kind kind = KindOf(id);
    if (!BodyKind(kind) && kind != Kind::Marker && kind != Kind::Object && kind != Kind::Weapon) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const auto found = g_fields.find(id);
    lua_pushinteger(L, found != g_fields.end() && found->second.alphaSet ? found->second.alpha : 255);
    return 1;
}

int l_setElementAlpha(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    float value = 0.f;
    const Kind kind = KindOf(id);
    if ((!BodyKind(kind) && kind != Kind::Marker && kind != Kind::Object && kind != Kind::Weapon) ||
        !Number(L, 2, value) || value < 0.f || value > 255.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_fields[id].alphaSet = true;
    g_fields[id].alpha = static_cast<unsigned char>(value);
    const bool nativeApplied =
        (kind == Kind::Player || kind == Kind::Ped || kind == Kind::Vehicle || kind == Kind::Object ||
         kind == Kind::Weapon) &&
        WorldNative::SetEntityAlpha(id, static_cast<uint8_t>(value));
    if (kind == Kind::Player || kind == Kind::Ped || kind == Kind::Vehicle)
        Game::RpcSetAlpha(id, static_cast<uint8_t>(value));
    else if (!nativeApplied)
        Diag(g_diagAlpha, "DIAG setElementAlpha: the marker alpha is stored");
    lua_pushboolean(L, 1);
    return 1;
}

int l_getElementInterior(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    if (id == 0) {
        lua_pushboolean(L, 0);
        return 1;
    }
    Spatial::Element shape;
    if(CopySpatialShape(id,shape)) { lua_pushinteger(L,shape.interior); return 1; }
    const auto found = g_fields.find(id);
    if (found != g_fields.end() && found->second.areaGeneration==AreaGeneration(id) && found->second.interiorSet) {
        lua_pushinteger(L, found->second.interior);
        return 1;
    }
    ServerWorld::ActorSpawn visual;
    if (ServerWorld::CopyVisual(id, visual) || id == ServerWorld::LocalPlayer() || KindOf(id) != Kind::None) {
        lua_pushinteger(L, ServerWorld::InteriorOf(id));
        return 1;
    }
    lua_pushboolean(L, 0);
    return 1;
}

uint8_t CurrentInteriorOf(uint32_t id) {
    Spatial::Element shape;
    if (CopySpatialShape(id, shape)) return static_cast<uint8_t>(shape.interior);
    const auto found = g_fields.find(id);
    if (found != g_fields.end() && found->second.areaGeneration == AreaGeneration(id) && found->second.interiorSet) {
        return found->second.interior;
    }
    return ServerWorld::InteriorOf(id);
}

uint16_t CurrentDimensionOf(uint32_t id) {
    Spatial::Element shape;
    if (CopySpatialShape(id, shape)) return static_cast<uint16_t>(shape.dimension);
    uint8_t interior = 0;
    uint16_t dimension = 0;
    ServerWorld::ActorSpawn visual;
    if (ServerWorld::CopyVisual(id, visual) || id == ServerWorld::LocalPlayer()) dimension = ServerWorld::DimensionOf(id);
    ApplySpatialArea(id, AreaGeneration(id), interior, dimension);
    return dimension;
}

int l_setElementInterior(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    float value = 0.f;
    if (id == 0 || !Number(L, 2, value) || value < 0.f || value > 255.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const uint8_t oldInterior = CurrentInteriorOf(id);
    const uint8_t newInterior = static_cast<uint8_t>(value);
    auto notifyInterior = [&]() {
        if (oldInterior != newInterior) {
            lua_pushinteger(L, oldInterior);
            lua_pushinteger(L, newInterior);
            ActiveVmFireElementEvent(L, "onClientElementInteriorChange", id, 2);
        }
    };
    if (SpatialSetArea(id, static_cast<unsigned>(value), false)) {
        notifyInterior();
        lua_pushboolean(L, 1);
        return 1;
    }
    if (ServerWorld::ElementGeneration(id)) {
        ServerWorld::NoteElementInterior(id, newInterior);
        g_fields[id].interiorSet = false;
        Game::RpcSetInterior(id, newInterior);
        if (id == ServerWorld::LocalPlayer()) {
            WorldNative::SetCurrentArea(newInterior);
        }
        notifyInterior();
        lua_pushboolean(L, 1);
        return 1;
    }
    auto& area = g_fields[id];
    const auto generation = AreaGeneration(id);
    if (area.areaGeneration != generation) { area.interiorSet = false; area.dimensionSet = false; area.areaGeneration = generation; }
    g_fields[id].interiorSet = true;
    g_fields[id].interior = newInterior;
    Game::RpcSetInterior(id, newInterior);
    if (id == ServerWorld::LocalPlayer()) {
        WorldNative::SetCurrentArea(newInterior);
    }
    notifyInterior();
    lua_pushboolean(L, 1);
    return 1;
}

int l_getElementDimension(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    if (!id) { lua_pushboolean(L, 0); return 1; }
    lua_pushinteger(L, CurrentDimensionOf(id));
    return 1;
}

int l_setElementDimension(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    float value = 0.f;
    if (id == 0 || !Number(L, 2, value)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    // CLuaElementDefs::SetElementDimension: -1 is objects only. Range is 0..65535.
    if (value == -1.f || value < 0.f || value > 65535.f) {
        LUA_LOGE("setElementDimension: invalid dimension range");
        lua_pushboolean(L, 0);
        return 1;
    }
    const uint16_t oldDimension = CurrentDimensionOf(id);
    const uint16_t newDimension = static_cast<uint16_t>(value);
    auto notifyDimension = [&]() {
        if (oldDimension != newDimension) {
            lua_pushinteger(L, oldDimension);
            lua_pushinteger(L, newDimension);
            ActiveVmFireElementEvent(L, "onClientElementDimensionChange", id, 2);
            const uint32_t local = ServerWorld::LocalPlayer();
            if (local != 0 && id != local) {
                const uint16_t localDim = CurrentDimensionOf(local);
                const bool wasIn = (oldDimension == localDim);
                const bool nowIn = (newDimension == localDim);
                if (wasIn != nowIn) ActiveVmFireElementStream(id, nowIn);
            }
        }
    };
    if (SpatialSetArea(id, static_cast<unsigned>(value), true)) {
        notifyDimension();
        lua_pushboolean(L, 1);
        return 1;
    }
    if (ServerWorld::ElementGeneration(id)) {
        ServerWorld::NoteElementDimension(id, newDimension);
        g_fields[id].dimensionSet = false;
        Diag(g_diagDimension, "DIAG setElementDimension: client dimension updated; native vehicle streaming by dimension remains unported");
        notifyDimension();
        lua_pushboolean(L, 1);
        return 1;
    }
    auto& area = g_fields[id];
    const auto generation = AreaGeneration(id);
    if (area.areaGeneration != generation) { area.interiorSet = false; area.dimensionSet = false; area.areaGeneration = generation; }
    g_fields[id].dimensionSet = true;
    g_fields[id].dimension = newDimension;
    Diag(g_diagDimension, "DIAG setElementDimension: dimension is stored; streamer distance is not hooked");
    notifyDimension();
    lua_pushboolean(L, 1);
    return 1;
}

int l_isElementFrozen(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    const Kind kind = KindOf(id);
    if (!BodyKind(kind) && kind != Kind::Object) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const auto found = g_fields.find(id);
    if (found != g_fields.end() && found->second.frozenSet) {
        lua_pushboolean(L, found->second.frozen ? 1 : 0);
        return 1;
    }
    if (kind == Kind::Object) {
        lua_pushboolean(L, ObjectFrozenOf(id) ? 1 : 0);
        return 1;
    }
    if (kind == Kind::Vehicle) {
        lua_pushboolean(L, VehicleBodyFrozen(id) ? 1 : 0);
        return 1;
    }
    int model = 0;
    float heading = 0.f;
    bool frozen = false;
    if (Game::CopyScriptPedFacts(id, model, heading, frozen)) {
        lua_pushboolean(L, frozen ? 1 : 0);
        return 1;
    }
    lua_pushboolean(L, 0);
    return 1;
}

int l_setElementHealth(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    float health = 0.f;
    const Kind kind = KindOf(id);
    if ((!BodyKind(kind) && kind != Kind::Object) || !Number(L, 2, health)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    if (kind == Kind::Player || kind == Kind::Ped) {
        if (health < 0.f) health = 0.f;
        if (health > 200.f) health = 200.f;
    }
    g_fields[id].healthSet = true;
    g_fields[id].health = health;
    if (id == ServerWorld::LocalPlayer()) Game::NoteLocalHealth(health);
    else if (kind == Kind::Vehicle) {
        ServerWorld::NoteVehiclePose(id, false, nullptr, false, nullptr, true, health);
        Game::RpcSetVehicleHealth(id, health);
    } else if (kind == Kind::Ped || kind == Kind::Player) {
        ServerWorld::NoteElementHealth(id, health);
        Game::RpcSetHealth(id, health);
    } else if (kind == Kind::Object) {
        ServerWorld::NoteElementHealth(id, health);
    }
    lua_pushboolean(L, 1);
    return 1;
}

int l_getElementHealth(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    const Kind kind = KindOf(id);
    if (!BodyKind(kind) && kind != Kind::Object) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const auto found = g_fields.find(id);
    if (id == ServerWorld::LocalPlayer()) {
        float x = 0, y = 0, z = 0, heading = 0, vx = 0, vy = 0, vz = 0, health = 100.f;
        Game::CopyBody(x, y, z, heading, vx, vy, vz, health);
        lua_pushnumber(L, health);
        return 1;
    }
    Game::LocalCarState car;
    if (kind == Kind::Vehicle && Game::CopyLocalCar(car) && car.vehicleId == id) {
        lua_pushnumber(L, car.health);
        return 1;
    }
    ServerWorld::ActorSpawn visual;
    if (ServerWorld::CopyVisual(id, visual) && visual.health >= 0.f) {
        lua_pushnumber(L, visual.health);
        return 1;
    }
    if (found != g_fields.end() && found->second.healthSet) {
        lua_pushnumber(L, found->second.health);
        return 1;
    }
    lua_pushnumber(L, (kind == Kind::Vehicle || kind == Kind::Object) ? 1000 : 100);
    return 1;
}

int l_getWeather(lua_State* L) {
    int weather = 0;
    if (!Game::CopyScriptWeather(weather)) weather = g_weatherSet ? g_weather : 0;
    lua_pushnumber(L, weather);
    lua_pushnil(L);
    if (g_blendSet) {
        lua_pop(L, 1);
        lua_pushinteger(L, g_weatherBlend);
    }
    return 2;
}

int l_setWeather(lua_State* L) {
    float weather = 0.f;
    if (!Number(L, 1, weather) || weather < 0.f || weather > 255.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_weather = static_cast<int>(weather);
    g_weatherSet = true;
    g_blendSet = false;
    Game::NoteScriptWeather(g_weather);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getGravity(lua_State* L) {
    lua_pushnumber(L, g_gravity);
    return 1;
}

int l_setGravity(lua_State* L) {
    float gravity = 0.f;
    if (!Number(L, 1, gravity) || gravity < -1.f || gravity > 1.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_gravity = gravity;
    Diag(g_diagGravity, "DIAG setGravity: CGame::SetGravity is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return 1;
}

int l_getGameSpeed(lua_State* L) {
    lua_pushnumber(L, g_gameSpeed);
    return 1;
}

int l_setGameSpeed(lua_State* L) {
    float speed = 0.f;
    if (!Number(L, 1, speed) || speed < 0.f || speed > 10.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_gameSpeed = speed;
    if (!WorldNative::SetGameSpeed(speed)) {
        Diag(g_diagSpeed, "DIAG setGameSpeed: CTimer::ms_fTimeScale hook unavailable; the value is stored");
    }
    lua_pushboolean(L, 1);
    return 1;
}

int l_getMinuteDuration(lua_State* L) {
    lua_pushinteger(L, g_minuteMs);
    return 1;
}

int l_setMinuteDuration(lua_State* L) {
    float ms = 0.f;
    if (!Number(L, 1, ms) || ms <= 0.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_minuteMs = static_cast<unsigned>(ms);
    if (!WorldNative::SetMinuteDuration(g_minuteMs)) {
        Diag(g_diagMinute, "DIAG setMinuteDuration: CClock::ms_nMillisecondsPerGameMinute hook unavailable; the value is stored");
    }
    lua_pushboolean(L, 1);
    return 1;
}

int l_getFarClipDistance(lua_State* L) {
    lua_pushnumber(L, g_far);
    return 1;
}

int l_setFarClipDistance(lua_State* L) {
    float distance = 0.f;
    if (!Number(L, 1, distance)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_far = distance;
    g_farSet = true;
    if (!WorldNative::SetFarClipDistance(distance, false)) {
        Diag(g_diagFar, "DIAG setFarClipDistance: CTimeCycle::m_fFarClip hook unavailable; the value is stored");
    }
    lua_pushboolean(L, 1);
    return 1;
}

int l_resetFarClipDistance(lua_State* L) {
    (void)L;
    g_far = 800.f;
    g_farSet = false;
    WorldNative::SetFarClipDistance(800.f, true);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getFogDistance(lua_State* L) {
    lua_pushnumber(L, g_fog);
    return 1;
}

int l_setFogDistance(lua_State* L) {
    float distance = 0.f;
    if (!Number(L, 1, distance)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_fog = distance;
    g_fogSet = true;
    if (!WorldNative::SetFogDistance(distance, false)) {
        Diag(g_diagFog, "DIAG setFogDistance: CTimeCycle::m_fFogStart hook unavailable; the value is stored");
    }
    lua_pushboolean(L, 1);
    return 1;
}

int l_resetFogDistance(lua_State* L) {
    (void)L;
    g_fog = 150.f;
    g_fogSet = false;
    WorldNative::SetFogDistance(150.f, true);
    lua_pushboolean(L, 1);
    return 1;
}

int l_setElementCollisionsEnabled(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    if (id == 0 || lua_type(L, 2) != LUA_TBOOLEAN) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const bool enabled = lua_toboolean(L, 2) != 0;
    g_fields[id].collisionsSet = true;
    g_fields[id].collisions = enabled;
    Game::RpcSetCollisions(id, enabled);
    WorldNative::SetEntityCollisionsEnabled(id, enabled);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getElementCollisionsEnabled(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    if (id == 0 || KindOf(id) == Kind::None) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const auto found = g_fields.find(id);
    lua_pushboolean(L, found != g_fields.end() && found->second.collisionsSet ? found->second.collisions : 1);
    return 1;
}

bool WorldFlag(lua_State* L, bool& slot) {
    if (lua_type(L, 1) != LUA_TBOOLEAN) {
        lua_pushboolean(L, 0);
        return false;
    }
    slot = lua_toboolean(L, 1) != 0;
    Diag(g_diagWorld, "DIAG world visual: the CGame write is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return true;
}

int l_getNearClipDistance(lua_State* L) {
    if (!g_nearSet) return 0;
    lua_pushnumber(L, g_near);
    return 1;
}

int l_setNearClipDistance(lua_State* L) {
    float distance = 0.f;
    if (!Number(L, 1, distance) || distance <= 0.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_near = distance;
    g_nearSet = true;
    if (!WorldNative::SetNearClipDistance(distance, false)) {
        Diag(g_diagWorld, "DIAG setNearClipDistance: CCamera::SetNearClipScript is not hooked; the value is stored");
    }
    lua_pushboolean(L, 1);
    return 1;
}

int l_resetNearClipDistance(lua_State* L) {
    (void)L;
    g_near = 0.3f;
    g_nearSet = false;
    WorldNative::SetNearClipDistance(0.3f, true);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getCloudsEnabled(lua_State* L) { lua_pushboolean(L, g_clouds); return 1; }
int l_setCloudsEnabled(lua_State* L) {
    if (lua_type(L, 1) != LUA_TBOOLEAN) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_clouds = lua_toboolean(L, 1) != 0;
    WorldNative::SetCloudsEnabled(g_clouds);
    lua_pushboolean(L, 1);
    return 1;
}
int l_getBirdsEnabled(lua_State* L) { lua_pushboolean(L, g_birds); return 1; }
int l_setBirdsEnabled(lua_State* L) { return WorldFlag(L, g_birds) ? 1 : 1; }

int l_getRainLevel(lua_State* L) { lua_pushnumber(L, g_rain); return 1; }
int l_setRainLevel(lua_State* L) {
    float level = 0.f;
    if (!Number(L, 1, level) || level < 0.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_rain = level;
    WorldNative::SetRainLevel(level, true);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getBlurLevel(lua_State* L) { lua_pushinteger(L, g_blur); return 1; }
int l_setBlurLevel(lua_State* L) {
    float level = 0.f;
    if (!Number(L, 1, level) || level < 0.f || level > 255.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_blur = static_cast<int>(level);
    WorldNative::SetBlurLevel(g_blur);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getMoonSize(lua_State* L) { lua_pushinteger(L, g_moon); return 1; }
int l_setMoonSize(lua_State* L) {
    float size = 0.f;
    if (!Number(L, 1, size) || size < 0.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_moon = static_cast<int>(size);
    WorldNative::SetMoonSize(g_moon);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getSunSize(lua_State* L) { lua_pushnumber(L, g_sunSize); return 1; }
int l_setSunSize(lua_State* L) {
    float size = 0.f;
    if (!Number(L, 1, size) || size < 0.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_sunSize = size;
    WorldNative::SetSunSize(g_sunSize, false);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getSunColor(lua_State* L) {
    lua_pushinteger(L, g_sunR);
    lua_pushinteger(L, g_sunG);
    lua_pushinteger(L, g_sunB);
    lua_pushinteger(L, g_sunA);
    return 4;
}

int l_setSunColor(lua_State* L) {
    float r = 0, g = 0, b = 0, a = 255;
    if (!Number(L, 1, r) || !Number(L, 2, g) || !Number(L, 3, b) ||
        r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) {
        lua_pushboolean(L, 0);
        return 1;
    }
    if (!lua_isnoneornil(L, 4)) {
        if (!Number(L, 4, a) || a < 0 || a > 255) {
            lua_pushboolean(L, 0);
            return 1;
        }
    }
    g_sunR = static_cast<int>(r);
    g_sunG = static_cast<int>(g);
    g_sunB = static_cast<int>(b);
    g_sunA = static_cast<int>(a);
    g_sunColorSet = true;
    WorldNative::SetSunColor(g_sunR, g_sunG, g_sunB, g_sunR, g_sunG, g_sunB, false);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getSkyGradient(lua_State* L) {
    for (int value : g_sky) lua_pushinteger(L, value);
    return 8;
}

int l_setSkyGradient(lua_State* L) {
    float color[8] = {};
    const int argc = lua_gettop(L);
    const int count = (argc >= 8) ? 8 : 6;
    for (int i = 0; i < count; ++i) {
        if (!Number(L, i + 1, color[i]) || color[i] < 0.f || color[i] > 255.f) {
            lua_pushboolean(L, 0);
            return 1;
        }
    }
    for (int i = 0; i < 8; ++i) g_sky[i] = static_cast<int>(color[i]);
    g_skySet = true;
    WorldNative::SetSkyGradient(g_sky[0], g_sky[1], g_sky[2], g_sky[3], g_sky[4], g_sky[5], false);
    lua_pushboolean(L, 1);
    return 1;
}

int l_resetSkyGradient(lua_State* L) {
    (void)L;
    for (int& value : g_sky) value = 0;
    g_skySet = false;
    WorldNative::SetSkyGradient(0, 0, 0, 0, 0, 0, true);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getWindVelocity(lua_State* L) {
    lua_pushnumber(L, g_windX);
    lua_pushnumber(L, g_windY);
    lua_pushnumber(L, g_windZ);
    return 3;
}

int l_setWindVelocity(lua_State* L) {
    float x = 0, y = 0, z = 0;
    if (!Number(L, 1, x) || !Number(L, 2, y) || !Number(L, 3, z)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_windX = x;
    g_windY = y;
    g_windZ = z;
    g_windSet = true;
    WorldNative::SetWindVelocity(x, y, z, false);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getWaveHeight(lua_State* L) { lua_pushnumber(L, g_wave); return 1; }
int l_setWaveHeight(lua_State* L) {
    float height = 0.f;
    if (!Number(L, 1, height) || height < 0.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_wave = height;
    WorldNative::SetWaveHeight(g_wave);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getFPSLimit(lua_State* L) { lua_pushinteger(L, g_fps); return 1; }
int l_setFPSLimit(lua_State* L) {
    // CLuaWorldDefs::SetFPSLimit (2741-2759) stores any uint16. The limiter is not hooked.
    float limit = 0.f;
    if (!Number(L, 1, limit) || limit < 0.f || limit > 65535.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_fps = static_cast<int>(limit);
    Diag(g_diagWorld, "DIAG setFPSLimit: CFPSLimiter::SetClientEnforcedFPS is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return 1;
}

WorldProp* FindWorldProp(const char* name) {
    if (!name) return nullptr;
    for (auto& prop : g_worldProps)
        if (std::strcmp(prop.name, name) == 0) return &prop;
    return nullptr;
}

int l_isWorldSpecialPropertyEnabled(lua_State* L) {
    WorldProp* prop = FindWorldProp(lua_tostring(L, 1));
    if (!prop) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushboolean(L, prop->enabled ? 1 : 0);
    return 1;
}

int l_setWorldSpecialPropertyEnabled(lua_State* L) {
    WorldProp* prop = FindWorldProp(lua_tostring(L, 1));
    if (!prop || lua_type(L, 2) != LUA_TBOOLEAN) {
        lua_pushboolean(L, 0);
        return 1;
    }
    prop->enabled = lua_toboolean(L, 2) != 0;
    WorldNative::SetWorldSpecialProperty(prop->name, prop->enabled);
    CorePackets::SendWorldSpecialProperty(prop->name, prop->enabled);
    lua_pushboolean(L, 1);
    return 1;
}

int l_resetRainLevel(lua_State* L) {
    (void)L;
    g_rain = 0.f;
    WorldNative::SetRainLevel(0.f, true);
    lua_pushboolean(L, 1);
    return 1;
}
int l_resetMoonSize(lua_State* L) { (void)L; g_moon = 3; WorldNative::SetMoonSize(3); lua_pushboolean(L, 1); return 1; }
int l_resetSunSize(lua_State* L) { (void)L; g_sunSize = 1.f; WorldNative::SetSunSize(1.f, true); lua_pushboolean(L, 1); return 1; }
int l_resetSunColor(lua_State* L) {
    (void)L;
    g_sunR = g_sunG = g_sunB = 0;
    g_sunA = 255;
    g_sunColorSet = false;
    WorldNative::SetSunColor(0, 0, 0, 0, 0, 0, true);
    lua_pushboolean(L, 1);
    return 1;
}
int l_resetWindVelocity(lua_State* L) {
    (void)L;
    g_windX = g_windY = g_windZ = 0.f;
    g_windSet = false;
    WorldNative::SetWindVelocity(0.f, 0.f, 0.f, true);
    lua_pushboolean(L, 1);
    return 1;
}
int l_resetBlurLevel(lua_State* L) { (void)L; g_blur = 36; WorldNative::SetBlurLevel(36); lua_pushboolean(L, 1); return 1; }

int l_getJetpackMaxHeight(lua_State* L) { lua_pushnumber(L, g_jetpack); return 1; }
int l_setJetpackMaxHeight(lua_State* L) {
    float height = 0.f;
    if (!Number(L, 1, height) || height < -20.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_jetpack = height;
    Diag(g_diagWorld, "DIAG setJetpackMaxHeight: CWorld::SetJetpackMaxHeight is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return 1;
}

int l_getAircraftMaxHeight(lua_State* L) { lua_pushnumber(L, g_aircraft); return 1; }
int l_setAircraftMaxHeight(lua_State* L) {
    float height = 0.f;
    if (!Number(L, 1, height) || height < 0.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_aircraft = height;
    Diag(g_diagWorld, "DIAG setAircraftMaxHeight: CWorld::SetAircraftMaxHeight is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return 1;
}

int l_getOcclusionsEnabled(lua_State* L) { lua_pushboolean(L, g_occlusions); return 1; }
int l_setOcclusionsEnabled(lua_State* L) {
    if (lua_type(L, 1) != LUA_TBOOLEAN) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_occlusions = lua_toboolean(L, 1) != 0;
    WorldNative::SetOcclusionsEnabled(g_occlusions);
    lua_pushboolean(L, 1);
    return 1;
}
int l_getInteriorSoundsEnabled(lua_State* L) { lua_pushboolean(L, g_interiorSounds); return 1; }
int l_setInteriorSoundsEnabled(lua_State* L) { return WorldFlag(L, g_interiorSounds) ? 1 : 1; }

int l_setInteriorFurnitureEnabled(lua_State* L) {
    float room = 0.f;
    if (!Number(L, 1, room) || lua_type(L, 2) != LUA_TBOOLEAN || room < 0.f || room > 4.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_furniture[static_cast<int>(room)] = lua_toboolean(L, 2) != 0;
    Diag(g_diagWorld, "DIAG setInteriorFurnitureEnabled: the interior furniture write is not hooked; the flag is stored");
    lua_pushboolean(L, 1);
    return 1;
}
int l_getInteriorFurnitureEnabled(lua_State* L) {
    float room = 0.f;
    if (!Number(L, 1, room) || room < 0.f || room > 4.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushboolean(L, g_furniture[static_cast<int>(room)] ? 1 : 0);
    return 1;
}

int l_getGrainLevel(lua_State* L) { lua_pushinteger(L, g_grain); return 1; }
int l_setGrainLevel(lua_State* L) {
    float level = 0.f;
    if (!Number(L, 1, level) || level < 0.f || level > 255.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_grain = static_cast<int>(level);
    WorldNative::SetGrainLevel(g_grain);
    lua_pushboolean(L, 1);
    return 1;
}
int l_getGrainMultiplier(lua_State* L) { lua_pushnumber(L, g_grainMul); return 1; }
int l_setGrainMultiplier(lua_State* L) {
    float value = 0.f;
    if (!Number(L, 1, value) || value < 0.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_grainMul = value;
    const int scaledGrain = static_cast<int>(std::clamp(static_cast<float>(g_grain) * value, 0.f, 255.f));
    WorldNative::SetGrainLevel(scaledGrain);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getWaterColor(lua_State* L) {
    for (int value : g_water) lua_pushinteger(L, value);
    return 4;
}
int l_setWaterColor(lua_State* L) {
    float color[4] = {};
    for (int i = 0; i < 4; ++i) {
        if (!Number(L, i + 1, color[i]) || color[i] < 0.f || color[i] > 255.f) {
            lua_pushboolean(L, 0);
            return 1;
        }
    }
    for (int i = 0; i < 4; ++i) g_water[i] = static_cast<int>(color[i]);
    g_waterSet = true;
    WorldNative::SetWaterColor(g_water[0], g_water[1], g_water[2], g_water[3], false);
    lua_pushboolean(L, 1);
    return 1;
}
int l_resetWaterColor(lua_State* L) {
    (void)L;
    g_water[0] = g_water[1] = g_water[2] = 0;
    g_water[3] = 200;
    g_waterSet = false;
    WorldNative::SetWaterColor(0, 0, 0, 200, true);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getPedsLODDistance(lua_State* L) { lua_pushnumber(L, g_pedsLod); return 1; }
int l_setPedsLODDistance(lua_State* L) {
    float distance = 0.f;
    if (!Number(L, 1, distance)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    if (distance < 0.f) distance = 0.f;
    if (distance > 500.f) distance = 500.f;
    g_pedsLod = distance;
    Diag(g_diagWorld, "DIAG setPedsLODDistance: the ped LOD write is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return 1;
}
int l_resetPedsLODDistance(lua_State* L) { (void)L; g_pedsLod = 500.f; lua_pushboolean(L, 1); return 1; }

int l_getVehiclesLODDistance(lua_State* L) {
    lua_pushnumber(L, g_vehiclesLod);
    lua_pushnumber(L, g_trainsLod);
    return 2;
}
int l_setVehiclesLODDistance(lua_State* L) {
    float vehicles = 0.f;
    if (!Number(L, 1, vehicles)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    if (vehicles < 0.f) vehicles = 0.f;
    if (vehicles > 500.f) vehicles = 500.f;
    float trains = vehicles * 2.14f;
    if (trains > 500.f) trains = 500.f;
    if (!lua_isnoneornil(L, 2)) {
        if (!Number(L, 2, trains)) {
            lua_pushboolean(L, 0);
            return 1;
        }
        if (trains < 0.f) trains = 0.f;
        if (trains > 500.f) trains = 500.f;
    }
    g_vehiclesLod = vehicles;
    g_trainsLod = trains;
    Diag(g_diagWorld, "DIAG setVehiclesLODDistance: the vehicle LOD write is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return 1;
}
int l_resetVehiclesLODDistance(lua_State* L) {
    (void)L;
    g_vehiclesLod = 500.f;
    g_trainsLod = 500.f;
    lua_pushboolean(L, 1);
    return 1;
}

int l_getCursorAlpha(lua_State* L) { lua_pushinteger(L, g_cursorAlpha); return 1; }
int l_setCursorAlpha(lua_State* L) {
    float alpha = 0.f;
    if (!Number(L, 1, alpha) || alpha < 0.f || alpha > 255.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_cursorAlpha = static_cast<int>(alpha);
    Diag(g_diagWorld, "DIAG setCursorAlpha: the cursor paint is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return 1;
}

int l_setElementDoubleSided(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    if (id == 0 || lua_type(L, 2) != LUA_TBOOLEAN) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_fields[id].doubleSided = lua_toboolean(L, 2) != 0;
    Diag(g_diagWorld, "DIAG setElementDoubleSided: CEntity double-sided is not hooked; the flag is stored");
    lua_pushboolean(L, 1);
    return 1;
}
int l_isElementDoubleSided(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    if (id == 0 || KindOf(id) == Kind::None) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const auto found = g_fields.find(id);
    lua_pushboolean(L, found != g_fields.end() && found->second.doubleSided ? 1 : 0);
    return 1;
}
int l_setElementStreamable(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    if (id == 0 || lua_type(L, 2) != LUA_TBOOLEAN) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_fields[id].streamable = lua_toboolean(L, 2) != 0;
    Diag(g_diagWorld, "DIAG setElementStreamable: the streamer flag is stored; streaming distance is not hooked");
    lua_pushboolean(L, 1);
    return 1;
}
int l_isElementStreamable(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    if (id == 0 || KindOf(id) == Kind::None) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const auto found = g_fields.find(id);
    lua_pushboolean(L, found == g_fields.end() || found->second.streamable ? 1 : 0);
    return 1;
}
int l_setElementLighting(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    float value = 0.f;
    if (id == 0 || !Number(L, 2, value)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_fields[id].lightingSet = true;
    g_fields[id].lighting = value;
    Diag(g_diagWorld, "DIAG setElementLighting: the entity light scale is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return 1;
}
int l_getElementLighting(lua_State* L) {
    const uint32_t id = ElementIdOf(L, 1);
    const auto found = g_fields.find(id);
    if (id == 0 || found == g_fields.end() || !found->second.lightingSet) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushnumber(L, found->second.lighting);
    return 1;
}

bool ColorProp(const char* name) {
    return name && (std::strcmp(name, "AmbientColor") == 0 || std::strcmp(name, "AmbientObjColor") == 0 ||
                    std::strcmp(name, "DirectionalColor") == 0 || std::strcmp(name, "LowCloudsColor") == 0 ||
                    std::strcmp(name, "BottomCloudsColor") == 0);
}

bool KnownProp(const char* name) {
    static const char* names[] = {
        "AmbientColor", "AmbientObjColor", "DirectionalColor", "SpriteSize", "SpriteBrightness", "PoleShadowStrength",
        "ShadowStrength", "ShadowsOffset", "LightsOnGround", "LowCloudsColor", "BottomCloudsColor", "CloudsAlpha",
        "Illumination", "WetRoads", "Foggyness", "Fog", "RainFog", "WaterFog", "Sandstorm", "Rainbow"};
    if (!name) return false;
    for (const char* known : names)
        if (std::strcmp(known, name) == 0) return true;
    return false;
}

int l_getWorldProperty(lua_State* L) {
    const char* name = lua_tostring(L, 1);
    if (!KnownProp(name)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const auto found = g_props.find(name);
    const float* value = found == g_props.end() ? nullptr : found->second.v;
    if (ColorProp(name)) {
        lua_pushnumber(L, value ? value[0] : 0);
        lua_pushnumber(L, value ? value[1] : 0);
        lua_pushnumber(L, value ? value[2] : 0);
        return 3;
    }
    lua_pushnumber(L, value ? value[0] : 0);
    return 1;
}

int l_setWorldProperty(lua_State* L) {
    const char* name = lua_tostring(L, 1);
    float a = 0, b = 0, c = 0;
    if (!KnownProp(name) || !Number(L, 2, a)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const bool color = ColorProp(name);
    if (color) {
        if (!Number(L, 3, b) || !Number(L, 4, c) || a < 0 || a > 255 || b < 0 || b > 255 || c < 0 || c > 255) {
            lua_pushboolean(L, 0);
            return 1;
        }
    }
    PropValue stored;
    stored.color = color;
    stored.v[0] = a;
    stored.v[1] = b;
    stored.v[2] = c;
    g_props[name] = stored;
    Diag(g_diagWorld, "DIAG setWorldProperty: the CMultiplayer write is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return 1;
}

int l_resetWorldProperty(lua_State* L) {
    const char* name = lua_tostring(L, 1);
    if (!KnownProp(name)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_props.erase(name);
    lua_pushboolean(L, 1);
    return 1;
}

int l_resetWorldProperties(lua_State* L) {
    (void)L;
    g_props.clear();
    lua_pushboolean(L, 1);
    return 1;
}

int OptionalInt(lua_State* L, int index, int fallback) {
    float value = 0.f;
    return Number(L, index, value) ? static_cast<int>(value) : fallback;
}

int l_setHeatHaze(lua_State* L) {
    float intensity = 0.f;
    if (!Number(L, 1, intensity) || intensity < 0.f || intensity > 255.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_heat[0] = static_cast<int>(intensity);
    g_heat[1] = OptionalInt(L, 2, 0);
    g_heat[2] = OptionalInt(L, 3, 12);
    g_heat[3] = OptionalInt(L, 4, 18);
    g_heat[4] = OptionalInt(L, 5, 75);
    g_heat[5] = OptionalInt(L, 6, 80);
    g_heat[6] = OptionalInt(L, 7, 80);
    g_heat[7] = OptionalInt(L, 8, 85);
    if (lua_type(L, 9) == LUA_TBOOLEAN) g_heatInside = lua_toboolean(L, 9) != 0;
    WorldNative::SetHeatHaze(g_heat[0], g_heat[1], g_heat[2], g_heat[3],
                             g_heat[4], g_heat[5], g_heat[6], g_heat[7], g_heatInside, false);
    lua_pushboolean(L, 1);
    return 1;
}

int l_getHeatHaze(lua_State* L) {
    for (int value : g_heat) lua_pushinteger(L, value);
    lua_pushboolean(L, g_heatInside ? 1 : 0);
    return 9;
}

int l_resetHeatHaze(lua_State* L) {
    (void)L;
    g_heat[0] = 0; g_heat[1] = 0; g_heat[2] = 12; g_heat[3] = 18;
    g_heat[4] = 75; g_heat[5] = 80; g_heat[6] = 80; g_heat[7] = 85;
    g_heatInside = false;
    WorldNative::SetHeatHaze(0, 0, 12, 18, 75, 80, 80, 85, false, true);
    lua_pushboolean(L, 1);
    return 1;
}

int l_setColorFilter(lua_State* L) {
    float color[8] = {};
    for (int i = 0; i < 8; ++i) {
        if (!Number(L, i + 1, color[i]) || color[i] < 0.f || color[i] > 255.f) {
            lua_pushboolean(L, 0);
            return 1;
        }
    }
    for (int i = 0; i < 8; ++i) g_filter[i] = static_cast<int>(color[i]);
    if (!WorldNative::SetColorFilter(g_filter[0], g_filter[1], g_filter[2], g_filter[3],
                                     g_filter[4], g_filter[5], g_filter[6], g_filter[7], false)) {
        Diag(g_diagWorld, "DIAG setColorFilter: CTimeCycle postfx filter is not hooked; the value is stored");
    }
    lua_pushboolean(L, 1);
    return 1;
}

int l_getColorFilter(lua_State* L) {
    const bool original = lua_toboolean(L, 1) != 0 && lua_type(L, 1) == LUA_TBOOLEAN;
    for (int i = 0; i < 8; ++i) lua_pushinteger(L, original ? 0 : g_filter[i]);
    return 8;
}

int l_resetColorFilter(lua_State* L) {
    (void)L;
    for (int& value : g_filter) value = 0;
    WorldNative::SetColorFilter(0, 0, 0, 0, 0, 0, 0, 0, true);
    lua_pushboolean(L, 1);
    return 1;
}

int TrafficColor(const char* name) {
    if (!name) return -1;
    if (std::strcmp(name, "green") == 0) return 0;
    if (std::strcmp(name, "yellow") == 0) return 1;
    if (std::strcmp(name, "red") == 0) return 2;
    return -1;
}

int l_setTrafficLightState(lua_State* L) {
    if (lua_isnumber(L, 1) && lua_isnoneornil(L, 2)) {
        const int state = static_cast<int>(lua_tointeger(L, 1));
        if (state < 0 || state > 9) {
            lua_pushboolean(L, 0);
            return 1;
        }
        g_traffic = state;
    } else if (lua_isstring(L, 1) && lua_isnoneornil(L, 2)) {
        const char* state = lua_tostring(L, 1);
        if (std::strcmp(state, "auto") == 0) {
            g_trafficLocked = false;
            g_traffic = 0;
        } else if (std::strcmp(state, "disabled") == 0) {
            g_trafficLocked = true;
            g_traffic = 9;
        } else {
            lua_pushboolean(L, 0);
            return 1;
        }
    } else {
        const int ns = TrafficColor(lua_tostring(L, 1));
        const int ew = TrafficColor(lua_tostring(L, 2));
        if (ns < 0 || ew < 0) {
            lua_pushboolean(L, 0);
            return 1;
        }
        static const int table[3][3] = {{5, 7, 3}, {8, 6, 4}, {0, 1, 2}};
        g_trafficLocked = true;
        g_traffic = table[ew][ns];
    }
    Diag(g_diagWorld, "DIAG setTrafficLightState: CMultiplayer::SetTrafficLightState is not hooked; the state is stored");
    lua_pushboolean(L, 1);
    return 1;
}

int l_getTrafficLightState(lua_State* L) { lua_pushinteger(L, g_traffic); return 1; }
int l_areTrafficLightsLocked(lua_State* L) { lua_pushboolean(L, g_trafficLocked); return 1; }
int l_setTrafficLightsLocked(lua_State* L) {
    if (lua_type(L, 1) != LUA_TBOOLEAN) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_trafficLocked = lua_toboolean(L, 1) != 0;
    Diag(g_diagWorld, "DIAG setTrafficLightsLocked: the lock is stored; the traffic-light write is not hooked");
    lua_pushboolean(L, 1);
    return 1;
}

int l_isTimeFrozen(lua_State* L) { lua_pushboolean(L, g_timeFrozen); return 1; }
int l_setTimeFrozen(lua_State* L) { return WorldFlag(L, g_timeFrozen) ? 1 : 1; }
int l_resetTimeFrozen(lua_State* L) { (void)L; g_timeFrozen = false; lua_pushboolean(L, 1); return 1; }

int l_getAircraftMaxVelocity(lua_State* L) { lua_pushnumber(L, g_aircraftVelocity); return 1; }
int l_setAircraftMaxVelocity(lua_State* L) {
    float velocity = 0.f;
    if (!Number(L, 1, velocity) || velocity < 0.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_aircraftVelocity = velocity;
    Diag(g_diagWorld, "DIAG setAircraftMaxVelocity: CWorld::SetAircraftMaxVelocity is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return 1;
}

int l_getCoronaReflectionsEnabled(lua_State* L) { lua_pushinteger(L, g_corona); return 1; }
int l_setCoronaReflectionsEnabled(lua_State* L) {
    float value = 0.f;
    if (!Number(L, 1, value) || value < 0.f || value > 2.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_corona = static_cast<int>(value);
    Diag(g_diagWorld, "DIAG setCoronaReflectionsEnabled: CCoronas::SetCoronaReflectionsEnabled is not hooked; the value is stored");
    lua_pushboolean(L, 1);
    return 1;
}
int l_resetCoronaReflectionsEnabled(lua_State* L) { (void)L; g_corona = 0; lua_pushboolean(L, 1); return 1; }

int l_isDynamicPedShadowsEnabled(lua_State* L) { lua_pushboolean(L, g_dynamicShadows); return 1; }
int l_setDynamicPedShadowsEnabled(lua_State* L) { return WorldFlag(L, g_dynamicShadows) ? 1 : 1; }
int l_resetDynamicPedShadows(lua_State* L) { (void)L; g_dynamicShadows = true; lua_pushboolean(L, 1); return 1; }
int l_isVolumetricShadowsEnabled(lua_State* L) { lua_pushboolean(L, g_volumetric); return 1; }
int l_setVolumetricShadowsEnabled(lua_State* L) { return WorldFlag(L, g_volumetric) ? 1 : 1; }
int l_resetVolumetricShadows(lua_State* L) { (void)L; g_volumetric = false; lua_pushboolean(L, 1); return 1; }
int l_isWaterDrawnLast(lua_State* L) { lua_pushboolean(L, g_waterLast); return 1; }
int l_setWaterDrawnLast(lua_State* L) { return WorldFlag(L, g_waterLast) ? 1 : 1; }
int l_isPedTargetingMarkerEnabled(lua_State* L) { lua_pushboolean(L, g_targetMarker); return 1; }
int l_setPedTargetingMarkerEnabled(lua_State* L) { return WorldFlag(L, g_targetMarker) ? 1 : 1; }

int l_setWeatherBlended(lua_State* L) {
    float weather = 0.f;
    if (!Number(L, 1, weather) || weather < 0.f || weather > 255.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_weatherBlend = static_cast<int>(weather);
    g_blendSet = true;
    WorldNative::SetWeatherBlended(g_weatherBlend);
    lua_pushboolean(L, 1);
    return 1;
}

int l_setGarageOpen(lua_State* L) {
    float id = 0.f;
    if (!Number(L, 1, id) || lua_type(L, 2) != LUA_TBOOLEAN || id < 0.f || id >= 50.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const int garageId = static_cast<int>(id);
    const bool open = lua_toboolean(L, 2) != 0;
    g_garage[garageId] = open;
    WorldNative::SetGarageOpen(garageId, open);
    lua_pushboolean(L, 1);
    return 1;
}

int l_isGarageOpen(lua_State* L) {
    float id = 0.f;
    if (!Number(L, 1, id) || id < 0.f || id >= 50.f) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const int garageId = static_cast<int>(id);
    bool nativeOpen = false;
    if (WorldNative::IsGarageOpen(garageId, nativeOpen)) {
        lua_pushboolean(L, nativeOpen ? 1 : 0);
        return 1;
    }
    lua_pushboolean(L, g_garage[garageId] ? 1 : 0);
    return 1;
}

float g_waterLevel = 0.f;
struct Occlusion { float x1, y1, x2, y2; };
std::vector<Occlusion> g_occlusionRegions;

int l_setWaterLevel(lua_State* L) {
    // CLuaWaterDefs::SetWaterLevel (193-276). A water element is not created. The level is stored.
    float a = 0, b = 0, c = 0, level = 0;
    if (Number(L, 1, a) && Number(L, 2, b) && Number(L, 3, c) && Number(L, 4, level)) {
        g_waterLevel = level;
        Diag(g_diagWorld, "DIAG setWaterLevel: CWaterManager::SetPositionWaterLevel is not hooked; the level is stored");
        lua_pushboolean(L, 1);
        return 1;
    }
    if (!Number(L, 1, level)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_waterLevel = level;
    if (!WorldNative::SetWorldWaterLevel(level, false)) {
        Diag(g_diagWorld, "DIAG setWaterLevel: CWaterLevel world vertices are not hooked; the level is stored");
    }
    lua_pushboolean(L, 1);
    return 1;
}

int l_resetWaterLevel(lua_State* L) {
    (void)L;
    g_waterLevel = 0.f;
    WorldNative::SetWorldWaterLevel(0.f, true);
    lua_pushboolean(L, 1);
    return 1;
}

int l_setOcclusionRegion(lua_State* L) {
    // CLuaWorldDefs::SetOcclusionRegion (3120-3139). The region is stored and the count is returned.
    float x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    if (!Number(L, 1, x1) || !Number(L, 2, y1) || !Number(L, 3, x2) || !Number(L, 4, y2)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    g_occlusionRegions.push_back({x1, y1, x2, y2});
    Diag(g_diagWorld, "DIAG setOcclusionRegion: CWorld::SetOcclusionRegion is not hooked; the region is stored");
    lua_pushinteger(L, static_cast<lua_Integer>(g_occlusionRegions.size()));
    return 1;
}

int l_resetOcclusionRegion(lua_State* L) {
    (void)L;
    g_occlusionRegions.clear();
    lua_pushboolean(L, 1);
    return 1;
}

}  // namespace

void ApplySpatialArea(uint32_t id,uint64_t generation,uint8_t& interior,uint16_t& dimension) {
    auto it=g_fields.find(id);
    if(it==g_fields.end() || it->second.areaGeneration!=generation) return;
    if(it->second.interiorSet) interior=it->second.interior;
    if(it->second.dimensionSet) dimension=it->second.dimension;
}

uint16_t ElementDimensionValue(uint32_t id) {
    if (!id) return 0;
    Spatial::Element shape;
    if (CopySpatialShape(id, shape)) return shape.dimension;
    uint8_t interior = 0;
    uint16_t dimension = 0;
    ServerWorld::ActorSpawn visual;
    if (ServerWorld::CopyVisual(id, visual) || id == ServerWorld::LocalPlayer())
        dimension = ServerWorld::DimensionOf(id);
    ApplySpatialArea(id, AreaGeneration(id), interior, dimension);
    return dimension;
}

void InstallFieldLua(lua_State* L) {
    const struct { const char* name; lua_CFunction fn; } binds[] = {
        {"getElementModel", l_getElementModel},
        // CLuaCompatibilityDefs.cpp:41, 50, 51 and 56. Same function as getElementModel.
        {"getPlayerSkin", l_getElementModel},
        {"getPedSkin", l_getElementModel},
        {"getVehicleModel", l_getElementModel},
        {"getVehicleID", l_getElementModel},
        {"getElementRotation", l_getElementRotation},
        // CLuaCompatibilityDefs.cpp:53 and 57. Same function as getElementRotation.
        {"getObjectRotation", l_getElementRotation},
        {"getVehicleRotation", l_getElementRotation},
        {"getElementMatrix", l_getElementMatrix},
        {"getElementAlpha", l_getElementAlpha},
        {"setElementAlpha", l_setElementAlpha},
        {"getElementInterior", l_getElementInterior},
        {"setElementInterior", l_setElementInterior},
        {"getElementDimension", l_getElementDimension},
        {"setElementDimension", l_setElementDimension},
        {"isElementFrozen", l_isElementFrozen},
        {"setElementHealth", l_setElementHealth},
        {"getElementHealth", l_getElementHealth},
        {"getWeather", l_getWeather},
        {"setWeather", l_setWeather},
        {"getGravity", l_getGravity},
        {"setGravity", l_setGravity},
        {"getGameSpeed", l_getGameSpeed},
        {"setGameSpeed", l_setGameSpeed},
        {"getMinuteDuration", l_getMinuteDuration},
        {"setMinuteDuration", l_setMinuteDuration},
        {"getFarClipDistance", l_getFarClipDistance},
        {"setFarClipDistance", l_setFarClipDistance},
        {"resetFarClipDistance", l_resetFarClipDistance},
        {"getFogDistance", l_getFogDistance},
        {"setFogDistance", l_setFogDistance},
        {"resetFogDistance", l_resetFogDistance},
        {"setElementCollisionsEnabled", l_setElementCollisionsEnabled},
        {"getElementCollisionsEnabled", l_getElementCollisionsEnabled},
        {"getNearClipDistance", l_getNearClipDistance},
        {"setNearClipDistance", l_setNearClipDistance},
        {"resetNearClipDistance", l_resetNearClipDistance},
        {"getCloudsEnabled", l_getCloudsEnabled},
        {"setCloudsEnabled", l_setCloudsEnabled},
        {"getBirdsEnabled", l_getBirdsEnabled},
        {"setBirdsEnabled", l_setBirdsEnabled},
        {"getRainLevel", l_getRainLevel},
        {"setRainLevel", l_setRainLevel},
        {"getBlurLevel", l_getBlurLevel},
        {"setBlurLevel", l_setBlurLevel},
        {"getMoonSize", l_getMoonSize},
        {"setMoonSize", l_setMoonSize},
        {"getSunSize", l_getSunSize},
        {"setSunSize", l_setSunSize},
        {"getSunColor", l_getSunColor},
        {"setSunColor", l_setSunColor},
        {"getSkyGradient", l_getSkyGradient},
        {"setSkyGradient", l_setSkyGradient},
        {"resetSkyGradient", l_resetSkyGradient},
        {"getWindVelocity", l_getWindVelocity},
        {"setWindVelocity", l_setWindVelocity},
        {"getWaveHeight", l_getWaveHeight},
        {"setWaveHeight", l_setWaveHeight},
        {"getFPSLimit", l_getFPSLimit},
        {"setFPSLimit", l_setFPSLimit},
        {"isWorldSpecialPropertyEnabled", l_isWorldSpecialPropertyEnabled},
        {"setWorldSpecialPropertyEnabled", l_setWorldSpecialPropertyEnabled},
        {"resetRainLevel", l_resetRainLevel},
        {"resetMoonSize", l_resetMoonSize},
        {"resetSunSize", l_resetSunSize},
        {"resetSunColor", l_resetSunColor},
        {"resetWindVelocity", l_resetWindVelocity},
        {"resetBlurLevel", l_resetBlurLevel},
        {"getJetpackMaxHeight", l_getJetpackMaxHeight},
        {"setJetpackMaxHeight", l_setJetpackMaxHeight},
        {"getAircraftMaxHeight", l_getAircraftMaxHeight},
        {"setAircraftMaxHeight", l_setAircraftMaxHeight},
        {"getOcclusionsEnabled", l_getOcclusionsEnabled},
        {"setOcclusionsEnabled", l_setOcclusionsEnabled},
        {"getInteriorSoundsEnabled", l_getInteriorSoundsEnabled},
        {"setInteriorSoundsEnabled", l_setInteriorSoundsEnabled},
        {"getInteriorFurnitureEnabled", l_getInteriorFurnitureEnabled},
        {"setInteriorFurnitureEnabled", l_setInteriorFurnitureEnabled},
        {"getGrainLevel", l_getGrainLevel},
        {"setGrainLevel", l_setGrainLevel},
        {"getGrainMultiplier", l_getGrainMultiplier},
        {"setGrainMultiplier", l_setGrainMultiplier},
        {"getWaterColor", l_getWaterColor},
        {"setWaterColor", l_setWaterColor},
        {"resetWaterColor", l_resetWaterColor},
        {"getPedsLODDistance", l_getPedsLODDistance},
        {"setPedsLODDistance", l_setPedsLODDistance},
        {"resetPedsLODDistance", l_resetPedsLODDistance},
        {"getVehiclesLODDistance", l_getVehiclesLODDistance},
        {"setVehiclesLODDistance", l_setVehiclesLODDistance},
        {"resetVehiclesLODDistance", l_resetVehiclesLODDistance},
        {"getCursorAlpha", l_getCursorAlpha},
        {"setCursorAlpha", l_setCursorAlpha},
        {"setElementDoubleSided", l_setElementDoubleSided},
        {"isElementDoubleSided", l_isElementDoubleSided},
        {"setElementStreamable", l_setElementStreamable},
        {"isElementStreamable", l_isElementStreamable},
        {"setElementLighting", l_setElementLighting},
        {"getElementLighting", l_getElementLighting},
        {"getWorldProperty", l_getWorldProperty},
        {"setWorldProperty", l_setWorldProperty},
        {"resetWorldProperty", l_resetWorldProperty},
        {"resetWorldProperties", l_resetWorldProperties},
        {"setHeatHaze", l_setHeatHaze},
        {"getHeatHaze", l_getHeatHaze},
        {"resetHeatHaze", l_resetHeatHaze},
        {"setColorFilter", l_setColorFilter},
        {"getColorFilter", l_getColorFilter},
        {"resetColorFilter", l_resetColorFilter},
        {"setTrafficLightState", l_setTrafficLightState},
        {"getTrafficLightState", l_getTrafficLightState},
        {"areTrafficLightsLocked", l_areTrafficLightsLocked},
        {"setTrafficLightsLocked", l_setTrafficLightsLocked},
        {"isTimeFrozen", l_isTimeFrozen},
        {"setTimeFrozen", l_setTimeFrozen},
        {"resetTimeFrozen", l_resetTimeFrozen},
        {"getAircraftMaxVelocity", l_getAircraftMaxVelocity},
        {"setAircraftMaxVelocity", l_setAircraftMaxVelocity},
        {"getCoronaReflectionsEnabled", l_getCoronaReflectionsEnabled},
        {"setCoronaReflectionsEnabled", l_setCoronaReflectionsEnabled},
        {"resetCoronaReflectionsEnabled", l_resetCoronaReflectionsEnabled},
        {"isDynamicPedShadowsEnabled", l_isDynamicPedShadowsEnabled},
        {"setDynamicPedShadowsEnabled", l_setDynamicPedShadowsEnabled},
        {"resetDynamicPedShadows", l_resetDynamicPedShadows},
        {"isVolumetricShadowsEnabled", l_isVolumetricShadowsEnabled},
        {"setVolumetricShadowsEnabled", l_setVolumetricShadowsEnabled},
        {"resetVolumetricShadows", l_resetVolumetricShadows},
        {"isWaterDrawnLast", l_isWaterDrawnLast},
        {"setWaterDrawnLast", l_setWaterDrawnLast},
        {"isPedTargetingMarkerEnabled", l_isPedTargetingMarkerEnabled},
        {"setPedTargetingMarkerEnabled", l_setPedTargetingMarkerEnabled},
        {"setWeatherBlended", l_setWeatherBlended},
        {"setGarageOpen", l_setGarageOpen},
        {"isGarageOpen", l_isGarageOpen},
        {"setWaterLevel", l_setWaterLevel},
        {"resetWaterLevel", l_resetWaterLevel},
        {"setOcclusionRegion", l_setOcclusionRegion},
        {"resetOcclusionRegion", l_resetOcclusionRegion},
    };
    for (const auto& bind : binds) {
        lua_pushcfunction(L, bind.fn);
        lua_setglobal(L, bind.name);
    }
}

void ClientElementWorldState(uint32_t id, uint8_t& interior, uint16_t& dimension, bool& collisions, bool& frozen,
                             uint8_t& alpha) {
    alpha = 255;
    interior = 0;
    dimension = 0;
    collisions = true;
    frozen = false;
    const auto found = g_fields.find(id);
    if (found == g_fields.end()) return;
    if (found->second.areaGeneration == AreaGeneration(id)) {
        if (found->second.interiorSet) interior = found->second.interior;
        if (found->second.dimensionSet) dimension = found->second.dimension;
    }
    if (found->second.collisionsSet) collisions = found->second.collisions;
    if (found->second.frozenSet) frozen = found->second.frozen;
    if (found->second.alphaSet) alpha = found->second.alpha;
}

void NoteClientElementHealth(uint32_t id, float health) {
    if (!id) return;
    g_fields[id].healthSet = true;
    g_fields[id].health = health;
}

void SetElementFrozenField(uint32_t id, bool frozen) {
    if (!id) return;
    g_fields[id].frozenSet = true;
    g_fields[id].frozen = frozen;
}

// CWorldRPCs.cpp:72-345 and 564-621. The values arrive without the range checks the Lua setters make, as on
// desktop; the decoder in ServerRpc.cpp rejects non-finite floats before they get here.
namespace {
uint8_t g_sunCoronaR = 0, g_sunCoronaG = 0, g_sunCoronaB = 0;
}  // namespace

void RpcSetWeather(int weather) {
    g_weather = weather;
    g_weatherSet = true;
    g_blendSet = false;
    Game::NoteScriptWeather(weather);
}

void RpcSetWeatherBlended(int weather, int hour) {
    (void)hour;
    g_weatherBlend = weather;
    g_blendSet = true;
    WorldNative::SetWeatherBlended(weather);
}

void RpcSetMinuteDuration(uint32_t milliseconds) {
    g_minuteMs = milliseconds;
    WorldNative::SetMinuteDuration(milliseconds);
}

void RpcSetGravity(float gravity) {
    g_gravity = gravity;
    Diag(g_diagGravity, "DIAG SET_GRAVITY: CMultiplayer::SetGlobalGravity is not hooked; the value is stored");
}

void RpcSetGameSpeed(float speed) {
    g_gameSpeed = speed;
    WorldNative::SetGameSpeed(speed);
}

void RpcSetWaveHeight(float height) {
    g_wave = height;
    WorldNative::SetWaveHeight(height);
}

void RpcSetBlurLevel(uint8_t level) {
    g_blur = level;
    WorldNative::SetBlurLevel(level);
}

void RpcSetCloudsEnabled(bool enabled) {
    g_clouds = enabled;
    WorldNative::SetCloudsEnabled(enabled);
}

void RpcSetMapInfoFlags(bool showNametags, bool showRadar) {
    g_showNametags = showNametags;
    g_showRadar = showRadar;
    // The activity owns the F11 player map; mirror MAP_INFO like toggleControl("radar").
    WorldRPG::JniBridge::PostGameLine(20, showRadar ? "radar|1" : "radar|0");
}

bool MapNametagsEnabled() { return g_showNametags; }
bool MapRadarEnabled() { return g_showRadar; }

void RpcSetRainLevel(float level) {
    g_rain = level;
    WorldNative::SetRainLevel(level, true);
}

void RpcResetRainLevel() {
    g_rain = 0.f;
    WorldNative::SetRainLevel(0.f, false);
}

void RpcSetSunSize(float size) {
    g_sunSize = size;
    WorldNative::SetSunSize(size, false);
}

void RpcResetSunSize() {
    g_sunSize = 1.f;
    WorldNative::SetSunSize(1.f, true);
}

void RpcSetSunColor(uint8_t coreR, uint8_t coreG, uint8_t coreB, uint8_t coronaR, uint8_t coronaG, uint8_t coronaB) {
    g_sunR = coreR;
    g_sunG = coreG;
    g_sunB = coreB;
    g_sunA = 255;
    g_sunCoronaR = coronaR;
    g_sunCoronaG = coronaG;
    g_sunCoronaB = coronaB;
    g_sunColorSet = true;
    WorldNative::SetSunColor(coreR, coreG, coreB, coronaR, coronaG, coronaB, false);
}

void RpcResetSunColor() {
    g_sunR = g_sunG = g_sunB = 0;
    g_sunA = 255;
    g_sunCoronaR = g_sunCoronaG = g_sunCoronaB = 0;
    g_sunColorSet = false;
    WorldNative::SetSunColor(0, 0, 0, 0, 0, 0, true);
}

void RpcCopySunCorona(uint8_t& r, uint8_t& g, uint8_t& b) {
    r = g_sunCoronaR;
    g = g_sunCoronaG;
    b = g_sunCoronaB;
}

void RpcSetWindVelocity(float x, float y, float z) {
    g_windX = x;
    g_windY = y;
    g_windZ = z;
    g_windSet = true;
    WorldNative::SetWindVelocity(x, y, z, false);
}

void RpcResetWindVelocity() {
    g_windX = g_windY = g_windZ = 0.f;
    g_windSet = false;
    WorldNative::SetWindVelocity(0.f, 0.f, 0.f, true);
}

void RpcSetFarClipDistance(float distance) {
    g_far = distance;
    g_farSet = true;
    WorldNative::SetFarClipDistance(distance, false);
}

void RpcResetFarClipDistance() {
    g_far = 800.f;
    g_farSet = false;
    WorldNative::SetFarClipDistance(800.f, true);
}

void RpcSetFogDistance(float distance) {
    g_fog = distance;
    g_fogSet = true;
    WorldNative::SetFogDistance(distance, false);
}

void RpcResetFogDistance() {
    g_fog = 150.f;
    g_fogSet = false;
    WorldNative::SetFogDistance(150.f, true);
}

void RpcSetMoonSize(int size) {
    g_moon = size;
    WorldNative::SetMoonSize(size);
}

void RpcResetMoonSize() {
    g_moon = 3;
    WorldNative::SetMoonSize(3);
}

void RpcSetInteriorSoundsEnabled(bool enabled) {
    g_interiorSounds = enabled;
    Diag(g_diagWorld, "DIAG SET_INTERIOR_SOUNDS_ENABLED: CMultiplayer::SetInteriorSoundsEnabled is not hooked; the flag is stored");
}

void RpcSetOcclusionsEnabled(bool enabled) {
    g_occlusions = enabled;
    WorldNative::SetOcclusionsEnabled(enabled);
}

void RpcSetAircraftMaxHeight(float height) {
    g_aircraft = height;
    Diag(g_diagWorld, "DIAG SET_AIRCRAFT_MAXHEIGHT: CWorld::SetAircraftMaxHeight is not hooked; the value is stored");
}

void RpcSetAircraftMaxVelocity(float velocity) {
    g_aircraftVelocity = velocity;
    Diag(g_diagWorld, "DIAG SET_AIRCRAFT_MAXVELOCITY: CWorld::SetAircraftMaxVelocity is not hooked; the value is stored");
}

void RpcSetJetpackMaxHeight(float height) {
    g_jetpack = height;
    Diag(g_diagWorld, "DIAG SET_JETPACK_MAXHEIGHT: CWorld::SetJetpackMaxHeight is not hooked; the value is stored");
}

void RpcSetSkyGradient(uint8_t topR, uint8_t topG, uint8_t topB, uint8_t bottomR, uint8_t bottomG, uint8_t bottomB) {
    g_sky[0] = topR;
    g_sky[1] = topG;
    g_sky[2] = topB;
    g_sky[3] = bottomR;
    g_sky[4] = bottomG;
    g_sky[5] = bottomB;
    g_skySet = true;
    WorldNative::SetSkyGradient(topR, topG, topB, bottomR, bottomG, bottomB, false);
}

void RpcResetSkyGradient() {
    for (int& v : g_sky) v = 0;
    g_skySet = false;
    WorldNative::SetSkyGradient(0, 0, 0, 0, 0, 0, true);
}

void RpcSetHeatHaze(uint8_t intensity, uint8_t randomShift, uint16_t speedMin, uint16_t speedMax,
                    int16_t scanSizeX, int16_t scanSizeY, uint16_t renderSizeX, uint16_t renderSizeY,
                    bool showInside) {
    g_heat[0] = intensity;
    g_heat[1] = randomShift;
    g_heat[2] = speedMin;
    g_heat[3] = speedMax;
    g_heat[4] = scanSizeX;
    g_heat[5] = scanSizeY;
    g_heat[6] = renderSizeX;
    g_heat[7] = renderSizeY;
    g_heatInside = showInside;
    WorldNative::SetHeatHaze(intensity, randomShift, speedMin, speedMax,
                             scanSizeX, scanSizeY, renderSizeX, renderSizeY, showInside, false);
}

void RpcResetHeatHaze() {
    const int def[8] = {0, 0, 12, 18, 75, 80, 80, 85};
    for (int i = 0; i < 8; ++i) g_heat[i] = def[i];
    g_heatInside = false;
    WorldNative::SetHeatHaze(0, 0, 12, 18, 75, 80, 80, 85, false, true);
}

void RpcSetFpsLimit(uint16_t fps) { g_fps = fps; }

void RpcSetGarageOpen(uint8_t garageId, bool open) {
    if (garageId < 50) {
        g_garage[garageId] = open;
        WorldNative::SetGarageOpen(garageId, open);
    }
}

void RpcSetWorldSpecialProperty(int propertyIndex, bool enabled) {
    constexpr int kCount = static_cast<int>(sizeof(g_worldProps) / sizeof(g_worldProps[0]));
    if (propertyIndex >= 0 && propertyIndex < kCount) {
        g_worldProps[propertyIndex].enabled = enabled;
        WorldNative::SetWorldSpecialProperty(g_worldProps[propertyIndex].name, enabled);
    }
}

void RpcSetGlitchEnabled(uint8_t glitchId, bool enabled) {
    if (glitchId < sizeof(g_glitches) / sizeof(g_glitches[0])) {
        g_glitches[glitchId] = enabled;
    }
}

void RpcSetTrafficLightState(uint8_t state, bool forced) {
    if (forced || !g_trafficLocked) g_traffic = state;
}

void RpcSetWaterColor(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    g_water[0] = r;
    g_water[1] = g;
    g_water[2] = b;
    g_water[3] = a;
    g_waterSet = true;
    WorldNative::SetWaterColor(r, g, b, a, false);
}

void RpcResetWaterColor() {
    g_water[0] = g_water[1] = g_water[2] = 0;
    g_water[3] = 200;
    g_waterSet = false;
    WorldNative::SetWaterColor(0, 0, 0, 200, true);
}

void RpcSetElementDoubleSided(uint32_t id, bool doubleSided) {
    if (id != 0) g_fields[id].doubleSided = doubleSided;
}

void RpcSetElementAlpha(uint32_t id, uint8_t alpha) {
    if (id == 0) return;
    g_fields[id].alphaSet = true;
    g_fields[id].alpha = alpha;
    WorldNative::SetEntityAlpha(id, alpha);
}

void RpcSetElementCollisionsEnabled(uint32_t id, bool enabled) {
    if (id == 0) return;
    g_fields[id].collisionsSet = true;
    g_fields[id].collisions = enabled;
    WorldNative::SetEntityCollisionsEnabled(id, enabled);
}

void RpcResetMapInfo() {
    g_weather = 0;
    g_weatherSet = false;
    g_blendSet = false;
    g_gravity = 0.008f;
    g_gameSpeed = 1.f;
    g_wave = 0.f;
    g_skySet = false;
    g_windSet = false;
    g_windX = g_windY = g_windZ = 0.f;
    g_farSet = false;
    g_fogSet = false;
    g_waterSet = false;
    g_showNametags = true;
    g_showRadar = true;
    WorldRPG::JniBridge::PostGameLine(20, "radar|1");
    for (bool& g : g_glitches) g = false;
    for (size_t i = 0; i < sizeof(g_jetpackWeapons) / sizeof(g_jetpackWeapons[0]); ++i) {
        g_jetpackWeapons[i] = (i == 22 || i == 28 || i == 32);
    }
    WorldNative::SetGameSpeed(1.f);
    WorldNative::SetWaveHeight(0.f);
    WorldNative::SetSkyGradient(0, 0, 0, 0, 0, 0, true);
    WorldNative::SetWindVelocity(0.f, 0.f, 0.f, true);
    WorldNative::SetFarClipDistance(800.f, true);
    WorldNative::SetFogDistance(150.f, true);
    WorldNative::SetWaterColor(0, 0, 0, 200, true);
}

void RpcResetWorldProperties(bool resetSpecial, bool resetWorld, bool resetWeather, bool resetLods, bool resetSounds) {
    if (resetSpecial) {
        static const bool kDefaultSpecial[] = {
            false, false, false, false, true, false, true, true, false, true,
            true, true, true, true, true, true, false, true, true, true,
        };
        constexpr size_t kCount = sizeof(g_worldProps) / sizeof(g_worldProps[0]);
        for (size_t i = 0; i < kCount; ++i) {
            g_worldProps[i].enabled = kDefaultSpecial[i];
            WorldNative::SetWorldSpecialProperty(g_worldProps[i].name, kDefaultSpecial[i]);
        }
    }
    if (resetWorld) {
        g_gravity = 0.008f;
        g_gameSpeed = 1.f;
        g_minuteMs = 1000;
        g_aircraft = 800.f;
        g_aircraftVelocity = 200.f;
        g_jetpack = 100.f;
        g_occlusions = true;
        WorldNative::SetGameSpeed(1.f);
        WorldNative::SetMinuteDuration(1000);
        WorldNative::SetOcclusionsEnabled(true);
    }
    if (resetWeather) {
        g_weather = 0;
        g_weatherSet = false;
        g_blendSet = false;
        g_skySet = false;
        g_windSet = false;
        g_windX = g_windY = g_windZ = 0.f;
        g_farSet = false;
        g_fogSet = false;
        g_rain = 0.f;
        WorldNative::SetSkyGradient(0, 0, 0, 0, 0, 0, true);
        WorldNative::SetWindVelocity(0.f, 0.f, 0.f, true);
        WorldNative::SetFarClipDistance(800.f, true);
        WorldNative::SetFogDistance(150.f, true);
        WorldNative::SetRainLevel(0.f, false);
    }
    if (resetLods) {
        g_pedsLod = 500.f;
        g_vehiclesLod = 500.f;
        g_trainsLod = 500.f;
    }
    if (resetSounds) {
        g_interiorSounds = true;
    }
}

void RpcSetJetpackWeaponEnabled(uint8_t weaponId, bool enabled) {
    if (weaponId < sizeof(g_jetpackWeapons) / sizeof(g_jetpackWeapons[0])) {
        g_jetpackWeapons[weaponId] = enabled;
    }
}

bool IsGlitchEnabled(uint8_t glitchId) {
    return glitchId < sizeof(g_glitches) / sizeof(g_glitches[0]) ? g_glitches[glitchId] : false;
}

bool IsJetpackWeaponEnabled(uint8_t weaponId) {
    return weaponId < sizeof(g_jetpackWeapons) / sizeof(g_jetpackWeapons[0]) ? g_jetpackWeapons[weaponId] : false;
}

}  // namespace WorldRPG::Script
