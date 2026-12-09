#include "../common/ws_network.hpp"
#include "../common/json.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>

using namespace pulsekey;

int main(int argc, char** argv) {
    assert(argc >= 2);
    std::string relay_url = argv[1];

    // 1. Test RelayWebSocketClient connecting to Node relay-server
    std::atomic<bool> relay_connected{false};
    std::atomic<bool> registered{false};
    std::atomic<bool> got_pong{false};

    net::RelayWebSocketClient relay;
    relay.start(
        relay_url,
        [&](const std::string& msg) {
            json::Value v;
            if (json::parse(msg, v)) {
                if (v.get_string("type") == "REGISTERED") registered = true;
                if (v.get_string("type") == "PONG") got_pong = true;
            }
        },
        [&](bool conn) {
            relay_connected = conn;
            if (conn) {
                relay.send_text(R"({"type":"REGISTER","role":"pc","pcId":"pc_net_test","phoneId":"phone_net_test"})");
                relay.send_text(R"({"type":"PING"})");
            }
        });

    for (int i = 0; i < 50 && (!registered || !got_pong); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    assert(relay_connected.load());
    assert(registered.load());
    assert(got_pong.load());
    assert(net::http_get_relay_health(relay_url));

    // 2. Test LanWebSocketServer + LanDiscoveryResponder
    std::atomic<bool> lan_echo_done{false};
    net::LanWebSocketServer lan;
    bool lan_ok = lan.start(49920, [&](uint64_t cid, const std::string&, const std::string& msg) {
        if (msg == "HELLO_LAN") {
            lan.send_to(cid, "ECHO_LAN_OK");
            lan_echo_done = true;
        }
    });
    assert(lan_ok);

    net::LanDiscoveryResponder disc;
    bool disc_ok = disc.start(49921, []() {
        return std::string(R"({"type":"DISCOVER_REPLY","pcId":"pc_net_test","wsPort":49920})");
    });
    assert(disc_ok);

    std::cout << "LAN_READY" << std::endl;

    for (int i = 0; i < 50 && !lan_echo_done; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    assert(lan_echo_done.load());

    disc.stop();
    lan.stop();
    relay.stop();
    std::cout << "CPP_NETWORK_TESTS_OK" << std::endl;
    return 0;
}
