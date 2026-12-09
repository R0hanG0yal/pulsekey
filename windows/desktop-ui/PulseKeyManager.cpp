#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <sddl.h>
#include <shlobj.h>

#include "../common/crypto_cng.hpp"
#include "../common/ipc_pipe.hpp"
#include "../common/json.hpp"
#include "../common/vault.hpp"
#include "dashboard_html.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace pulsekey;

namespace {

constexpr const wchar_t* SERVICE_NAME = L"PulseKeyService";
constexpr const wchar_t* CRED_CLSID_STR = L"{9F4E7A21-6C3D-4B89-A2E1-7C1D4E9B2A10}";
constexpr const wchar_t* INSTALL_DIR = L"C:\\Program Files\\PulseKey";
constexpr UINT WM_TRAY_ICON = WM_APP + 101;
constexpr UINT ID_TRAY_OPEN = 1001;
constexpr UINT ID_TRAY_TEST = 1002;
constexpr UINT ID_TRAY_INSTALL = 1003;
constexpr UINT ID_TRAY_EXIT = 1004;

UINT g_wm_show_dashboard = 0;
HWND g_hwnd = nullptr;
std::string g_dashboard_url;
std::string g_csrf_token;
std::atomic<bool> g_running{true};

bool is_process_elevated() {
    BOOL is_admin = FALSE;
    SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
    PSID admin_group = nullptr;
    if (AllocateAndInitializeSid(&nt_auth, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &admin_group)) {
        CheckTokenMembership(nullptr, admin_group, &is_admin);
        FreeSid(admin_group);
    }
    return is_admin == TRUE;
}

std::wstring get_self_exe_path() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return buf;
}

bool is_service_running() {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE svc = OpenServiceW(scm, SERVICE_NAME, SERVICE_QUERY_STATUS);
    bool running = false;
    if (svc) {
        SERVICE_STATUS_PROCESS ssp{};
        DWORD needed = 0;
        if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed)) {
            running = (ssp.dwCurrentState == SERVICE_RUNNING);
        }
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
    return running;
}

bool is_cred_provider_registered() {
    std::wstring key = std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Authentication\\Credential Providers\\") + CRED_CLSID_STR;
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        RegCloseKey(hKey);
        return true;
    }
    return false;
}

int run_cmd_silent(const std::wstring& exe, const std::wstring& args) {
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei)) return -1;
    DWORD code = 1;
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 30000);
        GetExitCodeProcess(sei.hProcess, &code);
        CloseHandle(sei.hProcess);
    }
    return static_cast<int>(code);
}

bool call_dll_register(const std::wstring& dll_path, bool reg) {
    HMODULE hMod = LoadLibraryW(dll_path.c_str());
    if (!hMod) return false;
    using Fn = HRESULT(__stdcall*)();
    auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(hMod, reg ? "DllRegisterServer" : "DllUnregisterServer")));
    HRESULT hr = fn ? fn() : E_FAIL;
    FreeLibrary(hMod);
    return SUCCEEDED(hr);
}

bool stop_and_wait_service(SC_HANDLE scm) {
    SC_HANDLE svc = OpenServiceW(scm, SERVICE_NAME, SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!svc) return true;
    SERVICE_STATUS st{};
    ControlService(svc, SERVICE_CONTROL_STOP, &st);
    for (int i = 0; i < 30; ++i) {
        SERVICE_STATUS_PROCESS ssp{};
        DWORD needed = 0;
        if (!QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed)) break;
        if (ssp.dwCurrentState == SERVICE_STOPPED) break;
        Sleep(250);
    }
    CloseServiceHandle(svc);
    return true;
}

