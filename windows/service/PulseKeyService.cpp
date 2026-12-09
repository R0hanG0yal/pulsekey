#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <initguid.h>
#include <windows.h>
#include <wtsapi32.h>
#include <powrprof.h>

#include "../common/crypto_cng.hpp"
#include "../common/ipc_pipe.hpp"
#include "../common/json.hpp"
#include "../common/logger.hpp"
#include "../common/vault.hpp"
#include "../common/ws_network.hpp"

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace pulsekey;

namespace {

constexpr const wchar_t* SERVICE_NAME = L"PulseKeyService";

int64_t epoch_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int64_t steady_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string normalize_relay_url(std::string url) {
    while (!url.empty() && std::isspace(static_cast<unsigned char>(url.front()))) url.erase(url.begin());
    while (!url.empty() && (std::isspace(static_cast<unsigned char>(url.back())) || url.back() == '/')) url.pop_back();
    if (url.empty()) return "";
    if (url.rfind("https://", 0) == 0) return "wss://" + url.substr(8);
    if (url.rfind("http://", 0) == 0) return "ws://" + url.substr(7);
    if (url.rfind("wss://", 0) != 0 && url.rfind("ws://", 0) != 0) return "wss://" + url;
    return url;
}

bool is_active_console_locked() {
    DWORD sess_id = WTSGetActiveConsoleSessionId();
    if (sess_id == 0xFFFFFFFF) return false;
    LPWSTR buf = nullptr;
    DWORD bytes = 0;
    bool locked = false;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, sess_id, WTSSessionInfoEx, &buf, &bytes) && buf) {
        if (bytes >= sizeof(WTSINFOEXW)) {
            auto* info = reinterpret_cast<WTSINFOEXW*>(buf);
            if (info->Level == 1) {
                locked = (info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_LOCK);
            }
        }
        WTSFreeMemory(buf);
    }
    return locked;
}

struct ActiveChallenge {
    std::string request_id;
    std::string reason;
    bool is_test = false;
    std::vector<uint8_t> nonce32;
    std::vector<uint8_t> eph_pc_priv_blob;
    std::vector<uint8_t> eph_pc_pub_raw65;
    std::string signed_envelope_json;
    int64_t created_steady_ms = 0;
    int64_t expires_steady_ms = 0;
    bool sent_over_lan = false;
    bool sent_over_relay = false;
};

struct PairingSession {
    std::string pair_id;
    std::vector<uint8_t> pair_secret32;
    std::string domain;
    std::string username;
    std::string user_sid;
    std::string password;
    int64_t expires_steady_ms = 0;

    ~PairingSession() {
        crypto::secure_zero_vec(pair_secret32);
        crypto::secure_zero_str(password);
    }
};

class PulseKeyDaemon {
public:
    explicit PulseKeyDaemon(std::wstring custom_dir = L"", bool test_mode = false, std::wstring pipe_suffix = L"")
        : custom_dir_(std::move(custom_dir)), test_mode_(test_mode), pipe_suffix_(std::move(pipe_suffix)) {}

    std::wstring unlock_pipe_name() const { return std::wstring(ipc::UNLOCK_PIPE_NAME) + pipe_suffix_; }
    std::wstring control_pipe_name() const { return std::wstring(ipc::CONTROL_PIPE_NAME) + pipe_suffix_; }
    std::wstring admin_pipe_name() const { return std::wstring(ipc::ADMIN_PIPE_NAME) + pipe_suffix_; }

    std::wstring config_file() const {
        return custom_dir_.empty() ? vault::config_path() : (custom_dir_ + L"\\config.json");
    }
    std::wstring identity_file() const {
        return custom_dir_.empty() ? vault::identity_path() : (custom_dir_ + L"\\pc_identity.dat");
    }
    std::wstring vault_file() const {
        return custom_dir_.empty() ? vault::vault_path() : (custom_dir_ + L"\\vault.dat");
    }
    std::wstring log_file() const {
        return custom_dir_.empty() ? (vault::data_dir() + L"\\logs\\service.log")
                                   : (custom_dir_ + L"\\logs\\service.log");
    }

    bool start() {
        Logger::instance().init(log_file());
        if (!custom_dir_.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(std::filesystem::path(custom_dir_), ec);
        } else {
            vault::ensure_data_dir_exists();
        }

        cfg_ = vault::load_config(config_file());
        cfg_.relay_url = normalize_relay_url(cfg_.relay_url);
        if (auto id = vault::load_or_create_pc_identity(identity_file())) {
            identity_ = *id;
        } else {
            PK_LOG_ERROR("Failed to load or create PC identity");
            return false;
        }
        vault_ = vault::load_paired_vault(vault_file());

        stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        running_ = true;

        PK_LOG_INFO("PulseKeyService starting. pcId=" + identity_.pc_id +
                    " lanPort=" + std::to_string(cfg_.lan_port) +
                    " relay=" + (cfg_.relay_url.empty() ? "(not set)" : cfg_.relay_url));

        // 1. Start LAN WebSocket Server
        lan_ws_.start(
            cfg_.lan_port,
            [this](uint64_t conn_id, const std::string& peer_ip, const std::string& msg) {
                handle_peer_message(msg, true, conn_id, peer_ip);
            },
            [this](uint64_t conn_id, const std::string& peer_ip, bool connected) {
                on_lan_conn_changed(conn_id, peer_ip, connected);
            });

        // 2. Start LAN UDP Discovery Responder
        lan_disc_.start(cfg_.udp_port, [this]() {
            json::Object r;
            r["type"] = "DISCOVER_REPLY";
            r["pcId"] = identity_.pc_id;
            r["pcName"] = identity_.pc_name;
            r["wsPort"] = static_cast<int64_t>(cfg_.lan_port);
            json::Array ips;
            for (const auto& ip : net::get_local_ipv4_addresses()) ips.emplace_back(ip);
            r["ips"] = std::move(ips);
            return json::dump(json::Value(std::move(r)));
        });

        // 3. Start Internet Relay WebSocket Client
        relay_ws_.start(
            cfg_.relay_url,
            [this](const std::string& msg) { handle_peer_message(msg, false, 0, ""); },
            [this](bool connected) { on_relay_state_changed(connected); });

        // 4. Start Pipe Server threads
        const wchar_t* admin_sddl = ipc::SDDL_SYSTEM_ADMIN_ONLY;
#ifdef PULSEKEY_TESTING
        if (test_mode_) admin_sddl = ipc::SDDL_CONTROL_USER;
#endif
        unlock_pipe_thread_ = std::thread(&PulseKeyDaemon::unlock_pipe_accept_loop, this, admin_sddl);
        control_pipe_thread_ = std::thread(&PulseKeyDaemon::rpc_pipe_accept_loop, this,
                                           control_pipe_name(), ipc::SDDL_CONTROL_USER, false);
        admin_pipe_thread_ = std::thread(&PulseKeyDaemon::rpc_pipe_accept_loop, this,
                                         admin_pipe_name(), admin_sddl, true);

        // 5. Start heartbeat + pending wake dispatch thread
        ticker_thread_ = std::thread(&PulseKeyDaemon::ticker_loop, this);
        return true;
    }

