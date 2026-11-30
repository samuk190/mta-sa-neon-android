// neon_headless: host-side join client for the MTA Neon protocol.
//
// Usage: neon_headless [host] [port] [nickname] [seconds] [mode]
//   defaults: worldrpgbroficial.duckdns.org 22003 HeadlessBot 60 observer
//   mode:     observer  passive; logs relayed vehicle, bullet and in/out packets
//             driver    enters the first drivable car, drives 20 s, exits, fires 3 shots
//             (see game_script.cpp)
//
// Routing matches jni/JNI_OnLoad.cpp: the join state machine consumes the handshake
// packets; once the join is Complete every other application packet goes to
// PacketHandler (which strips the [99][gameId] envelope itself).
// Exit code: 0 when the join reached JoinState::Complete at any point, else 1.

#include <mutex>  // ElementManager.cpp needs std::unique_lock; libstdc++ does not pull <mutex> in

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>

#include "net/HttpDownloader.h"
#include "net/NeonJoinProtocol.h"
#include "net/raknet/RakNetWrapper.h"
#include "gtasa/GameEngine.h"
#include "gtasa/RemoteVehicle.h"
#include "shared/CombatSync.h"
#include "shared/ElementManager.h"
#include "shared/LuaVMStub.h"
#include "shared/PacketHandler.h"
#include "shared/ResourceFiles.h"
#include "shared/ServerWorld.h"
#include "shared/SyncManager.h"
#include "shared/VehicleSync.h"

#include "game_script.h"
#include "packet_log.h"
#include "send_tap.h"

