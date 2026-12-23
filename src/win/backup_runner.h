#pragma once
// U6 Automatic backups: the low-priority thread that makes the day's copy. The window decides when.

#include "autobackup.h"

#include <windows.h>

#include <atomic>
#include <filesystem>
#include <mutex>
#include <optional>

namespace paperly {
constexpr UINT backupMessage = WM_APP + 32;  // The outcome is ready for take().

class BackupRunner {
public:
    BackupRunner() = default;
    ~BackupRunner();
    BackupRunner(const BackupRunner&) = delete;
    BackupRunner& operator=(const BackupRunner&) = delete;

    // folder empty: Backups in directory. False while an earlier one is still running.
    bool start(HWND target, std::filesystem::path directory, std::filesystem::path folder);
    // Any key: the copy waits until the keyboard has been quiet for a second.
    void typing() { typed_ = GetTickCount64(); }
    // Asks a running copy to stop. It leaves no file behind.
    void stop() { stopping_ = true; }
    bool running() const { return thread_ != nullptr; }
    std::optional<BackupOutcome> take();

private:
    static unsigned __stdcall entry(void* self);
    void run();
    bool pace();

    HANDLE thread_{};
    HWND target_{};
    std::filesystem::path directory_, folder_;
    std::atomic<bool> stopping_{};
    std::atomic<ULONGLONG> typed_{};
    std::mutex mutex_;
    std::optional<BackupOutcome> done_;
};
}
