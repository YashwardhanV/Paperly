#pragma once
// U4 sheets: a panel inside the window, over a dimmed scrim, that replaces the
// classic dialog boxes in chrome=new; and the popover, the same panel anchored
// to a row or the caret without dimming. A sheet runs its own message loop while
// its owner is disabled, as a dialog box does, so callers read the answer from
// run(). Its controls are native windows: focus, keys and Narrator come from
// Windows, and Sheet paints the panel and themes them from Theme.
//
// Keys: Tab and Shift+Tab stay inside the sheet, Esc cancels, Enter presses the
// focused button or else the default one. Focus returns to where it was.

#include "ui.h"

#include <windows.h>
#include <commctrl.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace paperly {
constexpr wchar_t sheetClass[] = L"Paperly.Sheet";
constexpr wchar_t sheetScrimClass[] = L"Paperly.SheetScrim";
// The answer field of a prompt keeps IDD_NAME's IDC_NAME, for tests.
constexpr int sheetFieldId = 331;
constexpr int sheetCloseId = 3;

struct SheetEnv {
    HWND owner{};
    const Theme* theme{};
    ChromeFonts* fonts{};
    // Full motion: the sheet fades in over 120 ms. Otherwise it appears at once.
    bool animate{};
    std::function<void(const char*)> trace;
};

enum class SheetKind : unsigned char {
    modal,    // Centred over a dimmed window, with a title row and a close button.
    popover,  // Anchored below a rectangle, no dimming; a click outside cancels.
};

struct SheetButton {
    int id{};
    std::wstring label;
    ButtonLook look{ButtonLook::secondary};
};

class Sheet;

// What a sheet holds. Sheet calls these on its own thread with its own message loop running.
class SheetContent {
public:
    virtual ~SheetContent() = default;
    // Make the controls as children of sheet.panel(), through sheet.child().
    virtual void create(Sheet& sheet) = 0;
    // The body's height in pixels for a body width in pixels.
    virtual int height(Sheet& sheet, int width) = 0;
    virtual void layout(Sheet& sheet, const RECT& body) = 0;
    virtual void paint(Sheet&, Canvas&, const RECT&) {}
    // WM_COMMAND from a child or a test. Return true when handled; the sheet then does not
    // close for an id that is one of its buttons.
    virtual bool command(Sheet&, int, int, HWND) { return false; }
    virtual std::optional<LRESULT> notify(Sheet&, NMHDR&) { return std::nullopt; }
    // Owner-drawn buttons other than the sheet's own.
    virtual bool draw(Sheet&, const DRAWITEMSTRUCT&) { return false; }
    // A key down for one of the sheet's windows, before the sheet's rules. true: consumed.
    virtual bool key(Sheet&, const MSG&) { return false; }
    virtual void timer(Sheet&, UINT_PTR) {}
    // Any other panel message.
    virtual std::optional<LRESULT> message(Sheet&, UINT, WPARAM, LPARAM) { return std::nullopt; }
    // Whether the sheet may close with id; false keeps it open, as for an empty required field.
    virtual bool closing(Sheet&, int) { return true; }
};

class Sheet {
public:
    Sheet(const SheetEnv& env, SheetContent& content, std::wstring title, SheetKind kind = SheetKind::modal);
    ~Sheet();
    Sheet(const Sheet&) = delete;
    Sheet& operator=(const Sheet&) = delete;

    // Setup, before run().
    void subtitle(std::wstring value) { subtitle_ = std::move(value); }
    // Panel width in DIP. fill() instead sizes it to the window, at most width by height DIP.
    void width(int dip) { width_ = dip; }
    void fill(int maxWidth, int maxHeight) { fillWidth_ = maxWidth; fillHeight_ = maxHeight; }
    // Popover: the screen rectangle it opens next to.
    void anchor(const RECT& screen) { anchor_ = screen; }
    // Footer buttons, left to right. defaultId is pressed by Enter.
    void buttons(std::vector<SheetButton> buttons, int defaultId);
    // The id Esc, the close button and a click outside a popover send. IDCANCEL by default.
    void cancelId(int id) { cancel_ = id; }
    // The control that has focus when the sheet opens.
    void initial(HWND control) { initial_ = control; }
    // The footer's left part, beside the buttons: content may place controls there.
    RECT footer() const { return footer_; }
    void footerHeight(int dip) { footerDip_ = dip; }

    // Shows the sheet, runs until end(), and returns the id that closed it.
    int run();
    void end(int id);
    // Cancels the sheet, for a Quick Note that arrives meanwhile. False when it is already closing.
    bool dismiss();
    bool open() const { return running_; }

    HWND panel() const { return panel_; }
    HWND owner() const { return env_.owner; }
    const Theme& theme() const { return *env_.theme; }
    ChromeFonts& fonts() const { return *env_.fonts; }
    const SheetEnv& env() const { return env_; }
    int d(int dip) const;
    // A child control of the panel, themed. Text edits get a rounded field painted behind them.
    HWND child(const wchar_t* kind, const wchar_t* text, DWORD style, int id, DWORD extended = 0);
    // Places a field (an edit made by child) inside area, which Sheet paints as a rounded field.
    void place(HWND field, const RECT& area);
    ChromeButton* button(int id);
    void enable(int id, bool enabled);
    // Lays out again after content changed size.
    void relayout();
    void invalidate(const RECT* area = nullptr);
    // A short status the sheet announces through UI Automation.
    void announce(const std::wstring& text);

    // The open sheet, if any, so the owner can move it with the window.
    static Sheet* current();
    void follow();

private:
    struct Field {
        HWND window{};
        RECT area{};
    };
    static LRESULT CALLBACK panelProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK scrimProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void create();
    void layout();
    void paint(HDC dc);
    bool keyboard(MSG& message);
    bool within(HWND window) const;
    void fade();
    void restyle();

    SheetEnv env_;
    SheetContent& content_;
    std::wstring title_, subtitle_;
    SheetKind kind_;
    int width_{440}, fillWidth_{}, fillHeight_{}, footerDip_{64};
    std::optional<RECT> anchor_;
    std::vector<SheetButton> buttonSpecs_;
    std::vector<std::unique_ptr<ChromeButton>> buttons_;
    ChromeButton close_;
    int default_{IDOK}, cancel_{IDCANCEL}, result_{IDCANCEL};
    HWND panel_{}, scrim_{}, initial_{}, restore_{}, last_{}, status_{};
    RECT footer_{}, body_{};
    std::vector<Field> fields_;
    Canvas canvas_;
    HBRUSH surface_{}, field_{};
    bool running_{}, done_{}, quit_{};
    int quitCode_{};
    int alpha_{};
    Sheet* previous_{};
    // What this sheet blocks: the window, or the sheet that opened this one.
    HWND blocked_{};
};

// A message and up to three buttons. Returns the id of the button chosen, or cancelId.
struct ConfirmSpec {
    std::wstring title, message;
    std::vector<SheetButton> buttons;
    int defaultId{IDCANCEL};
    int cancelId{IDCANCEL};
};
int confirmSheet(const SheetEnv& env, const ConfirmSpec& spec);

// One line of text. Empty optional: cancelled. A field that is not optional must hold
// something other than spaces before Enter is accepted.
struct PromptSpec {
    std::wstring title, label, initial, cue;
    std::wstring accept{L"Save"};
    bool optional{};
    int limit{256};
    // A popover opens below this screen rectangle; without one, a modal sheet.
    std::optional<RECT> anchor;
};
std::optional<std::wstring> promptSheet(const SheetEnv& env, const PromptSpec& spec);
}
