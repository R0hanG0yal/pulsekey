#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace pulsekey {

class Logger {
public:
    static Logger& instance() {
        static Logger inst;
        return inst;
    }

    void init(const std::wstring& log_path) {
        std::lock_guard<std::mutex> lock(mu_);
        log_path_ = log_path;
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(log_path).parent_path(), ec);
    }

    void log(const std::string& level, const std::string& msg) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        char ts[32];
        std::snprintf(ts, sizeof(ts), "%04u-%02u-%02u %02u:%02u:%02u",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        std::string line = "[" + std::string(ts) + "] [" + level + "] " + msg;

        std::lock_guard<std::mutex> lock(mu_);
        recent_.push_back(line);
        while (recent_.size() > 150) {
            recent_.pop_front();
        }
        if (!log_path_.empty()) {
            // Rotate if > 1 MB
            std::error_code ec;
            auto sz = std::filesystem::file_size(log_path_, ec);
            if (!ec && sz > 1024 * 1024) {
                std::wstring old_path = log_path_ + L".old";
                std::filesystem::rename(log_path_, old_path, ec);
            }
            std::ofstream ofs(std::filesystem::path(log_path_), std::ios::app | std::ios::binary);
            if (ofs) {
                ofs << line << "\r\n";
            }
        }
    }

    std::vector<std::string> recent_lines(size_t max_count = 60) {
        std::lock_guard<std::mutex> lock(mu_);
        std::vector<std::string> out;
        size_t start = recent_.size() > max_count ? recent_.size() - max_count : 0;
        for (size_t i = start; i < recent_.size(); ++i) {
            out.push_back(recent_[i]);
        }
        return out;
    }

private:
    Logger() = default;
    std::mutex mu_;
    std::wstring log_path_;
    std::deque<std::string> recent_;
};

#define PK_LOG_INFO(msg)  ::pulsekey::Logger::instance().log("INFO", (msg))
#define PK_LOG_WARN(msg)  ::pulsekey::Logger::instance().log("WARN", (msg))
#define PK_LOG_ERROR(msg) ::pulsekey::Logger::instance().log("ERROR", (msg))

} // namespace pulsekey