bool perform_elevated_install(const std::wstring& src_dir, std::string& error_out) {
    std::error_code ec;
    std::filesystem::path dst(INSTALL_DIR);
    std::filesystem::create_directories(dst, ec);
    if (ec) {
        error_out = "Failed to create C:\\Program Files\\PulseKey";
        return false;
    }

    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (!scm) {
        error_out = "Failed to open Service Control Manager (admin required)";
        return false;
    }
    stop_and_wait_service(scm);

    // Copy binaries if installing from build/release directory (using MoveFileEx rename if locked in-use)
    std::filesystem::path src(src_dir);
    for (const wchar_t* name : { L"PulseKeyCredProvider.dll", L"PulseKeyService.exe", L"PulseKeyManager.exe" }) {
        std::filesystem::path from = src / name;
        std::filesystem::path to = dst / name;
        if (std::filesystem::exists(from, ec)) {
            std::error_code eq_ec;
            if (!std::filesystem::equivalent(from, to, eq_ec)) {
                if (!CopyFileW(from.c_str(), to.c_str(), FALSE)) {
                    std::wstring old_bak = to.wstring() + L".old";
                    MoveFileExW(to.c_str(), old_bak.c_str(), MOVEFILE_REPLACE_EXISTING);
                    MoveFileExW(old_bak.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
                    if (!CopyFileW(from.c_str(), to.c_str(), FALSE)) {
                        error_out = "Failed to copy " + vault::wide_to_utf8(name) + " (error " + std::to_string(GetLastError()) + ")";
                        CloseServiceHandle(scm);
                        return false;
                    }
                }
            }
        }
    }

    std::wstring dll_dst = (dst / L"PulseKeyCredProvider.dll").wstring();
    std::wstring svc_dst = (dst / L"PulseKeyService.exe").wstring();
    std::wstring mgr_dst = (dst / L"PulseKeyManager.exe").wstring();

    if (!std::filesystem::exists(dll_dst, ec) || !std::filesystem::exists(svc_dst, ec)) {
        error_out = "Missing PulseKeyCredProvider.dll or PulseKeyService.exe in source folder";
        CloseServiceHandle(scm);
        return false;
    }

    if (!call_dll_register(dll_dst, true)) {
        error_out = "Failed to register Credential Provider COM DLL";
        CloseServiceHandle(scm);
        return false;
    }

    std::wstring quoted_svc = L"\"" + svc_dst + L"\"";
    SC_HANDLE svc = OpenServiceW(scm, SERVICE_NAME, SERVICE_ALL_ACCESS);
    if (!svc) {
        svc = CreateServiceW(
            scm,
            SERVICE_NAME,
            L"PulseKey Remote Fingerprint Unlock",
            SERVICE_ALL_ACCESS,
            SERVICE_WIN32_OWN_PROCESS,
            SERVICE_AUTO_START,
            SERVICE_ERROR_NORMAL,
            quoted_svc.c_str(),
            nullptr, nullptr, nullptr, nullptr, nullptr);
    } else {
        ChangeServiceConfigW(
            svc,
            SERVICE_WIN32_OWN_PROCESS,
            SERVICE_AUTO_START,
            SERVICE_ERROR_NORMAL,
            quoted_svc.c_str(),
            nullptr, nullptr, nullptr, nullptr, nullptr,
            L"PulseKey Remote Fingerprint Unlock");
    }

    if (!svc) {
        error_out = "CreateServiceW failed: " + std::to_string(GetLastError());
        CloseServiceHandle(scm);
        return false;
    }

    SERVICE_DESCRIPTIONW desc{ const_cast<LPWSTR>(L"Enables automatic laptop unlock via paired phone fingerprint over LAN and Internet Relay.") };
    ChangeServiceConfig2W(svc, SERVICE_CONFIG_DESCRIPTION, &desc);

    SC_ACTION actions[3] = {
        { SC_ACTION_RESTART, 2000 },
        { SC_ACTION_RESTART, 2000 },
        { SC_ACTION_RESTART, 5000 }
    };
    SERVICE_FAILURE_ACTIONSW sfa{};
    sfa.dwResetPeriod = 86400;
    sfa.cActions = 3;
    sfa.lpsaActions = actions;
    ChangeServiceConfig2W(svc, SERVICE_CONFIG_FAILURE_ACTIONS, &sfa);

    BOOL started = StartServiceW(svc, 0, nullptr);
    DWORD start_err = GetLastError();
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    if (!started && start_err != ERROR_SERVICE_ALREADY_RUNNING) {
        error_out = "Failed to start PulseKeyService: " + std::to_string(start_err);
        return false;
    }

    // Configure Windows Firewall for LAN WebSocket & UDP discovery
    run_cmd_silent(L"netsh.exe", L"advfirewall firewall delete rule name=\"PulseKey LAN TCP\"");
    run_cmd_silent(L"netsh.exe", L"advfirewall firewall delete rule name=\"PulseKey LAN UDP\"");
    run_cmd_silent(L"netsh.exe",
                   L"advfirewall firewall add rule name=\"PulseKey LAN TCP\" dir=in action=allow program=\"" +
                   svc_dst + L"\" protocol=TCP localport=49820 profile=any");
    run_cmd_silent(L"netsh.exe",
                   L"advfirewall firewall add rule name=\"PulseKey LAN UDP\" dir=in action=allow program=\"" +
                   svc_dst + L"\" protocol=UDP localport=49821 profile=any");

    // Auto-start tray manager on login
    HKEY hRun = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_WRITE, &hRun) == ERROR_SUCCESS) {
        std::wstring cmd = L"\"" + mgr_dst + L"\" --tray";
        RegSetValueExW(hRun, L"PulseKeyManager", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(cmd.c_str()),
                       static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(hRun);
    }

    return true;
}

