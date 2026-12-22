// U5: the review schedule, the due list and answers read from a real library.
#include "schedule.h"
#include "store.h"

#include <cmath>
#include <cstdio>
#include <iostream>
#include <random>
#include <stdexcept>

using namespace paperly;

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::time_t noon = 1796126400;  // 2026-12-01 12:00:00 UTC

void schedule() {
    const ReviewState fresh{1};
    check(gradeDays(fresh, Grade::again) == 1 && gradeDays(fresh, Grade::hard) == 2 &&
          gradeDays(fresh, Grade::good) == 3 && gradeDays(fresh, Grade::easy) == 6, "first intervals");
    auto s = graded(fresh, Grade::good, noon);
    check(s.key == 1 && s.reviews == 1 && !s.lapses && s.interval == 3 && s.ease == 2.5 && s.due == dayStart(3, noon),
          "first good");
    s = graded(s, Grade::good, noon);
    check(s.interval == 7.5 && s.ease == 2.5 && s.due == dayStart(8, noon), "good multiplies by ease");
    check(std::abs(graded(s, Grade::hard, noon).interval - 9) < 1e-6 && graded(s, Grade::hard, noon).ease == 2.5, "hard");
    const auto easy = graded(s, Grade::easy, noon);
    check(std::abs(easy.interval - 24.375) < 1e-6 && easy.ease == 2.6, "easy");
    const auto again = graded(s, Grade::again, noon);
    check(again.interval == 1 && again.ease == 2.3 && again.lapses == 1 && again.reviews == 3, "again");
    std::mt19937 random(5);
    for (int run = 0; run < 200; ++run) {
        ReviewState state{7};
        for (int i = 0; i < 60; ++i) {
            const int again_ = gradeDays(state, Grade::again), hard = gradeDays(state, Grade::hard),
                      good = gradeDays(state, Grade::good), best = gradeDays(state, Grade::easy);
            check(again_ == 1 && hard >= again_ && good >= hard && best >= good && best <= 3650, "grades out of order");
            check(hard >= 3650 || (good > hard && (best > good || good >= 3650)), "two grades wait the same time");
            state = graded(state, static_cast<Grade>(random() % 4), noon);
            check(state.ease >= 1.3 && state.ease <= 3.0 && state.interval >= 1 && state.lapses <= state.reviews &&
                  state.due.size() == 19 && state.due > utcText(noon), "state out of range");
        }
    }
    check(utcText(noon) == "2026-12-01 12:00:00", "UTC text");
}

void library(const std::filesystem::path& directory) {
    Store store(directory);
    Note first{0, 0, "a", "Heap\nA tree in an array\nif (x) {\n}\nLast", "Heap"};
    first.styles.resize(5);
    first.styles[2].role = first.styles[3].role = Role::code;
    first.annotations = {{5, true, "What is a heap?"}, {24, true, "Show the code"}, {0, false, "Mark"},
                         {-1, true, "Detached", u"x"}};
    first = store.save(first, "one");
    Note second{0, 0, "b", "Mitosis\nCells divide", "Mitosis"};
    second.annotations = {{8, true, "What is mitosis?"}};
    second = store.save(second, "two");
    auto due = dueQuestions(directory, 30, noon);
    check(due.due == 3 && due.questions.size() == 3 && !due.tomorrow && due.next.empty(), "never graded is due");
    check(due.questions[0].prompt == "What is a heap?" && due.questions[0].title == "Heap" &&
          due.questions[0].book == "Inbox", "due fields");

    // Overdue comes first, oldest first; a grade writes no revision.
    auto state = second.annotations[0].review;
    state = graded(state, Grade::again, noon - 10 * 86400);
    check(store.grade(second.id, state) && !store.grade(second.id, state), "a grade is written once");
    check(store.load(second.id)->revision == second.revision && store.revisions(second.id).empty() &&
          store.load(second.id)->annotations[0].review == state, "a grade is not an edit");
    due = dueQuestions(directory, 30, noon);
    check(due.due == 3 && due.questions[0].note == second.id && due.questions[1].note == first.id, "overdue first");
    check(dueQuestions(directory, 1, noon).questions.size() == 1 && dueQuestions(directory, 1, noon).due == 3, "round limit");
    state = graded(state, Grade::again, noon);
    check(store.grade(second.id, state), "second grade");
    due = dueQuestions(directory, 30, noon);
    check(due.due == 2 && due.tomorrow == 1 && due.next == state.due, "due tomorrow");
    LibraryQuery query;
    query.counts = true;
    check(browse(directory, query).due >= 2, "sidebar count");

    auto answer = reviewAnswer(directory, first.id, first.annotations[0].review.key);
    check(answer.found && !answer.code && answer.text == u"A tree in an array", "paragraph answer");
    answer = reviewAnswer(directory, first.id, first.annotations[1].review.key);
    check(answer.found && answer.code && answer.text == u"if (x) {\n}", "code answer");
    check(!reviewAnswer(directory, first.id, 12345).found &&
          !reviewAnswer(directory, first.id, first.annotations[3].review.key).found, "missing answer");

    store.rewordQuestion(first.id, first.annotations[0].review.key, "Define a heap");
    const auto reworded = *store.load(first.id);
    check(reworded.annotations[0].label == "Define a heap" && reworded.body == first.body &&
          reworded.annotations[0].review == first.annotations[0].review && reworded.revision == first.revision + 1, "reword");
    bool refused{};
    try { store.rewordQuestion(first.id, first.annotations[0].review.key, ""); } catch (const StoreError&) { refused = true; }
    check(refused && store.load(first.id)->annotations[0].label == "Define a heap", "an empty prompt is refused");
    store.trash(first.id, true);
    check(dueQuestions(directory, 30, noon).due == 0, "Trash is not reviewed");
    store.trash(first.id, false);
    check(dueQuestions(directory, 30, noon).due == 2, "restored questions return");
}
}

int main() {
    const auto directory = std::filesystem::temp_directory_path() / ("paperly-schedule-" + std::to_string(std::random_device{}()));
    int result = 0;
    try {
        schedule();
        library(directory);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
