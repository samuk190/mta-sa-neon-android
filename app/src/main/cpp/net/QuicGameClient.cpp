#include "QuicGameClient.h"
#ifdef __ANDROID__
#include "libneon_gameplay.h"
#include <array>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace WorldRPG::Net {
namespace {
struct InstallKey {
    JavaVM* vm;
    jclass type;
    jmethodID sign;
};

int SignDigest(uintptr_t key, const uint8_t* digest, uint8_t* der, int capacity) {
    if (!key || !digest || !der || capacity <= 0) return 0;
    auto& signer = *reinterpret_cast<InstallKey*>(key);
    if (!signer.vm || !signer.type || !signer.sign) return 0;
    JNIEnv* env = nullptr;
    auto status = signer.vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    bool attach = status == JNI_EDETACHED;
    if (attach) {
        if (signer.vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return 0;
    } else if (status != JNI_OK) {
        return 0;
    }
    if (!env) {
        if (attach) signer.vm->DetachCurrentThread();
        return 0;
    }
    int length = 0;
    if (env->PushLocalFrame(4) == JNI_OK) {
        auto data = env->NewByteArray(32);
        if (data && !env->ExceptionCheck()) {
            env->SetByteArrayRegion(data, 0, 32, reinterpret_cast<const jbyte*>(digest));
        }
        if (!env->ExceptionCheck() && data) {
            auto sig = static_cast<jbyteArray>(env->CallStaticObjectMethod(signer.type, signer.sign, data));
            if (!env->ExceptionCheck() && sig) {
                const jsize sigLen = env->GetArrayLength(sig);
                if (sigLen > 0 && sigLen <= capacity) {
                    env->GetByteArrayRegion(sig, 0, sigLen, reinterpret_cast<jbyte*>(der));
                    if (!env->ExceptionCheck()) length = static_cast<int>(sigLen);
                }
            }
        }
        env->PopLocalFrame(nullptr);
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); length = 0; }
    if (attach) signer.vm->DetachCurrentThread();
    return length;
}
}

struct QuicGameClient::Connection {
    struct Frame {
        uint8_t kind = 0;
        uint32_t bits = 0;
        std::vector<uint8_t> payload;
    };
    // The Go library keeps only 8 received frames and the server drops a peer whose
    // reader stalls, so a dedicated thread drains it into this queue. A long game-thread
    // pulse (resource scripts load for seconds) then no longer costs the connection.
    static constexpr size_t kMaxQueuedBytes = 256u << 20;

    uint64_t handle = 0;
    std::string error;
    std::atomic<int> status{0};
    std::atomic<bool> stop{false};
    std::mutex lock;
    std::deque<Frame> frames;
    size_t queuedBytes = 0;
    bool closed = false;
    ~Connection() { if (handle) NeonGameClose(handle); }
};

QuicGameClient::QuicGameClient(std::shared_ptr<Connection> conn) : connection(std::move(conn)) {}
QuicGameClient::~QuicGameClient() { if (connection) connection->stop.store(true); }