bool perform_elevated_uninstall(std::string& error_out) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (scm) {
        stop_and_wait_service(scm);
        SC_HANDLE svc = OpenServiceW(scm, SERVICE_NAME, DELETE);
        if (svc) {
            DeleteService(svc);
            CloseServiceHandle(svc);
        }
        CloseServiceHandle(scm);
    }

    std::wstring dll_dst = std::wstring(INSTALL_DIR) + L"\\PulseKeyCredProvider.dll";
    if (!call_dll_register(dll_dst, false)) {
        // Directly remove registry keys as fallback
        std::wstring clsid_key = std::wstring(L"CLSID\\") + CRED_CLSID_STR;
        std::wstring cred_key = std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Authentication\\Credential Providers\\") + CRED_CLSID_STR;
        RegDeleteTreeW(HKEY_CLASSES_ROOT, clsid_key.c_str());
        RegDeleteTreeW(HKEY_LOCAL_MACHINE, cred_key.c_str());
    }

    run_cmd_silent(L"netsh.exe", L"advfirewall firewall delete rule name=\"PulseKey LAN TCP\"");
    run_cmd_silent(L"netsh.exe", L"advfirewall firewall delete rule name=\"PulseKey LAN UDP\"");

    HKEY hRun = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_WRITE, &hRun) == ERROR_SUCCESS) {
        RegDeleteValueW(hRun, L"PulseKeyManager");
        RegCloseKey(hRun);
    }
    (void)error_out;
    return true;
}

bool run_elevated_self(const std::wstring& args) {
    std::wstring self = get_self_exe_path();
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei)) {
        return false;
    }
    DWORD code = 1;
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 60000);
        GetExitCodeProcess(sei.hProcess, &code);
        CloseHandle(sei.hProcess);
    }
    return code == 0;
}

