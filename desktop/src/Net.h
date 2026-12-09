// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/Net.h — the thin socket layer the supervisor and the launcher need: a bind probe, a
// raw HTTP/1.0 request to loopback, and the host's interface addresses. BSD sockets / Winsock,
// modelled on native-preamp/ControlServer.h's nxsock shim. No OS header leaks out of this file.

#include <cstdint>
#include <string>
#include <vector>

namespace nxdesk::net {

void ensureInit();   // WSAStartup once on Windows; no-op elsewhere

// Bind a listening socket on host:port and close it. port 0 asks the OS for an ephemeral port.
// Returns the port that was bound, 0 on failure. SO_REUSEADDR is set on POSIX only (story 7-10 D6:
// on Windows it would let the probe "bind" an occupied port; SO_EXCLUSIVEADDRUSE is used there).
int probeListen(const std::string& host, int port);

// Send `request` (a complete HTTP/1.0 request text) to 127.0.0.1:port, read until the peer closes
// or `timeoutMs` elapses. Returns the HTTP status code (0 = could not connect / no status line);
// the whole response text (headers + body) in *response when given.
int httpRequest(int port, const std::string& request, int timeoutMs, std::string* response = nullptr);

std::string httpGetRequest(const char* path);
std::string httpPostJsonRequest(const char* path, const std::string& jsonBody);
std::string jsonEscape(const std::string& s);

struct Addr
{
    bool    isV6 = false;
    uint8_t v4[4] {};
};
std::vector<Addr> localAddresses();   // getifaddrs / GetAdaptersAddresses, unicast only
std::string       toString(const Addr& a);

} // namespace nxdesk::net
