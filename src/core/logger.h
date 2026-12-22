#pragma once
// Потокобезопасный ротируемый логгер Reliver (%LOCALAPPDATA%\Reliver\logs\reliver.log).
// Фиксирует запуск/остановку захвата, ошибки кодеров/MP4/аудио и необработанные исключения.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

namespace reliver {

enum class LogLevel { Info, Warn, Error };

class Logger {
public:
    static constexpr uint64_t kMaxLogBytes = 2ull * 1024ull * 1024ull;  // 2 МБ до ротации

    static Logger& instance() {
        static Logger inst;
        return inst;
    }

    void init(const std::filesystem::path& customDir = {}) {
        std::lock_guard lock(mu_);
        if (file_.is_open()) {
            file_.flush();
            file_.close();
        }
        if (!customDir.empty()) {
            logDir_ = customDir;
        } else {
            logDir_ = defaultLogDirectory();
        }
        std::error_code ec;
        std::filesystem::create_directories(logDir_, ec);
        logPath_ = logDir_ / L"reliver.log";
        rotateIfNeededLocked();
        file_.open(logPath_, std::ios::out | std::ios::app | std::ios::binary);
        initialized_ = true;
    }

    std::filesystem::path logDirectory() {
        std::lock_guard lock(mu_);
        if (!initialized_) {
            logDir_ = defaultLogDirectory();
        }
        return logDir_;
    }

    std::filesystem::path logFilePath() {
        std::lock_guard lock(mu_);
        if (!initialized_) {
            logDir_ = defaultLogDirectory();
            logPath_ = logDir_ / L"reliver.log";
        }
        return logPath_;
    }

    void write(LogLevel level, const char* tag, const std::string& message) {
        std::lock_guard lock(mu_);
        if (!initialized_) {
            logDir_ = defaultLogDirectory();
            std::error_code ec;
            std::filesystem::create_directories(logDir_, ec);
            logPath_ = logDir_ / L"reliver.log";
            rotateIfNeededLocked();
            file_.open(logPath_, std::ios::out | std::ios::app | std::ios::binary);
            initialized_ = true;
        }
        if (!file_.is_open()) return;

        rotateIfNeededLocked();
        if (!file_.is_open()) {
            file_.open(logPath_, std::ios::out | std::ios::app | std::ios::binary);
            if (!file_.is_open()) return;
        }

        SYSTEMTIME st{};
        GetLocalTime(&st);
        const char* lvl = (level == LogLevel::Error) ? "ERROR"
                        : (level == LogLevel::Warn)  ? "WARN"
                                                     : "INFO";
        char prefix[96]{};
        std::snprintf(prefix, sizeof(prefix), "[%04u-%02u-%02u %02u:%02u:%02u.%03u] [%s] [%s] ",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                      lvl, (tag && *tag) ? tag : "app");
        file_ << prefix << message << "\r\n";
        if (level != LogLevel::Info) {
            file_.flush();
        }
    }

    void flush() {
        std::lock_guard lock(mu_);
        if (file_.is_open()) file_.flush();
    }

    static void installCrashHandler() {
        SetUnhandledExceptionFilter(&unhandledExceptionFilter);
    }

private:
    static std::filesystem::path defaultLogDirectory() {
        PWSTR raw = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw)) && raw) {
            std::filesystem::path p = std::filesystem::path(raw) / L"Reliver" / L"logs";
            CoTaskMemFree(raw);
            return p;
        }
        return std::filesystem::temp_directory_path() / L"Reliver" / L"logs";
    }

    void rotateIfNeededLocked() {
        std::error_code ec;
        if (logPath_.empty() || !std::filesystem::exists(logPath_, ec)) return;
        const auto sz = std::filesystem::file_size(logPath_, ec);
        if (ec || sz < kMaxLogBytes) return;

        if (file_.is_open()) {
            file_.flush();
            file_.close();
        }
        const auto prevPath = logDir_ / L"reliver.prev.log";
        std::filesystem::remove(prevPath, ec);
        std::filesystem::rename(logPath_, prevPath, ec);
    }

    static LONG WINAPI unhandledExceptionFilter(EXCEPTION_POINTERS* ep) {
        char buf[256]{};
        const DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
        const void* addr = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : nullptr;
        std::snprintf(buf, sizeof(buf),
                      "Unhandled exception: code=0x%08lX addr=%p pid=%lu tid=%lu",
                      static_cast<unsigned long>(code), addr,
                      static_cast<unsigned long>(GetCurrentProcessId()),
                      static_cast<unsigned long>(GetCurrentThreadId()));
        instance().write(LogLevel::Error, "crash", buf);
        instance().flush();
        return EXCEPTION_CONTINUE_SEARCH;
    }

    std::mutex mu_;
    std::filesystem::path logDir_;
    std::filesystem::path logPath_;
    std::ofstream file_;
    bool initialized_ = false;
};

inline void logInfo(const char* tag, const std::string& msg) {
    Logger::instance().write(LogLevel::Info, tag, msg);
}
inline void logWarn(const char* tag, const std::string& msg) {
    Logger::instance().write(LogLevel::Warn, tag, msg);
}
inline void logError(const char* tag, const std::string& msg) {
    Logger::instance().write(LogLevel::Error, tag, msg);
}

}  // namespace reliver