std::string call_admin_pipe_with_uac(const std::string& req_json) {
    std::string resp;
    if (is_process_elevated()) {
        if (ipc::call_pipe_rpc(ipc::ADMIN_PIPE_NAME, req_json, resp, 5000)) {
            return resp;
        }
        return R"({"ok":false,"error":"PulseKeyService is not running. Install/start it first."})";
    }

    // Create a one-shot named pipe restricted to SYSTEM, Admins, and current user SID
    auto user = vault::get_current_interactive_user();
    std::wstring sddl = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)";
    if (user && !user->sid.empty()) {
        sddl += L"(A;;GA;;;" + vault::utf8_to_wide(user->sid) + L")";
    }
    std::wstring bridge_name = L"\\\\.\\pipe\\PulseKeyElevate_" + vault::utf8_to_wide(crypto::random_hex(8));
    HANDLE hBridge = ipc::create_secure_named_pipe(bridge_name.c_str(), sddl.c_str(), 1);
    if (hBridge == INVALID_HANDLE_VALUE) {
        return R"({"ok":false,"error":"Failed to create UAC elevation bridge pipe"})";
    }

    std::wstring self = get_self_exe_path();
    std::wstring args = L"--elevated-pipe-bridge=\"" + bridge_name + L"\"";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExW(&sei)) {
        CloseHandle(hBridge);
        return R"({"ok":false,"error":"Administrator permission (UAC) was cancelled."})";
    }

    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    BOOL conn = ConnectNamedPipe(hBridge, &ov);
    bool connected = false;
    if (conn || GetLastError() == ERROR_PIPE_CONNECTED) {
        connected = true;
    } else if (GetLastError() == ERROR_IO_PENDING) {
        HANDLE waits[2] = { ov.hEvent, sei.hProcess };
        DWORD w = WaitForMultipleObjects(sei.hProcess ? 2 : 1, waits, FALSE, 30000);
        if (w == WAIT_OBJECT_0) {
            DWORD dummy = 0;
            connected = GetOverlappedResult(hBridge, &ov, &dummy, FALSE) != 0;
        }
    }
    CloseHandle(ov.hEvent);

    if (connected) {
        if (ipc::write_pipe_frame(hBridge, req_json)) {
            ipc::read_pipe_frame(hBridge, resp);
        }
    }
    DisconnectNamedPipe(hBridge);
    CloseHandle(hBridge);
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 5000);
        CloseHandle(sei.hProcess);
    }
    return resp.empty() ? R"JSON({"ok":false,"error":"Admin bridge failed (is PulseKeyService running?)"})JSON" : resp;
}

// ---------------- Local HTTP Dashboard Server ----------------

std::string url_decode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int v = 0;
            if (sscanf(s.substr(i + 1, 2).c_str(), "%x", &v) == 1) {
                out.push_back(static_cast<char>(v));
                i += 2;
                continue;
            }
        } else if (s[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

void send_http_response(SOCKET s, int code, const std::string& content_type, const std::string& body) {
    std::string status = (code == 200) ? "200 OK" : (code == 403 ? "403 Forbidden" : "404 Not Found");
    std::string hdr =
        "HTTP/1.1 " + status + "\r\n"
        "Content-Type: " + content_type + "\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n";
    std::string full = hdr + body;
    size_t sent = 0;
    while (sent < full.size()) {
        int r = ::send(s, full.data() + sent, static_cast<int>(full.size() - sent), 0);
        if (r <= 0) break;
        sent += static_cast<size_t>(r);
    }
}

void append_system_metrics(json::Object& out) {
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) {
        double total_gb = static_cast<double>(mem.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0);
        double used_gb = static_cast<double>(mem.ullTotalPhys - mem.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0);
        char buf1[32], buf2[32];
        std::snprintf(buf1, sizeof(buf1), "%.1f GB", used_gb);
        std::snprintf(buf2, sizeof(buf2), "of %.0f GB", total_gb);
        out["ramUsedLabel"] = std::string(buf1);
        out["ramTotalLabel"] = std::string(buf2);
        out["ramPct"] = static_cast<int64_t>(mem.dwMemoryLoad);
    }

    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) {
        if (sps.BatteryLifePercent <= 100) {
            out["batteryPct"] = static_cast<int64_t>(sps.BatteryLifePercent);
        }
        out["acOnline"] = (sps.ACLineStatus == 1);
    }

    FILETIME ft_idle{}, ft_kernel{}, ft_user{};
    if (GetSystemTimes(&ft_idle, &ft_kernel, &ft_user)) {
        auto to_u64 = [](const FILETIME& ft) -> uint64_t {
            return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
        };
        static std::mutex cpu_mu;
        static uint64_t prev_idle = 0, prev_total = 0;
        static int last_cpu = 4;
        uint64_t idle = to_u64(ft_idle);
        uint64_t total = to_u64(ft_kernel) + to_u64(ft_user);
        std::lock_guard<std::mutex> lk(cpu_mu);
        if (prev_total > 0 && total > prev_total) {
            uint64_t dt = total - prev_total;
            uint64_t di = (idle >= prev_idle) ? (idle - prev_idle) : 0;
            int pct = static_cast<int>(100ULL - (di * 100ULL) / dt);
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            last_cpu = pct;
        }
        prev_idle = idle;
        prev_total = total;
        out["cpuPct"] = static_cast<int64_t>(last_cpu);
    }
}

