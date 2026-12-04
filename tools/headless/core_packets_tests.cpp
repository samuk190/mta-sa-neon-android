// Host checks for P0-3 core gameplay packets and ENTITY_ADD fixes:
//   - ENTITY_ADD WORLD_MESH (12), SCRIPTFILE (16), BUILDING (23)
//   - Removal of dead provisional handler map (0..7)
//   - LIGHTSYNC (34), VEHICLE_RESYNC (35), EXPLOSION (37), FIRE (38), PROJECTILE (39)
//   - PICKUP_HIDESHOW (52), PICKUP_HIT_CONFIRM (53)
//   - VEHICLE_SPAWN (57), VEHICLE_DAMAGE_SYNC (59), VEHICLE_TRAILER (60)
//   - OBJECT_STARTSYNC (86), OBJECT_STOPSYNC (87), OBJECT_SYNC (88)
//   - LATENT_TRANSFER (96), PED_TASK (101)

#include "game_script.h"
#include "gtasa/ProjectileEngine.h"
#include "gtasa/RemoteVehicle.h"
#include "net/Checksums.h"
#include "net/DisconnectMessages.h"
#include "net/HttpDownloader.h"
#include "net/NeonJoinProtocol.h"
#include "net/raknet/RakNetWrapper.h"
#include "shared/CombatSync.h"
#include "shared/ControlToggles.h"
#include "shared/CorePackets.h"
#include "shared/EngineRenderer.h"
#include "shared/LuaApiExtra.h"
#include "shared/LuaAudioApi.h"
#include "shared/LuaBrowserApi.h"
#include "shared/LuaFieldApi.h"
#include "shared/LuaFireApi.h"
#include "shared/LuaGuiApi.h"
#include "shared/LuaNativeUiApi.h"
#include "shared/LuaVMStub.h"
#include "shared/LuaWorldObjectApi.h"
#include "shared/MtaIds.h"
#include "shared/PacketHandler.h"
#include "shared/PedQueries.h"
#include "shared/ResourceLoader.h"
#include "shared/ServerRpc.h"
#include "shared/ServerWorld.h"
#include "shared/VehicleSync.h"
#include "shared/VoiceRuntime.h"
#include "shared/entity/EntityAddTypes.h"
#include "shared/entity/EntityVehicleModels.h"
#include "shared/entity/PedSyncState.h"

#include "lua.hpp"
#include <zlib.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace WorldRPG;
namespace PktId = WorldRPG::MtaIds::Packet;

namespace {

unsigned checks = 0;

void Check(bool yes, const char* label) {
    ++checks;
    if (!yes) {
        std::fprintf(stderr, "FAIL: %s\n", label);
        std::exit(1);
    }
}

bool Near(double a, double b, double eps = 1e-2) { return std::fabs(a - b) <= eps; }

struct Pkt {
    Net::BitStreamWriter w;
    explicit Pkt(uint8_t packetId) { w.Write(packetId); }
    Pkt() = default;

    Pkt& U8(uint8_t v) { w.Write(v); return *this; }
    Pkt& U16(uint16_t v) { w.Write(v); return *this; }
    Pkt& U32(uint32_t v) { w.Write(v); return *this; }
    Pkt& F(float v) { w.Write(v); return *this; }
    Pkt& F32(float v) { return F(v); }
    Pkt& Compressed16(uint16_t v) { return Compressed(v, 2); }
    Pkt& Compressed32(uint32_t v) { return Compressed(v, 4); }
    Pkt& Bit(bool v) {
        const uint8_t b = v ? 1u : 0u;
        w.WriteBits(&b, 1);
        return *this;
    }
    Pkt& Bits(uint32_t v, unsigned count) {
        uint8_t bytes[4] = {};
        std::memcpy(bytes, &v, 4);
        w.WriteBits(bytes, count);
        return *this;
    }
    Pkt& Id(uint32_t id) { return Bits(id, 17); }
    Pkt& Compressed(uint32_t value, int bytes) {
        for (int i = bytes - 1; i > 0; --i) {
            const uint32_t mask = 0xFFu << (8 * i);
            if ((value & mask) != 0) {
                Bit(false);
                uint8_t raw[4] = {};
                for (int b = 0; b <= i; ++b) raw[b] = static_cast<uint8_t>((value >> (8 * b)) & 0xFFu);
                w.WriteBits(raw, static_cast<size_t>((i + 1) * 8));
                return *this;
            }
            Bit(true);
        }
        if ((value & 0xF0u) != 0) {
            Bit(false);
            U8(static_cast<uint8_t>(value & 0xFFu));
        } else {
            Bit(true);
            Bits(value & 0x0Fu, 4);
        }
        return *this;
    }
    Pkt& Pos(float x, float y, float z) {
        auto write24 = [&](float v) {
            int32_t raw = static_cast<int32_t>(std::lround(v * 1024.0f));
            uint8_t b[3] = {static_cast<uint8_t>(raw & 0xFF), static_cast<uint8_t>((raw >> 8) & 0xFF),
                            static_cast<uint8_t>((raw >> 16) & 0xFF)};
            w.WriteBits(b, 24);
        };
        write24(x);
        write24(y);
        F(z);
        return *this;
    }
    Pkt& LowPos(float x, float y, float z) {
        const uint16_t ux = static_cast<uint16_t>(((x + 8192.0f) / 16384.0f) * 65535.0f);
        const uint16_t uy = static_cast<uint16_t>(((y + 8192.0f) / 16384.0f) * 65535.0f);
        const uint16_t uz = static_cast<uint16_t>(std::lround(z + 110.0f));
        U16(ux);
        U16(uy);
        Bits(uz, 11);
        return *this;
    }
    Pkt& RotDeg(float rx, float ry, float rz) {
        U16(static_cast<uint16_t>(rx * (65536.f / 360.f)));
        U16(static_cast<uint16_t>(ry * (65536.f / 360.f)));
        U16(static_cast<uint16_t>(rz * (65536.f / 360.f)));
        return *this;
    }
    Pkt& RotRad(float rx, float ry, float rz) {
        constexpr float kInv = 65536.f / 6.283185307f;
        U16(static_cast<uint16_t>(rx * kInv));
        U16(static_cast<uint16_t>(ry * kInv));
        U16(static_cast<uint16_t>(rz * kInv));
        return *this;
    }
    Pkt& FloatBits(float v, unsigned bits, float minV, float maxV) {
        const float alpha = (v - minV) / (maxV - minV);
        const uint32_t raw = static_cast<uint32_t>(std::lround(alpha * static_cast<float>((1ull << bits) - 1)));
        return Bits(raw, bits);
    }
    Pkt& Float7_17(float v) {
        int32_t raw = static_cast<int32_t>(std::lround(static_cast<double>(v) * static_cast<double>(1 << 17)));
        uint8_t b[3] = {static_cast<uint8_t>(raw & 0xFF), static_cast<uint8_t>((raw >> 8) & 0xFF),
                        static_cast<uint8_t>((raw >> 16) & 0xFF)};
        w.WriteBits(b, 24);
        return *this;
    }
    Pkt& ZeroVel() { return Bit(false); }
    Pkt& Vel(float x, float y, float z) {
        const float mod = std::sqrt(x * x + y * y + z * z);
        if (mod < 1e-6f) return Bit(false);
        Bit(true);
        F(mod);
        const float nx = x / mod, ny = y / mod, nz = z / mod;
        // NetBitStream::WriteNormVector: x sign bit (true when x < 0), y zero flag + 16b, z zero flag + 16b.
        Bit(nx < 0.0f);
        auto writeComp = [&](float c) {
            if (std::fabs(c) < 1e-5f) {
                Bit(true);
            } else {
                Bit(false);
                const uint16_t q = static_cast<uint16_t>(std::lround((c + 1.0f) * 32767.5f));
                U16(q);
            }
        };
        writeComp(ny);
        writeComp(nz);
        return *this;
    }
    Pkt& AlignByte() {
        const size_t rem = w.GetBitLength() & 7u;
        if (rem != 0) Bits(0, static_cast<unsigned>(8u - rem));
        return *this;
    }
    Pkt& Bytes(const uint8_t* data, size_t len) {
        if (len != 0) w.WriteBits(data, len * 8u);
        return *this;
    }
};

// Writes an ENTITY_ADD common header (baseline 0x0030 layout: extendedHeader=false).
void WriteEntityCommon(Pkt& p, uint32_t id, uint8_t type, uint32_t parent = 0xFFFFFFFFu, uint8_t interior = 0,
                       uint16_t dim = 0, bool collisions = true) {
    p.Id(id).U8(type).Id(parent).U8(interior).Compressed(dim, 2).Bit(false).Bit(collisions);
    p.Compressed(0, 2);  // customData count = 0
    p.Compressed(0, 2);  // name length = 0
}

void AddServerObject(Sync::PacketHandler& h, uint32_t id, uint16_t model, float x, float y, float z) {
    // Desktop CPacketHandler.cpp:3167-3252 wire order.
    Pkt p(PktId::EntityAdd);
    p.Compressed(1, 4);
    WriteEntityCommon(p, id, Entity::kTypeObject);
    p.Pos(x, y, z).RotRad(0.f, 0.f, 0.f).Compressed(model, 2);
    p.Compressed(0, 1);                  // alpha (255 - 0)
    p.Bit(false).Id(0x1FFFFu);           // lowLodFlag=false, lowLodId=INVALID
    p.Bit(false).Bit(true).Bit(false);   // doubleSided=false, breakable=true (desktop default), visibleInAllDimensions=false
    p.Bit(false);                        // moving=false
    p.Bit(true).Bit(true);               // uniformScale=true, unitSize=true (1,1,1)
    p.Bit(false);                        // frozen=false
    p.FloatBits(1000.f, 11, 0.f, 1023.5f);
    p.Bit(false).Bit(true);              // broken=false, respawnEnabled=true
    Check(h.handlePacket(99, p.w.GetData(), p.w.GetByteLength(), p.w.GetBitLength()), "ENTITY_ADD object");
}

void AddServerPickup(Sync::PacketHandler& h, uint32_t id, uint16_t model, bool visible, float x, float y, float z) {
    Pkt p(PktId::EntityAdd);
    p.Compressed(1, 4);
    WriteEntityCommon(p, id, Entity::kTypePickup);
    p.Pos(x, y, z).Compressed(model, 2).Bit(visible).Bits(0, 3).U8(100);  // health pickup
    Check(h.handlePacket(99, p.w.GetData(), p.w.GetByteLength(), p.w.GetBitLength()), "ENTITY_ADD pickup");
}

struct Fixture {
    Sync::PacketHandler handler;
    Script::LuaVMStub vm;

    Fixture() {
        ServerWorld::ResetSession();
        RemoteVehicle::ResetSession();
        Projectiles::Reset();
        Headless::ResetProbe();
        ServerWorld::ConfigureEntityAdd(true, false);
        Check(vm.initialize(), "VM initializes");
    }
    ~Fixture() { vm.shutdown(); }

    void Pump() { vm.pumpDx(false); }

    void Lua(const std::string& script) {
        auto r = vm.executeBuffer(script.data(), script.size(), "core-packets-test");
        if (!r.success) std::fprintf(stderr, "Lua error: %s\n", r.errorMessage.c_str());
        Check(r.success, "Lua script ran cleanly");
    }

    bool Send(const Pkt& p) {
        return handler.handlePacket(99, p.w.GetData(), p.w.GetByteLength(), p.w.GetBitLength());
    }
};

void TestEntityAddFixes() {
    Fixture f;
    // Batch with WORLD_MESH (12), SCRIPTFILE (16), BUILDING (23), then a trailing PICKUP (6) to verify exact bit alignment.
    Pkt p(PktId::EntityAdd);
    p.Compressed(4, 4);
    WriteEntityCommon(p, 1001, Entity::kTypeWorldMesh);
    WriteEntityCommon(p, 1002, Entity::kTypeScriptFile);
    WriteEntityCommon(p, 1003, Entity::kTypeBuilding);
    p.Pos(123.5f, -456.25f, 14.5f).RotRad(0.25f, 0.5f, 1.5f).Compressed(3456, 2).Id(777);
    WriteEntityCommon(p, 1004, Entity::kTypePickup);
    p.Pos(10.f, 20.f, 30.f).Compressed(1240, 2).Bit(true).Bits(3, 3);  // custom pickup
    Check(f.Send(p), "ENTITY_ADD batch with worldmesh/scriptfile/building/pickup");

    Check(std::strcmp(ServerWorld::ElementKindName(1002), "scriptfile") == 0, "scriptfile kind");
    Check(std::strcmp(ServerWorld::ElementKindName(1003), "building") == 0, "building kind");
    Check(ServerWorld::ModelOf(1003) == 3456, "building model stored");
    float x = 0, y = 0, z = 0;
    Check(ServerWorld::ElementPose(1003, x, y, z) && Near(x, 123.5) && Near(y, -456.25) && Near(z, 14.5),
          "building position stored");
    uint32_t lowLod = 0;
    Check(ServerWorld::CopyBuildingLowLod(1003, lowLod) && lowLod == 777, "building LowLodObjectID stored");
    // Trailing pickup proves bit alignment after BUILDING and no-op types.
    Check(std::strcmp(ServerWorld::ElementKindName(1004), "pickup") == 0, "trailing pickup parsed");
    Check(ServerWorld::ModelOf(1004) == 1240, "trailing pickup model aligned");

    // Truncated BUILDING must fail cleanly without storing a half-parsed element.
    Pkt bad(PktId::EntityAdd);
    bad.Compressed(1, 4);
    WriteEntityCommon(bad, 1005, Entity::kTypeBuilding);
    bad.Pos(1.f, 2.f, 3.f);  // missing rotation, model, lowLodId
    f.Send(bad);
    Check(ServerWorld::ModelOf(1005) == -1, "truncated building not stored");
}

void TestDeadProvisionalHandlersRemoved() {
    Fixture f;
    // Provisional ids 0..4, 6..7 must no longer dispatch to dead stubs.
    for (uint8_t id : {uint8_t(0), uint8_t(1), uint8_t(2), uint8_t(3), uint8_t(4), uint8_t(6), uint8_t(7)}) {
        Pkt p(id);
        p.U8(1).U16(99).U8(0);
        Check(!f.Send(p), "dead provisional packet id rejected as unhandled");
    }
}

void TestLightSync() {
    Fixture f;
    ServerWorld::SetLocalPlayer(10);
    ServerWorld::NotePlayerSkin(20, 7);
    ServerWorld::NotePlayerSkin(21, 9);
    ServerWorld::NotePlayerSkin(22, 11);
    ServerWorld::SetSyncTimeContext(22, 5);
    ServerWorld::NoteVehicle(300, 411);
    RemoteVehicle::SetOccupant(21, 300, 0);  // driver

    Pkt p(PktId::Lightsync);
    // Player 20: on foot, health+armor+pos.
    p.Id(20).U8(0).Compressed(42, 2).Bit(true).FloatBits(80.f, 8, 0.f, 255.f).FloatBits(50.f, 8, 0.f, 127.5f)
        .Bit(true).LowPos(100.f, -200.f, 25.f).Bit(false);
    // Player 22: stale syncTimeContext (4 != 5), must be skipped without breaking alignment.
    p.Id(22).U8(4).Compressed(10, 2).Bit(false).Bit(true).LowPos(999.f, 999.f, 50.f).Bit(false);
    // Unknown player 9999: must be skipped without breaking alignment.
    p.Id(9999).U8(0).Compressed(10, 2).Bit(true).FloatBits(50.f, 8, 0.f, 255.f).FloatBits(0.f, 8, 0.f, 127.5f).Bit(false);
    // Player 21: driver of vehicle 300, pos + vehicleHealth.
    p.Id(21).U8(0).Compressed(15, 2).Bit(false).Bit(true).LowPos(-50.f, 75.f, 12.f).Bit(true)
        .FloatBits(640.f, 8, 0.f, 2040.f);
    Check(f.Send(p), "LIGHTSYNC multi-player decoded");

    float x = 0, y = 0, z = 0;
    Check(ServerWorld::ElementPose(20, x, y, z) && Near(x, 100.0, 1.0) && Near(y, -200.0, 1.0) && Near(z, 25.0, 1.5),
          "LIGHTSYNC updated on-foot player pos");
    Check(ServerWorld::ElementPose(22, x, y, z) && Near(x, 0.0) && Near(y, 0.0),
          "LIGHTSYNC ignored stale sync context");
    ServerWorld::ActorSpawn veh;
    Check(ServerWorld::CopyVisual(300, veh) && Near(veh.x, -50.0, 1.0) && Near(veh.y, 75.0, 1.0) &&
              Near(veh.health, 640.0, 8.0),
          "LIGHTSYNC updated driven vehicle pos and health");

    // Truncated packet returns false.
    Pkt trunc(PktId::Lightsync);
    trunc.Id(20).U8(0);
    Check(!f.Send(trunc), "LIGHTSYNC truncated rejected");
}

void TestVehicleResyncAndDamageSync() {
    Fixture f;
    ServerWorld::NoteVehicle(400, 411);

    // VEHICLE_RESYNC (35) with MethodeB: doors non-zero, wheels all-zero (bit=0), panels non-zero, lights unsynced.
    Pkt resync(PktId::VehicleResync);
    resync.Id(400)
        .Pos(50.5f, -30.25f, 12.5f)
        .RotDeg(10.f, 20.f, 90.f)
        .Vel(1.f, 2.f, 0.f)
        .ZeroVel()
        .FloatBits(850.5f, 12, 0.f, 2047.5f)
        .Bits(0x07u, 4);  // doors + wheels + panels synced, lights not synced
    // Doors: nonZero = true -> 6 x 3 bits
    resync.Bit(true).Bits(1, 3).Bits(2, 3).Bits(3, 3).Bits(4, 3).Bits(0, 3).Bits(2, 3);
    // Wheels: nonZero = false -> all zeros
    resync.Bit(false);
    // Panels: nonZero = true -> 7 x 2 bits
    resync.Bit(true).Bits(1, 2).Bits(2, 2).Bits(3, 2).Bits(0, 2).Bits(1, 2).Bits(2, 2).Bits(3, 2);
    Check(f.Send(resync), "VEHICLE_RESYNC decoded");

    ServerWorld::ActorSpawn v;
    Check(ServerWorld::CopyVisual(400, v) && Near(v.x, 50.5) && Near(v.y, -30.25) && Near(v.z, 12.5) &&
              Near(v.rotX, 10.0, 0.1) && Near(v.rotY, 20.0, 0.1) &&
              Near(v.heading, 90.0 * (3.14159265 / 180.0), 0.01) && Near(v.health, 850.5, 0.6),
          "VEHICLE_RESYNC updated pose and health");
    f.Lua("local v = {id=400, element=true}\n"
          "local rx, ry, rz = getElementRotation(v)\n"
          "assert(math.abs(rx - 10) < 0.1 and math.abs(ry - 20) < 0.1 and math.abs(rz - 90) < 0.1)\n"
          "assert(getVehicleDoorState(v, 0) == 1 and getVehicleDoorState(v, 3) == 4)\n"
          "local fl, rl, fr, rr = getVehicleWheelStates(v)\n"
          "assert(fl == 0 and rl == 0 and fr == 0 and rr == 0)\n"
          "assert(getVehiclePanelState(v, 0) == 1 and getVehiclePanelState(v, 6) == 3)\n"
          "assert(getVehicleLightState(v, 0) == 0)");

    // VEHICLE_DAMAGE_SYNC (59): delta sync updates only door 0 -> 2, wheel 1 -> 1, light 2 -> 1.
    Pkt dmg(PktId::VehicleDamageSync);
    dmg.Id(400);
    // Doors (6): only index 0 changed to 2
    dmg.Bit(true).Bits(2, 3).Bit(false).Bit(false).Bit(false).Bit(false).Bit(false);
    // Wheels (4): only index 1 changed to 1
    dmg.Bit(false).Bit(true).Bits(1, 2).Bit(false).Bit(false);
    // Panels (7): none changed
    for (int i = 0; i < 7; ++i) dmg.Bit(false);
    // Lights (4): only index 2 changed to 1
    dmg.Bit(false).Bit(false).Bit(true).Bits(1, 2).Bit(false);
    Check(f.Send(dmg), "VEHICLE_DAMAGE_SYNC decoded");

    f.Lua("local v = {id=400, element=true}\n"
          "assert(getVehicleDoorState(v, 0) == 2 and getVehicleDoorState(v, 3) == 4)\n"
          "local fl, rl, fr, rr = getVehicleWheelStates(v)\n"
          "assert(fl == 0 and rl == 1 and fr == 0 and rr == 0)\n"
          "assert(getVehiclePanelState(v, 6) == 3)\n"
          "assert(getVehicleLightState(v, 2) == 1 and getVehicleLightState(v, 0) == 0)");

    // NaN z in VEHICLE_RESYNC rejected.
    Pkt nanResync(PktId::VehicleResync);
    nanResync.Id(400).Pos(0.f, 0.f, std::numeric_limits<float>::quiet_NaN());
    Check(!f.Send(nanResync), "VEHICLE_RESYNC rejects NaN");
}

void TestExplosionFireProjectile() {
    Fixture f;
    ServerWorld::SetLocalPlayer(10);
    ServerWorld::NotePlayerSkin(20, 7);
    ServerWorld::NoteElementPosition(20, 10.f, 20.f, 30.f);
    ServerWorld::NoteVehicle(500, 411);
    ServerWorld::NoteElementPosition(500, 100.f, 200.f, 10.f);

    f.Lua("expLog = {}\n"
          "vehExpLog = {}\n"
          "projLog = {}\n"
          "addEventHandler('onClientExplosion', root, function(x, y, z, t)\n"
          "  expLog[#expLog + 1] = {source.id, x, y, z, t}\n"
          "end)\n"
          "addEventHandler('onClientVehicleExplode', root, function(withExp)\n"
          "  vehExpLog[#vehExpLog + 1] = {source.id, withExp}\n"
          "end)\n"
          "addEventHandler('onClientProjectileCreation', root, function(creator)\n"
          "  projLog[#projLog + 1] = {source.id, creator and creator.id or 0}\n"
          "end)");

    // 1. Explosion with creator 20 and origin 20 (offset added to 10, 20, 30 -> 15, 25, 32).
    Pkt exp1(PktId::Explosion);
    exp1.Bit(true).Id(20).Compressed(30, 2)
        .Bit(true).Id(20).Bit(false)
        .Pos(5.f, 5.f, 2.f)
        .Bits(0, 4);  // EXP_TYPE_GRENADE
    Check(f.Send(exp1), "EXPLOSION grenade decoded");

    // 2. Vehicle explosion (EXP_TYPE_CAR = 4) with blowVehicleWithoutExplosion = true -> withExplosion == false.
    Pkt exp2(PktId::Explosion);
    exp2.Bit(false)
        .Bit(true).Id(500).Bit(true).Bit(true)
        .Pos(0.f, 0.f, 0.f)
        .Bits(4, 4);  // EXP_TYPE_CAR
    Check(f.Send(exp2), "EXPLOSION car decoded");
    f.Pump();

    // 3. Creator in different dimension -> explosion cancelled, onClientExplosion not fired.
    ServerWorld::NoteElementDimension(20, 7);
    Pkt exp3(PktId::Explosion);
    exp3.Bit(true).Id(20).Compressed(10, 2).Bit(false).Pos(1.f, 2.f, 3.f).Bits(0, 4);
    Check(f.Send(exp3), "EXPLOSION dim mismatch decoded");
    f.Pump();
    ServerWorld::NoteElementDimension(20, 0);
    f.Lua("assert(#expLog == 2, 'dim-mismatch suppressed third explosion')\n"
          "assert(expLog[1][1] == 20 and math.abs(expLog[1][2] - 15) < 0.1 and math.abs(expLog[1][3] - 25) < 0.1)\n"
          "assert(#vehExpLog == 1 and vehExpLog[1][1] == 500 and vehExpLog[1][2] == false)\n"
          "assert(isVehicleBlown({id=500, element=true}) == true)\n"
          "assert(getElementHealth({id=500, element=true}) == 0)");

    // FIRE (38): valid and malformed.
    Pkt fire(PktId::Fire);
    fire.Id(20).Compressed(20, 2).F(1.f).F(2.f).F(3.f).F(1.8f);
    Check(f.Send(fire), "FIRE decoded");
    Pkt badFire(PktId::Fire);
    badFire.Id(20).Compressed(20, 2).F(1.f).F(std::numeric_limits<float>::infinity()).F(3.f).F(1.f);
    Check(!f.Send(badFire), "FIRE rejects infinity");

    // PROJECTILE (39): grenade (16), homing rocket (20) with target, flare (58).
    Pkt proj1(PktId::Projectile);
    proj1.Bit(true).Id(20).Compressed(15, 2)
        .Bit(true).Id(20)
        .Pos(1.f, 2.f, 0.5f)
        .Bits(16, 6).U16(0)
        .Float7_17(0.75f).Vel(0.5f, 0.5f, 0.2f);
    Check(f.Send(proj1), "PROJECTILE grenade decoded");

    Pkt proj2(PktId::Projectile);
    proj2.Bit(true).Id(20).Compressed(15, 2)
        .Bit(false)
        .Pos(10.f, 20.f, 30.f)
        .Bits(20, 6).U16(0)
        .Bit(true).Id(500)
        .Vel(1.f, 0.f, 0.f)
        .F(0.f).F(0.f).F(0.f);
    Check(f.Send(proj2), "PROJECTILE rocket_hs decoded");

    Pkt proj3(PktId::Projectile);
    proj3.Bit(true).Id(20).Compressed(10, 2).Bit(false).Pos(5.f, 6.f, 7.f).Bits(58, 6).U16(0);
    Check(f.Send(proj3), "PROJECTILE flare decoded");

    // Truncated grenade (missing force + velocity) rejected.
    Pkt badProj(PktId::Projectile);
    badProj.Bit(true).Id(20).Compressed(10, 2).Bit(false).Pos(1.f, 2.f, 3.f).Bits(16, 6).U16(0);
    Check(!f.Send(badProj), "PROJECTILE truncated grenade rejected");

    // In headless host builds without libGTASA.so, Projectiles::Create returns 0 (no fake projectile).
    // Pumping verifies the queued creation lambda runs cleanly without crashing.
    f.Pump();
    f.Lua("assert(#projLog == 0, 'headless host creates no fake native projectile')");
}

void TestPickups() {
    Fixture f;
    AddServerPickup(f.handler, 601, 1240, true, 1.f, 2.f, 3.f);
    AddServerPickup(f.handler, 602, 1242, true, 4.f, 5.f, 6.f);

    Pkt hs(PktId::PickupHideShow);
    hs.Bit(false).Id(601).Compressed(1242, 2).Id(602).Compressed(1240, 2);
    Check(f.Send(hs), "PICKUP_HIDESHOW multi-entry decoded");

    bool vis1 = true, vis2 = true;
    int mod1 = 0, mod2 = 0;
    Check(ServerWorld::CopyPickupState(601, vis1, mod1) && !vis1 && mod1 == 1242, "pickup 601 hidden & model updated");
    Check(ServerWorld::CopyPickupState(602, vis2, mod2) && !vis2 && mod2 == 1240, "pickup 602 hidden & model updated");

    // PICKUP_HIT_CONFIRM: desktop passes bHide directly to SetVisible(bHide).
    Pkt hit(PktId::PickupHitConfirm);
    hit.Id(601).Bit(true).Bit(true);
    Check(f.Send(hit), "PICKUP_HIT_CONFIRM decoded");
    Check(ServerWorld::CopyPickupState(601, vis1, mod1) && vis1, "pickup 601 visibility updated by hit confirm");
}

void TestVehicleSpawnAndTrailer() {
    Fixture f;
    ServerWorld::NoteVehicle(700, 515);  // tractor
    ServerWorld::NoteVehicle(701, 435);  // trailer

    f.Lua("evLog = {}\n"
          "addEventHandler('onClientTrailerAttach', root, function(veh) evLog[#evLog+1] = {'attach', source.id, veh.id} end)\n"
          "addEventHandler('onClientTrailerDetach', root, function(veh) evLog[#evLog+1] = {'detach', source.id, veh.id} end)\n"
          "addEventHandler('onClientVehicleRespawn', root, function() evLog[#evLog+1] = {'respawn', source.id} end)");

    // Attach trailer 701 to vehicle 700.
    Pkt att(PktId::VehicleTrailer);
    att.Id(700).Id(701).Bit(true).Pos(20.f, 30.f, 5.f).RotDeg(0.f, 0.f, 180.f).ZeroVel();
    Check(f.Send(att), "VEHICLE_TRAILER attach decoded");
    f.Pump();

    ServerWorld::ActorSpawn tr;
    Check(ServerWorld::CopyVisual(701, tr) && Near(tr.x, 20.0) && Near(tr.y, 30.0) &&
              Near(tr.heading, 180.0 * (3.14159265 / 180.0), 0.01),
          "trailer pose updated on attach");
    f.Lua("local t = {id=700, element=true}; local tr = {id=701, element=true}\n"
          "local rx, ry, rz = getElementRotation(tr)\n"
          "assert(math.abs(rz - 180) < 0.1)\n"
          "assert(getVehicleTowedByVehicle(t).id == 701)\n"
          "assert(getVehicleTowingVehicle(tr).id == 700)\n"
          "assert(#evLog == 1 and evLog[1][1] == 'attach' and evLog[1][2] == 701 and evLog[1][3] == 700)");

    // Mark trailer blown + damaged, then VEHICLE_SPAWN (57) should fix it, detach towedBy, set pose/colors, fire respawn.
    Script::VehicleApplyBlownState(701, true);
    Pkt sp(PktId::VehicleSpawn);
    sp.Id(701).U8(9).F(100.f).F(200.f).F(15.f).F(1.f).F(2.f).F(90.f)
        .Bits(1, 2)  // 2 RGB colors (ucNumColors = 1 -> 0..1)
        .U8(10).U8(20).U8(30)
        .U8(40).U8(50).U8(60);
    Check(f.Send(sp), "VEHICLE_SPAWN decoded");
    f.Pump();

    Check(ServerWorld::SyncTimeContext(701) == 9, "VEHICLE_SPAWN updated syncTimeContext");
    Check(ServerWorld::CopyVisual(701, tr) && Near(tr.x, 100.0) && Near(tr.y, 200.0) && Near(tr.z, 15.0) &&
              Near(tr.health, 1000.0) && tr.vehicleColors.has_value() && tr.vehicleColors->rgb[0][0] == 10 &&
              tr.vehicleColors->rgb[1][2] == 60,
          "VEHICLE_SPAWN updated pose, health and colors");
    f.Lua("local t = {id=700, element=true}; local tr = {id=701, element=true}\n"
          "local rx, ry, rz = getElementRotation(tr)\n"
          "assert(math.abs(rx - 1) < 0.1 and math.abs(ry - 2) < 0.1 and math.abs(rz - 90) < 0.1)\n"
          "assert(isVehicleBlown(tr) == false)\n"
          "assert(getVehicleTowingVehicle(tr) == false and getVehicleTowedByVehicle(t) == false)\n"
          "assert(#evLog == 2 and evLog[2][1] == 'respawn' and evLog[2][2] == 701)");

    // Re-attach then explicitly detach via VEHICLE_TRAILER.
    Check(f.Send(att), "VEHICLE_TRAILER re-attach");
    Pkt det(PktId::VehicleTrailer);
    det.Id(700).Id(701).Bit(false);
    Check(f.Send(det), "VEHICLE_TRAILER detach decoded");
    f.Pump();
    f.Lua("local t = {id=700, element=true}; local tr = {id=701, element=true}\n"
          "assert(getVehicleTowedByVehicle(t) == false and getVehicleTowingVehicle(tr) == false)\n"
          "assert(#evLog == 4 and evLog[4][1] == 'detach' and evLog[4][2] == 701 and evLog[4][3] == 700)");

    // Self-attach packet is ignored cleanly and many distinct trailer attaches survive bucket rehashes.
    Pkt selfAtt(PktId::VehicleTrailer);
    selfAtt.Id(700).Id(700).Bit(true).Pos(0.f, 0.f, 0.f).RotDeg(0.f, 0.f, 0.f).ZeroVel();
    Check(f.Send(selfAtt), "VEHICLE_TRAILER self-attach accepted as no-op");
    f.Pump();
    f.Lua("local t = {id=700, element=true}\n"
          "assert(getVehicleTowedByVehicle(t) == false and #evLog == 4)");
    for (uint32_t i = 0; i < 64; ++i) {
        const uint32_t a = 710u + i * 2u;
        const uint32_t b = 711u + i * 2u;
        ServerWorld::NoteVehicle(a, 515);
        ServerWorld::NoteVehicle(b, 435);
        Pkt pair(PktId::VehicleTrailer);
        pair.Id(a).Id(b).Bit(true).Pos(1.f, 2.f, 3.f).RotDeg(0.f, 0.f, 0.f).ZeroVel();
        Check(f.Send(pair), "VEHICLE_TRAILER rehash pair attach");
    }
    f.Lua("assert(getVehicleTowedByVehicle({id=710, element=true}).id == 711)\n"
          "assert(getVehicleTowingVehicle({id=837, element=true}).id == 836)");
}

void TestObjectSync() {
    Fixture f;
    AddServerObject(f.handler, 800, 1337, 1.f, 2.f, 3.f);

    // OBJECT_STARTSYNC (86): sets hosted and health, does not overwrite position.
    Pkt start(PktId::ObjectStartSync);
    start.Id(800).Bit(true).Pos(99.f, 99.f, 99.f).RotRad(1.f, 1.f, 1.f).ZeroVel().ZeroVel()
        .FloatBits(512.f, 11, 0.f, 1023.5f);
    Check(f.Send(start), "OBJECT_STARTSYNC decoded");
    Check(ServerWorld::ObjectSyncHosted(800), "OBJECT_STARTSYNC marked object hosted");
    float ox = 0, oy = 0, oz = 0;
    Check(ServerWorld::ElementPose(800, ox, oy, oz) && Near(ox, 1.0) && Near(oy, 2.0) && Near(oz, 3.0),
          "OBJECT_STARTSYNC kept existing pose");

    // OBJECT_STOPSYNC (87)
    Pkt stop(PktId::ObjectStopSync);
    stop.Id(800);
    Check(f.Send(stop), "OBJECT_STOPSYNC decoded");
    Check(!ServerWorld::ObjectSyncHosted(800), "OBJECT_STOPSYNC cleared hosted");

    // OBJECT_SYNC (88): pos + rot + health (flags = 0x07), context = 0.
    Pkt sync(PktId::ObjectSync);
    sync.Id(800).U8(0).Bits(0x07u, 5).Pos(42.5f, -18.25f, 9.5f).RotRad(0.1f, 0.2f, 0.5f)
        .FloatBits(777.5f, 11, 0.f, 1023.5f);
    Check(f.Send(sync), "OBJECT_SYNC decoded");
    f.Pump();

    Check(ServerWorld::ElementPose(800, ox, oy, oz) && Near(ox, 42.5) && Near(oy, -18.25) && Near(oz, 9.5),
          "OBJECT_SYNC updated ServerWorld pose");
    float pos[3] = {}, rot[3] = {}, scale[3] = {};
    bool moving = false;
    Check(Script::CopyObjectState(800, pos, rot, scale, moving) && Near(pos[0], 42.5) && Near(rot[2], 0.5, 0.01),
          "OBJECT_SYNC updated Lua object state");

    // Stale syncTimeContext must be ignored.
    ServerWorld::SetSyncTimeContext(800, 3);
    Pkt stale(PktId::ObjectSync);
    stale.Id(800).U8(2).Bits(0x01u, 5).Pos(999.f, 999.f, 999.f);
    Check(f.Send(stale), "OBJECT_SYNC stale context consumed");
    f.Pump();
    Check(ServerWorld::ElementPose(800, ox, oy, oz) && Near(ox, 42.5), "OBJECT_SYNC ignored stale context");
}

void TestLatentTransferAndPedTask() {
    Fixture f;
    AddServerPickup(f.handler, 900, 1240, false, 0.f, 0.f, 0.f);

    // Build an inner PICKUP_HIT_CONFIRM body (id=900, hide=true, playSound=false).
    Pkt inner;
    inner.Id(900).Bit(true).Bit(false);
    const uint32_t innerBits = static_cast<uint32_t>(inner.w.GetBitLength());
    std::vector<uint8_t> payload;
    payload.push_back(PktId::PickupHitConfirm);
    payload.resize(5);
    std::memcpy(payload.data() + 1, &innerBits, 4);
    payload.insert(payload.end(), inner.w.GetData(), inner.w.GetData() + inner.w.GetByteLength());

    // Split payload across HEAD (3 bytes), middle chunk (2 bytes), and TAIL (rest).
    const size_t cut1 = 3;
    const size_t cut2 = 5;
    Pkt head(PktId::LatentTransfer);
    head.Bits(42, 15).Bit(true).U8(0)  // FLAG_HEAD
        .U16(1)                         // CATEGORY_PACKET
        .U32(static_cast<uint32_t>(payload.size()))
        .U32(50000)
        .U16(0xFFFFu)
        .AlignByte()
        .U16(static_cast<uint16_t>(cut1))
        .Bytes(payload.data(), cut1);
    Check(f.Send(head), "LATENT_TRANSFER HEAD");

    Pkt mid(PktId::LatentTransfer);
    mid.Bits(42, 15).Bit(false).AlignByte().U16(static_cast<uint16_t>(cut2 - cut1))
        .Bytes(payload.data() + cut1, cut2 - cut1);
    Check(f.Send(mid), "LATENT_TRANSFER body chunk");

    Pkt tail(PktId::LatentTransfer);
    tail.Bits(42, 15).Bit(true).U8(1)  // FLAG_TAIL
        .AlignByte()
        .U16(static_cast<uint16_t>(payload.size() - cut2))
        .Bytes(payload.data() + cut2, payload.size() - cut2);
    Check(f.Send(tail), "LATENT_TRANSFER TAIL reassembled and dispatched");

    bool vis = false;
    int model = 0;
    Check(ServerWorld::CopyPickupState(900, vis, model) && vis, "LATENT_TRANSFER dispatched inner PICKUP_HIT_CONFIRM");

    // CANCEL resets active transfer cleanly, and huge finalSize is rejected cleanly.
    Pkt h2(PktId::LatentTransfer);
    h2.Bits(77, 15).Bit(true).U8(0).U16(1).U32(100).U32(5000).U16(0xFFFFu).AlignByte().U16(0);
    Check(f.Send(h2), "LATENT_TRANSFER second HEAD");
    Pkt cancel(PktId::LatentTransfer);
    cancel.Bits(77, 15).Bit(true).U8(2).AlignByte().U16(0);
    Check(f.Send(cancel), "LATENT_TRANSFER CANCEL");
    Pkt huge(PktId::LatentTransfer);
    huge.Bits(78, 15).Bit(true).U8(0).U16(1).U32(200u * 1024u * 1024u).U32(5000).U16(0xFFFFu).AlignByte().U16(0);
    Check(!f.Send(huge), "LATENT_TRANSFER rejects >100MB finalSize");

    // Nested LATENT_TRANSFER inside LATENT_TRANSFER is rejected cleanly.
    Pkt innerLatent;
    innerLatent.Bits(99, 15).Bit(true).U8(0).U16(1).U32(10).U32(5000).U16(0xFFFFu).AlignByte().U16(0);
    const uint32_t nestedBits = static_cast<uint32_t>(innerLatent.w.GetBitLength());
    std::vector<uint8_t> nestedPayload;
    nestedPayload.push_back(PktId::LatentTransfer);
    nestedPayload.resize(5);
    std::memcpy(nestedPayload.data() + 1, &nestedBits, 4);
    nestedPayload.insert(nestedPayload.end(), innerLatent.w.GetData(),
                         innerLatent.w.GetData() + innerLatent.w.GetByteLength());
    Pkt nestHead(PktId::LatentTransfer);
    nestHead.Bits(79, 15).Bit(true).U8(0).U16(1)
        .U32(static_cast<uint32_t>(nestedPayload.size())).U32(5000).U16(0xFFFFu)
        .AlignByte().U16(0);
    Check(f.Send(nestHead), "LATENT_TRANSFER nested outer HEAD");
    Pkt nestTail(PktId::LatentTransfer);
    nestTail.Bits(79, 15).Bit(true).U8(1).AlignByte()
        .U16(static_cast<uint16_t>(nestedPayload.size()))
        .Bytes(nestedPayload.data(), nestedPayload.size());
    Check(!f.Send(nestTail), "LATENT_TRANSFER rejects nested inner LATENT_TRANSFER");

    // Mismatched id and bitSize mismatch are rejected cleanly.
    Pkt badBits;
    badBits.Id(900).Bit(true).Bit(false);
    const uint32_t wrongBitLen = static_cast<uint32_t>(badBits.w.GetBitLength()) + 16u;
    std::vector<uint8_t> badPayload;
    badPayload.push_back(PktId::PickupHitConfirm);
    badPayload.resize(5);
    std::memcpy(badPayload.data() + 1, &wrongBitLen, 4);
    badPayload.insert(badPayload.end(), badBits.w.GetData(), badBits.w.GetData() + badBits.w.GetByteLength());
    Pkt badHead(PktId::LatentTransfer);
    badHead.Bits(80, 15).Bit(true).U8(0).U16(1)
        .U32(static_cast<uint32_t>(badPayload.size())).U32(5000).U16(0xFFFFu)
        .AlignByte().U16(0);
    Check(f.Send(badHead), "LATENT_TRANSFER bad-bits HEAD");
    Pkt wrongIdMid(PktId::LatentTransfer);
    wrongIdMid.Bits(81, 15).Bit(false).AlignByte().U16(0);
    Check(!f.Send(wrongIdMid), "LATENT_TRANSFER rejects wrong transfer id");
    Pkt badTail(PktId::LatentTransfer);
    badTail.Bits(80, 15).Bit(true).U8(1).AlignByte()
        .U16(static_cast<uint16_t>(badPayload.size()))
        .Bytes(badPayload.data(), badPayload.size());
    Check(!f.Send(badTail), "LATENT_TRANSFER rejects bitsUsed/buffer mismatch");

    // PED_TASK (101): TASK_SIMPLE_BE_HIT (1008) valid and truncated.
    Pkt task(PktId::PedTask);
    task.Id(20).U16(1008).Id(10).U8(3).U8(1).U8(24);
    Check(f.Send(task), "PED_TASK BE_HIT decoded");
    Pkt badTask(PktId::PedTask);
    badTask.Id(20).U16(1008).Id(10);
    Check(!f.Send(badTask), "PED_TASK BE_HIT truncated rejected");
}

void TestLocalWastedAndGuiFixes() {
    Fixture f;
    ServerWorld::SetLocalPlayer(10);
    ServerWorld::NotePlayerSkin(10, 0);
    ServerWorld::NotePlayerSkin(20, 7);

    // 1. Local PLAYER_WASTED (27) invokes NoteLocalWasted and fires onClientPlayerWasted.
    f.Lua("localWastedLog = {}\n"
          "addEventHandler('onClientPlayerWasted', root, function(killer, weapon, bodypart, stealth)\n"
          "  localWastedLog[#localWastedLog + 1] = {source.id, killer and killer.id or 0, weapon, bodypart, stealth}\n"
          "end)");
    Pkt localWasted(PktId::PlayerWasted);
    localWasted.Id(10).Id(20).Bits(31, 6).Bits(6, 3).Bit(false).U8(2).Compressed(0, 4).Compressed(0, 4);
    Check(f.Send(localWasted), "local PLAYER_WASTED decoded");
    f.Lua("assert(#localWastedLog == 1)\n"
          "assert(localWastedLog[1][1] == 10 and localWastedLog[1][2] == 20)\n"
          "assert(localWastedLog[1][3] == 31 and localWastedLog[1][4] == 9 and localWastedLog[1][5] == false)");

    // 2. guiCreateStaticImage emits real MtaDxView 'I' bitmap draw line + guiStaticImageGetNativeSize reads PNG dims.
    namespace fs = std::filesystem;
    const fs::path cacheDir = fs::temp_directory_path() / "neon_gui_staticimage_test";
    std::error_code ec;
    fs::remove_all(cacheDir, ec);
    fs::create_directories(cacheDir / "uimod", ec);
    // Minimal PNG signature + IHDR chunk (width=16, height=12) — sufficient for ImageSize().
    const uint8_t pngHeader[24] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,
        0x00, 0x00, 0x00, 0x0D, 'I', 'H', 'D', 'R',
        0x00, 0x00, 0x00, 16,   0x00, 0x00, 0x00, 12,
    };
    const uint8_t pngHeader2[24] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,
        0x00, 0x00, 0x00, 0x0D, 'I', 'H', 'D', 'R',
        0x00, 0x00, 0x00, 32,   0x00, 0x00, 0x00, 24,
    };
    {
        std::ofstream out(cacheDir / "uimod" / "logo.png", std::ios::binary);
        out.write(reinterpret_cast<const char*>(pngHeader), sizeof(pngHeader));
    }
    {
        std::ofstream out(cacheDir / "uimod" / "alt.png", std::ios::binary);
        out.write(reinterpret_cast<const char*>(pngHeader2), sizeof(pngHeader2));
    }
    Net::HttpDownloader::SetResourceCacheRoot(cacheDir.string());
    Net::ResourceStartInfo resInfo;
    resInfo.name = "uimod";
    resInfo.resourceId = 55;
    resInfo.entityId = 0x5550;
    resInfo.dynamicEntityId = 0x5551;
    resInfo.noClientCacheScripts = 1;
    resInfo.startCounter = 1;
    Script::ActiveVmOnResourceStart(resInfo);
    const std::string resScript =
        "img = guiCreateStaticImage(10, 20, 64, 48, 'logo.png', false)\n"
        "assert(isElement(img))\n"
        "local w, h = guiStaticImageGetNativeSize(img)\n"
        "assert(w == 16 and h == 12, 'native size 16x12')\n"
        "local reloaded = false\n"
        "addEventHandler('onClientRender', root, function()\n"
        "  if reloaded then return end\n"
        "  reloaded = true\n"
        "  assert(guiStaticImageLoadImage(img, 'alt.png') == true)\n"
        "  local w2, h2 = guiStaticImageGetNativeSize(img)\n"
        "  assert(w2 == 32 and h2 == 24, 'reloaded native size 32x24')\n"
        "end)\n";
    uLongf packedLen = compressBound(resScript.size());
    std::vector<uint8_t> packed(packedLen);
    compress2(packed.data(), &packedLen, reinterpret_cast<const Bytef*>(resScript.data()), resScript.size(),
              Z_DEFAULT_COMPRESSION);
    packed.resize(packedLen);
    const uint32_t origLen = static_cast<uint32_t>(resScript.size());
    std::vector<uint8_t> item = {static_cast<uint8_t>(origLen >> 24), static_cast<uint8_t>(origLen >> 16),
                                 static_cast<uint8_t>(origLen >> 8), static_cast<uint8_t>(origLen)};
    item.insert(item.end(), packed.begin(), packed.end());
    std::vector<uint8_t> scriptPkt = {55, 0, 1, 0};
    const uint32_t itemLen = static_cast<uint32_t>(item.size());
    for (int i = 0; i < 4; ++i) scriptPkt.push_back(static_cast<uint8_t>(itemLen >> (8 * i)));
    scriptPkt.insert(scriptPkt.end(), item.begin(), item.end());
    Check(Script::ActiveVmFeedScripts(scriptPkt.data(), scriptPkt.size(), scriptPkt.size() * 8),
          "uimod script fed");
    Script::ActiveVmPulseResources();

    std::string draws;
    Script::GuiAppendDraws(draws);
    Check(draws.find("I 10.0 20.0 64.0 48.0 0.0 0.0 -1.0 -1.0 4294967295 0.0 0.0 0.0 ") != std::string::npos &&
          draws.find("logo.png") != std::string::npos,
          "guiCreateStaticImage emits MtaDxView 'I' bitmap draw line");
    Check(draws.find("T 10.0 20.0") == std::string::npos, "guiCreateStaticImage does not draw filename as text");

    // Pump onClientRender so uimod reloads img -> alt.png and verifies 32x24 native size.
    const std::string pumpedFrame = Script::ActiveVmPump();
    Check(pumpedFrame.find("alt.png") != std::string::npos, "guiStaticImageLoadImage updates drawn file");

    // 3. guiCreateScrollPane offsets child screen boxes and clips children scrolled out of view.
    f.Lua("pane = guiCreateScrollPane(0, 0, 100, 100, false)\n"
          "topLbl = guiCreateLabel(0, 0, 100, 30, 'TOP_ROW', false, pane)\n"
          "botLbl = guiCreateLabel(0, 150, 100, 30, 'BOT_ROW', false, pane)");
    draws.clear();
    Script::GuiAppendDraws(draws);
    Check(draws.find("TOP_ROW") != std::string::npos && draws.find("BOT_ROW") == std::string::npos,
          "gui-scrollpane scroll=0 shows top child and clips bottom child");

    f.Lua("assert(guiScrollPaneSetVerticalScrollPosition(pane, 100) == true)");
    draws.clear();
    Script::GuiAppendDraws(draws);
    Check(draws.find("TOP_ROW") == std::string::npos && draws.find("BOT_ROW") != std::string::npos,
          "gui-scrollpane scroll=100 clips top child and reveals bottom child");
    fs::remove_all(cacheDir, ec);
}