std::unique_ptr<QuicGameClient> QuicGameClient::Connect(JNIEnv* env, jobject activity,
                                                         const std::string& host, uint16_t port) {
    if (!env || !activity) return nullptr;
    auto local = env->FindClass("com/saonline/neonlauncher/network/AndroidInstallCredential");
    if (!local) { env->ExceptionClear(); return nullptr; }
    auto cert = env->GetStaticMethodID(local, "gameplayCertificate", "(Landroid/content/Context;)[B");
    if (!cert && env->ExceptionCheck()) env->ExceptionClear();
    auto sign = cert ? env->GetStaticMethodID(local, "signGameplayDigest", "([B)[B") : nullptr;
    if (!sign && env->ExceptionCheck()) env->ExceptionClear();
    auto roots = sign ? env->GetStaticMethodID(local, "gameplayServerRoots", "(Landroid/content/Context;)Ljava/lang/String;") : nullptr;
    if (!roots && env->ExceptionCheck()) env->ExceptionClear();
    JavaVM* vm = nullptr;
    if (!cert || !sign || !roots || env->GetJavaVM(&vm) != JNI_OK || !vm) {
        env->DeleteLocalRef(local);
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    auto type = static_cast<jclass>(env->NewGlobalRef(local));
    env->DeleteLocalRef(local);
    auto context = env->NewGlobalRef(activity);
    if (!type || !context) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (type) env->DeleteGlobalRef(type);
        if (context) env->DeleteGlobalRef(context);
        return nullptr;
    }
    auto conn = std::make_shared<Connection>();
    std::thread([=] {
        JNIEnv* worker = nullptr;
        if (vm->AttachCurrentThread(&worker, nullptr) != JNI_OK || !worker) {
            conn->error = "Could not attach Android credential worker";
            conn->status.store(-1);
            return;
        }
        auto encoded = static_cast<jbyteArray>(worker->CallStaticObjectMethod(type, cert, context));
        std::vector<uint8_t> der;
        std::string rootFile;
        if (!worker->ExceptionCheck() && encoded) {
            auto size = worker->GetArrayLength(encoded);
            if (size > 0 && size <= 65536) {
                der.resize(size);
                worker->GetByteArrayRegion(encoded, 0, size, reinterpret_cast<jbyte*>(der.data()));
            }
        }
        if (encoded) worker->DeleteLocalRef(encoded);
        if (!worker->ExceptionCheck()) {
            auto file = static_cast<jstring>(worker->CallStaticObjectMethod(type, roots, context));
            if (!worker->ExceptionCheck() && file) {
                if (auto path = worker->GetStringUTFChars(file, nullptr)) {
                    rootFile = path;
                    worker->ReleaseStringUTFChars(file, path);
                }
            }
            if (file) worker->DeleteLocalRef(file);
        }
        if (worker->ExceptionCheck()) { worker->ExceptionClear(); der.clear(); }
        if (der.empty()) {
            conn->error = "Android install credential unavailable";
        } else {
            auto address = host + ":" + std::to_string(port);
            auto name = host;
            InstallKey signer{vm, type, sign};
            std::array<char, 512> error{};
            conn->handle = NeonGameDial(address.data(), name.data(), rootFile.data(), der.data(), der.size(),
                                        reinterpret_cast<uintptr_t>(&signer), SignDigest, error.data(), error.size());
            if (!conn->handle) conn->error = error.data();
        }
        worker->DeleteGlobalRef(type);
        worker->DeleteGlobalRef(context);
        vm->DetachCurrentThread();
        if (conn->handle) {
            std::thread([conn] {
                std::vector<uint8_t> buffer(256u << 10);
                while (!conn->stop.load()) {
                    bool full;
                    {
                        std::lock_guard<std::mutex> guard(conn->lock);
                        full = conn->queuedBytes >= Connection::kMaxQueuedBytes;
                    }
                    if (!full) {
                        uint8_t kind = 0;
                        uint32_t bits = 0;
                        const int result = NeonGamePoll(conn->handle, &kind, &bits, buffer.data(), static_cast<int>(buffer.size()));
                        if (result > 0) {
                            Connection::Frame frame;
                            frame.kind = kind;
                            frame.bits = bits;
                            frame.payload.assign(buffer.begin(), buffer.begin() + (bits + 7) / 8);
                            std::lock_guard<std::mutex> guard(conn->lock);
                            conn->queuedBytes += frame.payload.size();
                            conn->frames.push_back(std::move(frame));
                            continue;
                        }
                        if (result < 0) {
                            std::lock_guard<std::mutex> guard(conn->lock);
                            conn->closed = true;
                            return;
                        }
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }).detach();
        }
        conn->status.store(conn->handle ? 1 : -1);
    }).detach();
    return std::unique_ptr<QuicGameClient>(new QuicGameClient(std::move(conn)));
}

int QuicGameClient::Status(std::string& error) const {
    if (!connection) return -1;
    int result = connection->status.load();
    if (result < 0) error = connection->error;
    return result;
}
int QuicGameClient::Poll(uint8_t* kind, uint32_t* bits, uint8_t* payload, int capacity) {
    if (!connection || connection->status.load() != 1) return 0;
    std::lock_guard<std::mutex> guard(connection->lock);
    if (connection->frames.empty()) return connection->closed ? -1 : 0;
    auto& frame = connection->frames.front();
    if (static_cast<int>(frame.payload.size()) > capacity) return -1;
    *kind = frame.kind;
    *bits = frame.bits;
    std::copy(frame.payload.begin(), frame.payload.end(), payload);
    connection->queuedBytes -= frame.payload.size();
    connection->frames.pop_front();
    return 1;
}
bool QuicGameClient::Send(uint8_t kind, uint32_t bits, const uint8_t* payload, uint8_t mode, uint8_t channel) {
    if (!connection || connection->status.load() != 1) return false;
    return NeonGameSend(connection->handle, kind, bits, const_cast<uint8_t*>(payload), mode, channel) == 1;
}
}
#endif
