#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <initguid.h>
#include <windows.h>
#include <unknwn.h>
#include <credentialprovider.h>
#include <ntsecapi.h>
#include <shlwapi.h>
#include <strsafe.h>
#include <wincred.h>

#include "../common/crypto_cng.hpp"
#include "../common/ipc_pipe.hpp"
#include "../common/json.hpp"
#include "../common/logger.hpp"
#include "../common/vault.hpp"

#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// {9F4E7A21-6C3D-4B89-A2E1-7C1D4E9B2A10}
DEFINE_GUID(CLSID_PulseKeyCredProvider,
            0x9f4e7a21, 0x6c3d, 0x4b89, 0xa2, 0xe1, 0x7c, 0x1d, 0x4e, 0x9b, 0x2a, 0x10);
// Standard Windows CPFG_CREDENTIAL_PROVIDER_LABEL GUID
static const GUID PK_CPFG_CREDENTIAL_PROVIDER_LABEL =
    { 0x286bbff3, 0xbad4, 0x438f, { 0xb0, 0x07, 0x79, 0xb7, 0x26, 0x7c, 0x3d, 0x48 } };

static constexpr const wchar_t* CLSID_STR = L"{9F4E7A21-6C3D-4B89-A2E1-7C1D4E9B2A10}";
static constexpr const wchar_t* PROVIDER_NAME = L"PulseKeyCredProvider";

using namespace pulsekey;

static std::atomic<long> g_dll_refs{0};
static HMODULE g_hModule = nullptr;

namespace {

enum FieldId : DWORD {
    FID_TILE_IMAGE = 0,
    FID_LARGE_TEXT = 1,
    FID_STATUS_TEXT = 2,
    FID_RESEND_LINK = 3,
    FID_COUNT = 4
};

HRESULT co_dup_wstring(const std::wstring& src, LPWSTR* dst) {
    if (!dst) return E_INVALIDARG;
    size_t bytes = (src.size() + 1) * sizeof(wchar_t);
    auto* p = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
    if (!p) return E_OUTOFMEMORY;
    std::memcpy(p, src.c_str(), bytes);
    *dst = p;
    return S_OK;
}

HBITMAP create_pulsekey_tile_bitmap() {
    const int W = 128;
    const int H = 128;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = W;
    bmi.bmiHeader.biHeight = -H; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    uint32_t* pixels = nullptr;
    HDC hdc = GetDC(nullptr);
    HBITMAP hBmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, reinterpret_cast<void**>(&pixels), nullptr, 0);
    ReleaseDC(nullptr, hdc);
    if (!hBmp || !pixels) return nullptr;

    const float cx = (W - 1) * 0.5f;
    const float cy = (H - 1) * 0.5f;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            float dx = x - cx;
            float dy = y - cy;
            float r = std::sqrt(dx * dx + dy * dy);
            // Deep navy background gradient + glowing teal concentric fingerprint rings
            uint32_t bg = 0xFF0F172A;
            if (r < 54.0f) bg = 0xFF111C33;
            bool ring = (r > 12.0f && r < 15.5f) ||
                        (r > 21.0f && r < 24.5f && dy < 20.0f) ||
                        (r > 30.0f && r < 33.5f && dy > -26.0f && dx > -24.0f) ||
                        (r > 39.0f && r < 42.5f && dy < 28.0f);
            bool center_dot = (r < 6.0f);
            if (ring || center_dot) {
                pixels[y * W + x] = 0xFF22D3EE; // Cyan-400
            } else {
                pixels[y * W + x] = bg;
            }
        }
    }
    return hBmp;
}

HRESULT retrieve_negotiate_auth_package(ULONG* pulAuthPackage) {
    HANDLE hLsa = nullptr;
    NTSTATUS status = LsaConnectUntrusted(&hLsa);
    if (status < 0 || !hLsa) return HRESULT_FROM_NT(status);

    LSA_STRING pkg{};
    static char name[] = "Negotiate";
    pkg.Buffer = name;
    pkg.Length = static_cast<USHORT>(std::strlen(name));
    pkg.MaximumLength = pkg.Length + 1;

    ULONG auth_pkg = 0;
    status = LsaLookupAuthenticationPackage(hLsa, &pkg, &auth_pkg);
    LsaDeregisterLogonProcess(hLsa);
    if (status < 0) return HRESULT_FROM_NT(status);

    *pulAuthPackage = auth_pkg;
    return S_OK;
}