    void stop() {
        if (!running_.exchange(false)) return;
        PK_LOG_INFO("PulseKeyService stopping");
        if (stop_event_) SetEvent(stop_event_);

        relay_ws_.stop();
        lan_disc_.stop();
        lan_ws_.stop();

        // Wake blocked pipe servers via dummy client close or handle close
        {
            std::lock_guard<std::mutex> lock(unlock_pipes_mu_);
            for (HANDLE h : unlock_pipe_clients_) {
                CancelIoEx(h, nullptr);
                CloseHandle(h);
            }
            unlock_pipe_clients_.clear();
        }
        if (unlock_pipe_thread_.joinable()) unlock_pipe_thread_.join();
        if (control_pipe_thread_.joinable()) control_pipe_thread_.join();
        if (admin_pipe_thread_.joinable()) admin_pipe_thread_.join();
        if (ticker_thread_.joinable()) ticker_thread_.join();

        if (stop_event_) {
            CloseHandle(stop_event_);
            stop_event_ = nullptr;
        }
    }

    void wait_until_stopped() {
        if (stop_event_) WaitForSingleObject(stop_event_, INFINITE);
    }

    // Power & session callbacks from Windows SCM
    void on_session_lock() {
        session_locked_ = true;
        PK_LOG_INFO("Session locked");
    }

    void on_session_unlock() {
        session_locked_ = false;
        pending_unlock_deadline_ms_ = 0;
        cancel_active_challenge("Session unlocked manually");
        PK_LOG_INFO("Session unlocked");
    }

    void on_lid_state_changed(bool open) {
        bool was_open = lid_open_.exchange(open);
        PK_LOG_INFO(std::string("Lid state changed: ") + (open ? "OPEN" : "CLOSED"));
        if (!open) {
            pending_unlock_deadline_ms_ = 0;
            cancel_active_challenge("Laptop lid closed");
            return;
        }
        if (!was_open && open) {
            maybe_trigger_unlock_on_wake("Laptop lid opened");
        }
    }

    void on_display_on() {
        if (!lid_open_.load()) return;
        maybe_trigger_unlock_on_wake("Display turned on");
    }

    void on_power_resume() {
        PK_LOG_INFO("System resumed from sleep/standby; reconnecting relay");
        relay_ws_.force_reconnect();
        if (lid_open_.load()) {
            maybe_trigger_unlock_on_wake("Woke from sleep");
        }
    }

private:
    void maybe_trigger_unlock_on_wake(const std::string& reason) {
        bool has_cred_ui = false;
        {
            std::lock_guard<std::mutex> lock(unlock_pipes_mu_);
            has_cred_ui = !unlock_pipe_clients_.empty();
        }
        bool locked = is_active_console_locked() || session_locked_.load() || has_cred_ui;
        if (!locked) {
            return;
        }
        std::lock_guard<std::mutex> lock(state_mu_);
        if (!cfg_.auto_prompt_on_lid || !vault_.has_value()) return;

        int64_t now = steady_ms();
        if (now - last_auto_trigger_ms_ < 3500) {
            return; // Debounce rapid lid+display+resume burst
        }
        last_auto_trigger_ms_ = now;
        pending_unlock_deadline_ms_ = now + 25000;
        pending_unlock_reason_ = reason;
        dispatch_challenge_locked(reason, false);
    }

    void cancel_active_challenge(const std::string& why) {
        std::optional<ActiveChallenge> old;
        std::string phone_id;
        {
            std::lock_guard<std::mutex> lock(state_mu_);
            if (active_challenge_) {
                old = std::move(active_challenge_);
                active_challenge_.reset();
            }
            if (vault_) phone_id = vault_->phone_id;
        }
        if (old && !phone_id.empty()) {
            json::Object cancel;
            cancel["type"] = "UNLOCK_CANCELLED";
            cancel["pcId"] = identity_.pc_id;
            cancel["phoneId"] = phone_id;
            cancel["requestId"] = old->request_id;
            cancel["reason"] = why;
            std::string payload = json::dump(json::Value(std::move(cancel)));
            lan_ws_.broadcast(payload);
            relay_ws_.send_text(payload);
        }
    }

    bool dispatch_challenge_locked(const std::string& reason, bool is_test) {
        if (!vault_.has_value()) return false;

        auto eph = crypto::generate_ecdh_p256();
        if (!eph) return false;

        ActiveChallenge ch;
        ch.request_id = "req_" + crypto::random_hex(12);
        ch.reason = reason;
        ch.is_test = is_test;
        ch.nonce32 = crypto::random_bytes(32);
        ch.eph_pc_priv_blob = std::move(eph->priv_bcrypt_blob);
        ch.eph_pc_pub_raw65 = std::move(eph->pub_raw65);
        ch.created_steady_ms = steady_ms();
        ch.expires_steady_ms = ch.created_steady_ms + 75000;

        int64_t ts = epoch_ms();
        std::string nonce_b64 = crypto::base64url_encode(ch.nonce32);
        std::string eph_b64 = crypto::base64url_encode(ch.eph_pc_pub_raw65);
        std::string sig_input = "PULSEKEY_CHALLENGE_V1|" + identity_.pc_id + "|" + vault_->phone_id +
                                "|" + ch.request_id + "|" + nonce_b64 + "|" + eph_b64 + "|" + std::to_string(ts);
        auto sig = crypto::ecdsa_p256_sign(
            identity_.sign_priv_blob,
            reinterpret_cast<const uint8_t*>(sig_input.data()),
            sig_input.size());
        if (!sig) return false;

        json::Object env;
        env["type"] = "UNLOCK_CHALLENGE";
        env["version"] = 1;
        env["pcId"] = identity_.pc_id;
        env["pcName"] = identity_.pc_name;
        env["phoneId"] = vault_->phone_id;
        env["username"] = vault_->username;
        env["requestId"] = ch.request_id;
        env["nonce"] = nonce_b64;
        env["ephPcPub"] = eph_b64;
        env["reason"] = reason;
        env["isTest"] = is_test;
        env["ts"] = ts;
        env["sig"] = crypto::base64url_encode(*sig);

        ch.signed_envelope_json = json::dump(json::Value(std::move(env)));

        if (lan_ws_.client_count() > 0) {
            lan_ws_.broadcast(ch.signed_envelope_json);
            ch.sent_over_lan = true;
        }
        if (!cfg_.last_phone_ip.empty()) {
            net::send_udp_packet(cfg_.last_phone_ip, cfg_.udp_port, "PULSEKEY_WAKE|" + identity_.pc_id);
        }
        if (relay_ws_.is_connected() && relay_ws_.send_text(ch.signed_envelope_json)) {
            ch.sent_over_relay = true;
        }

        PK_LOG_INFO("Dispatched UNLOCK_CHALLENGE requestId=" + ch.request_id +
                    " reason=" + reason +
                    " lan=" + (ch.sent_over_lan ? "yes" : "no") +
                    " relay=" + (ch.sent_over_relay ? "yes" : "no"));
        active_challenge_ = std::move(ch);
        return true;
    }

