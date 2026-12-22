#pragma once
// The chrome=new Study panel (U5): Outline, Ribbons and Questions tabs over one native list,
// a card for marks that lost their paragraph, and the question card of revision mode.

#include "commands.h"
#include "editor_document.h"
#include "ui.h"

#include <windows.h>

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace paperly {
constexpr int studyWidth = 320, studyDock = 232;
// Revision mode's buttons, sent to the window as commands.
constexpr UINT studyTabBase = 900, studyBack = 904, studyReveal = 905, studyForward = 906;
// The bottom row and the placement card.
constexpr UINT studyRemove = 907;

enum class StudyTab : unsigned char { outline, ribbons, questions };

// What the panel shows in revision mode.
struct RevisionCard {
    struct Row { std::wstring prompt; bool revealed{}; };
    std::vector<Row> rows;
    std::size_t current{};
    bool shown{};  // The current answer is revealed.
};

class StudyView {
public:
    struct Host {
        std::function<void(UINT)> command;
        // gotoMark, reattach, removeMark or renameMark for an annotation index, or gotoMark with
        // outline set for a text position.
        std::function<void(UINT id, int value, bool outline)> mark;
        // A question picked in the list during revision.
        std::function<void(int)> pick;
    };
    static constexpr UINT renameMark = 908;

    ~StudyView();
    void create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host);
    bool created() const { return window_ != nullptr; }
    void restyle();
    // docked: a strip under the page, for revision in a narrow window.
    void place(int x, int y, int width, int height, bool docked);
    void hide();
    void open(StudyTab tab, const EditorDocument& doc);
    void refresh(const EditorDocument& doc);
    StudyTab tab() const { return tab_; }
    // Selects an annotation's row, on the tab it belongs to.
    void select(int annotation, const EditorDocument& doc);
    void revise(const RevisionCard& card);
    void endRevision(const EditorDocument& doc);
    bool keyboard(const MSG& message);
    bool hasFocus() const;
    HWND handle() const { return window_; }
    HWND list() const { return list_; }
    HWND revealButton() const;
    // Where F6 lands.
    HWND target() const { return revising_ ? revealButton() : list_; }

private:
    struct Row {
        int value{};           // Annotation index, or a text position on the Outline tab.
        bool question{}, detached{};
        int level{};
        std::wstring text, detail;
    };
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK listProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    ChromeButton& button(UINT id);
    void layout();
    void fill();
    void paint(Canvas& c);
    void drawRow(const DRAWITEMSTRUCT& item);
    int selected() const;
    const Row* placement() const;
    int measure(const std::wstring& text, HFONT font, int width, int limit) const;
    COLORREF amber() const;
    int d(int value) const { return scaled(value, fonts_->dpi); }

    HWND window_{}, list_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    std::array<ChromeButton, 3> tabs_;
    ChromeButton close_, back_, reveal_, forward_, reattach_, detach_, start_, remove_;
    std::vector<Row> rows_;
    std::array<int, 3> counts_{};
    StudyTab tab_{StudyTab::questions};
    RevisionCard card_;
    bool revising_{}, docked_{}, filling_{};
    RECT question_{}, amber_{}, empty_{};
    Canvas canvas_, rowCanvas_;
    HBRUSH surface_{}, cardBrush_{}, amberBrush_{};
};
}