namespace {

using WorldRPG::Net::JoinState;
using WorldRPG::Net::NeonPacketID;

const char* GameIdName(uint8_t id) {
    switch (static_cast<NeonPacketID>(id)) {
        case NeonPacketID::SERVER_JOIN: return "SERVER_JOIN";
        case NeonPacketID::SERVER_JOIN_DATA: return "SERVER_JOIN_DATA";
        case NeonPacketID::SERVER_JOIN_COMPLETE: return "SERVER_JOIN_COMPLETE";
        case NeonPacketID::PLAYER_JOIN: return "PLAYER_JOIN";
        case NeonPacketID::PLAYER_JOINDATA: return "PLAYER_JOINDATA";
        case NeonPacketID::PLAYER_QUIT: return "PLAYER_QUIT";
        case NeonPacketID::PLAYER_TIMEOUT: return "PLAYER_TIMEOUT";
        case NeonPacketID::MOD_NAME: return "MOD_NAME";
        case NeonPacketID::PACKET_PROGRESS: return "PACKET_PROGRESS";
        case NeonPacketID::SERVER_JOINEDGAME: return "SERVER_JOINEDGAME";
        case NeonPacketID::SERVER_DISCONNECTED: return "SERVER_DISCONNECTED";
        case NeonPacketID::RPC: return "RPC";
        case NeonPacketID::PLAYER_LIST: return "PLAYER_LIST";
        case NeonPacketID::ENTITY_ADD: return "ENTITY_ADD";
        case NeonPacketID::ENTITY_REMOVE: return "ENTITY_REMOVE";
        case NeonPacketID::RESOURCE_START: return "RESOURCE_START";
        case NeonPacketID::RESOURCE_STOP: return "RESOURCE_STOP";
        case NeonPacketID::RESOURCE_CLIENT_SCRIPTS: return "RESOURCE_CLIENT_SCRIPTS";
    }
    switch (id) {
        case 26: return "PLAYER_SPAWN";
        case 32: return "PLAYER_PURESYNC";
        case 33: return "PLAYER_VEHICLE_PURESYNC";
        case 58: return "VEHICLE_INOUT";
        case 98: return "PLAYER_BULLETSYNC";
        case 100: return "WEAPON_BULLETSYNC";
    }
    return "GAME_ID";
}

struct Options {
    std::string host = "worldrpgbroficial.duckdns.org";
    uint16_t port = 22003;
    std::string nickname = "HeadlessBot";
    int seconds = 60;
    WorldRPG::Headless::Mode mode = WorldRPG::Headless::Mode::Observer;
    WorldRPG::Net::JoinProfile profile = WorldRPG::Net::JoinProfile::Automatic;
    std::string identityTicketFile;
    // "Use PC Network": join through this netc.dll (needs libsaonline_netemu.so
    // on the library path) instead of the native transport.
    std::string netcPath, netcDataDir, netcProductVersion = "1.6.0-9.23081";
    // Server release: auto (with the one-time fallback JNI does), current, 189.
    WorldRPG::Net::NetcodeRelease release = WorldRPG::Net::NetcodeRelease::Automatic;
};

// First three RESOURCE_START (82) bodies: full hex to resource_start_dumps.txt, one line to stdout.
void DumpResourceStart(const uint8_t* body, size_t length, size_t bits) {
    static int dumped = 0;
    if (dumped >= 3) return;
    ++dumped;
    std::FILE* f = std::fopen("resource_start_dumps.txt", dumped == 1 ? "w" : "a");
    if (f) {
        std::fprintf(f, "RESOURCE_START #%d bytes=%zu bits=%zu\n", dumped, length, bits);
        for (size_t i = 0; i < length; ++i) {
            std::fprintf(f, "%02x", body[i]);
            if (i % 32 == 31) std::fputc('\n', f);
        }
        std::fputc('\n', f);
        std::fclose(f);
    }
    std::printf("RESOURCE_START dump #%d: bytes=%zu bits=%zu (hex in resource_start_dumps.txt)\n", dumped, length, bits);
}

Options ParseArgs(int argc, char** argv) {
    Options o;
    // Positional arguments first; `--netc <dll> --netc-data <dir> [--netc-version <v>]` anywhere.
    std::vector<std::string> positional;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--release") {
            const std::string v = i + 1 < argc ? argv[++i] : "";
            if (v == "auto") o.release = WorldRPG::Net::NetcodeRelease::Automatic;
            else if (v == "current") o.release = WorldRPG::Net::NetcodeRelease::Current;
            else if (v == "189") o.release = WorldRPG::Net::NetcodeRelease::Release189;
            else {
                std::fprintf(stderr, "neon_headless: --release needs auto, current or 189\n");
                std::exit(2);
            }
        } else if (a == "--netc" || a == "--netc-data" || a == "--netc-version") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "neon_headless: %s needs a value\n", a.c_str());
                std::exit(2);
            }
            std::string& field = a == "--netc" ? o.netcPath : a == "--netc-data" ? o.netcDataDir : o.netcProductVersion;
            field = argv[++i];
        } else {
            positional.push_back(a);
        }
    }
    if (!o.netcPath.empty() && o.netcDataDir.empty()) {
        std::fprintf(stderr, "neon_headless: --netc needs --netc-data <writable dir>\n");
        std::exit(2);
    }
    const auto& p = positional;
    if (p.size() > 0) o.host = p[0];
    if (p.size() > 1) o.port = static_cast<uint16_t>(std::atoi(p[1].c_str()));
    if (p.size() > 2) o.nickname = p[2];
    if (p.size() > 3) o.seconds = std::atoi(p[3].c_str());
    if (p.size() > 4 && p[4] == "driver") o.mode = WorldRPG::Headless::Mode::Driver;
    if (p.size() > 5 && p[5] == "standard") o.profile = WorldRPG::Net::JoinProfile::Standard;
    if (p.size() > 5 && p[5] == "legacy") o.profile = WorldRPG::Net::JoinProfile::LegacyMobile;
    if (p.size() > 6) o.identityTicketFile = p[6];
    return o;
}

// What the observer saw from the server (packets relayed from other players).
struct RelayStats {
    std::map<uint8_t, uint64_t> vehInOut;  // action -> count
    struct PlayerTrack {
        uint64_t count = 0;
        float first[3] = {0, 0, 0};
        float last[3] = {0, 0, 0};
        float maxStep = 0.f;  // largest distance between consecutive samples
        bool hasFirst = false;
    };
    std::map<uint32_t, PlayerTrack> puresync33;  // player -> track
    std::map<uint8_t, uint64_t> bullets;         // weapon -> count
    uint64_t bulletsUndecodable = 0;
};
RelayStats g_relay;

