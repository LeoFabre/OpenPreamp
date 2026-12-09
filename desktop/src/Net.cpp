// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/Net.cpp — see Net.h.
#include "Net.h"

#include <chrono>
#include <cstring>
#include <mutex>

#ifdef _WIN32
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <winsock2.h>
 #include <ws2tcpip.h>
 #include <iphlpapi.h>
 #include <windows.h>
 #pragma comment(lib, "Ws2_32.lib")
 #pragma comment(lib, "Iphlpapi.lib")
 using socket_t = SOCKET;
 static constexpr socket_t kInvalid = INVALID_SOCKET;
 static void closeSock(socket_t s) { ::closesocket(s); }
#else
 #include <arpa/inet.h>
 #include <errno.h>
 #include <fcntl.h>
 #include <ifaddrs.h>
 #include <netinet/in.h>
 #include <sys/select.h>
 #include <sys/socket.h>
 #include <sys/types.h>
 #include <unistd.h>
 using socket_t = int;
 static constexpr socket_t kInvalid = -1;
 static void closeSock(socket_t s) { ::close(s); }
 #ifdef MSG_NOSIGNAL
  #define MSG_NOSIGNAL_OR_ZERO MSG_NOSIGNAL
 #else
  #define MSG_NOSIGNAL_OR_ZERO 0
 #endif
#endif

namespace nxdesk::net {

void ensureInit()
{
   #ifdef _WIN32
    // Reached from the UI, supervisor and password threads: a plain static bool was a data race
    // (benign double WSAStartup, still a race — review 2026-10-28).
    static std::once_flag once;
    std::call_once(once, [] { WSADATA w; WSAStartup(MAKEWORD(2, 2), &w); });
   #endif
}

int probeListen(const std::string& host, int port)
{
    ensureInit();
    socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == kInvalid) return 0;
    int yes = 1;
   #ifdef _WIN32
    ::setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&yes), sizeof yes);
   #else
    ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
   #endif
    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port   = htons((uint16_t) port);
    if (::inet_pton(AF_INET, host.empty() ? "127.0.0.1" : host.c_str(), &addr.sin_addr) != 1)
    {
        closeSock(s);
        return 0;
    }
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 || ::listen(s, 1) != 0)
    {
        closeSock(s);
        return 0;
    }
    sockaddr_in bound {};
   #ifdef _WIN32
    int len = sizeof bound;
   #else
    socklen_t len = sizeof bound;
   #endif
    int result = port;
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&bound), &len) == 0)
        result = (int) ntohs(bound.sin_port);
    closeSock(s);
    return result;
}

namespace {

bool setNonBlocking(socket_t s, bool nb)
{
   #ifdef _WIN32
    u_long mode = nb ? 1 : 0;
    return ::ioctlsocket(s, FIONBIO, &mode) == 0;
   #else
    const int fl = ::fcntl(s, F_GETFL, 0);
    if (fl < 0) return false;
    return ::fcntl(s, F_SETFL, nb ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK)) == 0;
   #endif
}

socket_t connectLoopback(int port, int timeoutMs)
{
    ensureInit();
    socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == kInvalid) return kInvalid;
   #ifdef SO_NOSIGPIPE
    { int one = 1; ::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one); }
   #endif
    setNonBlocking(s, true);
    sockaddr_in addr {};
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons((uint16_t) port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const int rc = ::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
    bool connected = (rc == 0);
    if (!connected)
    {
       #ifdef _WIN32
        const bool inProgress = (WSAGetLastError() == WSAEWOULDBLOCK);
       #else
        const bool inProgress = (errno == EINPROGRESS);
       #endif
        if (!inProgress) { closeSock(s); return kInvalid; }
        fd_set wr; FD_ZERO(&wr); FD_SET(s, &wr);
        timeval tv; tv.tv_sec = timeoutMs / 1000; tv.tv_usec = (timeoutMs % 1000) * 1000;
        if (::select((int) s + 1, nullptr, &wr, nullptr, &tv) <= 0) { closeSock(s); return kInvalid; }
        int err = 0;
       #ifdef _WIN32
        int elen = sizeof err;
        ::getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &elen);
       #else
        socklen_t elen = sizeof err;
        ::getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &elen);
       #endif
        if (err != 0) { closeSock(s); return kInvalid; }
    }
    setNonBlocking(s, false);
    return s;
}

} // namespace

