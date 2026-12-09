// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/tests/BridgeOrphanHost.cpp — a crashable host for the orphan-cleanup test: starts a
// supervisor on the fake bridge, reports the healthy port (stdout + optional file), then sleeps
// forever until the test kills it. Whether the bridge dies with it is what the test checks.
#include "BridgeSupervisor.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>

int main (int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf (stderr, "usage: bridge_orphan_host <fake_bridge> <preferred_port> [port_file]\n");
        return 2;
    }
    BridgeSupervisor::Config cfg;
    cfg.bridgeBinary  = std::filesystem::path (argv[1]);
    cfg.preferredPort = std::atoi (argv[2]);
    cfg.metersName    = "/op-orphan-test";
    const std::filesystem::path portFile = argc >= 4 ? std::filesystem::path (argv[3]) : std::filesystem::path();

    BridgeSupervisor supervisor;
    supervisor.start (std::move (cfg));

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (6);
    while (std::chrono::steady_clock::now() < deadline)
    {
        const int port = supervisor.port();
        if (port > 0 && BridgeSupervisor::probeHealth (port, 200))
        {
            if (! portFile.empty()) { std::ofstream (portFile) << port; }
            std::printf ("PORT %d\n", port);
            std::fflush (stdout);
            for (;;) std::this_thread::sleep_for (std::chrono::seconds (1));
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
    }
    std::fprintf (stderr, "bridge_orphan_host: bridge did not become healthy\n");
    return 1;
}