    void on_lan_conn_changed(uint64_t conn_id, const std::string& peer_ip, bool connected) {
        if (connected) {
            PK_LOG_INFO("LAN client connected: " + peer_ip + " id=" + std::to_string(conn_id));
            std::lock_guard<std::mutex> lock(state_mu_);
            if (!peer_ip.empty() && peer_ip != "127.0.0.1" && cfg_.last_phone_ip != peer_ip) {
                cfg_.last_phone_ip = peer_ip;
                vault::save_config(cfg_, config_file());
            }
            if (active_challenge_ && !active_challenge_->sent_over_lan &&
                steady_ms() < active_challenge_->expires_steady_ms) {
                lan_ws_.send_to(conn_id, active_challenge_->signed_envelope_json);
                active_challenge_->sent_over_lan = true;
            }
        } else {
            PK_LOG_INFO("LAN client disconnected: id=" + std::to_string(conn_id));
            std::lock_guard<std::mutex> lock(state_mu_);
            lan_phone_conns_.erase(conn_id);
        }
    }

    void on_relay_state_changed(bool connected) {
        PK_LOG_INFO(std::string("Relay connection state: ") + (connected ? "CONNECTED" : "DISCONNECTED"));
        if (!connected) {
            relay_peer_online_ = false;
            return;
        }
        send_relay_register();

        // If laptop just opened lid and Wi-Fi just finished reconnecting, flush active/pending challenge!
        std::lock_guard<std::mutex> lock(state_mu_);
        int64_t now = steady_ms();
        if (active_challenge_ && !active_challenge_->sent_over_relay && now < active_challenge_->expires_steady_ms) {
            if (relay_ws_.send_text(active_challenge_->signed_envelope_json)) {
                active_challenge_->sent_over_relay = true;
                PK_LOG_INFO("Flushed queued UNLOCK_CHALLENGE over newly connected Relay");
            }
        } else if (pending_unlock_deadline_ms_ > now && !active_challenge_) {
            dispatch_challenge_locked(pending_unlock_reason_, false);
        }
    }

    void send_relay_register() {
        json::Object reg;
        reg["type"] = "REGISTER";
        reg["role"] = "pc";
        reg["pcId"] = identity_.pc_id;
        {
            std::lock_guard<std::mutex> lock(state_mu_);
            if (vault_) reg["phoneId"] = vault_->phone_id;
            if (pairing_ && steady_ms() < pairing_->expires_steady_ms) {
                reg["pairId"] = pairing_->pair_id;
            }
        }
        relay_ws_.send_text(json::dump(json::Value(std::move(reg))));
    }

    void handle_peer_message(const std::string& raw, bool from_lan, uint64_t conn_id, const std::string& peer_ip) {
        json::Value msg;
        if (!json::parse(raw, msg) || !msg.is_object()) return;
        std::string type = msg.get_string("type");

        if (type == "PING") {
            if (from_lan) lan_ws_.send_to(conn_id, R"({"type":"PONG"})");
            return;
        }
        if (type == "PONG" || type == "RELAY_ACK") {
            return;
        }
        if (type == "REGISTERED") {
            relay_peer_online_ = msg.get_bool("peerOnline", false);
            return;
        }
        if (type == "PEER_STATUS") {
            relay_peer_online_ = msg.get_bool("online", false);
            return;
        }
        if (type == "LAN_HELLO") {
            std::string pid = msg.get_string("phoneId");
            std::lock_guard<std::mutex> lock(state_mu_);
            if (vault_ && pid == vault_->phone_id) {
                lan_phone_conns_.insert(conn_id);
                if (!peer_ip.empty() && peer_ip != "127.0.0.1" && cfg_.last_phone_ip != peer_ip) {
                    cfg_.last_phone_ip = peer_ip;
                    vault::save_config(cfg_, config_file());
                }
                if (active_challenge_ && steady_ms() < active_challenge_->expires_steady_ms) {
                    lan_ws_.send_to(conn_id, active_challenge_->signed_envelope_json);
                    active_challenge_->sent_over_lan = true;
                }
            }
            json::Object ack;
            ack["type"] = "LAN_HELLO_ACK";
            ack["pcId"] = identity_.pc_id;
            ack["pcName"] = identity_.pc_name;
            lan_ws_.send_to(conn_id, json::dump(json::Value(std::move(ack))));
            return;
        }

        if (type == "PAIR_COMPLETE") {
            handle_pair_complete(msg, from_lan, conn_id);
            return;
        }

        if (type == "UNLOCK_RESPONSE") {
            handle_unlock_response(msg, from_lan);
            return;
        }
    }

