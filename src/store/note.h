#pragma once

#include <cstdint>
#include <string>
#include <optional>
#include <vector>

namespace paperly {
using NoteId = std::int64_t;
using BlockId = std::int64_t;

enum class SpanKind { emphasis, strong, highlight, link };

struct InlineSpan {
    int start{};
    int end{};
    SpanKind kind{};
    std::string value;
};

enum class Role { paragraph, title, heading2, heading3, list, quote, code, task };
enum class Alignment { start, center, end, justify };

struct BlockStyle {
    Role role{};
    Alignment alignment{};
    int depth{};
    bool done{};     // Only a task can be done.
    bool operator==(const BlockStyle&) const = default;
};

constexpr bool nests(Role role) { return role == Role::list || role == Role::task; }

// The role and the done state as one number, in revisions and export jobs: a done task is 8.
constexpr int lastRoleCode = 8;
constexpr int roleCode(const BlockStyle& style) { return static_cast<int>(style.role) + (style.done ? 1 : 0); }
constexpr BlockStyle styleFrom(int code, Alignment alignment, int depth) {
    return code == lastRoleCode ? BlockStyle{Role::task, alignment, depth, true}
                                : BlockStyle{static_cast<Role>(code), alignment, depth};
}

enum class Face { reading, handwriting, mono, personal };
enum class Ink { automatic, blue, green, plum };
struct Appearance {
    Face face{};
    Ink ink{};
    bool ruled{true};
    bool cursive{true};
    std::string family{};
    bool operator==(const Appearance&) const = default;
};

// Spaced review (U5). key names a question for life, across saves, undo and version restore;
// 0 means not assigned yet. Of two states with the same key, the one with more reviews is current.
struct ReviewState {
    std::int64_t key{};
    std::string due{};      // SQLite UTC text; empty when the question was never graded.
    double interval{};      // Days, in thousandths.
    double ease{2.5};
    int reviews{}, lapses{};
    bool operator==(const ReviewState&) const = default;
};

// Absolute UTF-16 offsets in memory, block-local in SQLite. Negative means detached.
struct Annotation {
    int at{};
    bool question{};
    std::string label{};
    std::u16string context{};
    ReviewState review{};
    bool operator==(const Annotation&) const = default;
};

struct Note {
    NoteId id{};
    std::int64_t revision{};
    std::string draft;
    std::string body;
    std::string title;
    int caret{};
    int firstLine{};
    int firstVisible{-1};
    std::vector<BlockId> blocks{};
    std::vector<InlineSpan> spans{};
    std::vector<BlockStyle> styles{};
    std::optional<Appearance> appearance{};
    std::string source{};
    NoteId notebook{1};
    std::string manualTitle{};
    std::vector<Annotation> annotations{};
};

struct NoteLink {
    NoteId id;
    std::string title;
};
}