std::string handle_api_request(const std::string& method, const std::string& path, const std::string& body) {
    if (method == "GET" && path == "/api/status") {
        std::string rpc_resp;
        json::Object out;
        if (ipc::call_pipe_rpc(ipc::CONTROL_PIPE_NAME, R"({"cmd":"GET_STATUS"})", rpc_resp, 1000)) {
            json::Value v;
            if (json::parse(rpc_resp, v) && v.is_object()) {
                out = *v.as_object();
            }
        }
        out["serviceRunning"] = is_service_running();
        out["credProviderRegistered"] = is_cred_provider_registered();
        append_system_metrics(out);
        if (auto u = vault::get_current_interactive_user()) {
            json::Object uo;
            uo["domain"] = u->domain;
            uo["username"] = u->username;
            uo["sid"] = u->sid;
            out["currentUser"] = json::Value(std::move(uo));
        }
        return json::dump(json::Value(std::move(out)));
    }

    if (method == "POST" && path == "/api/install") {
        std::wstring self_dir = std::filesystem::path(get_self_exe_path()).parent_path().wstring();
        bool ok = false;
        std::string err;
        if (is_process_elevated()) {
            ok = perform_elevated_install(self_dir, err);
        } else {
            ok = run_elevated_self(L"--elevated-install=\"" + self_dir + L"\"");
            if (!ok) err = "Elevated installation failed or was cancelled.";
        }
        json::Object o;
        o["ok"] = ok;
        if (!ok) o["error"] = err;
        return json::dump(json::Value(std::move(o)));
    }

    if (method == "POST" && path == "/api/uninstall") {
        bool ok = false;
        std::string err;
        if (is_process_elevated()) {
            ok = perform_elevated_uninstall(err);
        } else {
            ok = run_elevated_self(L"--elevated-uninstall");
            if (!ok) err = "Elevated uninstallation failed or was cancelled.";
        }
        json::Object o;
        o["ok"] = ok;
        if (!ok) o["error"] = err;
        return json::dump(json::Value(std::move(o)));
    }

    if (method == "POST" && path == "/api/config") {
        json::Value req;
        if (!json::parse(body, req) || !req.is_object()) return R"({"ok":false,"error":"Invalid JSON"})";
        json::Object rpc;
        rpc["cmd"] = "SET_CONFIG";
        rpc["relayUrl"] = req.get_string("relayUrl");
        rpc["autoPromptOnLid"] = req.get_bool("autoPromptOnLid", true);
        rpc["enableCredUi"] = req.get_bool("enableCredUi", false);
        return call_admin_pipe_with_uac(json::dump(json::Value(std::move(rpc))));
    }

    if (method == "POST" && path == "/api/pair/start") {
        json::Value req;
        if (!json::parse(body, req) || !req.is_object()) return R"({"ok":false,"error":"Invalid JSON"})";
        auto u = vault::get_current_interactive_user();
        if (!u) return R"({"ok":false,"error":"Unable to detect current Windows user SID"})";

        std::string pwd = req.get_string("password");
        if (pwd.empty()) return R"({"ok":false,"error":"Password cannot be empty"})";

        json::Object rpc;
        rpc["cmd"] = "START_PAIRING";
        rpc["domain"] = u->domain;
        rpc["username"] = u->username;
        rpc["userSid"] = u->sid;
        rpc["password"] = std::move(pwd);
        if (req.get("relayUrl") != nullptr) {
            rpc["relayUrl"] = req.get_string("relayUrl");
        }
        std::string payload = json::dump(json::Value(std::move(rpc)));
        std::string resp = call_admin_pipe_with_uac(payload);
        crypto::secure_zero_str(payload);
        return resp;
    }

    if (method == "POST" && path == "/api/unpair") {
        return call_admin_pipe_with_uac(R"({"cmd":"UNPAIR"})");
    }

    if (method == "POST" && path == "/api/test-unlock") {
        std::string resp;
        if (ipc::call_pipe_rpc(ipc::CONTROL_PIPE_NAME, R"({"cmd":"TRIGGER_TEST_UNLOCK"})", resp, 3000)) {
            return resp;
        }
        return R"({"ok":false,"error":"PulseKeyService is not running"})";
    }

    if (method == "POST" && path == "/api/lock-pc") {
        if (LockWorkStation()) {
            return R"({"ok":true})";
        }
        return R"({"ok":false,"error":"LockWorkStation failed"})";
    }

    return R"({"ok":false,"error":"Not found"})";
}

