#include "settings_view.h"
#include "commands.h"
#include "uia.h"

#include <commctrl.h>
#include <oleacc.h>
#include <windowsx.h>

#include <algorithm>
#include <stdexcept>

namespace paperly {
namespace {
constexpr wchar_t frameClass[] = L"Paperly.Settings";
constexpr wchar_t pageClass[] = L"Paperly.SettingsPage";
constexpr int navWidth = 200, column = 660, pagePad = 40;
constexpr const wchar_t* sections[]{L"Appearance", L"Writing", L"Quick Note", L"Motion", L"Library & backups", L"Keyboard", L"About"};
constexpr int sectionCount = 7;

void registerClass(const wchar_t* name, WNDPROC proc) {
    WNDCLASSEXW kind{};
    kind.cbSize = sizeof(kind);
    kind.lpfnWndProc = proc;
    kind.hInstance = GetModuleHandleW(nullptr);
    kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    kind.lpszClassName = name;
    RegisterClassExW(&kind);
}

struct Paper {
    const wchar_t* name;
    const wchar_t* hint;
};
constexpr Paper papers[]{{L"Notebook", L"Handwriting, ruled"}, {L"Clean", L"Reading font, plain"},
                         {L"Study", L"Ruled, wide margin"}};
}

SettingsView::~SettingsView() {
    if (surface_) DeleteObject(surface_);
    if (mica_) DeleteObject(mica_);
    if (field_) DeleteObject(field_);
}

int SettingsView::d(int value) const {
    return scaled(value, fonts_ && fonts_->dpi ? fonts_->dpi : GetDpiForWindow(parent_));
}

void SettingsView::create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host) {
    parent_ = parent;
    theme_ = &theme;
    fonts_ = &fonts;
    host_ = std::move(host);
    static bool registered{};
    if (!registered) {
        registerClass(frameClass, frameProc);
        registerClass(pageClass, pageProc);
        registered = true;
    }
    const auto instance = GetModuleHandleW(nullptr);
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, frameClass, L"Settings", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, parent, nullptr, instance, nullptr);
    if (!window_) throw std::runtime_error("Could not create Settings");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Settings", ROLE_SYSTEM_PANE, 0);
    title_ = CreateWindowExW(0, L"STATIC", L"Settings", WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 0, 0, 0, 0, window_, nullptr,
                             instance, nullptr);
    page_ = CreateWindowExW(WS_EX_CONTROLPARENT, pageClass, L"Settings page", WS_CHILD | WS_VISIBLE | WS_VSCROLL |
                            WS_CLIPCHILDREN, 0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(settingsContentId)),
                            instance, nullptr);
    if (!page_) throw std::runtime_error("Could not create Settings");
    SetWindowLongPtrW(page_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(page_, L"Settings", ROLE_SYSTEM_PANE, 0);
    build();
    restyle();
}

HWND SettingsView::text(const wchar_t* value, Kind kind, int section) {
    const auto control = CreateWindowExW(0, L"STATIC", value, WS_CHILD | WS_VISIBLE | SS_NOPREFIX |
                                         (kind == Kind::note ? SS_EDITCONTROL : SS_ENDELLIPSIS), 0, 0, 0, 0, page_,
                                         nullptr, GetModuleHandleW(nullptr), nullptr);
    items_.push_back({control, kind, section});
    return control;
}

ChromeButton& SettingsView::button(int id, ButtonLook look, const wchar_t* name, const wchar_t* label,
                                   std::optional<Icon> icon) {
    auto made = std::make_unique<ChromeButton>();
    const auto parent = id >= settingsSectionBase && id < settingsSectionBase + sectionCount ? window_ : page_;
    made->create(parent, static_cast<UINT>(id), look, name, icon, label ? std::wstring(label) : std::wstring{});
    // BN_SETFOCUS lets the page scroll the focused control into view.
    SetWindowLongW(made->handle(), GWL_STYLE, GetWindowLongW(made->handle(), GWL_STYLE) | BS_NOTIFY);
    ShowWindow(made->handle(), SW_SHOWNA);
    buttons_.push_back(std::move(made));
    return *buttons_.back();
}

