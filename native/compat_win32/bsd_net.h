#pragma once
// windows: the bsd socket calls the co-op files make (coop_net.cpp, vr_coop.cpp), over winsock. Winsock wants
// char* buffers, int lengths, a DWORD of milliseconds for timeouts and WSAGetLastError for would-blocks, so these
// overloads take the posix shapes and set errno as posix would
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>

using ssize_t = long long;

// winsock is started once, before any socket is opened
inline const bool kWinsockStarted = [] {
    WSADATA d;
    return WSAStartup(MAKEWORD(2, 2), &d) == 0;
}();

inline void SetErrnoFromWsa() {
    int e = WSAGetLastError();
    errno = e == WSAEWOULDBLOCK ? EWOULDBLOCK : e == WSAEINPROGRESS ? EINPROGRESS : e == WSAETIMEDOUT ? ETIMEDOUT : EIO;
}

inline int CloseSocket(int s) { return closesocket(SOCKET(s)); }

#define F_GETFL 3
#define F_SETFL 4
#define O_NONBLOCK 0x4000
// only the non-blocking flag, set or cleared (winsock cannot read it back: F_GETFL answers 0)
inline int fcntl(int s, int cmd, int flags = 0) {
    if (cmd != F_SETFL) return 0;
    u_long on = (flags & O_NONBLOCK) ? 1 : 0;
    return ioctlsocket(SOCKET(s), FIONBIO, &on) == 0 ? 0 : -1;
}

template <class T>
int setsockopt(int s, int level, int name, const T* value, size_t size) {
    if constexpr (std::is_same_v<T, timeval>) {  // posix's timeval, winsock's milliseconds
        DWORD ms = DWORD(value->tv_sec * 1000 + value->tv_usec / 1000);
        return ::setsockopt(SOCKET(s), level, name, reinterpret_cast<const char*>(&ms), int(sizeof ms));
    } else {
        return ::setsockopt(SOCKET(s), level, name, (const char*)(const void*)value, int(size));
    }
}

template <class P>
ssize_t recvfrom(int s, P* p, size_t n, int flags, sockaddr* from, socklen_t* len) {
    int r = ::recvfrom(SOCKET(s), (char*)(void*)p, int(n), flags, from, len);
    if (r < 0) SetErrnoFromWsa();
    return r;
}

template <class P>
ssize_t sendto(int s, const P* p, size_t n, int flags, const sockaddr* to, size_t len) {
    int r = ::sendto(SOCKET(s), (const char*)(const void*)p, int(n), flags, to, int(len));
    if (r < 0) SetErrnoFromWsa();
    return r;
}

template <class P>
ssize_t recv(int s, P* p, size_t n, int flags) {
    int r = ::recv(SOCKET(s), (char*)(void*)p, int(n), flags);
    if (r < 0) SetErrnoFromWsa();
    return r;
}

template <class P>
ssize_t send(int s, const P* p, size_t n, int flags) {
    int r = ::send(SOCKET(s), (const char*)(const void*)p, int(n), flags);
    if (r < 0) SetErrnoFromWsa();
    return r;
}

// getifaddrs over the adapter list: the ipv4 addresses of the adapters that are up
#define IFF_LOOPBACK 0x8
#ifndef IFF_BROADCAST
#define IFF_BROADCAST 0x2
#endif
// ifa_name is "<friendly name> | <description>" (utf-8): the adapter's GUID says nothing of what it is
struct ifaddrs {
    ifaddrs* ifa_next;
    char* ifa_name;
    unsigned int ifa_flags;
    sockaddr* ifa_addr;
    sockaddr* ifa_netmask;
    sockaddr* ifa_broadaddr;
    sockaddr_in addr_storage;
    sockaddr_in mask_storage;
    sockaddr_in broad_storage;
};

inline std::string WideToUtf8(const wchar_t* w) {
    if (!w || !*w) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    s.resize(size_t(n - 1));
    return s;
}

inline void freeifaddrs(ifaddrs* list) {
    while (list) {
        ifaddrs* next = list->ifa_next;
        std::free(list->ifa_name);
        delete list;
        list = next;
    }
}

inline int getifaddrs(ifaddrs** out) {
    *out = nullptr;
    ULONG size = 16 * 1024;
    for (int tries = 0; tries < 3; tries++) {
        auto* adapters = static_cast<IP_ADAPTER_ADDRESSES*>(std::malloc(size));
        if (!adapters) return -1;
        ULONG r = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                       nullptr, adapters, &size);
        if (r == ERROR_BUFFER_OVERFLOW) {
            std::free(adapters);
            continue;
        }
        if (r != NO_ERROR) {
            std::free(adapters);
            return -1;
        }
        ifaddrs** tail = out;
        for (auto* a = adapters; a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp) continue;
            for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
                if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
                auto* i = new ifaddrs{};
                std::memcpy(&i->addr_storage, u->Address.lpSockaddr, sizeof i->addr_storage);
                i->ifa_addr = reinterpret_cast<sockaddr*>(&i->addr_storage);
                std::string label = WideToUtf8(a->FriendlyName) + " | " + WideToUtf8(a->Description);
                i->ifa_name = _strdup(label.c_str());
                i->ifa_flags = a->IfType == IF_TYPE_SOFTWARE_LOOPBACK ? IFF_LOOPBACK : IFF_BROADCAST;
                // the mask from the prefix length, the directed broadcast from both
                unsigned prefix = u->OnLinkPrefixLength > 32 ? 32 : u->OnLinkPrefixLength;
                uint32_t mask = prefix ? htonl(0xFFFFFFFFu << (32 - prefix)) : 0;
                i->mask_storage.sin_family = AF_INET;
                i->mask_storage.sin_addr.s_addr = mask;
                i->ifa_netmask = reinterpret_cast<sockaddr*>(&i->mask_storage);
                i->broad_storage.sin_family = AF_INET;
                i->broad_storage.sin_addr.s_addr = i->addr_storage.sin_addr.s_addr | ~mask;
                i->ifa_broadaddr = reinterpret_cast<sockaddr*>(&i->broad_storage);
                *tail = i;
                tail = &i->ifa_next;
            }
        }
        std::free(adapters);
        return 0;
    }
    return -1;
}
