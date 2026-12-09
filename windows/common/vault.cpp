#include "vault.hpp"
#include "crypto_cng.hpp"
#include "json.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <wtsapi32.h>

#include <filesystem>
#include <fstream>

namespace pulsekey::vault {

namespace {
constexpr const char* IDENTITY_ENTROPY = "PulseKeyIdentityV1";
constexpr const char* VAULT_ENTROPY = "PulseKeyVaultV1";

bool write_all_bytes(const std::wstring& path, const std::vector<uint8_t>& data) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    std::wstring tmp = path + L".tmp";
    {
        std::ofstream ofs(std::filesystem::path(tmp), std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!ofs) return false;
    }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

std::optional<std::vector<uint8_t>> read_all_bytes(const std::wstring& path) {
    std::ifstream ifs(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    if (!ifs) return std::nullopt;
    auto sz = ifs.tellg();
    if (sz < 0) return std::nullopt;
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (sz > 0 && !ifs.read(reinterpret_cast<char*>(buf.data()), sz)) {
        return std::nullopt;
    }
    return buf;
}
} // namespace

DecryptedCredentials::~DecryptedCredentials() {
    crypto::secure_zero_str(password);
}

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::wstring data_dir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"ProgramData", buf, MAX_PATH);
    std::wstring base = (n > 0 && n < MAX_PATH) ? std::wstring(buf) : L"C:\\ProgramData";
    return base + L"\\PulseKey";
}

std::wstring config_path() { return data_dir() + L"\\config.json"; }
std::wstring identity_path() { return data_dir() + L"\\pc_identity.dat"; }
std::wstring vault_path() { return data_dir() + L"\\vault.dat"; }

bool ensure_data_dir_exists() {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(data_dir()), ec);
    return !ec;
}

bool restrict_file_to_system_and_admins(const std::wstring& file_path) {
    PSECURITY_DESCRIPTOR pSD = nullptr;
    // Owner: SYSTEM, Protected DACL: Full control to SYSTEM (SY) and Builtin Admins (BA)
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;;GA;;;SY)(A;;GA;;;BA)",
            SDDL_REVISION_1, &pSD, nullptr)) {
        return false;
    }
    BOOL dacl_present = FALSE, dacl_defaulted = FALSE;
    PACL pDacl = nullptr;
    bool ok = false;
    if (GetSecurityDescriptorDacl(pSD, &dacl_present, &pDacl, &dacl_defaulted) && dacl_present) {
        DWORD res = SetNamedSecurityInfoW(
            const_cast<LPWSTR>(file_path.c_str()),
            SE_FILE_OBJECT,
            DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
            nullptr, nullptr, pDacl, nullptr);
        ok = (res == ERROR_SUCCESS);
    }
    LocalFree(pSD);
    return ok;
}

std::string get_computer_name_utf8() {
    wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1] = {};
    DWORD sz = MAX_COMPUTERNAME_LENGTH + 1;
    if (GetComputerNameW(buf, &sz)) {
        return wide_to_utf8(std::wstring(buf, sz));
    }
    return "Windows-Laptop";
}

AppConfig load_config(const std::wstring& custom_path) {
    AppConfig cfg;
    std::wstring p = custom_path.empty() ? config_path() : custom_path;
    auto raw = read_all_bytes(p);
    if (!raw) return cfg;
    std::string text(raw->begin(), raw->end());
    json::Value root;
    if (!json::parse(text, root) || !root.is_object()) return cfg;
    cfg.relay_url = root.get_string("relay_url", "");
    int64_t lp = root.get_int("lan_port", DEFAULT_LAN_PORT);
    int64_t up = root.get_int("udp_port", DEFAULT_UDP_PORT);
    if (lp > 1024 && lp <= 65535) cfg.lan_port = static_cast<uint16_t>(lp);
    if (up > 1024 && up <= 65535) cfg.udp_port = static_cast<uint16_t>(up);
    cfg.auto_prompt_on_lid = root.get_bool("auto_prompt_on_lid", true);
    cfg.enable_cred_ui = root.get_bool("enable_cred_ui", false);
    cfg.last_phone_ip = root.get_string("last_phone_ip", "");
    return cfg;
}

bool save_config(const AppConfig& cfg, const std::wstring& custom_path) {
    ensure_data_dir_exists();
    json::Object obj;
    obj["relay_url"] = cfg.relay_url;
    obj["lan_port"] = static_cast<int64_t>(cfg.lan_port);
    obj["udp_port"] = static_cast<int64_t>(cfg.udp_port);
    obj["auto_prompt_on_lid"] = cfg.auto_prompt_on_lid;
    obj["enable_cred_ui"] = cfg.enable_cred_ui;
    obj["last_phone_ip"] = cfg.last_phone_ip;
    std::string s = json::dump(json::Value(std::move(obj)));
    std::vector<uint8_t> bytes(s.begin(), s.end());
    std::wstring p = custom_path.empty() ? config_path() : custom_path;
    return write_all_bytes(p, bytes);
}

