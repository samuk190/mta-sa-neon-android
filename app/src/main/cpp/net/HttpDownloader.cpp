#include "HttpDownloader.h"
#include <atomic>

#include "Checksums.h"
#include "NeonJoinProtocol.h"

#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <memory>
#include <charconv>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#ifdef __ANDROID__
#include <android/log.h>
#define HTTP_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "WorldRPGNeonHttp", __VA_ARGS__)
#else
#define HTTP_LOGI(...) do { std::printf(__VA_ARGS__); std::printf("\n"); } while (0)
#endif

namespace WorldRPG::Net::HttpDownloader {

namespace {

constexpr int kWorkerCount = 4;              // desktop clamps per-client HTTP connections to 4
constexpr int kExternalConnectTimeoutMs = 6000;   // desktop CPacketHandler.cpp:489
constexpr int kInternalConnectTimeoutMs = 10000;  // desktop CPacketHandler.cpp:498
constexpr int kSocketTimeoutMs = 20000;
constexpr int kPollSliceMs = 200;
constexpr int kMaxRedirects = 5;
constexpr size_t kMaxFailureNotes = 20;
constexpr size_t kMaxSamples = 4;
constexpr size_t kMaxHeaderLine = 8192;
constexpr size_t kMaxHeaderLines = 128;

struct HttpTarget {
    bool https = false;
    std::string host;
    std::string port;
    std::string pathPrefix;  // from the external URL form, "" for the port form
};

struct Request {
    std::string cachePath;
    std::string serverBase;
    std::string fallbackServerBase;
    std::string resource;
    std::string file;
    uint32_t generation = 0;
    uint64_t size = 0;
    uint32_t crc = 0;
    bool hasMd5 = false;
    uint8_t md5[16] = {};
};

// Transfer box source (desktop CTransferBox: "Download Progress: X of Y"). Total is the size of the
// files queued for transfer; done counts the bytes written so far. A cached file leaves the total, and
// a failed one takes its bytes back, so the box never waits for bytes that will not arrive.
std::atomic<uint64_t> g_transferTotal{0};
std::atomic<uint64_t> g_transferDone{0};
thread_local uint64_t t_transferReceived = 0;

void TransferSubtract(std::atomic<uint64_t>& value, uint64_t amount) {
    uint64_t current = value.load();
    while (!value.compare_exchange_weak(current, current > amount ? current - amount : 0)) {}
}

struct Outcome {
    enum class Kind { Cached, Downloaded, Mismatch, Failed } kind = Kind::Failed;
    uint64_t bytes = 0;
    std::string note;
    Sample sample;
};

struct State {
    std::mutex mutex;
    std::condition_variable wake;  // work queued or stop requested
    std::condition_variable idle;  // queue drained and no transfer running
    std::deque<Request> queue;
    std::vector<Completion> completions;
    std::unordered_map<std::string, uint32_t> latestQueued;
    std::unordered_set<std::string> activePaths;
    std::vector<std::thread> workers;
    size_t active = 0;
    std::atomic<bool> stopping{false};
    bool rootWarned = false;
    bool baseWarned = false;
    std::string cacheRoot;
    std::string serverBase;
    std::string fallbackServerBase;
    Stats stats;

    ~State() { StopAndJoin(); }

    void StopAndJoin() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
            stats.dropped += queue.size();
            for (const Request& req : queue) {
                completions.push_back({req.resource, req.file, req.generation, false, "dropped at shutdown"});
            }
            queue.clear();
        }
        wake.notify_all();
        for (std::thread& worker : workers) {
            if (worker.joinable()) worker.join();
        }
        workers.clear();
    }
};

State& GetState() {
    static State state;
    return state;
}

std::string TrimTrailingSlashes(std::string value) {
    while (!value.empty() && value.back() == '/') value.pop_back();
    return value;
}

// Creates every directory component of `path` (POSIX mkdir -p).
bool EnsureDirectories(const std::string& path) {
    size_t pos = 0;
    while (pos <= path.size()) {
        size_t next = path.find('/', pos);
        if (next == std::string::npos) next = path.size();
        const std::string current = path.substr(0, next);
        if (!current.empty() && ::mkdir(current.c_str(), 0775) != 0 && errno != EEXIST) return false;
        pos = next + 1;
    }
    return true;
}

bool EnsureParentDirectory(const std::string& filePath) {
    const size_t slash = filePath.rfind('/');
    if (slash == std::string::npos) return true;
    return EnsureDirectories(filePath.substr(0, slash));
}

bool HashExistingFile(const std::string& path, FileHasher& hasher) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    std::vector<uint8_t> buffer(64 * 1024);
    size_t got = 0;
    while ((got = std::fread(buffer.data(), 1, buffer.size(), file)) > 0) hasher.Update(buffer.data(), got);
    const bool ok = std::ferror(file) == 0;
    std::fclose(file);
    return ok;
}

