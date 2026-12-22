#pragma once
// Spaced review (U5). When a graded question comes back, and the questions due now.
// The schedule is a small SM-2 variant: pure functions of the state, the grade and the time.

#include "note.h"

#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace paperly {
enum class Grade { again, hard, good, easy };

// Days until the question comes back after this grade: at least 1, and each better
// grade waits at least a day longer than Hard, so the choices never read the same.
int gradeDays(const ReviewState& state, Grade grade);
// The state after a grade given at now.
ReviewState graded(const ReviewState& state, Grade grade, std::time_t now);
// Questions come back at the start of a local day. days 0 is the start of today.
std::string dayStart(int days, std::time_t now);
std::string utcText(std::time_t time);

struct DueQuestion {
    NoteId note{};
    std::string prompt, title, book;
    Ink ink{};
    ReviewState review;
};
struct DueList {
    std::vector<DueQuestion> questions;  // Overdue first, oldest first; then never graded.
    int due{}, tomorrow{};               // Every question due now, and more by the end of tomorrow.
    std::string next;                    // The next due time after now; empty when there is none.
};
// Attached questions in notes outside Trash. No answer text is read here.
DueList dueQuestions(const std::filesystem::path& directory, unsigned limit, std::time_t now);

struct Answer {
    bool found{};
    std::u16string text;  // The paragraph the question marks; a whole block of code.
    bool code{};
    Appearance look;
};
Answer reviewAnswer(const std::filesystem::path& directory, NoteId note, std::int64_t key);
}
