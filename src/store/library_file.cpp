#include "library_file.h"
#include "migration.h"
#include "sqlite.h"

#include <windows.h>

#include <algorithm>

namespace paperly {
namespace {
std::wstring widePath(const std::string& utf8) {
    const auto size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.c_str(), -1, nullptr, 0);
    if (!size) throw StoreError(StoreProblem::access);
    std::wstring path(static_cast<std::size_t>(size), L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.c_str(), -1, &path[0], size)) {
        throw StoreError(StoreProblem::access);
    }
    path.pop_back();
    return path;
}

StoreProblem fileProblem(DWORD error) {
    switch (error) {
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return StoreProblem::full;
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION: return StoreProblem::busy;
    default: return StoreProblem::access;
    }
}

std::string uniqueSuffix() {
    std::uint64_t token{};
    sqlite3_randomness(static_cast<int>(sizeof(token)), &token);
    return std::to_string(token);
}

class StagedFile {
public:
    explicit StagedFile(const std::string& name, const std::string& contents = {}) : path_(widePath(name)) {
        auto file = CreateFileW(path_.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) throw StoreError(fileProblem(GetLastError()));
        DWORD written{};
        const bool ready = contents.empty() ||
            (WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()), &written, nullptr) &&
             written == contents.size() && FlushFileBuffers(file));
        const auto error = GetLastError();
        CloseHandle(file);
        if (!ready) {
            DeleteFileW(path_.c_str());
            throw StoreError(fileProblem(error));
        }
    }

    ~StagedFile() { if (!path_.empty()) DeleteFileW(path_.c_str()); }

    void publish(const std::string& name) {
        const auto destination = widePath(name);
        if (!MoveFileExW(path_.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw StoreError(fileProblem(GetLastError()));
        }
        release();
    }
    void release() { path_.clear(); }

private:
    std::wstring path_;
};

void snapshotFile(sqlite3* source, const std::string& destination, int version, bool upgrade, const Pace& pace = {}) {
    auto copy = sql::open(destination, SQLITE_OPEN_READWRITE);
    sql::execute(copy.get(), "PRAGMA synchronous=FULL");
    backupDatabase(source, copy.get(), version, pace);
    if (upgrade) prepareRestoredLibrary(copy.get(), version);
    sql::Statement journal(copy.get(), "PRAGMA journal_mode=DELETE");
    if (!journal.next() || journal.string(0) != "delete") throw StoreError(StoreProblem::access);
}

void publishSnapshot(sqlite3* source, const std::string& destination, int version, const Pace& pace = {}) {
    const auto pending = destination + "." + uniqueSuffix() + ".pending";
    StagedFile file(pending);
    snapshotFile(source, pending, version, false, pace);
    if (pace && !pace()) throw StoreError(StoreProblem::busy);
    file.publish(destination);
}
}

void publishMigrationBackup(sqlite3* live, int version) {
    const char* filename = sqlite3_db_filename(live, "main");
    if (!filename || !*filename) throw StoreError(StoreProblem::access);
    const std::string livePath(filename);
    auto source = sql::open(livePath, SQLITE_OPEN_READONLY);
    sql::check(sqlite3_busy_timeout(source.get(), 400));
    publishSnapshot(source.get(), livePath + ".v" + std::to_string(version) + "-backup", version);
}

std::string activeLibraryFile(const std::string& directory) {
    const auto marker = widePath(directory + "\\active-library");
    auto file = CreateFileW(marker.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND) return directory + "\\notes.sqlite3";
        throw StoreError(fileProblem(error));
    }
    char buffer[48]{};
    DWORD read{};
    const bool success = ReadFile(file, buffer, static_cast<DWORD>(sizeof(buffer)), &read, nullptr) != 0;
    CloseHandle(file);
    const std::string name(buffer, read);
    const std::string prefix = "restore-";
    const std::string suffix = ".sqlite3";
    if (!success || read == sizeof(buffer) || name.size() <= prefix.size() + suffix.size() ||
        name.compare(0, prefix.size(), prefix) != 0 ||
        name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0 ||
        !std::all_of(name.begin() + prefix.size(), name.end() - suffix.size(),
                     [](char c) { return c >= '0' && c <= '9'; })) {
        throw StoreError(StoreProblem::invalid);
    }
    const auto path = directory + "\\" + name;
    const auto attributes = GetFileAttributesW(widePath(path).c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        throw StoreError(StoreProblem::invalid);
    }
    return path;
}

void backupLibraryFile(sqlite3* live, const std::string& destination) {
    const char* filename = sqlite3_db_filename(live, "main");
    const auto target = widePath(destination);
    const auto name = target.substr(target.find_last_of(L"\\/") + 1);
    if (lstrcmpiW(name.c_str(), L"active-library") == 0 ||
        (filename && lstrcmpiW(widePath(filename).c_str(), target.c_str()) == 0)) {
        throw StoreError(StoreProblem::conflict);
    }
    publishSnapshot(live, destination, libraryVersion);
}

bool copyLibrary(const std::string& directory, const std::string& destination, const Pace& pace) {
    auto source = sql::open(activeLibraryFile(directory), SQLITE_OPEN_READONLY);
    sql::check(sqlite3_busy_timeout(source.get(), 400));
    // One read transaction for the whole copy: saves made meanwhile neither wait nor restart it.
    sql::execute(source.get(), "BEGIN");
    {
        sql::Statement notes(source.get(), "SELECT 1 FROM notes LIMIT 1");
        if (!notes.next()) return false;
    }
    publishSnapshot(source.get(), destination, libraryVersion, pace);
    return true;
}

void restoreLibraryFile(const std::string& directory, const std::string& source) {
    auto backup = sql::open(source, SQLITE_OPEN_READONLY);
    sql::Statement schema(backup.get(), "PRAGMA user_version");
    if (!schema.next() || schema.number(0) < 1 || schema.number(0) > libraryVersion) {
        throw StoreError(StoreProblem::invalid);
    }
    const auto version = static_cast<int>(schema.number(0));
    const auto token = uniqueSuffix();
    const auto name = "restore-" + token + ".sqlite3";
    const auto database = directory + "\\" + name;
    StagedFile candidate(database);
    snapshotFile(backup.get(), database, version, true);
    const auto marker = directory + "\\active-library";
    StagedFile selection(marker + "." + token + ".pending", name);
    selection.publish(marker);
    candidate.release();
}
}