// localPlayer: the join's local ElementID, so the driver script sees only its own VEHICLE_INOUT replies.
void LogReceived(uint8_t gameId, const uint8_t* body, size_t length, size_t bits, uint32_t localPlayer) {
    using namespace WorldRPG::Headless;
    const double t = ElapsedSeconds();
    switch (gameId) {
        case 58: {
            VehInOutFields f;
            if (!DecodeVehInOutServer(body, length, bits, f)) {
                std::printf("[%7.3fs] RECV 58 vehinout undecodable bytes=%zu\n", t, length);
                return;
            }
            ++g_relay.vehInOut[f.action];
            std::printf("[%7.3fs] RECV 58 vehinout ped=%u veh=%u seat=%u action=%u (%s) door=%u reason=%u\n", t,
                        f.ped, f.veh, static_cast<unsigned>(f.seat), static_cast<unsigned>(f.action),
                        VehInOutName(f.action), static_cast<unsigned>(f.door), static_cast<unsigned>(f.reason));
            if (f.ped == localPlayer) NoteServerVehicleInOut(f.veh, f.action);
            return;
        }
        case 33: {
            WorldRPG::Net::BitStreamReader r(body, length, bits);
            uint32_t player = kNoElement;
            if (!ReadElementIdBits(r, player)) {
                std::printf("[%7.3fs] RECV 33 puresync header undecodable bytes=%zu\n", t, length);
                return;
            }
            uint32_t vehicle = kNoElement;
            uint8_t seat = 0;
            const bool known = WorldRPG::RemoteVehicle::FindOccupant(player, vehicle, seat);
            WorldRPG::VehicleSync::OccupiedSync sync;
            if (!WorldRPG::VehicleSync::ReadOccupiedSync(r, seat, sync) || !sync.hasDriverBlock) {
                std::printf("[%7.3fs] RECV 33 puresync player=%u seat=%u occupant=%s body not decoded (bytes=%zu)\n",
                            t, player, static_cast<unsigned>(seat), known ? "known" : "unknown", length);
                return;
            }
            auto& track = g_relay.puresync33[player];
            const float p[3] = {sync.position.x, sync.position.y, sync.position.z};
            if (track.hasFirst) {
                const float dx = p[0] - track.last[0], dy = p[1] - track.last[1], dz = p[2] - track.last[2];
                const float step = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (step > track.maxStep) track.maxStep = step;
            } else {
                for (int i = 0; i < 3; ++i) track.first[i] = p[i];
                track.hasFirst = true;
            }
            for (int i = 0; i < 3; ++i) track.last[i] = p[i];
            ++track.count;
            std::printf("[%7.3fs] RECV 33 puresync player=%u veh=%u seat=%u occupant=%s pos=(%.2f,%.2f,%.2f) "
                        "vel=(%.3f,%.3f,%.3f) rotZ=%.1f vehHp=%.0f playerHp=%.0f accel=%u steer=%d\n",
                        t, player, vehicle, static_cast<unsigned>(seat), known ? "known" : "unknown", p[0], p[1],
                        p[2], sync.velocity.x, sync.velocity.y, sync.velocity.z, sync.rotation.z,
                        sync.vehicleHealth, sync.playerHealth, static_cast<unsigned>(sync.keys.analogCross),
                        static_cast<int>(sync.keys.stickX));
            return;
        }
        case 98: {
            WorldRPG::Net::BitStreamReader r(body, length, bits);
            WorldRPG::Combat::SBulletSync b;
            if (!WorldRPG::Combat::ReadPlayerBulletSync(r, b)) {
                ++g_relay.bulletsUndecodable;
                std::printf("[%7.3fs] RECV 98 bullet undecodable bytes=%zu\n", t, length);
                return;
            }
            ++g_relay.bullets[b.weapon];
            std::printf("[%7.3fs] RECV 98 bullet shooter=%u weapon=%u order=%u from (%.2f,%.2f,%.2f) to (%.2f,%.2f,%.2f) hit=%d\n",
                        t, b.shooter, static_cast<unsigned>(b.weapon), static_cast<unsigned>(b.order), b.start[0],
                        b.start[1], b.start[2], b.end[0], b.end[1], b.end[2], b.hit ? 1 : 0);
            return;
        }
        case 26: {
            WorldRPG::Net::BitStreamReader r(body, length, bits);
            uint32_t player = kNoElement;
            if (ReadElementIdBits(r, player)) {
                std::printf("[%7.3fs] RECV 26 player_spawn id=%u (local so far: %u)\n", t, player,
                            WorldRPG::ServerWorld::LocalPlayer());
            }
            return;
        }
        case 5: case 6: case 23: {
            std::printf("[%7.3fs] RECV %u %s bytes=%zu hex=", t, static_cast<unsigned>(gameId), GameIdName(gameId),
                        length);
            for (size_t i = 0; i < length && i < 48; ++i) std::printf("%02x", body[i]);
            std::printf("\n");
            return;
        }
        default:
            return;
    }
}

} // namespace