void SettingsView::build() {
    constexpr Icon sectionIcons[]{Icon::sun, Icon::note, Icon::plus, Icon::history, Icon::notebook, Icon::keyboard, Icon::info};
    for (int i = 0; i < sectionCount; ++i)
        button(settingsSectionBase + i, ButtonLook::quiet, sections[i], sections[i], sectionIcons[i]);
    buttons_.front()->on(true);
    // Items record their section; layout() places them in page order.
    const auto control = [&](HWND window, int section) { items_.push_back({window, Kind::control, section}); };
    // Appearance.
    text(L"Appearance", Kind::heading, 0);
    text(L"Theme", Kind::label, 0);
    constexpr const wchar_t* themes[]{L"Follow Windows", L"Light", L"Dark"};
    for (int i = 0; i < 3; ++i)
        control(button(settingsThemeBase + i, ButtonLook::segment, (std::wstring(L"Theme: ") + themes[i]).c_str(), themes[i]).handle(), 0);
    text(L"Default paper for new notebooks", Kind::label, 0);
    text(L"Notebooks you create from now on start with this paper. Night needs the dark theme, so it follows the "
         L"Dark choice above.", Kind::note, 0);
    for (int i = 0; i < 3; ++i) {
        papers_[i] = CreateWindowExW(0, L"BUTTON", (std::wstring(L"New notebook paper: ") + papers[i].name + L", " +
                                     papers[i].hint).c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW | BS_NOTIFY,
                                     0, 0, 0, 0, page_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(settingsPaperBase + i)),
                                     GetModuleHandleW(nullptr), nullptr);
        setRole(papers_[i], ROLE_SYSTEM_RADIOBUTTON);
        control(papers_[i], 0);
    }
    text(L"Zoom", Kind::label, 0);
    control(button(settingsZoomOut, ButtonLook::secondary, L"Zoom out", L"\u2212").handle(), 0);
    zoomValue_ = CreateWindowExW(0, L"STATIC", L"100 %", WS_CHILD | WS_VISIBLE | SS_CENTER | SS_NOPREFIX, 0, 0, 0, 0, page_,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(settingsZoomValue)), GetModuleHandleW(nullptr),
                                 nullptr);
    control(zoomValue_, 0);
    control(button(settingsZoomIn, ButtonLook::secondary, L"Zoom in", L"+").handle(), 0);
    control(button(settingsZoomReset, ButtonLook::secondary, L"Reset zoom to 100 percent", L"Reset").handle(), 0);
    // Writing.
    text(L"Writing", Kind::heading, 1);
    struct Toggle {
        int id;
        const wchar_t* title;
        const wchar_t* note;
    };
    constexpr Toggle toggles[]{
        {settingsAutoformat, L"Format as you type", L"# heading, - list, > quote, ``` code, also in pasted Markdown. Ctrl+Z right after turns it back."},
        {settingsHideToolbar, L"Hide the toolbar while typing", L"It comes back when you move the pointer or press Alt."},
        {settingsToolbar, L"Show the format toolbar", L"Paragraph style, bold, lists and paper above the page."},
        {settingsWrap, L"Word wrap", L"Long lines wrap at the edge of the page."},
    };
    for (const auto& toggle : toggles) {
        text(toggle.title, Kind::label, 1);
        text(toggle.note, Kind::note, 1);
        control(button(toggle.id, ButtonLook::toggle, toggle.title).handle(), 1);
    }
    text(L"Notebook for Today", Kind::label, 1);
    text(L"Ctrl+D opens today\u2019s note there, or starts one.", Kind::note, 1);
    control(button(settingsJournal, ButtonLook::secondary, L"Notebook for Today", L"Journal").handle(), 1);
    // Quick Note.
    text(L"Quick Note", Kind::heading, 2);
    text(L"Shortcut from anywhere", Kind::label, 2);
    constexpr const wchar_t* keys[]{L"Ctrl+Alt+N", L"Ctrl+Alt+Shift+N", L"Off"};
    for (int i = 0; i < 3; ++i)
        control(button(settingsHotkeyBase + i, ButtonLook::segment, (std::wstring(L"Quick Note shortcut: ") + keys[i]).c_str(),
                       keys[i]).handle(), 2);
    text(L"When another program already uses Ctrl+Alt+N, Paperly takes Ctrl+Alt+Shift+N instead.", Kind::note, 2);
    text(L"Notebook for Quick Note", Kind::label, 2);
    text(L"New Quick Notes go here. The title bar of a Quick Note can choose another one.", Kind::note, 2);
    control(button(settingsQuickBook, ButtonLook::secondary, L"Notebook for Quick Note", L"Inbox").handle(), 2);
    // Motion.
    text(L"Motion", Kind::heading, 3);
    constexpr const wchar_t* motions[]{L"Follow Windows", L"Full", L"Reduced", L"Off"};
    for (int i = 0; i < 4; ++i)
        control(button(settingsMotionBase + i, ButtonLook::segment, (std::wstring(L"Motion: ") + motions[i]).c_str(),
                       motions[i]).handle(), 3);
    text(L"Follow Windows uses the Animation effects setting. Reduced keeps short fades; Off shows every change at once.",
         Kind::note, 3);
    // Library and backups.
    text(L"Library & backups", Kind::heading, 4);
    text(L"Library location", Kind::label, 4);
    location_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL, 0, 0, 0, 0,
                                page_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(settingsLocation)), GetModuleHandleW(nullptr),
                                nullptr);
    nameControl(location_, L"Library location");
    control(location_, 4);
    control(button(settingsBackup, ButtonLook::primary, L"Back up now", L"Back up now\u2026").handle(), 4);
    control(button(settingsRestore, ButtonLook::secondary, L"Restore from a backup", L"Restore from a backup\u2026").handle(), 4);
    control(button(settingsOpenFolder, ButtonLook::secondary, L"Open data folder", L"Open data folder").handle(), 4);
    text(L"Back up now saves a checked copy wherever you choose, such as a USB drive or a OneDrive folder. Restoring "
         L"opens the backup and keeps the current library.", Kind::note, 4);
    text(L"Back up every day", Kind::label, 4);
    text(L"A checked copy once a day, from a minute after Paperly starts. The last 7 days and 4 earlier weeks are kept.", Kind::note, 4);
    control(button(settingsAutoBackup, ButtonLook::toggle, L"Back up every day").handle(), 4);
    text(L"Folder for daily backups", Kind::label, 4);
    backups_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL, 0, 0, 0, 0,
                               page_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(settingsBackupFolder)), GetModuleHandleW(nullptr),
                               nullptr);
    nameControl(backups_, L"Folder for daily backups");
    control(backups_, 4);
    control(button(settingsChangeFolder, ButtonLook::secondary, L"Change the folder for daily backups", L"Change folder\u2026").handle(), 4);
    control(button(settingsOpenBackups, ButtonLook::secondary, L"Open the folder for daily backups", L"Open folder").handle(), 4);
    control(button(settingsUsualFolder, ButtonLook::secondary, L"Use the usual folder for daily backups", L"Use the usual folder").handle(), 4);
    backupStatus_ = text(L"", Kind::note, 4);
    SetWindowLongPtrW(backupStatus_, GWLP_ID, settingsBackupStatus);
    text(L"The usual folder is on the same drive as your notes. A OneDrive folder also keeps them off this PC.", Kind::note, 4);
    // About.
    text(L"Keyboard", Kind::heading, 5);
    text(L"Keyboard shortcuts", Kind::label, 5);
    text(L"Every shortcut on one page that you can search. Ctrl+/ opens it from anywhere in Paperly.", Kind::note, 5);
    control(button(settingsKeyboard, ButtonLook::secondary, L"Show keyboard shortcuts", L"Show shortcuts\u2026").handle(), 5);
    text(L"About", Kind::heading, 6);
    text(L"Paperly", Kind::label, 6);
    text(L"Notes stay on this PC in one library file. There is no account and nothing syncs. Ctrl+K finds notes and "
         L"commands; Ctrl+, opens Settings.", Kind::note, 6);
}

