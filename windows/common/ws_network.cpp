#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <winhttp.h>

#include "ws_network.hpp"
#include "crypto_cng.hpp"
#include "vault.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace pulsekey::net {

namespace {

struct WinsockInit {
    WinsockInit() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
    }
};

void ensure_winsock() {
    static WinsockInit init;
}

bool send_all(SOCKET s, const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int r = ::send(s, reinterpret_cast<const char*>(data + sent), static_cast<int>(len - sent), 0);
        if (r <= 0) return false;
        sent += static_cast<size_t>(r);
    }
    return true;
}

bool recv_exact(SOCKET s, uint8_t* dst, size_t len) {
    size_t got = 0;
    while (got < len) {
        int r = ::recv(s, reinterpret_cast<char*>(dst + got), static_cast<int>(len - got), 0);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    return true;
}

std::string to_lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim_ascii(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

bool build_ws_frame(uint8_t opcode, const std::string& payload, std::vector<uint8_t>& out) {
    out.clear();
    out.push_back(static_cast<uint8_t>(0x80 | (opcode & 0x0F)));
    size_t n = payload.size();
    if (n <= 125) {
        out.push_back(static_cast<uint8_t>(n));
    } else if (n <= 65535) {
        out.push_back(126);
        out.push_back(static_cast<uint8_t>((n >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(n & 0xFF));
    } else {
        out.push_back(127);
        uint64_t len64 = static_cast<uint64_t>(n);
        for (int shift = 56; shift >= 0; shift -= 8) {
            out.push_back(static_cast<uint8_t>((len64 >> shift) & 0xFF));
        }
    }
    out.insert(out.end(), payload.begin(), payload.end());
    return true;
}

struct ParsedWsUrl {
    bool valid = false;
    bool secure = false;
    std::wstring host;
    uint16_t port = 0;
    std::wstring path = L"/";
};

ParsedWsUrl parse_ws_url(const std::string& url) {
    ParsedWsUrl res;
    std::string trimmed = trim_ascii(url);
    std::string lower = to_lower_ascii(trimmed);
    size_t pos = 0;
    if (lower.rfind("wss://", 0) == 0) {
        res.secure = true;
        res.port = 443;
        pos = 6;
    } else if (lower.rfind("ws://", 0) == 0) {
        res.secure = false;
        res.port = 80;
        pos = 5;
    } else {
        return res;
    }

    size_t slash = trimmed.find('/', pos);
    std::string hostport = (slash == std::string::npos) ? trimmed.substr(pos) : trimmed.substr(pos, slash - pos);
    std::string path = (slash == std::string::npos) ? "/" : trimmed.substr(slash);

    std::string host = hostport;
    if (!hostport.empty() && hostport.front() == '[') {
        size_t close = hostport.find(']');
        if (close == std::string::npos) return res;
        host = hostport.substr(1, close - 1);
        if (close + 1 < hostport.size() && hostport[close + 1] == ':') {
            try {
                int p = std::stoi(hostport.substr(close + 2));
                if (p <= 0 || p > 65535) return res;
                res.port = static_cast<uint16_t>(p);
            } catch (...) { return res; }
        }
    } else {
        size_t colon = hostport.rfind(':');
        if (colon != std::string::npos) {
            host = hostport.substr(0, colon);
            try {
                int p = std::stoi(hostport.substr(colon + 1));
                if (p <= 0 || p > 65535) return res;
                res.port = static_cast<uint16_t>(p);
            } catch (...) { return res; }
        }
    }
    if (host.empty()) return res;
    res.host = vault::utf8_to_wide(host);
    res.path = vault::utf8_to_wide(path);
    res.valid = true;
    return res;
}

} // namespace

std::vector<std::string> get_local_ipv4_addresses() {
    ensure_winsock();
    std::vector<std::string> ips;
    ULONG buf_len = 16384;
    std::vector<uint8_t> buf(buf_len);
    auto* addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
    ULONG ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                     nullptr, addrs, &buf_len);
    if (ret == ERROR_BUFFER_OVERFLOW) {
        buf.resize(buf_len);
        addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
        ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                   nullptr, addrs, &buf_len);
    }
    if (ret != NO_ERROR) return ips;

    for (auto* a = addrs; a != nullptr; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp) continue;
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u != nullptr; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr);
            char str[INET_ADDRSTRLEN] = {};
            if (inet_ntop(AF_INET, &sin->sin_addr, str, sizeof(str))) {
                std::string ip(str);
                // Skip APIPA 169.254.x.x and loopback
                if (ip.rfind("169.254.", 0) != 0 && ip != "127.0.0.1") {
                    ips.push_back(ip);
                }
            }
        }
    }
    return ips;
}

