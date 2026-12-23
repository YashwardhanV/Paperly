#pragma once
// U4: the Settings page for chrome=new (canvas board 11). A view in the content area,
// beside the sidebar, that replaces the View menu, the Quick Note shortcut menu and
// File > Back Up and Restore. Sections on the left; one page of native controls on the
// right that scrolls. Each choice runs the same command the palette and menus run, and
// is written to writing.ini at once.

#include "ui.h"

#include <windows.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace paperly {
// Control ids, for tests.
constexpr int settingsThemeBase = 500;    // Follow Windows, Light, Dark
constexpr int settingsPaperBase = 510;    // Notebook, Clean, Study for new notebooks
constexpr int settingsZoomOut = 520, settingsZoomIn = 521, settingsZoomReset = 522, settingsZoomValue = 523;
constexpr int settingsAutoformat = 530, settingsHideToolbar = 531, settingsToolbar = 532, settingsWrap = 533;
constexpr int settingsJournal = 534;       // Opens a menu of notebooks for Today
constexpr int settingsHotkeyBase = 540;   // Ctrl+Alt+N, Ctrl+Alt+Shift+N, Off
constexpr int settingsMotionBase = 550;   // Follow Windows, Full, Reduced, Off
constexpr int settingsBackup = 560, settingsOpenFolder = 561, settingsRestore = 562, settingsLocation = 563;
constexpr int settingsAutoBackup = 564, settingsBackupFolder = 565, settingsChangeFolder = 566, settingsOpenBackups = 567,
              settingsUsualFolder = 568, settingsBackupStatus = 569;
constexpr int settingsQuickBook = 536;    // Opens a menu of notebooks for Quick Note
constexpr int settingsKeyboard = 535;     // Opens the keyboard sheet
constexpr int settingsSectionBase = 570;  // The section list on the left
constexpr int settingsContentId = 590;

struct SettingsState {
    UINT theme{};          // systemTheme, lightTheme, darkTheme
    int zoom{100};
    bool autoformat{}, hideToolbar{}, toolbar{}, wrap{};
    UINT hotkey{};         // hotkeyDefault, hotkeyAlternate, hotkeyOff
    int motion{};
    int newPaper{-1};
    std::wstring journal;  // The notebook Today uses
    std::wstring quickBook;  // The notebook Quick Note opens in
    std::wstring library;  // The data folder
    bool autoBackup{}, usualFolder{true};
    std::wstring backups;       // Where the daily copies go
    std::wstring backupStatus;  // The last one, or what went wrong
    std::wstring version;
};

class SettingsView {
public:
    struct Host {
        std::function<void(UINT)> command;     // Runs a window command, such as darkTheme or zoomIn.
        std::function<SettingsState()> state;
        std::function<void(int)> newPaper;     // -1, 0, 1 or 2
        std::function<void()> openFolder;
        std::function<void()> close;
        std::function<void(HWND button)> chooseJournal;
        std::function<void(HWND button)> chooseQuickBook;
        std::function<void(int)> backups;      // A settings…Backup… button: the switch and the folder
    };

    SettingsView() = default;
    ~SettingsView();
    SettingsView(const SettingsView&) = delete;
    SettingsView& operator=(const SettingsView&) = delete;

    void create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host);
    bool created() const { return window_ != nullptr; }
    void show(bool shown);
    bool visible() const { return shown_; }
    void place(int x, int y, int width, int height);
    // Reads the window's state into the controls.
    void refresh();
    void restyle();
    bool keyboard(MSG& message);
    bool hasFocus() const;
    void focus();
    void focusBackups();
    HWND handle() const { return window_; }

private:
    enum class Kind : unsigned char { heading, label, note, control, wide };
    struct Item {
        HWND window{};
        Kind kind{};
        int section{};
        int x{}, y{}, width{}, height{};  // DIP, in page coordinates; x and width < 0 follow the page
    };
    static LRESULT CALLBACK frameProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK pageProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT frame(UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT page(UINT message, WPARAM wParam, LPARAM lParam);
    void build();
    void layout();
    void arrange();
    void scrollTo(int offset);
    void reveal(HWND control);
    void command(int id);
    void drawPaper(const DRAWITEMSTRUCT& item, int preset);
    HWND text(const wchar_t* value, Kind kind, int section);
    ChromeButton& button(int id, ButtonLook look, const wchar_t* name, const wchar_t* label = nullptr,
                         std::optional<Icon> icon = {});
    int d(int value) const;

    HWND parent_{}, window_{}, page_{};
    const Theme* theme_{};
    ChromeFonts* fonts_{};
    Host host_;
    std::vector<std::unique_ptr<ChromeButton>> buttons_;
    std::array<HWND, 3> papers_{};
    std::vector<Item> items_;
    std::vector<int> sectionTop_;  // Pixel offset of each section on the page
    std::vector<int> dividers_;    // Lines between the Writing switches, in page pixels
    RECT locationArea_{}, backupsArea_{};
    HWND zoomValue_{}, location_{}, title_{}, backups_{}, backupStatus_{};
    HBRUSH surface_{}, mica_{}, field_{};
    Canvas canvas_, pageCanvas_, paperCanvas_;
    int scroll_{}, pageHeight_{}, current_{};
    bool shown_{}, arranging_{};
    SettingsState state_{};
};
}