void TestRemainingPacketsAndTextItems() {
    Fixture f;
    ServerWorld::NotePlayerNick(700, "OldName");
    f.Lua("nickEvents = {}; consoleEvents = {}; debugEvents = {}\n"
          "addEventHandler('onClientPlayerChangeNick', root, function(oldN, newN) nickEvents[#nickEvents + 1] = oldN .. '->' .. newN end)\n"
          "addEventHandler('onClientConsole', root, function(txt) consoleEvents[#consoleEvents + 1] = txt end)\n"
          "addEventHandler('onClientDebugMessage', root, function(msg, lvl, file, line, r, g, b) "
          "debugEvents[#debugEvents + 1] = lvl .. ':' .. r .. ',' .. g .. ',' .. b .. ':' .. msg end)");

    // 1. PACKET_ID_PLAYER_CHANGE_NICK (28)
    Pkt nick(PktId::PlayerChangeNick);
    nick.Id(700).Bytes(reinterpret_cast<const uint8_t*>("NewName"), 7);
    Check(f.Send(nick), "PLAYER_CHANGE_NICK accepted");
    f.Pump();
    std::string storedNick;
    Check(ServerWorld::CopyPlayerNick(700, storedNick) && storedNick == "NewName", "PLAYER_CHANGE_NICK updated ServerWorld nick");
    f.Lua("assert(#nickEvents == 1 and nickEvents[1] == 'OldName->NewName', 'onClientPlayerChangeNick fired')");

    // 2. PACKET_ID_PLAYER_STATS (29)
    Pkt stats(PktId::PlayerStats);
    stats.Id(ServerWorld::LocalPlayer()).Compressed16(1).U16(24).F32(569.0f);
    Check(f.Send(stats), "PLAYER_STATS accepted");
    f.Pump();
    f.Lua("assert(math.abs(getPedStat(localPlayer, 24) - 569.0) < 0.01, 'getPedStat updated from PLAYER_STATS')");

    // 3. DETONATE_SATCHELS (40) & DESTROY_SATCHELS (41)
    Pkt det(PktId::DetonateSatchels);
    det.Id(700).Compressed16(25);
    Check(f.Send(det), "DETONATE_SATCHELS accepted");
    Pkt des(PktId::DestroySatchels);
    des.Id(700);
    Check(f.Send(des), "DESTROY_SATCHELS accepted");

    // 4. CONSOLE_ECHO (44) & DEBUG_ECHO (45)
    Pkt con(PktId::ConsoleEcho);
    con.Bytes(reinterpret_cast<const uint8_t*>("Server notice"), 13);
    Check(f.Send(con), "CONSOLE_ECHO accepted");
    Pkt dbg(PktId::DebugEcho);
    dbg.U8(0).U8(10).U8(20).U8(30).Bytes(reinterpret_cast<const uint8_t*>("Custom debug"), 12);
    Check(f.Send(dbg), "DEBUG_ECHO accepted");
    f.Pump();
    f.Lua("assert(#consoleEvents == 1 and consoleEvents[1] == 'Server notice', 'onClientConsole fired')");
    f.Lua("assert(#debugEvents == 1 and debugEvents[1] == '0:10,20,30:Custom debug', 'onClientDebugMessage fired')");

    // 5. VOICE_END (72)
    Pkt ve(PktId::VoiceEnd);
    ve.Id(700);
    Check(f.Send(ve), "VOICE_END accepted");

    // 6. TEXT_ITEM (78): create + DX render + delete
    Pkt ti(PktId::TextItem);
    ti.Compressed32(42).Bit(false)
        .F32(0.5f).F32(0.25f).F32(2.0f)
        .U8(255).U8(200).U8(50).U8(255)
        .U8(1).U8(180)
        .Compressed16(11)
        .Bytes(reinterpret_cast<const uint8_t*>("ROUND START"), 11);
    Check(f.Send(ti), "TEXT_ITEM create accepted");
    Check(CorePackets::ServerTextItemCount() == 1, "TEXT_ITEM stored");
    const std::string dxFrame = Script::ActiveVmPump(true);
    Check(dxFrame.find("ROUND START") != std::string::npos, "TEXT_ITEM emitted into DX frame");

    Pkt tiDel(PktId::TextItem);
    tiDel.Compressed32(42).Bit(true);
    Check(f.Send(tiDel), "TEXT_ITEM delete accepted");
    Check(CorePackets::ServerTextItemCount() == 0, "TEXT_ITEM deleted");

    // 7. CHAT_CLEAR (105) & SERVER_INFO_SYNC (106)
    Pkt cc(PktId::ChatClear);
    Check(f.Send(cc), "CHAT_CLEAR accepted");
    Pkt sis(PktId::ServerInfoSync);
    sis.U8(1).U32(256);
    Check(f.Send(sis), "SERVER_INFO_SYNC accepted");
    Check(ServerWorld::MaxPlayers() == 256, "SERVER_INFO_SYNC updated MaxPlayers");
}

void TestPostJoinInboundAndOutboundPackets() {
    Fixture f;
    ServerWorld::NotePlayerNick(701, "Runner");
    f.Lua("assert(EngineStreaming ~= nil, 'EngineStreaming static OOP class exists')");

    // 1. PACKET_ID_PACKET_PROGRESS (8)
    Pkt prog(PktId::PacketProgress);
    prog.U32(3).U32(10).U32(1400).U8(149);
    Check(f.Send(prog), "PACKET_PROGRESS accepted");
    const auto pp = CorePackets::LastPartialPacketProgress();
    Check(pp.partCount == 3 && pp.partTotal == 10 && pp.partLength == 1400, "PACKET_PROGRESS fields stored");

    // 2. PACKET_ID_SERVER_DISCONNECTED (23)
    Pkt disc(PktId::ServerDisconnected);
    disc.Bits(17, 5);  // KICK
    const std::string kicker = "Admin";
    disc.U16(static_cast<uint16_t>(kicker.size())).Bytes(reinterpret_cast<const uint8_t*>(kicker.data()), kicker.size());
    disc.U16(0);  // trouble link
    Check(f.Send(disc), "SERVER_DISCONNECTED accepted");
    const auto dr = CorePackets::LastDisconnectRecord();
    Check(dr.received && dr.type == 17 && dr.reason == "Admin", "SERVER_DISCONNECTED parsed");

    // 3. PACKET_ID_RETURN_SYNC (36) — vehicle form
    Pkt rs(PktId::ReturnSync);
    rs.Bit(true).Pos(100.0f, -200.0f, 15.5f).RotDeg(10.0f, 20.0f, 90.0f);
    Check(f.Send(rs), "RETURN_SYNC accepted");
    const auto rsr = CorePackets::LastReturnSyncRecord();
    Check(rsr.valid && rsr.inVehicle && std::fabs(rsr.x - 100.0f) < 0.05f && std::fabs(rsr.rotZ - 90.0f) < 0.2f,
          "RETURN_SYNC vehicle pose parsed");

    // 4. PACKET_ID_MAP_INFO (46) — full 0x0030 wire sequence
    Pkt mi(PktId::MapInfo);
    mi.U8(7).U8(9).U8(0xFF)          // weather 7, no blend
        .Bit(true).U8(10).U8(20).U8(30).U8(40).U8(50).U8(60)  // sky gradient
        .Bit(false)                  // no heat haze
        .U8(14).U8(30)               // clock 14:30
        .Compressed32(5000)          // minute duration
        .Bits(0x07u, 3)              // nametags + radar + clouds
        .F32(0.012f)                 // gravity
        .Bit(false).F32(1.25f)       // non-default gamespeed
        .F32(1.5f)                   // wave height
        .F32(0.0f).Bit(false).Bit(false)  // water levels
        .Compressed16(60);           // fps limit
    for (int i = 0; i < 50; ++i) mi.Bit(i == 2);  // garage 2 open
    mi.Bits(0x001u, 10)              // funBugs: quickreload (10 bits at 0x0030)
        .Bits(0x00001u, 20)          // world special properties: hovercars
        .F32(150.0f)                 // jetpack max height
        .Bit(true).U8(1).U8(2).U8(3).U8(200)  // water color
        .Bit(false)                  // interior sounds off
        .Bit(true).F32(0.75f)        // rain level
        .Bit(true).U32(5)            // moon size
        .Bit(true).F32(2.5f)         // sun size
        .Bit(false)                  // sun color
        .Bit(false)                  // wind velocity
        .Bit(true).F32(1200.0f)      // far clip
        .Bit(true).F32(450.0f)       // fog distance
        .F32(950.0f).F32(2.2f);      // aircraft max height & velocity
    // Desktop CPacketHandler.cpp:2712-2817 tail: jetpack weapons (1..21, 22..42, 22..32, 43..46),
    // no weapon property blocks, no building removals, occlusions=true.
    for (int w = 1; w < 22; ++w) mi.Bit(false);
    for (int w = 22; w <= 42; ++w) mi.Bit(false).Bit(w == 22 || w == 28 || w == 32);
    for (int w = 22; w <= 32; ++w) mi.Bit(false).Bit(w == 22 || w == 28 || w == 32);
    for (int w = 43; w <= 46; ++w) mi.Bit(false);
    mi.Bit(false)                    // no building removals
        .Bit(true);                  // occlusions enabled
    Check(f.Send(mi), "MAP_INFO (0x0030) decoded");
    f.Pump();
    f.Lua("assert(getWeather() == 7, 'map info weather')\n"
          "assert(math.abs(getGravity() - 0.012) < 0.0005, 'map info gravity')\n"
          "assert(math.abs(getGameSpeed() - 1.25) < 0.001, 'map info gamespeed')\n"
          "assert(getFPSLimit() == 60, 'map info fps')\n"
          "assert(isGarageOpen(2) == true and isGarageOpen(3) == false, 'map info garages')\n"
          "assert(isWorldSpecialPropertyEnabled('hovercars') == true, 'map info world special prop')\n"
          "assert(math.abs(getFarClipDistance() - 1200.0) < 0.1, 'map info far clip')\n"
          "assert(math.abs(getFogDistance() - 450.0) < 0.1, 'map info fog')");

    // 5. PACKET_ID_UPDATE_INFO (89)
    Pkt ui(PktId::UpdateInfo);
    const std::string uType = "optional", uData = "2.0.1";
    ui.U16(static_cast<uint16_t>(uType.size())).Bytes(reinterpret_cast<const uint8_t*>(uType.data()), uType.size());
    ui.U16(static_cast<uint16_t>(uData.size())).Bytes(reinterpret_cast<const uint8_t*>(uData.data()), uData.size());
    Check(f.Send(ui), "UPDATE_INFO accepted");
    const auto uir = CorePackets::LastUpdateInfoRecord();
    Check(uir.received && uir.type == "optional" && uir.data == "2.0.1", "UPDATE_INFO parsed");

    // 6. PACKET_ID_DEBUG_EVENT (110)
    Pkt de(PktId::DebugEvent);
    de.U8(2).U32(77).U32(12345).U8(1).U8(2).U32(42).U32(1).U8(255).U8(180).U8(0);
    auto writeStr = [&](const std::string& s) {
        de.U16(static_cast<uint16_t>(s.size())).Bytes(reinterpret_cast<const uint8_t*>(s.data()), s.size());
    };
    writeStr("script");
    writeStr("ctx");
    writeStr("myres");
    writeStr("main.lua");
    writeStr("bad arg");
    writeStr("corr-1");
    Check(f.Send(de), "DEBUG_EVENT accepted");
    const auto der = CorePackets::LastDebugEventRecord();
    Check(der.received && der.eventId == 77 && der.message == "main.lua:42: bad arg", "DEBUG_EVENT parsed");

    // 7. Outbound packet encoders + wire round-trips
    struct Captured {
        uint8_t id = 0;
        std::vector<uint8_t> bytes;
        size_t bits = 0;
    };
    std::vector<Captured> sent;
    CorePackets::SetOutboundPacketSink([&](uint8_t id, const uint8_t* data, size_t len, size_t bitLen, bool, bool) {
        sent.push_back(Captured{id, std::vector<uint8_t>(data, data + len), bitLen});
        return true;
    });

    Check(CorePackets::SendExplosionSync(10.0f, 20.0f, 30.0f, 4), "SendExplosionSync ok");
    Check(CorePackets::SendDetonateSatchels(), "SendDetonateSatchels ok");
    Check(CorePackets::SendDestroySatchels(), "SendDestroySatchels ok");

    // Round-trip SendVehicleDamageSync -> HandleVehicleDamageSync
    const uint8_t doors[6] = {1, 2, 0, 3, 4, 2};
    const uint8_t wheels[4] = {1, 0, 2, 1};
    const uint8_t panels[7] = {1, 2, 3, 0, 1, 2, 1};
    const uint8_t lights[4] = {1, 1, 0, 1};
    Check(CorePackets::SendVehicleDamageSync(900, doors, wheels, panels, lights), "SendVehicleDamageSync ok");
    Check(sent.back().id == PktId::VehicleDamageSync && sent.back().bytes.size() > 1, "SendVehicleDamageSync id");
    Check(CorePackets::HandleVehicleDamageSync(sent.back().bytes.data() + 1, sent.back().bytes.size() - 1,
                                               sent.back().bits - 8),
          "SendVehicleDamageSync round-tripped through HandleVehicleDamageSync");

    const uint8_t rawVal[1] = {0x01};
    Check(CorePackets::SendCustomData(701, "score", rawVal, 1, 8), "SendCustomData ok");
    Check(CorePackets::SendCameraSync(true, 1.f, 2.f, 3.f, 4.f, 5.f, 6.f), "SendCameraSync fixed ok");
    Check(CorePackets::SendCameraSync(false, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 701), "SendCameraSync target ok");
    Check(CorePackets::SendObjectSync(800, 1, true, 12.f, 34.f, 5.f, true, 0.5f, 0.25f, 1.0f, true, 750.f),
          "SendObjectSync ok");
    Check(CorePackets::SendVehiclePushSync(900), "SendVehiclePushSync ok");

    // Verify Lua setWorldSpecialPropertyEnabled dispatches PACKET_ID_PLAYER_WORLD_SPECIAL_PROPERTY (109)
    f.Lua("assert(setWorldSpecialPropertyEnabled('aircars', true) == true)");
    Check(sent.back().id == PktId::PlayerWorldSpecialProperty, "Lua setWorldSpecialPropertyEnabled sent pkt 109");
    {
        Net::BitStreamReader r(sent.back().bytes.data() + 1, sent.back().bytes.size() - 1, sent.back().bits - 8);
        uint16_t nameLen = 0;
        Check(r.Read(nameLen) && nameLen == 7, "world special prop name len");
        std::string name(nameLen, '\0');
        Check(r.ReadBytes(reinterpret_cast<uint8_t*>(name.data()), nameLen) && name == "aircars",
              "world special prop name");
        uint8_t bit = 0;
        Check(r.ReadBits(&bit, 1) && (bit & 1u) == 1u, "world special prop enabled bit");
    }
    // Verify remaining 6 outbound packets (39, 91, 92, 94, 100, 101)
    Check(CorePackets::SendProjectileSync(16, 342, 1.f, 2.f, 3.f, 701, 0, 0.8f, 0.5f, 0.5f, 0.2f),
          "SendProjectileSync grenade ok");
    Check(sent.back().id == PktId::Projectile, "SendProjectileSync grenade id");
    Check(CorePackets::SendProjectileSync(20, 345, 5.f, 6.f, 7.f, 0, 900, 0.f, 1.f, 0.f, 0.f, 0.1f, 0.2f, 0.3f),
          "SendProjectileSync rocket_hs ok");
    Check(CorePackets::SendPlayerTransgression(14, "AC #14 test"), "SendPlayerTransgression ok");
    Check(sent.back().id == PktId::PlayerTransgression, "SendPlayerTransgression id");
    Check(CorePackets::SendPlayerDiagnostic("diag-ok"), "SendPlayerDiagnostic ok");
    Check(sent.back().id == PktId::PlayerDiagnostic, "SendPlayerDiagnostic id");
    Check(CorePackets::SendPlayerScreenshotStatus(2, 12345u, 7u, "tag1"), "SendPlayerScreenshotStatus ok");
    Check(sent.back().id == PktId::PlayerScreenshot, "SendPlayerScreenshotStatus id");
    Check(CorePackets::SendWeaponBulletSync(777, 1.f, 2.f, 3.f, 10.f, 20.f, 30.f, 3), "SendWeaponBulletSync ok");
    Check(sent.back().id == PktId::WeaponBulletSync, "SendWeaponBulletSync id");
    Check(CorePackets::SendPedTask(1, 701, 3, 2, 24), "SendPedTask ok");
    Check(sent.back().id == PktId::PedTask, "SendPedTask id");

    CorePackets::SetOutboundPacketSink(nullptr);
    Check(sent.size() == 17, "all 17 outbound packets captured");

    // Verify new events: onClientPedsProcessed, onClientPlayerRadioSwitch, onClientObjectMoveStart/Stop
    AddServerObject(f.handler, 801, 1337, 0.f, 0.f, 5.f);
    f.Lua("evCounts = { peds=0, radio=0, moveStart=0, moveStop=0 }\n"
          "addEventHandler('onClientPedsProcessed', root, function() evCounts.peds = evCounts.peds + 1 end)\n"
          "addEventHandler('onClientPlayerRadioSwitch', root, function(ch) evCounts.radio = ch end)\n"
          "addEventHandler('onClientObjectMoveStart', root, function() evCounts.moveStart = evCounts.moveStart + 1 end)\n"
          "addEventHandler('onClientObjectMoveStop', root, function() evCounts.moveStop = evCounts.moveStop + 1 end)\n"
          "assert(setRadioChannel(4) == true)\n"
          "local obj = {id=801, element=true}\n"
          "assert(moveObject(obj, 1000, 10, 0, 5) == true)\n"
          "assert(stopObject(obj) == true)\n"
          "assert(isBrowserGPUEnabled() == true)");
    f.vm.pumpDx(true);
    f.Lua("assert(evCounts.peds >= 1, 'onClientPedsProcessed fired')\n"
          "assert(evCounts.radio == 4, 'onClientPlayerRadioSwitch fired')\n"
          "assert(evCounts.moveStart == 1, 'onClientObjectMoveStart fired')\n"
          "assert(evCounts.moveStop == 1, 'onClientObjectMoveStop fired')");
}

