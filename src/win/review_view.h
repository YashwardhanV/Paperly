#pragma once
// The chrome=new Review page (U5): one due question at a time across all notebooks.
// The answer is read from the library only when it is revealed, so no window holds it before.

#include "schedule.h"
#include "ui.h"

#include <windows.h>

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace paperly {
constexpr int reviewRound = 30;
constexpr int reviewRevealId = 1, reviewOpenId = 2, reviewEditId = 3, reviewEndId = 4, reviewContinueId = 5;
constexpr int reviewGradeBase = 10;  // Again, Hard, Good, Easy
constexpr int reviewQuestionId = 20, reviewAnswerId = 21, reviewDetailId = 22;

class ReviewView {
public:
    struct Host {
        std::function<DueList(unsigned limit)> due;
        std::function<Answer(NoteId note, std::int64_t key)> answer;
        // Saves in the background; a failure comes back through failed().
        std::function<void(const DueQuestion&, const ReviewState&)> grade;
        // Asks for new wording and saves it. Nothing when cancelled.
        std::function<std::optional<std::string>(const DueQuestion&)> reword;
        std::function<void(const DueQuestion&)> openNote;
        std::function<void()> close;
        std::function<void(const char*)> trace;
    };

    ReviewView() = default;
    ~ReviewView();
    ReviewView(const ReviewView&) = delete;
    ReviewView& operator=(const ReviewView&) = delete;

    void create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host);
    bool created() const { return window_ != nullptr; }
    void show(bool shown);
    // Reads the due questions and starts a round.
    void start();
    void place(int x, int y, int width, int height);
    void restyle();
    bool keyboard(const MSG& message);
    bool hasFocus() const;
    void focus();
    // The grade was not saved: the question comes again in this session.
    void failed(std::int64_t key);
    HWND handle() const { return window_; }

private:
    enum class Stage : unsigned char { question, answer, finished };
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK answerProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void paint(Canvas& c);
    void layout();
    void load();
    void ask();
    void reveal();
    void grade(Grade value);
    void finish();
    void edit();
    void run(int id);
    void clearAnswer();
    int height(HWND control, HFONT font, int width, int limit) const;
    int d(int value) const { return scaled(value, fonts_->dpi); }

    HWND window_{}, question_{}, answer_{}, detail_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    ChromeButton end_, open_, edit_, reveal_, continue_;
    std::array<ChromeButton, 4> grades_;
    std::vector<DueQuestion> queue_;
    std::map<std::int64_t, std::pair<DueQuestion, ReviewState>> graded_;  // This session's grades, with the question as asked.
    std::size_t at_{};
    int due_{}, done_{}, tomorrow_{}, line_{1};
    std::string next_;
    Stage stage_{Stage::finished};
    bool ruled_{}, compact_{};
    COLORREF paper_{}, ink_{}, rule_{};
    RECT card_{}, progress_{}, heading_{}, status_{}, book_{}, split_{}, caption_{}, prompt_{}, hint_{};
    HFONT large_{}, writing_{};
    UINT largeDpi_{};
    HBRUSH surface_{}, cardBrush_{};
    Canvas canvas_;
};
}