HRESULT pack_kerb_interactive_unlock_logon(
    CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus,
    const std::wstring& domain,
    const std::wstring& username,
    const std::wstring& password,
    BYTE** ppbBuffer,
    DWORD* pcbBuffer) {
    if (!ppbBuffer || !pcbBuffer) return E_INVALIDARG;

    USHORT dom_bytes = static_cast<USHORT>(domain.size() * sizeof(wchar_t));
    USHORT usr_bytes = static_cast<USHORT>(username.size() * sizeof(wchar_t));
    USHORT pwd_bytes = static_cast<USHORT>(password.size() * sizeof(wchar_t));

    DWORD total = static_cast<DWORD>(sizeof(KERB_INTERACTIVE_UNLOCK_LOGON)) + dom_bytes + usr_bytes + pwd_bytes;
    BYTE* buf = static_cast<BYTE*>(CoTaskMemAlloc(total));
    if (!buf) return E_OUTOFMEMORY;
    std::memset(buf, 0, total);

    auto* pkiul = reinterpret_cast<KERB_INTERACTIVE_UNLOCK_LOGON*>(buf);
    pkiul->Logon.MessageType = (cpus == CPUS_UNLOCK_WORKSTATION) ? KerbWorkstationUnlockLogon : KerbInteractiveLogon;
    pkiul->LogonId.LowPart = 0;
    pkiul->LogonId.HighPart = 0;

    BYTE* cursor = buf + sizeof(KERB_INTERACTIVE_UNLOCK_LOGON);

    pkiul->Logon.LogonDomainName.Length = dom_bytes;
    pkiul->Logon.LogonDomainName.MaximumLength = dom_bytes;
    if (dom_bytes > 0) {
        std::memcpy(cursor, domain.data(), dom_bytes);
        pkiul->Logon.LogonDomainName.Buffer = reinterpret_cast<PWSTR>(static_cast<uintptr_t>(cursor - buf));
        cursor += dom_bytes;
    } else {
        pkiul->Logon.LogonDomainName.Buffer = nullptr;
    }

    pkiul->Logon.UserName.Length = usr_bytes;
    pkiul->Logon.UserName.MaximumLength = usr_bytes;
    if (usr_bytes > 0) {
        std::memcpy(cursor, username.data(), usr_bytes);
        pkiul->Logon.UserName.Buffer = reinterpret_cast<PWSTR>(static_cast<uintptr_t>(cursor - buf));
        cursor += usr_bytes;
    } else {
        pkiul->Logon.UserName.Buffer = nullptr;
    }

    pkiul->Logon.Password.Length = pwd_bytes;
    pkiul->Logon.Password.MaximumLength = pwd_bytes;
    if (pwd_bytes > 0) {
        std::memcpy(cursor, password.data(), pwd_bytes);
        pkiul->Logon.Password.Buffer = reinterpret_cast<PWSTR>(static_cast<uintptr_t>(cursor - buf));
        cursor += pwd_bytes;
    } else {
        pkiul->Logon.Password.Buffer = nullptr;
    }

    *ppbBuffer = buf;
    *pcbBuffer = total;
    return S_OK;
}

} // namespace

// ---------------- CPulseKeyCredential ----------------

class CPulseKeyCredential final : public ICredentialProviderCredential2 {
public:
    CPulseKeyCredential(
        CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus,
        std::wstring user_sid,
        std::wstring status_text,
        std::function<void()> on_resend)
        : cpus_(cpus),
          user_sid_(std::move(user_sid)),
          status_text_(std::move(status_text)),
          on_resend_(std::move(on_resend)) {
        g_dll_refs.fetch_add(1);
    }