int main(int argc, char** argv) {
    using namespace WorldRPG::Net;

    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    const Options opt = ParseArgs(argc, argv);
    WorldRPG::Headless::SetMode(opt.mode);
    const bool driver = opt.mode == WorldRPG::Headless::Mode::Driver;

    const std::string cacheRoot = (std::filesystem::current_path() / "resource_cache").string();
    WorldRPG::Net::HttpDownloader::SetResourceCacheRoot(cacheRoot);
    std::printf("resource cache: %s\n", cacheRoot.c_str());

    std::printf("neon_headless: %s:%u nick=%s seconds=%d mode=%s\n", opt.host.c_str(), opt.port,
                opt.nickname.c_str(), opt.seconds, driver ? "driver" : "observer");

    RakNetWrapper net;
    NeonJoinClient join;
    bool reachedComplete = false;
    join.SetIdentityCallback([&](uint64_t id, const std::string&, const std::string&, WorldRPG::Net::NeonAuthMode) {
        std::string ticket;
        if (!opt.identityTicketFile.empty()) {
            std::error_code error;
            const auto size = std::filesystem::file_size(opt.identityTicketFile,error);
            if (error || size > 4096) {
                join.ProvideIdentityTicket(id,"","Invalid test ticket file.");
                return;
            }
            std::ifstream input(opt.identityTicketFile,std::ios::binary);
            ticket.assign(std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>());
        }
        join.ProvideIdentityTicket(id,ticket,"");
    });

    // Client subsystems exactly as JNI nativeInit builds them.
    WorldRPG::Sync::ElementManager elements;
    WorldRPG::Sync::SyncManager syncManager;
    WorldRPG::Sync::PacketHandler packetHandler;
    WorldRPG::Script::LuaVMStub luaVM;
    if (!syncManager.initialize(elements) || !packetHandler.initialize(syncManager) || !luaVM.initialize()) {
        std::printf("neon_headless: client subsystem initialization failed\n");
        return 1;
    }
    packetHandler.registerAll(net);

    join.SetStateCallback([&](JoinState state, const char* detail) {
        std::printf("[%7.3fs] STATE %s: %s\n", WorldRPG::Headless::ElapsedSeconds(), JoinStateName(state),
                    detail ? detail : "");
        if (state == JoinState::Complete) {
            reachedComplete = true;
            const NeonJoinInfo& info = join.Info();
            std::printf("[%7.3fs] JOIN local_player=%u root=%u\n", WorldRPG::Headless::ElapsedSeconds(),
                        info.localPlayerId, info.rootElementId);
            WorldRPG::Headless::MarkJoined();
            const std::string httpBase = WorldRPG::Net::HttpDownloader::BuildServerBase(info, opt.host);
            const std::string httpFallback = WorldRPG::Net::HttpDownloader::BuildFallbackServerBase(info, opt.host);
            WorldRPG::Net::HttpDownloader::SetServerBase(httpBase);
            if (!httpFallback.empty()) WorldRPG::Net::HttpDownloader::SetFallbackServerBase(httpFallback);
            std::printf("[%7.3fs] HTTP download service: %s (type=%u)\n", WorldRPG::Headless::ElapsedSeconds(),
                        httpBase.empty() ? "none" : httpBase.c_str(), static_cast<unsigned>(info.httpDownloadType));
        }
    });

    net.SetConnectionStateCallback([&](bool connected, const char* message) {
        std::printf("[%7.3fs] TRANSPORT %s: %s\n", WorldRPG::Headless::ElapsedSeconds(),
                    connected ? "connected" : "failed", message ? message : "");
        if (!connected) join.OnTransportFailure(message ? message : "Transport connection failed");
    });

    // Packet tally. Key: game id for RID_USER_PACKET_ENUM payloads, or
    // 0x100 + wire RID for any other transport packet.
    struct Tally { uint64_t count = 0; size_t firstLength = 0; };
    std::map<uint16_t, Tally> tally;

    // Same composite routing as JNI_OnLoad.cpp (join first, PacketHandler after Complete).
    net.SetPacketHandler([&](uint8_t packetId, const uint8_t* data, size_t length, size_t bitLength) -> bool {
        if (packetId != static_cast<uint8_t>(PacketID::USER_PACKET_ENUM) || length < 1) {
            Tally& t = tally[static_cast<uint16_t>(0x100 + packetId)];
            if (t.count++ == 0) {
                std::printf("[%7.3fs] PACKET transport rid=%u len=%zu\n", WorldRPG::Headless::ElapsedSeconds(),
                            packetId, length);
            }
            return false;
        }
        const uint8_t gameId = data[0];
        Tally& t = tally[gameId];
        if (t.count++ == 0) {
            t.firstLength = length - 1;
            std::printf("[%7.3fs] PACKET id=%u %s len=%zu (first)\n", WorldRPG::Headless::ElapsedSeconds(), gameId,
                        GameIdName(gameId), length - 1);
        }
        const size_t bodyBits = bitLength >= 8 ? bitLength - 8 : 0;
        if (gameId == 82) DumpResourceStart(data + 1, length - 1, bodyBits);
        LogReceived(gameId, data + 1, length - 1, bodyBits, join.Info().localPlayerId);
        if (join.ProcessGamePacket(gameId, data + 1, length - 1, bodyBits)) return true;
        if (join.State() != JoinState::Complete) return false;
        return packetHandler.handlePacket(packetId, data, length, bitLength);
    });

    // nativeConnect: transport first, then the join attempt.
    auto startTransport = [&] {
        return opt.netcPath.empty()
            ? net.StartNetwork(opt.host.c_str(), opt.port)
            : net.StartPcNetwork(opt.host, opt.port, opt.netcPath, opt.netcDataDir, opt.netcProductVersion);
    };
    const bool started = startTransport();
    // As JNI: --release only applies with --netc (PC Network).
    const auto release = opt.netcPath.empty() ? WorldRPG::Net::NetcodeRelease::Current : opt.release;
    if (!started || !join.Begin(net, opt.nickname, "", opt.profile, release)) {
        std::printf("neon_headless: could not start the join attempt\n");
        net.StopNetwork();
        return 1;
    }

    // nativePulse loop at 10 ms cadence for the requested duration. A Failed
    // join is terminal, so the loop ends early in that case.
    // Pulse order matches JNI nativePulse: network, join, resources, then the DX frame (~60 Hz).
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(opt.seconds);
    auto nextFrame = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() < deadline) {
        WorldRPG::Game::BeginServerSession();
        net.DoPulse();
        join.Pulse();
        // Same release fallback as JNI nativePulse.
        if (join.TakeReleaseFallback()) {
            const auto release = join.FallbackRelease();
            std::printf("[%7.3fs] RELEASE fallback to %s\n", WorldRPG::Headless::ElapsedSeconds(),
                        release == WorldRPG::Net::NetcodeRelease::Release189 ? "release 189" : "current");
            net.StopNetwork();
            WorldRPG::ServerWorld::ResetSession();
            WorldRPG::RemoteVehicle::ResetSession();
            if (!startTransport() ||
                !join.Begin(net, opt.nickname, "", opt.profile, WorldRPG::Net::NetcodeRelease::Automatic, release)) {
                std::printf("neon_headless: release fallback could not reconnect\n");
                break;
            }
        }
        WorldRPG::Script::ActiveVmPulseResources();
        if (std::chrono::steady_clock::now() >= nextFrame) {
            WorldRPG::Script::ActiveVmPump();
            nextFrame += std::chrono::milliseconds(16);
        }
        if (join.State() == JoinState::Failed) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    // Client-file downloads run on worker threads; keep pulsing (so resources still start) for a bounded wait.
    bool httpIdle = false;
    const auto drainDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (std::chrono::steady_clock::now() < drainDeadline) {
        httpIdle = WorldRPG::Net::HttpDownloader::WaitIdle(50);
        WorldRPG::Script::ActiveVmPulseResources();
        if (httpIdle) break;
    }
    WorldRPG::Script::ActiveVmPulseResources();
    // Shutdown drops what is still queued and lets running transfers finish; stats are read after it.
    WorldRPG::Net::HttpDownloader::Shutdown();
    const auto resourceTotals = WorldRPG::Net::GetResourceStartTotals();
    const auto httpStats = WorldRPG::Net::HttpDownloader::GetStats();

    const JoinState finalState = join.State();
    const NeonJoinInfo& info = join.Info();
    std::printf("\n== summary (%.1fs) mode=%s nick=%s ==\n", WorldRPG::Headless::ElapsedSeconds(),
                driver ? "driver" : "observer", opt.nickname.c_str());
    std::printf("final state: %s\n", JoinStateName(finalState));
    std::printf("reached complete: %s\n", reachedComplete ? "yes" : "no");
    std::printf("server: name=\"%s\" version=\"%s\" bitstream=%u mod=\"%s\" error=\"%s\"\n",
                info.serverName.c_str(), info.serverVersionText.c_str(),
                static_cast<unsigned>(info.serverBitStreamVersion), info.modName.c_str(),
                info.lastError.c_str());
    std::printf("disconnect: type=%u reason=\"%s\"\n", static_cast<unsigned>(info.disconnectType),
                info.disconnectReason.c_str());
    std::printf("received (relayed) vehicle in/out by action:");
    for (const auto& [action, count] : g_relay.vehInOut) {
        std::printf(" %u(%s)=%llu", static_cast<unsigned>(action), WorldRPG::Headless::VehInOutName(action),
                    static_cast<unsigned long long>(count));
    }
    std::printf("\n");
    for (const auto& [player, track] : g_relay.puresync33) {
        std::printf("received 33 player=%u count=%llu first=(%.2f,%.2f,%.2f) last=(%.2f,%.2f,%.2f) max_step=%.2f\n",
                    player, static_cast<unsigned long long>(track.count), track.first[0], track.first[1],
                    track.first[2], track.last[0], track.last[1], track.last[2], track.maxStep);
    }
    if (g_relay.puresync33.empty()) std::printf("received 33: none decoded\n");
    std::printf("received 98 bullets by weapon:");
    for (const auto& [weapon, count] : g_relay.bullets) {
        std::printf(" %u=%llu", static_cast<unsigned>(weapon), static_cast<unsigned long long>(count));
    }
    std::printf(" undecodable=%llu\n", static_cast<unsigned long long>(g_relay.bulletsUndecodable));
    WorldRPG::Headless::PrintSentSummary();
    std::printf("resource start: packets=%llu parsed=%llu failed=%llu layout desktop=%llu mobile-shim=%llu\n",
                static_cast<unsigned long long>(resourceTotals.packets), static_cast<unsigned long long>(resourceTotals.parsed),
                static_cast<unsigned long long>(resourceTotals.failed), static_cast<unsigned long long>(resourceTotals.desktopLayout),
                static_cast<unsigned long long>(resourceTotals.mobileShimLayout));
    std::printf("resource files: listed=%llu client=%llu auto-download=%llu\n",
                static_cast<unsigned long long>(resourceTotals.filesListed),
                static_cast<unsigned long long>(resourceTotals.clientFilesListed),
                static_cast<unsigned long long>(resourceTotals.autoDownloadFiles));
    std::printf("http downloads: queued=%llu cached=%llu downloaded=%llu (md5-verified=%llu crc-only=%llu) mismatch=%llu failed=%llu "
                "bytes=%llu skipped-dup=%llu dropped=%llu idle=%s\n",
                static_cast<unsigned long long>(httpStats.queued), static_cast<unsigned long long>(httpStats.cached),
                static_cast<unsigned long long>(httpStats.downloaded), static_cast<unsigned long long>(httpStats.md5Verified),
                static_cast<unsigned long long>(httpStats.crcVerified), static_cast<unsigned long long>(httpStats.mismatches),
                static_cast<unsigned long long>(httpStats.failed), static_cast<unsigned long long>(httpStats.bytes),
                static_cast<unsigned long long>(httpStats.skippedDuplicate), static_cast<unsigned long long>(httpStats.dropped),
                httpIdle ? "yes" : "no");
    for (const auto& sample : httpStats.samples) {
        std::printf("  sample %s size=%llu crc=%08x md5=%s packet[md5=%s crc=%08x]\n", sample.path.c_str(),
                    static_cast<unsigned long long>(sample.size), sample.crc, sample.md5Hex.c_str(),
                    sample.packetHadMd5 ? sample.packetMd5Hex.c_str() : "absent", sample.packetCrc);
    }
    for (const auto& failure : httpStats.failures) std::printf("  failure: %s\n", failure.c_str());
    std::printf("packets received:\n");
    for (const auto& [key, t] : tally) {
        if (key >= 0x100) {
            std::printf("  transport rid=%u  count=%llu\n", static_cast<unsigned>(key - 0x100),
                        static_cast<unsigned long long>(t.count));
        } else {
            std::printf("  id=%-3u %-24s count=%llu\n", static_cast<unsigned>(key),
                        GameIdName(static_cast<uint8_t>(key)),
                        static_cast<unsigned long long>(t.count));
        }
    }

    join.Reset();
    net.StopNetwork();
    return reachedComplete ? 0 : 1;
}