void send_udp_packet(const std::string& ip, uint16_t port, const std::string& payload) {
    ensure_winsock();
    SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &dst.sin_addr) == 1) {
        ::sendto(s, payload.data(), static_cast<int>(payload.size()), 0,
                 reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
    }
    closesocket(s);
}

bool http_get_relay_health(const std::string& ws_url) {
    ParsedWsUrl parsed = parse_ws_url(ws_url);
    if (!parsed.valid) return false;

    HINTERNET hSession = WinHttpOpen(L"PulseKeyKeepAlive/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 10000, 10000, 10000, 15000);

    bool ok = false;
    HINTERNET hConnect = WinHttpConnect(hSession, parsed.host.c_str(), parsed.port, 0);
    if (hConnect) {
        DWORD flags = parsed.secure ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", L"/health", nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (hReq) {
            if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                DWORD status_code = 0;
                DWORD sz = sizeof(status_code);
                if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                        WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sz, WINHTTP_NO_HEADER_INDEX)) {
                    ok = (status_code >= 200 && status_code < 300);
                }
            }
            WinHttpCloseHandle(hReq);
        }
        WinHttpCloseHandle(hConnect);
    }
    WinHttpCloseHandle(hSession);
    return ok;
}

// ---------------- LanWebSocketServer ----------------

struct LanWebSocketServer::ClientConn {
    uint64_t id = 0;
    SOCKET sock = INVALID_SOCKET;
    std::string peer_ip;
    std::mutex send_mu;
    std::atomic<bool> closed{false};
};

LanWebSocketServer::~LanWebSocketServer() {
    stop();
}

bool LanWebSocketServer::start(uint16_t port, MessageCallback on_message, ConnectCallback on_connect) {
    stop();
    ensure_winsock();
    on_message_ = std::move(on_message);
    on_connect_ = std::move(on_connect);
    port_ = port;

    SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;

    BOOL reuse = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s);
        return false;
    }
    if (::listen(s, 16) == SOCKET_ERROR) {
        closesocket(s);
        return false;
    }

    listen_sock_ = static_cast<uintptr_t>(s);
    running_ = true;
    accept_thread_ = std::thread(&LanWebSocketServer::accept_loop, this);
    return true;
}

void LanWebSocketServer::stop() {
    running_ = false;
    SOCKET ls = static_cast<SOCKET>(listen_sock_);
    if (ls != INVALID_SOCKET) {
        closesocket(ls);
        listen_sock_ = static_cast<uintptr_t>(INVALID_SOCKET);
    }
    if (accept_thread_.joinable()) {
        accept_thread_.join();
    }
    std::vector<std::shared_ptr<ClientConn>> copy;
    {
        std::lock_guard<std::mutex> lock(clients_mu_);
        for (auto& [_, c] : clients_) copy.push_back(c);
        clients_.clear();
    }
    for (auto& c : copy) {
        c->closed = true;
        if (c->sock != INVALID_SOCKET) {
            shutdown(c->sock, SD_BOTH);
            closesocket(c->sock);
            c->sock = INVALID_SOCKET;
        }
    }
}