    ~CPulseKeyCredential() {
        clear_ready_credentials();
        if (events_) {
            events_->Release();
            events_ = nullptr;
        }
        g_dll_refs.fetch_sub(1);
    }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) ||
            IsEqualIID(riid, IID_ICredentialProviderCredential) ||
            IsEqualIID(riid, IID_ICredentialProviderCredential2)) {
            *ppv = static_cast<ICredentialProviderCredential2*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    IFACEMETHODIMP_(ULONG) AddRef() override {
        return static_cast<ULONG>(refs_.fetch_add(1) + 1);
    }

    IFACEMETHODIMP_(ULONG) Release() override {
        long r = refs_.fetch_sub(1) - 1;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    // ICredentialProviderCredential
    IFACEMETHODIMP Advise(ICredentialProviderCredentialEvents* pcpce) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (events_) events_->Release();
        events_ = pcpce;
        if (events_) events_->AddRef();
        return S_OK;
    }

    IFACEMETHODIMP UnAdvise() override {
        std::lock_guard<std::mutex> lock(mu_);
        if (events_) {
            events_->Release();
            events_ = nullptr;
        }
        return S_OK;
    }

    IFACEMETHODIMP SetSelected(WINBOOL* pbAutoLogon) override {
        if (pbAutoLogon) {
            std::lock_guard<std::mutex> lock(mu_);
            *pbAutoLogon = ready_ ? TRUE : FALSE;
        }
        return S_OK;
    }

    IFACEMETHODIMP SetDeselected() override { return S_OK; }

    IFACEMETHODIMP GetFieldState(
        DWORD dwFieldID,
        CREDENTIAL_PROVIDER_FIELD_STATE* pcpfs,
        CREDENTIAL_PROVIDER_FIELD_INTERACTIVE_STATE* pcpfis) override {
        if (!pcpfs || !pcpfis) return E_INVALIDARG;
        *pcpfis = CPFIS_NONE;
        switch (dwFieldID) {
            case FID_TILE_IMAGE:
            case FID_LARGE_TEXT:
            case FID_STATUS_TEXT:
                *pcpfs = CPFS_DISPLAY_IN_SELECTED_TILE;
                return S_OK;
            case FID_RESEND_LINK:
                *pcpfs = CPFS_DISPLAY_IN_SELECTED_TILE;
                *pcpfis = CPFIS_NONE;
                return S_OK;
            default:
                return E_INVALIDARG;
        }
    }

    IFACEMETHODIMP GetStringValue(DWORD dwFieldID, LPWSTR* ppsz) override {
        if (!ppsz) return E_INVALIDARG;
        std::lock_guard<std::mutex> lock(mu_);
        switch (dwFieldID) {
            case FID_LARGE_TEXT:
                return co_dup_wstring(L"PulseKey Fingerprint", ppsz);
            case FID_STATUS_TEXT:
                return co_dup_wstring(status_text_, ppsz);
            case FID_RESEND_LINK:
                return co_dup_wstring(L"Send unlock prompt to phone", ppsz);
            default:
                return E_INVALIDARG;
        }
    }

    IFACEMETHODIMP GetBitmapValue(DWORD dwFieldID, HBITMAP* phbmp) override {
        if (!phbmp) return E_INVALIDARG;
        if (dwFieldID != FID_TILE_IMAGE) return E_INVALIDARG;
        HBITMAP h = create_pulsekey_tile_bitmap();
        if (!h) return E_FAIL;
        *phbmp = h;
        return S_OK;
    }

    IFACEMETHODIMP GetCheckboxValue(DWORD, WINBOOL*, LPWSTR*) override { return E_NOTIMPL; }
    IFACEMETHODIMP GetSubmitButtonValue(DWORD, DWORD*) override { return E_NOTIMPL; }
    IFACEMETHODIMP GetComboBoxValueCount(DWORD, DWORD*, DWORD*) override { return E_NOTIMPL; }
    IFACEMETHODIMP GetComboBoxValueAt(DWORD, DWORD, LPWSTR*) override { return E_NOTIMPL; }
    IFACEMETHODIMP SetStringValue(DWORD, LPCWSTR) override { return E_NOTIMPL; }
    IFACEMETHODIMP SetCheckboxValue(DWORD, WINBOOL) override { return E_NOTIMPL; }
    IFACEMETHODIMP SetComboBoxSelectedValue(DWORD, DWORD) override { return E_NOTIMPL; }

    IFACEMETHODIMP CommandLinkClicked(DWORD dwFieldID) override {
        if (dwFieldID == FID_RESEND_LINK) {
            set_status_text(L"Sending unlock prompt to your phone...");
            if (on_resend_) on_resend_();
            return S_OK;
        }
        return E_INVALIDARG;
    }

    IFACEMETHODIMP GetSerialization(
        CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE* pcpgsr,
        CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* pcpcs,
        LPWSTR* ppszOptionalStatusText,
        CREDENTIAL_PROVIDER_STATUS_ICON* pcpsiOptionalStatusIcon) override {
        if (!pcpgsr || !pcpcs) return E_INVALIDARG;
        *pcpgsr = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
        std::memset(pcpcs, 0, sizeof(*pcpcs));
        if (ppszOptionalStatusText) *ppszOptionalStatusText = nullptr;
        if (pcpsiOptionalStatusIcon) *pcpsiOptionalStatusIcon = CPSI_NONE;

        std::wstring dom, usr, pwd;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!ready_ || password_.empty()) {
                *pcpgsr = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
                if (ppszOptionalStatusText) {
                    co_dup_wstring(L"Waiting for fingerprint approval on phone...", ppszOptionalStatusText);
                }
                if (pcpsiOptionalStatusIcon) *pcpsiOptionalStatusIcon = CPSI_WARNING;
                return S_OK;
            }
            dom = std::move(domain_);
            usr = std::move(username_);
            pwd = std::move(password_);
            ready_ = false;
        }

        ULONG auth_pkg = 0;
        HRESULT hr = retrieve_negotiate_auth_package(&auth_pkg);
        if (FAILED(hr)) {
            if (!pwd.empty()) SecureZeroMemory(pwd.data(), pwd.size() * sizeof(wchar_t));
            return hr;
        }

        BYTE* packed = nullptr;
        DWORD packed_len = 0;
        hr = pack_kerb_interactive_unlock_logon(cpus_, dom, usr, pwd, &packed, &packed_len);
        if (!pwd.empty()) SecureZeroMemory(pwd.data(), pwd.size() * sizeof(wchar_t));
        if (FAILED(hr)) return hr;

        pcpcs->ulAuthenticationPackage = auth_pkg;
        pcpcs->clsidCredentialProvider = CLSID_PulseKeyCredProvider;
        pcpcs->cbSerialization = packed_len;
        pcpcs->rgbSerialization = packed;
        *pcpgsr = CPGSR_RETURN_CREDENTIAL_FINISHED;
        return S_OK;
    }

    IFACEMETHODIMP ReportResult(
        NTSTATUS ntsStatus,
        NTSTATUS ntsSubstatus,
        LPWSTR* ppszOptionalStatusText,
        CREDENTIAL_PROVIDER_STATUS_ICON* pcpsiOptionalStatusIcon) override {
        if (ppszOptionalStatusText) *ppszOptionalStatusText = nullptr;
        if (pcpsiOptionalStatusIcon) *pcpsiOptionalStatusIcon = CPSI_NONE;

        if (ntsStatus < 0) {
            PK_LOG_WARN("LogonUI ReportResult failed: status=" + std::to_string(ntsStatus) +
                        " substatus=" + std::to_string(ntsSubstatus));
            set_status_text(L"Windows rejected saved password. Update it in PulseKey.");
            if (ppszOptionalStatusText) {
                co_dup_wstring(L"Stored Windows password was rejected. Please re-pair in PulseKey.",
                               ppszOptionalStatusText);
            }
            if (pcpsiOptionalStatusIcon) *pcpsiOptionalStatusIcon = CPSI_ERROR;
        }
        return S_OK;
    }

    // ICredentialProviderCredential2
    IFACEMETHODIMP GetUserSid(LPWSTR* ppszSid) override {
        if (!ppszSid) return E_INVALIDARG;
        if (user_sid_.empty()) {
            *ppszSid = nullptr;
            return S_FALSE;
        }
        return co_dup_wstring(user_sid_, ppszSid);
    }

    // Helpers called by CPulseKeyProvider
    void set_ready_credentials(const std::wstring& domain, const std::wstring& username, const std::wstring& password) {
        std::lock_guard<std::mutex> lock(mu_);
        clear_ready_credentials_locked();
        domain_ = domain;
        username_ = username;
        password_ = password;
        ready_ = true;
        status_text_ = L"Fingerprint approved! Unlocking...";
        if (events_) {
            events_->SetFieldString(this, FID_STATUS_TEXT, status_text_.c_str());
        }
    }

    bool has_ready_credentials() {
        std::lock_guard<std::mutex> lock(mu_);
        return ready_;
    }

    void set_status_text(const std::wstring& text) {
        std::lock_guard<std::mutex> lock(mu_);
        status_text_ = text;
        if (events_) {
            events_->SetFieldString(this, FID_STATUS_TEXT, status_text_.c_str());
        }
    }

    void clear_ready_credentials() {
        std::lock_guard<std::mutex> lock(mu_);
        clear_ready_credentials_locked();
    }

