#include "backup_runner.h"

#include <process.h>

#include <utility>

namespace paperly {
namespace {
std::wstring computer() {
    wchar_t name[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
    return GetComputerNameW(name, &size) ? std::wstring(name, size) : std::wstring{};
}
}

BackupRunner::~BackupRunner() {
    if (!thread_) return;
    stopping_ = true;
    // A drive that no longer answers must not keep Paperly from closing.
    if (WaitForSingleObject(thread_, 2000) == WAIT_TIMEOUT)
        do CancelSynchronousIo(thread_);
        while (WaitForSingleObject(thread_, 100) == WAIT_TIMEOUT);
    CloseHandle(thread_);
}

bool BackupRunner::start(HWND target, std::filesystem::path directory, std::filesystem::path folder) {
    if (thread_) return false;
    target_ = target;
    directory_ = std::move(directory);
    folder_ = std::move(folder);
    stopping_ = false;
    thread_ = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, entry, this, 0, nullptr));
    return thread_ != nullptr;
}

std::optional<BackupOutcome> BackupRunner::take() {
    std::optional<BackupOutcome> outcome;
    {
        const std::lock_guard lock(mutex_);
        outcome = std::exchange(done_, std::nullopt);
    }
    if (outcome) {
        // The message is the thread's last step.
        WaitForSingleObject(thread_, INFINITE);
        CloseHandle(std::exchange(thread_, nullptr));
    }
    return outcome;
}

unsigned __stdcall BackupRunner::entry(void* self) {
    static_cast<BackupRunner*>(self)->run();
    return 0;
}

bool BackupRunner::pace() {
    while (!stopping_ && GetTickCount64() - typed_ < 1000) Sleep(50);
    return !stopping_;
}

void BackupRunner::run() {
    // Low priority for the processor, the disk and memory.
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    SYSTEMTIME now{};
    GetLocalTime(&now);
    BackupOutcome outcome;
    try {
        const bool own = folder_.empty();
        outcome = autoBackup(directory_, own ? directory_ / L"Backups" : folder_, own, computer(),
                             dayNumber(now.wYear, now.wMonth, now.wDay), [this] { return pace(); });
    } catch (...) {
        outcome = {};
    }
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    {
        const std::lock_guard lock(mutex_);
        done_ = outcome;
    }
    PostMessageW(target_, backupMessage, 0, 0);
}
}
