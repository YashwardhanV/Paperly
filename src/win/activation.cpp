#include "activation.h"

#include <sddl.h>

#include <memory>
#include <vector>

namespace paperly {
namespace {
std::wstring logonSid() {
    HANDLE rawToken{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &rawToken)) {
        throw std::runtime_error("Could not identify the current session");
    }
    Handle token(rawToken);
    DWORD size{};
    GetTokenInformation(token.get(), TokenLogonSid, nullptr, 0, &size);
    std::vector<unsigned char> buffer(size);
    if (size == 0 || !GetTokenInformation(token.get(), TokenLogonSid, buffer.data(), size, &size)) {
        throw std::runtime_error("Could not read the Windows logon identity");
    }
    const auto* groups = reinterpret_cast<const TOKEN_GROUPS*>(buffer.data());
    LPWSTR value{};
    if (groups->GroupCount == 0 || !ConvertSidToStringSidW(groups->Groups[0].Sid, &value)) {
        throw std::runtime_error("Could not read the Windows logon identity");
    }
    const std::unique_ptr<wchar_t, decltype(&LocalFree)> owned(value, LocalFree);
    return value;
}

bool finish(HANDLE pipe, OVERLAPPED& io, HANDLE stop, DWORD timeout, DWORD& count) {
    const HANDLE waits[]{io.hEvent, stop};
    if (WaitForMultipleObjects(stop ? 2 : 1, waits, FALSE, timeout) == WAIT_OBJECT_0) {
        return GetOverlappedResult(pipe, &io, &count, FALSE) != FALSE;
    }
    CancelIoEx(pipe, &io);
    GetOverlappedResult(pipe, &io, &count, TRUE);
    return false;
}

bool transfer(HANDLE pipe, HANDLE event, HANDLE stop, unsigned char& byte, bool write, DWORD timeout) {
    ResetEvent(event);
    OVERLAPPED io{};
    io.hEvent = event;
    DWORD count{};
    const BOOL complete = write ? WriteFile(pipe, &byte, 1, &count, &io) : ReadFile(pipe, &byte, 1, &count, &io);
    if (!complete && (GetLastError() != ERROR_IO_PENDING || !finish(pipe, io, stop, timeout, count))) {
        return false;
    }
    return count == 1;
}
}

// Keep the per-logon protocol shared with the previous executable, so both
// versions cannot independently edit a library opened in its original folder.
Activation::Activation(const std::wstring& profile)
    : name_(logonSid()), acl_(L"D:P(A;;GA;;;" + name_ + L")"),
      mutex_(CreateMutexW(nullptr, FALSE, (L"Local\\Marginleaf-" + name_ + profile).c_str())),
      primary_(GetLastError() != ERROR_ALREADY_EXISTS), stop_(manualEvent()) {
    if (!mutex_) throw std::runtime_error("Could not open the Paperly instance guard");
    name_ = L"\\\\.\\pipe\\Marginleaf-" + name_ + profile;
}

Activation::~Activation() { stop(); }

bool Activation::forward(Launch command) const {
    const auto deadline = GetTickCount64() + 2500;
    while (GetTickCount64() < deadline) {
        Handle pipe(CreateFileW(name_.c_str(), FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE, 0, nullptr,
                                OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
        if (pipe) {
            const auto io = manualEvent();
            ULONG pid{};
            if (GetNamedPipeServerProcessId(pipe.get(), &pid)) AllowSetForegroundWindow(pid);
            auto byte = static_cast<unsigned char>(command);
            return transfer(pipe.get(), io.get(), nullptr, byte, true, 500) &&
                   transfer(pipe.get(), io.get(), nullptr, byte, false, 1000) && byte == 1;
        }
        Sleep(25);
    }
    return false;
}

void Activation::listen(HWND window) {
    PSECURITY_DESCRIPTOR raw{};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl_.c_str(), SDDL_REVISION_1, &raw, nullptr)) {
        throw std::runtime_error("Could not set activation permissions");
    }
    const std::unique_ptr<void, decltype(&LocalFree)> descriptor(raw, LocalFree);
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), raw, FALSE};
    Handle pipe(CreateNamedPipeW(name_.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                 PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS,
                                 1, 16, 16, 0, &attributes));
    if (!pipe) throw std::runtime_error("Could not start the Paperly activation listener");
    auto io = manualEvent();
    thread_ = std::thread([this, pipe = std::move(pipe), io = std::move(io), window] {
        while (WaitForSingleObject(stop_.get(), 0) != WAIT_OBJECT_0) {
            ResetEvent(io.get());
            OVERLAPPED connection{};
            connection.hEvent = io.get();
            const BOOL immediate = ConnectNamedPipe(pipe.get(), &connection);
            const DWORD error = immediate ? ERROR_SUCCESS : GetLastError();
            DWORD ignored{};
            if (immediate || error == ERROR_PIPE_CONNECTED ||
                (error == ERROR_IO_PENDING && finish(pipe.get(), connection, stop_.get(), INFINITE, ignored))) {
                serve(pipe.get(), window);
            }
            DisconnectNamedPipe(pipe.get());
        }
    });
}

void Activation::stop() {
    SetEvent(stop_.get());
    if (thread_.joinable()) thread_.join();
}

void Activation::serve(HANDLE pipe, HWND window) {
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Handle io(event);
    if (!io) return;
    unsigned char byte{};
    if (!transfer(pipe, event, stop_.get(), byte, false, 500)) return;
    const bool allowed = byte == static_cast<unsigned char>(Launch::normal) ||
                         byte == static_cast<unsigned char>(Launch::quick);
    byte = allowed && PostMessageW(window, activationMessage, byte, 0) ? 1 : 0;
    if (transfer(pipe, event, stop_.get(), byte, true, 500)) {
        transfer(pipe, event, stop_.get(), byte, false, 500);
    }
}
}