    void handle_pair_complete(const json::Value& msg, bool from_lan, uint64_t conn_id) {
        std::string pair_id = msg.get_string("pairId");
        auto iv = crypto::base64url_decode(msg.get_string("iv"));
        auto ct = crypto::base64url_decode(msg.get_string("ct"));
        if (pair_id.empty() || !iv || !ct || iv->size() != 12) return;

        std::string phone_id, phone_name, pc_name = identity_.pc_name;
        bool saved_ok = false;

        std::string pair_reject_reason;
        {
            std::lock_guard<std::mutex> lock(state_mu_);
            if (!pairing_) {
                pair_reject_reason = "No active pairing session on laptop. Click 'Verify Password & Generate QR' first.";
            } else if (pairing_->pair_id != pair_id) {
                pair_reject_reason = "This QR code is stale (a newer QR was generated). Scan the latest QR code.";
            } else if (steady_ms() > pairing_->expires_steady_ms) {
                pair_reject_reason = "QR code expired. Click 'Verify Password & Generate QR' on laptop for a new one.";
                pairing_.reset();
            }
            if (!pair_reject_reason.empty()) {
                PK_LOG_WARN("Rejected PAIR_COMPLETE: " + pair_reject_reason);
            } else {
                std::string aad_s = "PULSEKEY_PAIR_V1|" + pair_id;
                std::vector<uint8_t> aad(aad_s.begin(), aad_s.end());
                auto pt = crypto::aes_gcm_decrypt(pairing_->pair_secret32, *iv, aad, *ct);
                if (!pt) {
                    pair_reject_reason = "QR encryption key mismatch. Please generate a fresh QR code.";
                    PK_LOG_WARN("Rejected PAIR_COMPLETE: AES-GCM decryption failed");
                } else {
                    std::string pt_json(pt->begin(), pt->end());
                    crypto::secure_zero_vec(*pt);

                    json::Value inner;
                    bool parsed = json::parse(pt_json, inner);
                    crypto::secure_zero_str(pt_json);
                    if (!parsed || !inner.is_object()) {
                        pair_reject_reason = "Malformed pairing payload.";
                    } else {
                        phone_id = inner.get_string("phoneId");
                        phone_name = inner.get_string("phoneName", "Android Phone");
                        auto phone_pub = crypto::base64url_decode(inner.get_string("phoneSignPub"));
                        auto k_unlock = crypto::base64url_decode(inner.get_string("kUnlock"));
                        if (!phone_pub || !k_unlock || phone_pub->size() != 65 || k_unlock->size() != 32 || phone_id.empty()) {
                            if (k_unlock) crypto::secure_zero_vec(*k_unlock);
                            pair_reject_reason = "Malformed phone key payload.";
                            PK_LOG_WARN("Rejected PAIR_COMPLETE: malformed inner fields");
                        } else {
                            saved_ok = vault::save_paired_vault(
                                phone_id,
                                phone_name,
                                *phone_pub,
                                pairing_->domain,
                                pairing_->username,
                                pairing_->user_sid,
                                pairing_->password,
                                *k_unlock,
                                vault_file(),
                                !test_mode_);
                            crypto::secure_zero_vec(*k_unlock);

                            if (saved_ok) {
                                vault_ = vault::load_paired_vault(vault_file());
                                pairing_.reset();
                                PK_LOG_INFO("Pairing completed and vault sealed for user=" + vault_->username + " phone=" + phone_name);
                            } else {
                                pair_reject_reason = "Failed to save encrypted Windows vault on laptop.";
                            }
                        }
                    }
                }
            }
        }

        if (!pair_reject_reason.empty()) {
            json::Object err_msg;
            err_msg["type"] = "PAIR_ERROR";
            err_msg["pairId"] = pair_id;
            err_msg["error"] = pair_reject_reason;
            std::string err_s = json::dump(json::Value(std::move(err_msg)));
            if (from_lan) lan_ws_.send_to(conn_id, err_s);
            relay_ws_.send_text(err_s);
            return;
        }

        if (saved_ok) {
            json::Object conf;
            conf["type"] = "PAIR_CONFIRMED";
            conf["pcId"] = identity_.pc_id;
            conf["pcName"] = pc_name;
            conf["phoneId"] = phone_id;
            std::string conf_s = json::dump(json::Value(std::move(conf)));
            if (from_lan) lan_ws_.send_to(conn_id, conf_s);
            relay_ws_.send_text(conf_s);
            send_relay_register();
        }
    }

    void handle_unlock_response(const json::Value& msg, bool from_lan) {
        std::string pc_id = msg.get_string("pcId");
        std::string phone_id = msg.get_string("phoneId");
        std::string request_id = msg.get_string("requestId");
        std::string eph_pub_b64 = msg.get_string("ephPhonePub");
        std::string iv_b64 = msg.get_string("iv");
        std::string ct_b64 = msg.get_string("ct");
        std::string sig_b64 = msg.get_string("sig");

        auto eph_pub = crypto::base64url_decode(eph_pub_b64);
        auto iv = crypto::base64url_decode(iv_b64);
        auto ct = crypto::base64url_decode(ct_b64);
        auto sig = crypto::base64url_decode(sig_b64);
        if (!eph_pub || !iv || !ct || !sig || eph_pub->size() != 65 || iv->size() != 12 || sig->size() != 64) {
            return;
        }

        std::optional<std::vector<uint8_t>> k_unlock_out;
        bool was_test = false;
        bool approved = false;

        {
            std::lock_guard<std::mutex> lock(state_mu_);
            if (!vault_ || !active_challenge_) return;
            if (pc_id != identity_.pc_id || phone_id != vault_->phone_id) return;
            if (request_id != active_challenge_->request_id) return;
            if (steady_ms() > active_challenge_->expires_steady_ms) {
                active_challenge_.reset();
                PK_LOG_WARN("Rejected expired UNLOCK_RESPONSE requestId=" + request_id);
                return;
            }

            std::string nonce_b64 = crypto::base64url_encode(active_challenge_->nonce32);
            std::string sig_input = "PULSEKEY_RESPONSE_V1|" + pc_id + "|" + phone_id + "|" +
                                    request_id + "|" + nonce_b64 + "|" + eph_pub_b64 + "|" +
                                    iv_b64 + "|" + ct_b64;

            if (!crypto::ecdsa_p256_verify(
                    vault_->phone_sign_pub_raw65,
                    reinterpret_cast<const uint8_t*>(sig_input.data()),
                    sig_input.size(),
                    *sig)) {
                PK_LOG_ERROR("Rejected UNLOCK_RESPONSE: invalid phone ECDSA signature!");
                return;
            }

            auto shared = crypto::ecdh_p256_shared_secret(active_challenge_->eph_pc_priv_blob, *eph_pub);
            if (!shared) return;
            auto aes_key = crypto::hkdf_sha256(*shared, active_challenge_->nonce32, "pulsekey-unlock-v1", 32);
            crypto::secure_zero_vec(*shared);

            std::string aad_s = request_id + "|" + pc_id + "|" + phone_id;
            std::vector<uint8_t> aad(aad_s.begin(), aad_s.end());
            auto pt = crypto::aes_gcm_decrypt(aes_key, *iv, aad, *ct);
            crypto::secure_zero_vec(aes_key);
            if (!pt) {
                PK_LOG_ERROR("Rejected UNLOCK_RESPONSE: AES-GCM authentication failed!");
                return;
            }

            std::string pt_json(pt->begin(), pt->end());
            crypto::secure_zero_vec(*pt);

            json::Value inner;
            bool parsed = json::parse(pt_json, inner);
            crypto::secure_zero_str(pt_json);
            if (!parsed || !inner.is_object()) return;

            if (inner.get_string("requestId") != request_id ||
                inner.get_string("nonce") != nonce_b64) {
                return;
            }
            approved = inner.get_bool("approve", false);
            was_test = active_challenge_->is_test;
            // Single-use: destroy active challenge immediately
            crypto::secure_zero_vec(active_challenge_->eph_pc_priv_blob);
            active_challenge_.reset();
            pending_unlock_deadline_ms_ = 0;

            if (!approved) {
                PK_LOG_INFO("Phone denied unlock requestId=" + request_id);
                push_status_to_cred_providers("Unlock denied on phone.");
                return;
            }

            auto k_opt = crypto::base64url_decode(inner.get_string("kUnlock"));
            if (!k_opt || k_opt->size() != 32) {
                if (k_opt) crypto::secure_zero_vec(*k_opt);
                return;
            }
            k_unlock_out = std::move(*k_opt);
        }

        if (approved && k_unlock_out) {
            if (was_test) {
                auto creds = vault::decrypt_vault_credentials(*vault_, *k_unlock_out);
                crypto::secure_zero_vec(*k_unlock_out);
                last_test_result_ = creds.has_value()
                    ? ("Verified via " + std::string(from_lan ? "LAN" : "Internet Relay") + " at epoch " + std::to_string(epoch_ms()))
                    : "Vault decryption failed (key mismatch)";
                PK_LOG_INFO("Test biometric unlock result: " + last_test_result_);
            } else {
                PK_LOG_INFO("Approved unlock via " + std::string(from_lan ? "LAN" : "Internet Relay") +
                            " for requestId=" + request_id + " -> forwarding to Credential Provider");
                json::Object grant;
                grant["type"] = "UNLOCK_GRANTED";
                grant["k_unlock"] = crypto::base64url_encode(*k_unlock_out);
                crypto::secure_zero_vec(*k_unlock_out);
                std::string grant_json = json::dump(json::Value(std::move(grant)));
                if (push_to_cred_providers(grant_json) == 0) {
                    std::lock_guard<std::mutex> lock(state_mu_);
                    pending_grant_json_ = grant_json;
                    pending_grant_expires_ms_ = steady_ms() + 6000;
                }
                crypto::secure_zero_str(grant_json);
            }
        }
    }