// Percent-encodes a URL path. '/' is kept so file names with folders survive.
std::string EncodePath(const std::string& value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size());
    for (unsigned char c : value) {
        const bool unreserved = std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~' || c == '/';
        if (unreserved) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

// Accepts "http://host[:port][/prefix]" and "https://host[:port][/prefix]".
bool ParseBaseUrl(const std::string& base, HttpTarget& target, std::string& error) {
    target = HttpTarget{};
    std::string lowerPrefix;
    const size_t prefixLen = std::min<size_t>(base.size(), 8);
    lowerPrefix.reserve(prefixLen);
    for (size_t i = 0; i < prefixLen; ++i) {
        lowerPrefix.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(base[i]))));
    }
    size_t schemeLen = 0;
    if (lowerPrefix.rfind("http://", 0) == 0) {
        target.https = false;
        schemeLen = 7;
    } else if (lowerPrefix.rfind("https://", 0) == 0) {
        target.https = true;
        schemeLen = 8;
    } else {
        error = "base URL is not http:// or https://";
        return false;
    }
    const std::string rest = base.substr(schemeLen);
    const size_t slash = rest.find('/');
    const std::string hostPort = rest.substr(0, slash);
    target.pathPrefix = slash == std::string::npos ? std::string() : TrimTrailingSlashes(rest.substr(slash));
    const char* defaultPort = target.https ? "443" : "80";
    if (!hostPort.empty() && hostPort[0] == '[') {
        const size_t end = hostPort.find(']');
        if (end == std::string::npos) {
            error = "base URL has invalid IPv6 host";
            return false;
        }
        target.host = hostPort.substr(1, end - 1);
        if (end + 1 < hostPort.size()) {
            if (hostPort[end + 1] != ':') {
                error = "base URL has invalid port";
                return false;
            }
            target.port = hostPort.substr(end + 2);
        } else {
            target.port = defaultPort;
        }
    } else {
        const size_t colon = hostPort.rfind(':');
        if (colon == std::string::npos) {
            target.host = hostPort;
            target.port = defaultPort;
        } else {
            target.host = hostPort.substr(0, colon);
            target.port = hostPort.substr(colon + 1);
        }
    }
    if (target.host.empty() || target.port.empty()) {
        error = "base URL has no host";
        return false;
    }
    return true;
}

std::string FormatHostHeader(const HttpTarget& target) {
    const bool ipv6 = target.host.find(':') != std::string::npos;
    std::string host = ipv6 ? ("[" + target.host + "]") : target.host;
    const char* defaultPort = target.https ? "443" : "80";
    if (target.port != defaultPort) host += ":" + target.port;
    return host;
}

std::string FormatOrigin(const HttpTarget& target) {
    return std::string(target.https ? "https://" : "http://") + FormatHostHeader(target);
}

bool IsSafeRelativeSegmentPath(const std::string& path, bool allowSubdirs) {
    if (path.empty() || path.size() > 512 || path.front() == '/') return false;
    for (unsigned char c : path) {
        if (c < 0x20 || c == 0x7F || c == '\\') return false;
        if (!allowSubdirs && c == '/') return false;
    }
    size_t start = 0;
    while (true) {
        const size_t end = path.find('/', start);
        const std::string_view seg = std::string_view(path).substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        if (seg.empty() || seg == "." || seg == "..") return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

// Polls one socket descriptor until `events` is ready, `timeoutMs` elapses, or Shutdown() is requested.
bool WaitSocket(int fd, short events, int timeoutMs, std::string& error) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (true) {
        if (GetState().stopping.load(std::memory_order_acquire)) {
            error = "cancelled";
            return false;
        }
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0) {
            error = "timeout";
            return false;
        }
        const int slice = static_cast<int>(std::min<std::chrono::milliseconds::rep>(left.count(), kPollSliceMs));
        pollfd pfd{};
        pfd.fd = fd;
        pfd.events = events;
        const int rc = ::poll(&pfd, 1, slice);
        if (rc < 0) {
            if (errno == EINTR) continue;
            error = std::string("poll: ") + std::strerror(errno);
            return false;
        }
        if (rc == 0) continue;
        if (pfd.revents & POLLNVAL) {
            error = "socket invalid";
            return false;
        }
        return true;
    }
}

bool SleepInterruptible(int delayMs) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(delayMs);
    while (true) {
        if (GetState().stopping.load(std::memory_order_acquire)) return false;
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0) return true;
        const auto slice = std::min<std::chrono::milliseconds::rep>(left.count(), 50);
        std::this_thread::sleep_for(std::chrono::milliseconds(slice));
    }
}

// Buffered reader over one TCP socket. Owns the descriptor.
class HttpConnection {
public:
    explicit HttpConnection(int fd) : fd_(fd) {}
    ~HttpConnection() {
        if (fd_ >= 0) ::close(fd_);
    }
    HttpConnection(const HttpConnection&) = delete;
    HttpConnection& operator=(const HttpConnection&) = delete;

    bool FullyConsumed() const { return pos_ == buffer_.size(); }

