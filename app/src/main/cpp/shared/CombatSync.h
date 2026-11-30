#pragma once

// Combat sync (S6): bullet packet decoders and damage registration.
// Read orders follow mta_neon CNetAPI::ReadBulletsync / ReadWeaponBulletsync.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace WorldRPG::Net {
class BitStreamReader;
class BitStreamWriter;
}

namespace WorldRPG::Combat {

// MTA SBodypartSync: a pie-piece body part is 3..9, written as (part - 3) in
// 3 bits and read back with +3. Non-bullet damage (explosion, fire, drowning)
// reports piece 0, which is not a valid pie piece; clamp it to 3 (torso) as the
// desktop client does, so the unsigned subtraction never wraps on the wire.
inline uint32_t EncodeBodypart(uint8_t part) {
    return static_cast<uint32_t>((part >= 3 && part <= 9 ? part : 3) - 3);
}

struct DamageReport {
    uint64_t serial = 0;
    uint32_t attacker = 0;
    uint8_t weapon = 0, zone = 3;
};

// Pure sync carries the latest hit. A send can overlap another identical hit or a respawn.
class PendingDamage {
public:
    void record(uint32_t attacker, uint8_t weapon, uint8_t zone) {
        if (!attacker || attacker >= 0x1FFFFu) return;
        std::lock_guard lock(mutex);
        latest = {++sequence, attacker, weapon, uint8_t(zone >= 3 && zone <= 9 ? zone : 3)};
    }
    DamageReport peek() const {
        std::lock_guard lock(mutex);
        return latest;
    }
    void acknowledge(uint64_t serial) {
        if (!serial) return;
        std::lock_guard lock(mutex);
        if (latest.serial == serial) latest = {};
    }
    void clear() {
        std::lock_guard lock(mutex);
        latest = {};
    }
private:
    mutable std::mutex mutex;
    uint64_t sequence = 0;
    DamageReport latest;
};

// PLAYER_BULLETSYNC (98), after the 17-bit ElementID of the shooter:
// weapon u8, start 3xfloat, end 3xfloat, order u8, hit bit,
// [damage float, zone u8, victim ElementID(17 bits)] when hit.
struct BulletHit {
    uint32_t victim = 0xFFFFFFFFu;
    float damage = 0.f;
    uint8_t zone = 0;
};

void WriteBulletHit(Net::BitStreamWriter& w, const BulletHit& hit);
void ResetBulletSync();
void ForgetShooter(uint32_t id);

struct SBulletSync {
    uint32_t shooter = 0;
    uint8_t weapon = 0;
    uint8_t order = 0;
    float start[3] = {0.f, 0.f, 0.f};
    float end[3] = {0.f, 0.f, 0.f};
    bool hit = false;
    float damage = 0.f;
    uint8_t zone = 0;
    uint32_t victim = 0xFFFFFFFFu;
};

// WEAPON_BULLETSYNC (100): Server-relayed CCustomWeaponBulletSyncPacket::Write
// (CCustomWeaponBulletSyncPacket.cpp:44-59, CNetAPI.cpp:147-159, 2368-2389):
// [ElementID shooter][ElementID weapon][CVector start][CVector end][u8 order].
struct SWeaponBulletSync {
    uint32_t shooter = 0;
    uint32_t weaponElement = 0;
    uint8_t order = 0;
    float start[3] = {0.f, 0.f, 0.f};
    float end[3] = {0.f, 0.f, 0.f};
};

// SYNC_SETTINGS (99): CPacketHandler::Packet_SyncSettings (CPacketHandler.cpp:5839-5891).
struct SyncSettings {
    bool vehExtrapolateEnabled = false;
    int16_t vehExtrapolateBaseMs = 0;
    int16_t vehExtrapolateScalePercent = 0;
    int16_t vehExtrapolateMaxMs = 0;
    bool useAltPulseOrder = false;
    bool allowFastSprintFix = false;
    bool allowBadDrivebyHitboxFix = false;
    bool allowShotgunDamageFix = false;
    uint8_t allowMultiCommandHandlers = 1;
};

bool ReadPlayerBulletSync(WorldRPG::Net::BitStreamReader& reader, SBulletSync& out);
bool ReadWeaponBulletSync(WorldRPG::Net::BitStreamReader& reader, SWeaponBulletSync& out);

// Reference duplicate filter: same vectors and no newer order counter means duplicate.
// Updates the per-shooter state. Returns false for duplicates.
bool AcceptPlayerBulletSync(const SBulletSync& bullet);

// CClientPlayer::DischargeWeapon compensates a recently interrupted local victim
// only for the part of the backup hit the native replay did not already apply.
void SetLocalNetworkInterrupted(bool interrupted);
float RemainingBackupDamage(const SBulletSync& bullet, uint32_t localPlayer, float nativeDamage,
                            std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
// Apply a confirmed backup hit to live vitals. Returns false for an invalid hit or a dead victim.
bool ApplyBackupDamage(float amount, float& health, float& armor);

// Victim health from PLAYER_PURESYNC. Remote players only. The shooter's
// record is never written from this value.
void RegisterVictimHealth(uint32_t id, uint8_t health, uint32_t localPlayer);

// Sender gate (desktop CClientGame::GetWeaponTypeUsesBulletSync): true when the weapon is in the list from the
// last SYNC_SETTINGS (99). Before any SYNC_SETTINGS arrives the default is weapon ids 22..34.
bool WeaponUsesBulletSync(uint8_t weapon);

// SYNC_SETTINGS (99): CPacketHandler::Packet_SyncSettings (CPacketHandler.cpp:5839-5891).
// Reads bullet weapon list, optional vehicle extrapolation settings, misc fix flags, and
// allowMultiCommandHandlers policy. An incomplete weapon list leaves the previous set intact. Thread-safe.
bool ReadSyncSettingsWeapons(WorldRPG::Net::BitStreamReader& reader);
SyncSettings CurrentSyncSettings();

// Receive gate for PLAYER_BULLETSYNC (98) and WEAPON_BULLETSYNC (100). Reference CClientWeaponManager::HasWeaponBulletSync:
// fixed weapon ids 22..34, independent of the SYNC_SETTINGS list.
bool ReceivesBulletSyncWeapon(uint8_t weapon);

} // namespace WorldRPG::Combat