    size_t push_to_cred_providers(const std::string& msg) {
        std::lock_guard<std::mutex> lock(unlock_pipes_mu_);
        size_t count = 0;
        for (HANDLE h : unlock_pipe_clients_) {
            if (ipc::write_pipe_frame(h, msg)) ++count;
        }
        return count;
    }

    void push_status_to_cred_providers(const std::string& text) {
        json::Object s;
        s["type"] = "STATUS_UPDATE";
        s["text"] = text;
        push_to_cred_providers(json::dump(json::Value(std::move(s))));
    }

    void unlock_pipe_accept_loop(const wchar_t* sddl) {
        std::wstring pname = unlock_pipe_name();
        while (running_) {
            HANDLE hPipe = ipc::create_secure_named_pipe(
                pname.c_str(), sddl, 8);
            if (hPipe == INVALID_HANDLE_VALUE) {
                Sleep(500);
                continue;
            }
            OVERLAPPED ov{};
            ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            BOOL conn = ConnectNamedPipe(hPipe, &ov);
            if (!conn) {
                DWORD err = GetLastError();
                if (err == ERROR_IO_PENDING) {
                    HANDLE hs[2] = { ov.hEvent, stop_event_ };
                    DWORD w = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
                    if (w != WAIT_OBJECT_0) {
                        CancelIoEx(hPipe, &ov);
                        CloseHandle(ov.hEvent);
                        CloseHandle(hPipe);
                        break;
                    }
                } else if (err != ERROR_PIPE_CONNECTED) {
                    CloseHandle(ov.hEvent);
                    CloseHandle(hPipe);
                    Sleep(100);
                    continue;
                }
            }
            CloseHandle(ov.hEvent);

            {
                std::lock_guard<std::mutex> lock(unlock_pipes_mu_);
                unlock_pipe_clients_.push_back(hPipe);
            }
            std::thread(&PulseKeyDaemon::handle_unlock_pipe_client, this, hPipe).detach();
        }
    }

    void handle_unlock_pipe_client(HANDLE hPipe) {
        PK_LOG_INFO("Credential Provider connected over UnlockPipe");
        std::string frame;
        while (running_ && ipc::read_pipe_frame(hPipe, frame, stop_event_)) {
            json::Value root;
            if (!json::parse(frame, root) || !root.is_object()) continue;
            std::string type = root.get_string("type");
            if (type == "CRED_ACTIVE") {
                std::string scenario = root.get_string("scenario", "UNLOCK");
                PK_LOG_INFO("Credential Provider active on screen: scenario=" + scenario);
                std::string pending_grant;
                {
                    std::lock_guard<std::mutex> lock(state_mu_);
                    int64_t now = steady_ms();
                    if (!pending_grant_json_.empty() && now < pending_grant_expires_ms_) {
                        pending_grant = std::move(pending_grant_json_);
                        pending_grant_json_.clear();
                        pending_grant_expires_ms_ = 0;
                    } else if (cfg_.auto_prompt_on_lid && vault_.has_value() && lid_open_.load()) {
                        if (!active_challenge_ && (now - last_auto_trigger_ms_ >= 3500)) {
                            last_auto_trigger_ms_ = now;
                            pending_unlock_deadline_ms_ = now + 25000;
                            pending_unlock_reason_ = "Lock screen (" + scenario + ")";
                            dispatch_challenge_locked(pending_unlock_reason_, false);
                        }
                    }
                }
                if (!pending_grant.empty()) {
                    ipc::write_pipe_frame(hPipe, pending_grant);
                    crypto::secure_zero_str(pending_grant);
                }
            } else if (type == "RESEND_CHALLENGE") {
                std::lock_guard<std::mutex> lock(state_mu_);
                if (vault_.has_value()) {
                    pending_unlock_deadline_ms_ = steady_ms() + 25000;
                    pending_unlock_reason_ = "Manual lock-screen request";
                    dispatch_challenge_locked(pending_unlock_reason_, false);
                }
            }
        }
        {
            std::lock_guard<std::mutex> lock(unlock_pipes_mu_);
            auto& v = unlock_pipe_clients_;
            v.erase(std::remove(v.begin(), v.end(), hPipe), v.end());
        }
        CloseHandle(hPipe);
        PK_LOG_INFO("Credential Provider disconnected from UnlockPipe");
    }

