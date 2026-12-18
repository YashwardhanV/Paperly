#include "store.h"

#include <sqlite3.h>

#include <chrono>
#include <filesystem>
#include <iostream>

using namespace paperly;

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// Return the same status as a full volume at the SQLite write boundary.
sqlite3_io_methods fullMethods{};
int (*nativeOpen)(sqlite3_vfs*, sqlite3_filename, sqlite3_file*, int, int*){};
decltype(fullMethods.xWrite) nativeWrite{};
bool full{};

int simulateFull(sqlite3_file* file, const void* data, int bytes, sqlite3_int64 offset) {
    return full ? SQLITE_FULL : nativeWrite(file, data, bytes, offset);
}

int diskOpen(sqlite3_vfs* vfs, sqlite3_filename path, sqlite3_file* file, int flags, int* actualFlags) {
    const auto result = nativeOpen(vfs, path, file, flags, actualFlags);
    if (result == SQLITE_OK && (flags & SQLITE_OPEN_WAL)) {
        fullMethods = *file->pMethods;
        nativeWrite = fullMethods.xWrite;
        fullMethods.xWrite = simulateFull;
        file->pMethods = &fullMethods;
    }
    return result;
}

class DiskFault {
public:
    DiskFault() : vfs_(sqlite3_vfs_find(nullptr)) {
        require(vfs_ != nullptr, "SQLite has no default VFS");
        nativeOpen = vfs_->xOpen;
        vfs_->xOpen = diskOpen;
    }
    ~DiskFault() {
        full = false;
        vfs_->xOpen = nativeOpen;
    }
private:
    sqlite3_vfs* vfs_;
};

void diskFull(const std::filesystem::path& directory) {
    const DiskFault fault;
    Store store(directory);
    Note draft{0, 0, "full-disk", "Original paragraph", "Original paragraph", 0, 0};
    auto saved = store.save(draft, "initial");
    saved.body = "New text on the next save";
    full = true;
    try {
        store.save(saved, "edit");
        throw std::runtime_error("Write unexpectedly passed a full disk");
    } catch (const StoreError& error) {
        require(error.problem == StoreProblem::full, "Full disk was classified incorrectly");
    }
    full = false;
    require(store.load(saved.id)->body == draft.body, "Failed write replaced the last committed body");
    require(store.save(saved, "edit").revision == 2, "Write could not be retried after space was available");
    require(store.load(saved.id)->body == saved.body, "Retry did not preserve the edited body");
}

void run(const std::filesystem::path& root) {
    Note captured;
    for (int index = 0; index < 100; ++index) {
        const auto number = std::to_string(index);
        const auto expected = "\tAddress " + number + "\n  हिंदी e\xcc\x81 📝  \n\n";
        {
            Store store(root);
            Note draft{0, 0, "draft-" + number, expected, "Address " + number, 4, 0};
            captured = store.save(draft, "first");
            const auto replay = store.save(draft, "first");
            require(replay.id == captured.id && replay.revision == captured.revision, "Draft replay created another revision");
        }
        {
            Store store(root);
            const auto reopened = store.load();
            require(reopened && reopened->body == expected && reopened->caret == 4, "Capture changed on reopen");
        }
    }
    Store store(root);
    require(store.inbox(0).size() == 21 && store.inbox(100).empty(), "Inbox paging or unique draft count is incorrect");

    const auto database = (root / "notes.sqlite3").u8string();
    sqlite3* other{};
    require(sqlite3_open(reinterpret_cast<const char*>(database.c_str()), &other) == SQLITE_OK, "Could not open second writer");
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> connection(other, sqlite3_close);
    require(sqlite3_exec(other, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) == SQLITE_OK, "Could not take write lock");
    auto updated = captured;
    updated.body += "new edit";
    try {
        store.save(updated, "second");
        throw std::runtime_error("Write unexpectedly passed a held write lock");
    } catch (const StoreError& error) {
        require(error.problem == StoreProblem::busy, "Write lock was classified incorrectly");
    }
    require(sqlite3_exec(other, "ROLLBACK", nullptr, nullptr, nullptr) == SQLITE_OK, "Could not release write lock");
    const auto saved = store.save(updated, "second");
    require(saved.revision == 2 && store.load(saved.id)->body == updated.body, "Retry failed to persist the edit");
    try {
        store.save(captured, "stale");
        throw std::runtime_error("A stale writer overwrote the note");
    } catch (const StoreError& error) {
        require(error.problem == StoreProblem::conflict, "Stale write was classified incorrectly");
    }

    try {
        Store denied(root / "notes.sqlite3" / "folder");
        throw std::runtime_error("Invalid storage path unexpectedly opened");
    } catch (const StoreError& error) {
        require(error.problem == StoreProblem::access, "Unavailable data directory was classified incorrectly");
    }
    diskFull(root / "full");
}
}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        ("paperly-store-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result{};
    try {
        run(root);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::filesystem::remove_all(root);
    return result;
}
