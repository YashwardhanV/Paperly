#pragma once

#include <cstdint>
#include <utility>

namespace paperly {
enum class Action { none, organize, newNote, reinstate, quick, finish, close, inbox, openNote, checkpoint, history, trash,
                    trashList, emptyTrash, backup, restoreLibrary, exportText, defaults, retryOperation, purge, today };

enum class SavePlan { wait, proceed, position, content };

// No Windows handles or database access. A pending switch survives delayed saves.
class Session {
public:
    bool request(Action action) {
        if (pending_ != Action::none) return false;
        pending_ = action;
        return true;
    }
    Action pending() const { return pending_; }
    Action take() { return std::exchange(pending_, Action::none); }
    bool dirty() const { return current_ != saved_; }
    std::uint64_t generation() const { return current_; }
    void edit() { ++current_; }
    void acknowledge(std::uint64_t generation) {
        if (generation > saved_ && generation <= current_) saved_ = generation;
    }
    void resetDocument() { current_ = saved_ = 0; }
    bool needsFlush() const { return pending_ != Action::none || deferred_; }
    bool explicitSave() const { return explicit_; }
    void consumeExplicitSave() { explicit_ = false; }

    SavePlan plan(bool force, bool blocked, bool existing, bool sameView) {
        explicit_ = explicit_ || force;
        deferred_ = blocked;
        if (blocked) return SavePlan::wait;
        if (dirty() || (!existing && explicit_)) return SavePlan::content;
        explicit_ = false;
        if (sameView) return SavePlan::proceed;
        return existing ? SavePlan::position : SavePlan::content;
    }

private:
    Action pending_{};
    std::uint64_t current_{}, saved_{};
    bool deferred_{}, explicit_{};
};
}