    void rpc_pipe_accept_loop(std::wstring pipe_name, const wchar_t* sddl, bool admin_only) {
        while (running_) {
            HANDLE hPipe = ipc::create_secure_named_pipe(pipe_name.c_str(), sddl, 8);
            if (hPipe == INVALID_HANDLE_VALUE) {
                Sleep(500);
                continue;
            }
            OVERLAPPED ov{};
            ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            BOOL conn = ConnectNamedPipe(hPipe, &ov);
            if (!conn) {
                DWORD err = GetLastError();
                if (err == ERROR_IO_PENDING) {
                    HANDLE hs[2] = { ov.hEvent, stop_event_ };
                    DWORD w = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
                    if (w != WAIT_OBJECT_0) {
                        CancelIoEx(hPipe, &ov);
                        CloseHandle(ov.hEvent);
                        CloseHandle(hPipe);
                        break;
                    }
                } else if (err != ERROR_PIPE_CONNECTED) {
                    CloseHandle(ov.hEvent);
                    CloseHandle(hPipe);
                    Sleep(100);
                    continue;
                }
            }
            CloseHandle(ov.hEvent);

            std::string req;
            if (ipc::read_pipe_frame(hPipe, req, stop_event_)) {
                std::string resp = handle_rpc_request(req, admin_only);
                ipc::write_pipe_frame(hPipe, resp);
            }
            FlushFileBuffers(hPipe);
            DisconnectNamedPipe(hPipe);
            CloseHandle(hPipe);
        }
    }

    std::string handle_rpc_request(const std::string& raw, bool admin_only) {
        json::Value req;
        if (!json::parse(raw, req) || !req.is_object()) {
            return R"({"ok":false,"error":"Invalid JSON"})";
        }
        std::string cmd = req.get_string("cmd");

        if (cmd == "GET_STATUS") {
            json::Object resp;
            resp["ok"] = true;
            resp["pcId"] = identity_.pc_id;
            resp["pcName"] = identity_.pc_name;
            resp["pcSignPub"] = crypto::base64url_encode(identity_.sign_pub_raw65);
            resp["lanPort"] = static_cast<int64_t>(cfg_.lan_port);
            resp["udpPort"] = static_cast<int64_t>(cfg_.udp_port);
            resp["lanClients"] = static_cast<int64_t>(lan_ws_.client_count());
            resp["relayUrl"] = cfg_.relay_url;
            resp["relayConnected"] = relay_ws_.is_connected();
            resp["relayPeerOnline"] = relay_peer_online_.load();
            resp["autoPromptOnLid"] = cfg_.auto_prompt_on_lid;
            resp["enableCredUi"] = cfg_.enable_cred_ui;

            json::Array ips;
            for (const auto& ip : net::get_local_ipv4_addresses()) ips.emplace_back(ip);
            resp["lanIps"] = std::move(ips);

            {
                std::lock_guard<std::mutex> lock(state_mu_);
                resp["paired"] = vault_.has_value();
                if (vault_) {
                    resp["phoneId"] = vault_->phone_id;
                    resp["phoneName"] = vault_->phone_name;
                    resp["pairedUser"] = vault_->domain.empty()
                        ? vault_->username
                        : (vault_->domain + "\\" + vault_->username);
                }
                resp["pairingActive"] = static_cast<bool>(pairing_) && steady_ms() < pairing_->expires_steady_ms;
                resp["lastTestResult"] = last_test_result_;
            }

            json::Array logs;
            for (const auto& line : Logger::instance().recent_lines(40)) logs.emplace_back(line);
            resp["logs"] = std::move(logs);
            return json::dump(json::Value(std::move(resp)));
        }

        if (cmd == "TRIGGER_TEST_UNLOCK") {
            std::lock_guard<std::mutex> lock(state_mu_);
            if (!vault_) return R"({"ok":false,"error":"No phone paired yet"})";
            last_test_result_ = "Waiting for fingerprint on phone...";
            if (!dispatch_challenge_locked("Dashboard test prompt", true)) {
                return R"({"ok":false,"error":"Failed to create unlock challenge"})";
            }
            return R"({"ok":true})";
        }

        if (cmd == "SIMULATE_LID_OPEN") {
#ifdef PULSEKEY_TESTING
            on_lid_state_changed(false);
            on_lid_state_changed(true);
            return R"({"ok":true})";
#else
            return R"({"ok":false,"error":"Not supported"})";
#endif
        }

        if (!admin_only) {
            return R"({"ok":false,"error":"Admin pipe required for modifying settings or pairing"})";
        }

        if (cmd == "SET_CONFIG") {
            std::string relay_url = normalize_relay_url(req.get_string("relayUrl", cfg_.relay_url));
            bool auto_lid = req.get_bool("autoPromptOnLid", cfg_.auto_prompt_on_lid);
            bool cred_ui = req.get_bool("enableCredUi", cfg_.enable_cred_ui);
            {
                std::lock_guard<std::mutex> lock(state_mu_);
                cfg_.relay_url = relay_url;
                cfg_.auto_prompt_on_lid = auto_lid;
                cfg_.enable_cred_ui = cred_ui;
                vault::save_config(cfg_, config_file());
            }
            relay_ws_.update_url(relay_url);
            PK_LOG_INFO("Updated config relayUrl=" + (relay_url.empty() ? "(empty)" : relay_url));
            return R"({"ok":true})";
        }

        if (cmd == "START_PAIRING") {
            std::string domain = req.get_string("domain");
            std::string username = req.get_string("username");
            std::string user_sid = req.get_string("userSid");
            std::string password = req.get_string("password");
            if (req.get("relayUrl") != nullptr) {
                std::string new_relay = normalize_relay_url(req.get_string("relayUrl"));
                if (new_relay != cfg_.relay_url) {
                    {
                        std::lock_guard<std::mutex> lock(state_mu_);
                        cfg_.relay_url = new_relay;
                        vault::save_config(cfg_, config_file());
                    }
                    relay_ws_.update_url(new_relay);
                    PK_LOG_INFO("Updated config relayUrl=" + (new_relay.empty() ? "(empty)" : new_relay));
                }
            }
            if (username.empty() || user_sid.empty() || password.empty()) {
                return R"({"ok":false,"error":"Missing Windows credentials"})";
            }
            if (!vault::verify_windows_password(domain, username, password)) {
#ifdef PULSEKEY_TESTING
                if (!req.get_bool("testSkipAuth", false)) {
                    crypto::secure_zero_str(password);
                    return R"({"ok":false,"error":"Windows password verification failed."})";
                }
#else
                crypto::secure_zero_str(password);
                return R"({"ok":false,"error":"Windows password verification (LogonUser) failed. Check your password or disable passwordless Windows Hello-only sign-in."})";
#endif
            }

            auto ps = std::make_unique<PairingSession>();
            ps->pair_id = "pair_" + crypto::random_hex(10);
            ps->pair_secret32 = crypto::random_bytes(32);
            ps->domain = domain;
            ps->username = username;
            ps->user_sid = user_sid;
            ps->password = std::move(password);
            ps->expires_steady_ms = steady_ms() + 600000; // 10 minutes

            json::Object qr;
            qr["v"] = 1;
            qr["pcId"] = identity_.pc_id;
            qr["pcName"] = identity_.pc_name;
            qr["pcSignPub"] = crypto::base64url_encode(identity_.sign_pub_raw65);
            qr["pairId"] = ps->pair_id;
            qr["pairSecret"] = crypto::base64url_encode(ps->pair_secret32);
            qr["lanPort"] = static_cast<int64_t>(cfg_.lan_port);
            qr["udpPort"] = static_cast<int64_t>(cfg_.udp_port);
            qr["relayUrl"] = cfg_.relay_url;
            json::Array ips;
            for (const auto& ip : net::get_local_ipv4_addresses()) ips.emplace_back(ip);
            qr["lanIps"] = std::move(ips);

            std::string qr_json = json::dump(json::Value(std::move(qr)));
            std::string qr_b64 = crypto::base64url_encode(std::vector<uint8_t>(qr_json.begin(), qr_json.end()));
            std::string pair_uri = "pulsekey://pair?d=" + qr_b64;

            {
                std::lock_guard<std::mutex> lock(state_mu_);
                pairing_ = std::move(ps);
            }
            send_relay_register();
            PK_LOG_INFO("Pairing session started for user=" + username + " valid=600s");

            json::Object resp;
            resp["ok"] = true;
            resp["pairUri"] = pair_uri;
            resp["expiresInSec"] = 600;
            return json::dump(json::Value(std::move(resp)));
        }

        if (cmd == "UNPAIR") {
            {
                std::lock_guard<std::mutex> lock(state_mu_);
                vault::delete_paired_vault(vault_file());
                vault_.reset();
                pairing_.reset();
                active_challenge_.reset();
            }
            send_relay_register();
            PK_LOG_INFO("Unpaired phone and removed vault");
            return R"({"ok":true})";
        }

        return R"({"ok":false,"error":"Unknown command"})";
    }