void SettingsView::restyle() {
    if (!window_) return;
    fonts_->create(GetDpiForWindow(parent_));
    const auto& t = *theme_;
    if (surface_) DeleteObject(surface_);
    if (mica_) DeleteObject(mica_);
    if (field_) DeleteObject(field_);
    surface_ = CreateSolidBrush(t[Token::surface]);
    mica_ = CreateSolidBrush(t[Token::surface]);
    field_ = CreateSolidBrush(t.field);
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->heading), FALSE);
    for (const auto& item : items_) {
        const auto font = item.kind == Kind::heading ? fonts_->heading : item.kind == Kind::note ? fonts_->meta : fonts_->body;
        SendMessageW(item.window, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    }
    SendMessageW(location_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->body), FALSE);
    themeControl(location_, t);
    SendMessageW(backups_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->body), FALSE);
    themeControl(backups_, t);
    themeScrollbars(page_, t);
    layout();
    InvalidateRect(window_, nullptr, TRUE);
    RedrawWindow(page_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
}

void SettingsView::show(bool shown) {
    if (!window_) return;
    shown_ = shown;
    if (shown) {
        refresh();
        scroll_ = 0;
        current_ = 0;
        for (int i = 0; i < sectionCount; ++i) buttons_[static_cast<std::size_t>(i)]->on(i == 0);
        SetWindowPos(window_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW | SWP_NOACTIVATE);
    } else {
        if (hasFocus()) SetFocus(parent_);
        ShowWindow(window_, SW_HIDE);
        canvas_.release();
        pageCanvas_.release();
    }
}