std::optional<PcIdentity> load_pc_identity(const std::wstring& custom_path) {
    std::wstring p = custom_path.empty() ? identity_path() : custom_path;
    auto enc = read_all_bytes(p);
    if (!enc) return std::nullopt;
    auto dec = crypto::dpapi_unprotect_machine(*enc, IDENTITY_ENTROPY);
    if (!dec) return std::nullopt;
    std::string text(dec->begin(), dec->end());
    crypto::secure_zero_vec(*dec);

    json::Value root;
    bool parsed = json::parse(text, root);
    crypto::secure_zero_str(text);
    if (!parsed || !root.is_object()) return std::nullopt;

    auto pub = crypto::base64url_decode(root.get_string("pc_sign_pub"));
    auto priv = crypto::base64url_decode(root.get_string("pc_sign_priv"));
    if (!pub || !priv || pub->size() != 65) return std::nullopt;

    PcIdentity id;
    id.pc_id = root.get_string("pc_id");
    id.pc_name = root.get_string("pc_name", get_computer_name_utf8());
    id.sign_pub_raw65 = std::move(*pub);
    id.sign_priv_blob = std::move(*priv);
    if (id.pc_id.empty()) return std::nullopt;
    return id;
}

std::optional<PcIdentity> load_or_create_pc_identity(const std::wstring& custom_path) {
    if (auto existing = load_pc_identity(custom_path)) {
        return existing;
    }
    auto kp = crypto::generate_ecdsa_p256();
    if (!kp) return std::nullopt;

    PcIdentity id;
    id.pc_id = "pc_" + crypto::random_hex(12);
    id.pc_name = get_computer_name_utf8();
    id.sign_pub_raw65 = kp->pub_raw65;
    id.sign_priv_blob = kp->priv_bcrypt_blob;

    json::Object obj;
    obj["pc_id"] = id.pc_id;
    obj["pc_name"] = id.pc_name;
    obj["pc_sign_pub"] = crypto::base64url_encode(id.sign_pub_raw65);
    obj["pc_sign_priv"] = crypto::base64url_encode(id.sign_priv_blob);

    std::string plain = json::dump(json::Value(std::move(obj)));
    std::vector<uint8_t> plain_bytes(plain.begin(), plain.end());
    crypto::secure_zero_str(plain);

    auto enc = crypto::dpapi_protect_machine(plain_bytes, IDENTITY_ENTROPY);
    crypto::secure_zero_vec(plain_bytes);
    if (!enc) return std::nullopt;

    std::wstring p = custom_path.empty() ? identity_path() : custom_path;
    ensure_data_dir_exists();
    if (!write_all_bytes(p, *enc)) return std::nullopt;
    restrict_file_to_system_and_admins(p);
    return id;
}

bool save_paired_vault(
    const std::string& phone_id,
    const std::string& phone_name,
    const std::vector<uint8_t>& phone_sign_pub_raw65,
    const std::string& domain,
    const std::string& username,
    const std::string& user_sid,
    const std::string& windows_password,
    const std::vector<uint8_t>& k_unlock32,
    const std::wstring& custom_path,
    bool restrict_acl) {
    if (k_unlock32.size() != 32 || phone_sign_pub_raw65.size() != 65 || username.empty() || user_sid.empty()) {
        return false;
    }

    json::Object secret_obj;
    secret_obj["domain"] = domain;
    secret_obj["username"] = username;
    secret_obj["password"] = windows_password;
    std::string secret_json = json::dump(json::Value(std::move(secret_obj)));
    std::vector<uint8_t> secret_bytes(secret_json.begin(), secret_json.end());
    crypto::secure_zero_str(secret_json);

    std::vector<uint8_t> iv12 = crypto::random_bytes(12);
    std::vector<uint8_t> aad(user_sid.begin(), user_sid.end());
    auto ct = crypto::aes_gcm_encrypt(k_unlock32, iv12, aad, secret_bytes);
    crypto::secure_zero_vec(secret_bytes);
    if (!ct) return false;

    json::Object vault_obj;
    vault_obj["phone_id"] = phone_id;
    vault_obj["phone_name"] = phone_name;
    vault_obj["phone_sign_pub"] = crypto::base64url_encode(phone_sign_pub_raw65);
    vault_obj["username"] = username;
    vault_obj["domain"] = domain;
    vault_obj["user_sid"] = user_sid;
    vault_obj["cred_iv"] = crypto::base64url_encode(iv12);
    vault_obj["cred_ct"] = crypto::base64url_encode(*ct);

    std::string vault_json = json::dump(json::Value(std::move(vault_obj)));
    std::vector<uint8_t> vault_bytes(vault_json.begin(), vault_json.end());
    crypto::secure_zero_str(vault_json);

    auto dpapi_blob = crypto::dpapi_protect_machine(vault_bytes, VAULT_ENTROPY);
    crypto::secure_zero_vec(vault_bytes);
    if (!dpapi_blob) return false;

    std::wstring p = custom_path.empty() ? vault_path() : custom_path;
    ensure_data_dir_exists();
    if (!write_all_bytes(p, *dpapi_blob)) return false;
    if (restrict_acl) restrict_file_to_system_and_admins(p);
    return true;
}