void TestParityClientEvents() {
    Fixture f;
    f.Lua("ev = { vehDmg=0, plrDmg=0, pedDmg=0, objDmg=0, objBrk=0, wepFire=0,\n"
          "       sndMeta='', sndDl=0, sndBeat=0,\n"
          "       brBlk='', brCon='', brCur=-1, brTip='',\n"
          "       guiMove=0, guiSize=0, guiScroll=0, guiTab=0, guiCombo=0 }\n"
          "addEventHandler('onClientVehicleDamage', root, function(_, _, loss) ev.vehDmg = ev.vehDmg + 1 end)\n"
          "addEventHandler('onClientPlayerDamage', root, function(_, _, _, loss) ev.plrDmg = loss end)\n"
          "addEventHandler('onClientPedDamage', root, function(_, _, _, loss) ev.pedDmg = loss end)\n"
          "addEventHandler('onClientObjectDamage', root, function(loss) ev.objDmg = loss end)\n"
          "addEventHandler('onClientObjectBreak', root, function() ev.objBrk = ev.objBrk + 1 end)\n"
          "addEventHandler('onClientWeaponFire', root, function(_, x) ev.wepFire = x end)\n"
          "addEventHandler('onClientSoundChangedMeta', root, function(t) ev.sndMeta = t end)\n"
          "addEventHandler('onClientSoundFinishedDownload', root, function(l) ev.sndDl = l end)\n"
          "addEventHandler('onClientSoundBeat', root, function(b) ev.sndBeat = b end)\n"
          "addEventHandler('onClientBrowserResourceBlocked', root, function(u) ev.brBlk = u end)\n"
          "addEventHandler('onClientBrowserConsoleMessage', root, function(m) ev.brCon = m end)\n"
          "addEventHandler('onClientBrowserCursorChange', root, function(c) ev.brCur = c end)\n"
          "addEventHandler('onClientBrowserTooltip', root, function(t) ev.brTip = t end)\n"
          "addEventHandler('onClientGUIMove', root, function() ev.guiMove = ev.guiMove + 1 end)\n"
          "addEventHandler('onClientGUISize', root, function() ev.guiSize = ev.guiSize + 1 end)\n"
          "addEventHandler('onClientGUIScroll', root, function() ev.guiScroll = ev.guiScroll + 1 end)\n"
          "addEventHandler('onClientGUITabSwitched', root, function() ev.guiTab = ev.guiTab + 1 end)\n"
          "addEventHandler('onClientGUIComboBoxAccepted', root, function() ev.guiCombo = ev.guiCombo + 1 end)\n");

    // 1. Vehicle damage sync + Element RPC health drops (vehicle, player, ped, object)
    ServerWorld::SetLocalPlayer(912);
    ServerWorld::NoteVehicle(910, 411);
    AddServerObject(f.handler, 911, 1337, 0.f, 0.f, 5.f);
    {
        Pkt ped(PktId::EntityAdd);
        ped.Compressed(1, 4);
        WriteEntityCommon(ped, 913, Entity::kTypePed);
        ped.Pos(0.f, 0.f, 5.f).Compressed(61, 2).Bits(32768, 16)
            .U8(100)   // health = 100
            .U8(0)     // armor = 0
            .Bit(false) // not in vehicle
            .Bit(false).Bit(true).Bit(false).Bit(false) // jetpack, synced, headless, frozen
            .Compressed(0, 1) // alpha = 255
            .U8(0)     // moveAnim
            .U8(0)     // clothes count = 0
            .U8(0xFF)  // end of weapons
            .U8(0)     // current slot
            .Bit(false); // no animation
        Check(f.Send(ped), "ENTITY_ADD ped for damage event test");
    }

    auto sendSetHealthRpc = [&](uint32_t elemId, float hp) {
        Pkt p(77);  // PACKET_ID_LUA_ELEMENT_RPC
        p.U8(MtaIds::Rpc::SetElementHealth).Id(elemId).F(hp).U8(1);
        Check(f.Send(p), "SET_ELEMENT_HEALTH RPC");
    };
    sendSetHealthRpc(910, 850.f);
    sendSetHealthRpc(911, 900.f);
    sendSetHealthRpc(912, 75.f);
    sendSetHealthRpc(913, 60.f);

    // 2. WEAPON_BULLETSYNC (100) -> onClientWeaponFire
    // Server CCustomWeaponBulletSyncPacket::Write prepends 17-bit shooter player ElementID before weapon ElementID.
    {
        ServerWorld::NotePlayerNick(915, "RemoteShooter");
        Pkt p(PktId::WeaponBulletSync);
        p.Id(915).Id(914).F(1.0f).F(2.0f).F(3.0f).F(42.0f).F(5.0f).F(6.0f).U8(1);
        Check(f.Send(p), "WEAPON_BULLETSYNC decoded");
    }

    // 3. Object break + GUI events + Browser blocked/console/cursor/tooltip + Sound meta/download/beat
    f.Lua("breakObject({id=911, element=true})\n"
          "local win = guiCreateWindow(0, 0, 200, 200, 'T', false)\n"
          "guiSetPosition(win, 10, 20, false)\n"
          "guiSetSize(win, 250, 220, false)\n"
          "local sb = guiCreateScrollBar(0, 0, 100, 20, true, false, win)\n"
          "guiScrollBarSetScrollPosition(sb, 50)\n"
          "local tp = guiCreateTabPanel(0, 30, 180, 100, false, win)\n"
          "local t1 = guiCreateTab('One', tp)\n"
          "guiSetSelectedTab(tp, t1)\n"
          "local cb = guiCreateComboBox(0, 140, 100, 40, 'Pick', false, win)\n"
          "guiComboBoxAddItem(cb, 'Alpha')\n"
          "guiComboBoxSetSelected(cb, 0)\n"
          "testBrowser = createBrowser(320, 240, false, false)\n"
          "loadBrowserURL(testBrowser, 'https://blocked-parity-example.invalid/page')\n"
          "testSound = playSound('https://example.invalid/stream.mp3')\n");

    lua_State* L = Script::ActiveVmState();
    lua_getglobal(L, "testBrowser");
    const uint32_t brId = Script::ElementIdOf(L, -1);
    lua_pop(L, 1);
    lua_getglobal(L, "testSound");
    const uint32_t sndId = Script::ElementIdOf(L, -1);
    lua_pop(L, 1);

    Script::BrowserNoteConsoleMessage(brId, "hello-console");
    Script::BrowserNoteCursorChange(brId, 7);
    Script::BrowserNoteTooltip(brId, "tip-text");
    Script::AudioNoteSoundChangedMeta(sndId, "Track Name");
    Script::AudioNoteSoundFinishedDownload(sndId, 184.5);
    Script::AudioNoteSoundBeat(sndId, 128.0);

    f.vm.pumpDx(true);

    f.Lua("assert(ev.vehDmg == 0, 'SET_ELEMENT_HEALTH must not invent onClientVehicleDamage')\n"
          "assert(ev.plrDmg == 0, 'SET_ELEMENT_HEALTH must not invent onClientPlayerDamage')\n"
          "assert(ev.pedDmg == 0, 'SET_ELEMENT_HEALTH must not invent onClientPedDamage')\n"
          "assert(ev.objDmg == 0, 'SET_ELEMENT_HEALTH must not invent onClientObjectDamage')\n"
          "assert(math.abs(getElementHealth({id=910, element=true}) - 850) < 0.01, 'vehicle health updated')\n"
          "assert(math.abs(getElementHealth({id=911, element=true}) - 900) < 0.01, 'object health updated')\n"
          "assert(math.abs(getElementHealth({id=912, element=true}) - 75) < 0.01, 'player health updated')\n"
          "assert(math.abs(getElementHealth({id=913, element=true}) - 60) < 0.01, 'ped health updated')\n"
          "assert(ev.objBrk == 1, 'onClientObjectBreak fired')\n"
          "assert(math.abs(ev.wepFire - 42) < 0.01, 'onClientWeaponFire fired')\n"
          "assert(ev.sndMeta == 'Track Name', 'onClientSoundChangedMeta fired')\n"
          "assert(math.abs(ev.sndDl - 184.5) < 0.01, 'onClientSoundFinishedDownload fired')\n"
          "assert(math.abs(ev.sndBeat - 128.0) < 0.01, 'onClientSoundBeat fired')\n"
          "assert(ev.brBlk == 'https://blocked-parity-example.invalid/page', 'onClientBrowserResourceBlocked fired')\n"
          "assert(ev.brCon == 'hello-console', 'onClientBrowserConsoleMessage fired')\n"
          "assert(ev.brCur == 7, 'onClientBrowserCursorChange fired')\n"
          "assert(ev.brTip == 'tip-text', 'onClientBrowserTooltip fired')\n"
          "assert(ev.guiMove == 1, 'onClientGUIMove fired')\n"
          "assert(ev.guiSize == 1, 'onClientGUISize fired')\n"
          "assert(ev.guiScroll == 1, 'onClientGUIScroll fired')\n"
          "assert(ev.guiTab == 1, 'onClientGUITabSwitched fired')\n"
          "assert(ev.guiCombo == 1, 'onClientGUIComboBoxAccepted fired')");
    Check(true, "all 18 newly wired parity client events fired and verified");
}

void TestAllRemainingParityClientEvents() {
    Fixture f;
    ServerWorld::SetLocalPlayer(549);
    ServerWorld::NoteVehicle(560, 411);

    f.Lua("ev2 = {}\n"
          "local function hook(name)\n"
          "  addEventHandler(name, root, function(...)\n"
          "    ev2[name] = { ... }\n"
          "  end)\n"
          "end\n"
          "local names = {\n"
          "  'onClientPlayerTask','onClientVehicleNitroStateChange','onClientObjectGangTagProgress',\n"
          "  'onClientFireDamage','onClientNativeUI','onClientWorldSound',\n"
          "  'onClientWorldObjectDamage','onClientWorldObjectBreak',\n"
          "  'onClientMouseEnter','onClientMouseLeave','onClientMouseMove','onClientDoubleClick',\n"
          "  'onClientMouseWheel','onClientPaste','onClientCoreCommand',\n"
          "  'onClientPlayerTarget','onClientPlayerStuntStart','onClientPlayerStuntFinish',\n"
          "  'onClientPlayerNativeDamageAttempt','onClientPedNativeDamageAttempt',\n"
          "  'onClientPlayerWeaponReload','onClientPedWeaponReload',\n"
          "  'onClientPlayerChoke','onClientPedChoke','onClientPlayerStealthKill',\n"
          "  'onClientPlayerHitByWaterCannon','onClientPedHitByWaterCannon',\n"
          "  'onClientPlayerHeliKilled','onClientPedHeliKilled',\n"
          "  'onClientPedNativeBikeJackAttempt','onClientPedCarryStateChange','onClientPedStep',\n"
          "  'onClientVehicleCollision','onClientVehicleWeaponHit'\n"
          "}\n"
          "for _, n in ipairs(names) do hook(n) end\n"
          "showCursor(true)\n"
          "testWin2 = guiCreateWindow(10, 10, 200, 150, 'HoverMe', false)\n");

    auto runRes = [&](uint16_t netId, const char* name, const std::string& source) {
        Net::ResourceStartInfo info;
        info.name = name;
        info.resourceId = netId;
        info.entityId = 0x5100 + netId;
        info.dynamicEntityId = 0x5200 + netId;
        info.noClientCacheScripts = 1;
        info.startCounter = 1;
        Script::ActiveVmOnResourceStart(info);
        uLongf packedLen = compressBound(source.size());
        std::vector<uint8_t> packed(packedLen);
        compress2(packed.data(), &packedLen, reinterpret_cast<const Bytef*>(source.data()), source.size(),
                  Z_DEFAULT_COMPRESSION);
        packed.resize(packedLen);
        const uint32_t orig = static_cast<uint32_t>(source.size());
        std::vector<uint8_t> item = {static_cast<uint8_t>(orig >> 24), static_cast<uint8_t>(orig >> 16),
                                     static_cast<uint8_t>(orig >> 8), static_cast<uint8_t>(orig)};
        item.insert(item.end(), packed.begin(), packed.end());
        std::vector<uint8_t> body = {static_cast<uint8_t>(netId & 0xFF), static_cast<uint8_t>(netId >> 8), 1, 0};
        const uint32_t len = static_cast<uint32_t>(item.size());
        for (int i = 0; i < 4; ++i) body.push_back(static_cast<uint8_t>((len >> (8 * i)) & 0xFF));
        body.insert(body.end(), item.begin(), item.end());
        Check(Script::ActiveVmFeedScripts(body.data(), body.size(), body.size() * 8), "feed parity events resource");
        Script::ActiveVmPulseResources();
    };

    runRes(42, "parity_events",
           "local veh = getElementsByType('vehicle')[1]\n"
           "setVehicleNitroActivated(veh, true)\n"
           "local obj = createObject(1490, 1, 2, 3)\n"
           "acquireObjectGangTag(obj, 0, true)\n"
           "setObjectGangTagProgress(obj, 128)\n"
           "local fire = createFire(5, 6, 3, { size = 1.5 })\n"
           "playSFX('script', 1, 2, false)\n"
           "setElementData(root, 'testObj2Id', obj.id)\n"
           "setElementData(root, 'testFire2Id', fire.id)\n");

    f.Lua("testObj2Id = getElementData(root, 'testObj2Id')\n"
          "testFire2Id = getElementData(root, 'testFire2Id')\n");

    lua_State* L = Script::ActiveVmState();
    const uint32_t vehId = 560;
    lua_getglobal(L, "testObj2Id");
    const uint32_t objId = static_cast<uint32_t>(lua_tointeger(L, -1));
    lua_pop(L, 1);
    lua_getglobal(L, "testFire2Id");
    const uint32_t fireId = static_cast<uint32_t>(lua_tointeger(L, -1));
    lua_pop(L, 1);

    const uint32_t localId = ServerWorld::LocalPlayer();
    const uint32_t pedId = 550;
    const uint32_t worldObjId = 551;

    // onClientPlayerTask via PED_TASK (101)
    {
        Pkt p(PktId::PedTask);
        p.Id(localId).U32(12).U8(2);
        Check(f.Send(p), "PED_TASK local player");
    }

    Script::FireNoteDamage(fireId, localId, 14.5f);
    Script::NativeUiNoteEvent(Script::ClientRootElement(), 700, "click", 3);
    Script::AudioNoteWorldSound(localId, 5, 12, 1.0f, 2.0f, 3.0f);
    Script::WorldObjectNoteDamage(worldObjId, 30.0f, localId);
    Script::WorldObjectNoteBreak(worldObjId, localId);

    // GUI hover / move / leave / double click / mouse wheel / paste / core command
    Script::ActiveVmQueueCursor(2, 50.0f, 50.0f);   // enters testWin2 + mouseMove
    f.vm.pumpDx(true);
    Script::ActiveVmQueueCursor(2, 500.0f, 500.0f); // leaves testWin2
    f.vm.pumpDx(true);
    Script::ActiveVmQueueCursor(0, 50.0f, 50.0f);
    Script::ActiveVmQueueCursor(1, 50.0f, 50.0f);
    Script::ActiveVmQueueCursor(0, 50.0f, 50.0f);   // triggers onClientDoubleClick
    Script::ActiveVmQueueCursor(1, 50.0f, 50.0f);
    f.vm.pumpDx(true);

    Script::ActiveVmOnMouseWheel(1, 50.0f, 50.0f);
    Script::ActiveVmOnPaste("clipboard-text");
    Script::ActiveVmOnCoreCommand("say", "hello");

    // Ped / player / vehicle gameplay events
    Script::ActiveVmOnPlayerTarget(pedId);
    Script::ActiveVmOnPlayerStunt(true, "wheelie");
    Script::ActiveVmOnPlayerStunt(false, "wheelie", 1500, 42.5f);
    Script::ActiveVmOnNativeDamageAttempt(localId, true, pedId, 24, 3, 20.0f);
    Script::ActiveVmOnNativeDamageAttempt(pedId, false, localId, 24, 9, 55.0f);
    Script::ActiveVmOnWeaponReload(localId, true, 31, 50);
    Script::ActiveVmOnWeaponReload(pedId, false, 24, 7);
    Script::ActiveVmOnPedChoke(localId, true, 17, pedId);
    Script::ActiveVmOnPedChoke(pedId, false, 41, localId);
    Script::ActiveVmOnPlayerStealthKill(pedId);
    Script::ActiveVmOnHitByWaterCannon(vehId, localId, true);
    Script::ActiveVmOnHitByWaterCannon(vehId, pedId, false);
    Script::ActiveVmOnHeliKilled(localId, true, vehId);
    Script::ActiveVmOnHeliKilled(pedId, false, vehId);
    Script::ActiveVmOnPedNativeBikeJackAttempt(pedId, vehId);
    Script::ActiveVmOnPedCarryStateChange(pedId, true, objId);
    Script::ActiveVmOnPedStep(pedId, true);
    Script::ActiveVmOnVehicleCollision(vehId, objId, 120.0f, 0, 1, 2, 3, 0, 0, 1, 80.0f, 1337);
    Script::ActiveVmOnVehicleWeaponHit(vehId, 1, pedId, 4, 5, 6, 0, 12);

    f.Lua("local expected = {\n"
          "  'onClientPlayerTask','onClientVehicleNitroStateChange','onClientObjectGangTagProgress',\n"
          "  'onClientFireDamage','onClientNativeUI','onClientWorldSound',\n"
          "  'onClientWorldObjectDamage','onClientWorldObjectBreak',\n"
          "  'onClientMouseEnter','onClientMouseLeave','onClientMouseMove','onClientDoubleClick',\n"
          "  'onClientMouseWheel','onClientPaste','onClientCoreCommand',\n"
          "  'onClientPlayerTarget','onClientPlayerStuntStart','onClientPlayerStuntFinish',\n"
          "  'onClientPlayerNativeDamageAttempt','onClientPedNativeDamageAttempt',\n"
          "  'onClientPlayerWeaponReload','onClientPedWeaponReload',\n"
          "  'onClientPlayerChoke','onClientPedChoke','onClientPlayerStealthKill',\n"
          "  'onClientPlayerHitByWaterCannon','onClientPedHitByWaterCannon',\n"
          "  'onClientPlayerHeliKilled','onClientPedHeliKilled',\n"
          "  'onClientPedNativeBikeJackAttempt','onClientPedCarryStateChange','onClientPedStep',\n"
          "  'onClientVehicleCollision','onClientVehicleWeaponHit'\n"
          "}\n"
          "for _, n in ipairs(expected) do\n"
          "  assert(ev2[n] ~= nil, 'missing event: ' .. n)\n"
          "end\n"
          "assert(ev2.onClientVehicleNitroStateChange[1] == true, 'nitro state arg')\n"
          "assert(ev2.onClientObjectGangTagProgress[1] == 128, 'gang tag arg')\n"
          "assert(math.abs(ev2.onClientFireDamage[2] - 14.5) < 0.01, 'fire damage arg')\n"
          "assert(ev2.onClientNativeUI[1] == 'click' and ev2.onClientNativeUI[2] == 700 and ev2.onClientNativeUI[3] == 3, 'nativeui args')\n"
          "assert(ev2.onClientMouseWheel[1] == 1, 'mouse wheel arg')\n"
          "assert(ev2.onClientPaste[1] == 'clipboard-text', 'paste arg')\n"
          "assert(ev2.onClientCoreCommand[1] == 'say' and ev2.onClientCoreCommand[2] == 'hello', 'core cmd args')\n"
          "assert(ev2.onClientPlayerStuntStart[1] == 'wheelie', 'stunt start arg')\n"
          "assert(ev2.onClientPlayerStuntFinish[2] == 1500, 'stunt finish arg')\n"
          "assert(ev2.onClientPlayerWeaponReload[1] == 31 and ev2.onClientPlayerWeaponReload[2] == 50, 'reload args')\n"
          "assert(ev2.onClientPedStep[1] == true, 'ped step arg')\n"
          "assert(math.abs(ev2.onClientVehicleCollision[2] - 120.0) < 0.01, 'veh col arg')\n"
          "assert(ev2.onClientVehicleWeaponHit[1] == 1 and ev2.onClientVehicleWeaponHit[7] == 12, 'veh wep hit args')\n");
    Check(true, "all remaining 34+ newly wired client events fired and verified (144/144)");
}