void handle_http_client(SOCKET cs) {
    DWORD timeout = 5000;
    setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));

    std::string raw;
    char buf[4096];
    size_t hdr_end = std::string::npos;
    int content_len = 0;

    while (raw.size() < 256 * 1024) {
        int r = ::recv(cs, buf, sizeof(buf), 0);
        if (r <= 0) break;
        raw.append(buf, static_cast<size_t>(r));
        if (hdr_end == std::string::npos) {
            hdr_end = raw.find("\r\n\r\n");
            if (hdr_end != std::string::npos) {
                std::string hdrs = raw.substr(0, hdr_end);
                size_t cl_pos = hdrs.find("Content-Length:");
                if (cl_pos == std::string::npos) cl_pos = hdrs.find("content-length:");
                if (cl_pos != std::string::npos) {
                    content_len = std::atoi(hdrs.c_str() + cl_pos + 15);
                    if (content_len < 0) content_len = 0;
                }
                if (raw.size() >= hdr_end + 4 + static_cast<size_t>(content_len)) break;
            }
        } else if (raw.size() >= hdr_end + 4 + static_cast<size_t>(content_len)) {
            break;
        }
    }

    if (hdr_end == std::string::npos) {
        closesocket(cs);
        return;
    }

    std::string req_line_end_hdr = raw.substr(0, hdr_end);
    size_t first_eol = req_line_end_hdr.find("\r\n");
    std::string req_line = req_line_end_hdr.substr(0, first_eol);
    size_t sp1 = req_line.find(' ');
    size_t sp2 = (sp1 == std::string::npos) ? std::string::npos : req_line.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos) {
        closesocket(cs);
        return;
    }

    std::string method = req_line.substr(0, sp1);
    std::string full_target = req_line.substr(sp1 + 1, sp2 - sp1 - 1);
    std::string body = raw.substr(hdr_end + 4, static_cast<size_t>(content_len));
    crypto::secure_zero_str(raw);

    std::string path = full_target;
    std::string query_token;
    size_t q = full_target.find('?');
    if (q != std::string::npos) {
        path = full_target.substr(0, q);
        std::string qs = full_target.substr(q + 1);
        size_t tp = qs.find("token=");
        if (tp != std::string::npos) {
            size_t amp = qs.find('&', tp);
            query_token = url_decode(qs.substr(tp + 6, amp == std::string::npos ? std::string::npos : amp - (tp + 6)));
        }
    }

    std::string hdr_token;
    size_t ht = req_line_end_hdr.find("X-PulseKey-Token:");
    if (ht == std::string::npos) ht = req_line_end_hdr.find("x-pulsekey-token:");
    if (ht != std::string::npos) {
        size_t eol = req_line_end_hdr.find("\r\n", ht);
        hdr_token = req_line_end_hdr.substr(ht + 17, eol == std::string::npos ? std::string::npos : eol - (ht + 17));
        while (!hdr_token.empty() && (hdr_token.front() == ' ' || hdr_token.front() == '\t')) hdr_token.erase(hdr_token.begin());
    }

    if (method == "GET" && path == "/") {
        send_http_response(cs, 200, "text/html; charset=utf-8", ui::DASHBOARD_HTML);
    } else if (path.rfind("/api/", 0) == 0) {
        if (query_token != g_csrf_token && hdr_token != g_csrf_token) {
            send_http_response(cs, 403, "application/json", R"({"ok":false,"error":"Invalid CSRF token"})");
        } else {
            std::string json_resp = handle_api_request(method, path, body);
            crypto::secure_zero_str(body);
            send_http_response(cs, 200, "application/json", json_resp);
        }
    } else {
        send_http_response(cs, 404, "text/plain", "Not Found");
    }

    closesocket(cs);
}