int httpRequest(int port, const std::string& request, int timeoutMs, std::string* response)
{
    if (port <= 0) return 0;
    socket_t s = connectLoopback(port, timeoutMs);
    if (s == kInvalid) return 0;

    size_t sent = 0;
    while (sent < request.size())
    {
       #ifdef _WIN32
        const int n = ::send(s, request.data() + sent, (int) (request.size() - sent), 0);
       #else
        const auto n = ::send(s, request.data() + sent, request.size() - sent, MSG_NOSIGNAL_OR_ZERO);
       #endif
        if (n <= 0) { closeSock(s); return 0; }
        sent += (size_t) n;
    }

    std::string resp;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    char buf[2048];
    for (;;)
    {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (left <= 0) break;
        fd_set rd; FD_ZERO(&rd); FD_SET(s, &rd);
        timeval tv; tv.tv_sec = (decltype (tv.tv_sec)) (left / 1000); tv.tv_usec = (decltype (tv.tv_usec)) ((left % 1000) * 1000);
        const int ready = ::select((int) s + 1, &rd, nullptr, nullptr, &tv);
        if (ready <= 0) break;
       #ifdef _WIN32
        const int n = ::recv(s, buf, (int) sizeof buf, 0);
       #else
        const auto n = ::recv(s, buf, sizeof buf, 0);
       #endif
        if (n <= 0) break;   // peer closed (Connection: close) or error
        resp.append(buf, (size_t) n);
        if (resp.size() > 65536) break;
    }
    closeSock(s);

    int status = 0;
    if (resp.rfind("HTTP/1.", 0) == 0)
    {
        const size_t sp = resp.find(' ');
        if (sp != std::string::npos) status = std::atoi(resp.c_str() + sp + 1);
    }
    if (response) *response = std::move(resp);
    return status;
}

std::string httpGetRequest(const char* path)
{
    return std::string("GET ") + path + " HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
}

std::string httpPostJsonRequest(const char* path, const std::string& body)
{
    return std::string("POST ") + path + " HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\n"
         + "Content-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
}

std::string jsonEscape(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s)
    {
        switch (c)
        {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20)
                {
                    char hex[8];
                    std::snprintf(hex, sizeof hex, "\\u%04x", (unsigned) c);
                    out += hex;
                }
                else out += (char) c;
        }
    }
    return out;
}

std::vector<Addr> localAddresses()
{
    std::vector<Addr> out;
   #ifdef _WIN32
    ensureInit();
    ULONG size = 16 * 1024;
    std::vector<unsigned char> buf(size);
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG rc = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &size);
    if (rc == ERROR_BUFFER_OVERFLOW)
    {
        buf.resize(size);
        rc = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &size);
    }
    if (rc != NO_ERROR) return out;
    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()); a; a = a->Next)
    {
        if (a->OperStatus != IfOperStatusUp) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next)
        {
            Addr ad;
            if (u->Address.lpSockaddr->sa_family == AF_INET)
            {
                const auto* in = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr);
                std::memcpy(ad.v4, &in->sin_addr, 4);
            }
            else ad.isV6 = true;
            out.push_back(ad);
        }
    }
   #else
    ifaddrs* list = nullptr;
    if (::getifaddrs(&list) != 0) return out;
    for (auto* i = list; i; i = i->ifa_next)
    {
        if (i->ifa_addr == nullptr) continue;
        Addr ad;
        if (i->ifa_addr->sa_family == AF_INET)
        {
            const auto* in = reinterpret_cast<sockaddr_in*>(i->ifa_addr);
            std::memcpy(ad.v4, &in->sin_addr, 4);
        }
        else if (i->ifa_addr->sa_family == AF_INET6) ad.isV6 = true;
        else continue;
        out.push_back(ad);
    }
    ::freeifaddrs(list);
   #endif
    return out;
}

std::string toString(const Addr& a)
{
    if (a.isV6) return "(ipv6)";
    return std::to_string(a.v4[0]) + "." + std::to_string(a.v4[1]) + "." + std::to_string(a.v4[2]) + "." + std::to_string(a.v4[3]);
}

} // namespace nxdesk::net
