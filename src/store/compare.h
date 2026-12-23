#pragma once
// U6 Version history: an earlier version of a note read against the note as it is now.

#include "editor_document.h"

#include <vector>

namespace paperly {
// added: in the note now, not in the version. removed: in the version, not in the note now.
// other: the same words with another style or mark, or a long paragraph that was not compared by word.
enum class Mark : unsigned char { added, removed, other };

struct MarkedRange {
    int start{}, end{};
    Mark kind{};
    bool operator==(const MarkedRange&) const = default;
};

struct Comparison {
    // The version, with the text added since in its place. An empty paragraph that was added or
    // removed shows as a pilcrow, so there is something to mark.
    Formatted page;
    // Ascending and never overlapping. Marks of one kind on neighbouring paragraphs are one range.
    std::vector<MarkedRange> marks;
    // Paragraphs. edited: other words. restyled: the same words in another style. coarse: too
    // long to compare by word.
    int added{}, removed{}, edited{}, restyled{}, coarse{};
    bool title{};    // The note has another name.
    bool details{};  // Another paper, source, ribbon or question.
    bool same() const { return !added && !removed && !edited && !restyled && !coarse && !title && !details; }
};

// Paragraphs are matched by block id first, then by their text, and then compared by word.
Comparison compareNotes(const Note& then, const Note& now);
}