void SettingsView::place(int x, int y, int width, int height) {
    if (!window_ || !shown_) return;
    SetWindowPos(window_, HWND_TOP, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    layout();
}

bool SettingsView::hasFocus() const {
    const auto focus = GetFocus();
    return window_ && focus && (focus == window_ || IsChild(window_, focus));
}

void SettingsView::focus() {
    if (!window_) return;
    // The first choice on the page, so Tab and arrows start where the settings are.
    SetFocus(buttons_[sectionCount]->handle());
}

void SettingsView::focusBackups() {
    if (window_) SetFocus(GetDlgItem(page_, settingsAutoBackup));
}

void SettingsView::layout() {
    RECT client{};
    GetClientRect(window_, &client);
    const int nav = std::min<int>(d(navWidth), client.right / 3);
    MoveWindow(title_, d(24), d(22), nav - d(24), d(28), TRUE);
    for (int i = 0; i < sectionCount; ++i)
        MoveWindow(buttons_[static_cast<std::size_t>(i)]->handle(), d(12), d(64) + i * d(34), nav - d(24), d(32), TRUE);
    MoveWindow(page_, nav, 0, std::max<int>(0, client.right - nav), client.bottom, TRUE);
    arrange();
}

// Places every item from the top of the page down, then scrolls them.
void SettingsView::arrange() {
    if (arranging_) return;
    arranging_ = true;
    RECT client{};
    GetClientRect(page_, &client);
    const int width = std::min<int>(d(column), std::max<int>(d(240), client.right - 2 * d(pagePad)));
    const int left = d(pagePad);
    sectionTop_.assign(sectionCount, 0);
    int y = d(22);
    auto defer = BeginDeferWindowPos(static_cast<int>(items_.size()) + 4);
    const auto put = [&](HWND window, int x, int top, int w, int h) {
        if (defer) defer = DeferWindowPos(defer, window, nullptr, left + x, top - scroll_, std::max(0, w), std::max(0, h),
                                          SWP_NOZORDER | SWP_NOACTIVATE);
    };
    const auto height = [&](HWND window, HFONT font, int w) {
        wchar_t value[512]{};
        GetWindowTextW(window, value, 512);
        RECT area{0, 0, w, 0};
        const auto dc = GetDC(window);
        const auto old = SelectObject(dc, font);
        DrawTextW(dc, value, -1, &area, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
        SelectObject(dc, old);
        ReleaseDC(window, dc);
        return static_cast<int>(area.bottom);
    };
    std::size_t i = 0;
    const auto next = [&]() -> Item& { return items_[i++]; };
    const auto segmentRow = [&](int count, int rowWidth, bool labelled) {
        // A label on the left and a segmented control on the right, or the control alone.
        if (labelled) {
            auto& label = next();
            put(label.window, 0, y + d(8), width - rowWidth - d(12), d(20));
        }
        const int x = labelled ? width - rowWidth : 0;
        const int each = (rowWidth - d(6)) / count;
        for (int k = 0; k < count; ++k) {
            auto& item = next();
            put(item.window, x + d(3) + k * each, y + d(3), k == count - 1 ? rowWidth - d(6) - k * each : each, d(30));
        }
        y += d(36);
    };
    const auto heading = [&](int section) {
        auto& item = next();
        if (section > 0) y += d(26);
        sectionTop_[static_cast<std::size_t>(section)] = y - d(16);
        put(item.window, 0, y, width, d(26));
        y += d(36);
    };
    const auto note = [&]() {
        auto& item = next();
        const int h = height(item.window, fonts_->meta, width);
        put(item.window, 0, y, width, h + d(2));
        y += h + d(12);
    };
    // Appearance.
    heading(0);
    segmentRow(3, std::min<int>(width - d(100), d(360)), true);
    y += d(8);
    {
        auto& label = next();
        put(label.window, 0, y, width, d(20));
        y += d(24);
    }
    note();
    const int card = (width - 2 * d(12)) / 3;
    for (int k = 0; k < 3; ++k) {
        auto& item = next();
        put(item.window, k * (card + d(12)), y, card, d(132));
    }
    y += d(132) + d(16);
    {
        auto& label = next();
        put(label.window, 0, y + d(8), width - d(250), d(20));
        int x = width - d(236);
        auto& out = next();
        put(out.window, x, y, d(34), d(34));
        auto& value = next();
        put(value.window, x + d(34), y + d(8), d(68), d(20));
        auto& in = next();
        put(in.window, x + d(102), y, d(34), d(34));
        auto& reset = next();
        put(reset.window, x + d(144), y, d(92), d(34));
        y += d(40);
    }
    // Writing.
    heading(1);
    dividers_.clear();
    for (int k = 0; k < 4; ++k) {
        auto& title = next();
        auto& description = next();
        auto& toggle = next();
        put(title.window, 0, y + d(8), width - d(64), d(20));
        const int h = height(description.window, fonts_->meta, width - d(64));
        put(description.window, 0, y + d(30), width - d(64), h + d(2));
        const int rowHeight = std::max(d(56), d(36) + h);
        put(toggle.window, width - d(48), y + (rowHeight - d(28)) / 2, d(48), d(28));
        y += rowHeight;
        dividers_.push_back(y);
        y += d(1);
    }
    const auto choiceRow = [&] {
        auto& title = next();
        auto& description = next();
        auto& choice = next();
        const int choiceWidth = std::min(d(200), width / 2);
        const int words = width - choiceWidth - d(16);
        put(title.window, 0, y + d(8), words, d(20));
        const int h = height(description.window, fonts_->meta, words);
        put(description.window, 0, y + d(30), words, h + d(2));
        const int rowHeight = std::max(d(56), d(36) + h);
        put(choice.window, width - choiceWidth, y + (rowHeight - d(34)) / 2, choiceWidth, d(34));
        y += rowHeight;
    };
    choiceRow();
    // Quick Note.
    heading(2);
    segmentRow(3, std::min<int>(width - d(140), d(400)), true);
    y += d(4);
    note();
    choiceRow();
    // Motion.
    heading(3);
    segmentRow(4, std::min<int>(width, d(460)), false);
    y += d(4);
    note();
    // Library.
    heading(4);
    {
        auto& label = next();
        put(label.window, 0, y, width, d(20));
        y += d(24);
        const auto path = [&](RECT& area) {
            auto& field = next();
            area = {left, y, left + width, y + d(36)};
            put(field.window, d(10), y + d(9), width - d(20), d(20));
            y += d(36) + d(12);
        };
        const auto three = [&] {
            int x = 0;
            for (int k = 0; k < 3; ++k) {
                auto& item = next();
                const ChromeButton* b = nullptr;
                for (const auto& owned : buttons_) if (owned->handle() == item.window) b = owned.get();
                const int w = std::max(d(100), b ? b->preferredWidth(*fonts_) : d(140));
                // The next row, where this one is full.
                if (x && x + w > width) x = 0, y += d(42);
                put(item.window, x, y, w, d(34));
                x += w + d(8);
            }
            y += d(34) + d(12);
        };
        path(locationArea_);
        three();
        note();
        auto& title = next();
        auto& description = next();
        auto& toggle = next();
        put(title.window, 0, y + d(8), width - d(64), d(20));
        const int h = height(description.window, fonts_->meta, width - d(64));
        put(description.window, 0, y + d(30), width - d(64), h + d(2));
        const int rowHeight = std::max(d(56), d(36) + h);
        put(toggle.window, width - d(48), y + (rowHeight - d(28)) / 2, d(48), d(28));
        y += rowHeight + d(10);
        auto& folder = next();
        put(folder.window, 0, y, width, d(20));
        y += d(24);
        path(backupsArea_);
        three();
        note();
        note();
    }
    // Keyboard.
    heading(5);
    choiceRow();
    // About.
    heading(6);
    {
        auto& label = next();
        put(label.window, 0, y, width, d(20));
        y += d(26);
        note();
    }
    if (defer) EndDeferWindowPos(defer);
    pageHeight_ = y + d(24);
    SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS, 0, std::max(0, pageHeight_ - 1),
                    static_cast<UINT>(client.bottom), scroll_, 0};
    SetScrollInfo(page_, SB_VERT, &info, TRUE);
    const int limit = std::max(0, pageHeight_ - static_cast<int>(client.bottom));
    if (scroll_ > limit) {
        arranging_ = false;
        scrollTo(limit);
        return;
    }
    arranging_ = false;
    InvalidateRect(page_, nullptr, FALSE);
}

void SettingsView::scrollTo(int offset) {
    RECT client{};
    GetClientRect(page_, &client);
    offset = std::clamp(offset, 0, std::max(0, pageHeight_ - static_cast<int>(client.bottom)));
    if (offset == scroll_) return;
    scroll_ = offset;
    arrange();
    RedrawWindow(page_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
    // The section list follows the page.
    int section = 0;
    for (int i = 0; i < sectionCount; ++i) if (sectionTop_[static_cast<std::size_t>(i)] <= scroll_ + d(40)) section = i;
    if (scroll_ >= pageHeight_ - static_cast<int>(client.bottom) - 1) section = sectionCount - 1;
    if (section != current_) {
        current_ = section;
        for (int i = 0; i < sectionCount; ++i) buttons_[static_cast<std::size_t>(i)]->on(i == current_);
    }
}

void SettingsView::reveal(HWND control) {
    RECT area{};
    GetWindowRect(control, &area);
    MapWindowPoints(nullptr, page_, reinterpret_cast<POINT*>(&area), 2);
    RECT client{};
    GetClientRect(page_, &client);
    if (area.top < d(12)) scrollTo(scroll_ + area.top - d(40));
    else if (area.bottom > client.bottom - d(12)) scrollTo(scroll_ + area.bottom - client.bottom + d(40));
}

void SettingsView::refresh() {
    if (!window_ || !host_.state) return;
    state_ = host_.state();
    for (int i = 0; i < 3; ++i) buttons_[static_cast<std::size_t>(sectionCount + i)]->on(systemTheme + static_cast<UINT>(i) == state_.theme);
    for (auto& b : buttons_) {
        const auto id = GetDlgCtrlID(b->handle());
        if (id >= settingsHotkeyBase && id < settingsHotkeyBase + 3) b->on(hotkeyDefault + static_cast<UINT>(id - settingsHotkeyBase) == state_.hotkey);
        else if (id >= settingsMotionBase && id < settingsMotionBase + 4) b->on(id - settingsMotionBase == state_.motion);
        else if (id == settingsAutoformat) b->on(state_.autoformat);
        else if (id == settingsHideToolbar) b->on(state_.hideToolbar);
        else if (id == settingsToolbar) b->on(state_.toolbar);
        else if (id == settingsWrap) b->on(state_.wrap);
        else if (id == settingsAutoBackup) b->on(state_.autoBackup);
        else if (id == settingsUsualFolder) EnableWindow(b->handle(), !state_.usualFolder);
        else if (id == settingsQuickBook) {
            b->label(state_.quickBook);
            nameControl(b->handle(), (L"Notebook for Quick Note: " + state_.quickBook).c_str());
        }
        else if (id == settingsJournal) {
            b->label(state_.journal);
            nameControl(b->handle(), (L"Notebook for Today: " + state_.journal).c_str());
        }
    }
    for (int i = 0; i < 3; ++i) {
        setState(papers_[static_cast<std::size_t>(i)], STATE_SYSTEM_FOCUSABLE | (state_.newPaper == i ? STATE_SYSTEM_CHECKED : 0));
        InvalidateRect(papers_[static_cast<std::size_t>(i)], nullptr, FALSE);
    }
    const auto zoom = std::to_wstring(state_.zoom) + L" %";
    SetWindowTextW(zoomValue_, zoom.c_str());
    nameControl(zoomValue_, (L"Zoom " + std::to_wstring(state_.zoom) + L" percent").c_str());
    SetWindowTextW(location_, state_.library.c_str());
    SetWindowTextW(backups_, state_.backups.c_str());
    wchar_t before[512]{};
    GetWindowTextW(backupStatus_, before, 512);
    if (state_.backupStatus != before) {
        SetWindowTextW(backupStatus_, state_.backupStatus.c_str());
        if (shown_) arrange();  // It can take another line.
    }
    for (auto& item : items_) {
        if (item.section != sectionCount - 1 || item.kind != Kind::label) continue;
        SetWindowTextW(item.window, (L"Paperly " + state_.version).c_str());
    }
}

void SettingsView::command(int id) {
    UINT run = 0;
    if (id >= settingsSectionBase && id < settingsSectionBase + sectionCount) {
        const int section = id - settingsSectionBase;
        scrollTo(sectionTop_[static_cast<std::size_t>(section)]);
        current_ = section;
        for (int i = 0; i < sectionCount; ++i) buttons_[static_cast<std::size_t>(i)]->on(i == section);
        return;
    }
    if (id >= settingsThemeBase && id < settingsThemeBase + 3) run = systemTheme + static_cast<UINT>(id - settingsThemeBase);
    else if (id >= settingsHotkeyBase && id < settingsHotkeyBase + 3) run = hotkeyDefault + static_cast<UINT>(id - settingsHotkeyBase);
    else if (id >= settingsMotionBase && id < settingsMotionBase + 4) run = motionBase + static_cast<UINT>(id - settingsMotionBase);
    else if (id >= settingsPaperBase && id < settingsPaperBase + 3) {
        const int paper = id - settingsPaperBase;
        if (host_.newPaper) host_.newPaper(state_.newPaper == paper ? -1 : paper);
        refresh();
        return;
    } else switch (id) {
    case settingsZoomOut: run = zoomOut; break;
    case settingsZoomIn: run = zoomIn; break;
    case settingsZoomReset: run = zoomReset; break;
    case settingsAutoformat: run = autoformatCommand; break;
    case settingsHideToolbar: run = hideToolbarCommand; break;
    case settingsToolbar: run = toolbarCommand; break;
    case settingsWrap: run = wordWrap; break;
    case settingsBackup: run = backupCommand; break;
    case settingsRestore: run = restoreLibraryCommand; break;
    case settingsAutoBackup:
    case settingsChangeFolder:
    case settingsOpenBackups:
    case settingsUsualFolder: {
        const bool focused = GetFocus() == GetDlgItem(page_, id);
        if (host_.backups) host_.backups(id);
        refresh();
        // Its button is off now, so the focus moves to one that works.
        if (id == settingsUsualFolder && focused) SetFocus(GetDlgItem(page_, settingsChangeFolder));
        return;
    }
    case settingsQuickBook:
        if (host_.chooseQuickBook) host_.chooseQuickBook(GetDlgItem(page_, settingsQuickBook));
        refresh();
        return;
    case settingsKeyboard: host_.command(keyboardCommand); break;
    case settingsJournal:
        if (host_.chooseJournal) host_.chooseJournal(GetDlgItem(page_, settingsJournal));
        refresh();
        return;
    case settingsOpenFolder:
        if (host_.openFolder) host_.openFolder();
        return;
    default: return;
    }
    if (run && host_.command) host_.command(run);
    refresh();
}

bool SettingsView::keyboard(MSG& message) {
    if (!shown_ || !window_ || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message != WM_KEYDOWN) return false;
    const auto focus = GetFocus();
    switch (message.wParam) {
    case VK_ESCAPE:
        if (host_.close) host_.close();
        return true;
    case VK_PRIOR:
    case VK_NEXT: {
        RECT client{};
        GetClientRect(page_, &client);
        scrollTo(scroll_ + (message.wParam == VK_NEXT ? 1 : -1) * std::max(d(40), static_cast<int>(client.bottom) - d(60)));
        return true;
    }
    case VK_LEFT:
    case VK_RIGHT:
    case VK_UP:
    case VK_DOWN: {
        const int id = GetDlgCtrlID(focus);
        const bool forward = message.wParam == VK_RIGHT || message.wParam == VK_DOWN;
        // Arrows move inside a segmented control or between paper cards, and choose.
        for (auto [base, count] : {std::pair{settingsThemeBase, 3}, std::pair{settingsHotkeyBase, 3},
                                   std::pair{settingsMotionBase, 4}, std::pair{settingsPaperBase, 3}}) {
            if (id < base || id >= base + count) continue;
            if (message.wParam == VK_UP || message.wParam == VK_DOWN) return false;
            const int next = base + (id - base + (forward ? 1 : count - 1)) % count;
            const auto target = GetDlgItem(page_, next);
            SetFocus(target);
            if (base != settingsPaperBase) SendMessageW(target, BM_CLICK, 0, 0);
            return true;
        }
        if (id >= settingsSectionBase && id < settingsSectionBase + sectionCount &&
            (message.wParam == VK_UP || message.wParam == VK_DOWN)) {
            const int next = settingsSectionBase + (id - settingsSectionBase + (forward ? 1 : sectionCount - 1)) % sectionCount;
            SetFocus(GetDlgItem(window_, next));
            command(next);
            return true;
        }
        return false;
    }
    default: return false;
    }
}

void SettingsView::drawPaper(const DRAWITEMSTRUCT& item, int preset) {
    const auto& t = *theme_;
    const auto d = [this](int v) { return this->d(v); };
    const RECT all{0, 0, item.rcItem.right - item.rcItem.left, item.rcItem.bottom - item.rcItem.top};
    if (!paperCanvas_.begin({all.right, all.bottom}, t[Token::surface])) return;
    auto& c = paperCanvas_;
    const bool chosen = state_.newPaper == preset;
    const bool focused = (item.itemState & ODS_FOCUS) != 0;
    const RECT preview{d(2), d(2), all.right - d(2), d(86)};
    const float r = static_cast<float>(d(8));
    c.fillRound(preview, r, t.paper);
    if (chosen) c.strokeRound(preview, r, t.contrast() ? t[Token::ink] : t[Token::accent], static_cast<float>(d(2)));
    else c.strokeRound(preview, r, t.cardRing, 1.f);
    const int lineGap = d(16);
    const int textLeft = preview.left + (preset == 2 ? d(30) : d(12));
    if (preset != 1 && t.rules)
        for (int y = preview.top + d(26); y < preview.bottom - d(6); y += lineGap)
            c.fillRound({preview.left + d(8), y, preview.right - d(8), y + 1}, 0.f, t.rule);
    if (preset == 2)
        c.fillRound({preview.left + d(12), preview.top + d(13), preview.left + d(22), preview.top + d(23)},
                    static_cast<float>(d(5)), t.contrast() ? t[Token::ink] : t[Token::accent]);
    const auto face = preset == 1 ? L"Segoe UI" : L"Segoe Print";
    const auto font = CreateFontW(-d(preset == 1 ? 13 : 14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                                  CLEARTYPE_QUALITY, 0, face);
    const auto bold = CreateFontW(-d(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                                  L"Segoe UI");
    const wchar_t* sample = preset == 2 ? L"get(i) is O(1)\ninsert is O(n)" : L"The rain eased\nby noon.";
    if (preset == 1) c.text(L"Morning notes", {textLeft, preview.top + d(8), preview.right - d(8), preview.top + d(26)}, bold,
                            t[Token::ink], DT_SINGLELINE | DT_NOPREFIX);
    else if (preset == 0) c.text(L"Morning notes", {textLeft, preview.top + d(6), preview.right - d(8), preview.top + d(26)}, font,
                                 t[Token::ink], DT_SINGLELINE | DT_NOPREFIX);
    c.text(sample, {textLeft, preview.top + d(preset == 2 ? 8 : 26), preview.right - d(8), preview.bottom - d(4)}, font,
           t[Token::ink], DT_NOPREFIX);
    DeleteObject(font);
    DeleteObject(bold);
    c.text(papers[preset].name, {d(4), d(92), all.right, d(112)}, fonts_->strong, t[Token::ink], DT_SINGLELINE | DT_NOPREFIX);
    c.text(papers[preset].hint, {d(4), d(112), all.right, all.bottom}, fonts_->meta, t[Token::inkSecondary],
           DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    if (focused) {
        RECT ring = all;
        InflateRect(&ring, -1, -1);
        c.focusRing(ring, r, t.contrast() ? t[Token::ink] : t[Token::accent], fonts_->dpi);
    }
    c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
}

LRESULT SettingsView::frame(UINT message, WPARAM wParam, LPARAM lParam) {
    const auto& t = *theme_;
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window_, &paint);
        canvas_.paint(window_, dc, t[Token::surface], [&](Canvas& c) {
            RECT client{};
            GetClientRect(window_, &client);
            const int nav = std::min<int>(d(navWidth), client.right / 3);
            if (t.rules) c.fillRound({nav - 1, 0, nav, client.bottom}, 0.f, t[Token::rule]);
        });
        EndPaint(window_, &paint);
        return 0;
    }
    case WM_SIZE: layout(); return 0;
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wParam);
        SetBkColor(dc, t[Token::surface]);
        SetTextColor(dc, t[Token::ink]);
        return reinterpret_cast<LRESULT>(surface_);
    }
    case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(surface_);
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        for (auto& b : buttons_) if (b->draw(item, t, *fonts_)) return TRUE;
        return TRUE;
    }
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED) command(LOWORD(wParam));
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT SettingsView::page(UINT message, WPARAM wParam, LPARAM lParam) {
    const auto& t = *theme_;
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(page_, &paint);
        pageCanvas_.paint(page_, dc, t[Token::surface], [&](Canvas& c) {
            RECT client{};
            GetClientRect(page_, &client);
            const int width = std::min<int>(d(column), std::max<int>(d(240), client.right - 2 * d(pagePad)));
            if (t.rules)
                for (const int y : dividers_)
                    c.fillRound({d(pagePad), y - scroll_, d(pagePad) + width, y - scroll_ + 1}, 0.f, t[Token::rule]);
            for (const auto& [area, control] : {std::pair{locationArea_, location_}, std::pair{backupsArea_, backups_}}) {
                RECT field = area;
                OffsetRect(&field, 0, -scroll_);
                const float r = static_cast<float>(d(6));
                c.fillRound(field, r, t.field);
                if (GetFocus() == control) c.focusRing(field, r, t.contrast() ? t[Token::ink] : t[Token::accent], fonts_->dpi);
                else {
                    RECT ring = field;
                    InflateRect(&ring, -1, -1);
                    c.strokeRound(ring, r, t.fieldRing, 1.f);
                }
            }
        });
        EndPaint(page_, &paint);
        return 0;
    }
    case WM_SIZE: arrange(); return 0;
    case WM_VSCROLL: {
        SCROLLINFO info{};
        info.cbSize = sizeof(info);
        info.fMask = SIF_ALL;
        GetScrollInfo(page_, SB_VERT, &info);
        int target = scroll_;
        switch (LOWORD(wParam)) {
        case SB_LINEUP: target -= d(40); break;
        case SB_LINEDOWN: target += d(40); break;
        case SB_PAGEUP: target -= static_cast<int>(info.nPage); break;
        case SB_PAGEDOWN: target += static_cast<int>(info.nPage); break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: target = info.nTrackPos; break;
        case SB_TOP: target = 0; break;
        case SB_BOTTOM: target = pageHeight_; break;
        }
        scrollTo(target);
        return 0;
    }
    case WM_MOUSEWHEEL:
        scrollTo(scroll_ - GET_WHEEL_DELTA_WPARAM(wParam) * d(48) / WHEEL_DELTA);
        return 0;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT: {
        const auto dc = reinterpret_cast<HDC>(wParam);
        const auto control = reinterpret_cast<HWND>(lParam);
        if (control == location_ || control == backups_) {
            SetBkColor(dc, t.field);
            SetTextColor(dc, t[Token::ink]);
            return reinterpret_cast<LRESULT>(field_);
        }
        SetBkColor(dc, t[Token::surface]);
        const auto found = std::ranges::find(items_, control, &Item::window);
        const bool quiet = found != items_.end() && found->kind == Kind::note;
        SetTextColor(dc, quiet ? t[Token::inkSecondary] : t[Token::ink]);
        return reinterpret_cast<LRESULT>(surface_);
    }
    case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(surface_);
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        for (int i = 0; i < 3; ++i)
            if (item.hwndItem == papers_[static_cast<std::size_t>(i)]) {
                drawPaper(item, i);
                return TRUE;
            }
        for (auto& b : buttons_) if (b->draw(item, t, *fonts_)) return TRUE;
        return TRUE;
    }
    case WM_COMMAND: {
        const auto code = HIWORD(wParam);
        const auto control = reinterpret_cast<HWND>(lParam);
        if (code == BN_SETFOCUS || code == EN_SETFOCUS) {
            reveal(control);
            if (control == location_ || control == backups_) InvalidateRect(page_, nullptr, FALSE);
        } else if (code == EN_KILLFOCUS) InvalidateRect(page_, nullptr, FALSE);
        else if (code == BN_CLICKED) command(LOWORD(wParam));
        return 0;
    }
    }
    return DefWindowProcW(page_, message, wParam, lParam);
}

LRESULT CALLBACK SettingsView::frameProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<SettingsView*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    try {
        return self->frame(message, wParam, lParam);
    } catch (...) {
        return 0;
    }
}

LRESULT CALLBACK SettingsView::pageProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<SettingsView*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->page_) return DefWindowProcW(window, message, wParam, lParam);
    try {
        return self->page(message, wParam, lParam);
    } catch (...) {
        return 0;
    }
}
}
