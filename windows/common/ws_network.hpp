#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace pulsekey::net {

std::vector<std::string> get_local_ipv4_addresses();
void send_udp_packet(const std::string& ip, uint16_t port, const std::string& payload);
bool http_get_relay_health(const std::string& ws_url);

// Thread-safe RFC 6455 LAN WebSocket server
class LanWebSocketServer {
public:
    using MessageCallback = std::function<void(uint64_t conn_id, const std::string& peer_ip, const std::string& message)>;
    using ConnectCallback = std::function<void(uint64_t conn_id, const std::string& peer_ip, bool connected)>;

    LanWebSocketServer() = default;
    ~LanWebSocketServer();

    bool start(uint16_t port, MessageCallback on_message, ConnectCallback on_connect = nullptr);
    void stop();
    bool is_running() const { return running_.load(); }
    uint16_t port() const { return port_; }

    bool send_to(uint64_t conn_id, const std::string& text);
    void broadcast(const std::string& text);
    size_t client_count();

private:
    struct ClientConn;
    void accept_loop();
    void client_loop(std::shared_ptr<ClientConn> conn);

    std::atomic<bool> running_{false};
    uint16_t port_ = 0;
    uintptr_t listen_sock_ = ~uintptr_t(0);
    std::thread accept_thread_;

    std::mutex clients_mu_;
    std::unordered_map<uint64_t, std::shared_ptr<ClientConn>> clients_;
    std::atomic<uint64_t> next_conn_id_{1};

    MessageCallback on_message_;
    ConnectCallback on_connect_;
};

// UDP LAN discovery responder (replies with PC id/name/wsPort)
class LanDiscoveryResponder {
public:
    using InfoProvider = std::function<std::string()>; // returns JSON reply string

    LanDiscoveryResponder() = default;
    ~LanDiscoveryResponder();

    bool start(uint16_t udp_port, InfoProvider info_provider);
    void stop();

private:
    void recv_loop();
    std::atomic<bool> running_{false};
    uint16_t port_ = 0;
    uintptr_t sock_ = ~uintptr_t(0);
    std::thread thread_;
    InfoProvider info_provider_;
};

// WinHTTP WebSocket client for Internet Relay (supports both ws:// and wss://)
class RelayWebSocketClient {
public:
    using MessageCallback = std::function<void(const std::string& message)>;
    using StateCallback = std::function<void(bool connected)>;

    RelayWebSocketClient() = default;
    ~RelayWebSocketClient();

    void start(const std::string& url, MessageCallback on_message, StateCallback on_state = nullptr);
    void update_url(const std::string& new_url);
    void force_reconnect();
    void stop();

    bool send_text(const std::string& text);
    bool is_connected() const { return connected_.load(); }
    std::string current_url() const;

private:
    void worker_loop();
    void close_active_handles();

    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};
    std::atomic<bool> reconnect_requested_{false};

    mutable std::mutex url_mu_;
    std::string url_;

    std::mutex handle_mu_;
    void* h_session_ = nullptr;
    void* h_connect_ = nullptr;
    void* h_request_ = nullptr;
    void* h_websocket_ = nullptr;
    std::mutex send_mu_;

    std::thread worker_;
    MessageCallback on_message_;
    StateCallback on_state_;
};

} // namespace pulsekey::net
