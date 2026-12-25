#include <algorithm>
#include <cstddef>
#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/tcp.h>
#include <unistd.h>
#endif
#include <string>
#include <vector>
#include <utility>
#include <cstdint>

namespace qb::net {
#ifdef _WIN32
using Handle = SOCKET;
using Length = int;
constexpr Handle invalid = INVALID_SOCKET;
constexpr int sendFlags = 0;
inline bool blocked() {
    int code = WSAGetLastError();
    return code == WSAEWOULDBLOCK || code == WSAEINPROGRESS || code == WSAEALREADY;
}
#else
using Handle = int;
using Length = socklen_t;
constexpr Handle invalid = -1;
constexpr int sendFlags = MSG_NOSIGNAL;
inline bool blocked() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS; }
#endif

class Socket {
public:
    Socket() = default;
    explicit Socket(Handle h) : h_(h) {}
    ~Socket() { reset(); }
    Socket(Socket&& other) noexcept : h_(std::exchange(other.h_, invalid)) {}
    Socket& operator=(Socket&& other) noexcept {
        if (this != &other) { reset(); h_ = std::exchange(other.h_, invalid); }
        return *this;
    }
    void reset() {
        if (!*this) return;
#ifdef _WIN32
        closesocket(h_);
#else
        close(h_);
#endif
        h_ = invalid;
    }
    explicit operator bool() const { return h_ != invalid; }
    Handle get() const { return h_; }

private:
    Handle h_{invalid};
};

inline bool option(Handle socket, int level, int name, int value) {
    return setsockopt(socket, level, name, reinterpret_cast<const char*>(&value), sizeof(value)) == 0;
}

inline bool nonblocking(Handle socket) {
#ifdef _WIN32
    u_long mode = 1;
    return ioctlsocket(socket, FIONBIO, &mode) == 0;
#else
    return fcntl(socket, F_SETFL, O_NONBLOCK) == 0;
#endif
}

inline sockaddr_in endpoint(uint32_t address, uint16_t port) {
    sockaddr_in result{};
    result.sin_family = AF_INET;
    result.sin_addr.s_addr = address;
    result.sin_port = htons(port);
    return result;
}

inline bool bind(Socket& socket, uint16_t port) {
    auto address = endpoint(INADDR_ANY, port);
    return ::bind(socket.get(), reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
}

inline Socket open(int type, bool broadcast = false) {
    Socket socket(::socket(AF_INET, type, 0));
    if (!socket || !nonblocking(socket.get())) return {};
    if (type == SOCK_STREAM) option(socket.get(), IPPROTO_TCP, TCP_NODELAY, 1);
    if (broadcast) option(socket.get(), SOL_SOCKET, SO_BROADCAST, 1);
    return socket;
}

inline std::string addressText(uint32_t address) {
    in_addr value{};
    value.s_addr = address;
    char text[INET_ADDRSTRLEN]{};
    return inet_ntop(AF_INET, &value, text, sizeof(text)) ? text : "";
}

struct Interface { uint32_t address{}, broadcast{}; };
inline std::vector<Interface> interfaces() {
    std::vector<Interface> list;
#ifdef _WIN32
    ULONG size = 0;
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    GetAdaptersAddresses(AF_INET, flags, nullptr, nullptr, &size);
    if (!size) return list;
    std::vector<std::max_align_t> storage((size + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto* all = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
    if (GetAdaptersAddresses(AF_INET, flags, nullptr, all, &size) != NO_ERROR) return list;
    for (auto* adapter = all; adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* addr = adapter->FirstUnicastAddress; addr; addr = addr->Next) {
            if (addr->Address.lpSockaddr->sa_family != AF_INET) continue;
            uint32_t ip = reinterpret_cast<sockaddr_in*>(addr->Address.lpSockaddr)->sin_addr.s_addr;
            unsigned prefix = addr->OnLinkPrefixLength;
            uint32_t mask = prefix == 0 ? 0u : (0xffffffffu << (32u - std::min(32u, prefix)));
            list.push_back({ip, htonl(ntohl(ip) | ~mask)});
        }
    }
#else
    ifaddrs* all{};
    if (getifaddrs(&all) != 0) return list;
    for (auto* item = all; item; item = item->ifa_next) {
        if (!item->ifa_addr || item->ifa_addr->sa_family != AF_INET ||
            !(item->ifa_flags & IFF_UP) || (item->ifa_flags & IFF_LOOPBACK)) continue;
        auto ip = reinterpret_cast<sockaddr_in*>(item->ifa_addr)->sin_addr.s_addr;
        auto broadcast = item->ifa_broadaddr && (item->ifa_flags & IFF_BROADCAST)
            ? reinterpret_cast<sockaddr_in*>(item->ifa_broadaddr)->sin_addr.s_addr : INADDR_BROADCAST;
        list.push_back({ip, broadcast});
    }
    freeifaddrs(all);
#endif
    return list;
}
}