    bool Send(const std::string& data, std::string& error) {
        size_t offset = 0;
        while (offset < data.size()) {
            if (!WaitSocket(fd_, POLLOUT, kSocketTimeoutMs, error)) return false;
            const ssize_t n = ::send(fd_, data.data() + offset, data.size() - offset, MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
            if (n <= 0) {
                error = std::string("send: ") + std::strerror(n < 0 ? errno : EPIPE);
                return false;
            }
            offset += static_cast<size_t>(n);
        }
        return true;
    }

    // Returns bytes copied (>0), 0 at end of stream, -1 on error (error set).
    ssize_t ReadSome(uint8_t* out, size_t max, std::string& error) {
        if (pos_ >= buffer_.size()) {
            buffer_.clear();
            pos_ = 0;
            char chunk[16384];
            ssize_t n = 0;
            while (true) {
                if (!WaitSocket(fd_, POLLIN, kSocketTimeoutMs, error)) return -1;
                n = ::recv(fd_, chunk, sizeof(chunk), 0);
                if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
                break;
            }
            if (n < 0) {
                error = std::string("recv: ") + std::strerror(errno);
                return -1;
            }
            if (n == 0) return 0;
            buffer_.assign(chunk, static_cast<size_t>(n));
        }
        const size_t take = std::min(max, buffer_.size() - pos_);
        std::memcpy(out, buffer_.data() + pos_, take);
        pos_ += take;
        return static_cast<ssize_t>(take);
    }

    // Reads one CRLF (or LF) terminated line without the terminator.
    bool ReadLine(std::string& line, std::string& error) {
        line.clear();
        while (true) {
            const size_t newline = buffer_.find('\n', pos_);
            if (newline != std::string::npos) {
                line.append(buffer_, pos_, newline - pos_);
                pos_ = newline + 1;
                if (!line.empty() && line.back() == '\r') line.pop_back();
                return true;
            }
            line.append(buffer_, pos_, std::string::npos);
            if (line.size() > kMaxHeaderLine) {
                error = "header line too long";
                return false;
            }
            buffer_.clear();
            pos_ = 0;
            char chunk[4096];
            ssize_t n = 0;
            while (true) {
                if (!WaitSocket(fd_, POLLIN, kSocketTimeoutMs, error)) return false;
                n = ::recv(fd_, chunk, sizeof(chunk), 0);
                if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
                break;
            }
            if (n < 0) {
                error = std::string("recv: ") + std::strerror(errno);
                return false;
            }
            if (n == 0) {
                error = "connection closed inside headers";
                return false;
            }
            buffer_.assign(chunk, static_cast<size_t>(n));
        }
    }

private:
    int fd_ = -1;
    std::string buffer_;
    size_t pos_ = 0;
};

bool ConnectTo(const HttpTarget& target, int connectTimeoutMs, int& fd, std::string& error) {
    if (GetState().stopping.load(std::memory_order_acquire)) {
        error = "cancelled";
        return false;
    }
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* results = nullptr;
    const int rc = ::getaddrinfo(target.host.c_str(), target.port.c_str(), &hints, &results);
    if (rc != 0) {
        error = std::string("resolve: ") + ::gai_strerror(rc);
        return false;
    }
    const auto overallDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(connectTimeoutMs);
    for (addrinfo* address = results; address && fd < 0; address = address->ai_next) {
        if (GetState().stopping.load(std::memory_order_acquire)) {
            error = "cancelled";
            break;
        }
        const auto remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            overallDeadline - std::chrono::steady_clock::now()).count();
        if (remainingMs <= 0) {
            if (error.empty()) error = "connect: timeout";
            break;
        }
        const int sock = ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (sock < 0) continue;
        const int flags = ::fcntl(sock, F_GETFL, 0);
        if (flags < 0 || ::fcntl(sock, F_SETFL, flags | O_NONBLOCK) < 0) {
            error = std::string("fcntl: ") + std::strerror(errno);
            ::close(sock);
            continue;
        }
        int connRc = ::connect(sock, address->ai_addr, address->ai_addrlen);
        if (connRc < 0 && errno != EINPROGRESS && errno != EINTR) {
            error = std::string("connect: ") + std::strerror(errno);
            ::close(sock);
            continue;
        }
        if (connRc < 0) {
            // Split remaining budget across dual-stack candidates so one blackholed family
            // does not consume the whole connect timeout before trying the next address.
            const int perAddrMs = address->ai_next
                ? static_cast<int>(std::max<long long>(500, remainingMs / 2))
                : static_cast<int>(remainingMs);
            std::string waitErr;
            if (!WaitSocket(sock, POLLOUT, perAddrMs, waitErr)) {
                error = waitErr == "cancelled" ? waitErr : ("connect: " + waitErr);
                ::close(sock);
                if (waitErr == "cancelled") break;
                continue;
            }
            int soErr = 0;
            socklen_t soLen = sizeof(soErr);
            if (::getsockopt(sock, SOL_SOCKET, SO_ERROR, &soErr, &soLen) < 0 || soErr != 0) {
                error = std::string("connect: ") + std::strerror(soErr != 0 ? soErr : errno);
                ::close(sock);
                continue;
            }
        }
        ::fcntl(sock, F_SETFL, flags);
        timeval timeout{kSocketTimeoutMs / 1000, (kSocketTimeoutMs % 1000) * 1000};
        ::setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        fd = sock;
    }
    ::freeaddrinfo(results);
    return fd >= 0;
}

bool ParseChunkSizeLine(const std::string& line, unsigned long long& sizeOut) {
    if (line.empty() || !std::isxdigit(static_cast<unsigned char>(line[0]))) return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long long val = std::strtoull(line.c_str(), &end, 16);
    if (errno == ERANGE || end == line.c_str()) return false;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end != '\0' && *end != ';') return false;
    sizeOut = val;
    return true;
}