void LanWebSocketServer::accept_loop() {
    while (running_) {
        SOCKET ls = static_cast<SOCKET>(listen_sock_);
        if (ls == INVALID_SOCKET) break;
        sockaddr_in client_addr{};
        int addr_len = sizeof(client_addr);
        SOCKET cs = ::accept(ls, reinterpret_cast<sockaddr*>(&client_addr), &addr_len);
        if (cs == INVALID_SOCKET) {
            if (!running_) break;
            Sleep(50);
            continue;
        }
        char ip_buf[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &client_addr.sin_addr, ip_buf, sizeof(ip_buf));

        auto conn = std::make_shared<ClientConn>();
        conn->id = next_conn_id_.fetch_add(1);
        conn->sock = cs;
        conn->peer_ip = ip_buf;

        std::thread(&LanWebSocketServer::client_loop, this, conn).detach();
    }
}

void LanWebSocketServer::client_loop(std::shared_ptr<ClientConn> conn) {
    // 1. Read HTTP Upgrade headers (up to 8 KB)
    std::string req;
    req.reserve(1024);
    char ch = 0;
    bool headers_done = false;
    DWORD timeout_ms = 5000;
    setsockopt(conn->sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
    while (req.size() < 8192) {
        int r = ::recv(conn->sock, &ch, 1, 0);
        if (r <= 0) break;
        req.push_back(ch);
        if (req.size() >= 4 && req.compare(req.size() - 4, 4, "\r\n\r\n") == 0) {
            headers_done = true;
            break;
        }
    }
    DWORD no_timeout = 0;
    setsockopt(conn->sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&no_timeout), sizeof(no_timeout));

    if (!headers_done) {
        closesocket(conn->sock);
        return;
    }

    // Parse Sec-WebSocket-Key
    std::string ws_key;
    size_t pos = 0;
    while (pos < req.size()) {
        size_t eol = req.find("\r\n", pos);
        if (eol == std::string::npos) break;
        std::string line = req.substr(pos, eol - pos);
        pos = eol + 2;
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string name = to_lower_ascii(trim_ascii(line.substr(0, colon)));
            if (name == "sec-websocket-key") {
                ws_key = trim_ascii(line.substr(colon + 1));
            }
        }
    }

    if (ws_key.empty()) {
        const char* bad = "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n\r\n";
        send_all(conn->sock, reinterpret_cast<const uint8_t*>(bad), std::strlen(bad));
        closesocket(conn->sock);
        return;
    }

    std::string accept_src = ws_key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    auto digest = crypto::sha1(reinterpret_cast<const uint8_t*>(accept_src.data()), accept_src.size());
    std::string accept_b64 = crypto::base64_encode(digest);

    std::string resp =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: " + accept_b64 + "\r\n\r\n";
    if (!send_all(conn->sock, reinterpret_cast<const uint8_t*>(resp.data()), resp.size())) {
        closesocket(conn->sock);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(clients_mu_);
        clients_[conn->id] = conn;
    }
    if (on_connect_) on_connect_(conn->id, conn->peer_ip, true);

    std::string fragmented;
    uint8_t fragmented_opcode = 0;

    while (running_ && !conn->closed) {
        uint8_t hdr[2] = {};
        if (!recv_exact(conn->sock, hdr, 2)) break;

        bool fin = (hdr[0] & 0x80) != 0;
        uint8_t opcode = hdr[0] & 0x0F;
        bool masked = (hdr[1] & 0x80) != 0;
        uint64_t len = hdr[1] & 0x7F;

        if (len == 126) {
            uint8_t ext[2] = {};
            if (!recv_exact(conn->sock, ext, 2)) break;
            len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
        } else if (len == 127) {
            uint8_t ext[8] = {};
            if (!recv_exact(conn->sock, ext, 8)) break;
            len = 0;
            for (int i = 0; i < 8; ++i) len = (len << 8) | ext[i];
        }
        if (len > 256 * 1024) break; // safety cap

        uint8_t mask_key[4] = {};
        if (masked && !recv_exact(conn->sock, mask_key, 4)) break;

        std::string payload(static_cast<size_t>(len), '\0');
        if (len > 0 && !recv_exact(conn->sock, reinterpret_cast<uint8_t*>(payload.data()), static_cast<size_t>(len))) {
            break;
        }
        if (masked) {
            for (size_t i = 0; i < payload.size(); ++i) {
                payload[i] = static_cast<char>(static_cast<uint8_t>(payload[i]) ^ mask_key[i % 4]);
            }
        }

        if (opcode == 0x8) { // Close
            std::vector<uint8_t> close_frame;
            build_ws_frame(0x8, "", close_frame);
            std::lock_guard<std::mutex> lock(conn->send_mu);
            send_all(conn->sock, close_frame.data(), close_frame.size());
            break;
        } else if (opcode == 0x9) { // Ping -> Pong
            std::vector<uint8_t> pong;
            build_ws_frame(0xA, payload, pong);
            std::lock_guard<std::mutex> lock(conn->send_mu);
            send_all(conn->sock, pong.data(), pong.size());
        } else if (opcode == 0xA) {
            // Pong ignored
        } else if (opcode == 0x1 || opcode == 0x2 || opcode == 0x0) {
            if (opcode != 0x0) {
                fragmented_opcode = opcode;
                fragmented = std::move(payload);
            } else {
                fragmented.append(payload);
                if (fragmented.size() > 512 * 1024) break;
            }
            if (fin && (fragmented_opcode == 0x1 || fragmented_opcode == 0x2)) {
                std::string full = std::move(fragmented);
                fragmented.clear();
                fragmented_opcode = 0;
                if (on_message_) on_message_(conn->id, conn->peer_ip, full);
            }
        }
    }

    conn->closed = true;
    {
        std::lock_guard<std::mutex> lock(clients_mu_);
        clients_.erase(conn->id);
    }
    if (conn->sock != INVALID_SOCKET) {
        closesocket(conn->sock);
        conn->sock = INVALID_SOCKET;
    }
    if (on_connect_) on_connect_(conn->id, conn->peer_ip, false);
}

