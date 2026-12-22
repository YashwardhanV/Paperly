#pragma once
// The notes opened in this session (U6), for Ctrl+Tab and Alt+Left and Alt+Right. In memory only.

#include "note.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <vector>

namespace paperly {
class Trail {
public:
    // The note that is open now. A step that led here moves along the trail; anything else drops
    // what was ahead and adds the note. saved: a save gave the open note its id, which can happen
    // while a step back from it is under way; that step goes on.
    void visit(NoteId note, bool saved = false) {
        if (!note) return;
        std::erase(recent_, note);
        recent_.insert(recent_.begin(), note);
        if (recent_.size() > most) recent_.pop_back();
        if (pending_ && steps_[*pending_] == note) {
            at_ = *pending_;
            pending_.reset();
            return;
        }
        if (!steps_.empty() && steps_[at_] == note) return;
        if (!saved || (pending_ && *pending_ > at_)) pending_.reset();
        if (!steps_.empty()) steps_.resize(at_ + 1);
        steps_.push_back(note);
        if (steps_.size() > most) {
            steps_.erase(steps_.begin());
            if (pending_ && (*pending_)-- == 0) pending_.reset();
        }
        at_ = steps_.size() - 1;
    }

    // The notes to try one after another when going back or forward, nearest first. open is the note
    // on the page, or 0 for a new one: from there, back leads to the note before it.
    std::vector<NoteId> toward(bool back, NoteId open) const {
        std::vector<NoteId> notes;
        if (steps_.empty()) return notes;
        const auto from = pending_.value_or(at_);
        const auto here = pending_ ? steps_[from] : open;
        const auto add = [&](NoteId note) { if (note != here && std::ranges::find(notes, note) == notes.end()) notes.push_back(note); };
        if (back) for (auto i = from + 1; i-- > 0;) add(steps_[i]);
        else for (auto i = from + 1; i < steps_.size(); ++i) add(steps_[i]);
        return notes;
    }

    // note, from toward(), is about to open. Until it does, another step continues from there.
    void step(bool back, NoteId note) {
        const auto from = pending_.value_or(at_);
        if (back) {
            for (auto i = from + 1; i-- > 0;) if (steps_[i] == note) return void(pending_ = i);
        } else {
            for (auto i = from + 1; i < steps_.size(); ++i) if (steps_[i] == note) return void(pending_ = i);
        }
    }

    // The step did not lead anywhere.
    void settle() { pending_.reset(); }
    void clear() { *this = Trail{}; }
    // The latest first.
    const std::vector<NoteId>& recent() const { return recent_; }

private:
    static constexpr std::size_t most = 100;
    std::vector<NoteId> steps_, recent_;
    std::size_t at_{};
    std::optional<std::size_t> pending_;
};
}
