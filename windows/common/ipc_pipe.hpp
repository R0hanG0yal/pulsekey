#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <sddl.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace pulsekey::ipc {

inline constexpr const wchar_t* UNLOCK_PIPE_NAME = L"\\\\.\\pipe\\PulseKeyUnlockPipe";
inline constexpr const wchar_t* CONTROL_PIPE_NAME = L"\\\\.\\pipe\\PulseKeyControlPipe";
inline constexpr const wchar_t* ADMIN_PIPE_NAME = L"\\\\.\\pipe\\PulseKeyAdminPipe";

// SDDL strings for strict pipe access control
inline constexpr const wchar_t* SDDL_SYSTEM_ADMIN_ONLY = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)";
inline constexpr const wchar_t* SDDL_CONTROL_USER = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;AU)";

inline HANDLE create_secure_named_pipe(const wchar_t* name, const wchar_t* sddl, DWORD max_instances = 8) {
    PSECURITY_DESCRIPTOR pSD = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &pSD, nullptr)) {
        return INVALID_HANDLE_VALUE;
    }
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = pSD;
    sa.bInheritHandle = FALSE;

    HANDLE hPipe = CreateNamedPipeW(
        name,
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
        max_instances,
        65536,
        65536,
        1000,
        &sa);

    LocalFree(pSD);
    return hPipe;
}

inline bool write_exact_overlapped(HANDLE hPipe, const uint8_t* data, size_t n) {
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ev) return false;

    size_t sent = 0;
    bool ok = true;
    while (sent < n) {
        ResetEvent(ev);
        OVERLAPPED ov{};
        ov.hEvent = ev;
        DWORD written = 0;
        if (!WriteFile(hPipe, data + sent, static_cast<DWORD>(n - sent), &written, &ov)) {
            if (GetLastError() != ERROR_IO_PENDING) {
                ok = false;
                break;
            }
            if (!GetOverlappedResult(hPipe, &ov, &written, TRUE)) {
                ok = false;
                break;
            }
        }
        if (written == 0) {
            ok = false;
            break;
        }
        sent += written;
    }
    CloseHandle(ev);
    return ok;
}

inline bool read_exact_overlapped(HANDLE hPipe, uint8_t* dst, size_t n, HANDLE stop_event = nullptr) {
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ev) return false;

    size_t got = 0;
    bool ok = true;
    while (got < n) {
        ResetEvent(ev);
        OVERLAPPED ov{};
        ov.hEvent = ev;
        DWORD rd = 0;
        if (!ReadFile(hPipe, dst + got, static_cast<DWORD>(n - got), &rd, &ov)) {
            if (GetLastError() != ERROR_IO_PENDING) {
                ok = false;
                break;
            }
            if (stop_event) {
                HANDLE handles[2] = { ev, stop_event };
                DWORD w = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                if (w != WAIT_OBJECT_0) {
                    CancelIoEx(hPipe, &ov);
                    ok = false;
                    break;
                }
            }
            if (!GetOverlappedResult(hPipe, &ov, &rd, TRUE)) {
                ok = false;
                break;
            }
        }
        if (rd == 0) {
            ok = false;
            break;
        }
        got += rd;
    }
    CloseHandle(ev);
    return ok;
}

// Length-prefixed UTF-8 frame over pipe (4-byte uint32 little-endian + body)
inline bool write_pipe_frame(HANDLE hPipe, const std::string& payload) {
    if (hPipe == INVALID_HANDLE_VALUE || payload.size() > 1024 * 1024) return false;
    uint32_t len = static_cast<uint32_t>(payload.size());
    std::vector<uint8_t> buf(4 + len);
    std::memcpy(buf.data(), &len, 4);
    if (len > 0) std::memcpy(buf.data() + 4, payload.data(), len);
    return write_exact_overlapped(hPipe, buf.data(), buf.size());
}

inline bool read_pipe_frame(HANDLE hPipe, std::string& out, HANDLE stop_event = nullptr) {
    uint32_t len = 0;
    if (!read_exact_overlapped(hPipe, reinterpret_cast<uint8_t*>(&len), 4, stop_event)) return false;
    if (len > 1024 * 1024) return false;
    out.resize(len);
    if (len > 0 && !read_exact_overlapped(hPipe, reinterpret_cast<uint8_t*>(out.data()), len, stop_event)) {
        out.clear();
        return false;
    }
    return true;
}

inline bool call_pipe_rpc(const wchar_t* pipe_name, const std::string& request, std::string& response, DWORD timeout_ms = 3000) {
    if (!WaitNamedPipeW(pipe_name, timeout_ms)) {
        return false;
    }
    HANDLE h = CreateFileW(pipe_name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    bool ok = write_pipe_frame(h, request) && read_pipe_frame(h, response);
    CloseHandle(h);
    return ok;
}

} // namespace pulsekey::ipc
