// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/tests/FakeBridge.cpp — the stand-in nexus-bridge for the supervisor tests (story 7.4,
// ported off the 7.1 framework in 7-10). Listens on the port BRIDGE_LISTEN names (127.0.0.1), prints "READY <port>",
// answers /api/health with the bridge's health JSON, exits 0 on /die, 404 otherwise.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <winsock2.h>
 #include <ws2tcpip.h>
 #pragma comment(lib, "Ws2_32.lib")
 using socket_t = SOCKET;
 static const socket_t kInvalid = INVALID_SOCKET;
 static void closeSock (socket_t s) { closesocket (s); }
#else
 #include <arpa/inet.h>
 #include <netinet/in.h>
 #include <sys/socket.h>
 #include <unistd.h>
 using socket_t = int;
 static const socket_t kInvalid = -1;
 static void closeSock (socket_t s) { ::close (s); }
#endif

namespace
{
int parseListenPort()
{
    const char* env = std::getenv ("BRIDGE_LISTEN");
    std::string listen = env ? env : "127.0.0.1:8088";
    const auto colon = listen.rfind (':');
    return std::atoi (colon != std::string::npos ? listen.c_str() + colon + 1 : listen.c_str());
}

void writeResponse (socket_t c, int status, const char* body)
{
    const std::string text = "HTTP/1.0 " + std::to_string (status) + (status == 200 ? " OK" : " Not Found")
        + "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
        + std::to_string (std::strlen (body)) + "\r\n\r\n" + body;
   #ifdef _WIN32
    send (c, text.c_str(), (int) text.size(), 0);
   #else
    send (c, text.c_str(), text.size(), 0);
   #endif
}
}

int main()
{
   #ifdef _WIN32
    WSADATA w; WSAStartup (MAKEWORD (2, 2), &w);
   #endif
    const int port = parseListenPort();
    socket_t listener = ::socket (AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons ((unsigned short) port);
    addr.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
   #ifndef _WIN32
    int yes = 1; setsockopt (listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
   #endif
    if (port <= 0 || listener == kInvalid || bind (listener, (sockaddr*) &addr, sizeof addr) != 0 || listen (listener, 4) != 0)
    {
        std::fprintf (stderr, "fake_bridge: failed to listen on 127.0.0.1:%d\n", port);
        return 2;
    }
    std::printf ("READY %d\n", port);
    std::fflush (stdout);

    for (;;)
    {
        socket_t c = accept (listener, nullptr, nullptr);
        if (c == kInvalid) continue;
        std::string request;
        char buf[1024];
        for (;;)
        {
           #ifdef _WIN32
            const int n = recv (c, buf, (int) sizeof buf, 0);
           #else
            const auto n = recv (c, buf, sizeof buf, 0);
           #endif
            if (n <= 0) break;
            request.append (buf, (size_t) n);
            if (request.find ("\r\n\r\n") != std::string::npos || request.size() > 4096) break;
        }
        if (request.rfind ("GET /api/health ", 0) == 0)
            writeResponse (c, 200, "{\"bridge\":true,\"engine_audio\":true}");
        else if (request.rfind ("GET /die ", 0) == 0)
        {
            writeResponse (c, 200, "{\"ok\":true}");
            closeSock (c);
            return 0;
        }
        else
            writeResponse (c, 404, "{\"error\":\"not found\"}");
        closeSock (c);
    }
}