    void ticker_loop() {
        int tick = 0;
        while (running_) {
            if (WaitForSingleObject(stop_event_, 500) == WAIT_OBJECT_0) break;
            ++tick;
            if (tick % 40 == 0 && relay_ws_.is_connected()) {
                relay_ws_.send_text(R"({"type":"PING"})");
            }
            // Every 13 minutes (1560 ticks * 500ms), hit /health via HTTPS/HTTP so Render free tier stays warm
            if (tick % 1560 == 0) {
                std::string rurl = relay_ws_.current_url();
                if (!rurl.empty()) {
                    std::thread([rurl]() {
                        net::http_get_relay_health(rurl);
                    }).detach();
                }
            }
            std::lock_guard<std::mutex> lock(state_mu_);
            int64_t now = steady_ms();
            if (pairing_ && now > pairing_->expires_steady_ms) {
                pairing_.reset();
            }
            if (active_challenge_ && now > active_challenge_->expires_steady_ms) {
                crypto::secure_zero_vec(active_challenge_->eph_pc_priv_blob);
                active_challenge_.reset();
            }
            if (!pending_grant_json_.empty() && now > pending_grant_expires_ms_) {
                crypto::secure_zero_str(pending_grant_json_);
                pending_grant_expires_ms_ = 0;
            }
            // If lid recently opened and either LAN or Relay came online slightly later, deliver immediately!
            if (pending_unlock_deadline_ms_ > now && vault_) {
                if (!active_challenge_ && (relay_ws_.is_connected() || lan_ws_.client_count() > 0)) {
                    dispatch_challenge_locked(pending_unlock_reason_, false);
                } else if (active_challenge_) {
                    if (!active_challenge_->sent_over_relay && relay_ws_.is_connected()) {
                        if (relay_ws_.send_text(active_challenge_->signed_envelope_json)) {
                            active_challenge_->sent_over_relay = true;
                            PK_LOG_INFO("Delivered active challenge over newly ready Relay");
                        }
                    }
                    if (!active_challenge_->sent_over_lan && lan_ws_.client_count() > 0) {
                        lan_ws_.broadcast(active_challenge_->signed_envelope_json);
                        active_challenge_->sent_over_lan = true;
                        PK_LOG_INFO("Delivered active challenge over newly ready LAN");
                    }
                }
            }
        }
    }

    std::wstring custom_dir_;
    bool test_mode_ = false;
    std::wstring pipe_suffix_;
    HANDLE stop_event_ = nullptr;
    std::atomic<bool> running_{false};

    vault::AppConfig cfg_;
    vault::PcIdentity identity_;
    std::optional<vault::PairedVault> vault_;

    net::LanWebSocketServer lan_ws_;
    net::LanDiscoveryResponder lan_disc_;
    net::RelayWebSocketClient relay_ws_;

    std::mutex state_mu_;
    std::unique_ptr<PairingSession> pairing_;
    std::optional<ActiveChallenge> active_challenge_;
    std::set<uint64_t> lan_phone_conns_;
    std::atomic<bool> relay_peer_online_{false};
    std::string last_test_result_;

    std::atomic<bool> lid_open_{true};
    std::atomic<bool> session_locked_{false};
    int64_t last_auto_trigger_ms_ = 0;
    int64_t pending_unlock_deadline_ms_ = 0;
    std::string pending_unlock_reason_;
    std::string pending_grant_json_;
    int64_t pending_grant_expires_ms_ = 0;

    std::mutex unlock_pipes_mu_;
    std::vector<HANDLE> unlock_pipe_clients_;