bool LanWebSocketServer::send_to(uint64_t conn_id, const std::string& text) {
    std::shared_ptr<ClientConn> conn;
    {
        std::lock_guard<std::mutex> lock(clients_mu_);
        auto it = clients_.find(conn_id);
        if (it == clients_.end()) return false;
        conn = it->second;
    }
    if (!conn || conn->closed || conn->sock == INVALID_SOCKET) return false;
    std::vector<uint8_t> frame;
    build_ws_frame(0x1, text, frame);
    std::lock_guard<std::mutex> lock(conn->send_mu);
    return send_all(conn->sock, frame.data(), frame.size());
}

void LanWebSocketServer::broadcast(const std::string& text) {
    std::vector<std::shared_ptr<ClientConn>> list;
    {
        std::lock_guard<std::mutex> lock(clients_mu_);
        for (auto& [_, c] : clients_) list.push_back(c);
    }
    if (list.empty()) return;
    std::vector<uint8_t> frame;
    build_ws_frame(0x1, text, frame);
    for (auto& c : list) {
        if (!c->closed && c->sock != INVALID_SOCKET) {
            std::lock_guard<std::mutex> lock(c->send_mu);
            send_all(c->sock, frame.data(), frame.size());
        }
    }
}

size_t LanWebSocketServer::client_count() {
    std::lock_guard<std::mutex> lock(clients_mu_);
    return clients_.size();
}

// ---------------- LanDiscoveryResponder ----------------

LanDiscoveryResponder::~LanDiscoveryResponder() {
    stop();
}

