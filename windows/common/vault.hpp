#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pulsekey::vault {

inline constexpr uint16_t DEFAULT_LAN_PORT = 49820;
inline constexpr uint16_t DEFAULT_UDP_PORT = 49821;

struct AppConfig {
    std::string relay_url; // e.g. "wss://your-relay.onrender.com"
    uint16_t lan_port = DEFAULT_LAN_PORT;
    uint16_t udp_port = DEFAULT_UDP_PORT;
    bool auto_prompt_on_lid = true;
    bool enable_cred_ui = false;
    std::string last_phone_ip;
};

struct PcIdentity {
    std::string pc_id;
    std::string pc_name;
    std::vector<uint8_t> sign_pub_raw65;
    std::vector<uint8_t> sign_priv_blob;
};

struct PairedVault {
    std::string phone_id;
    std::string phone_name;
    std::vector<uint8_t> phone_sign_pub_raw65;
    std::string username;
    std::string domain;
    std::string user_sid;
    std::vector<uint8_t> cred_iv12;
    std::vector<uint8_t> cred_ciphertext;
};

struct DecryptedCredentials {
    std::string domain;
    std::string username;
    std::string password;
    ~DecryptedCredentials();
};

std::wstring data_dir();
std::wstring config_path();
std::wstring identity_path();
std::wstring vault_path();

bool ensure_data_dir_exists();
bool restrict_file_to_system_and_admins(const std::wstring& file_path);

AppConfig load_config(const std::wstring& custom_path = L"");
bool save_config(const AppConfig& cfg, const std::wstring& custom_path = L"");

std::optional<PcIdentity> load_or_create_pc_identity(const std::wstring& custom_path = L"");
std::optional<PcIdentity> load_pc_identity(const std::wstring& custom_path = L"");

bool save_paired_vault(
    const std::string& phone_id,
    const std::string& phone_name,
    const std::vector<uint8_t>& phone_sign_pub_raw65,
    const std::string& domain,
    const std::string& username,
    const std::string& user_sid,
    const std::string& windows_password,
    const std::vector<uint8_t>& k_unlock32,
    const std::wstring& custom_path = L"",
    bool restrict_acl = true);

std::optional<PairedVault> load_paired_vault(const std::wstring& custom_path = L"");
bool delete_paired_vault(const std::wstring& custom_path = L"");

std::optional<DecryptedCredentials> decrypt_vault_credentials(
    const PairedVault& v,
    const std::vector<uint8_t>& k_unlock32);

// UTF-8 / UTF-16 helpers & Windows user helpers
std::string wide_to_utf8(const std::wstring& w);
std::wstring utf8_to_wide(const std::string& s);
std::string get_computer_name_utf8();

struct WindowsUserInfo {
    std::string domain;
    std::string username;
    std::string sid;
};
std::optional<WindowsUserInfo> get_current_interactive_user();
bool verify_windows_password(const std::string& domain, const std::string& username, const std::string& password);

} // namespace pulsekey::vault
