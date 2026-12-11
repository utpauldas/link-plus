// Link+ - linkprobe: one Ableton Link peer, for finding Link problems.
// Copyright (C) 2026 Samz Paul. Licensed under the GNU GPL version 3.
// Uses Ableton Link (GPLv2 or later): https://github.com/Ableton/link
//
//   linkprobe [--seconds 30] [--tempo 0] [--set 0] [--name probe]
//
// --set changes the session's tempo once it has joined (as any peer may).
//
// Build note: with MinGW, asio must be told it has threads (ASIO_HAS_THREADS=1),
// otherwise it uses no-op threads and Link never runs.
//
// Joins the Link session and prints, once a second, how many peers it sees
// and the session's tempo. With --tempo it sets that tempo once at the start.
#include <ableton/Link.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

// --selftest: the steps Link takes to open its discovery socket, one by one,
// on every interface Link would use, printing which step fails.
static int SelfTest() {
    using namespace ableton;
    const auto addrs = platforms::windows::ScanIpIfAddrs{}();
    std::printf("interfaces Link sees: %zu\n", addrs.size());
    ::asio::io_context io;
    for (const auto& a : addrs) {
        std::printf("-- %s\n", a.to_string().c_str());
        ::asio::error_code ec;
        ::asio::ip::udp::socket s(io);
        s.open(a.is_v4() ? ::asio::ip::udp::v4() : ::asio::ip::udp::v6(), ec);
        std::printf("   open: %s\n", ec.message().c_str());
        s.set_option(::asio::ip::udp::socket::reuse_address(true), ec);
        std::printf("   reuse_address: %s\n", ec.message().c_str());
        s.set_option(::asio::socket_base::broadcast(true), ec);
        std::printf("   broadcast: %s\n", ec.message().c_str());
        s.set_option(::asio::ip::multicast::enable_loopback(false), ec);
        std::printf("   enable_loopback: %s\n", ec.message().c_str());
        if (a.is_v4()) {
            s.set_option(::asio::ip::multicast::outbound_interface(a.to_v4()), ec);
            std::printf("   outbound_interface: %s\n", ec.message().c_str());
            s.bind({::asio::ip::address_v4::any(), 20808}, ec);
            std::printf("   bind 0.0.0.0:20808: %s\n", ec.message().c_str());
            s.set_option(::asio::ip::multicast::join_group(::asio::ip::make_address_v4("224.76.78.75"), a.to_v4()), ec);
            std::printf("   join_group: %s\n", ec.message().c_str());
        } else {
            const auto scope = a.to_v6().scope_id();
            s.set_option(::asio::ip::multicast::outbound_interface(static_cast<unsigned>(scope)), ec);
            std::printf("   outbound_interface: %s\n", ec.message().c_str());
            s.bind({::asio::ip::address_v6::any(), 20808}, ec);
            std::printf("   bind [::]:20808: %s\n", ec.message().c_str());
        }
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--selftest")) return SelfTest();
    int seconds = 30;
    double tempo = 0.0, setTempo = 0.0;
    std::string name = "probe";
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!std::strcmp(argv[i], "--seconds")) seconds = std::atoi(argv[i + 1]);
        else if (!std::strcmp(argv[i], "--tempo")) tempo = std::atof(argv[i + 1]);
        else if (!std::strcmp(argv[i], "--name")) name = argv[i + 1];
        else if (!std::strcmp(argv[i], "--set")) setTempo = std::atof(argv[i + 1]);
    }
    ableton::Link link(tempo > 0 ? tempo : 120.0);
    link.setNumPeersCallback([&](std::size_t n) {
        std::printf("%s event peers=%zu\n", name.c_str(), n);
        std::fflush(stdout);
    });
    link.setTempoCallback([&](double bpm) {
        std::printf("%s event tempo=%.2f\n", name.c_str(), bpm);
        std::fflush(stdout);
    });
    link.enable(true);
    if (tempo > 0) {
        auto state = link.captureAppSessionState();
        state.setTempo(tempo, link.clock().micros());
        link.commitAppSessionState(state);
    }
    bool setDone = setTempo <= 0;
    for (int s = 0; s < seconds; ++s) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        if (!setDone && link.numPeers() > 0 && s >= 1) {
            // --set: change the tempo of the session we joined, as any peer may.
            auto st = link.captureAppSessionState();
            st.setTempo(setTempo, link.clock().micros());
            link.commitAppSessionState(st);
            setDone = true;
            std::printf("%s set tempo=%.2f\n", name.c_str(), setTempo);
        }
        const auto state = link.captureAppSessionState();
        std::printf("%s t=%d peers=%zu tempo=%.2f\n", name.c_str(), s + 1, link.numPeers(), state.tempo());
        std::fflush(stdout);
    }
    // Link's own shutdown can hang here: leave at once.
    std::fflush(stdout);
    std::_Exit(0);
}
