#include "../common/crypto_cng.hpp"
#include "../common/ipc_pipe.hpp"
#include "../common/json.hpp"
#include "../common/vault.hpp"

#include <cassert>
#include <iostream>
#include <string>

using namespace pulsekey;

int wmain(int argc, wchar_t** argv) {
    assert(argc >= 3);
    std::wstring data_dir = argv[1];
    std::string relay_url = vault::wide_to_utf8(argv[2]);
    std::wstring suffix = (argc >= 4) ? argv[3] : L"";
    std::wstring unlock_pipe = std::wstring(ipc::UNLOCK_PIPE_NAME) + suffix;
    std::wstring control_pipe = std::wstring(ipc::CONTROL_PIPE_NAME) + suffix;
    std::wstring admin_pipe = std::wstring(ipc::ADMIN_PIPE_NAME) + suffix;

    // 1. Wait for ControlPipe and set relayUrl on AdminPipe
    std::string resp;
    bool ready = false;
    for (int i = 0; i < 40; ++i) {
        if (ipc::call_pipe_rpc(control_pipe.c_str(), R"({"cmd":"GET_STATUS"})", resp, 500)) {
            ready = true;
            break;
        }
        Sleep(100);
    }
    assert(ready);

    json::Object set_cfg;
    set_cfg["cmd"] = "SET_CONFIG";
    set_cfg["relayUrl"] = relay_url;
    set_cfg["autoPromptOnLid"] = true;
    assert(ipc::call_pipe_rpc(admin_pipe.c_str(), json::dump(json::Value(std::move(set_cfg))), resp));
    json::Value cfg_v;
    assert(json::parse(resp, cfg_v) && cfg_v.get_bool("ok"));

    // Wait until relayConnected becomes true
    bool relay_up = false;
    for (int i = 0; i < 40; ++i) {
        assert(ipc::call_pipe_rpc(control_pipe.c_str(), R"({"cmd":"GET_STATUS"})", resp));
        json::Value st;
        assert(json::parse(resp, st));
        if (st.get_bool("relayConnected")) {
            relay_up = true;
            break;
        }
        Sleep(100);
    }
    assert(relay_up);

    // 2. Start Pairing
    json::Object pair_req;
    pair_req["cmd"] = "START_PAIRING";
    pair_req["domain"] = "TESTPC";
    pair_req["username"] = "rohan";
    pair_req["userSid"] = "S-1-5-21-1-2-3-1001";
    pair_req["password"] = "Pass!E2E#2026";
    pair_req["testSkipAuth"] = true;
    assert(ipc::call_pipe_rpc(admin_pipe.c_str(), json::dump(json::Value(std::move(pair_req))), resp));
    json::Value pair_v;
    assert(json::parse(resp, pair_v) && pair_v.get_bool("ok"));

    // Print pairUri for Node phone simulator
    std::cout << "PAIR_URI:" << pair_v.get_string("pairUri") << std::endl;

    // 3. Wait for pairing to complete via phone
    bool paired = false;
    for (int i = 0; i < 50; ++i) {
        assert(ipc::call_pipe_rpc(control_pipe.c_str(), R"({"cmd":"GET_STATUS"})", resp));
        json::Value st;
        assert(json::parse(resp, st));
        if (st.get_bool("paired")) {
            paired = true;
            break;
        }
        Sleep(100);
    }
    assert(paired);

    // 4. Connect as Credential Provider on UnlockPipe and send CRED_ACTIVE
    assert(WaitNamedPipeW(unlock_pipe.c_str(), 3000));
    HANDLE hUnlock = CreateFileW(unlock_pipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    assert(hUnlock != INVALID_HANDLE_VALUE);
    assert(ipc::write_pipe_frame(hUnlock, R"({"type":"CRED_ACTIVE","scenario":"UNLOCK","user_sid":"S-1-5-21-1-2-3-1001"})"));

    // 5. Wait for UNLOCK_GRANTED pushed by PulseKeyService after phone biometric approval
    std::string grant_frame;
    assert(ipc::read_pipe_frame(hUnlock, grant_frame));
    CloseHandle(hUnlock);

    json::Value g;
    assert(json::parse(grant_frame, g));
    assert(g.get_string("type") == "UNLOCK_GRANTED");
    auto k_opt = crypto::base64url_decode(g.get_string("k_unlock"));
    assert(k_opt && k_opt->size() == 32);

    // 6. Verify CredProvider can decrypt vault.dat with that k_unlock!
    auto v = vault::load_paired_vault(data_dir + L"\\vault.dat");
    assert(v.has_value());
    auto creds = vault::decrypt_vault_credentials(*v, *k_opt);
    assert(creds.has_value());
    assert(creds->username == "rohan");
    assert(creds->password == "Pass!E2E#2026");

    std::cout << "HARNESS_E2E_OK" << std::endl;
    return 0;
}
