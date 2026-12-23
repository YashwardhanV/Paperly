#pragma once
// Shared pieces of the chrome=new interface (U1, U2): the type ramp, friendly
// dates and owner-drawn buttons. Every colour comes from Theme.

#include "canvas.h"
#include "theme.h"

#include <windows.h>

#include <optional>
#include <string>

namespace paperly {
inline int scaled(int dip, UINT dpi) { return MulDiv(dip, static_cast<int>(dpi ? dpi : 96), 96); }
// The window's own WS_VISIBLE style. IsWindowVisible also asks every parent, and on a desktop
// that is not on screen (the test harness) even the frame reports hidden.
inline bool shownStyle(HWND window) { return window && (GetWindowLongW(window, GWL_STYLE) & WS_VISIBLE) != 0; }

// The type ramp in docs/UI-REBUILD.md: Segoe UI Variable Text when installed, else Segoe UI.
struct ChromeFonts {
    HFONT body{};      // 13.5
    HFONT strong{};    // 13.5 semibold
    HFONT snippet{};   // 12.5
    HFONT meta{};      // 12
    HFONT caps{};      // 11.5 semibold, for capitals labels
    HFONT title{};     // 14 semibold, note list titles
    HFONT heading{};   // 17 semibold
    HFONT input{};     // 17, the palette query
    UINT dpi{};

    ChromeFonts() = default;
    ~ChromeFonts();
    ChromeFonts(const ChromeFonts&) = delete;
    ChromeFonts& operator=(const ChromeFonts&) = delete;
    // Recreates every font for dpi. Does nothing when dpi is unchanged.
    void create(UINT dpi);
    void destroy();
};

// "today 9:41", "yesterday", "8 Dec" or "8 Dec 2024", in local time, from SQLite
// UTC text such as "2026-12-08 09:41:00". Empty when the text is not a time.
std::wstring friendlyDate(const std::string& utc);
// SQLite UTC text as local time. Nothing when the text is not a time.
std::optional<SYSTEMTIME> localTime(const std::string& utc);
std::wstring friendlyDate(const SYSTEMTIME& local, const SYSTEMTIME& now);
// Capitals for an 11.5 caps label.
std::wstring capitals(std::wstring text);
// Scroll bars of a list follow the scheme: dark ones on a dark theme, system ones in high contrast.
void themeScrollbars(HWND control, const Theme& theme);

enum class ButtonLook : unsigned char {
    icon,      // 30x30 icon button, hover fill.
    primary,   // Accent fill, onAccent text: New note, Done.
    quiet,     // Text button with a hover fill: Format, Study, Retry.
    chip,      // Radio chip, 26 high; on: ink fill with paper text.
    pill,      // The title bar search pill.
    caption,   // Accent text on hover, for the toast's Undo.
    // U4 sheets and Settings.
    secondary, // Outlined button: Cancel, Choose folder.
    danger,    // Danger fill: Delete forever.
    segment,   // One choice of a segmented control; on: a raised card on the track.
    toggle,    // A 40x22 switch; the label is drawn by the container.
    check,     // A check box and its label.
    card,      // A choice card: label in semibold, hint below it.
    suggested, // A card with an accent ring that is not a checked state: Good in Review.
    tile,      // U6 Sort Inbox: a card with a keycap, a notebook's cover and its name; on: the suggestion.
};

// The track behind a segmented control's choices.
COLORREF segmentTrack(const Theme& theme);
// Gives a native control the scheme's look: dark scroll bars, edit and combo boxes on a dark
// theme, system colours in high contrast. Colours still come from WM_CTLCOLOR* in the parent.
void themeControl(HWND control, const Theme& theme);

// U3 chips: owner-drawn BUTTONs whose window text is their accessible name.
// A margin chip is 28 DIP: a ribbon icon, or a "?" disc for a margin question.
void drawMarginChip(const DRAWITEMSTRUCT& item, const Theme& theme, const ChromeFonts& fonts, bool question, Canvas& canvas);
// A code block's chip: its language (or "Code") and a Copy button face.
int codeChipWidth(HWND button, const ChromeFonts& fonts, const std::wstring& language);
void drawCodeChip(const DRAWITEMSTRUCT& item, const Theme& theme, const ChromeFonts& fonts, const std::wstring& language,
                  Canvas& canvas);

// An owner-drawn BUTTON. The window text is its accessible name; label is what
// it shows (none for icon buttons). The parent forwards WM_DRAWITEM to draw().
class ChromeButton {
public:
    ChromeButton() = default;
    ~ChromeButton();
    ChromeButton(const ChromeButton&) = delete;
    ChromeButton& operator=(const ChromeButton&) = delete;

    HWND create(HWND parent, UINT id, ButtonLook look, const wchar_t* name, std::optional<Icon> icon = {},
                std::wstring label = {}, std::wstring hint = {});
    // Turns an existing push button into this owner-drawn look.
    void adopt(HWND button, ButtonLook look, std::optional<Icon> icon = {}, std::wstring hint = {});
    bool draw(const DRAWITEMSTRUCT& item, const Theme& theme, const ChromeFonts& fonts);
    void label(std::wstring value);
    void hint(std::wstring value);
    void icon(std::optional<Icon> value);
    // A keycap before the label, and a notebook cover after it on a tile (U6).
    void badge(std::wstring value);
    void swatch(std::optional<COLORREF> value);
    // Chips and toggles: checked state, reported to assistive technology too.
    void on(bool value);
    // True for a segment, card, switch or check box: Space chooses it, and Enter in a sheet
    // presses the default button instead, as in a dialog box.
    static bool isChoice(HWND button);
    bool on() const { return on_; }
    HWND handle() const { return window_; }
    // The width the label and icon need at dpi, for layout.
    int preferredWidth(const ChromeFonts& fonts) const;

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);
    HWND window_{};
    ButtonLook look_{};
    std::optional<Icon> icon_;
    std::wstring label_, hint_, badge_;
    std::optional<COLORREF> swatch_;
    int badgeWidth(const ChromeFonts& fonts) const;
    bool on_{}, hot_{}, tracking_{};
    Canvas canvas_;
};
}