bool ParseFullUrl(const std::string& url, HttpTarget& target, std::string& requestPath, std::string& error) {
    const size_t schemeEnd = url.find("://");
    if (schemeEnd == std::string::npos) {
        error = "invalid redirect URL";
        return false;
    }
    const size_t pathStart = url.find('/', schemeEnd + 3);
    const std::string origin = pathStart == std::string::npos ? url : url.substr(0, pathStart);
    requestPath = pathStart == std::string::npos ? "/" : url.substr(pathStart);
    return ParseBaseUrl(origin, target, error);
}

// A worker owns at most one idle connection to a resource origin.
struct ResourceConnection {
    std::string host, port;
    std::unique_ptr<HttpConnection> idle;
};

bool FetchToFile(ResourceConnection& pool, const HttpTarget& initialTarget, const std::string& initialRequestPath,
                 const std::string& path, uint64_t expectedSize, int connectTimeoutMs, FileHasher& hasher, int& status,
                 bool& sizeMismatchOut, std::string& error) {
    status = 0;
    sizeMismatchOut = false;
    HttpTarget target = initialTarget;
    std::string requestPath = initialRequestPath;

    for (int hop = 0; hop <= kMaxRedirects; ++hop) {
        if (GetState().stopping.load(std::memory_order_acquire)) {
            error = "cancelled";
            return false;
        }
        status = 0;
        if (target.https) {
            const std::string fullUrl = FormatOrigin(target) + requestPath;
            if (!PlatformHttpDownloadToFile(fullUrl, path, kSocketTimeoutMs, status, error)) {
                return false;
            }
            if (!HashExistingFile(path, hasher)) {
                error = "hash read failed";
                return false;
            }
            return true;
        }
        const std::string request = "GET " + requestPath + " HTTP/1.1\r\nHost: " + FormatHostHeader(target) +
                                    "\r\nUser-Agent: MTAMobile/1.0\r\nAccept: */*\r\nAccept-Encoding: identity\r\n\r\n";
        std::unique_ptr<HttpConnection> socket = std::move(pool.idle);
        std::string line;
        // An idle connection may have expired. Retry this GET once on a fresh socket
        // only if no response line was available. No file data has been accepted yet.
        if (!socket || pool.host != target.host || pool.port != target.port ||
            !socket->Send(request, error) || !socket->ReadLine(line, error)) {
            socket.reset();
            error.clear();
            int fd = -1;
            if (!ConnectTo(target, connectTimeoutMs, fd, error)) return false;
            socket = std::make_unique<HttpConnection>(fd);
            if (!socket->Send(request, error) || !socket->ReadLine(line, error)) return false;
        }
        HttpConnection& conn = *socket;
        bool reusable = line.rfind("HTTP/1.1 ", 0) == 0;
        if (line.rfind("HTTP/", 0) != 0) {
            error = "bad status line";
            return false;
        }
        const size_t space = line.find(' ');
        if (space == std::string::npos) {
            error = "bad status line";
            return false;
        }
        status = std::atoi(line.c_str() + space + 1);

        long long contentLength = -1;
        bool chunked = false;
        std::string location;
        for (size_t lines = 0;; ++lines) {
            if (lines > kMaxHeaderLines || !conn.ReadLine(line, error)) {
                if (error.empty()) error = "too many header lines";
                return false;
            }
            if (line.empty()) break;
            const size_t colon = line.find(':');
            if (colon == std::string::npos) continue;
            std::string name = line.substr(0, colon);
            for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            std::string value = line.substr(colon + 1);
            const size_t first = value.find_first_not_of(" \t");
            value = first == std::string::npos ? std::string() : value.substr(first);
            if (name == "content-length") {
                long long parsedLength = -1;
                const auto end = value.data() + value.size();
                const auto parsed = std::from_chars(value.data(), end, parsedLength);
                if (parsed.ec != std::errc{} || parsed.ptr != end || parsedLength < 0 ||
                    (contentLength >= 0 && parsedLength != contentLength)) {
                    error = "invalid Content-Length";
                    return false;
                }
                contentLength = parsedLength;
            } else if (name == "connection") {
                for (char& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (value.find("close") != std::string::npos) reusable = false;
            } else if (name == "transfer-encoding") {
                reusable = false;
                std::string lower = value;
                for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                chunked = lower.find("chunked") != std::string::npos;
            } else if (name == "location") {
                location = value;
            }
        }
        if (status != 200) {
            const bool isRedirect = (status == 301 || status == 302 || status == 303 || status == 307 || status == 308);
            if (isRedirect && !location.empty()) {
                if (hop == kMaxRedirects) {
                    error = "too many redirects";
                    return false;
                }
                std::string locationLower = location.substr(0, std::min<size_t>(location.size(), 8));
                for (char& c : locationLower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                std::string redirectUrl;
                if (locationLower.rfind("http://", 0) == 0 || locationLower.rfind("https://", 0) == 0) {
                    redirectUrl = location;
                } else if (location.rfind("//", 0) == 0) {
                    redirectUrl = "http:" + location;
                } else if (location[0] == '/') {
                    redirectUrl = FormatOrigin(target) + location;
                } else {
                    const size_t slash = requestPath.rfind('/');
                    const std::string dir = slash == std::string::npos ? "/" : requestPath.substr(0, slash + 1);
                    redirectUrl = FormatOrigin(target) + dir + location;
                }
                HttpTarget nextTarget;
                std::string nextPath;
                if (!ParseFullUrl(redirectUrl, nextTarget, nextPath, error)) {
                    return false;
                }
                if (nextTarget.https) {
                    int redirectStatus = 0;
                    std::string redirectError;
                    if (PlatformHttpDownloadToFile(redirectUrl, path, kSocketTimeoutMs, redirectStatus, redirectError)) {
                        status = redirectStatus;
                        if (!HashExistingFile(path, hasher)) {
                            error = "hash read failed";
                            return false;
                        }
                        return true;
                    }
                    if (redirectError != "https not supported") {
                        status = redirectStatus;
                        error = redirectError.empty() ? ("HTTP " + std::to_string(redirectStatus)) : redirectError;
                        return false;
                    }
                } else {
                    target = std::move(nextTarget);
                    requestPath = std::move(nextPath);
                    continue;
                }
            }
            error = "HTTP " + std::to_string(status) + (location.empty() ? std::string() : " (Location: " + location + ")");
            return false;
        }

        // Reject declared length mismatches before streaming the body.
        if (!chunked && contentLength >= 0 && static_cast<uint64_t>(contentLength) != expectedSize) {
            sizeMismatchOut = true;
            error = "size " + std::to_string(contentLength) + " != declared " + std::to_string(expectedSize);
            return false;
        }

        std::FILE* out = std::fopen(path.c_str(), "wb");
        if (!out) {
            error = std::string("open ") + std::strerror(errno);
            return false;
        }
        bool ok = true;
        const auto sink = [&](const uint8_t* data, size_t length) -> bool {
            if (length > expectedSize || hasher.Size() > expectedSize - length) {
                sizeMismatchOut = true;
                error = "size exceeds declared " + std::to_string(expectedSize);
                return false;
            }
            if (std::fwrite(data, 1, length, out) != length) {
                error = "write failed";
                return false;
            }
            hasher.Update(data, length);
            g_transferDone += length;
            t_transferReceived += length;
            return true;
        };
        const auto copyBytes = [&](unsigned long long count) -> bool {
            uint8_t buffer[16384];
            while (count > 0) {
                const size_t want = static_cast<size_t>(std::min<unsigned long long>(count, sizeof(buffer)));
                const ssize_t got = conn.ReadSome(buffer, want, error);
                if (got < 0) return false;
                if (got == 0) {
                    error = "short body";
                    return false;
                }
                if (!sink(buffer, static_cast<size_t>(got))) return false;
                count -= static_cast<unsigned long long>(got);
            }
            return true;
        };

        if (chunked) {
            while (ok) {
                if (!conn.ReadLine(line, error)) {
                    ok = false;
                    break;
                }
                unsigned long long size = 0;
                if (!ParseChunkSizeLine(line, size)) {
                    error = "bad chunk size";
                    ok = false;
                    break;
                }
                if (size == 0) {
                    // Trailers end with an empty line.
                    do {
                        if (!conn.ReadLine(line, error)) {
                            ok = false;
                            break;
                        }
                    } while (!line.empty());
                    break;
                }
                if (!copyBytes(size)) {
                    ok = false;
                    break;
                }
                if (!conn.ReadLine(line, error) || !line.empty()) {
                    if (error.empty()) error = "bad chunk terminator";
                    ok = false;
                    break;
                }
            }
        } else if (contentLength >= 0) {
            ok = copyBytes(static_cast<unsigned long long>(contentLength));
        } else {
            // No length: HTTP/1.0 close-delimited body.
            uint8_t buffer[16384];
            while (ok) {
                const ssize_t got = conn.ReadSome(buffer, sizeof(buffer), error);
                if (got < 0) {
                    ok = false;
                } else if (got == 0) {
                    break;
                } else {
                    ok = sink(buffer, static_cast<size_t>(got));
                }
            }
        }
        if (ok) {
            if (std::fflush(out) != 0 || std::ferror(out) != 0) {
                error = "flush failed";
                ok = false;
            } else if (::fsync(::fileno(out)) != 0 && errno != EINVAL && errno != EROFS) {
                error = "fsync failed";
                ok = false;
            }
        }
        if (std::fclose(out) != 0 && ok) {
            error = "close failed";
            ok = false;
        }
        if (ok && reusable && contentLength >= 0 && conn.FullyConsumed()) {
            pool.host = target.host;
            pool.port = target.port;
            pool.idle = std::move(socket);
        }
        return ok;
    }
    error = "too many redirects";
    return false;
}

bool IsRetryableHttpStatus(int status) {
    return status == 408 || status == 429 || status == 500 || status == 502 || status == 503 || status == 504;
}

bool IsRetryableFailure(int status, const std::string& error) {
    if (GetState().stopping.load(std::memory_order_acquire) || error == "cancelled") return false;
    if (IsRetryableHttpStatus(status)) return true;
    // Never retry local I/O errors or permanent client/protocol errors.
    if (error.rfind("open ", 0) == 0 || error == "write failed" || error == "flush failed" ||
        error == "fsync failed" || error == "close failed" || error == "hash read failed" ||
        error == "too many redirects" || error == "unsupported redirect scheme" ||
        error == "insecure redirect" || error == "bad redirect URL" || error == "https not supported" ||
        error == "https bridge unavailable") {
        return false;
    }
    if (status == 200) {
        return error == "short body" || error == "timeout" || error.rfind("recv: ", 0) == 0 ||
               error == "connection closed inside headers" || error == "bad chunk terminator";
    }
    if (status == 0) {
        return error == "timeout" || error == "short body" || error == "connection closed inside headers" ||
               error.rfind("connect: ", 0) == 0 || error.rfind("resolve: ", 0) == 0 ||
               error.rfind("send: ", 0) == 0 || error.rfind("recv: ", 0) == 0;
    }
    return false;
}

Outcome FetchAndVerifyFromServer(ResourceConnection& pool, const std::string& serverBase, int connectTimeoutMs,
                                 const Request& req, const std::string& finalPath, const std::string& partPath) {
    Outcome out;
    const std::string label = req.resource + "/" + req.file;

    HttpTarget target;
    std::string error;
    if (!ParseBaseUrl(serverBase, target, error)) {
        out.note = label + ": " + error;
        return out;
    }
    const std::string requestPath = target.pathPrefix + "/" + EncodePath(req.resource) + "/" + EncodePath(req.file);

    constexpr int kTransportAttempts = 3;
    constexpr int kMismatchRetries = 1;
    int transportAttempts = 0;
    int mismatchAttempts = 0;

    while (true) {
        FileHasher hasher;
        int status = 0;
        bool sizeMismatch = false;
        error.clear();
        const bool fetched = FetchToFile(pool, target, requestPath, partPath, req.size, connectTimeoutMs,
                                         hasher, status, sizeMismatch, error);
        if (!fetched) {
            std::remove(partPath.c_str());
            if (sizeMismatch) {
                if (mismatchAttempts < kMismatchRetries && !GetState().stopping.load(std::memory_order_acquire)) {
                    ++mismatchAttempts;
                    HTTP_LOGI("HTTP: retrying %s/%s after size mismatch (%s)", req.resource.c_str(), req.file.c_str(),
                              error.c_str());
                    TransferSubtract(g_transferDone, t_transferReceived);
                    t_transferReceived = 0;
                    pool.idle.reset();
                    if (!SleepInterruptible(250)) {
                        out.note = label + ": cancelled";
                        return out;
                    }
                    continue;
                }
                out.kind = Outcome::Kind::Mismatch;
                out.note = label + ": " + error;
                return out;
            }
            ++transportAttempts;
            if (!IsRetryableFailure(status, error) || transportAttempts >= kTransportAttempts) {
                out.note = label + ": " + error;
                return out;  // Kind::Failed
            }
            HTTP_LOGI("HTTP: retrying %s/%s (%s)", req.resource.c_str(), req.file.c_str(), error.c_str());
            TransferSubtract(g_transferDone, t_transferReceived);  // the partial body does not count
            t_transferReceived = 0;
            pool.idle.reset();
            if (!SleepInterruptible(250 * transportAttempts)) {
                out.note = label + ": cancelled";
                return out;
            }
            continue;
        }

        uint8_t digest[16];
        hasher.Md5Digest(digest);
        std::string reason;
        if (hasher.Size() != req.size) {
            reason = "size " + std::to_string(hasher.Size()) + " != declared " + std::to_string(req.size);
        } else if (hasher.Crc() != req.crc) {
            reason = "CRC-32 mismatch";
        } else if (req.hasMd5 && std::memcmp(digest, req.md5, sizeof(digest)) != 0) {
            reason = "MD5 mismatch";
        }
        if (!reason.empty()) {
            std::remove(partPath.c_str());
            if (mismatchAttempts < kMismatchRetries && !GetState().stopping.load(std::memory_order_acquire)) {
                ++mismatchAttempts;
                HTTP_LOGI("HTTP: retrying %s/%s after integrity failure (%s)", req.resource.c_str(), req.file.c_str(),
                          reason.c_str());
                TransferSubtract(g_transferDone, t_transferReceived);
                t_transferReceived = 0;
                pool.idle.reset();
                if (!SleepInterruptible(250)) {
                    out.note = label + ": cancelled";
                    return out;
                }
                continue;
            }
            out.kind = Outcome::Kind::Mismatch;
            out.note = label + ": " + reason;
            return out;
        }
        if (std::rename(partPath.c_str(), finalPath.c_str()) != 0) {
            std::remove(partPath.c_str());
            out.note = label + ": rename failed";
            return out;
        }

        out.kind = Outcome::Kind::Downloaded;
        out.bytes = hasher.Size();
        out.sample.path = finalPath;
        out.sample.size = hasher.Size();
        out.sample.crc = hasher.Crc();
        out.sample.md5Hex = ToHex(digest, sizeof(digest));
        out.sample.packetHadMd5 = req.hasMd5;
        out.sample.packetMd5Hex = req.hasMd5 ? ToHex(req.md5, sizeof(req.md5)) : std::string();
        out.sample.packetCrc = req.crc;
        return out;
    }
}

Outcome ProcessRequest(ResourceConnection& pool, const Request& req) {
    Outcome out;
    const std::string label = req.resource + "/" + req.file;
    const std::string& finalPath = req.cachePath;
    const std::string partPath = finalPath + ".part";

    // Cache: reuse the local copy when it is a regular file whose size, CRC-32 and (if sent) MD5 all match.
    struct stat st{};
    if (::stat(finalPath.c_str(), &st) == 0 && S_ISREG(st.st_mode) && static_cast<uint64_t>(st.st_size) == req.size) {
        FileHasher local;
        if (HashExistingFile(finalPath, local) && local.Size() == req.size) {
            uint8_t digest[16];
            local.Md5Digest(digest);
            if (local.Crc() == req.crc && (!req.hasMd5 || std::memcmp(digest, req.md5, sizeof(digest)) == 0)) {
                out.kind = Outcome::Kind::Cached;
                return out;
            }
        }
    }

    if (!EnsureParentDirectory(finalPath)) {
        out.note = label + ": cannot create cache directory";
        return out;
    }

    const bool hasFallback = !req.fallbackServerBase.empty() && req.fallbackServerBase != req.serverBase;
    const int primaryConnectTimeoutMs = hasFallback ? kExternalConnectTimeoutMs : kInternalConnectTimeoutMs;
    out = FetchAndVerifyFromServer(pool, req.serverBase, primaryConnectTimeoutMs, req, finalPath, partPath);
    if (out.kind == Outcome::Kind::Downloaded || !hasFallback || GetState().stopping.load(std::memory_order_acquire)) {
        return out;
    }

    // Desktop CResourceFileDownloadManager::DownloadFinished: fall back from external CDN
    // to the internal game-server HTTP port on either transfer failure or checksum mismatch.
    HTTP_LOGI("HTTP: external CDN failed for %s (%s); falling back to internal server", label.c_str(),
              out.note.c_str());
    TransferSubtract(g_transferDone, t_transferReceived);
    t_transferReceived = 0;
    pool.idle.reset();
    return FetchAndVerifyFromServer(pool, req.fallbackServerBase, kInternalConnectTimeoutMs, req, finalPath, partPath);
}

void ApplyOutcome(Stats& stats, Outcome& outcome, const Request& req) {
    if (outcome.kind == Outcome::Kind::Cached) {
        TransferSubtract(g_transferTotal, req.size);
    } else if (outcome.kind != Outcome::Kind::Downloaded) {
        TransferSubtract(g_transferTotal, req.size);
        TransferSubtract(g_transferDone, t_transferReceived);
    }
    t_transferReceived = 0;
    switch (outcome.kind) {
        case Outcome::Kind::Cached:
            ++stats.cached;
            HTTP_LOGI("HTTP: cached %s/%s", req.resource.c_str(), req.file.c_str());
            break;
        case Outcome::Kind::Downloaded:
            ++stats.downloaded;
            stats.bytes += outcome.bytes;
            if (req.hasMd5) ++stats.md5Verified;
            else ++stats.crcVerified;
            if (stats.samples.size() < kMaxSamples) stats.samples.push_back(outcome.sample);
            HTTP_LOGI("HTTP: verified %s/%s %llu bytes crc=%08x md5=%s", req.resource.c_str(), req.file.c_str(),
                      static_cast<unsigned long long>(outcome.bytes), outcome.sample.crc, outcome.sample.md5Hex.c_str());
            break;
        case Outcome::Kind::Mismatch:
            ++stats.mismatches;
            HTTP_LOGI("HTTP: discarded %s", outcome.note.c_str());
            if (stats.failures.size() < kMaxFailureNotes) stats.failures.push_back(outcome.note);
            break;
        case Outcome::Kind::Failed:
            ++stats.failed;
            HTTP_LOGI("HTTP: failed %s", outcome.note.c_str());
            if (stats.failures.size() < kMaxFailureNotes) stats.failures.push_back(outcome.note);
            break;
    }
}

void WorkerLoop() {
    ResourceConnection pool;
    State& state = GetState();
    while (true) {
        Request req;
        {
            std::unique_lock<std::mutex> lock(state.mutex);
            auto next = state.queue.end();
            state.wake.wait(lock, [&] {
                if (state.stopping) return true;
                next = std::find_if(state.queue.begin(), state.queue.end(), [&](const Request& item) {
                    return !state.activePaths.contains(item.cachePath);
                });
                return next != state.queue.end();
            });
            if (state.stopping) return;
            req = std::move(*next);
            state.queue.erase(next);
            // The checked file and its .part path belong to one request at a
            // time. A later generation for the same path runs after this one.
            state.activePaths.insert(req.cachePath);
            ++state.active;
        }

        Outcome outcome = ProcessRequest(pool, req);

        std::lock_guard<std::mutex> lock(state.mutex);
        ApplyOutcome(state.stats, outcome, req);
        const bool ok = outcome.kind == Outcome::Kind::Cached || outcome.kind == Outcome::Kind::Downloaded;
        state.completions.push_back({req.resource, req.file, req.generation, ok, ok ? std::string() : outcome.note});
        state.activePaths.erase(req.cachePath);
        if (auto latest = state.latestQueued.find(req.cachePath);
            latest != state.latestQueued.end() && latest->second == req.generation)
            state.latestQueued.erase(latest);
        --state.active;
        state.wake.notify_all();
        if (state.queue.empty() && state.active == 0) state.idle.notify_all();
    }
}

} // namespace

void SetResourceCacheRoot(const std::string& root) {
    State& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.cacheRoot = TrimTrailingSlashes(root);
    state.rootWarned = false;
}

std::string GetResourceCacheRoot() {
    State& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.cacheRoot;
}

void NoteTransferProgress(uint64_t deltaBytes) {
    g_transferDone += deltaBytes;
    t_transferReceived += deltaBytes;
}

bool IsStopRequested() {
    return GetState().stopping.load(std::memory_order_acquire);
}

__attribute__((weak)) bool PlatformHttpDownloadToFile(
    const std::string& /*url*/,
    const std::string& /*partPath*/,
    int /*timeoutMs*/,
    int& statusOut,
    std::string& errorOut) {
    statusOut = 0;
    errorOut = "https not supported";
    return false;
}

void SetServerBase(const std::string& baseUrl) {
    State& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.serverBase = TrimTrailingSlashes(baseUrl);
    state.fallbackServerBase.clear();
    state.baseWarned = false;
}

void SetFallbackServerBase(const std::string& baseUrl) {
    State& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.fallbackServerBase = TrimTrailingSlashes(baseUrl);
}

namespace {

std::string FormatHostForUrl(const std::string& host) {
    if (host.find(':') != std::string::npos && !host.empty() && host.front() != '[') {
        return "[" + host + "]";
    }
    return host;
}

} // namespace

std::string BuildServerBase(const NeonJoinInfo& info, const std::string& host) {
    if (info.httpDownloadType == 1 && info.httpPort != 0 && !host.empty()) {
        return "http://" + FormatHostForUrl(host) + ":" + std::to_string(info.httpPort);
    }
    if (info.httpDownloadType == 2 && !info.httpUrl.empty()) return TrimTrailingSlashes(info.httpUrl);
    return std::string();
}

std::string BuildFallbackServerBase(const NeonJoinInfo& info, const std::string& host) {
    if (info.httpDownloadType == 2 && info.httpPort != 0 && !host.empty()) {
        return "http://" + FormatHostForUrl(host) + ":" + std::to_string(info.httpPort);
    }
    return std::string();
}

EnqueueResult Enqueue(const std::string& resourceName, const ResourceFile& file, uint32_t generation) {
    State& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.stopping) return EnqueueResult::Stopped;
    if (state.cacheRoot.empty()) {
        if (!state.rootWarned) {
            HTTP_LOGI("HTTP: cache root not set, client files are not downloaded");
            state.rootWarned = true;
        }
        return EnqueueResult::Disabled;
    }
    if (state.serverBase.empty()) {
        if (!state.baseWarned) {
            HTTP_LOGI("HTTP: no HTTP download service in the join packet, client files are not downloaded");
            state.baseWarned = true;
        }
        return EnqueueResult::Disabled;
    }
    if (!IsSafeRelativeSegmentPath(resourceName, false) || !IsSafeRelativeSegmentPath(file.name, true)) {
        HTTP_LOGI("HTTP: rejected unsafe cache path %s/%s", resourceName.c_str(), file.name.c_str());
        ++state.stats.failed;
        state.completions.push_back({resourceName, file.name, generation, false,
                                     resourceName + "/" + file.name + ": unsafe path"});
        return EnqueueResult::Queued;
    }
    const std::string cachePath = state.cacheRoot + "/" + resourceName + "/" + file.name;
    auto [latest, inserted] = state.latestQueued.try_emplace(cachePath, generation);
    if (!inserted && latest->second == generation) {
        ++state.stats.skippedDuplicate;
        return EnqueueResult::Duplicate;
    }
    latest->second = generation;

    Request req;
    req.cachePath = cachePath;
    req.serverBase = state.serverBase;
    req.fallbackServerBase = state.fallbackServerBase;
    req.resource = resourceName;
    req.file = file.name;
    req.generation = generation;
    req.size = file.size;
    req.crc = file.crc;
    req.hasMd5 = file.hasMd5;
    std::memcpy(req.md5, file.md5, sizeof(req.md5));
    state.queue.push_back(std::move(req));
    ++state.stats.queued;
    g_transferTotal += file.size;

    if (state.workers.empty()) {
        for (int i = 0; i < kWorkerCount; ++i) state.workers.emplace_back(WorkerLoop);
    }
    state.wake.notify_one();
    return EnqueueResult::Queued;
}