private:
    void clear_ready_credentials_locked() {
        if (!password_.empty()) {
            SecureZeroMemory(password_.data(), password_.size() * sizeof(wchar_t));
            password_.clear();
        }
        domain_.clear();
        username_.clear();
        ready_ = false;
    }

    std::atomic<long> refs_{1};
    CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus_;
    std::wstring user_sid_;

    std::mutex mu_;
    ICredentialProviderCredentialEvents* events_ = nullptr;
    std::wstring status_text_;
    std::function<void()> on_resend_;
    std::wstring domain_;
    std::wstring username_;
    std::wstring password_;
    bool ready_ = false;
};

// ---------------- CPulseKeyProvider ----------------

class CPulseKeyProvider final : public ICredentialProvider, public ICredentialProviderSetUserArray {
public:
    CPulseKeyProvider() {
        g_dll_refs.fetch_add(1);
        Logger::instance().init(vault::data_dir() + L"\\logs\\cred_provider.log");
    }

    ~CPulseKeyProvider() {
        stop_pipe_worker();
        if (cred_) {
            cred_->Release();
            cred_ = nullptr;
        }
        if (events_) {
            events_->Release();
            events_ = nullptr;
        }
        g_dll_refs.fetch_sub(1);
    }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ICredentialProvider)) {
            *ppv = static_cast<ICredentialProvider*>(this);
            AddRef();
            return S_OK;
        }
        if (IsEqualIID(riid, IID_ICredentialProviderSetUserArray)) {
            *ppv = static_cast<ICredentialProviderSetUserArray*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    IFACEMETHODIMP_(ULONG) AddRef() override {
        return static_cast<ULONG>(refs_.fetch_add(1) + 1);
    }

    IFACEMETHODIMP_(ULONG) Release() override {
        long r = refs_.fetch_sub(1) - 1;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    // ICredentialProviderSetUserArray
    IFACEMETHODIMP SetUserArray(ICredentialProviderUserArray* users) override {
        if (!users) return E_INVALIDARG;
        auto v = vault::load_paired_vault();
        if (!v) {
            paired_matched_ = false;
            return S_OK;
        }
        std::wstring target_sid = vault::utf8_to_wide(v->user_sid);

        DWORD count = 0;
        bool found = false;
        if (SUCCEEDED(users->GetCount(&count))) {
            for (DWORD i = 0; i < count; ++i) {
                ICredentialProviderUser* u = nullptr;
                if (SUCCEEDED(users->GetAt(i, &u)) && u) {
                    LPWSTR sid = nullptr;
                    if (SUCCEEDED(u->GetSid(&sid)) && sid) {
                        if (_wcsicmp(sid, target_sid.c_str()) == 0) {
                            found = true;
                            matched_sid_ = target_sid;
                            matched_phone_name_ = vault::utf8_to_wide(v->phone_name);
                        }
                        CoTaskMemFree(sid);
                    }
                    u->Release();
                }
            }
            if (count > 0) {
                paired_matched_ = found;
            }
        }
        return S_OK;
    }

    // ICredentialProvider
    IFACEMETHODIMP SetUsageScenario(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, DWORD) override {
        auto cfg = vault::load_config();
        if (cpus == CPUS_UNLOCK_WORKSTATION || cpus == CPUS_LOGON ||
            (cpus == CPUS_CREDUI && cfg.enable_cred_ui)) {
            cpus_ = cpus;
            // Pre-check vault in case SetUserArray isn't called or fails
            if (auto v = vault::load_paired_vault()) {
                matched_sid_ = vault::utf8_to_wide(v->user_sid);
                matched_phone_name_ = vault::utf8_to_wide(v->phone_name);
                paired_matched_ = true;
            }
            return S_OK;
        }
        return E_NOTIMPL;
    }

    IFACEMETHODIMP SetSerialization(const CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION*) override {
        return E_NOTIMPL;
    }

    IFACEMETHODIMP Advise(ICredentialProviderEvents* pcpe, UINT_PTR upAdviseContext) override {
        {
            std::lock_guard<std::mutex> lock(events_mu_);
            if (events_) events_->Release();
            events_ = pcpe;
            if (events_) events_->AddRef();
            advise_ctx_ = upAdviseContext;
        }
        if (paired_matched_) {
            ensure_credential_created();
            start_pipe_worker();
        }
        return S_OK;
    }

    IFACEMETHODIMP UnAdvise() override {
        stop_pipe_worker();
        {
            std::lock_guard<std::mutex> lock(events_mu_);
            if (events_) {
                events_->Release();
                events_ = nullptr;
            }
            advise_ctx_ = 0;
        }
        return S_OK;
    }

    IFACEMETHODIMP GetFieldDescriptorCount(DWORD* pdwCount) override {
        if (!pdwCount) return E_INVALIDARG;
        *pdwCount = FID_COUNT;
        return S_OK;
    }

    IFACEMETHODIMP GetFieldDescriptorAt(DWORD dwIndex, CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR** ppcpfd) override {
        if (!ppcpfd || dwIndex >= FID_COUNT) return E_INVALIDARG;
        auto* desc = static_cast<CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR*>(
            CoTaskMemAlloc(sizeof(CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR)));
        if (!desc) return E_OUTOFMEMORY;
        std::memset(desc, 0, sizeof(*desc));
        desc->dwFieldID = dwIndex;
        switch (dwIndex) {
            case FID_TILE_IMAGE:
                desc->cpft = CPFT_TILE_IMAGE;
                co_dup_wstring(L"PulseKey Icon", &desc->pszLabel);
                break;
            case FID_LARGE_TEXT:
                desc->cpft = CPFT_LARGE_TEXT;
                desc->guidFieldType = PK_CPFG_CREDENTIAL_PROVIDER_LABEL;
                co_dup_wstring(L"PulseKey", &desc->pszLabel);
                break;
            case FID_STATUS_TEXT:
                desc->cpft = CPFT_SMALL_TEXT;
                co_dup_wstring(L"Status", &desc->pszLabel);
                break;
            case FID_RESEND_LINK:
                desc->cpft = CPFT_COMMAND_LINK;
                co_dup_wstring(L"Resend", &desc->pszLabel);
                break;
            default:
                CoTaskMemFree(desc);
                return E_INVALIDARG;
        }
        *ppcpfd = desc;
        return S_OK;
    }

    IFACEMETHODIMP GetCredentialCount(
        DWORD* pdwCount,
        DWORD* pdwDefault,
        WINBOOL* pbAutoLogonWithDefault) override {
        if (!pdwCount || !pdwDefault || !pbAutoLogonWithDefault) return E_INVALIDARG;
        if (!paired_matched_) {
            *pdwCount = 0;
            *pdwDefault = CREDENTIAL_PROVIDER_NO_DEFAULT;
            *pbAutoLogonWithDefault = FALSE;
            return S_OK;
        }
        ensure_credential_created();
        *pdwCount = 1;
        if (cred_ && cred_->has_ready_credentials()) {
            *pdwDefault = 0;
            *pbAutoLogonWithDefault = TRUE;
        } else {
            // Keep default Windows PIN/Password tile focused so fallback typing works immediately
            *pdwDefault = CREDENTIAL_PROVIDER_NO_DEFAULT;
            *pbAutoLogonWithDefault = FALSE;
        }
        return S_OK;
    }

    IFACEMETHODIMP GetCredentialAt(DWORD dwIndex, ICredentialProviderCredential** ppcpc) override {
        if (!ppcpc || dwIndex != 0 || !paired_matched_) return E_INVALIDARG;
        ensure_credential_created();
        if (!cred_) return E_FAIL;
        return cred_->QueryInterface(IID_ICredentialProviderCredential, reinterpret_cast<void**>(ppcpc));
    }

private:
    void ensure_credential_created() {
        if (!cred_) {
            std::wstring initial = L"Open phone (" +
                (matched_phone_name_.empty() ? L"PulseKey" : matched_phone_name_) +
                L") & scan fingerprint to unlock";
            cred_ = new CPulseKeyCredential(cpus_, matched_sid_, initial, [this]() {
                send_resend_command();
            });
        }
    }

    void send_resend_command() {
        std::lock_guard<std::mutex> lock(pipe_write_mu_);
        if (pipe_handle_ != INVALID_HANDLE_VALUE) {
            ipc::write_pipe_frame(pipe_handle_, R"({"type":"RESEND_CHALLENGE"})");
        }
    }

    void start_pipe_worker() {
        stop_pipe_worker();
        stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        worker_running_ = true;
        worker_ = std::thread(&CPulseKeyProvider::pipe_loop, this);
    }

    void stop_pipe_worker() {
        worker_running_ = false;
        if (stop_event_) {
            SetEvent(stop_event_);
        }
        {
            std::lock_guard<std::mutex> lock(pipe_write_mu_);
            if (pipe_handle_ != INVALID_HANDLE_VALUE) {
                CancelIoEx(pipe_handle_, nullptr);
                CloseHandle(pipe_handle_);
                pipe_handle_ = INVALID_HANDLE_VALUE;
            }
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        if (stop_event_) {
            CloseHandle(stop_event_);
            stop_event_ = nullptr;
        }
    }

    void notify_credentials_changed() {
        ICredentialProviderEvents* ev = nullptr;
        UINT_PTR ctx = 0;
        {
            std::lock_guard<std::mutex> lock(events_mu_);
            ev = events_;
            ctx = advise_ctx_;
            if (ev) ev->AddRef();
        }
        if (ev) {
            ev->CredentialsChanged(ctx);
            ev->Release();
        }
    }

    void pipe_loop() {
        while (worker_running_) {
            if (!WaitNamedPipeW(ipc::UNLOCK_PIPE_NAME, 500)) {
                if (cred_) cred_->set_status_text(L"Waiting for PulseKey Service...");
                if (WaitForSingleObject(stop_event_, 500) == WAIT_OBJECT_0) break;
                continue;
            }

            HANDLE hPipe = CreateFileW(
                ipc::UNLOCK_PIPE_NAME,
                GENERIC_READ | GENERIC_WRITE,
                0,
                nullptr,
                OPEN_EXISTING,
                FILE_FLAG_OVERLAPPED,
                nullptr);
            if (hPipe == INVALID_HANDLE_VALUE) {
                if (WaitForSingleObject(stop_event_, 500) == WAIT_OBJECT_0) break;
                continue;
            }

            {
                std::lock_guard<std::mutex> lock(pipe_write_mu_);
                pipe_handle_ = hPipe;
            }

            // Announce lock/logon screen active
            json::Object hello;
            hello["type"] = "CRED_ACTIVE";
            hello["scenario"] = (cpus_ == CPUS_UNLOCK_WORKSTATION) ? "UNLOCK" :
                                (cpus_ == CPUS_LOGON) ? "LOGON" : "CREDUI";
            hello["user_sid"] = vault::wide_to_utf8(matched_sid_);
            {
                std::lock_guard<std::mutex> lock(pipe_write_mu_);
                ipc::write_pipe_frame(hPipe, json::dump(json::Value(std::move(hello))));
            }
            if (cred_) {
                cred_->set_status_text(L"Unlock request sent — scan fingerprint on phone");
            }

            std::string msg;
            while (worker_running_ && ipc::read_pipe_frame(hPipe, msg, stop_event_)) {
                json::Value root;
                if (!json::parse(msg, root) || !root.is_object()) continue;
                std::string type = root.get_string("type");
                if (type == "UNLOCK_GRANTED") {
                    auto k_opt = crypto::base64url_decode(root.get_string("k_unlock"));
                    if (k_opt && k_opt->size() == 32) {
                        auto v = vault::load_paired_vault();
                        if (v) {
                            auto creds = vault::decrypt_vault_credentials(*v, *k_opt);
                            crypto::secure_zero_vec(*k_opt);
                            if (creds && cred_) {
                                cred_->set_ready_credentials(
                                    vault::utf8_to_wide(creds->domain),
                                    vault::utf8_to_wide(creds->username),
                                    vault::utf8_to_wide(creds->password));
                                notify_credentials_changed();
                            } else if (cred_) {
                                cred_->set_status_text(L"Unlock key mismatch — re-pair PulseKey");
                            }
                        } else {
                            crypto::secure_zero_vec(*k_opt);
                        }
                    }
                } else if (type == "STATUS_UPDATE") {
                    std::wstring txt = vault::utf8_to_wide(root.get_string("text"));
                    if (cred_ && !txt.empty()) cred_->set_status_text(txt);
                }
            }

            {
                std::lock_guard<std::mutex> lock(pipe_write_mu_);
                if (pipe_handle_ == hPipe) pipe_handle_ = INVALID_HANDLE_VALUE;
            }
            CloseHandle(hPipe);

            if (worker_running_) {
                if (WaitForSingleObject(stop_event_, 500) == WAIT_OBJECT_0) break;
            }
        }
    }

    std::atomic<long> refs_{1};
    CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus_ = CPUS_INVALID;
    bool paired_matched_ = false;
    std::wstring matched_sid_;
    std::wstring matched_phone_name_;

    std::mutex events_mu_;
    ICredentialProviderEvents* events_ = nullptr;
    UINT_PTR advise_ctx_ = 0;

    CPulseKeyCredential* cred_ = nullptr;

    std::atomic<bool> worker_running_{false};
    HANDLE stop_event_ = nullptr;
    std::mutex pipe_write_mu_;
    HANDLE pipe_handle_ = INVALID_HANDLE_VALUE;
    std::thread worker_;
};

// ---------------- COM ClassFactory & DLL Exports ----------------

class CPulseKeyClassFactory final : public IClassFactory {
public:
    CPulseKeyClassFactory() { g_dll_refs.fetch_add(1); }
    ~CPulseKeyClassFactory() { g_dll_refs.fetch_sub(1); }

    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    IFACEMETHODIMP_(ULONG) AddRef() override {
        return static_cast<ULONG>(refs_.fetch_add(1) + 1);
    }

    IFACEMETHODIMP_(ULONG) Release() override {
        long r = refs_.fetch_sub(1) - 1;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    IFACEMETHODIMP CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;
        auto* prov = new (std::nothrow) CPulseKeyProvider();
        if (!prov) return E_OUTOFMEMORY;
        HRESULT hr = prov->QueryInterface(riid, ppv);
        prov->Release();
        return hr;
    }

    IFACEMETHODIMP LockServer(WINBOOL fLock) override {
        if (fLock) g_dll_refs.fetch_add(1);
        else g_dll_refs.fetch_sub(1);
        return S_OK;
    }

private:
    std::atomic<long> refs_{1};
};

extern "C" BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_hModule = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
    }
    return TRUE;
}