    std::thread unlock_pipe_thread_;
    std::thread control_pipe_thread_;
    std::thread admin_pipe_thread_;
    std::thread ticker_thread_;
};

// ---------------- Windows SCM Service Entrypoints ----------------

SERVICE_STATUS_HANDLE g_svc_status_handle = nullptr;
SERVICE_STATUS g_svc_status{};
PulseKeyDaemon* g_daemon = nullptr;
HPOWERNOTIFY g_lid_notify = nullptr;
HPOWERNOTIFY g_disp_notify = nullptr;
HPOWERNOTIFY g_sess_disp_notify = nullptr;

void report_service_status(DWORD state, DWORD exit_code = NO_ERROR, DWORD wait_hint = 0) {
    static DWORD checkpoint = 1;
    g_svc_status.dwCurrentState = state;
    g_svc_status.dwWin32ExitCode = exit_code;
    g_svc_status.dwWaitHint = wait_hint;
    if (state == SERVICE_START_PENDING) {
        g_svc_status.dwControlsAccepted = 0;
    } else {
        g_svc_status.dwControlsAccepted =
            SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN |
            SERVICE_ACCEPT_POWEREVENT | SERVICE_ACCEPT_SESSIONCHANGE;
    }
    if (state == SERVICE_RUNNING || state == SERVICE_STOPPED) {
        g_svc_status.dwCheckPoint = 0;
    } else {
        g_svc_status.dwCheckPoint = checkpoint++;
    }
    if (g_svc_status_handle) {
        SetServiceStatus(g_svc_status_handle, &g_svc_status);
    }
}

DWORD WINAPI service_ctrl_handler(DWORD ctrl, DWORD event_type, LPVOID event_data, LPVOID) {
    switch (ctrl) {
        case SERVICE_CONTROL_STOP:
        case SERVICE_CONTROL_SHUTDOWN:
            report_service_status(SERVICE_STOP_PENDING, NO_ERROR, 3000);
            if (g_daemon) g_daemon->stop();
            return NO_ERROR;

        case SERVICE_CONTROL_SESSIONCHANGE:
            if (g_daemon) {
                if (event_type == WTS_SESSION_LOCK) g_daemon->on_session_lock();
                else if (event_type == WTS_SESSION_UNLOCK) g_daemon->on_session_unlock();
            }
            return NO_ERROR;

        case SERVICE_CONTROL_POWEREVENT:
            if (g_daemon) {
                if (event_type == PBT_APMRESUMESUSPEND || event_type == PBT_APMRESUMEAUTOMATIC) {
                    g_daemon->on_power_resume();
                } else if (event_type == PBT_POWERSETTINGCHANGE && event_data) {
                    auto* ps = reinterpret_cast<POWERBROADCAST_SETTING*>(event_data);
                    if (IsEqualGUID(ps->PowerSetting, GUID_LIDSWITCH_STATE_CHANGE) && ps->DataLength >= sizeof(DWORD)) {
                        DWORD state = *reinterpret_cast<const DWORD*>(ps->Data);
                        g_daemon->on_lid_state_changed(state != 0);
                    } else if ((IsEqualGUID(ps->PowerSetting, GUID_CONSOLE_DISPLAY_STATE) ||
                                IsEqualGUID(ps->PowerSetting, GUID_SESSION_DISPLAY_STATUS)) &&
                               ps->DataLength >= sizeof(DWORD)) {
                        DWORD state = *reinterpret_cast<const DWORD*>(ps->Data);
                        if (state == 1) g_daemon->on_display_on();
                    }
                }
            }
            return NO_ERROR;

        default:
            return NO_ERROR;
    }
}

void WINAPI service_main(DWORD, LPWSTR*) {
    g_svc_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_svc_status.dwServiceSpecificExitCode = 0;
    g_svc_status_handle = RegisterServiceCtrlHandlerExW(SERVICE_NAME, service_ctrl_handler, nullptr);
    if (!g_svc_status_handle) return;

    report_service_status(SERVICE_START_PENDING, NO_ERROR, 3000);

    PulseKeyDaemon daemon;
    g_daemon = &daemon;
    if (!daemon.start()) {
        g_daemon = nullptr;
        report_service_status(SERVICE_STOPPED, ERROR_SERVICE_SPECIFIC_ERROR);
        return;
    }

    g_lid_notify = RegisterPowerSettingNotification(
        g_svc_status_handle, &GUID_LIDSWITCH_STATE_CHANGE, DEVICE_NOTIFY_SERVICE_HANDLE);
    g_disp_notify = RegisterPowerSettingNotification(
        g_svc_status_handle, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_SERVICE_HANDLE);
    g_sess_disp_notify = RegisterPowerSettingNotification(
        g_svc_status_handle, &GUID_SESSION_DISPLAY_STATUS, DEVICE_NOTIFY_SERVICE_HANDLE);

    report_service_status(SERVICE_RUNNING);
    daemon.wait_until_stopped();

    if (g_lid_notify) UnregisterPowerSettingNotification(g_lid_notify);
    if (g_disp_notify) UnregisterPowerSettingNotification(g_disp_notify);
    if (g_sess_disp_notify) UnregisterPowerSettingNotification(g_sess_disp_notify);
    daemon.stop();
    g_daemon = nullptr;
    report_service_status(SERVICE_STOPPED);
}

BOOL WINAPI console_ctrl_handler(DWORD) {
    if (g_daemon) g_daemon->stop();
    return TRUE;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    bool console = false;
    bool test_mode = false;
    std::wstring data_dir;
    std::wstring pipe_suffix;
    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"--console") console = true;
        else if (arg == L"--test-mode") { console = true; test_mode = true; }
        else if (arg.rfind(L"--data-dir=", 0) == 0) data_dir = arg.substr(11);
        else if (arg.rfind(L"--pipe-suffix=", 0) == 0) pipe_suffix = arg.substr(14);
    }

    if (console) {
        PulseKeyDaemon daemon(data_dir, test_mode, pipe_suffix);
        g_daemon = &daemon;
        SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
        if (!daemon.start()) return 1;
        daemon.wait_until_stopped();
        daemon.stop();
        g_daemon = nullptr;
        return 0;
    }

    SERVICE_TABLE_ENTRYW table[] = {
        { const_cast<LPWSTR>(SERVICE_NAME), service_main },
        { nullptr, nullptr }
    };
    if (!StartServiceCtrlDispatcherW(table)) {
        // Fallback helpful message if launched interactively without --console
        return 1;
    }
    return 0;
}
