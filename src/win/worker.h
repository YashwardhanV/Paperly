#pragma once

#include "store.h"
#include "note_store.h"

#include <windows.h>

#include <condition_variable>
#include <mutex>
#include <thread>

namespace paperly {
constexpr UINT storageMessage = WM_APP + 2;
enum class Operation { initialize, organize, defaults, load, save, saveView, inbox, checkpoint, history, preview, restoreNote,
                       trash, trashList, reinstate, emptyTrash, backup, restoreLibrary, purge };

struct Work {
    Operation operation{};
    Note note;
    std::string batch;
    std::uint64_t generation{};
    unsigned offset{};
    std::int64_t revisionId{};
    std::filesystem::path path{};
    LibraryChange change{};
};

struct Completion {
    Operation operation{};
    std::optional<StoreProblem> error;
    std::optional<Note> note;
    std::uint64_t generation{};
    std::vector<NoteLink> inbox;
    std::vector<RevisionInfo> history;
    NoteId noteId{};
    std::int64_t revisionId{};
    std::optional<Work> retry;
    CommitTiming commit;
    Appearance defaults, inboxDefaults;
    LibraryChange change{};
};

class Worker {
public:
    Worker(HWND window, std::wstring profile);
    ~Worker();
    void submit(Work work);
    Completion receive();

private:
    void run(HWND window, const std::wstring& profile);

    std::mutex mutex_;
    std::condition_variable ready_;
    bool stopping_{};
    std::optional<Work> work_;
    std::optional<Completion> completion_;
    std::thread thread_;
};
}