uint16_t start_http_server(SOCKET& out_listen) {
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return 0;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    addr.sin_port = 0; // OS assigns ephemeral free localhost port
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        ::listen(s, 16) == SOCKET_ERROR) {
        closesocket(s);
        return 0;
    }
    int len = sizeof(addr);
    getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len);
    out_listen = s;
    std::thread([s]() {
        while (g_running) {
            SOCKET cs = ::accept(s, nullptr, nullptr);
            if (cs == INVALID_SOCKET) break;
            std::thread(handle_http_client, cs).detach();
        }
    }).detach();
    return ntohs(addr.sin_port);
}

void open_dashboard_window() {
    if (g_dashboard_url.empty()) return;
    std::wstring wurl = vault::utf8_to_wide(g_dashboard_url);
    const wchar_t* browser_candidates[] = {
        L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
        L"C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe",
        L"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe",
    };
    std::error_code ec;
    for (const wchar_t* b : browser_candidates) {
        if (std::filesystem::exists(b, ec)) {
            std::wstring arg = L"--app=\"" + wurl + L"\"";
            ShellExecuteW(nullptr, L"open", b, arg.c_str(), nullptr, SW_SHOWNORMAL);
            return;
        }
    }
    ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

HICON create_tray_icon() {
    const int S = 32;
    std::vector<uint32_t> color(S * S, 0x00000000);
    std::vector<uint8_t> mask(S * S / 8, 0);
    for (int y = 0; y < S; ++y) {
        for (int x = 0; x < S; ++x) {
            float dx = x - 15.5f, dy = y - 15.5f;
            float r = dx * dx + dy * dy;
            if (r <= 14.8f * 14.8f) {
                bool outerRing = (r >= 10.0f * 10.0f && r <= 12.0f * 12.0f);
                bool midRing = (r >= 5.2f * 5.2f && r <= 7.0f * 7.0f);
                bool coreOrb = (r <= 2.5f * 2.5f);
                if (outerRing) color[y * S + x] = 0xFFE2DDD3;
                else if (midRing) color[y * S + x] = 0xFFBEB7AA;
                else if (coreOrb) color[y * S + x] = 0xFFF5F5F7;
                else color[y * S + x] = 0xFF09090B;
            }
        }
    }
    HBITMAP hColor = CreateBitmap(S, S, 1, 32, color.data());
    HBITMAP hMask = CreateBitmap(S, S, 1, 1, mask.data());
    ICONINFO ii{ TRUE, 0, 0, hMask, hColor };
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(hColor);
    DeleteObject(hMask);
    return icon;
}

LRESULT CALLBACK tray_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_wm_show_dashboard && g_wm_show_dashboard != 0) {
        open_dashboard_window();
        return 0;
    }
    switch (msg) {
        case WM_TRAY_ICON:
            if (lParam == WM_LBUTTONDBLCLK || lParam == WM_LBUTTONUP) {
                open_dashboard_window();
            } else if (lParam == WM_RBUTTONUP) {
                POINT pt{};
                GetCursorPos(&pt);
                HMENU menu = CreatePopupMenu();
                AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN, L"Open PulseKey Dashboard");
                AppendMenuW(menu, MF_STRING, ID_TRAY_TEST, L"Send Test Fingerprint Prompt");
                AppendMenuW(menu, MF_STRING, ID_TRAY_INSTALL, L"Install / Repair Windows Service");
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"Exit PulseKey Tray");
                SetForegroundWindow(hwnd);
                UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd, nullptr);
                DestroyMenu(menu);
                if (cmd == ID_TRAY_OPEN) open_dashboard_window();
                else if (cmd == ID_TRAY_TEST) handle_api_request("POST", "/api/test-unlock", "{}");
                else if (cmd == ID_TRAY_INSTALL) handle_api_request("POST", "/api/install", "{}");
                else if (cmd == ID_TRAY_EXIT) PostQuitMessage(0);
            }
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool tray_only = false;

    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"--tray") {
            tray_only = true;
        } else if (arg.rfind(L"--elevated-install=", 0) == 0) {
            std::wstring src = arg.substr(19);
            std::string err;
            bool ok = perform_elevated_install(src, err);
            LocalFree(argv);
            return ok ? 0 : 1;
        } else if (arg == L"--elevated-uninstall") {
            std::string err;
            bool ok = perform_elevated_uninstall(err);
            LocalFree(argv);
            return ok ? 0 : 1;
        } else if (arg.rfind(L"--elevated-pipe-bridge=", 0) == 0) {
            std::wstring pipe_name = arg.substr(23);
            HANDLE hBridge = CreateFileW(pipe_name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                                         nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            int code = 1;
            if (hBridge != INVALID_HANDLE_VALUE) {
                std::string req, resp;
                if (ipc::read_pipe_frame(hBridge, req)) {
                    if (!ipc::call_pipe_rpc(ipc::ADMIN_PIPE_NAME, req, resp, 5000)) {
                        resp = R"({"ok":false,"error":"PulseKeyService is not running. Install and start it first."})";
                    }
                    crypto::secure_zero_str(req);
                    if (ipc::write_pipe_frame(hBridge, resp)) code = 0;
                }
                CloseHandle(hBridge);
            }
            LocalFree(argv);
            return code;
        }
    }
    LocalFree(argv);

    g_wm_show_dashboard = RegisterWindowMessageW(L"PulseKeyShowDashboardMsg");
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Local\\PulseKeyManagerSingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!tray_only) {
            HWND existing = FindWindowW(L"PulseKeyTrayWindowClass", L"PulseKey");
            if (existing) {
                PostMessageW(existing, g_wm_show_dashboard, 0, 0);
            }
        }
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    g_csrf_token = crypto::random_hex(24);
    SOCKET listen_sock = INVALID_SOCKET;
    uint16_t port = start_http_server(listen_sock);
    if (port == 0) {
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }
    g_dashboard_url = "http://127.0.0.1:" + std::to_string(port) + "/?token=" + g_csrf_token;

    WNDCLASSW wc{};
    wc.lpfnWndProc = tray_wnd_proc;
    wc.hInstance = hInstance;
    wc.lpszClassName = L"PulseKeyTrayWindowClass";
    RegisterClassW(&wc);

    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"PulseKey", WS_OVERLAPPED,
                             0, 0, 0, 0, nullptr, nullptr, hInstance, nullptr);

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAY_ICON;
    nid.hIcon = create_tray_icon();
    wcscpy_s(nid.szTip, L"PulseKey — Remote Fingerprint Unlock");
    Shell_NotifyIconW(NIM_ADD, &nid);

    if (!tray_only) {
        open_dashboard_window();
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    g_running = false;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    if (nid.hIcon) DestroyIcon(nid.hIcon);
    if (listen_sock != INVALID_SOCKET) closesocket(listen_sock);
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