bool LanDiscoveryResponder::start(uint16_t udp_port, InfoProvider info_provider) {
    stop();
    ensure_winsock();
    port_ = udp_port;
    info_provider_ = std::move(info_provider);

    SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return false;
    BOOL reuse = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
    BOOL bcast = TRUE;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bcast), sizeof(bcast));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(udp_port);
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s);
        return false;
    }

    sock_ = static_cast<uintptr_t>(s);
    running_ = true;
    thread_ = std::thread(&LanDiscoveryResponder::recv_loop, this);
    return true;
}

void LanDiscoveryResponder::stop() {
    running_ = false;
    SOCKET s = static_cast<SOCKET>(sock_);
    if (s != INVALID_SOCKET) {
        closesocket(s);
        sock_ = static_cast<uintptr_t>(INVALID_SOCKET);
    }
    if (thread_.joinable()) {
        thread_.join();
    }
}

void LanDiscoveryResponder::recv_loop() {
    char buf[1024];
    while (running_) {
        SOCKET s = static_cast<SOCKET>(sock_);
        if (s == INVALID_SOCKET) break;
        sockaddr_in from{};
        int from_len = sizeof(from);
        int r = ::recvfrom(s, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr*>(&from), &from_len);
        if (r <= 0) {
            if (!running_) break;
            Sleep(50);
            continue;
        }
        buf[r] = '\0';
        std::string msg(buf, static_cast<size_t>(r));
        if (msg.find("PULSEKEY_DISCOVER") != std::string::npos || msg.find("\"DISCOVER\"") != std::string::npos) {
            if (info_provider_) {
                std::string reply = info_provider_();
                ::sendto(s, reply.data(), static_cast<int>(reply.size()), 0,
                         reinterpret_cast<sockaddr*>(&from), from_len);
            }
        }
    }
}

// ---------------- RelayWebSocketClient ----------------

RelayWebSocketClient::~RelayWebSocketClient() {
    stop();
}

void RelayWebSocketClient::start(const std::string& url, MessageCallback on_message, StateCallback on_state) {
    stop();
    {
        std::lock_guard<std::mutex> lock(url_mu_);
        url_ = url;
    }
    on_message_ = std::move(on_message);
    on_state_ = std::move(on_state);
    running_ = true;
    worker_ = std::thread(&RelayWebSocketClient::worker_loop, this);
}

void RelayWebSocketClient::update_url(const std::string& new_url) {
    {
        std::lock_guard<std::mutex> lock(url_mu_);
        if (url_ == new_url) return;
        url_ = new_url;
    }
    force_reconnect();
}

void RelayWebSocketClient::force_reconnect() {
    reconnect_requested_ = true;
    close_active_handles();
}

std::string RelayWebSocketClient::current_url() const {
    std::lock_guard<std::mutex> lock(url_mu_);
    return url_;
}