std::vector<Completion> TakeCompletions() {
    State& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    std::vector<Completion> out;
    out.swap(state.completions);
    return out;
}

std::string CachedFilePath(const std::string& resourceName, const std::string& fileName) {
    State& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.cacheRoot.empty()) return std::string();
    return state.cacheRoot + "/" + resourceName + "/" + fileName;
}

bool WaitIdle(int timeoutMs) {
    State& state = GetState();
    std::unique_lock<std::mutex> lock(state.mutex);
    return state.idle.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                               [&] { return state.queue.empty() && state.active == 0; });
}

Transfer GetTransfer() {
    State& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.queue.empty() && state.active == 0) {
        // Desktop CTransferBox::Hide resets the total when the downloads end.
        g_transferTotal = 0;
        g_transferDone = 0;
        return Transfer{};
    }
    const uint64_t total = g_transferTotal.load();
    const uint64_t done = g_transferDone.load();
    if (total == 0 || (done >= total && state.queue.empty())) {
        g_transferTotal = 0;
        g_transferDone = 0;
        return Transfer{};
    }
    Transfer out;
    out.active = true;
    out.total = total;
    out.done = std::min(done, out.total);
    return out;
}

Stats GetStats() {
    State& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.stats;
}

void Shutdown() {
    GetState().StopAndJoin();
}

} // namespace WorldRPG::Net::HttpDownloader