extern "C" HRESULT __stdcall DllCanUnloadNow() {
    return (g_dll_refs.load() == 0) ? S_OK : S_FALSE;
}

extern "C" HRESULT __stdcall DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) return E_INVALIDARG;
    *ppv = nullptr;
    if (!IsEqualCLSID(rclsid, CLSID_PulseKeyCredProvider)) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    auto* factory = new (std::nothrow) CPulseKeyClassFactory();
    if (!factory) return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

static LONG write_reg_sz(HKEY root, const wchar_t* subkey, const wchar_t* value_name, const wchar_t* data) {
    HKEY hKey = nullptr;
    LONG r = RegCreateKeyExW(root, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr);
    if (r != ERROR_SUCCESS) return r;
    r = RegSetValueExW(hKey, value_name, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(data),
                       static_cast<DWORD>((wcslen(data) + 1) * sizeof(wchar_t)));
    RegCloseKey(hKey);
    return r;
}

extern "C" HRESULT __stdcall DllRegisterServer() {
    wchar_t dll_path[MAX_PATH] = {};
    if (!GetModuleFileNameW(g_hModule, dll_path, MAX_PATH)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    std::wstring clsid_key = std::wstring(L"CLSID\\") + CLSID_STR;
    std::wstring inproc_key = clsid_key + L"\\InprocServer32";
    std::wstring cred_key = std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Authentication\\Credential Providers\\") + CLSID_STR;

    if (write_reg_sz(HKEY_CLASSES_ROOT, clsid_key.c_str(), nullptr, PROVIDER_NAME) != ERROR_SUCCESS ||
        write_reg_sz(HKEY_CLASSES_ROOT, inproc_key.c_str(), nullptr, dll_path) != ERROR_SUCCESS ||
        write_reg_sz(HKEY_CLASSES_ROOT, inproc_key.c_str(), L"ThreadingModel", L"Apartment") != ERROR_SUCCESS ||
        write_reg_sz(HKEY_LOCAL_MACHINE, cred_key.c_str(), nullptr, PROVIDER_NAME) != ERROR_SUCCESS) {
        return E_ACCESSDENIED;
    }
    return S_OK;
}

extern "C" HRESULT __stdcall DllUnregisterServer() {
    std::wstring clsid_key = std::wstring(L"CLSID\\") + CLSID_STR;
    std::wstring cred_key = std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Authentication\\Credential Providers\\") + CLSID_STR;
    RegDeleteTreeW(HKEY_CLASSES_ROOT, clsid_key.c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, cred_key.c_str());
    return S_OK;
}
