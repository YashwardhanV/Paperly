#pragma once
// The Ctrl+K palette for chrome=new (U1): one owned popup that searches notes,
// commands and notebooks. Focus stays in the query box; Up and Down move the
// selection, Enter opens it, Tab changes what the search covers. Note searches
// run on the Reader's palette channel, so typing never waits for SQLite.

#include "commands.h"
#include "reader.h"
#include "ui.h"

#include <windows.h>
#include <commctrl.h>

#include <chrono>
#include <functional>
#include <string>
#include <vector>

namespace paperly {
// Control ids inside the palette window, for tests.
constexpr int paletteQueryId = 1, paletteListId = 2, paletteFooterId = 3, paletteChipBase = 10, paletteBookChip = 14;

class Palette {
public:
    struct Host {
        std::function<void(const Hit&)> openNote;
        std::function<void(UINT)> runCommand;
        std::function<void(NoteId)> openNotebook;
        std::function<CommandState()> state;
        std::function<void(const char*)> trace;
        std::function<void()> closed;
    };

    Palette() = default;
    ~Palette();
    Palette(const Palette&) = delete;
    Palette& operator=(const Palette&) = delete;

    void create(HWND owner, Reader& reader, const Theme& theme, ChromeFonts& fonts, Host host);
    // Opens with text in the query box: ">" lists commands, "#name " filters by notebook.
    void open(std::wstring_view text = {});
    void close();
    bool isOpen() const { return open_; }
    bool created() const { return panel_ != nullptr; }
    // True for messages to the palette's windows. handled is set when the key was consumed.
    bool owns(const MSG& message) const;
    bool keyboard(const MSG& message);
    void receive(std::uint64_t serial);
    void notebooks(const std::vector<Notebook>& books);
    void restyle();

private:
    enum class Kind : unsigned char { header, note, command, notebook, more, empty, widen };
    struct Row {
        Kind kind{};
        std::size_t index{};
        const CommandInfo* command{};
        std::wstring text{};
        int extra{};  // further matches in the same note, folded into its first row
    };
    enum class Mode : unsigned char { everything, titles, body, exact };

    static LRESULT CALLBACK panelProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK scrimProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK queryProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void layout();
    void paint(HDC dc);
    void search();
    void requestNotes(bool append);
    void rebuild(bool keepSelection);
    void select(int index, bool announceRow = true);
    void move(int delta);
    void activate();
    void chooseMode(Mode mode);
    void chooseBook();
    void filterBook(NoteId book);
    LRESULT customDraw(NMLVCUSTOMDRAW& draw);
    void drawRow(Canvas& canvas, const Row& row, const RECT& area, bool selected);
    std::wstring describe(const Row& row) const;
    std::wstring bookName(NoteId id) const;
    COLORREF cover(NoteId id) const;
    int d(int value) const;
    bool selectable(int index) const;

    HWND owner_{}, scrim_{}, panel_{}, query_{}, list_{}, footer_{};
    HIMAGELIST rows_{};
    Reader* reader_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    ChromeButton chips_[4], bookChip_;
    Canvas canvas_, rowCanvas_;
    HBRUSH paper_{};
    bool open_{}, closing_{}, commandsOnly_{}, more_{}, waiting_{}, enterPending_{};
    Mode mode_{Mode::everything};
    NoteId book_{};
    std::wstring text_, noteQuery_;
    std::vector<Notebook> books_;
    std::vector<Hit> hits_;
    std::vector<Row> results_;
    int selected_{-1};
    std::uint64_t serial_{};
    std::chrono::steady_clock::time_point requested_{};
    int total_{-1};
    std::wstring footerText_;
};
}