void TestPcCompatTextAndEncodingFixes() {
    // 1. DecodeChatEcho: whole-byte netc.dll delivery (bits % 8 == 0) must decode BOTH
    //    25-bit mobile headers (Neon/World RPG servers seeing BitStreamVersion 0x0030)
    //    AND 50-bit desktop headers (stock MTA 1.6 servers) without garbled bit-shifted text.
    auto makeMobileChat = [](uint8_t r, uint8_t g, uint8_t b, bool coded, const std::string& msg) {
        Pkt p;
        p.U8(r).U8(g).U8(b).Bit(coded);
        if (!msg.empty()) p.Bytes(reinterpret_cast<const uint8_t*>(msg.data()), msg.size());
        return std::make_pair(std::vector<uint8_t>(p.w.GetData(), p.w.GetData() + p.w.GetByteLength()), p.w.GetBitLength());
    };
    auto makeDesktopChat = [](uint8_t r, uint8_t g, uint8_t b, bool coded, uint32_t speaker, uint8_t msgType,
                              const std::string& msg) {
        Pkt p;
        p.U8(r).U8(g).U8(b).Bit(coded).Id(speaker).U8(msgType);
        if (!msg.empty()) p.Bytes(reinterpret_cast<const uint8_t*>(msg.data()), msg.size());
        return std::make_pair(std::vector<uint8_t>(p.w.GetData(), p.w.GetData() + p.w.GetByteLength()), p.w.GetBitLength());
    };

    {
        const std::string ptMsg = "Bem-vindo ao World RPG, Jo\xC3\xA3o! A\xC3\xA7\xC3\xA3o n\xC2\xBA 1";
        auto [bytes, bits] = makeMobileChat(255, 200, 100, true, ptMsg);
        Sync::ChatEchoMessage out;
        // Whole-byte delivery (bits == byteLen * 8) with PC Network enabled:
        Check(Sync::DecodeChatEcho(bytes.data(), bytes.size(), bytes.size() * 8, true, out),
              "DecodeChatEcho mobile UTF-8 over PC Network");
        Check(!out.desktopHeader && out.text == ptMsg && out.red == 255 && out.green == 200 && out.blue == 100,
              "DecodeChatEcho mobile UTF-8 text matches exactly");
        // Exact bit length (bits % 8 == 1):
        Check(Sync::DecodeChatEcho(bytes.data(), bytes.size(), bits, false, out),
              "DecodeChatEcho mobile exact bit length");
        Check(!out.desktopHeader && out.text == ptMsg, "DecodeChatEcho mobile exact text");
    }
    {
        const std::string stockMsg = "Playerkk: #EBDDB2oi";
        auto [bytes, bits] = makeDesktopChat(235, 221, 178, true, 1, 0, stockMsg);
        Sync::ChatEchoMessage out;
        Check(Sync::DecodeChatEcho(bytes.data(), bytes.size(), bytes.size() * 8, true, out),
              "DecodeChatEcho stock desktop over PC Network");
        Check(out.desktopHeader && out.text == stockMsg && out.speaker == 1 && out.messageType == 0,
              "DecodeChatEcho stock desktop text matches");
        // Exact bit length (bits % 8 == 2):
        Check(Sync::DecodeChatEcho(bytes.data(), bytes.size(), bits, false, out),
              "DecodeChatEcho desktop exact bit length");
        Check(out.desktopHeader && out.text == stockMsg, "DecodeChatEcho desktop exact text");
    }
    {
        // Edge case: mobile message containing only ASCII digits (shifted left 1 stays ASCII,
        // so desktop ucMessageType validation must disambiguate).
        auto [bytes, bits] = makeMobileChat(255, 255, 255, false, "123456");
        (void)bits;
        Sync::ChatEchoMessage out;
        Check(Sync::DecodeChatEcho(bytes.data(), bytes.size(), bytes.size() * 8, true, out),
              "DecodeChatEcho mobile digits over PC Network");
        Check(!out.desktopHeader && out.text == "123456", "DecodeChatEcho mobile digits exact");
    }
    {
        // Edge case: short 2-char desktop message with INVALID_ELEMENT_ID speaker.
        auto [bytes, bits] = makeDesktopChat(255, 168, 0, false, 0x1FFFFu, 4, "oi");
        (void)bits;
        Sync::ChatEchoMessage out;
        Check(Sync::DecodeChatEcho(bytes.data(), bytes.size(), bytes.size() * 8, true, out),
              "DecodeChatEcho short desktop over PC Network");
        Check(out.desktopHeader && out.text == "oi", "DecodeChatEcho short desktop exact");
    }
    {
        // Long color-coded UTF-8 message (> 256 bytes, < 1024 bytes) must not be dropped or truncated.
        std::string longMsg;
        for (int i = 0; i < 12; ++i) longMsg += "#FFAA00Ol\xC3\xA1 Jo\xC3\xA3o! A\xC3\xA7\xC3\xA3o! ";
        while (!longMsg.empty() && longMsg.back() == ' ') longMsg.pop_back();
        Check(longMsg.size() > 280, "long UTF-8 chat message > 256 bytes");
        auto [bytes, bits] = makeMobileChat(200, 220, 240, true, longMsg);
        (void)bits;
        Sync::ChatEchoMessage out;
        Check(Sync::DecodeChatEcho(bytes.data(), bytes.size(), bytes.size() * 8, true, out),
              "DecodeChatEcho long UTF-8 accepted");
        Check(out.text == longMsg, "DecodeChatEcho long UTF-8 preserved without truncation");
    }

    // 2. BitStreamReader::AlignReadToByteBoundary + LUA_TSTRING_LONG (kind 10) byte alignment
    // Desktop CLuaArgument.h:25-26: LUA_TTABLEREF = 9, LUA_TSTRING_LONG = 10.
    {
        uint8_t buf[3] = {0xAA, 0x55, 0xCC};
        Net::BitStreamReader r(buf, sizeof(buf), sizeof(buf) * 8);
        uint8_t nibble = 0;
        Check(r.ReadBits(&nibble, 4), "AlignReadToByteBoundary pre-read 4 bits");
        Check(r.GetReadOffsetBits() == 4, "offset is 4 before align");
        r.AlignReadToByteBoundary();
        Check(r.GetReadOffsetBits() == 8, "offset is 8 after align");
        r.AlignReadToByteBoundary();
        Check(r.GetReadOffsetBits() == 8, "align at byte boundary is a no-op");
        uint8_t next = 0;
        Check(r.Read(next) && next == 0x55, "next byte reads cleanly after align");
    }
    {
        Fixture f;
        f.Lua("longEv = nil\n"
              "addEvent('onLongUtf8Test', true)\n"
              "addEventHandler('onLongUtf8Test', root, function(a, b) longEv = {a, b} end)\n");
        const std::string evName = "onLongUtf8Test";
        const std::string payload = "Texto longo com acentua\xC3\xA7\xC3\xA3o: Jo\xC3\xA3o & S\xC3\xA3o Paulo!";
        const std::string tail = "after-long";
        Pkt ev(81);  // PACKET_ID_LUA_EVENT
        ev.Compressed16(static_cast<uint16_t>(evName.size()));
        ev.Bytes(reinterpret_cast<const uint8_t*>(evName.data()), evName.size());
        ev.Id(1);  // root element (unaligns bitstream!)
        ev.Compressed32(2);  // argument count
        // Arg 1: LUA_TSTRING_LONG (kind = 10)
        ev.Bits(10, 4);
        ev.Compressed32(static_cast<uint32_t>(payload.size()));
        // Align write to byte boundary (CLuaArgument::WriteToBitStream)
        const size_t rem = ev.w.GetBitLength() % 8;
        if (rem != 0) ev.Bits(0, static_cast<unsigned>(8 - rem));
        ev.Bytes(reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
        // Arg 2: LUA_TSTRING (kind = 4) immediately after
        ev.Bits(4, 4);
        ev.Compressed16(static_cast<uint16_t>(tail.size()));
        ev.Bytes(reinterpret_cast<const uint8_t*>(tail.data()), tail.size());

        Check(f.Send(ev), "PACKET_ID_LUA_EVENT with LUA_TSTRING_LONG accepted");
        f.Lua("assert(longEv ~= nil, 'onLongUtf8Test did not fire')\n"
              "assert(longEv[1] == 'Texto longo com acentua\\195\\167\\195\\163o: Jo\\195\\163o & S\\195\\163o Paulo!', 'LUA_TSTRING_LONG payload corrupted: ' .. tostring(longEv[1]))\n"
              "assert(longEv[2] == 'after-long', 'arg after LUA_TSTRING_LONG misaligned: ' .. tostring(longEv[2]))\n");
        Check(true, "LUA_TSTRING_LONG aligned and subsequent args preserved");

        // Also check Entity::ReadLuaValue with unaligned LUA_TSTRING_LONG
        Pkt datum;
        datum.Bit(true);  // force unaligned offset = 1
        datum.Bits(10, 4);
        datum.Compressed32(static_cast<uint32_t>(payload.size()));
        const size_t drem = datum.w.GetBitLength() % 8;
        if (drem != 0) datum.Bits(0, static_cast<unsigned>(8 - drem));
        datum.Bytes(reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
        datum.Bits(4, 4);
        datum.Compressed16(static_cast<uint16_t>(tail.size()));
        datum.Bytes(reinterpret_cast<const uint8_t*>(tail.data()), tail.size());
        Net::BitStreamReader dr(datum.w.GetData(), datum.w.GetByteLength(), datum.w.GetBitLength());
        uint8_t dummyBit = 0;
        Check(dr.ReadBits(&dummyBit, 1), "read unaligning bit");
        Entity::Datum d1, d2;
        Check(Entity::ReadLuaValue(dr, d1) && !d1.number && d1.text == payload,
              "Entity::ReadLuaValue decodes aligned LUA_TSTRING_LONG");
        Check(Entity::ReadLuaValue(dr, d2) && !d2.number && d2.text == tail,
              "Entity::ReadLuaValue decodes follow-up string cleanly");
    }

    // 3. NormalizeAscii: proper UTF-8 decoding for Portuguese accents and punctuation
    {
        Check(Net::NormalizeAscii("Jo\xC3\xA3o") == "Joao", "NormalizeAscii Joao");
        Check(Net::NormalizeAscii("S\xC3\xA3o Paulo") == "Sao Paulo", "NormalizeAscii Sao Paulo");
        Check(Net::NormalizeAscii("Voc\xC3\xAA") == "Voce", "NormalizeAscii Voce");
        Check(Net::NormalizeAscii("A\xC3\xA7\xC3\xA3o") == "Acao", "NormalizeAscii Acao");
        Check(Net::NormalizeAscii("\xC3\x89pico \xE2\x80\xA2 Caf\xC3\xA9 \xE2\x80\x94 \xE2\x80\x9COk\xE2\x80\x9D") ==
                  "Epico * Cafe - \"Ok\"",
              "NormalizeAscii punctuation + accents");
        // Single-byte Latin-1 fallback still works for legacy callers:
        Check(Net::NormalizeAscii(std::string("Jo\xE3o")) == "Joao", "NormalizeAscii Latin-1 fallback");
    }

    // 4. ServerWorld::OnPlayerList accepts UTF-8 player nicknames (does not drop packet)
    {
        const std::string utf8Nick = "Jo\xC3\xA3o_RP";
        Pkt p;
        // Desktop prefix: empty AC string (u16=0) + empty SD string (u16=0)
        p.U16(0).U16(0).Bit(true).Id(4242u).U8(1).U8(static_cast<uint8_t>(utf8Nick.size()));
        p.Bytes(reinterpret_cast<const uint8_t*>(utf8Nick.data()), utf8Nick.size());
        p.U16(0x0030).U32(0);
        // flags=0 (unspawned), tagLength=0, moveAnim=0
        p.U8(0).U8(0).U8(0);
        ServerWorld::OnPlayerList(p.w.GetData(), p.w.GetByteLength(), p.w.GetBitLength());
        std::string storedNick;
        Check(ServerWorld::CopyPlayerNick(4242u, storedNick) && storedNick == utf8Nick,
              "OnPlayerList accepts UTF-8 player nickname");
    }

    // 5. HandleDebugEvent fires onClientDebugMessage instead of hijacking download panel
    {
        Fixture f;
        f.Lua("dbgEv = nil\n"
              "addEventHandler('onClientDebugMessage', root, function(msg, lvl, file, line, r, g, b)\n"
              "  dbgEv = {msg, lvl, file, line, r, g, b}\n"
              "end)\n");
        Pkt de(PktId::DebugEvent);
        de.U8(2).U32(88).U32(12345).U8(1).U8(2).U32(42).U32(1).U8(255).U8(180).U8(0);
        auto writeStr = [&](const std::string& s) {
            de.U16(static_cast<uint16_t>(s.size())).Bytes(reinterpret_cast<const uint8_t*>(s.data()), s.size());
        };
        writeStr("script");
        writeStr("ctx");
        writeStr("myres");
        writeStr("main.lua");
        writeStr("aviso de teste");
        writeStr("corr-2");
        Check(f.Send(de), "DEBUG_EVENT dispatched");
        f.vm.pumpDx(false);
        f.Lua("assert(dbgEv ~= nil, 'DEBUG_EVENT did not fire onClientDebugMessage')\n"
              "assert(dbgEv[1] == 'aviso de teste' and dbgEv[2] == 2 and dbgEv[3] == 'main.lua' and dbgEv[4] == 42)\n");
        Check(true, "DEBUG_EVENT routes to onClientDebugMessage");
    }

    // 6. DxImageFile / dxCreateFont allows UTF-8 paths (matching ResourceFiles IsSafeRelativePath)
    {
        Fixture f;
        const std::filesystem::path root = "/tmp/neon_utf8_cache_test";
        const std::filesystem::path fontDir = root / "utf8_font_res" / "fontes";
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
        std::filesystem::create_directories(fontDir, ec);
        const std::filesystem::path fontPath = fontDir / "T\xC3\xADtulo.ttf";
        {
            std::ofstream out(fontPath, std::ios::binary);
            const char ttfMagic[4] = {0x00, 0x01, 0x00, 0x00};
            out.write(ttfMagic, 4);
        }
        Net::HttpDownloader::SetResourceCacheRoot(root.string());

        const std::string luaSrc =
            "local fOk = dxCreateFont('fontes/T\xC3\xADtulo.ttf', 12)\n"
            "local fTrav = dxCreateFont('../secret.ttf', 12)\n"
            "local fCtrl = dxCreateFont('bad\\001name.ttf', 12)\n"
            "setElementData(root, 'utf8_font_check', isElement(fOk) and (fTrav == false) and (fCtrl == false))\n";
        Net::ResourceStartInfo info;
        info.name = "utf8_font_res";
        info.resourceId = 77;
        info.entityId = 0x5177;
        info.dynamicEntityId = 0x5277;
        info.noClientCacheScripts = 1;
        info.startCounter = 1;
        Script::ActiveVmOnResourceStart(info);
        uLongf packedLen = compressBound(luaSrc.size());
        std::vector<uint8_t> packed(packedLen);
        compress2(packed.data(), &packedLen, reinterpret_cast<const Bytef*>(luaSrc.data()), luaSrc.size(),
                  Z_DEFAULT_COMPRESSION);
        packed.resize(packedLen);
        const uint32_t orig = static_cast<uint32_t>(luaSrc.size());
        std::vector<uint8_t> item = {static_cast<uint8_t>(orig >> 24), static_cast<uint8_t>(orig >> 16),
                                     static_cast<uint8_t>(orig >> 8), static_cast<uint8_t>(orig)};
        item.insert(item.end(), packed.begin(), packed.end());
        std::vector<uint8_t> body = {static_cast<uint8_t>(info.resourceId & 0xFF),
                                     static_cast<uint8_t>(info.resourceId >> 8), 1, 0};
        const uint32_t len = static_cast<uint32_t>(item.size());
        for (int i = 0; i < 4; ++i) body.push_back(static_cast<uint8_t>((len >> (8 * i)) & 0xFF));
        body.insert(body.end(), item.begin(), item.end());
        Check(Script::ActiveVmFeedScripts(body.data(), body.size(), body.size() * 8), "feed utf8_font_res");
        Script::ActiveVmPulseResources();
        f.Lua("assert(getElementData(root, 'utf8_font_check') == true, 'dxCreateFont UTF-8 check failed')\n");
        Check(true, "dxCreateFont accepts UTF-8 font path and rejects traversal/control bytes");
        std::filesystem::remove_all(root, ec);
    }
}

void TestMultiplayerSyncParityFixes() {
    // 1. HandlePlayerSpawn: local player skin, team membership, position, and jetpack clear
    {
        Fixture f;
        const uint32_t localId = 1001u;
        const uint32_t teamId = 3101u;
        ServerWorld::SetLocalPlayer(localId);
        // Add a team element via ENTITY_ADD (type 13)
        {
            Pkt p(PktId::EntityAdd);
            p.Compressed(1, 4);
            WriteEntityCommon(p, teamId, Entity::kTypeTeam);
            const std::string tname = "Police";
            p.Compressed(static_cast<uint32_t>(tname.size()), 2);
            p.Bytes(reinterpret_cast<const uint8_t*>(tname.data()), tname.size());
            p.U8(40).U8(120).U8(255).Bit(true).U32(0);
            Check(f.Send(p), "ENTITY_ADD team");
        }
        // Give local player jetpack before respawn
        Script::RpcSetPedJetpack(localId, true);
        // Send PLAYER_SPAWN for local player with skin=280, interior=2, dim=5, team=teamId, rot=90 deg
        {
            Pkt sp(PktId::PlayerSpawn);
            sp.Id(localId).U8(0).F(150.f).F(-220.f).F(14.5f).F(90.f).U16(280).U8(2).U16(5).Id(teamId).U8(1);
            Check(f.Send(sp), "PLAYER_SPAWN local");
        }
        Check(ServerWorld::ModelOf(localId) == 280, "PLAYER_SPAWN stores local player skin");
        ServerWorld::TeamFields tf;
        Check(ServerWorld::CopyTeam(teamId, tf) && tf.players.size() == 1 && tf.players[0] == localId,
              "PLAYER_SPAWN updates team membership");
        f.Lua("local me = getLocalPlayer()\n"
              "assert(getElementModel(me) == 280, 'local skin mismatch: '..tostring(getElementModel(me)))\n"
              "assert(doesPedHaveJetPack(me) == false, 'jetpack should clear on spawn')\n"
              "local t = getPlayerTeam(me)\n"
              "assert(t and getTeamName(t) == 'Police', 'local team mismatch')\n");
    }

    // 2. HandlePlayerPureSync: contact-relative position, ping, and SPlayerPuresyncFlags
    {
        Fixture f;
        const uint32_t localId = 1001u;
        const uint32_t remoteId = 1002u;
        const uint32_t contactObj = 2201u;
        ServerWorld::SetLocalPlayer(localId);
        ServerWorld::NotePlayerSeen(remoteId);
        AddServerObject(f.handler, contactObj, 1337, 1000.f, 2000.f, 50.f);

        // SPlayerPuresyncFlags: inWater(0x01)=1, onGround(0x02)=0, hasJetPack(0x04)=1, ducked(0x08)=1,
        // hasContact(0x20)=1, choking(0x40)=1, onFire(0x01<<8)=1, syncingVelocity(0x04<<8)=0
        const uint16_t flags = 0x0001u | 0x0004u | 0x0008u | 0x0020u | 0x0040u | 0x0100u;
        Pkt ps(PktId::PlayerPureSync);
        ps.Id(remoteId).U8(0).Compressed16(137);
        ps.U8(0).Bit(false).Bit(false).U8(0).U8(0);  // keysync: buttons, no analog shoulder/trigger, stick 0,0
        ps.Bits(flags, 15);
        ps.Id(contactObj);            // contact element
        ps.Pos(2.5f, -3.0f, 1.25f);   // contact-relative offset
        ps.Bits(32768u, 16);          // heading ~0
        ps.U8(85).U8(100);            // health=85, armor=50
        ps.Bits(2048u, 12);           // camera rotation ~0
        Check(f.Send(ps), "PLAYER_PURESYNC with contact + flags + ping");

        float rx = 0.f, ry = 0.f, rz = 0.f;
        Check(ServerWorld::ElementPose(remoteId, rx, ry, rz) &&
                  Near(rx, 1002.5f, 0.05f) && Near(ry, 1997.0f, 0.05f) && Near(rz, 51.25f, 0.05f),
              "PLAYER_PURESYNC adds contact origin to relative position");
        Check(ServerWorld::PlayerPing(remoteId) == 137, "PLAYER_PURESYNC stores remote player ping");
        const auto pres = PedQueries::ReadPresentation(remoteId);
        Check(pres.inWater && !pres.onGround && pres.jetpack && pres.ducked && pres.choking && pres.onFire &&
                  pres.contactElement == contactObj,
              "PLAYER_PURESYNC stores SPlayerPuresyncFlags and contactElement");
        f.Lua("local p = {id = 1002, element = true}\n"
              "assert(getPlayerPing(p) == 137, 'ping mismatch')\n"
              "assert(isElementInWater(p) == true, 'inWater mismatch')\n"
              "assert(isPedOnGround(p) == false, 'onGround mismatch')\n"
              "assert(doesPedHaveJetPack(p) == true, 'jetpack mismatch')\n"
              "assert(isPedDucked(p) == true, 'ducked mismatch')\n"
              "assert(isPedChoking(p) == true, 'choking mismatch')\n"
              "assert(isPedOnFire(p) == true, 'onFire mismatch')\n"
              "local c = getPedContactElement(p)\n"
              "assert(c and c.id == 2201, 'contact element mismatch')\n");
    }

    // 3. ENTITY_ADD vehicle full hydration (paintjob, variants, plate, overrideLights, flags, headlightColor, doors)
    {
        Fixture f;
        const uint32_t vehId = 4100u;
        Pkt p(PktId::EntityAdd);
        p.Compressed(1, 4);
        WriteEntityCommon(p, vehId, Entity::kTypeVehicle);
        p.Pos(10.f, 20.f, 30.f).RotDeg(5.f, -10.f, 45.f);
        p.U16(420);                             // Taxi (hasDoors=true, taxiLight=true, custom sirens test below)
        p.FloatBits(850.f, 12, 0.f, 2047.5f);   // health
        p.Bits(0, 2);                           // blowState=0
        p.Bits(0, 2).U8(10).U8(20).U8(30);      // 1 color (RGB)
        p.Bits(2, 2);                           // paintjob=2
        for (int i = 0; i < 6; ++i) p.Bits(i == 0 ? 3u : 0u, 3);  // doors
        for (int i = 0; i < 4; ++i) p.Bits(i == 1 ? 2u : 0u, 2);  // wheels
        for (int i = 0; i < 7; ++i) p.Bits(0, 2);                 // panels
        for (int i = 0; i < 4; ++i) p.Bits(i == 0 ? 1u : 0u, 2);  // lights
        p.U8(3).U8(4);                          // variant=3, variant2=4
        // 6 door open ratios: door 2 = 1.0 (uncompressed=0, nonZero=1), others 0.0
        for (int i = 0; i < 6; ++i) p.Bit(false).Bit(i == 2);
        p.U8(1).U8(86);                         // 1 upgrade: 1086 (stereo)
        const uint8_t plate[8] = {'N', 'E', 'O', 'N', '7', '7', 0, 0};
        p.Bytes(plate, 8);
        p.Bits(2, 2);                           // overrideLights=2
        // 12 flags: landingGear(0), sirens(1), petrol(0), engine(1), locked(1), undamageable(1),
        // damageProof(1), frozen(1), derailed(0), derailable(1), trainDir(0), taxiLight(1)
        const bool flags[12] = {false, true, false, true, true, true, true, true, false, true, false, true};
        for (bool fl : flags) p.Bit(fl);
        p.Compressed(0, 1);                     // alpha=255
        p.Bit(true).U8(12).U8(34).U8(56);       // headlightColor
        p.Bit(false);                           // no handling
        // Custom sirens: hasSirens=1, count=1, type=2, 1 siren point (override=1, id=0, 3 floats, ARGB, minAlpha, 4 flags)
        p.Bit(true).U8(1).U8(2);
        p.Bit(true).U8(0).F(0.1f).F(0.2f).F(0.9f).U8(200).U8(255).U8(0).U8(0).U32(0).Bit(false).Bit(true).Bit(false).Bit(false);
        Check(f.Send(p), "ENTITY_ADD full vehicle");

        f.Lua("local v = {id = 4100, element = true}\n"
              "assert(getVehiclePaintjob(v) == 2, 'paintjob mismatch')\n"
              "local v1, v2 = getVehicleVariant(v)\n"
              "assert(v1 == 3 and v2 == 4, 'variant mismatch')\n"
              "assert(getVehiclePlateText(v) == 'NEON77', 'plate mismatch: '..tostring(getVehiclePlateText(v)))\n"
              "assert(getVehicleOverrideLights(v) == 2, 'overrideLights mismatch')\n"
              "assert(getVehicleSirensOn(v) == true, 'sirensOn mismatch')\n"
              "assert(isVehicleDamageProof(v) == true, 'damageProof mismatch')\n"
              "assert(isVehicleTaxiLightOn(v) == true, 'taxiLight mismatch')\n"
              "assert(getVehicleDoorState(v, 0) == 3, 'doorState mismatch')\n"
              "assert(getVehicleLightState(v, 0) == 1, 'lightState mismatch')\n"
              "assert(isElementFrozen(v) == true, 'vehicle frozen mismatch')\n"
              "local hr, hg, hb = getVehicleHeadLightColor(v)\n"
              "assert(hr == 12 and hg == 34 and hb == 56, 'headlight color mismatch')\n"
              "assert(getVehicleDoorOpenRatio(v, 2) > 0.9, 'door open ratio mismatch')\n"
              "assert(getVehicleUpgradeOnSlot(v, 10) == 1086, 'upgrade mismatch')\n");
    }

    // 4. RemoteVehicle::ApplyOccupied: 3D rot, health, ping, flags, and towed trailer pose
    {
        Fixture f;
        const uint32_t localId = 1001u;
        const uint32_t driverId = 1005u;
        const uint32_t vehId = 4200u;
        const uint32_t trailerId = 4201u;
        ServerWorld::SetLocalPlayer(localId);
        ServerWorld::NotePlayerSeen(driverId);
        auto addSimpleVeh = [&](uint32_t id, uint16_t model) {
            Pkt p(PktId::EntityAdd);
            p.Compressed(1, 4);
            WriteEntityCommon(p, id, Entity::kTypeVehicle);
            p.Pos(0.f, 0.f, 5.f).RotDeg(0.f, 0.f, 0.f).U16(model);
            p.FloatBits(1000.f, 12, 0.f, 2047.5f).Bits(0, 2);
            p.Bits(0, 2).U8(0).U8(0).U8(0).Bits(3, 2);
            for (int i = 0; i < 6; ++i) p.Bits(0, 3);
            for (int i = 0; i < 4; ++i) p.Bits(0, 2);
            for (int i = 0; i < 7; ++i) p.Bits(0, 2);
            for (int i = 0; i < 4; ++i) p.Bits(0, 2);
            p.U8(255).U8(255);
            if (Entity::VehicleModels::HasDoors(model)) {
                for (int i = 0; i < 6; ++i) p.Bit(false).Bit(false);
            }
            p.U8(0);
            const uint8_t pl[8] = {};
            p.Bytes(pl, 8).Bits(0, 2);
            for (int i = 0; i < 12; ++i) p.Bit(false);
            p.Compressed(0, 1).Bit(false).Bit(false).Bit(false);
            Check(f.Send(p), "ENTITY_ADD simple vehicle");
        };
        addSimpleVeh(vehId, 596);      // Police LS
        addSimpleVeh(trailerId, 435);  // Article Trailer

        VehicleSync::OccupiedSync occ;
        occ.latency = 88;
        occ.hasDriverBlock = true;
        occ.remoteModel = 596;
        occ.position = {310.f, -420.f, 18.f};
        occ.rotation = {12.f, -8.f, 135.f};
        occ.velocity = {1.5f, 0.5f, 0.f};
        occ.turnVelocity = {0.f, 0.f, 0.2f};
        occ.vehicleHealth = 640.f;
        occ.flags.sirenOrAlarm = true;
        occ.flags.smokeTrail = true;
        occ.flags.landingGearDown = false;
        occ.hasDoorRatios = true;
        occ.doorRatio[0] = 0.75f;
        occ.trailers.push_back({trailerId, {302.f, -428.f, 18.f}, {3.f, -2.f, 130.f}});

        RemoteVehicle::ApplyOccupied(driverId, vehId, 0, occ);

        Check(ServerWorld::PlayerPing(driverId) == 88, "ApplyOccupied records driver ping");
        ServerWorld::ActorSpawn vSnap, tSnap;
        Check(ServerWorld::CopyVisual(vehId, vSnap) && Near(vSnap.x, 310.f) && Near(vSnap.rotX, 12.f) &&
                  Near(vSnap.rotY, -8.f) && Near(vSnap.health, 640.f),
              "ApplyOccupied updates 3D rot, pos, and health in ServerWorld");
        Check(ServerWorld::CopyVisual(trailerId, tSnap) && Near(tSnap.x, 302.f) && Near(tSnap.rotX, 3.f),
              "ApplyOccupied updates towed trailer pose");
        float dx = 0.f, dy = 0.f, dz = 0.f;
        Check(ServerWorld::ElementPose(driverId, dx, dy, dz) && Near(dx, 310.f) && Near(dy, -420.f),
              "ApplyOccupied updates driver element pose");
        f.Lua("local v = {id = 4200, element = true}\n"
              "assert(getVehicleSirensOn(v) == true, 'occupied sirensOn mismatch')\n"
              "assert(isVehicleSmokeTrailEnabled(v) == true, 'occupied smokeTrail mismatch')\n"
              "assert(math.abs(getVehicleDoorOpenRatio(v, 2) - 0.75) < 0.05, 'occupied doorRatio mismatch')\n");
    }

    // 5. HandleVehicleInOut: action 8 (jack return), action 2 (abort door ratio), action 9 reason 5 (FAIL_DISTANCE)
    {
        Fixture f;
        const uint32_t localId = 1001u;
        const uint32_t victimId = 1006u;
        const uint32_t jackerId = 1007u;
        const uint32_t vehId = 4300u;
        ServerWorld::SetLocalPlayer(localId);
        ServerWorld::NotePlayerSeen(victimId);
        ServerWorld::NotePlayerSeen(jackerId);
        {
            Pkt p(PktId::EntityAdd);
            p.Compressed(1, 4);
            WriteEntityCommon(p, vehId, Entity::kTypeVehicle);
            p.Pos(1.f, 2.f, 3.f).RotDeg(0.f, 0.f, 0.f).U16(411);
            p.FloatBits(1000.f, 12, 0.f, 2047.5f).Bits(0, 2);
            p.Bits(0, 2).U8(0).U8(0).U8(0).Bits(3, 2);
            for (int i = 0; i < 6; ++i) p.Bits(0, 3);
            for (int i = 0; i < 4; ++i) p.Bits(0, 2);
            for (int i = 0; i < 7; ++i) p.Bits(0, 2);
            for (int i = 0; i < 4; ++i) p.Bits(0, 2);
            p.U8(255).U8(255);
            for (int i = 0; i < 6; ++i) p.Bit(false).Bit(false);
            p.U8(0);
            const uint8_t pl[8] = {};
            p.Bytes(pl, 8).Bits(0, 2);
            for (int i = 0; i < 12; ++i) p.Bit(false);
            p.Compressed(0, 1).Bit(false).Bit(false).Bit(false);
            Check(f.Send(p), "ENTITY_ADD jack vehicle");
        }
        RemoteVehicle::SetOccupant(victimId, vehId, 0);
        f.Lua("jackExit = nil; jackEnter = nil\n"
              "addEventHandler('onClientPlayerVehicleExit', root, function(veh, seat, jacker)\n"
              "  jackExit = {source.id, veh.id, seat, jacker and jacker.id or false}\n"
              "end)\n"
              "addEventHandler('onClientPlayerVehicleEnter', root, function(veh, seat)\n"
              "  jackEnter = {source.id, veh.id, seat}\n"
              "end)\n");

        // Action 8: VEHICLE_NOTIFY_JACK_RETURN
        {
            Pkt jk(PktId::VehicleInOut);
            jk.Id(jackerId).Id(vehId).Bits(0, 4).Bits(8, 4).Id(jackerId).Id(victimId);
            Check(f.Send(jk), "VEHICLE_INOUT action 8 notify_jack_return");
        }
        uint32_t occVeh = 0;
        uint8_t occSeat = 0;
        Check(!RemoteVehicle::FindOccupant(victimId, occVeh, occSeat), "jack return unseats victim");
        Check(RemoteVehicle::FindOccupant(jackerId, occVeh, occSeat) && occVeh == vehId && occSeat == 0,
              "jack return seats jacker");
        f.Lua("assert(jackExit and jackExit[1] == 1006 and jackExit[2] == 4300 and jackExit[4] == 1007, 'jackExit mismatch')\n"
              "assert(jackEnter and jackEnter[1] == 1007 and jackEnter[2] == 4300 and jackEnter[3] == 0, 'jackEnter mismatch')\n");

        // Action 2: VEHICLE_NOTIFY_IN_ABORT_RETURN with door 3 ratio 1.0
        {
            Pkt ab(PktId::VehicleInOut);
            ab.Id(victimId).Id(vehId).Bits(1, 4).Bits(2, 4).Bits(3, 3).Bit(false).Bit(true);
            Check(f.Send(ab), "VEHICLE_INOUT action 2 notify_in_abort_return");
        }
        f.Lua("assert(getVehicleDoorOpenRatio({id = 4300, element = true}, 3) > 0.9, 'abort door ratio mismatch')\n");

        // Action 9: VEHICLE_ATTEMPT_FAILED reason 5 (FAIL_DISTANCE) with updated vehicle position
        {
            Pkt fl(PktId::VehicleInOut);
            fl.Id(localId).Id(vehId).Bits(0, 4).Bits(9, 4).Bits(5, 8).Pos(777.f, -888.f, 22.f);
            Check(f.Send(fl), "VEHICLE_INOUT action 9 fail_distance");
        }
        float vx = 0.f, vy = 0.f, vz = 0.f;
        Check(ServerWorld::ElementPose(vehId, vx, vy, vz) && Near(vx, 777.f, 0.05f) && Near(vy, -888.f, 0.05f),
              "VEHICLE_ATTEMPT_FAILED reason 5 resyncs vehicle position");
    }
}

void TestRound2SyncAndExtendedRadarFixes() {
    // 1. Synced player/ped health, armor & position visible to Lua (PLAYER_PURESYNC, PED_SYNC, LIGHTSYNC,
    //    PLAYER_WASTED, PLAYER_SPAWN, LUA_ELEMENT_RPC SetElementHealth / SetPedArmor).
    {
        Fixture f;
        const uint32_t localId = 2001u;
        const uint32_t remoteId = 2002u;
        const uint32_t pedId = 2010u;
        ServerWorld::SetLocalPlayer(localId);
        ServerWorld::NotePlayerSeen(remoteId);
        {
            Pkt ped(PktId::EntityAdd);
            ped.Compressed(1, 4);
            WriteEntityCommon(ped, pedId, Entity::kTypePed);
            ped.Pos(0.f, 0.f, 5.f).Compressed(28, 2).Bits(32768, 16)
                .U8(100).U8(0).Bit(false)
                .Bit(false).Bit(true).Bit(false).Bit(false)
                .Compressed(0, 1).U8(0).U8(0).U8(0xFF).U8(0).Bit(false);
            Check(f.Send(ped), "ENTITY_ADD ped for sync vitals test");
        }

        // Set a client-side override first so we prove network sync replaces stale client health.
        f.Lua("setElementHealth({id = 2002, element = true}, 12)");

        // PLAYER_PURESYNC for remote player: health 67, armor 42.5 (raw 85).
        {
            Pkt p(PktId::PlayerPureSync);
            p.Id(remoteId).U8(0).Compressed(33, 2);
            p.U8(0).Bit(false).Bit(false).U8(0).U8(0);
            p.Bits(0x0002u, 15);
            p.Pos(11.f, 22.f, 33.f);
            p.Bits(32768u, 16);
            p.U8(67).U8(85).Bits(2048u, 12);
            Check(f.Send(p), "PLAYER_PURESYNC remote vitals");
        }
        f.Lua("local p = {id = 2002, element = true}\n"
              "assert(math.abs(getElementHealth(p) - 67) < 0.1, 'remote player health mismatch: ' .. tostring(getElementHealth(p)))\n"
              "assert(math.abs(getPedArmor(p) - 42.5) < 0.1, 'remote player armor mismatch: ' .. tostring(getPedArmor(p)))\n"
              "assert(math.abs(getPlayerArmor(p) - 42.5) < 0.1, 'remote getPlayerArmor mismatch')\n");

        // PED_SYNC for server ped: position (120, -45, 14), health 54, armor 30.
        {
            Pkt p(PktId::PedSync);
            p.Id(pedId).U8(0);
            const uint8_t ucFlags = 0x01u | 0x08u | 0x10u; // pos + health + armor
            p.U8(ucFlags).U8(0);
            p.Pos(120.f, -45.f, 14.f).F32(54.f).F32(30.f);
            Check(f.Send(p), "PED_SYNC pos/health/armor");
        }
        f.Lua("local ped = {id = 2010, element = true}\n"
              "local px, py, pz = getElementPosition(ped)\n"
              "assert(math.abs(px - 120) < 0.05 and math.abs(py + 45) < 0.05 and math.abs(pz - 14) < 0.05, 'ped sync pos mismatch')\n"
              "assert(math.abs(getElementHealth(ped) - 54) < 0.1, 'ped sync health mismatch')\n"
              "assert(math.abs(getPedArmor(ped) - 30) < 0.1, 'ped sync armor mismatch')\n");

        // PLAYER_WASTED zeroes health & armor; PLAYER_SPAWN resets to 100 / 0.
        {
            Pkt w(PktId::PlayerWasted);
            w.Id(remoteId).Id(localId).Bits(24, 6).Bits(0, 3).Bit(false).U8(1).Compressed(0, 4).Compressed(0, 4);
            Check(f.Send(w), "PLAYER_WASTED zeroes vitals");
        }
        f.Lua("local p = {id = 2002, element = true}\n"
              "assert(getElementHealth(p) == 0, 'wasted health not zero')\n"
              "assert(getPedArmor(p) == 0, 'wasted armor not zero')\n");
        {
            Pkt sp(PktId::PlayerSpawn);
            sp.Id(remoteId).U8(0).F32(5.f).F32(6.f).F32(7.f).F32(1.f).U16(29).U8(0).U16(0).Id(0).U8(2);
            Check(f.Send(sp), "PLAYER_SPAWN restores vitals");
        }
        f.Lua("local p = {id = 2002, element = true}\n"
              "assert(math.abs(getElementHealth(p) - 100) < 0.1, 'spawn health not 100')\n"
              "assert(getPedArmor(p) == 0, 'spawn armor not 0')\n");

        // LUA_ELEMENT_RPC SetElementHealth & SetPedArmor visible in Lua.
        {
            Pkt h(PktId::LuaElementRpc);
            h.U8(MtaIds::Rpc::SetElementHealth).Id(pedId).F32(81.f).U8(0);
            Check(f.Send(h), "LUA_ELEMENT_RPC SetElementHealth");
            Pkt a(PktId::LuaElementRpc);
            a.U8(MtaIds::Rpc::SetPedArmor).Id(pedId).U8(100).U8(0); // 100 / 1.25 = 80.0
            Check(f.Send(a), "LUA_ELEMENT_RPC SetPedArmor");
        }
        f.Lua("local ped = {id = 2010, element = true}\n"
              "assert(math.abs(getElementHealth(ped) - 81) < 0.1, 'RPC health mismatch')\n"
              "assert(math.abs(getPedArmor(ped) - 80) < 0.1, 'RPC armor mismatch')\n");
    }

    // 2. Unoccupied vehicle sync + start sync + occupied parts damage & onFire.
    {
        Fixture f;
        constexpr uint8_t kPktUnoccVehStartSync = 54;
        constexpr uint8_t kPktUnoccVehSync = 56;
        constexpr uint8_t kPktVehiclePureSync = 33;
        const uint32_t localId = 2101u;
        const uint32_t driverId = 2102u;
        const uint32_t vehId = 5100u;
        ServerWorld::SetLocalPlayer(localId);
        ServerWorld::NotePlayerSeen(driverId);
        ServerWorld::NoteVehicle(vehId, 537); // train model (also supports derailed)

        // UNOCCUPIED_VEHICLE_STARTSYNC updates ServerWorld pose/health.
        {
            Pkt st(kPktUnoccVehStartSync);
            st.Id(vehId)
              .F32(10.f).F32(20.f).F32(30.f)
              .F32(1.f).F32(2.f).F32(90.f)
              .F32(0.f).F32(0.f).F32(0.f)
              .F32(0.f).F32(0.f).F32(0.f)
              .F32(720.f);
            Check(f.Send(st), "UNOCCUPIED_VEHICLE_STARTSYNC");
        }
        f.Lua("local v = {id = 5100, element = true}\n"
              "local x, y, z = getElementPosition(v)\n"
              "assert(math.abs(x - 10) < 0.05 and math.abs(y - 20) < 0.05 and math.abs(z - 30) < 0.05, 'start sync pos')\n"
              "assert(math.abs(getElementHealth(v) - 720) < 0.5, 'start sync health')\n");

        // UNOCCUPIED_VEHICLE_SYNC updates pos, rot, health, engineOn, derailed.
        {
            VehicleSync::UnoccupiedUpdate u;
            u.vehicleId = vehId;
            u.timeContext = 0;
            u.syncPosition = true;
            u.position = {333.f, -444.f, 15.f};
            u.syncRotation = true;
            u.rotation = {0.f, 0.f, 180.f};
            u.syncHealth = true;
            u.health = 615.f;
            u.engineOn = true;
            u.derailed = true;
            Net::BitStreamWriter w;
            w.Write(kPktUnoccVehSync);
            VehicleSync::WriteUnoccupiedEntry(w, u);
            Check(f.handler.handlePacket(99, w.GetData(), w.GetByteLength(), w.GetBitLength()),
                  "UNOCCUPIED_VEHICLE_SYNC");
        }
        f.Lua("local v = {id = 5100, element = true}\n"
              "local x, y, z = getElementPosition(v)\n"
              "assert(math.abs(x - 333) < 0.2 and math.abs(y + 444) < 0.2 and math.abs(z - 15) < 0.2, 'unocc pos')\n"
              "assert(math.abs(getElementHealth(v) - 615) < 2.0, 'unocc health')\n"
              "assert(getVehicleEngineState(v) == true, 'unocc engineOn')\n"
              "assert(isTrainDerailed(v) == true, 'unocc derailed')\n");

        // Occupied vehicle puresync: parts damage + onFire + driver vitals.
        const uint32_t carId = 5101u;
        ServerWorld::NoteVehicle(carId, 411);
        RemoteVehicle::SetOccupant(driverId, carId, 0);
        {
            Pkt p(kPktVehiclePureSync);
            p.Id(driverId).U8(0).Compressed(22, 2);
            p.U8(0).Bit(false).Bit(false).U8(0).U8(0);
            p.U32(411);
            p.Pos(50.f, 60.f, 70.f).RotDeg(0.f, 0.f, 45.f);
            p.Bit(false).Bit(false); // zero velocity & turn velocity
            p.FloatBits(550.f, 12, 0.f, 2047.5f);
            p.Bit(false); // no trailers
            p.U8(88).U8(60); // driver health 88, armor 30
            p.Bits(0x001u, 11); // landingGearDown
            for (int d = 0; d < 4; ++d) p.Bit(false).Bit(false); // doors closed
            // ReadPartsState: syncDoors=1, syncWheels=1, syncPanels=0, syncLights=1 (bits = 0x0B)
            p.Bits(0x0Bu, 4);
            // doors nonzero: [4, 2, 0, 0, 1, 3]
            p.Bit(true).Bits(4, 3).Bits(2, 3).Bits(0, 3).Bits(0, 3).Bits(1, 3).Bits(3, 3);
            // wheels nonzero: [1, 2, 0, 1]
            p.Bit(true).Bits(1, 2).Bits(2, 2).Bits(0, 2).Bits(1, 2);
            // lights nonzero: [1, 0, 1, 0]
            p.Bit(true).Bits(1, 2).Bits(0, 2).Bits(1, 2).Bits(0, 2);
            // onFire = true
            p.Bit(true);
            Check(f.Send(p), "PLAYER_VEHICLE_PURESYNC parts damage + onFire");
        }
        f.Lua("local c = {id = 5101, element = true}\n"
              "local d = {id = 2102, element = true}\n"
              "assert(getVehicleDoorState(c, 0) == 4 and getVehicleDoorState(c, 5) == 3, 'occ door damage')\n"
              "local fl, rl, fr, rr = getVehicleWheelStates(c)\n"
              "assert(fl == 1 and rl == 2 and fr == 0 and rr == 1, 'occ wheel damage')\n"
              "assert(getVehicleLightState(c, 0) == 1 and getVehicleLightState(c, 2) == 1, 'occ light damage')\n"
              "assert(isElementOnFire(c) == true, 'occ vehicle onFire')\n"
              "assert(math.abs(getElementHealth(d) - 88) < 0.1, 'occ driver health')\n"
              "assert(math.abs(getPedArmor(d) - 30) < 0.1, 'occ driver armor')\n");
    }

    // 3. KeySync vehicle branch (turret + hydraulics + choking/duck cleared) & outbound vehicle codec.
    {
        Fixture f;
        constexpr uint8_t kPktKeySync = 31;
        const uint32_t localId = 2201u;
        const uint32_t driverId = 2202u;
        const uint32_t tankId = 5200u;
        ServerWorld::SetLocalPlayer(localId);
        ServerWorld::NotePlayerSeen(driverId);
        ServerWorld::NoteVehicle(tankId, 432); // Rhino (HasTurret == true)
        RemoteVehicle::SetOccupant(driverId, tankId, 0);
        // Install hydraulics (1087) via server RPC ADD_VEHICLE_UPGRADE so ReadKeysync exercises turret + hydraulics.
        {
            Pkt upg(PktId::LuaElementRpc);
            upg.U8(MtaIds::Rpc::AddVehicleUpgrade).Id(tankId).U16(1087);
            Check(f.Send(upg), "LUA_ELEMENT_RPC AddVehicleUpgrade hydraulics 1087");
        }
        Check(Script::VehicleHasUpgrade(tankId, 1087), "VehicleHasUpgrade detects hydraulics 1087");
        f.Lua("assert(getVehicleUpgradeOnSlot({id = 5200, element = true}, 9) == 1087, 'hydraulics slot 9 mismatch')");

        // Pre-set ducked & choking so we verify bSyncingVehicle clears them instead of applying bit 0/1.
        PedQueries::Keys(driverId, true, true);
        {
            Pkt k(kPktKeySync);
            k.Id(driverId).U8(0).Bit(false).Bit(false).U8(0).U8(0);
            k.Bits(2048u, 12).Bits(2048u, 12);
            // SKeysyncFlags = 0x0B (duck=1, choke=1, syncingVehicle=1): vehicle branch must ignore duck/choke!
            k.Bits(0x0Bu, 4);
            // SVehicleTurretSync: h = +0.5 rad, v = -0.25 rad
            constexpr float kPi = 3.14159265f;
            const uint16_t rawH = static_cast<uint16_t>(static_cast<int16_t>(std::lround(0.5f * (32767.f / kPi))));
            const uint16_t rawV = static_cast<uint16_t>(static_cast<int16_t>(std::lround(-0.25f * (32767.f / kPi))));
            k.U16(rawH).U16(rawV);
            // Hydraulics right-stick shorts
            k.U16(0x0010u).U16(0xFFF0u);
            Check(f.Send(k), "PLAYER_KEYSYNC bSyncingVehicle turret + hydraulics");
        }
        f.Lua("local t = {id = 5200, element = true}\n"
              "local th, tv = getVehicleTurretPosition(t)\n"
              "assert(math.abs(th - 0.5) < 0.01 and math.abs(tv + 0.25) < 0.01, 'keysync turret mismatch')\n");
        const auto pres = PedQueries::ReadPresentation(driverId);
        Check(!pres.ducked && !pres.choking, "keysync vehicle branch clears ducked & choking");

        // Verify outbound WriteDriverKeysync includes hydraulics 32-bit tail when hasHydraulics is true.
        VehicleSync::DriverKeysyncIn kNoHyd;
        kNoHyd.model = 432;
        kNoHyd.turretX = 0.5f;
        kNoHyd.turretY = -0.25f;
        kNoHyd.hasHydraulics = false;
        Net::BitStreamWriter wNoHyd, wHyd;
        VehicleSync::WriteDriverKeysync(wNoHyd, kNoHyd);
        VehicleSync::DriverKeysyncIn kHyd = kNoHyd;
        kHyd.hasHydraulics = true;
        kHyd.rightStickX = 64;
        kHyd.rightStickY = -64;
        VehicleSync::WriteDriverKeysync(wHyd, kHyd);
        Check(wHyd.GetBitLength() == wNoHyd.GetBitLength() + 32,
              "WriteDriverKeysync writes 32-bit hydraulics right-stick when hasHydraulics is true");

        // Verify outbound WriteDriverPuresync writes non-zero doorRatio + onFire bit.
        VehicleSync::DriverPuresyncIn dp;
        dp.model = 411;
        dp.seat = 0;
        dp.doorRatio[0] = 0.5f;
        dp.doorRatio[1] = 1.0f;
        dp.onFire = true;
        Net::BitStreamWriter wDp;
        Check(VehicleSync::WriteDriverPuresync(wDp, dp), "WriteDriverPuresync succeeds with doorRatios & onFire");
        // Last bit of WriteDriverPuresync must be onFire == 1.
        const size_t totalBits = wDp.GetBitLength();
        Net::BitStreamReader rDp(wDp.GetData(), wDp.GetByteLength(), totalBits);
        while (rDp.GetRemainingBits() > 1) {
            uint8_t skip = 0;
            Check(rDp.ReadBits(&skip, 1), "skip WriteDriverPuresync bits");
        }
        uint8_t onFireBit = 0;
        Check(rDp.ReadBits(&onFireBit, 1) && (onFireBit & 1u) == 1u,
              "WriteDriverPuresync writes trailing onFire bit");
    }

    // 4. Extended Radar F11 dynamic square world bounds & custom tiles (EXTENDED_RADAR.md:90-99).
    {
        Fixture f;
        Script::ResetRadarMapTiles();
        const std::string baseSnap = ServerWorld::MapSnapshot(100.f, 200.f, 0.5f);
        Check(baseSnap.find("W -3000.0 3000.0 -3000.0 3000.0\n") != std::string::npos,
              "MapSnapshot emits default stock [-3000, 3000] bounds when no custom tiles are registered");
        Check(baseSnap.find("\nT ") == std::string::npos,
              "MapSnapshot emits no T lines when no custom tiles are registered");

        // Build minimal valid RenderWare TXD and load via resource script.
        Net::BitStreamWriter txdW;
        const auto rwChunk = [&](uint32_t type, uint32_t size) {
            txdW.Write(type);
            txdW.Write(size);
            txdW.Write(uint32_t{0x1803ffff});
        };
        rwChunk(0x16, 152);
        rwChunk(1, 4);
        txdW.Write(uint16_t{1});
        txdW.Write(uint16_t{2});
        rwChunk(0x15, 112);
        rwChunk(1, 100);
        uint8_t raster[100] = {};
        raster[0] = 9;
        raster[8] = 'a';
        raster[76] = 'D'; raster[77] = 'X'; raster[78] = 'T'; raster[79] = '1';
        raster[80] = 4; raster[82] = 4; raster[84] = 4; raster[85] = 1;
        raster[86] = 4; raster[87] = 8; raster[88] = 8;
        txdW.WriteBytes(raster, sizeof(raster));
        rwChunk(3, 0);
        // Serialize the raw TXD bytes as a decimal-escaped Lua string literal (works in both Lua 5.1 and 5.3).
        std::string txdLuaLit = "\"";
        const uint8_t* txdBytes = txdW.GetData();
        for (size_t i = 0; i < txdW.GetByteLength(); ++i) {
            char esc[8];
            std::snprintf(esc, sizeof(esc), "\\%03u", static_cast<unsigned>(txdBytes[i]));
            txdLuaLit += esc;
        }
        txdLuaLit += "\"";

        auto feedResourceLua = [](uint16_t resId, const std::string& src) {
            uLongf packedLen = compressBound(src.size());
            std::vector<uint8_t> packed(packedLen);
            compress2(packed.data(), &packedLen, reinterpret_cast<const Bytef*>(src.data()), src.size(),
                      Z_DEFAULT_COMPRESSION);
            packed.resize(packedLen);
            const uint32_t orig = static_cast<uint32_t>(src.size());
            std::vector<uint8_t> item = {static_cast<uint8_t>(orig >> 24), static_cast<uint8_t>(orig >> 16),
                                         static_cast<uint8_t>(orig >> 8), static_cast<uint8_t>(orig)};
            item.insert(item.end(), packed.begin(), packed.end());
            std::vector<uint8_t> body = {static_cast<uint8_t>(resId & 0xFF), static_cast<uint8_t>(resId >> 8), 1, 0};
            const uint32_t len = static_cast<uint32_t>(item.size());
            for (int i = 0; i < 4; ++i) body.push_back(static_cast<uint8_t>((len >> (8 * i)) & 0xFF));
            body.insert(body.end(), item.begin(), item.end());
            Check(Script::ActiveVmFeedScripts(body.data(), body.size(), body.size() * 8), "feed ext_radar_test");
            Script::ActiveVmPulseResources();
        };

        Net::ResourceStartInfo info;
        info.name = "ext_radar_test";
        info.resourceId = 78;
        info.entityId = 0x6100;
        info.dynamicEntityId = 0x6200;
        info.noClientCacheScripts = 1;
        info.startCounter = 1;
        Script::ActiveVmOnResourceStart(info);
        feedResourceLua(78,
                        "local txd = engineLoadTXD(" + txdLuaLit + ")\n"
                        "assert(txd, 'engineLoadTXD failed')\n"
                        "assert(engineSetRadarMapTile(38, 20, txd) == true, 'engineSetRadarMapTile failed')\n"
                        "setElementData(root, 'r2_radar_ok', true)\n");
        f.Lua("assert(getElementData(root, 'r2_radar_ok') == true, 'ext_radar_test script did not run')\n");

        const std::string extSnap = ServerWorld::MapSnapshot(9200.f, -200.f, 0.f);
        Check(extSnap.find("T 38 20\n") != std::string::npos,
              "MapSnapshot emits registered extended radar tile T 38 20");
        float minX = 0.f, maxX = 0.f, minY = 0.f, maxY = 0.f;
        std::vector<std::pair<int, int>> tiles;
        Script::CopyRadarMapSnapshotInfo(minX, maxX, minY, maxY, tiles);
        Check(Near(minX, -3000.f, 0.1f) && Near(maxX, 9500.f, 0.1f),
              "Extended radar X bounds union stock [-3000,3000] and tile 38 [9000,9500]");
        Check(Near(maxX - minX, maxY - minY, 0.1f),
              "Extended radar bounds expand shorter Y axis to keep square world scale");
        Check(tiles.size() == 1 && tiles[0].first == 38 && tiles[0].second == 20,
              "CopyRadarMapSnapshotInfo returns exact registered tile coordinate");

        // Stopping the resource resets its radar tiles and shrinks F11 bounds back to stock [-3000, 3000].
        const uint8_t stopBody[2] = {78, 0};
        Script::ActiveVmOnResourceStop(stopBody, sizeof(stopBody), sizeof(stopBody) * 8);
        const std::string resetSnap = ServerWorld::MapSnapshot(0.f, 0.f, 0.f);
        Check(resetSnap.find("W -3000.0 3000.0 -3000.0 3000.0\n") != std::string::npos,
              "MapSnapshot shrinks back to [-3000, 3000] after tile reset");
    }
}

void TestRound3ElementRpcAndJetpackFixes() {
    Fixture f;

    // Seed local player (10), remote player (20), team (30), vehicle (40), ped (50), and object (60).
    ServerWorld::SetLocalPlayer(10);
    ServerWorld::NotePlayerSeen(20);
    ServerWorld::NotePlayerSkin(10, 7);
    ServerWorld::NotePlayerSkin(20, 29);
    {
        Pkt p(PktId::EntityAdd);
        p.Compressed(1, 4);
        WriteEntityCommon(p, 30, Entity::kTypeTeam);
        const std::string tname = "Alpha";
        p.Compressed(static_cast<uint32_t>(tname.size()), 2);
        p.Bytes(reinterpret_cast<const uint8_t*>(tname.data()), tname.size());
        p.U8(255).U8(128).U8(0).Bit(true).U32(0);
        Check(f.Send(p), "ENTITY_ADD team for Round 3");
    }
    ServerWorld::NotePlayerTeam(10, 30);
    ServerWorld::NotePlayerTeam(20, 30);
    ServerWorld::NoteVehicle(40, 411);
    {
        Pkt ped(PktId::EntityAdd);
        ped.Compressed(1, 4);
        WriteEntityCommon(ped, 50, Entity::kTypePed);
        ped.Pos(10.f, 20.f, 5.f).Compressed(45, 2).Bits(32768, 16)
            .U8(100).U8(0).Bit(false)
            .Bit(false).Bit(true).Bit(false).Bit(false)
            .Compressed(0, 1).U8(0).U8(0).U8(0xFF).U8(0).Bit(false);
        Check(f.Send(ped), "ENTITY_ADD ped for Round 3");
    }
    AddServerObject(f.handler, 60, 1337, 1.f, 2.f, 3.f);

    // Track onClientElementModelChange events in Lua.
    f.Lua(
        "_G.modelChanges = {}\n"
        "addEventHandler('onClientElementModelChange', root, function(oldM, newM)\n"
        "  table.insert(_G.modelChanges, {el = source, oldM = oldM, newM = newM})\n"
        "end)\n");

    // 1. SetElementModel on vehicle (with optional variant1/variant2), player, and object (CElementRPCs.cpp:536-647).
    {
        Pkt p(77);
        p.U8(MtaIds::Rpc::SetElementModel).Id(40).U16(560).U8(2).U8(4);
        Check(f.Send(p), "SetElementModel vehicle RPC succeeds");
        Check(ServerWorld::ModelOf(40) == 560, "SetElementModel updates vehicle model to 560");
    }
    {
        Pkt p(77);
        p.U8(MtaIds::Rpc::SetElementModel).Id(20).U16(105);
        Check(f.Send(p), "SetElementModel player RPC succeeds");
        Check(ServerWorld::ModelOf(20) == 105, "SetElementModel updates player skin to 105");
    }
    {
        Pkt p(77);
        p.U8(MtaIds::Rpc::SetElementModel).Id(60).U16(1440);
        Check(f.Send(p), "SetElementModel object RPC succeeds");
        Check(ServerWorld::ModelOf(60) == 1440, "SetElementModel updates object model to 1440");
    }
    f.Pump();
    f.Lua(
        "assert(#_G.modelChanges == 3, 'expected 3 onClientElementModelChange events, got ' .. tostring(#_G.modelChanges))\n"
        "assert(_G.modelChanges[1].oldM == 411 and _G.modelChanges[1].newM == 560, 'vehicle model change args')\n"
        "assert(_G.modelChanges[2].oldM == 29 and _G.modelChanges[2].newM == 105, 'player model change args')\n"
        "assert(_G.modelChanges[3].oldM == 1337 and _G.modelChanges[3].newM == 1440, 'object model change args')\n"
        "local v = {id = 40, element = true}\n"
        "local v1, v2 = getVehicleVariant(v)\n"
        "assert(v1 == 2 and v2 == 4, 'vehicle SetElementModel variants applied')\n"
        "local o = {id = 60, element = true}\n"
        "assert(getElementModel(o) == 1440, 'object Lua model updated')\n");

    // 2. SetElementDimension on a team propagates to all team members and updates local dimension (CElementRPCs.cpp:281-317).
    {
        Pkt p(77);
        p.U8(MtaIds::Rpc::SetElementDimension).Id(30).U16(77);
        Check(f.Send(p), "SetElementDimension team RPC succeeds");
        Check(ServerWorld::DimensionOf(10) == 77, "team dimension updates local player member");
        Check(ServerWorld::DimensionOf(20) == 77, "team dimension updates remote player member");
        Check(ServerWorld::LocalDimension() == 77, "team dimension updates local streamer dimension");
    }

    // 3. SetVehicleRotation, SetVehicleEngineState, SetElementFrozen/SetVehicleFrozen, SetPedFrozen Lua state parity.
    {
        Pkt p(77);
        p.U8(MtaIds::Rpc::SetVehicleRotation).Id(40).F32(12.5f).F32(-4.0f).F32(185.0f).U8(3);
        Check(f.Send(p), "SetVehicleRotation RPC succeeds");
        Check(ServerWorld::SyncTimeContext(40) == 3, "SetVehicleRotation updates sync time context");
    }
    {
        Pkt p(77);
        p.U8(MtaIds::Rpc::SetVehicleEngineState).Id(40).Bit(true);
        Check(f.Send(p), "SetVehicleEngineState RPC succeeds");
    }
    {
        Pkt p(77);
        p.U8(MtaIds::Rpc::SetVehicleFrozen).Id(40).Bit(true);
        Check(f.Send(p), "SetVehicleFrozen RPC succeeds");
    }
    {
        Pkt p(77);
        p.U8(MtaIds::Rpc::SetElementFrozen).Id(60).Bit(true);
        Check(f.Send(p), "SetElementFrozen object RPC succeeds");
    }
    {
        Pkt p(77);
        p.U8(MtaIds::Rpc::SetPedFrozen).Id(50).Bit(true);
        Check(f.Send(p), "SetPedFrozen RPC succeeds");
    }
    f.Pump();
    f.Lua(
        "local v = {id = 40, element = true}\n"
        "local rx, ry, rz = getElementRotation(v)\n"
        "assert(math.abs(rx - 12.5) < 0.01 and math.abs(ry + 4.0) < 0.01 and math.abs(rz - 185.0) < 0.01, 'SetVehicleRotation visible to Lua')\n"
        "assert(getVehicleEngineState(v) == true, 'SetVehicleEngineState visible to Lua')\n"
        "assert(isElementFrozen(v) == true, 'SetVehicleFrozen visible to Lua')\n"
        "local o = {id = 60, element = true}\n"
        "assert(isElementFrozen(o) == true, 'SetElementFrozen on object visible to Lua')\n"
        "local p = {id = 50, element = true}\n"
        "assert(isElementFrozen(p) == true, 'SetPedFrozen visible to Lua')\n");

    // 4. PedQueries::Jetpack sync from GivePedJetpack / RemovePedJetpack RPCs.
    {
        Pkt p(77);
        p.U8(MtaIds::Rpc::GivePedJetpack).Id(10);
        Check(f.Send(p), "GivePedJetpack RPC succeeds");
        f.Pump();
        const auto presOn = PedQueries::ReadPresentation(10);
        Check(presOn.hasJetpack && presOn.jetpack, "GivePedJetpack marks jetpack active in PedQueries");

        Pkt p2(77);
        p2.U8(MtaIds::Rpc::RemovePedJetpack).Id(10);
        Check(f.Send(p2), "RemovePedJetpack RPC succeeds");
        f.Pump();
        const auto presOff = PedQueries::ReadPresentation(10);
        Check(presOff.hasJetpack && !presOff.jetpack, "RemovePedJetpack clears jetpack flag in PedQueries");
    }
}

void TestRound4CursorSyncIntervalsAndSpawnFixes() {
    Fixture f;

    // 1. CResource::ShowCursor + CCore::ForceCursorVisible: toggleControls refcount & orthogonality to isControlEnabled.
    {
        Check(!Controls::AreCursorControlsDisabled(), "cursor controls enabled initially");
        Check(Controls::MaskGetter(Controls::Getter::Weapon, 255) == 255, "Weapon getter passes through initially");

        // Resource A shows cursor WITHOUT toggling controls.
        Script::GuiServerShowCursor("resA", 1, true, false);
        Check(Script::GuiCursorShown(), "resA cursor shown");
        Check(!Controls::AreCursorControlsDisabled(), "toggleControls=false keeps controls enabled");
        Check(Controls::MaskGetter(Controls::Getter::Accelerate, 255) == 255, "Accelerate passes with toggleControls=false");

        // Resource B shows cursor WITH toggling controls.
        Script::GuiServerShowCursor("resB", 1, true, true);
        Check(Script::GuiCursorShown(), "cursor still shown with resA+resB");
        Check(Controls::AreCursorControlsDisabled(), "toggleControls=true disables controls");
        Check(Controls::MaskGetter(Controls::Getter::Accelerate, 255) == 0, "Accelerate masked while cursor toggles controls");
        Check(Controls::MaskGetter(Controls::Getter::PedWalkLeftRight, -128) == 0, "Axis masked while cursor toggles controls");
        // Must remain orthogonal to toggleControl / isControlEnabled (desktop CKeyBinds.cpp:2109).
        Check(Controls::IsControlEnabled("accelerate"), "isControlEnabled unaffected by cursor toggleControls");
        bool scriptEnabled = false;
        Check(Controls::GetScriptControlEnabled("fire", scriptEnabled) && scriptEnabled,
              "GetScriptControlEnabled unaffected by cursor toggleControls");

        // Stopping resB releases the toggleControls hold while resA keeps the cursor visible.
        Script::GuiDropResource("resB", 0, 1);
        Check(Script::GuiCursorShown(), "resA keeps cursor shown after resB stops");
        Check(!Controls::AreCursorControlsDisabled(), "dropping resB restores controls");
        Check(Controls::MaskGetter(Controls::Getter::Accelerate, 255) == 255, "Accelerate restored after resB stops");

        // Lua showCursor(true, true) then showCursor(true, false) toggles controls cleanly for the same resource.
        f.Lua("assert(showCursor(true, true) == true)");
        Check(Controls::AreCursorControlsDisabled(), "Lua showCursor(true, true) disables controls");
        f.Lua("assert(showCursor(true, false) == true)");
        Check(!Controls::AreCursorControlsDisabled(), "Lua showCursor(true, false) re-enables controls");
        Check(Script::GuiCursorShown(), "cursor stays shown when switching toggleControls to false");
        f.Lua("assert(showCursor(false) == true)");
        Script::GuiDropResource("resA", 0, 1);
        Check(!Script::GuiCursorShown() && !Controls::AreCursorControlsDisabled(),
              "all cursor and toggleControls holds cleared");
    }

    // 2. CWorldRPCs::SetSyncIntervals (RPC 88) updates all 10 CTickRateSettings fields and ResetSession restores defaults.
    {
        const auto defaults = ServerWorld::GetSyncIntervals();
        Check(defaults.pureSync == 100 && defaults.lightSync == 1500 && defaults.camSync == 500 &&
              defaults.pedSync == 400 && defaults.unoccupiedVehicle == 400 && defaults.objectSync == 500 &&
              defaults.keySyncRotation == 100 && defaults.keySyncAnalogMove == 100 &&
              defaults.pedSyncerDistance == 100 && defaults.unoccupiedVehicleSyncerDistance == 130,
              "SyncIntervals start at desktop CTickRateSettings defaults");

        Pkt p(76);
        p.U8(MtaIds::Rpc::SetSyncIntervals);
        const int32_t custom[10] = {50, 2000, 450, 250, 300, 600, 40, 60, 120, 180};
        for (int i = 0; i < 10; ++i) p.U32(static_cast<uint32_t>(custom[i]));
        Check(f.Send(p), "SET_SYNC_INTERVALS RPC handled");

        const auto live = ServerWorld::GetSyncIntervals();
        Check(live.pureSync == 50 && live.lightSync == 2000 && live.camSync == 450 &&
              live.pedSync == 250 && live.unoccupiedVehicle == 300 && live.objectSync == 600 &&
              live.keySyncRotation == 40 && live.keySyncAnalogMove == 60 &&
              live.pedSyncerDistance == 120 && live.unoccupiedVehicleSyncerDistance == 180,
              "SET_SYNC_INTERVALS applied all 10 intervals");

        // Defensive fallback on invalid <= 0 intervals.
        Pkt bad(76);
        bad.U8(MtaIds::Rpc::SetSyncIntervals);
        for (int i = 0; i < 10; ++i) bad.U32(static_cast<uint32_t>(i == 0 ? 0 : -5));
        Check(f.Send(bad), "SET_SYNC_INTERVALS handles non-positive values safely");
        const auto safe = ServerWorld::GetSyncIntervals();
        Check(safe.pureSync == 100 && safe.pedSync == 400 && safe.unoccupiedVehicle == 400,
              "non-positive sync intervals fall back to desktop defaults");

        ServerWorld::ResetSession();
        const auto afterReset = ServerWorld::GetSyncIntervals();
        Check(afterReset.pureSync == 100 && afterReset.pedSyncerDistance == 100 &&
              afterReset.unoccupiedVehicleSyncerDistance == 130,
              "ResetSession restores default SyncIntervals");
    }

    // 3. CPacketHandler::Packet_PlayerSpawn: short packet preserves SyncTimeContext, full packet updates local dimension.
    {
        ServerWorld::SetLocalPlayer(10);
        ServerWorld::NotePlayerSkin(10, 7);
        ServerWorld::SetSyncTimeContext(10, 9);

        // Short PLAYER_SPAWN (no team/context tail) must NOT zero SyncTimeContext.
        Pkt shortSpawn(PktId::PlayerSpawn);
        shortSpawn.Id(10).U8(0).F32(10.f).F32(20.f).F32(30.f).F32(1.5f).U16(280).U8(2).U16(15);
        Check(f.Send(shortSpawn), "short PLAYER_SPAWN handled");
        Check(ServerWorld::SyncTimeContext(10) == 9, "short PLAYER_SPAWN preserves existing SyncTimeContext");
        Check(ServerWorld::LocalDimension() == 15 && ServerWorld::DimensionOf(10) == 15,
              "local PLAYER_SPAWN updates both LocalDimension and element DimensionOf");

        // Full PLAYER_SPAWN with team + context tail updates SyncTimeContext.
        Pkt fullSpawn(PktId::PlayerSpawn);
        fullSpawn.Id(10).U8(0).F32(12.f).F32(22.f).F32(32.f).F32(0.5f).U16(280).U8(0).U16(3).Id(0).U8(4);
        Check(f.Send(fullSpawn), "full PLAYER_SPAWN handled");
        Check(ServerWorld::SyncTimeContext(10) == 4, "full PLAYER_SPAWN updates SyncTimeContext");
        Check(ServerWorld::LocalDimension() == 3 && ServerWorld::DimensionOf(10) == 3,
              "full PLAYER_SPAWN updates dimension to 3");
    }

    // 4. Code-review regression: localPlayer getElementHealth stays live after setElementHealth + server RPC/wasted/spawn.
    {
        ServerWorld::SetLocalPlayer(10);
        ServerWorld::NotePlayerSkin(10, 7);
        f.Lua("assert(setElementHealth(localPlayer, 50) == true and getElementHealth(localPlayer) == 50, 'local set health')");

        // Server SET_ELEMENT_HEALTH must override prior client setElementHealth.
        Pkt hpRpc(PktId::LuaElementRpc);
        hpRpc.U8(MtaIds::Rpc::SetElementHealth).Id(10).F32(72.f).U8(1);
        Check(f.Send(hpRpc), "SET_ELEMENT_HEALTH on localPlayer handled");
        f.Lua("assert(math.abs(getElementHealth(localPlayer) - 72) < 0.1, 'local health tracks server RPC')");

        // Server PLAYER_WASTED zeroes local health; PLAYER_SPAWN restores to 100.
        Pkt wasted(PktId::PlayerWasted);
        wasted.Id(10).Id(0).Bits(0, 6).Bits(3, 3).Bit(false).U8(2).Compressed(0, 4).Compressed(0, 4);
        Check(f.Send(wasted), "PLAYER_WASTED on localPlayer handled");
        f.Lua("assert(getElementHealth(localPlayer) == 0, 'local health zeroed on wasted')");

        Pkt respawn(PktId::PlayerSpawn);
        respawn.Id(10).U8(0).F32(1.f).F32(2.f).F32(3.f).F32(0.f).U16(7).U8(0).U16(0).Id(0).U8(3);
        Check(f.Send(respawn), "PLAYER_SPAWN on localPlayer handled");
        f.Lua("assert(math.abs(getElementHealth(localPlayer) - 100) < 0.1, 'local health restored on spawn')");
    }

    // 5. Code-review regression: ENTITY_ADD vehicle hydrates engineOn, and ENTITY_REMOVE + ID reuse clears stale flags.
    {
        auto sendVehicleAdd = [&](uint32_t vehId, bool engineOn, bool sirensOn) {
            Pkt p(PktId::EntityAdd);
            p.Compressed(1, 4);
            WriteEntityCommon(p, vehId, Entity::kTypeVehicle);
            p.Pos(10.f, 20.f, 30.f).RotDeg(0.f, 0.f, 0.f);
            p.U16(596);  // Police LS (hasDoors=true, built-in sirens)
            p.FloatBits(1000.f, 12, 0.f, 2047.5f);
            p.Bits(0, 2);
            p.Bits(0, 2).U8(255).U8(255).U8(255);
            p.Bits(3, 2);
            for (int i = 0; i < 6; ++i) p.Bits(0, 3);
            for (int i = 0; i < 4; ++i) p.Bits(0, 2);
            for (int i = 0; i < 7; ++i) p.Bits(0, 2);
            for (int i = 0; i < 4; ++i) p.Bits(0, 2);
            p.U8(0).U8(0);
            for (int i = 0; i < 6; ++i) p.Bit(false).Bit(false);
            p.U8(0);
            const uint8_t plate[8] = {'T', 'E', 'S', 'T', '0', '0', '0', '1'};
            p.Bytes(plate, 8);
            p.Bits(0, 2);
            const bool flags[12] = {true, sirensOn, true, engineOn, false, false, false, false, false, true, false, false};
            for (bool fl : flags) p.Bit(fl);
            p.Compressed(0, 1);
            p.Bit(false);
            p.Bit(false);
            p.Bit(false);
            return f.Send(p);
        };

        Check(sendVehicleAdd(77, true, true), "ENTITY_ADD vehicle 77 with engineOn=true sirensOn=true");
        Script::NoteElementOnFire(77, true);
        f.Lua("local veh = {id = 77, element = true}\n"
              "assert(getVehicleEngineState(veh) == true and getVehicleSirensOn(veh) == true, "
              "'ENTITY_ADD hydrated engineOn and sirensOn')");

        // Remove vehicle 77 and reuse the same ID with engineOn=false, sirensOn=false.
        Pkt rem(PktId::EntityRemove);
        rem.Id(77);
        Check(f.Send(rem), "ENTITY_REMOVE vehicle 77");
        Check(!Script::IsElementOnFireFlag(77), "ENTITY_REMOVE cleared element onFire flag");

        Check(sendVehicleAdd(77, false, false), "ENTITY_ADD reused vehicle 77 with engineOn=false sirensOn=false");
        f.Lua("local veh = {id = 77, element = true}\n"
              "assert(getVehicleEngineState(veh) == false and getVehicleSirensOn(veh) == false, "
              "'reused vehicle ID cleared stale engineOn/sirensOn flags')");
    }
}

void TestPcNetworkDisconnectMessages() {
    using namespace WorldRPG::Net::DisconnectMessages;
    // Live repro on World RPG Brasil: netc.dll returned error 20 (RID_CONNECTION_LOST) after join.
    {
        const Transport t = ClassifyTransport("Connection failed (PC network error 20)");
        Check(t == Transport::Lost, "PC network error 20 maps to Transport::Lost");
        const Box postJoin = TransportFailure(t, true);
        Check(postJoin.title == "Error [CD16]", "PC error 20 joined title is Error [CD16]");
        Check(postJoin.text == "Disconnected: connection to the server was lost", "PC error 20 joined text");
        const Box preJoin = TransportFailure(t, false);
        Check(preJoin.title == "Error [CC29]", "PC error 20 pre-join title is Error [CC29]");
    }
    struct Case {
        const char* reason;
        bool joined;
        const char* title;
        const char* text;
    };
    const Case cases[] = {
        {"Connection failed (PC network error 18)", true, "Error [CD14]", "Disconnected: the server is currently full"},
        {"Connection failed (PC network error 19)", true, "Error [CD15]", "Disconnected: disconnected from the server"},
        {"Connection failed (PC network error 19)", false, "Error [CC28]", "Disconnected: disconnected from the server"},
        {"Connection failed (PC network error 21)", true, "Error [CD10]", "Disconnected: unknown protocol error"},
        {"Connection failed (PC network error 21)", false, "Error [CC24]", "Disconnected: unknown protocol error"},
        {"Connection failed (PC network error 22)", true, "Error [CD13]", "Disconnected: you are banned from this server"},
        {"Connection failed (PC network error 22)", false, "Error [CC27]", "Disconnected: you are banned from this server"},
        {"Connection failed (PC network error 23)", true, "Error [CD17]", "Disconnected: invalid password specified"},
        {"Connection failed (PC network error 28)", true, "Error [CD11]", "Disconnected: disconnected remotely"},
        {"Connection failed (PC network error 28)", false, "Error [CC25]", "Disconnected: disconnected remotely"},
        {"Connection failed (PC network error 29)", true, "Error [CD12]", "Disconnected: connection lost remotely"},
        {"Connection failed (PC network error 29)", false, "Error [CC26]", "Disconnected: connection lost remotely"},
        {"Connection failed (PC network error 95)", false, "Error [CC34]", "Disconnected: unknown protocol error"},
        {"Connection failed (PC network error 15)", true, "Error [CD18]", "Disconnected: connection was refused"},
        {"Connection failed (PC network error 15)", false, "Error [CC30]", "Disconnected: connection was refused"},
    };
    for (const Case& c : cases) {
        const Box b = TransportFailure(ClassifyTransport(c.reason), c.joined);
        Check(b.title == c.title, (std::string("title for ") + c.reason).c_str());
        Check(b.text == c.text, (std::string("text for ") + c.reason).c_str());
    }
}

void TestLargeEntityAddAndCjClothes() {
    Fixture f;
    ServerWorld::SetLocalPlayer(700);

    // 1. ENTITY_ADD with count > 512 (old cap dropped World RPG's 7842-entity join packet).
    {
        constexpr uint32_t kCount = 640;
        Pkt batch(PktId::EntityAdd);
        batch.Compressed(kCount, 4);
        for (uint32_t i = 0; i < kCount; ++i) {
            WriteEntityCommon(batch, 4000u + i, Entity::kTypeDummy);
            batch.Compressed(5, 2);  // typeName = "dummy"
            batch.Bytes(reinterpret_cast<const uint8_t*>("dummy"), 5);
            batch.Bit(false);        // hasPosition = false
        }
        Check(f.Send(batch), "ENTITY_ADD batch > 512 entities accepted");
        f.Lua("local ds = getElementsByType('dummy')\n"
              "assert(#ds == 640, 'expected 640 dummies, got ' .. tostring(#ds))\n"
              "assert(getElementType(ds[1]) == 'dummy' and getElementType(ds[640]) == 'dummy', 'batch dummies typed')\n");
    }

    // 2. Spawn-time CJ clothes flow: RPC REMOVE_PED_CLOTHES (29) + PACKET_ID_PLAYER_CLOTHES (30)
    //    must apply to localPlayer in strict wire order (RemovePedClothes must NOT run after PlayerClothes).
    auto sendClothesPacket = [&](uint32_t elemId, std::initializer_list<std::tuple<const char*, const char*, uint8_t>> items) {
        Pkt p(30);  // PACKET_ID_PLAYER_CLOTHES
        p.Id(elemId).U16(static_cast<uint16_t>(items.size()));
        for (const auto& [tex, mod, slot] : items) {
            const uint8_t tLen = static_cast<uint8_t>(std::strlen(tex));
            const uint8_t mLen = static_cast<uint8_t>(std::strlen(mod));
            p.U8(tLen).Bytes(reinterpret_cast<const uint8_t*>(tex), tLen)
             .U8(mLen).Bytes(reinterpret_cast<const uint8_t*>(mod), mLen)
             .U8(slot);
        }
        Check(f.Send(p), "PACKET_ID_PLAYER_CLOTHES");
    };
    auto sendRemoveClothesRpc = [&](uint32_t elemId, uint8_t slot) {
        Pkt p(77);  // PACKET_ID_LUA_ELEMENT_RPC
        p.U8(MtaIds::Rpc::RemovePedClothes).Id(elemId).U8(slot);
        Check(f.Send(p), "RPC REMOVE_PED_CLOTHES");
    };

    // Server strips default slot 0 & 3, then equips custom shirt/hair/pants/shoes + hat (slot 16) on localPlayer.
    sendRemoveClothesRpc(700, 0);
    sendRemoveClothesRpc(700, 3);
    sendClothesPacket(700, {
        {"hoodyablack", "hoodya", 0},
        {"hairblue", "head", 1},
        {"jeansdenim", "jeans", 2},
        {"captruck", "captruck", 16},
    });
    // Pump deferred Lua RPC queue AFTER PlayerClothes: slot 0 must stay "hoodyablack", slot 3 must stay cleared.
    ServerRpc::Pump();

    f.Lua(
        "local t0, m0 = getPedClothes(localPlayer, 0)\n"
        "assert(t0 == 'hoodyablack' and m0 == 'hoodya', 'localPlayer shirt applied')\n"
        "local t1, m1 = getPedClothes(localPlayer, 1)\n"
        "assert(t1 == 'hairblue' and m1 == 'head', 'localPlayer hair applied')\n"
        "local t2, m2 = getPedClothes(localPlayer, 2)\n"
        "assert(t2 == 'jeansdenim' and m2 == 'jeans', 'localPlayer legs applied')\n"
        "assert(getPedClothes(localPlayer, 3) == false, 'localPlayer shoes cleared by RPC 29')\n"
        "local t16, m16 = getPedClothes(localPlayer, 16)\n"
        "assert(t16 == 'captruck' and m16 == 'captruck', 'localPlayer slot 16 hat applied')\n"
    );

    // 3. Wardrobe preview script ped: model 0 (CJ) starts with DefaultClothes, model != 0 starts empty;
    //    slots 0-17 add/remove/readback + localPlayer Lua add/remove.
    f.Lua(
        "local preview = createPed(0, 0, 0, 10, 0)\n"
        "assert(preview, 'wardrobe preview ped created')\n"
        "local dt0, dm0 = getPedClothes(preview, 0)\n"
        "assert(dt0 == 'vestblack' and dm0 == 'vest', 'CJ preview starts with DefaultClothes slot 0')\n"
        "local nonCj = createPed(7, 0, 0, 10, 0)\n"
        "assert(getPedClothes(nonCj, 0) == false, 'non-CJ preview ped starts with no CJ clothes')\n"
        "assert(destroyElement(nonCj) == true, 'non-CJ ped destroyed')\n"
        "assert(addPedClothes(preview, 'tshirtwhite', 'tshirt', 0) == true, 'preview add slot 0')\n"
        "assert(addPedClothes(preview, 'captruck', 'captruck', 16) == true, 'preview add slot 16')\n"
        "local pt0, pm0 = getPedClothes(preview, 0)\n"
        "assert(pt0 == 'tshirtwhite' and pm0 == 'tshirt', 'preview read slot 0')\n"
        "local pt16, pm16 = getPedClothes(preview, 16)\n"
        "assert(pt16 == 'captruck' and pm16 == 'captruck', 'preview read slot 16')\n"
        "assert(removePedClothes(preview, 0) == true and getPedClothes(preview, 0) == false, 'preview remove slot 0')\n"
        "assert(removePedClothes(preview, 16) == true and getPedClothes(preview, 16) == false, 'preview remove slot 16')\n"
        "assert(destroyElement(preview) == true, 'preview ped destroyed')\n"
        "assert(addPedClothes(localPlayer, 'vest', 'vest', 0) == true, 'localPlayer Lua addPedClothes')\n"
        "local lt0, lm0 = getPedClothes(localPlayer, 0)\n"
        "assert(lt0 == 'vest' and lm0 == 'vest', 'localPlayer Lua readback')\n"
        "assert(removePedClothes(localPlayer, 0) == true and getPedClothes(localPlayer, 0) == false, 'localPlayer Lua remove')\n"
    );
}

void TestCodeReviewAndSyncParityFixes() {
    Fixture f;
    using namespace WorldRPG::Net::DisconnectMessages;

    // 1. DisconnectMessages::DurationText ignores negative / non-numeric durations.
    const auto negBan = ServerDisconnected(BAN, "Rule breach", "-30");
    Check(negBan.text.find("Time Remaining:") == std::string::npos,
          "Negative ban duration does not render Time Remaining");
    const auto badBan = ServerDisconnected(BAN, "Rule breach", "invalid");
    Check(badBan.text.find("Time Remaining:") == std::string::npos,
          "Non-numeric ban duration does not render Time Remaining");

    // 2. Removing an ENTITY_ADD spawn clothing piece does not fall back to stale spawn clothes.
    {
        Pkt ped(PktId::EntityAdd);
        ped.Compressed(1, 4);
        WriteEntityCommon(ped, 350, Entity::kTypePed);
        ped.Pos(0.f, 0.f, 5.f).Compressed(0, 2).Bits(32768, 16)
            .U8(100).U8(0).Bit(false)
            .Bit(false).Bit(true).Bit(false).Bit(false)
            .Compressed(0, 1).U8(0)  // moveAnim, alpha
            .U8(2)                    // clothesCount = 2
            .U8(11).Bytes(reinterpret_cast<const uint8_t*>("tshirtwhite"), 11)
            .U8(6).Bytes(reinterpret_cast<const uint8_t*>("tshirt"), 6).U8(0)
            .U8(10).Bytes(reinterpret_cast<const uint8_t*>("jeansdenim"), 10)
            .U8(5).Bytes(reinterpret_cast<const uint8_t*>("jeans"), 5).U8(2)
            .U8(0xFF).U8(0).Bit(false);  // weapons terminator, currentSlot, hasAnim
        Check(f.Send(ped), "ENTITY_ADD ped with 2 clothes decoded");
    }
    f.Lua(
        "local p = {id=350, element=true}\n"
        "local t0, m0 = getPedClothes(p, 0)\n"
        "assert(t0 == 'tshirtwhite' and m0 == 'tshirt', 'spawn clothes slot 0 readable')\n"
        "assert(removePedClothes(p, 0) == true, 'removePedClothes on spawn ped succeeds')\n"
        "assert(getPedClothes(p, 0) == false, 'removed spawn slot does not resurrect stale ENTITY_ADD piece')\n"
        "local t2, m2 = getPedClothes(p, 2)\n"
        "assert(t2 == 'jeansdenim' and m2 == 'jeans', 'untouched spawn slot 2 preserved')\n"
    );

    // 3. HandlePlayerSpawn sets interior for remote players too.
    ServerWorld::SetLocalPlayer(700);
    ServerWorld::NotePlayerSeen(25);
    Pkt remoteSpawn(PktId::PlayerSpawn);
    remoteSpawn.Id(25)
        .U8(0)            // flags (no team)
        .F32(12.f).F32(34.f).F32(56.f)
        .F32(1.2f)        // rotation (rad)
        .U16(46)          // skin
        .U8(3)            // interior
        .U16(9)           // dimension
        .Id(0).U8(2);     // team=0, sync time context=2
    Check(f.Send(remoteSpawn), "Remote PLAYER_SPAWN decoded");
    Check(ServerWorld::InteriorOf(25) == 3, "Remote PLAYER_SPAWN updates interior");
    Check(ServerWorld::DimensionOf(25) == 9, "Remote PLAYER_SPAWN updates dimension");

    // 4. HandleKeySync clears ShockButtonL on foot and decodes cleanly for goggles slot 11.
    Pkt keySync(31);      // PACKET_ID_PLAYER_KEYSYNC
    keySync.Id(25)
        .U8(0x50)         // ButtonCircle (0x10) | ShockButtonL (0x40)
        .Bit(false).Bit(false)
        .U8(0).U8(0)      // stickX, stickY
        .Bits(0, 12)      // rotation
        .Bits(0, 12)      // camera
        .Bits(0x01, 4)    // ducked=1, choking=0, akimbo=0, syncingVehicle=0
        .Bits(11, 4);     // weapon slot 11 (goggles; no ammo/aim bits follow)
    Check(f.Send(keySync), "HandleKeySync slot 11 with ShockButtonL decoded");
}

void TestConcurrencyAndLeakAuditFixes() {
    // 1. VoiceRuntime queues outgoing packets on mic/UI threads instead of calling RakNet directly,
    //    and drains them on Pump() (or clears them on Reset()).
    Audio::VoiceRuntime::Reset();
    Audio::VoiceRuntime::SetPacketSinkForTests(nullptr);
    Audio::VoiceRuntime::Configure(true, 1, 4, 0);
    Audio::VoiceRuntime::SetTransmitActive(true);
    std::vector<int16_t> pcm(320, 1200);  // one 20 ms frame at 16 kHz
    Audio::VoiceRuntime::OnMicPcm(pcm.data(), pcm.size());
    Audio::VoiceRuntime::SetTransmitActive(false);
    // Pump() drains the queued packets cleanly (no active net session => SendGamePacket safely returns false).
    Audio::VoiceRuntime::Pump({}, 1000);
    Check(!Audio::VoiceRuntime::IsTransmitActive(), "VoiceRuntime stops transmitting and drains outgoing queue safely");
    Audio::VoiceRuntime::Reset();

    // 2. ServerWorld::ResetSession() clears PedSyncState even for IDs never added to g_visuals.
    Sync::PedSyncState::BeginHosted(999);
    Check(Sync::PedSyncState::IsHosted(999), "PedSyncState records hosted ped before reset");
    ServerWorld::ResetSession();
    Check(!Sync::PedSyncState::IsHosted(999), "ServerWorld::ResetSession clears unvisualized PedSyncState entries");

    // 3. LuaVMStub::registerFunction reuses stable heap storage across re-registration, reset, and shutdown.
    {
        Script::LuaVMStub vm;
        Check(vm.initialize(), "LuaVMStub initializes for registerFunction ownership test");
        int counter = 0;
        const char* callProbe = "auditProbeFn()";
        vm.registerFunction("auditProbeFn", [&counter]() -> int {
            counter += 1;
            return 0;
        });
        Check(vm.executeBuffer(callProbe, std::strlen(callProbe), "probe").success,
              "LuaVMStub invokes registered function");
        Check(counter == 1, "initial registered handler ran");
        vm.registerFunction("auditProbeFn", [&counter]() -> int {
            counter += 10;
            return 0;
        });
        Check(vm.executeBuffer(callProbe, std::strlen(callProbe), "probe").success,
              "LuaVMStub invokes updated registered function in-place");
        Check(counter == 11, "updated registered handler ran without dangling pointer");
        vm.reset();
        Check(vm.executeBuffer(callProbe, std::strlen(callProbe), "probe").success,
              "LuaVMStub preserves registered function after reset");
        Check(counter == 21, "registered handler still valid after reset");
        vm.shutdown();
    }

    // 4. Net::SendGamePacket safely returns false when no joined client is active.
    Net::BitStreamWriter dummy;
    dummy.Write(static_cast<uint8_t>(72));
    Check(!Net::SendGamePacket(dummy, true), "SendGamePacket returns false without active joined transport");
}

void TestSyncParityAndAttachedRotationFixes() {
    // 1. ServerWorld::CopyElementTypeName(0) must return false even when disconnected (g_local == 0).
    {
        ServerWorld::ResetSession();
        std::string typeName = "sentinel";
        Check(!ServerWorld::CopyElementTypeName(0, typeName),
              "CopyElementTypeName(0) returns false when LocalPlayer is 0");
        ServerWorld::SetLocalPlayer(10);
        Check(!ServerWorld::CopyElementTypeName(0, typeName),
              "CopyElementTypeName(0) returns false when LocalPlayer is set");
        Check(ServerWorld::CopyElementTypeName(10, typeName) && typeName == "player",
              "CopyElementTypeName(local) returns player");
    }

    // 2. LIGHTSYNC must gate NotePlayerPing behind CanUpdateSync (desktop CNetAPI::ReadLightweightSync).
    {
        Fixture f;
        ServerWorld::SetLocalPlayer(10);
        ServerWorld::NotePlayerSkin(20, 7);
        ServerWorld::NotePlayerSkin(22, 11);
        ServerWorld::SetSyncTimeContext(22, 5);
        ServerWorld::NotePlayerPing(22, 77);

        Pkt p(PktId::Lightsync);
        p.Id(20).U8(0).Compressed(42, 2).Bit(false).Bit(false);
        p.Id(22).U8(4).Compressed(99, 2).Bit(false).Bit(false);  // stale context 4 != 5
        Check(f.Send(p), "LIGHTSYNC ping/context gating packet decoded");
        Check(ServerWorld::PlayerPing(20) == 42, "LIGHTSYNC records ping when CanUpdateSync passes");
        Check(ServerWorld::PlayerPing(22) == 77, "LIGHTSYNC keeps old ping when CanUpdateSync rejects stale entry");
    }

    // 3. RETURN_SYNC must reject non-finite Z / rotation values without overwriting prior record.
    {
        Fixture f;
        Pkt validRs(PktId::ReturnSync);
        validRs.Bit(false).Pos(12.0f, 34.0f, 5.0f);
        Check(f.Send(validRs), "RETURN_SYNC valid on-foot accepted");

        const float qnan = std::numeric_limits<float>::quiet_NaN();
        Pkt nanRs(PktId::ReturnSync);
        nanRs.Bit(false).Pos(1.0f, 2.0f, qnan);
        Check(!f.Send(nanRs), "RETURN_SYNC with NaN Z rejected");
        const auto after = CorePackets::LastReturnSyncRecord();
        Check(after.valid && Near(after.x, 12.0, 0.25) && Near(after.z, 5.0, 0.25),
              "RETURN_SYNC NaN did not overwrite prior valid record");
    }

    // 4. Attached-element position/rotation/matrix must convert parent heading from radians to degrees.
    {
        Fixture f;
        ServerWorld::SetLocalPlayer(10);
        // Spawn remote player 30 at (10, 20, 3) with heading pi/2 rad (90 deg) via PLAYER_SPAWN (26).
        Pkt spawn(PktId::PlayerSpawn);
        spawn.Id(30)
            .U8(0)  // flags
            .F32(10.f).F32(20.f).F32(3.f)
            .F32(1.57079632679f)  // pi/2 rad (CPlayerSpawnPacket sends radians)
            .U16(7)      // skin
            .U8(0)       // interior
            .U16(0)      // dimension
            .Id(0xFFFFFFFFu)  // team
            .U8(1);      // sync time context
        Check(f.Send(spawn), "PLAYER_SPAWN remote player at 90 deg accepted");

        // Register vehicle 40 and attach it at local offset (2, 0, 0) to remote player 30.
        ServerWorld::NoteVehicle(40, 411);
        f.Lua(
            "local remote = nil\n"
            "for _, p in ipairs(getElementsByType('player')) do\n"
            "  if p ~= localPlayer then remote = p end\n"
            "end\n"
            "assert(remote, 'remote player found')\n"
            "local veh = getElementsByType('vehicle')[1]\n"
            "assert(veh, 'vehicle found')\n"
            "assert(attachElements(veh, remote, 2, 0, 0, 0, 0, 0), 'attachElements succeeded')\n"
            "local rx, ry, rz = getElementRotation(veh)\n"
            "assert(math.abs(rz - 90) < 0.5, 'attached rotZ expected ~90 deg, got ' .. tostring(rz))\n"
            "local x, y, z = getElementPosition(veh)\n"
            "assert(math.abs(x - 10) < 0.1 and math.abs(y - 22) < 0.1 and math.abs(z - 3) < 0.1,\n"
            "       string.format('attached pos expected (10,22,3), got (%.3f,%.3f,%.3f)', x, y, z))\n"
            "local m = getElementMatrix(veh)\n"
            "assert(m and math.abs(m[4][1] - 10) < 0.1 and math.abs(m[4][2] - 22) < 0.1,\n"
            "       'attached matrix pos expected (10,22)')\n");
    }

    // 5. Element RPC NaN validation: SetElementHealth, SetElementVelocity, SetElementInterior (atomic), SetPedAnimationSpeed.
    {
        Fixture f;
        ServerWorld::SetLocalPlayer(10);
        ServerWorld::NoteVehicle(500, 411);
        ServerWorld::NoteElementInterior(10, 2);
        const float qnan = std::numeric_limits<float>::quiet_NaN();

        Pkt nanVel(PktId::LuaElementRpc);
        nanVel.U8(MtaIds::Rpc::SetElementVelocity).Id(500).F32(qnan).F32(0.f).F32(0.f);
        Check(!f.Send(nanVel), "SET_ELEMENT_VELOCITY with NaN rejected");

        Pkt nanHp(PktId::LuaElementRpc);
        nanHp.U8(MtaIds::Rpc::SetElementHealth).Id(10).F32(qnan).U8(1);
        Check(!f.Send(nanHp), "SET_ELEMENT_HEALTH with NaN rejected");

        Pkt nanInt(PktId::LuaElementRpc);
        nanInt.U8(MtaIds::Rpc::SetElementInterior).Id(10).U8(7).U8(1).F32(qnan).F32(0.f).F32(0.f);
        Check(!f.Send(nanInt), "SET_ELEMENT_INTERIOR with NaN position rejected");
        Check(ServerWorld::InteriorOf(10) == 2,
              "SET_ELEMENT_INTERIOR with NaN position did not mutate interior");
    }
}

class MiniCdnServer {
public:
    using Handler = std::function<std::string(const std::string& path, int hit)>;

    explicit MiniCdnServer(Handler handler) : handler_(std::move(handler)) {
        listenFd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (listenFd_ < 0) return;
        int opt = 1;
        ::setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (::bind(listenFd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(listenFd_, 16) != 0) {
            ::close(listenFd_);
            listenFd_ = -1;
            return;
        }
        socklen_t len = sizeof(addr);
        if (::getsockname(listenFd_, reinterpret_cast<sockaddr*>(&addr), &len) == 0) {
            port_ = ::ntohs(addr.sin_port);
        }
        thread_ = std::thread([this] { Serve(); });
    }

    ~MiniCdnServer() {
        stop_ = true;
        if (listenFd_ >= 0) {
            ::shutdown(listenFd_, SHUT_RDWR);
            ::close(listenFd_);
            listenFd_ = -1;
        }
        if (thread_.joinable()) thread_.join();
    }

    bool Ok() const { return listenFd_ >= 0 && port_ != 0; }
    uint16_t Port() const { return port_; }
    std::string BaseUrl() const { return "http://127.0.0.1:" + std::to_string(port_); }
    int Hits() const { return hits_.load(); }

private:
    void Serve() {
        while (!stop_.load()) {
            sockaddr_in peer{};
            socklen_t peerLen = sizeof(peer);
            int client = ::accept(listenFd_, reinterpret_cast<sockaddr*>(&peer), &peerLen);
            if (client < 0) {
                if (stop_.load()) break;
                continue;
            }
            std::string req;
            char buf[2048];
            while (req.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = ::recv(client, buf, sizeof(buf), 0);
                if (n <= 0) break;
                req.append(buf, static_cast<size_t>(n));
                if (req.size() > 8192) break;
            }
            std::string path;
            const size_t sp1 = req.find(' ');
            const size_t sp2 = sp1 == std::string::npos ? std::string::npos : req.find(' ', sp1 + 1);
            if (sp1 != std::string::npos && sp2 != std::string::npos) {
                path = req.substr(sp1 + 1, sp2 - sp1 - 1);
            }
            const int hit = ++hits_;
            const std::string resp = handler_(path, hit);
            size_t sent = 0;
            while (sent < resp.size()) {
                const ssize_t n = ::send(client, resp.data() + sent, resp.size() - sent, MSG_NOSIGNAL);
                if (n <= 0) break;
                sent += static_cast<size_t>(n);
            }
            ::close(client);
        }
    }

    Handler handler_;
    int listenFd_ = -1;
    uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::atomic<int> hits_{0};
    std::thread thread_;
};

Net::ResourceFile MakeVerifiedFile(const std::string& name, const std::string& body) {
    Net::FileHasher hasher;
    hasher.Update(body.data(), body.size());
    Net::ResourceFile f;
    f.name = name;
    f.clientFile = true;
    f.type = Net::kResourceFileTypeClientFile;
    f.autoDownload = true;
    f.size = body.size();
    f.crc = hasher.Crc();
    f.hasMd5 = true;
    hasher.Md5Digest(f.md5);
    return f;
}

void TestCdnDownloadPipelineFixes() {
    const auto cacheRoot = std::filesystem::temp_directory_path() / "neon-cdn-pipeline-tests";
    std::error_code ec;
    std::filesystem::remove_all(cacheRoot, ec);
    std::filesystem::create_directories(cacheRoot, ec);
    Net::HttpDownloader::SetResourceCacheRoot(cacheRoot.string());
    (void)Net::HttpDownloader::TakeCompletions();

    // 1. BuildServerBase / BuildFallbackServerBase (including IPv6 literal formatting)
    {
        Net::NeonJoinInfo info;
        info.httpDownloadType = 2;
        info.httpPort = 22005;
        info.httpUrl = "https://cdn.example.com/resources/";
        Check(Net::HttpDownloader::BuildServerBase(info, "::1") == "https://cdn.example.com/resources",
              "BuildServerBase external URL trims trailing slash");
        Check(Net::HttpDownloader::BuildFallbackServerBase(info, "::1") == "http://[::1]:22005",
              "BuildFallbackServerBase builds IPv6 internal HTTP fallback");
        info.httpDownloadType = 1;
        Check(Net::HttpDownloader::BuildServerBase(info, "::1") == "http://[::1]:22005",
              "BuildServerBase internal HTTP formats IPv6 host");
        Check(Net::HttpDownloader::BuildFallbackServerBase(info, "::1").empty(),
              "BuildFallbackServerBase empty when already on internal HTTP");
    }

    // 2. Retry on transient HTTP 503 and mid-body truncation ("short body"), with CRC+MD5 verification
    {
        const std::string payload = "hello-cdn-verified-payload-1234567890";
        MiniCdnServer cdn([&](const std::string& path, int hit) -> std::string {
            if (path == "/res-retry/transient503.lua") {
                if (hit == 1) {
                    return "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                }
                return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(payload.size()) +
                       "\r\nConnection: close\r\n\r\n" + payload;
            }
            if (path == "/res-retry/truncated.lua") {
                if (hit <= 3) {
                    return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(payload.size()) +
                           "\r\nConnection: close\r\n\r\n" + payload.substr(0, 8);
                }
                return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(payload.size()) +
                       "\r\nConnection: close\r\n\r\n" + payload;
            }
            return "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        });
        Check(cdn.Ok(), "MiniCdnServer started for retry tests");
        Net::HttpDownloader::SetServerBase(cdn.BaseUrl());

        const auto f503 = MakeVerifiedFile("transient503.lua", payload);
        Check(Net::HttpDownloader::Enqueue("res-retry", f503, 1001) == Net::HttpDownloader::EnqueueResult::Queued,
              "enqueue transient 503 file");
        Check(Net::HttpDownloader::WaitIdle(5000), "wait idle after 503 retry");
        auto done = Net::HttpDownloader::TakeCompletions();
        Check(done.size() == 1 && done[0].ok && done[0].file == "transient503.lua",
              "HTTP 503 retried and verified");
        Check(cdn.Hits() == 2, "HTTP 503 took exactly 2 attempts");

        const auto fTrunc = MakeVerifiedFile("truncated.lua", payload);
        Check(Net::HttpDownloader::Enqueue("res-retry", fTrunc, 1002) == Net::HttpDownloader::EnqueueResult::Queued,
              "enqueue truncated file");
        Check(Net::HttpDownloader::WaitIdle(5000), "wait idle after short-body retry");
        done = Net::HttpDownloader::TakeCompletions();
        Check(done.size() == 1 && done[0].ok && done[0].file == "truncated.lua",
              "truncated body retried and verified");
        Check(cdn.Hits() == 4, "truncated body took 2 attempts (hit 3 + hit 4)");
    }

    // 3. External CDN mismatch / failure falls back to internal HTTP server (desktop CResourceFileDownloadManager)
    {
        const std::string goodBody = "good-internal-file-bytes";
        const std::string badBody = "corrupt-cdn-bytes-wrong!";
        MiniCdnServer brokenCdn([&](const std::string& path, int) -> std::string {
            if (path == "/res-fb/corrupt.dff") {
                return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(badBody.size()) +
                       "\r\nConnection: close\r\n\r\n" + badBody;
            }
            return "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        });
        MiniCdnServer internalHttp([&](const std::string&, int) -> std::string {
            return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(goodBody.size()) +
                   "\r\nConnection: close\r\n\r\n" + goodBody;
        });
        Check(brokenCdn.Ok() && internalHttp.Ok(), "fallback servers started");
        Net::HttpDownloader::SetServerBase(brokenCdn.BaseUrl());
        Net::HttpDownloader::SetFallbackServerBase(internalHttp.BaseUrl());

        const auto fCorrupt = MakeVerifiedFile("corrupt.dff", goodBody);
        const auto fDown = MakeVerifiedFile("down.dff", goodBody);
        Check(Net::HttpDownloader::Enqueue("res-fb", fCorrupt, 1003) == Net::HttpDownloader::EnqueueResult::Queued,
              "enqueue corrupt-CDN fallback file");
        Check(Net::HttpDownloader::Enqueue("res-fb", fDown, 1004) == Net::HttpDownloader::EnqueueResult::Queued,
              "enqueue 502-CDN fallback file");
        Check(Net::HttpDownloader::WaitIdle(8000), "wait idle after fallback downloads");
        auto done = Net::HttpDownloader::TakeCompletions();
        Check(done.size() == 2 && done[0].ok && done[1].ok,
              "both corrupt-CDN and 502-CDN files succeeded via internal fallback");
        Check(internalHttp.Hits() == 2, "internal fallback served both files");
    }

    // 4. Redirect http:// -> http:// followed natively, Content-Length mismatch rejected early, unsafe path rejected
    {
        const std::string body = "redirected-ok-data";
        MiniCdnServer targetServer([&](const std::string& path, int) -> std::string {
            if (path == "/final/asset.txd") {
                return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
                       "\r\nConnection: close\r\n\r\n" + body;
            }
            return "HTTP/1.1 200 OK\r\nContent-Length: 999999\r\nConnection: close\r\n\r\n";
        });
        MiniCdnServer redirectServer([&](const std::string& path, int) -> std::string {
            if (path == "/res-redir/asset.txd") {
                return "HTTP/1.1 302 Found\r\nLocation: " + targetServer.BaseUrl() +
                       "/final/asset.txd\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            }
            return "HTTP/1.1 200 OK\r\nContent-Length: 999999\r\nConnection: close\r\n\r\n";
        });
        Check(targetServer.Ok() && redirectServer.Ok(), "redirect servers started");
        Net::HttpDownloader::SetServerBase(redirectServer.BaseUrl());

        const auto fRedir = MakeVerifiedFile("asset.txd", body);
        Check(Net::HttpDownloader::Enqueue("res-redir", fRedir, 1005) == Net::HttpDownloader::EnqueueResult::Queued,
              "enqueue redirect file");
        const auto fBadLen = MakeVerifiedFile("oversized.txd", body);
        Check(Net::HttpDownloader::Enqueue("res-redir", fBadLen, 1006) == Net::HttpDownloader::EnqueueResult::Queued,
              "enqueue oversized Content-Length file");
        const auto fUnsafe = MakeVerifiedFile("../escape.lua", body);
        Check(Net::HttpDownloader::Enqueue("res-redir", fUnsafe, 1007) == Net::HttpDownloader::EnqueueResult::Queued,
              "enqueue unsafe path produces failed completion");
        Check(Net::HttpDownloader::WaitIdle(5000), "wait idle after redirect/integrity checks");
        auto done = Net::HttpDownloader::TakeCompletions();
        bool sawRedirOk = false, sawOversizedFail = false, sawUnsafeFail = false;
        for (const auto& c : done) {
            if (c.file == "asset.txd") sawRedirOk = c.ok;
            if (c.file == "oversized.txd") sawOversizedFail = !c.ok && c.note.find("size") != std::string::npos;
            if (c.file == "../escape.lua") sawUnsafeFail = !c.ok && c.note.find("unsafe path") != std::string::npos;
        }
        Check(sawRedirOk, "HTTP 302 redirect downloaded and verified");
        Check(sawOversizedFail, "mismatched Content-Length rejected before body stream");
        Check(sawUnsafeFail, "path traversal rejected in Enqueue");
    }

    std::filesystem::remove_all(cacheRoot, ec);
}

void TestProjectileOccupantsDisconnectAndNanGuards() {
    // 1. SendProjectileSync: rocket/HS-rocket writes 3 raw floats (SRotationRadiansSync(true)) and
    //    round-trips cleanly through HandleProjectile; rejects NaN; treats 0xFFFFFFFF as invalid id.
    {
        Fixture f;
        ServerWorld::SetLocalPlayer(10);
        ServerWorld::NotePlayerSkin(701, 7);
        ServerWorld::NoteVehicle(900, 411);
        f.Lua("projEvents = {}\n"
              "addEventHandler('onClientProjectileCreation', root, function(creator)\n"
              "  projEvents[#projEvents + 1] = creator and creator.id or 0\n"
              "end)");

        struct Captured { uint8_t id; std::vector<uint8_t> bytes; size_t bits; };
        std::vector<Captured> sent;
        CorePackets::SetOutboundPacketSink([&](uint8_t id, const uint8_t* data, size_t len, size_t bits, bool, bool) {
            sent.push_back({id, std::vector<uint8_t>(data, data + len), bits});
            return true;
        });

        Check(!CorePackets::SendProjectileSync(20, 345, std::numeric_limits<float>::quiet_NaN(), 0.f, 0.f, 701, 900,
                                               0.f, 1.f, 0.f, 0.f, 0.1f, 0.2f, 0.3f),
              "SendProjectileSync rejects NaN origin");
        Check(!CorePackets::SendProjectileSync(16, 342, 1.f, 2.f, 3.f, 701, 0,
                                               std::numeric_limits<float>::infinity(), 0.5f, 0.5f, 0.2f),
              "SendProjectileSync rejects Inf force");
        Check(CorePackets::SendProjectileSync(16, 342, 1.f, 2.f, 3.f, 0xFFFFFFFFu, 0xFFFFFFFFu, 200.f,
                                              0.5f, 0.5f, 0.2f),
              "SendProjectileSync clamps force and accepts 0xFFFFFFFFu as absent");
        Check(CorePackets::SendProjectileSync(20, 345, 5.f, 6.f, 7.f, 701, 900, 0.f,
                                              1.f, 0.f, 0.f, 0.125f, -0.25f, 1.5f),
              "SendProjectileSync rocket_hs ok");
        CorePackets::SetOutboundPacketSink(nullptr);

        // Verify rocket_hs wire layout matches HandleProjectile (which reads SRotationRadiansSync(true) = 3 floats)
        // both by exact field readback (including exact 3 raw floats + 0 trailing bits) and by feeding HandleProjectile.
        Check(sent.size() == 2, "SendProjectileSync captured 2 valid packets");
        {
            const auto& pkt = sent.back();
            Net::BitStreamReader r(pkt.bytes.data() + 1, pkt.bytes.size() - 1, pkt.bits - 8);
            Net::BitStreamWriter relay;
            uint8_t one = 1;
            relay.WriteBits(&one, 1);  // hasCreator = true
            uint32_t creatorId = 701u;
            uint8_t idBytes[4] = {};
            std::memcpy(idBytes, &creatorId, 4);
            relay.WriteBits(idBytes, 17);
            relay.WriteCompressed(static_cast<uint32_t>(15u), 2);  // latency
            const size_t bodyBits = pkt.bits - 8;
            for (size_t b = 0; b < bodyBits; ++b) {
                uint8_t bit = 0;
                Check(r.ReadBits(&bit, 1), "copy rocket bit");
                relay.WriteBits(&bit, 1);
            }
            Check(CorePackets::HandleProjectile(relay.GetData(), relay.GetByteLength(),
                                                relay.GetBitLength()),
                  "SendProjectileSync rocket_hs round-trips cleanly through HandleProjectile");
            ServerRpc::Pump();

            // Independently decode outbound packet body and assert exact 3x32-bit float rotation + zero leftover bits.
            Net::BitStreamReader vr(pkt.bytes.data() + 1, pkt.bytes.size() - 1, pkt.bits - 8);
            bool hasOrigin = false, hasTarget = false, hasVel = false;
            uint32_t originId = 0, targetId = 0;
            float ox = 0.f, oy = 0.f, oz = 0.f, speed = 0.f, nx = 0.f, ny = 0.f, nz = 0.f;
            float rx = 0.f, ry = 0.f, rz = 0.f;
            uint8_t wep = 0;
            uint16_t mdl = 0;
            Check(Entity::ReadFlag(vr, hasOrigin) && hasOrigin, "rocket hasOrigin");
            Check(Entity::ReadElementId(vr, originId) && originId == 701u, "rocket originId");
            Check(Entity::ReadPosition(vr, ox, oy, oz) && Near(ox, 5.0) && Near(oy, 6.0) && Near(oz, 7.0),
                  "rocket origin pos");
            Check(vr.ReadBits(&wep, 6) && (wep & 0x3Fu) == 20u, "rocket weaponType");
            Check(vr.Read(mdl) && mdl == 345u, "rocket model");
            Check(Entity::ReadFlag(vr, hasTarget) && hasTarget, "rocket hasTarget");
            Check(Entity::ReadElementId(vr, targetId) && targetId == 900u, "rocket targetId");
            Check(Entity::ReadFlag(vr, hasVel) && hasVel && vr.Read(speed) && Near(speed, 1.0, 1e-4) &&
                      vr.ReadNormVector(nx, ny, nz) && Near(nx, 1.0, 1e-3),
                  "rocket velocity");
            Check(vr.Read(rx) && vr.Read(ry) && vr.Read(rz) &&
                      Near(rx, 0.125, 1e-6) && Near(ry, -0.25, 1e-6) && Near(rz, 1.5, 1e-6),
                  "rocket SRotationRadiansSync(true) 3x float exact match");
            Check(vr.GetRemainingBits() == 0, "rocket packet has zero leftover bits");
        }
    }

    // 2. HandleVehicleDamageSync must not invent a bogus onClientVehicleDamage event (CPacketHandler.cpp:1760-1803).
    {
        Fixture f;
        ServerWorld::NoteVehicle(405, 411);
        f.Lua("vehDmgCount = 0\n"
              "addEventHandler('onClientVehicleDamage', root, function() vehDmgCount = vehDmgCount + 1 end)");
        Pkt dmg(PktId::VehicleDamageSync);
        dmg.Id(405);
        dmg.Bit(true).Bits(3, 3).Bit(false).Bit(false).Bit(false).Bit(false).Bit(false);
        for (int i = 0; i < 4 + 7 + 4; ++i) dmg.Bit(false);
        Check(f.Send(dmg), "VEHICLE_DAMAGE_SYNC applied");
        f.Lua("assert(getVehicleDoorState({id=405, element=true}, 0) == 3)\n"
              "assert(vehDmgCount == 0, 'VEHICLE_DAMAGE_SYNC must not fire bogus onClientVehicleDamage')");
    }

    // 3. HandleLightSync and RemoteVehicle::ApplyOccupied propagate vehicle position to passengers too.
    {
        Fixture f;
        ServerWorld::SetLocalPlayer(10);
        ServerWorld::NotePlayerSkin(21, 9);
        ServerWorld::NotePlayerSkin(23, 12);
        ServerWorld::NoteVehicle(301, 411);
        RemoteVehicle::SetOccupant(21, 301, 0);  // driver
        RemoteVehicle::SetOccupant(23, 301, 1);  // passenger

        Pkt ls(PktId::Lightsync);
        ls.Id(21).U8(0).Compressed(15, 2).Bit(false).Bit(true).LowPos(120.f, -80.f, 14.f).Bit(true)
            .FloatBits(750.f, 8, 0.f, 2040.f);
        Check(f.Send(ls), "LIGHTSYNC with driver + passenger decoded");
        float px = 0.f, py = 0.f, pz = 0.f;
        Check(ServerWorld::ElementPose(23, px, py, pz) && Near(px, 120.0, 1.0) && Near(py, -80.0, 1.0) &&
                  Near(pz, 14.0, 1.5),
              "LIGHTSYNC updated vehicle passenger position");

        VehicleSync::OccupiedSync occ{};
        occ.hasDriverBlock = true;
        occ.remoteModel = 411;
        occ.position = {250.f, 300.f, 18.f};
        occ.rotation = {0.f, 0.f, 90.f};
        occ.vehicleHealth = 900.f;
        RemoteVehicle::ApplyOccupied(21, 301, 0, occ);
        Check(ServerWorld::ElementPose(23, px, py, pz) && Near(px, 250.0, 0.1) && Near(py, 300.0, 0.1) &&
                  Near(pz, 18.0, 0.1),
              "ApplyOccupied updated vehicle passenger position");
    }

    // 4. HandleServerDisconnected uses desktop ePlayerDisconnectType enum (3=BANNED_SERIAL, 4=BANNED_IP,
    //    18=BAN carry duration; 1=INVALID_PASSWORD skips strings; 2=INVALID_NICKNAME has no duration).
    {
        Fixture f;
        // BANNED_IP (4) with duration "120" and reason "Flood"
        Pkt banIp(PktId::ServerDisconnected);
        banIp.Bits(4, 5);
        const std::string dur = "120";
        const std::string reason = "Flood";
        banIp.U16(static_cast<uint16_t>(dur.size())).Bytes(reinterpret_cast<const uint8_t*>(dur.data()), dur.size());
        banIp.U16(static_cast<uint16_t>(reason.size())).Bytes(reinterpret_cast<const uint8_t*>(reason.data()), reason.size());
        banIp.U16(0);
        Check(f.Send(banIp), "SERVER_DISCONNECTED BANNED_IP parsed");
        auto rec = CorePackets::LastDisconnectRecord();
        Check(rec.received && rec.type == 4 && rec.durationSeconds == 120 && rec.reason == "Flood",
              "BANNED_IP reads duration and reason correctly");

        // INVALID_NICKNAME (2) must NOT read a duration string; empty reason gets desktop CD31 text.
        Pkt badNick(PktId::ServerDisconnected);
        badNick.Bits(2, 5).U16(0).U16(0);
        Check(f.Send(badNick), "SERVER_DISCONNECTED INVALID_NICKNAME parsed");
        rec = CorePackets::LastDisconnectRecord();
        Check(rec.received && rec.type == 2 && rec.durationSeconds == 0 &&
                  rec.reason.find("Invalid nickname") != std::string::npos,
              "INVALID_NICKNAME formats desktop message without misreading duration");

        // INVALID_PASSWORD (1) skips message strings.
        Pkt badPw(PktId::ServerDisconnected);
        badPw.Bits(1, 5);
        Check(f.Send(badPw), "SERVER_DISCONNECTED INVALID_PASSWORD parsed");
        rec = CorePackets::LastDisconnectRecord();
        Check(rec.received && rec.type == 1 && rec.reason.find("password") != std::string::npos,
              "INVALID_PASSWORD skips strings and formats desktop message");
    }

    // 5. NaN float rejection in MapInfo, PedStartSync, VehicleStartSync, and PlayerPureSync.
    {
        Fixture f;
        const float kNan = std::numeric_limits<float>::quiet_NaN();

        // MAP_INFO with NaN gravity must be rejected.
        Pkt miNan(PktId::MapInfo);
        miNan.U8(7).U8(9).U8(0xFF).Bit(false).Bit(false).U8(12).U8(0).Compressed32(1000).Bits(0x07u, 3)
            .F32(kNan);
        Check(!f.Send(miNan), "MAP_INFO rejects NaN gravity");

        // PED_STARTSYNC with NaN position must be rejected.
        Pkt pedNan(PktId::PedStartSync);
        pedNan.Id(500).F32(1.f).F32(2.f).F32(kNan).F32(0.f).F32(0.f).F32(0.f).F32(0.f).F32(100.f).F32(0.f);
        Check(!f.Send(pedNan), "PED_STARTSYNC rejects NaN position");

        // UNOCCUPIED_VEHICLE_STARTSYNC (54) with NaN health must be rejected.
        Pkt vehNan(54);
        vehNan.Id(501).F32(1.f).F32(2.f).F32(3.f).F32(0.f).F32(0.f).F32(0.f)
            .F32(0.f).F32(0.f).F32(0.f).F32(0.f).F32(0.f).F32(0.f).F32(kNan);
        Check(!f.Send(vehNan), "UNOCCUPIED_VEHICLE_STARTSYNC rejects NaN health");

        // PLAYER_PURESYNC with NaN z must be rejected.
        ServerWorld::SetLocalPlayer(10);
        ServerWorld::NotePlayerSkin(25, 7);
        Pkt pureNan(PktId::PlayerPureSync);
        pureNan.Id(25).U8(0).Compressed16(10)
            .U8(0).Bit(false).Bit(false).U8(0).U8(0)
            .Bits(0x0002u, 15)
            .Pos(10.f, 20.f, kNan);
        Check(!f.Send(pureNan), "PLAYER_PURESYNC rejects NaN z");
    }
}

void TestHealthSpawnSirenRotorAndNanParity() {
    // 1. CElementRPCs::SetElementHealth (CElementRPCs.cpp:471-535):
    //    - Setting unlocked local player health to 0 marks dead on network and fires onClientPlayerWasted once.
    //    - A subsequent SetElementHealth(0) or PACKET_ID_PLAYER_WASTED does not double-fire.
    //    - Respawning via PLAYER_SPAWN resets networkDead so a future 0-HP RPC fires again.
    {
        Fixture f;
        ServerWorld::SetLocalPlayer(100);
        PedQueries::Ensure(100, true);
        f.Lua("wastedCalls = {}\n"
              "addEventHandler('onClientPlayerWasted', root, function(k, w, bp, st, ag, ai)\n"
              "  table.insert(wastedCalls, {k=k, w=w, bp=bp, st=st, ag=ag, ai=ai})\n"
              "end)");

        Pkt hp0(77);
        hp0.U8(MtaIds::Rpc::SetElementHealth).Id(100).F32(0.f).U8(2);
        Check(f.Send(hp0), "SetElementHealth(local, 0) accepted");
        f.vm.pumpDx(true);
        f.Lua("assert(#wastedCalls == 1, 'SetElementHealth(0) fires onClientPlayerWasted once')\n"
              "assert(wastedCalls[1].k == false and wastedCalls[1].w == false and wastedCalls[1].bp == false, 'killer/weapon/bodypart false')\n"
              "assert(wastedCalls[1].st == false and wastedCalls[1].ag == 0 and wastedCalls[1].ai == 15, 'stealth=false anim=0/15')");

        // Second SetElementHealth(0) must not double-fire.
        Pkt hp0Again(77);
        hp0Again.U8(MtaIds::Rpc::SetElementHealth).Id(100).F32(0.f).U8(3);
        Check(f.Send(hp0Again), "second SetElementHealth(local, 0) accepted");
        f.vm.pumpDx(true);
        f.Lua("assert(#wastedCalls == 1, 'second SetElementHealth(0) must not double-fire')");

        // Follow-up PACKET_ID_PLAYER_WASTED (27) for already-dead local player must not double-fire.
        Pkt wasted(27);
        wasted.Id(100).Id(0x1FFFFu).Bits(54, 6).Bits(0, 3).Bit(false).U8(4).Compressed32(0).Compressed32(15);
        Check(f.Send(wasted), "PLAYER_WASTED after SetElementHealth(0) accepted");
        f.vm.pumpDx(true);
        f.Lua("assert(#wastedCalls == 1, 'PLAYER_WASTED after SetElementHealth(0) must not double-fire')");

        // 2. HandlePlayerSpawn (CPacketHandler.cpp:1161-1275):
        //    - Sets LocalDimension alongside NoteElementDimension for local player.
        //    - Keeps fRotation as radians without any > 6.5f degree heuristic.
        Pkt spawn(PktId::PlayerSpawn);
        spawn.Id(100)
            .U8(0)
            .F32(10.f).F32(20.f).F32(5.f)
            .F32(7.0f)  // radians > 6.5: must NOT be multiplied by pi/180
            .U16(0)     // skin
            .U8(3)      // interior
            .U16(42)    // dimension
            .Id(0xFFFFFFFFu)  // team
            .U8(5);     // sync time context
        Check(f.Send(spawn), "PLAYER_SPAWN local with dimension=42 accepted");
        Check(ServerWorld::LocalDimension() == 42, "HandlePlayerSpawn updates LocalDimension");
        Check(ServerWorld::DimensionOf(100) == 42, "HandlePlayerSpawn updates player dimension");
        ServerWorld::ActorSpawn spawnedVis{};
        Check(ServerWorld::CopyVisual(100, spawnedVis) && std::fabs(spawnedVis.heading - 7.0f) < 0.01f,
              "HandlePlayerSpawn keeps radian heading directly without >6.5 degree conversion");

        // After respawn, a new SetElementHealth(0) fires onClientPlayerWasted again.
        Pkt hp0AfterSpawn(77);
        hp0AfterSpawn.U8(MtaIds::Rpc::SetElementHealth).Id(100).F32(0.f).U8(6);
        Check(f.Send(hp0AfterSpawn), "SetElementHealth(local, 0) after respawn accepted");
        f.vm.pumpDx(true);
        f.Lua("assert(#wastedCalls == 2, 'SetElementHealth(0) fires again after respawn')");
    }

    // 3. NaN guards in colshape RPCs, VehicleInOut ATTEMPT_FAILED, and outbound CorePackets senders.
    {
        Fixture f;
        const float kNan = std::numeric_limits<float>::quiet_NaN();
        ServerWorld::SetLocalPlayer(10);
        ServerWorld::NoteVehicle(200, 411);
        const float initPos[3] = {100.f, 200.f, 15.f};
        ServerWorld::NoteVehiclePose(200, true, initPos, false, nullptr, false, 0.f);

        Pkt nanRadius(77);
        nanRadius.U8(MtaIds::Rpc::SetColshapeRadius).Id(300).F32(kNan);
        Check(!f.Send(nanRadius), "SetColshapeRadius rejects NaN");

        Pkt nanSize(77);
        nanSize.U8(MtaIds::Rpc::SetColshapeSize).Id(300).F32(kNan);
        Check(!f.Send(nanSize), "SetColshapeSize rejects NaN magnitude");

        Pkt nanPoly(77);
        nanPoly.U8(MtaIds::Rpc::SetColPolygonHeight).Id(300).F32(0.f).F32(kNan);
        Check(!f.Send(nanPoly), "SetColPolygonHeight rejects NaN");

        // VEHICLE_INOUT (58) action=9 (ATTEMPT_FAILED), reason=5 with NaN failPos[2] must not overwrite vehicle pose.
        Pkt failNan(PktId::VehicleInOut);
        failNan.Id(10).Id(200).Bits(9, 4).Bits(5, 8).Pos(50.f, 60.f, kNan);
        Check(f.Send(failNan), "VEHICLE_INOUT ATTEMPT_FAILED decoded");
        float vx = 0.f, vy = 0.f, vz = 0.f;
        Check(ServerWorld::ElementPose(200, vx, vy, vz) && std::fabs(vz - 15.f) < 0.01f,
              "VEHICLE_INOUT ATTEMPT_FAILED ignores NaN failPos");

        // Outbound CorePackets senders reject non-finite floats.
        Check(!CorePackets::SendExplosionSync(kNan, 0.f, 0.f, 0, 0), "SendExplosionSync rejects NaN");
        Check(!CorePackets::SendCameraSync(true, 0.f, kNan, 0.f, 0.f, 0.f, 0.f, 0), "SendCameraSync rejects NaN");
        Check(!CorePackets::SendObjectSync(50, 1, false, 0.f, 0.f, 0.f, true, kNan, 0.f, 0.f, false, 0.f),
              "SendObjectSync rejects NaN rotation");
        Check(!CorePackets::SendWeaponBulletSync(60, 0.f, 0.f, 0.f, 1.f, 2.f, kNan, 1),
              "SendWeaponBulletSync rejects NaN");
    }
}

void TestPass3EntityBlipPickupObjectAndNanParity() {
    const float kNan = std::numeric_limits<float>::quiet_NaN();

    // 1. ReadTeam oversized playerCount must reject cleanly without OOM / std::bad_alloc.
    {
        Fixture f;
        Pkt p(PktId::EntityAdd);
        p.Compressed(1, 4);
        WriteEntityCommon(p, 3050, Entity::kTypeTeam);
        p.Compressed(3, 2).Bytes(reinterpret_cast<const uint8_t*>("Red"), 3);
        p.U8(255).U8(0).U8(0).Bit(false);
        p.U32(0xFFFFFFFFu);  // absurd ulNoPlayers (CPacketHandler.cpp:3959) with 0 remaining bits
        // HandleEntityAdd returns true after logging failure; team must NOT be created.
        Check(f.Send(p), "oversized ReadTeam packet handled safely");
        ServerWorld::TeamFields tf;
        Check(!ServerWorld::CopyTeam(3050, tf), "oversized ReadTeam did not allocate or store team");
    }

    // 2. Blip attached to attachedTo (not parent), MapSnapshot offset math (no double-add),
    //    localPlayer attachment resolution, detach on target remove, and LuaBlipApi persistence.
    {
        Fixture f;
        ServerWorld::SetLocalPlayer(3001);
        ServerWorld::NoteVehicle(3100, 411);
        const float vehPos[3] = {100.f, 200.f, 10.f};
        ServerWorld::NoteVehiclePose(3100, true, vehPos, false, nullptr, false, 0.f);

        auto addAttachedBlip = [&](uint32_t blipId, uint32_t parentId, uint32_t attachTarget,
                                   float offX, float offY, float offZ, float baseX, float baseY, float baseZ) {
            Pkt p(PktId::EntityAdd);
            p.Compressed(1, 4);
            p.Id(blipId).U8(Entity::kTypeBlip).Id(parentId).U8(0).Compressed(0, 2);
            p.Bit(true);  // attached
            p.Id(attachTarget).Pos(offX, offY, offZ).U16(0).U16(0).U16(0);
            p.Bit(true).Compressed(0, 2).Compressed(0, 2);  // collisions, customData=0, name=0
            p.Pos(baseX, baseY, baseZ).Compressed(5, 2).Bits(1000, 14).Bits(12, 6).Bits(3, 5);
            p.U8(10).U8(20).U8(30).U8(255);
            Check(f.Send(p), "ENTITY_ADD attached blip");
        };

        // Attached to vehicle 3100 with parent=1 (root) and basePos=(100,200,10), offset=(5,-10,2).
        addAttachedBlip(3101, 1, 3100, 5.f, -10.f, 2.f, 100.f, 200.f, 10.f);
        // Attached to local player 3001 with offset=(3,4,0).
        addAttachedBlip(3102, 1, 3001, 3.f, 4.f, 0.f, 0.f, 0.f, 0.f);

        ServerWorld::BlipFields bf;
        Check(ServerWorld::CopyBlipFields(3101, bf) && bf.attached == 3100u,
              "ENTITY_ADD blip attaches to attachedTo (3100), not parent (1)");

        const std::string snap1 = ServerWorld::MapSnapshot(500.f, 600.f, 0.f);
        // Blip 3101 must be at (105, 190) = vehPos + offset, NOT (200, 400).
        Check(snap1.find("B 105.0 190.0 ") != std::string::npos,
              "MapSnapshot computes attached vehicle blip as target + offset (B 105.0 190.0)");
        Check(snap1.find("B 503.0 604.0 ") != std::string::npos,
              "MapSnapshot resolves blip attached to local player using live player coords (B 503.0 604.0)");

        // Removing vehicle 3100 clears visual.attached on blip 3101 so ID reuse cannot hijack it.
        Pkt rem(PktId::EntityRemove);
        rem.Id(3100);
        Check(f.Send(rem), "ENTITY_REMOVE target vehicle 3100");
        Check(ServerWorld::CopyBlipFields(3101, bf) && bf.attached == 0xFFFFFFFFu,
              "ENTITY_REMOVE clears visual.attached on blips targeting removed element");

        // LuaBlipApi setters persist back into ServerWorld for server blips.
        f.Lua("local b = {id=3101, element=true}\n"
              "assert(setBlipIcon(b, 41), 'setBlipIcon server blip')\n"
              "assert(setBlipSize(b, 4), 'setBlipSize server blip')\n"
              "assert(setBlipColor(b, 111, 122, 133, 200), 'setBlipColor server blip')\n"
              "assert(setBlipOrdering(b, -12), 'setBlipOrdering server blip')\n"
              "assert(setBlipVisibleDistance(b, 4321), 'setBlipVisibleDistance server blip')\n"
              "assert(setElementPosition(b, 250.0, 350.0, 15.0), 'setElementPosition server blip')\n"
              "assert(getBlipIcon(b) == 41, 'getBlipIcon persisted')\n"
              "assert(getBlipSize(b) == 4, 'getBlipSize persisted')\n"
              "local r,g,bl,a = getBlipColor(b)\n"
              "assert(r == 111 and g == 122 and bl == 133 and a == 200, 'getBlipColor persisted')\n"
              "assert(getBlipOrdering(b) == -12, 'getBlipOrdering persisted')\n"
              "assert(getBlipVisibleDistance(b) == 4321, 'getBlipVisibleDistance persisted')\n");
        Check(ServerWorld::CopyBlipFields(3101, bf) && bf.icon == 41 && bf.size == 4 &&
                  bf.r == 111 && bf.g == 122 && bf.b == 133 && bf.a == 200 &&
                  bf.ordering == -12 && bf.visibleDistance == 4321 &&
                  std::fabs(bf.x - 250.f) < 0.01f && std::fabs(bf.y - 350.f) < 0.01f,
              "LuaBlipApi setters update ServerWorld blip fields");
    }

    // 3. Pickup ENTITY_ADD fields + SET_PICKUP_TYPE RPC weapon validation + LuaPickupApi server parity.
    {
        Fixture f;
        // Armor pickup 3201: raw SPlayerArmorSync byte 150 -> 75.0f
        {
            Pkt p(PktId::EntityAdd);
            p.Compressed(1, 4);
            WriteEntityCommon(p, 3201, Entity::kTypePickup);
            p.Pos(10.f, 20.f, 5.f).Compressed(1242, 2).Bit(true).Bits(1, 3).U8(150);
            Check(f.Send(p), "ENTITY_ADD armor pickup");
        }
        // Weapon pickup 3202: weapon 31 (M4), ammo 120
        {
            Pkt p(PktId::EntityAdd);
            p.Compressed(1, 4);
            WriteEntityCommon(p, 3202, Entity::kTypePickup);
            p.Pos(15.f, 25.f, 5.f).Compressed(356, 2).Bit(true).Bits(2, 3).Bits(31, 6).Compressed(120, 2);
            Check(f.Send(p), "ENTITY_ADD weapon pickup");
        }

        f.Lua("local p1 = {id=3201, element=true}\n"
              "local p2 = {id=3202, element=true}\n"
              "assert(getPickupType(p1) == 1, 'server armor pickup type')\n"
              "assert(math.abs(getPickupAmount(p1) - 75.0) < 0.01, 'server armor pickup amount 75')\n"
              "assert(getPickupType(p2) == 2, 'server weapon pickup type')\n"
              "assert(getPickupWeapon(p2) == 31, 'server weapon pickup id 31')\n"
              "assert(getPickupAmmo(p2) == 120, 'server weapon pickup ammo 120')\n");

        // SET_PICKUP_TYPE RPC -> weapon 24 (Deagle, model 348), ammo 35
        {
            Pkt rpc(77);
            rpc.U8(MtaIds::Rpc::SetPickupType).Id(3201).U8(2).U8(24).U16(35);
            Check(f.Send(rpc), "SET_PICKUP_TYPE RPC valid weapon");
        }
        ServerWorld::PickupFields pf;
        Check(ServerWorld::CopyPickupFields(3201, pf) && pf.type == 2 && pf.weapon == 24 &&
                  pf.ammo == 35 && pf.model == 348,
              "SET_PICKUP_TYPE updates weapon, ammo, and desktop weapon model (348)");

        // SET_PICKUP_TYPE RPC with invalid weapon id 99 must be ignored (no corruption).
        {
            Pkt rpc(77);
            rpc.U8(MtaIds::Rpc::SetPickupType).Id(3201).U8(2).U8(99).U16(10);
            Check(f.Send(rpc), "SET_PICKUP_TYPE RPC invalid weapon handled");
        }
        Check(ServerWorld::CopyPickupFields(3201, pf) && pf.type == 2 && pf.weapon == 24 &&
                  pf.ammo == 35 && pf.model == 348,
              "SET_PICKUP_TYPE ignores invalid weapon id");

        // Lua setPickupType + setElementPosition persist to ServerWorld.
        f.Lua("local p1 = {id=3201, element=true}\n"
              "assert(setPickupType(p1, 0, 88), 'setPickupType on server pickup')\n"
              "assert(setElementPosition(p1, 44.0, 55.0, 6.0), 'setElementPosition on server pickup')\n"
              "assert(getPickupType(p1) == 0 and math.abs(getPickupAmount(p1) - 88) < 0.01, 'getPickupType updated')\n");
        Check(ServerWorld::CopyPickupFields(3201, pf) && pf.type == 0 && std::fabs(pf.amount - 88.f) < 0.01f &&
                  pf.model == 1240 && std::fabs(pf.x - 44.f) < 0.01f && std::fabs(pf.y - 55.f) < 0.01f,
              "LuaPickupApi setters persist to ServerWorld");
    }

    // 4. Object ENTITY_ADD fields (scale, rotation, breakable, frozen, respawnable, lowLod) + SET_OBJECT_SCALE RPC.
    {
        Fixture f;
        Pkt p(PktId::EntityAdd);
        p.Compressed(1, 4);
        WriteEntityCommon(p, 3301, Entity::kTypeObject);
        p.Pos(10.f, 20.f, 30.f).RotRad(0.2f, 0.4f, 0.6f).Compressed(1337, 2);
        p.Compressed(0, 1);                  // alpha 255
        p.Bit(true).Id(3302);                // lowLod=true, lowLodId=3302
        p.Bit(true).Bit(false).Bit(false);   // doubleSided=true, breakable=false, visibleInAllDimensions=false
        p.Bit(false);                        // moving=false
        p.Bit(false).F(1.5f).F(2.0f).F(0.5f);// non-uniform scale (1.5, 2.0, 0.5)
        p.Bit(true);                         // frozen=true
        p.FloatBits(500.f, 11, 0.f, 1023.5f);
        p.Bit(false).Bit(false);             // broken=false, respawnEnabled=false
        Check(f.Send(p), "ENTITY_ADD object with full spawn fields");

        ServerWorld::ObjectFields of;
        Check(ServerWorld::CopyObjectFields(3301, of) && of.lowLod && of.lowLodId == 3302u &&
                  of.doubleSided && !of.breakable && !of.respawnable && of.frozen &&
                  std::fabs(of.scaleX - 1.5f) < 0.01f && std::fabs(of.scaleY - 2.0f) < 0.01f &&
                  std::fabs(of.scaleZ - 0.5f) < 0.01f,
              "ENTITY_ADD object preserves scale, lowLod, doubleSided, breakable, respawnable, frozen");

        f.Lua("local o = {id=3301, element=true}\n"
              "local sx, sy, sz = getObjectScale(o)\n"
              "assert(math.abs(sx - 1.5) < 0.01 and math.abs(sy - 2.0) < 0.01 and math.abs(sz - 0.5) < 0.01, 'getObjectScale hydrated')\n"
              "assert(isObjectBreakable(o) == false, 'isObjectBreakable hydrated false')\n"
              "assert(isElementFrozen(o) == true, 'isElementFrozen hydrated true')\n"
              "brokenFired = 0\n"
              "addEventHandler('onClientObjectBreak', root, function() brokenFired = brokenFired + 1 end)\n"
              "assert(breakObject(o) == false and brokenFired == 0, 'unbreakable server object refuses breakObject')\n");

        // SET_OBJECT_SCALE RPC updates ServerWorld scale as well.
        Pkt scaleRpc(77);
        scaleRpc.U8(MtaIds::Rpc::SetObjectScale).Id(3301).F32(2.5f).F32(3.0f).F32(4.0f);
        Check(f.Send(scaleRpc), "SET_OBJECT_SCALE RPC");
        Check(ServerWorld::CopyObjectFields(3301, of) && std::fabs(of.scaleX - 2.5f) < 0.01f &&
                  std::fabs(of.scaleY - 3.0f) < 0.01f && std::fabs(of.scaleZ - 4.0f) < 0.01f,
              "SET_OBJECT_SCALE persists to ServerWorld::ObjectFields");

        // Object with NaN scale must be rejected.
        Pkt badObj(PktId::EntityAdd);
        badObj.Compressed(1, 4);
        WriteEntityCommon(badObj, 3309, Entity::kTypeObject);
        badObj.Pos(0.f, 0.f, 5.f).RotRad(0.f, 0.f, 0.f).Compressed(1337, 2);
        badObj.Compressed(0, 1).Bit(false).Id(0x1FFFFu).Bit(false).Bit(true).Bit(false).Bit(false);
        badObj.Bit(true).Bit(false).F(kNan);  // uniformScale=true, unitSize=false, scale=NaN
        badObj.Bit(false).FloatBits(1000.f, 11, 0.f, 1023.5f).Bit(false).Bit(true);
        Check(f.Send(badObj), "NaN-scale object packet handled safely");
        Check(!ServerWorld::CopyObjectFields(3309, of), "NaN-scale object rejected");
    }

    // 5. EntityAdd* non-finite float guards (marker, colshape, water, pathnode) & CombatSync NaN damage.
    {
        Fixture f;
        // Marker with NaN size
        {
            Pkt m(PktId::EntityAdd);
            m.Compressed(1, 4);
            WriteEntityCommon(m, 3401, Entity::kTypeMarker);
            m.Pos(1.f, 2.f, 3.f).Bits(0, 3).F(kNan).U8(255).U8(0).U8(0).U8(255).Bit(false);
            Check(f.Send(m), "NaN marker handled safely");
            ServerWorld::ActorSpawn tmp;
            Check(!ServerWorld::CopyVisual(3401, tmp), "NaN-size marker rejected");
        }
        // Colshape sphere with NaN radius
        {
            Pkt c(PktId::EntityAdd);
            c.Compressed(1, 4);
            WriteEntityCommon(c, 3402, Entity::kTypeColshape);
            c.Bits(2, 3).Pos(0.f, 0.f, 0.f).F(kNan);  // sphere, radius=NaN
            Check(f.Send(c), "NaN colshape handled safely");
            ServerWorld::ActorSpawn tmp;
            Check(!ServerWorld::CopyVisual(3402, tmp), "NaN-radius colshape rejected");
        }
        // Water with NaN z
        {
            Pkt w(PktId::EntityAdd);
            w.Compressed(1, 4);
            WriteEntityCommon(w, 3403, Entity::kTypeWater);
            w.U8(3).Bit(false);  // 3 vertices, shallow=false
            for (int i = 0; i < 3; ++i) w.U16(0).U16(0).F(kNan);
            Check(f.Send(w), "NaN water handled safely");
            ServerWorld::ActorSpawn tmp;
            Check(!ServerWorld::CopyVisual(3403, tmp), "NaN-z water rejected");
        }
        // CombatSync ReadPlayerBulletSync rejects NaN damage
        {
            Net::BitStreamWriter bw;
            uint8_t wep = 30;
            bw.WriteBits(&wep, 8);
            float s[3] = {1.f, 2.f, 3.f}, e[3] = {4.f, 5.f, 6.f};
            for (float v : s) bw.Write(v);
            for (float v : e) bw.Write(v);
            uint8_t ord = 1;
            bw.Write(ord);
            uint8_t hitBit = 1;
            bw.WriteBits(&hitBit, 1);  // hit
            bw.Write(kNan);            // damage = NaN
            uint8_t zone = 3;
            bw.Write(zone);
            uint32_t victim = 42;
            bw.WriteBits(reinterpret_cast<const uint8_t*>(&victim), 17);
            Net::BitStreamReader br(bw.GetData(), bw.GetByteLength(), bw.GetBitLength());
            Combat::SBulletSync out;
            Check(!Combat::ReadPlayerBulletSync(br, out), "ReadPlayerBulletSync rejects NaN damage");
        }
    }

    // 6. DestroyAllOfKind clears blip attachment references targeting destroyed elements.
    {
        Fixture f;
        // Spawn ped 3500
        {
            Pkt ped(PktId::EntityAdd);
            ped.Compressed(1, 4);
            WriteEntityCommon(ped, 3500, Entity::kTypePed);
            ped.Pos(10.f, 10.f, 5.f).Compressed(61, 2).Bits(0, 16)
                .U8(100).U8(0).Bit(false).Bit(false).Bit(true).Bit(false).Bit(false)
                .Compressed(0, 1).U8(0).U8(0).U8(0xFF).U8(0).Bit(false);
            Check(f.Send(ped), "ENTITY_ADD ped 3500");
        }
        // Spawn blip 3501 attached to ped 3500
        {
            Pkt b(PktId::EntityAdd);
            b.Compressed(1, 4);
            b.Id(3501).U8(Entity::kTypeBlip).Id(1).U8(0).Compressed(0, 2);
            b.Bit(true).Id(3500).Pos(0.f, 0.f, 0.f).U16(0).U16(0).U16(0);
            b.Bit(true).Compressed(0, 2).Compressed(0, 2);
            b.Pos(10.f, 10.f, 5.f).Compressed(0, 2).Bits(500, 14).Bits(0, 6).Bits(2, 5);
            b.U8(255).U8(0).U8(0).U8(255);
            Check(f.Send(b), "ENTITY_ADD blip 3501 attached to ped 3500");
        }
        ServerWorld::BlipFields bf;
        Check(ServerWorld::CopyBlipFields(3501, bf) && bf.attached == 3500u, "blip attached to ped 3500");
        ServerWorld::DestroyAllOfKind(Entity::kTypePed);
        ServerWorld::ActorSpawn tmp;
        Check(!ServerWorld::CopyVisual(3500, tmp), "DestroyAllOfKind removed ped 3500");
        Check(ServerWorld::CopyBlipFields(3501, bf) && bf.attached == 0xFFFFFFFFu,
              "DestroyAllOfKind detached blip 3501 from destroyed ped 3500");
    }
}

void TestPass6MapInfoTextPickupAndFireParity() {
    // 1. MAP_INFO: SFunBugsStateSync bit order, weapon property sync, jetpack weapons, building removals, occlusions.
    {
        Fixture f;
        auto writeWeaponProp = [](Pkt& p, int32_t wType, float targetRange, float weaponRange, int32_t flags,
                                  int16_t ammo, int16_t damage, float accuracy, float moveSpeed) {
            p.U32(static_cast<uint32_t>(wType))
                .F32(targetRange).F32(weaponRange)
                .U32(static_cast<uint32_t>(flags))
                .U16(static_cast<uint16_t>(ammo)).U16(static_cast<uint16_t>(damage))
                .F32(accuracy).F32(moveSpeed)
                .F32(0.1f).F32(0.5f).F32(0.2f)
                .F32(0.15f).F32(0.55f).F32(0.25f)
                .F32(0.9f);
        };

        Pkt mi(PktId::MapInfo);
        mi.U8(3).U8(3).U8(0xFF)          // weather 3, no blend
            .Bit(false).Bit(false)        // no sky, no heat
            .U8(10).U8(15)                // clock 10:15
            .Compressed32(1000)           // minute duration
            .Bits(0x07u, 3)               // flags
            .F32(0.008f)                  // gravity
            .Bit(true)                    // default gameSpeed 1.0
            .F32(0.0f)                    // wave height
            .F32(0.0f).Bit(false).Bit(false)
            .Compressed16(60);
        for (int i = 0; i < 50; ++i) mi.Bit(false);
        // SFunBugsStateSync: bit 0 (GLITCH_CLOSEDAMAGE=4), bit 1 (GLITCH_QUICKRELOAD=0),
        // bit 9 (GLITCH_VEHICLE_RAPID_STOP=10). All other bits 0.
        mi.Bits((1u << 0) | (1u << 1) | (1u << 9), 10)
            .Bits(0u, 20)
            .F32(100.0f)
            .Bit(false)                   // water color
            .Bit(true)                    // interior sounds
            .Bit(false).Bit(false).Bit(false).Bit(false).Bit(false).Bit(false).Bit(false)
            .F32(800.0f).F32(1.5f);

        // Jetpack weapons 1..21: enable brassknuckle (1) and knife (4).
        for (int w = 1; w < 22; ++w) mi.Bit(w == 1 || w == 4);
        // Weapons 22..42 (std): send custom property block for Deagle (24) with damage=77,
        // and disable jetpack for pistol (22).
        for (int w = 22; w <= 42; ++w) {
            if (w == 24) {
                mi.Bit(true);
                writeWeaponProp(mi, 24, 35.f, 40.f, 0x0010, 7, 77, 1.25f, 1.0f);
                mi.Bit(false);
            } else {
                mi.Bit(false).Bit(w == 28 || w == 32);
            }
        }
        // Skill weapons 22..32 (poor/std/pro): send 3 skill blocks for M4 (31) with pro damage=88.
        for (int w = 22; w <= 32; ++w) {
            if (w == 31) {
                mi.Bit(true);
                writeWeaponProp(mi, 31, 45.f, 90.f, 0x0030, 50, 30, 0.8f, 1.0f);
                writeWeaponProp(mi, 31, 45.f, 90.f, 0x0030, 50, 40, 0.9f, 1.0f);
                writeWeaponProp(mi, 31, 45.f, 90.f, 0x0030, 50, 88, 1.0f, 1.0f);
                mi.Bit(false);
            } else {
                mi.Bit(false).Bit(w == 28 || w == 32);
            }
        }
        // Weapons 43..46: enable parachute (46).
        for (int w = 43; w <= 46; ++w) mi.Bit(w == 46);
        // One RemoveBuilding entry + terminator bit(false).
        mi.Bit(true).U16(1234).F32(50.f).F32(10.f).F32(20.f).F32(30.f).U8(0)
            .Bit(false)
            // Occlusions disabled.
            .Bit(false);

        Check(f.Send(mi), "Pass6 MAP_INFO with full desktop tail decoded");
        f.Pump();

        Check(Script::IsGlitchEnabled(4) && Script::IsGlitchEnabled(0) && Script::IsGlitchEnabled(10),
              "MAP_INFO maps SFunBugsStateSync bits 0,1,9 -> glitches 4,0,10");
        Check(!Script::IsGlitchEnabled(1) && !Script::IsGlitchEnabled(9),
              "MAP_INFO does not scramble glitch 1 or 9");
        Check(Script::IsJetpackWeaponEnabled(1) && Script::IsJetpackWeaponEnabled(4) &&
                  Script::IsJetpackWeaponEnabled(46) && !Script::IsJetpackWeaponEnabled(22),
              "MAP_INFO applies jetpack weapon bits");
        f.Lua("assert(getWeaponProperty(24, 'std', 'damage') == 77, 'MAP_INFO std weapon property applied')\n"
              "assert(getWeaponProperty(31, 'pro', 'damage') == 88, 'MAP_INFO pro weapon property applied')\n"
              "assert(getOcclusionsEnabled() == false, 'MAP_INFO occlusions=false applied')\n");

        // Truncated MAP_INFO tail must be rejected cleanly.
        Pkt miTrunc(PktId::MapInfo);
        miTrunc.U8(3).U8(3).U8(0xFF).Bit(false).Bit(false).U8(10).U8(15).Compressed32(1000).Bits(0x07u, 3)
            .F32(0.008f).Bit(true).F32(0.f).F32(0.f).Bit(false).Bit(false).Compressed16(60);
        for (int i = 0; i < 50; ++i) miTrunc.Bit(false);
        miTrunc.Bits(0u, 10).Bits(0u, 20).F32(100.f).Bit(false).Bit(true)
            .Bit(false).Bit(false).Bit(false).Bit(false).Bit(false).Bit(false).Bit(false)
            .F32(800.f).F32(1.5f);
        Check(!f.Send(miTrunc), "MAP_INFO rejects truncated packet missing desktop tail");
    }

    // 2. TEXT_ITEM: invalid ID 0xFFFFFFFF ignored, multiline preserved, DX 'X' alignment + scaled shadow emitted.
    {
        Fixture f;
        Pkt bad(PktId::TextItem);
        bad.Compressed32(0xFFFFFFFFu).Bit(false);
        Check(f.Send(bad), "TEXT_ITEM ignores 0xFFFFFFFF without error");
        Check(CorePackets::ServerTextItemCount() == 0, "TEXT_ITEM did not store 0xFFFFFFFF");

        const std::string caption = "LINE1\nLINE2";
        Pkt ti(PktId::TextItem);
        // x=0.5, y=0.5, scale=2.5, rgba=(255,100,50,128), format=DT_CENTER|DT_BOTTOM (1|8=9), shadowAlpha=200
        ti.Compressed32(99).Bit(false)
            .F32(0.5f).F32(0.5f).F32(2.5f)
            .U8(255).U8(100).U8(50).U8(128)
            .U8(9).U8(200)
            .Compressed16(static_cast<uint16_t>(caption.size()))
            .Bytes(reinterpret_cast<const uint8_t*>(caption.data()), caption.size());
        Check(f.Send(ti), "TEXT_ITEM multiline create accepted");
        const std::string frame = Script::ActiveVmPump(true);
        // Expect 'X ' opcode (not legacy 'T '), alignX=1, alignY=2, escaped \n,
        // and shadow alpha = (128 * 200) / 255 = 100 -> 100 << 24 = 1677721600.
        Check(frame.find("X ") != std::string::npos, "TEXT_ITEM emits DX 'X' command");
        Check(frame.find("1677721600 0 1 2 0 0 0") != std::string::npos,
              "TEXT_ITEM scales shadowAlpha by text alpha and preserves DT_CENTER|DT_BOTTOM");
        Check(frame.find("LINE1\\nLINE2") != std::string::npos, "TEXT_ITEM preserves multiline caption");

        Pkt del(PktId::TextItem);
        del.Compressed32(99).Bit(true);
        Check(f.Send(del), "TEXT_ITEM cleanup");
    }

    // 3. PICKUP_HIT_CONFIRM ignores non-pickup element IDs (CPacketHandler.cpp:4638-4642) and enqueues sound on VM.
    {
        Fixture f;
        ServerWorld::NoteVehicle(620, 411);
        Pkt badHit(PktId::PickupHitConfirm);
        badHit.Id(620).Bit(false).Bit(true);
        Check(f.Send(badHit), "PICKUP_HIT_CONFIRM consumes non-pickup element safely");
        bool vis = false;
        int mod = 0;
        Check(!ServerWorld::CopyPickupState(620, vis, mod), "non-pickup not created as pickup");

        AddServerPickup(f.handler, 621, 1240, true, 1.f, 2.f, 3.f);
        Pkt okHit(PktId::PickupHitConfirm);
        okHit.Id(621).Bit(false).Bit(true);
        Check(f.Send(okHit), "PICKUP_HIT_CONFIRM valid pickup accepted");
        f.Pump();
        Check(ServerWorld::CopyPickupState(621, vis, mod) && !vis, "valid pickup visibility updated");
    }
}

void TestPass7CombatSatchelSyncAndValidationParity() {
    // 1. PACKET_ID_WEAPON_BULLETSYNC (100): leading 17-bit shooter ElementID + unknown/local shooter filter
    //    (CCustomWeaponBulletSyncPacket.cpp:44-59, CNetAPI.cpp:147-159, 2368-2389).
    {
        Fixture f;
        ServerWorld::SetLocalPlayer(500);
        ServerWorld::NotePlayerNick(701, "ShooterOne");
        f.Lua("wepShots = {}\n"
              "addEventHandler('onClientWeaponFire', root, function(hit, ex, ey, ez)\n"
              "  wepShots[#wepShots + 1] = { src = source.id, ex = ex, ey = ey, ez = ez }\n"
              "end)");

        // Direct Combat::ReadWeaponBulletSync layout verification.
        Pkt raw(PktId::WeaponBulletSync);
        raw.Id(701).Id(950).F32(1.5f).F32(2.5f).F32(3.5f).F32(10.25f).F32(-4.5f).F32(8.75f).U8(9);
        Net::BitStreamReader r(raw.w.GetData() + 1, raw.w.GetByteLength() - 1, raw.w.GetBitLength() - 8);
        Combat::SWeaponBulletSync decoded;
        Check(Combat::ReadWeaponBulletSync(r, decoded), "ReadWeaponBulletSync reads shooter + weapon + vectors");
        Check(decoded.shooter == 701u && decoded.weaponElement == 950u && decoded.order == 9u &&
                  Near(decoded.start[0], 1.5) && Near(decoded.end[0], 10.25) && Near(decoded.end[2], 8.75),
              "ReadWeaponBulletSync fields exact");

        // Relayed packet from known remote shooter fires onClientWeaponFire on weaponElement.
        Check(f.Send(raw), "WEAPON_BULLETSYNC known shooter accepted");
        f.Pump();
        f.Lua("assert(#wepShots == 1 and wepShots[1].src == 950 and math.abs(wepShots[1].ex - 10.25) < 0.01, "
              "'known remote shooter fired onClientWeaponFire')");

        // Unknown shooter and local player shooter must be ignored.
        Pkt unknownShooter(PktId::WeaponBulletSync);
        unknownShooter.Id(999).Id(950).F32(0.f).F32(0.f).F32(0.f).F32(1.f).F32(2.f).F32(3.f).U8(10);
        Check(f.Send(unknownShooter), "WEAPON_BULLETSYNC unknown shooter ignored cleanly");
        Pkt localShooter(PktId::WeaponBulletSync);
        localShooter.Id(500).Id(950).F32(0.f).F32(0.f).F32(0.f).F32(1.f).F32(2.f).F32(3.f).U8(11);
        Check(f.Send(localShooter), "WEAPON_BULLETSYNC local shooter ignored cleanly");
        f.Pump();
        f.Lua("assert(#wepShots == 1, 'unknown/local shooter must not fire onClientWeaponFire')");
    }

    // 2. PACKET_ID_SYNC_SETTINGS (99): full desktop payload (weapons + extrapolation + misc + multi-cmd)
    //    (CPacketHandler.cpp:5839-5891).
    {
        Fixture f;
        Combat::ResetBulletSync();
        Pkt ss(99);
        ss.U8(2).U8(24).U8(31);  // weapon list: deagle + m4
        ss.U8(1);                // vehExtrapolate enabled
        ss.U16(static_cast<uint16_t>(static_cast<int16_t>(-15)));
        ss.U16(static_cast<uint16_t>(static_cast<int16_t>(110)));
        ss.U16(static_cast<uint16_t>(static_cast<int16_t>(250)));
        ss.U8(1).U8(1).U8(0).U8(1);  // altPulse, fastSprintFix, badDrivebyHitboxFix, shotgunDamageFix
        ss.U8(2);                    // allowMultiCommandHandlers
        Check(f.Send(ss), "SYNC_SETTINGS full payload accepted");
        Check(Combat::WeaponUsesBulletSync(24) && Combat::WeaponUsesBulletSync(31) && !Combat::WeaponUsesBulletSync(22),
              "SYNC_SETTINGS weapon mask updated");
        const auto cfg = Combat::CurrentSyncSettings();
        Check(cfg.vehExtrapolateEnabled && cfg.vehExtrapolateBaseMs == -15 &&
                  cfg.vehExtrapolateScalePercent == 110 && cfg.vehExtrapolateMaxMs == 250 &&
                  cfg.useAltPulseOrder && cfg.allowFastSprintFix && !cfg.allowBadDrivebyHitboxFix &&
                  cfg.allowShotgunDamageFix && cfg.allowMultiCommandHandlers == 2,
              "SYNC_SETTINGS extrapolation/misc/multiCmd stored accurately");
        Combat::ResetBulletSync();
        const auto resetCfg = Combat::CurrentSyncSettings();
        Check(!resetCfg.vehExtrapolateEnabled && resetCfg.allowMultiCommandHandlers == 1 &&
                  Combat::WeaponUsesBulletSync(22),
              "ResetBulletSync restores SYNC_SETTINGS defaults");
    }

    // 3. SendExplosionSync & SendProjectileSync: relative-to-origin coordinates and vehicle blown bit
    //    (CClientGame.cpp:6271-6318, 6331-6418).
    {
        Fixture f;
        ServerWorld::SetLocalPlayer(500);
        ServerWorld::NoteVehicle(600, 411);
        ServerWorld::NoteElementPosition(600, 100.f, 200.f, 30.f);
        AddServerObject(f.handler, 702, 1337, 50.f, -25.f, 10.f);

        struct OutPkt {
            uint8_t id = 0;
            std::vector<uint8_t> bytes;
            size_t bits = 0;
        };
        std::vector<OutPkt> sent;
        CorePackets::SetOutboundPacketSink([&](uint8_t pid, const uint8_t* data, size_t len, size_t bits, bool, bool) {
            sent.push_back({pid, std::vector<uint8_t>(data, data + len), bits});
            return true;
        });

        Check(CorePackets::SendExplosionSync(104.f, 198.f, 35.f, 4, 600, true),
              "SendExplosionSync vehicle origin ok");
        Check(CorePackets::SendExplosionSync(52.f, -20.f, 11.f, 2, 702, false),
              "SendExplosionSync non-vehicle origin ok");
        Check(CorePackets::SendProjectileSync(16, 342, 52.f, -20.f, 12.f, 702, 0x1FFFFu, 0.75f, 1.f, 0.f, 0.f),
              "SendProjectileSync relative origin ok");
        CorePackets::SetOutboundPacketSink(nullptr);

        Check(sent.size() == 3, "captured 3 outbound sync packets");
        // Verify vehicle explosion has isVehicle=1, blownWithoutExplosion=1, and relative pos (4, -2, 5).
        {
            Net::BitStreamReader vr(sent[0].bytes.data() + 1, sent[0].bytes.size() - 1, sent[0].bits - 8);
            bool hasOrigin = false, isVeh = false, blownWithout = false;
            uint32_t origId = 0;
            float rx = 0.f, ry = 0.f, rz = 0.f;
            uint8_t type = 0;
            Check(Entity::ReadFlag(vr, hasOrigin) && hasOrigin && Entity::ReadElementId(vr, origId) && origId == 600u,
                  "vehicle explosion header");
            Check(Entity::ReadFlag(vr, isVeh) && isVeh && Entity::ReadFlag(vr, blownWithout) && blownWithout,
                  "vehicle explosion sets isVehicle and blownWithoutExplosion bits");
            Check(Entity::ReadPosition(vr, rx, ry, rz) && Near(rx, 4.0) && Near(ry, -2.0) && Near(rz, 5.0),
                  "vehicle explosion writes position relative to vehicle origin");
            Check(vr.ReadBits(&type, 4) && (type & 0x0Fu) == 4u && vr.GetRemainingBits() == 0,
                  "vehicle explosion type and exact bit count");
        }
        // Verify non-vehicle explosion has isVehicle=0 and relative pos (2, 5, 1).
        {
            Net::BitStreamReader vr(sent[1].bytes.data() + 1, sent[1].bytes.size() - 1, sent[1].bits - 8);
            bool hasOrigin = false, isVeh = true;
            uint32_t origId = 0;
            float rx = 0.f, ry = 0.f, rz = 0.f;
            uint8_t type = 0;
            Check(Entity::ReadFlag(vr, hasOrigin) && hasOrigin && Entity::ReadElementId(vr, origId) && origId == 702u,
                  "non-vehicle explosion header");
            Check(Entity::ReadFlag(vr, isVeh) && !isVeh, "non-vehicle explosion sets isVehicle=0");
            Check(Entity::ReadPosition(vr, rx, ry, rz) && Near(rx, 2.0) && Near(ry, 5.0) && Near(rz, 1.0),
                  "non-vehicle explosion writes position relative to origin");
            Check(vr.ReadBits(&type, 4) && (type & 0x0Fu) == 2u && vr.GetRemainingBits() == 0,
                  "non-vehicle explosion type and exact bit count");
        }
        // Verify projectile origin is written relative to 702's pose (2, 5, 2) so HandleProjectile recovers (52, -20, 12).
        {
            Net::BitStreamReader vr(sent[2].bytes.data() + 1, sent[2].bytes.size() - 1, sent[2].bits - 8);
            bool hasOrigin = false;
            uint32_t origId = 0;
            float rx = 0.f, ry = 0.f, rz = 0.f;
            Check(Entity::ReadFlag(vr, hasOrigin) && hasOrigin && Entity::ReadElementId(vr, origId) && origId == 702u,
                  "projectile relative header");
            Check(Entity::ReadPosition(vr, rx, ry, rz) && Near(rx, 2.0) && Near(ry, 5.0) && Near(rz, 2.0),
                  "projectile writes position relative to origin source");
        }
    }

    // 4. HandlePlayerChangeNick: length bounds, IsNickValid, unknown player guard, and nametag sync
    //    (CPacketHandler.cpp:1368-1458, CClientGame.cpp:1697-1723).
    {
        Fixture f;
        ServerWorld::SetLocalPlayer(500);
        ServerWorld::NotePlayerNick(500, "LocalOld");
        ServerWorld::NotePlayerSkin(710, 0);
        ServerWorld::NotePlayerNick(710, "Alpha");
        ServerWorld::NotePlayerSkin(711, 0);
        ServerWorld::NotePlayerNick(711, "Bravo");
        f.Lua("nickLog = {}\n"
              "addEventHandler('onClientPlayerChangeNick', root, function(o, n)\n"
              "  nickLog[#nickLog + 1] = source.id .. ':' .. o .. '->' .. n\n"
              "end)\n"
              "setPlayerNametagText({id=710, element=true}, 'Alpha')\n"
              "setPlayerNametagText({id=711, element=true}, 'CustomTag')");

        // Reject oversized (23 chars), backtick, space, and control chars.
        Pkt tooLong(PktId::PlayerChangeNick);
        tooLong.Id(710).Bytes(reinterpret_cast<const uint8_t*>("12345678901234567890123"), 23);
        Check(!f.Send(tooLong), "PLAYER_CHANGE_NICK rejects >22 byte nick");

        Pkt backtick(PktId::PlayerChangeNick);
        backtick.Id(710).Bytes(reinterpret_cast<const uint8_t*>("Bad`Nick"), 8);
        Check(!f.Send(backtick), "PLAYER_CHANGE_NICK rejects backtick");

        Pkt withSpace(PktId::PlayerChangeNick);
        withSpace.Id(710).Bytes(reinterpret_cast<const uint8_t*>("Bad Nick"), 8);
        Check(!f.Send(withSpace), "PLAYER_CHANGE_NICK rejects space");

        // Unknown player is ignored (does not create nick or fire event).
        Pkt unknownPlr(PktId::PlayerChangeNick);
        unknownPlr.Id(799).Bytes(reinterpret_cast<const uint8_t*>("Ghost"), 5);
        Check(f.Send(unknownPlr), "PLAYER_CHANGE_NICK unknown player consumes safely");
        std::string ghostNick;
        Check(!ServerWorld::CopyPlayerNick(799, ghostNick), "unknown player nick not stored");

        // Valid change for 710 (nametag == oldNick -> updated), 711 (custom nametag preserved), and local 500.
        Pkt ok710(PktId::PlayerChangeNick);
        ok710.Id(710).Bytes(reinterpret_cast<const uint8_t*>("Alpha2"), 6);
        Check(f.Send(ok710), "PLAYER_CHANGE_NICK 710 ok");
        Pkt ok711(PktId::PlayerChangeNick);
        ok711.Id(711).Bytes(reinterpret_cast<const uint8_t*>("Bravo2"), 6);
        Check(f.Send(ok711), "PLAYER_CHANGE_NICK 711 ok");
        Pkt okLocal(PktId::PlayerChangeNick);
        okLocal.Id(500).Bytes(reinterpret_cast<const uint8_t*>("LocalNew"), 8);
        Check(f.Send(okLocal), "PLAYER_CHANGE_NICK local player ok");
        f.Pump();

        f.Lua("assert(#nickLog == 3, 'exactly 3 valid nick changes fired')\n"
              "assert(getPlayerNametagText({id=710, element=true}) == 'Alpha2', 'matching nametag updated on nick change')\n"
              "assert(getPlayerNametagText({id=711, element=true}) == 'CustomTag', 'custom nametag preserved on nick change')\n"
              "assert(getPlayerName(localPlayer) == 'LocalNew', 'local player nick updated')");
    }

    // 5. HandleDetonateSatchels / HandleDestroySatchels / HandlePlayerStats / ConsoleEcho / DebugEcho validation.
    {
        Fixture f;
        ServerWorld::SetLocalPlayer(500);
        ServerWorld::NotePlayerNick(720, "SatchelPeer");
        f.Lua("cLog = {}; dLog = {}\n"
              "addEventHandler('onClientConsole', root, function(t) cLog[#cLog + 1] = t end)\n"
              "addEventHandler('onClientDebugMessage', root, function(t) dLog[#dLog + 1] = t end)");

        // DETONATE_SATCHELS requires compressed latency (CPacketHandler.cpp:5763).
        Pkt badDet(PktId::DetonateSatchels);
        badDet.Id(720);
        Check(!f.Send(badDet), "DETONATE_SATCHELS rejects missing latency");
        Pkt okDetLocal(PktId::DetonateSatchels);
        okDetLocal.Id(500).Compressed16(12);
        Check(f.Send(okDetLocal), "DETONATE_SATCHELS local player accepted");
        Pkt okDesRemote(PktId::DestroySatchels);
        okDesRemote.Id(720);
        Check(f.Send(okDesRemote), "DESTROY_SATCHELS remote player accepted");

        // PLAYER_STATS ignores unknown element IDs (CPacketHandler.cpp:5138-5139).
        Pkt badStat(PktId::PlayerStats);
        badStat.Id(888).Compressed16(1).U16(24).F32(999.f);
        Check(f.Send(badStat), "PLAYER_STATS unknown element ignored cleanly");
        Pkt fatStat(PktId::PlayerStats);
        fatStat.Id(500).Compressed16(1).U16(21).F32(450.f);
        Check(f.Send(fatStat), "PLAYER_STATS local player fat stat accepted");

        // CONSOLE_ECHO / DEBUG_ECHO reject empty and oversized payloads, and StripControlCodes(<0x20 -> ' ').
        Pkt emptyCon(PktId::ConsoleEcho);
        Check(f.Send(emptyCon), "CONSOLE_ECHO empty ignored");
        std::string overCon(1001, 'A');
        Pkt bigCon(PktId::ConsoleEcho);
        bigCon.Bytes(reinterpret_cast<const uint8_t*>(overCon.data()), overCon.size());
        Check(f.Send(bigCon), "CONSOLE_ECHO >1000 ignored");
        Pkt ctrlCon(PktId::ConsoleEcho);
        ctrlCon.Bytes(reinterpret_cast<const uint8_t*>("Hi\t\x01\nEnd"), 8);
        Check(f.Send(ctrlCon), "CONSOLE_ECHO control codes stripped");

        Pkt emptyDbg(PktId::DebugEcho);
        emptyDbg.U8(1);
        Check(f.Send(emptyDbg), "DEBUG_ECHO empty ignored");
        std::string overDbg(257, 'B');
        Pkt bigDbg(PktId::DebugEcho);
        bigDbg.U8(2).Bytes(reinterpret_cast<const uint8_t*>(overDbg.data()), overDbg.size());
        Check(f.Send(bigDbg), "DEBUG_ECHO >256 ignored");
        Pkt ctrlDbg(PktId::DebugEcho);
        ctrlDbg.U8(3).Bytes(reinterpret_cast<const uint8_t*>("Ok\x07\nGo"), 6);
        Check(f.Send(ctrlDbg), "DEBUG_ECHO control codes stripped");

        f.Pump();
        f.Lua("assert(math.abs(getPedStat(localPlayer, 21) - 450.0) < 0.01, 'local fat stat applied')\n"
              "assert(#cLog == 1 and cLog[1] == 'Hi   End', 'CONSOLE_ECHO length bounds + StripControlCodes')\n"
              "assert(#dLog == 1 and dLog[1] == 'Ok  Go', 'DEBUG_ECHO length bounds + StripControlCodes')");
    }
}

void TestPass8WriteVectorAndTrailerTruncation() {
    // 1. BitStreamReader::ReadVector finite & truncation guards.
    {
        Net::BitStreamWriter ok;
        ok.WriteVector(15.5f, -22.25f, 9.75f);
        Net::BitStreamReader r(ok.GetData(), ok.GetByteLength(), ok.GetBitLength());
        float x = 0.f, y = 0.f, z = 0.f;
        Check(r.ReadVector(x, y, z), "ReadVector non-zero round-trip");
        Check(std::fabs(x - 15.5f) < 0.01f && std::fabs(y + 22.25f) < 0.01f && std::fabs(z - 9.75f) < 0.01f,
              "ReadVector non-zero values match");

        Net::BitStreamWriter zero;
        zero.WriteVector(0.f, 0.f, 0.f);
        Check(zero.GetBitLength() == 32, "WriteVector zero writes 32-bit magnitude only");
        Net::BitStreamReader rz(zero.GetData(), zero.GetByteLength(), zero.GetBitLength());
        x = y = z = 1.f;
        Check(rz.ReadVector(x, y, z) && x == 0.f && y == 0.f && z == 0.f, "ReadVector zero round-trip");

        // NaN and +Inf magnitudes must be rejected.
        Net::BitStreamWriter nanW;
        nanW.Write(std::numeric_limits<float>::quiet_NaN());
        Net::BitStreamReader rNan(nanW.GetData(), nanW.GetByteLength(), nanW.GetBitLength());
        Check(!rNan.ReadVector(x, y, z), "ReadVector rejects NaN magnitude");

        Net::BitStreamWriter infW;
        infW.Write(std::numeric_limits<float>::infinity());
        infW.WriteCompressed(0.5f);
        infW.WriteCompressed(0.5f);
        infW.WriteCompressed(0.5f);
        Net::BitStreamReader rInf(infW.GetData(), infW.GetByteLength(), infW.GetBitLength());
        Check(!rInf.ReadVector(x, y, z), "ReadVector rejects Inf magnitude");

        // Truncated after cx/cy must be rejected.
        Net::BitStreamWriter truncW;
        truncW.Write(10.f);
        truncW.WriteCompressed(0.5f);
        Net::BitStreamReader rTrunc(truncW.GetData(), truncW.GetByteLength(), truncW.GetBitLength());
        Check(!rTrunc.ReadVector(x, y, z), "ReadVector rejects truncated compressed components");
    }

    // 2. VehicleSync::ReadOccupiedSync rejects truncated trailer-chain continuation bit / trailer ID.
    {
        auto writeBit = [](Net::BitStreamWriter& w, bool on) {
            uint8_t b = on ? 1u : 0u;
            w.WriteBits(&b, 1);
        };
        auto buildDriverSyncPrefix = [&](Net::BitStreamWriter& w) {
            // timeContext (u8), latency (compressed u16), full keys (byte + 2x flag(false) + 2x stick),
            // remoteModel (compressed u16), position (24+24+32), rotation (3x u16),
            // velocity (flag false), turnVelocity (flag false), health (12 bits).
            w.Write(uint8_t(1));
            w.WriteCompressed(uint32_t(25), 2);
            w.Write(uint8_t(0));
            writeBit(w, false);
            writeBit(w, false);
            w.Write(uint8_t(0));
            w.Write(uint8_t(0));
            w.WriteCompressed(uint32_t(411), 2);
            uint8_t zero3[3] = {};
            w.WriteBits(zero3, 24);
            w.WriteBits(zero3, 24);
            w.Write(10.f);
            w.Write(uint16_t(0));
            w.Write(uint16_t(0));
            w.Write(uint16_t(0));
            writeBit(w, false);
            writeBit(w, false);
            uint8_t hp[2] = {0xFF, 0x0F};
            w.WriteBits(hp, 12);
        };

        // Cut right before the trailer continuation bit.
        Net::BitStreamWriter cutMore;
        buildDriverSyncPrefix(cutMore);
        VehicleSync::OccupiedSync out{};
        Net::BitStreamReader r1(cutMore.GetData(), cutMore.GetByteLength(), cutMore.GetBitLength());
        Check(!VehicleSync::ReadOccupiedSync(r1, 0, out),
              "ReadOccupiedSync rejects truncated trailer continuation bit");

        // Trailer continuation bit set (true), but truncated mid-ElementID (only 8 of 17 bits).
        Net::BitStreamWriter cutId;
        buildDriverSyncPrefix(cutId);
        writeBit(cutId, true);
        cutId.Write(uint8_t(0x55));
        Net::BitStreamReader r2(cutId.GetData(), cutId.GetByteLength(), cutId.GetBitLength());
        Check(!VehicleSync::ReadOccupiedSync(r2, 0, out),
              "ReadOccupiedSync rejects truncated trailer ElementID");
    }

    // 3. Rpc::SetColshapeSize accepts zero WriteVector and rejects truncated non-zero WriteVector.
    {
        Fixture f;
        Pkt zeroSize(77);
        zeroSize.U8(MtaIds::Rpc::SetColshapeSize).Id(300);
        zeroSize.w.WriteVector(0.f, 0.f, 0.f);
        Check(f.Send(zeroSize), "SetColshapeSize accepts zero WriteVector");

        Pkt truncSize(77);
        truncSize.U8(MtaIds::Rpc::SetColshapeSize).Id(300).F32(5.f).U16(32768);
        Check(!f.Send(truncSize), "SetColshapeSize rejects truncated WriteVector");
    }
}

}  // namespace

int main() {
    TestEntityAddFixes();
    TestDeadProvisionalHandlersRemoved();
    TestLightSync();
    TestVehicleResyncAndDamageSync();
    TestExplosionFireProjectile();
    TestPickups();
    TestVehicleSpawnAndTrailer();
    TestObjectSync();
    TestLatentTransferAndPedTask();
    TestLocalWastedAndGuiFixes();
    TestRemainingPacketsAndTextItems();
    TestPostJoinInboundAndOutboundPackets();
    TestParityClientEvents();
    TestAllRemainingParityClientEvents();
    TestPcCompatTextAndEncodingFixes();
    TestMultiplayerSyncParityFixes();
    TestRound2SyncAndExtendedRadarFixes();
    TestRound3ElementRpcAndJetpackFixes();
    TestRound4CursorSyncIntervalsAndSpawnFixes();
    TestPcNetworkDisconnectMessages();
    TestLargeEntityAddAndCjClothes();
    TestCodeReviewAndSyncParityFixes();
    TestConcurrencyAndLeakAuditFixes();
    TestSyncParityAndAttachedRotationFixes();
    TestCdnDownloadPipelineFixes();
    TestProjectileOccupantsDisconnectAndNanGuards();
    TestHealthSpawnSirenRotorAndNanParity();
    TestPass3EntityBlipPickupObjectAndNanParity();
    TestPass6MapInfoTextPickupAndFireParity();
    TestPass7CombatSatchelSyncAndValidationParity();
    TestPass8WriteVectorAndTrailerTruncation();
    std::printf("core_packets_tests: %u checks passed\n", checks);
    return 0;
}
