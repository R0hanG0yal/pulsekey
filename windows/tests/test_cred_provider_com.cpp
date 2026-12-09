#include <initguid.h>
#include <windows.h>
#include <unknwn.h>
#include <credentialprovider.h>

#include <cassert>
#include <iostream>

// {9F4E7A21-6C3D-4B89-A2E1-7C1D4E9B2A10}
DEFINE_GUID(CLSID_PulseKeyCredProvider,
            0x9f4e7a21, 0x6c3d, 0x4b89, 0xa2, 0xe1, 0x7c, 0x1d, 0x4e, 0x9b, 0x2a, 0x10);

int wmain(int argc, wchar_t** argv) {
    assert(argc >= 2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    HMODULE hDll = LoadLibraryW(argv[1]);
    assert(hDll != nullptr);

    using GetObjFn = HRESULT(__stdcall*)(REFCLSID, REFIID, LPVOID*);
    auto pGetObj = reinterpret_cast<GetObjFn>(
        reinterpret_cast<void*>(GetProcAddress(hDll, "DllGetClassObject")));
    assert(pGetObj != nullptr);

    IClassFactory* factory = nullptr;
    HRESULT hr = pGetObj(CLSID_PulseKeyCredProvider, IID_IClassFactory, reinterpret_cast<void**>(&factory));
    assert(SUCCEEDED(hr) && factory != nullptr);

    ICredentialProvider* prov = nullptr;
    hr = factory->CreateInstance(nullptr, IID_ICredentialProvider, reinterpret_cast<void**>(&prov));
    assert(SUCCEEDED(hr) && prov != nullptr);

    // Check ICredentialProviderSetUserArray interface
    ICredentialProviderSetUserArray* userArr = nullptr;
    hr = prov->QueryInterface(IID_ICredentialProviderSetUserArray, reinterpret_cast<void**>(&userArr));
    assert(SUCCEEDED(hr) && userArr != nullptr);
    userArr->Release();

    // Check SetUsageScenario
    assert(SUCCEEDED(prov->SetUsageScenario(CPUS_UNLOCK_WORKSTATION, 0)));
    assert(SUCCEEDED(prov->SetUsageScenario(CPUS_LOGON, 0)));
    assert(prov->SetUsageScenario(CPUS_CHANGE_PASSWORD, 0) == E_NOTIMPL);

    DWORD fieldCount = 0;
    assert(SUCCEEDED(prov->GetFieldDescriptorCount(&fieldCount)));
    assert(fieldCount == 4);

    for (DWORD i = 0; i < fieldCount; ++i) {
        CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR* desc = nullptr;
        assert(SUCCEEDED(prov->GetFieldDescriptorAt(i, &desc)) && desc != nullptr);
        if (desc->pszLabel) CoTaskMemFree(desc->pszLabel);
        CoTaskMemFree(desc);
    }

    DWORD credCount = 99, defIdx = 0;
    WINBOOL autoLogon = TRUE;
    assert(SUCCEEDED(prov->GetCredentialCount(&credCount, &defIdx, &autoLogon)));
    assert(autoLogon == FALSE);

    prov->Release();
    factory->Release();
    FreeLibrary(hDll);
    CoUninitialize();

    std::cout << "CRED_PROVIDER_COM_SMOKE_OK" << std::endl;
    return 0;
}