std::optional<PairedVault> load_paired_vault(const std::wstring& custom_path) {
    std::wstring p = custom_path.empty() ? vault_path() : custom_path;
    auto enc = read_all_bytes(p);
    if (!enc) return std::nullopt;
    auto dec = crypto::dpapi_unprotect_machine(*enc, VAULT_ENTROPY);
    if (!dec) return std::nullopt;
    std::string text(dec->begin(), dec->end());
    crypto::secure_zero_vec(*dec);

    json::Value root;
    bool parsed = json::parse(text, root);
    crypto::secure_zero_str(text);
    if (!parsed || !root.is_object()) return std::nullopt;

    auto pub = crypto::base64url_decode(root.get_string("phone_sign_pub"));
    auto iv = crypto::base64url_decode(root.get_string("cred_iv"));
    auto ct = crypto::base64url_decode(root.get_string("cred_ct"));
    if (!pub || !iv || !ct || pub->size() != 65 || iv->size() != 12) return std::nullopt;

    PairedVault v;
    v.phone_id = root.get_string("phone_id");
    v.phone_name = root.get_string("phone_name");
    v.phone_sign_pub_raw65 = std::move(*pub);
    v.username = root.get_string("username");
    v.domain = root.get_string("domain");
    v.user_sid = root.get_string("user_sid");
    v.cred_iv12 = std::move(*iv);
    v.cred_ciphertext = std::move(*ct);
    if (v.phone_id.empty() || v.username.empty() || v.user_sid.empty()) return std::nullopt;
    return v;
}

bool delete_paired_vault(const std::wstring& custom_path) {
    std::wstring p = custom_path.empty() ? vault_path() : custom_path;
    std::error_code ec;
    return std::filesystem::remove(std::filesystem::path(p), ec);
}

std::optional<DecryptedCredentials> decrypt_vault_credentials(
    const PairedVault& v,
    const std::vector<uint8_t>& k_unlock32) {
    if (k_unlock32.size() != 32) return std::nullopt;
    std::vector<uint8_t> aad(v.user_sid.begin(), v.user_sid.end());
    auto plain = crypto::aes_gcm_decrypt(k_unlock32, v.cred_iv12, aad, v.cred_ciphertext);
    if (!plain) return std::nullopt;

    std::string text(plain->begin(), plain->end());
    crypto::secure_zero_vec(*plain);

    json::Value root;
    bool parsed = json::parse(text, root);
    crypto::secure_zero_str(text);
    if (!parsed || !root.is_object()) return std::nullopt;

    DecryptedCredentials creds;
    creds.domain = root.get_string("domain");
    creds.username = root.get_string("username");
    creds.password = root.get_string("password");
    if (creds.username.empty()) return std::nullopt;
    return creds;
}

std::optional<WindowsUserInfo> get_current_interactive_user() {
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        return std::nullopt;
    }
    DWORD sz = 0;
    GetTokenInformation(hToken, TokenUser, nullptr, 0, &sz);
    std::vector<uint8_t> buf(sz);
    std::optional<WindowsUserInfo> out;
    if (GetTokenInformation(hToken, TokenUser, buf.data(), sz, &sz)) {
        auto* tu = reinterpret_cast<TOKEN_USER*>(buf.data());
        LPWSTR sid_str = nullptr;
        if (ConvertSidToStringSidW(tu->User.Sid, &sid_str)) {
            wchar_t name[256] = {}, domain[256] = {};
            DWORD name_sz = 256, dom_sz = 256;
            SID_NAME_USE use = SidTypeUnknown;
            if (LookupAccountSidW(nullptr, tu->User.Sid, name, &name_sz, domain, &dom_sz, &use)) {
                WindowsUserInfo info;
                info.sid = wide_to_utf8(sid_str);
                info.username = wide_to_utf8(name);
                info.domain = wide_to_utf8(domain);
                out = std::move(info);
            }
            LocalFree(sid_str);
        }
    }
    CloseHandle(hToken);
    return out;
}

bool verify_windows_password(const std::string& domain, const std::string& username, const std::string& password) {
    std::wstring wuser = utf8_to_wide(username);
    std::wstring wdom = utf8_to_wide(domain.empty() ? "." : domain);
    std::wstring wpass = utf8_to_wide(password);
    HANDLE hTok = nullptr;
    BOOL ok = LogonUserW(wuser.c_str(), wdom.c_str(), wpass.c_str(),
                         LOGON32_LOGON_INTERACTIVE, LOGON32_PROVIDER_DEFAULT, &hTok);
    if (!ok) {
        // Fallback try network logon or computer name domain
        ok = LogonUserW(wuser.c_str(), nullptr, wpass.c_str(),
                        LOGON32_LOGON_NETWORK, LOGON32_PROVIDER_DEFAULT, &hTok);
    }
    if (!wpass.empty()) {
        SecureZeroMemory(wpass.data(), wpass.size() * sizeof(wchar_t));
    }
    if (ok && hTok) {
        CloseHandle(hTok);
        return true;
    }
    return false;
}

} // namespace pulsekey::vault