void RelayWebSocketClient::stop() {
    running_ = false;
    close_active_handles();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void RelayWebSocketClient::close_active_handles() {
    std::lock_guard<std::mutex> lock(handle_mu_);
    if (h_websocket_) {
        WinHttpCloseHandle(static_cast<HINTERNET>(h_websocket_));
        h_websocket_ = nullptr;
    }
    if (h_request_) {
        WinHttpCloseHandle(static_cast<HINTERNET>(h_request_));
        h_request_ = nullptr;
    }
    if (h_connect_) {
        WinHttpCloseHandle(static_cast<HINTERNET>(h_connect_));
        h_connect_ = nullptr;
    }
    if (h_session_) {
        WinHttpCloseHandle(static_cast<HINTERNET>(h_session_));
        h_session_ = nullptr;
    }
}

bool RelayWebSocketClient::send_text(const std::string& text) {
    std::lock_guard<std::mutex> slock(send_mu_);
    HINTERNET hWs = nullptr;
    {
        std::lock_guard<std::mutex> hlock(handle_mu_);
        hWs = static_cast<HINTERNET>(h_websocket_);
    }
    if (!hWs || !connected_.load()) return false;
    DWORD err = WinHttpWebSocketSend(
        hWs,
        WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
        const_cast<char*>(text.data()),
        static_cast<DWORD>(text.size()));
    return err == ERROR_SUCCESS;
}

void RelayWebSocketClient::worker_loop() {
    int backoff_ms = 500;
    while (running_) {
        reconnect_requested_ = false;
        std::string url = current_url();
        ParsedWsUrl parsed = parse_ws_url(url);
        if (!parsed.valid) {
            if (connected_.exchange(false) && on_state_) on_state_(false);
            for (int i = 0; i < 20 && running_ && !reconnect_requested_; ++i) Sleep(100);
            continue;
        }

        HINTERNET hSession = WinHttpOpen(L"PulseKeyService/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) {
            for (int i = 0; i < 20 && running_ && !reconnect_requested_; ++i) Sleep(100);
            continue;
        }
        WinHttpSetTimeouts(hSession, 5000, 5000, 5000, 30000);

        HINTERNET hConnect = WinHttpConnect(hSession, parsed.host.c_str(), parsed.port, 0);
        DWORD flags = parsed.secure ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hRequest = hConnect ? WinHttpOpenRequest(hConnect, L"GET", parsed.path.c_str(),
                                                           nullptr, WINHTTP_NO_REFERER,
                                                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags) : nullptr;
        bool upgraded = false;
        HINTERNET hWs = nullptr;
        if (hRequest) {
            WinHttpSetOption(hRequest, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0);
            if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
                WinHttpReceiveResponse(hRequest, nullptr)) {
                hWs = WinHttpWebSocketCompleteUpgrade(hRequest, 0);
                if (hWs) {
                    upgraded = true;
                }
            }
        }

        if (!upgraded) {
            if (hRequest) WinHttpCloseHandle(hRequest);
            if (hConnect) WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            if (connected_.exchange(false) && on_state_) on_state_(false);
            for (int elapsed = 0; elapsed < backoff_ms && running_ && !reconnect_requested_; elapsed += 100) {
                Sleep(100);
            }
            backoff_ms = std::min(backoff_ms * 2, 10000);
            continue;
        }

        // Request handle can be closed after CompleteUpgrade
        WinHttpCloseHandle(hRequest);
        hRequest = nullptr;

        {
            std::lock_guard<std::mutex> lock(handle_mu_);
            h_session_ = hSession;
            h_connect_ = hConnect;
            h_websocket_ = hWs;
        }

        backoff_ms = 500;
        connected_ = true;
        if (on_state_) on_state_(true);

        // Receive loop
        std::string accum;
        std::vector<char> chunk(8192);
        while (running_ && !reconnect_requested_) {
            DWORD bytes_read = 0;
            WINHTTP_WEB_SOCKET_BUFFER_TYPE buf_type{};
            DWORD err = WinHttpWebSocketReceive(hWs, chunk.data(), static_cast<DWORD>(chunk.size()),
                                                &bytes_read, &buf_type);
            if (err != ERROR_SUCCESS) break;

            if (buf_type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
                break;
            }
            if (bytes_read > 0) {
                accum.append(chunk.data(), bytes_read);
                if (accum.size() > 512 * 1024) break;
            }
            if (buf_type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE ||
                buf_type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) {
                std::string full = std::move(accum);
                accum.clear();
                if (on_message_) on_message_(full);
            }
        }

        connected_ = false;
        close_active_handles();
        if (on_state_) on_state_(false);

        if (running_ && !reconnect_requested_) {
            for (int elapsed = 0; elapsed < backoff_ms && running_ && !reconnect_requested_; elapsed += 100) {
                Sleep(100);
            }
            backoff_ms = std::min(backoff_ms * 2, 10000);
        }
    }
}

} // namespace pulsekey::net
