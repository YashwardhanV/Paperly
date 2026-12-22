#include "popovers.h"
#include "links_view.h"
#include "surface.h"
#include "text.h"
#include "uia.h"

#include <commctrl.h>
#include <oleacc.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>

namespace paperly {
namespace {
std::wstring folded(std::wstring value) {
    if (!value.empty()) CharLowerBuffW(value.data(), static_cast<DWORD>(value.size()));
    return value;
}

std::wstring fieldText(HWND control) {
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    text.resize(static_cast<std::size_t>(length));
    return text;
}

// "19 Dec 2026, 09:41" in local time from SQLite UTC text, or empty.
std::wstring longDate(const std::string& utc) {
    unsigned year{}, month{}, day{}, hour{}, minute{}, second{};
    if (std::sscanf(utc.c_str(), "%u-%u-%u %u:%u:%u", &year, &month, &day, &hour, &minute, &second) != 6) return {};
    SYSTEMTIME universal{};
    universal.wYear = static_cast<WORD>(year);
    universal.wMonth = static_cast<WORD>(month);
    universal.wDay = static_cast<WORD>(day);
    universal.wHour = static_cast<WORD>(hour);
    universal.wMinute = static_cast<WORD>(minute);
    universal.wSecond = static_cast<WORD>(second);
    SYSTEMTIME local{};
    if (!SystemTimeToTzSpecificLocalTimeEx(nullptr, &universal, &local)) return {};
    wchar_t date[64]{}, time[32]{};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &local, L"d MMM yyyy", date, 64, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &local, nullptr, time, 32);
    return std::wstring(date) + L", " + time;
}

HWND makeList(Sheet& sheet, int id, const wchar_t* name) {
    const auto list = sheet.child(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_NOCOLUMNHEADER |
                                  LVS_SINGLESEL | LVS_SHOWSELALWAYS, id);
    ListView_SetExtendedListViewStyle(list, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
    LVCOLUMNW column{};
    column.mask = LVCF_WIDTH;
    column.cx = 100;
    ListView_InsertColumn(list, 0, &column);
    ListView_SetBkColor(list, sheet.theme()[Token::surface]);
    nameControl(list, name);
    return list;
}

// A filter box over an owner-data list. Up and Down in the box move the list; Enter chooses.
class FilteredList : public SheetContent {
public:
protected:
    virtual int total() const = 0;
    virtual std::wstring name(int index) const = 0;
    virtual void drawRow(Sheet& sheet, Canvas& canvas, int index, const RECT& area, bool selected, bool focused) = 0;
    virtual int rowDip() const { return 36; }
    virtual void selected(Sheet&) {}
    // True when the content replaced its rows with those for text, instead of having names filtered.
    virtual bool search(const std::wstring&) { return false; }

    void makeControls(Sheet& sheet, int filterId, int listId, const wchar_t* cue, const wchar_t* listName) {
        filter_ = sheet.child(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, filterId);
        SendMessageW(filter_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue));
        nameControl(filter_, cue);
        list_ = makeList(sheet, listId, listName);
        rows_ = ImageList_Create(1, sheet.d(rowDip()), ILC_COLOR32, 1, 0);
        ListView_SetImageList(list_, rows_, LVSIL_SMALL);
        sheet.initial(filter_);
        refilter(sheet);
    }

    void refilter(Sheet& sheet) {
        const auto text = fieldText(filter_);
        const bool searched = search(text);
        const auto needle = searched ? std::wstring() : folded(text);
        const int previous = searched ? -1 : chosen();
        shown_.clear();
        for (int i = 0; i < total(); ++i)
            if (needle.empty() || folded(name(i)).find(needle) != std::wstring::npos) shown_.push_back(i);
        ListView_SetItemCountEx(list_, static_cast<int>(shown_.size()), 0);
        int select = 0;
        if (previous >= 0) {
            const auto at = std::ranges::find(shown_, previous);
            if (at != shown_.end()) select = static_cast<int>(at - shown_.begin());
        } else if (preferred_ >= 0) {
            const auto at = std::ranges::find(shown_, preferred_);
            if (at != shown_.end()) select = static_cast<int>(at - shown_.begin());
        }
        choose(sheet, shown_.empty() ? -1 : select);
        sheet.enable(IDOK, !shown_.empty());
        InvalidateRect(list_, nullptr, FALSE);
    }

    void choose(Sheet& sheet, int row) {
        ListView_SetItemState(list_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        if (row >= 0) {
            ListView_SetItemState(list_, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(list_, row, FALSE);
        }
        selected(sheet);
    }

    // The chosen item's index in the full list, or -1.
    int chosen() const {
        if (!list_) return -1;
        const int row = ListView_GetNextItem(list_, -1, LVNI_SELECTED);
        return row >= 0 && row < static_cast<int>(shown_.size()) ? shown_[static_cast<std::size_t>(row)] : -1;
    }

    bool key(Sheet& sheet, const MSG& message) override {
        if (message.hwnd != filter_ || message.message != WM_KEYDOWN || shown_.empty()) return false;
        const int row = std::max(0, ListView_GetNextItem(list_, -1, LVNI_SELECTED));
        const int page = std::max(1, ListView_GetCountPerPage(list_) - 1);
        const int last = static_cast<int>(shown_.size()) - 1;
        switch (message.wParam) {
        case VK_UP: choose(sheet, std::max(0, row - 1)); return true;
        case VK_DOWN: choose(sheet, std::min(last, row + 1)); return true;
        case VK_PRIOR: choose(sheet, std::max(0, row - page)); return true;
        case VK_NEXT: choose(sheet, std::min(last, row + page)); return true;
        default: return false;
        }
    }

    bool command(Sheet& sheet, int id, int code, HWND control) override {
        if (control == filter_ && code == EN_CHANGE) {
            refilter(sheet);
            return true;
        }
        (void)id;
        return false;
    }

    std::optional<LRESULT> notify(Sheet& sheet, NMHDR& header) override {
        if (header.hwndFrom != list_) return std::nullopt;
        switch (header.code) {
        case NM_CUSTOMDRAW: {
            auto& draw = *reinterpret_cast<NMLVCUSTOMDRAW*>(&header);
            if (draw.nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (draw.nmcd.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
            const int row = static_cast<int>(draw.nmcd.dwItemSpec);
            if (row < 0 || row >= static_cast<int>(shown_.size())) return CDRF_SKIPDEFAULT;
            RECT area{};
            ListView_GetItemRect(list_, row, &area, LVIR_BOUNDS);
            RECT client{};
            GetClientRect(list_, &client);
            area.left = 0;
            area.right = client.right;
            if (area.bottom <= area.top || area.right <= 0) return CDRF_SKIPDEFAULT;
            const auto state = ListView_GetItemState(list_, row, LVIS_SELECTED | LVIS_FOCUSED);
            if (canvas_.begin({area.right, area.bottom - area.top}, sheet.theme()[Token::surface])) {
                drawRow(sheet, canvas_, shown_[static_cast<std::size_t>(row)], {0, 0, area.right, area.bottom - area.top},
                        (state & LVIS_SELECTED) != 0, (state & LVIS_FOCUSED) && GetFocus() == list_);
                canvas_.end(draw.nmcd.hdc, {area.left, area.top});
            }
            return CDRF_SKIPDEFAULT;
        }
        case LVN_GETDISPINFOW: {
            auto& info = *reinterpret_cast<NMLVDISPINFOW*>(&header);
            const int row = info.item.iItem;
            if ((info.item.mask & LVIF_TEXT) && row >= 0 && row < static_cast<int>(shown_.size()) && info.item.cchTextMax > 0) {
                const auto text = name(shown_[static_cast<std::size_t>(row)]);
                wcsncpy_s(info.item.pszText, static_cast<std::size_t>(info.item.cchTextMax), text.c_str(), _TRUNCATE);
            }
            return 0;
        }
        case LVN_ITEMCHANGED: {
            const auto& change = *reinterpret_cast<NMLISTVIEW*>(&header);
            if (change.uNewState & LVIS_SELECTED) selected(sheet);
            return 0;
        }
        case NM_DBLCLK: sheet.end(IDOK); return 0;
        case NM_SETFOCUS:
        case NM_KILLFOCUS: {
            const int row = ListView_GetNextItem(list_, -1, LVNI_FOCUSED);
            if (row >= 0) ListView_RedrawItems(list_, row, row);
            return 0;
        }
        }
        return std::nullopt;
    }

    void placeList(Sheet& sheet, const RECT& area) {
        MoveWindow(list_, area.left, area.top, area.right - area.left, area.bottom - area.top, TRUE);
        RECT client{};
        GetClientRect(list_, &client);
        ListView_SetColumnWidth(list_, 0, std::max<int>(sheet.d(80), client.right));
        const int row = ListView_GetNextItem(list_, -1, LVNI_SELECTED);
        if (row >= 0) ListView_EnsureVisible(list_, row, FALSE);
    }

    void rowBack(Sheet& sheet, Canvas& c, const RECT& area, bool selected, bool focused) {
        const auto& t = sheet.theme();
        const RECT row{area.left + sheet.d(2), area.top + sheet.d(1), area.right - sheet.d(2), area.bottom - sheet.d(1)};
        const float r = static_cast<float>(sheet.d(6));
        if (selected) c.fillRound(row, r, t.selected);
        if (focused) c.focusRing(row, r, t.contrast() ? t[Token::ink] : t[Token::accent], sheet.fonts().dpi);
    }

    HWND filter_{}, list_{};
    HIMAGELIST rows_{};  // The list view owns and destroys it.
    Canvas canvas_;
    std::vector<int> shown_;
    int preferred_{-1};
};

// ---- Move to… ----------------------------------------------------------------------------
class MoveContent : public FilteredList {
public:
    MoveContent(const std::vector<Notebook>& books, NoteId current, bool keepsLook) : keepsLook_(keepsLook) {
        for (const auto& book : books) if (book.id != current) books_.push_back(book);
    }
    NoteId result{};

    void create(Sheet& sheet) override {
        makeControls(sheet, moveFilterId, moveListId, L"Filter notebooks", L"Notebooks");
        if (keepsLook_) note_ = sheet.child(L"STATIC", L"This note keeps its own appearance.", SS_NOPREFIX, 0);
    }
    int height(Sheet& sheet, int) override {
        const int rows = std::clamp(static_cast<int>(books_.size()), 1, 6);
        return sheet.d(36) + sheet.d(8) + rows * sheet.d(rowDip()) + (keepsLook_ ? sheet.d(28) : sheet.d(2));
    }
    void layout(Sheet& sheet, const RECT& body) override {
        sheet.place(filter_, {body.left, body.top, body.right, body.top + sheet.d(36)});
        const int bottom = body.bottom - (keepsLook_ ? sheet.d(28) : 0);
        placeList(sheet, {body.left - sheet.d(2), body.top + sheet.d(44), body.right + sheet.d(2), bottom});
        if (note_) MoveWindow(note_, body.left, bottom + sheet.d(8), body.right - body.left, sheet.d(18), TRUE);
    }
    bool closing(Sheet&, int id) override {
        if (id != IDOK) return true;
        const int index = chosen();
        if (index < 0) return false;
        result = books_[static_cast<std::size_t>(index)].id;
        return true;
    }

protected:
    int total() const override { return static_cast<int>(books_.size()); }
    int rowDip() const override { return 44; }
    std::wstring name(int index) const override {
        const auto& book = books_[static_cast<std::size_t>(index)];
        return (book.id == 1 ? std::wstring(L"Inbox") : fromUtf8(book.title)) + L", " + describeLook(book.defaults);
    }
    void drawRow(Sheet& sheet, Canvas& c, int index, const RECT& area, bool selected, bool focused) override {
        const auto& t = sheet.theme();
        const auto& f = sheet.fonts();
        const auto& book = books_[static_cast<std::size_t>(index)];
        rowBack(sheet, c, area, selected, focused);
        const auto ink = static_cast<std::size_t>(book.defaults.ink);
        const COLORREF cover = ink > 0 && ink < t.inks.size() ? t.inks[ink] : t[Token::inkSecondary];
        const int d = sheet.d(1);
        c.fillRound({area.left + 12 * d, area.top + 15 * d, area.left + 22 * d, area.top + 29 * d}, static_cast<float>(2 * d), cover);
        const auto title = book.id == 1 ? std::wstring(L"Inbox") : fromUtf8(book.title);
        c.text(title, {area.left + 34 * d, area.top + 4 * d, area.right - 10 * d, area.top + 24 * d}, f.body,
               selected ? t.selectedInk : t[Token::ink], DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        c.text(describeLook(book.defaults), {area.left + 34 * d, area.top + 23 * d, area.right - 10 * d, area.bottom - 3 * d},
               f.meta, selected && t.contrast() ? t.selectedInk : t[Token::inkSecondary],
               DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }

private:
    std::vector<Notebook> books_;
    bool keepsLook_{};
    HWND note_{};
};

// ---- Link to note ------------------------------------------------------------------------
class LinkContent : public FilteredList {
public:
    LinkContent(const std::function<std::vector<Hit>(const std::wstring&)>& find, std::wstring seed)
        : find_(find), seed_(std::move(seed)) {}
    std::optional<Hit> result;

    void create(Sheet& sheet) override {
        makeControls(sheet, linkFilterId, linkListId, L"Search note titles", L"Notes");
        if (seed_.empty() || find_(seed_).empty()) return;
        SetWindowTextW(filter_, seed_.c_str());
        SendMessageW(filter_, EM_SETSEL, 0, -1);
        refilter(sheet);
    }
    int height(Sheet& sheet, int) override { return sheet.d(36 + 8 + 6 * 44 + 2); }
    void layout(Sheet& sheet, const RECT& body) override {
        sheet.place(filter_, {body.left, body.top, body.right, body.top + sheet.d(36)});
        placeList(sheet, {body.left - sheet.d(2), body.top + sheet.d(44), body.right + sheet.d(2), body.bottom});
    }
    bool closing(Sheet&, int id) override {
        if (id != IDOK) return true;
        const int index = chosen();
        if (index < 0) return false;
        result = notes_[static_cast<std::size_t>(index)];
        return true;
    }

protected:
    bool search(const std::wstring& text) override {
        notes_ = find_(text);
        return true;
    }
    int total() const override { return static_cast<int>(notes_.size()); }
    int rowDip() const override { return 44; }
    static std::wstring book(const Hit& note) { return note.notebook == 1 ? std::wstring(L"Inbox") : fromUtf8(note.book); }
    std::wstring name(int index) const override {
        const auto& note = notes_[static_cast<std::size_t>(index)];
        return shownTitle(note.title) + L", " + book(note);
    }
    void drawRow(Sheet& sheet, Canvas& c, int index, const RECT& area, bool selected, bool focused) override {
        const auto& t = sheet.theme();
        const auto& note = notes_[static_cast<std::size_t>(index)];
        constexpr UINT line = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
        const int d = sheet.d(1);
        rowBack(sheet, c, area, selected, focused);
        c.text(shownTitle(note.title), {area.left + 12 * d, area.top + 4 * d, area.right - 10 * d, area.top + 24 * d},
               sheet.fonts().body, selected ? t.selectedInk : t[Token::ink], line);
        c.text(book(note), {area.left + 12 * d, area.top + 23 * d, area.right - 10 * d, area.bottom - 3 * d},
               sheet.fonts().meta, selected && t.contrast() ? t.selectedInk : t[Token::inkSecondary], line);
    }

private:
    const std::function<std::vector<Hit>(const std::wstring&)>& find_;
    std::wstring seed_;
    std::vector<Hit> notes_;
};

// ---- Custom font… ------------------------------------------------------------------------
class FontContent : public FilteredList {
public:
    explicit FontContent(std::wstring current) : current_(std::move(current)) {}
    ~FontContent() override {
        if (sample_) DeleteObject(sample_);
        if (code_) DeleteObject(code_);
    }
    std::wstring result;

    void create(Sheet& sheet) override {
        faces_ = writingFaces();
        for (std::size_t i = 0; i < faces_.size(); ++i)
            if (_wcsicmp(faces_[i].c_str(), current_.c_str()) == 0) preferred_ = static_cast<int>(i);
        code_ = CreateFontW(-sheet.d(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                            CLEARTYPE_QUALITY, 0, L"Consolas");
        makeControls(sheet, fontFilterId, fontListId, L"Filter fonts", L"Installed fonts");
        preview_ = sheet.child(L"STATIC", L"", SS_NOPREFIX, 0);
        ShowWindow(preview_, SW_HIDE);  // Narrator reads its name; the panel paints the preview.
    }
    int height(Sheet& sheet, int) override { return sheet.d(36 + 8 + 6 * 32 + 12 + 112); }
    void layout(Sheet& sheet, const RECT& body) override {
        sheet.place(filter_, {body.left, body.top, body.right, body.top + sheet.d(36)});
        previewArea_ = {body.left, body.bottom - sheet.d(112), body.right, body.bottom};
        placeList(sheet, {body.left - sheet.d(2), body.top + sheet.d(44), body.right + sheet.d(2), previewArea_.top - sheet.d(12)});
    }
    void paint(Sheet& sheet, Canvas& c, const RECT&) override {
        const auto& t = sheet.theme();
        const float r = static_cast<float>(sheet.d(8));
        c.fillRound(previewArea_, r, t[Token::paper]);
        RECT ring = previewArea_;
        InflateRect(&ring, -1, -1);
        c.strokeRound(ring, r, t.cardRing, 1.f);
        const int d = sheet.d(1);
        RECT text{previewArea_.left + 14 * d, previewArea_.top + 8 * d, previewArea_.right - 14 * d, previewArea_.top + 78 * d};
        if (sample_) c.text(L"The first rain reached the garden.\n\u0906\u091C \u0915\u0940 \u0921\u093E\u092F\u0930\u0940 \u2022 Caf\u00E9 123",
                            text, sample_, t[Token::ink], DT_NOPREFIX | DT_WORDBREAK);
        c.text(L"Code stays in Consolas:  return notes[i] + 1", {text.left, previewArea_.bottom - 28 * d, text.right,
               previewArea_.bottom - 8 * d}, code_, t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    }
    bool closing(Sheet&, int id) override {
        if (id != IDOK) return true;
        const int index = chosen();
        if (index < 0) return false;
        result = faces_[static_cast<std::size_t>(index)];
        return true;
    }

protected:
    int total() const override { return static_cast<int>(faces_.size()); }
    int rowDip() const override { return 32; }
    std::wstring name(int index) const override { return faces_[static_cast<std::size_t>(index)]; }
    void drawRow(Sheet& sheet, Canvas& c, int index, const RECT& area, bool selected, bool focused) override {
        const auto& t = sheet.theme();
        rowBack(sheet, c, area, selected, focused);
        c.text(faces_[static_cast<std::size_t>(index)], {area.left + sheet.d(12), area.top, area.right - sheet.d(8), area.bottom},
               sheet.fonts().body, selected ? t.selectedInk : t[Token::ink], DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    void selected(Sheet& sheet) override {
        const int index = chosen();
        if (index < 0 || index == shownFace_) return;
        shownFace_ = index;
        if (sample_) DeleteObject(sample_);
        sample_ = CreateFontW(-sheet.d(20), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                              CLEARTYPE_QUALITY, 0, faces_[static_cast<std::size_t>(index)].c_str());
        const auto described = L"Preview in " + faces_[static_cast<std::size_t>(index)];
        if (preview_) SetWindowTextW(preview_, described.c_str());
        sheet.invalidate(&previewArea_);
    }

private:
    std::wstring current_;
    std::vector<std::wstring> faces_;
    HFONT sample_{}, code_{};
    HWND preview_{};
    RECT previewArea_{};
    int shownFace_{-1};
};

// ---- Note info ---------------------------------------------------------------------------
class InfoContent : public SheetContent {
public:
    explicit InfoContent(const NoteInfo& info) : info_(info) {
        const auto count = [](int n, const wchar_t* one, const wchar_t* many) {
            return std::to_wstring(n) + L" " + (n == 1 ? one : many);
        };
        facts_ = {
            {L"Notebook", info.notebook},
            {L"Created", info.saved ? longDate(info.facts.created) : std::wstring(L"Not saved yet")},
            {L"Last saved", info.saved ? longDate(info.facts.edited) : std::wstring(L"\u2014")},
            {L"Versions", info.saved ? std::to_wstring(info.facts.versions) : std::wstring(L"0")},
            {L"Length", count(info.words, L"word", L"words") + L" \u00B7 " + count(info.characters, L"character", L"characters") +
                        L" \u00B7 " + count(info.paragraphs, L"paragraph", L"paragraphs")},
        };
    }
    std::wstring result;

    void create(Sheet& sheet) override {
        for (const auto& [label, value] : facts_) {
            labels_.push_back(sheet.child(L"STATIC", label.c_str(), SS_NOPREFIX, 0));
            values_.push_back(sheet.child(L"STATIC", value.c_str(), SS_NOPREFIX | SS_ENDELLIPSIS, 900 + static_cast<int>(values_.size())));
            nameControl(values_.back(), (label + L": " + value).c_str());
        }
        sourceLabel_ = sheet.child(L"STATIC", L"Source URL or reference", SS_NOPREFIX, 0);
        source_ = sheet.child(L"EDIT", info_.source.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, infoSourceId);
        SendMessageW(source_, EM_SETLIMITTEXT, 2048, 0);
        SendMessageW(source_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"https://\u2026 or a book and page"));
        nameControl(source_, L"Source URL or reference");
        hint_ = sheet.child(L"STATIC", L"Kept apart from the note\u2019s text. Clear it to remove.", SS_NOPREFIX, 0);
        sheet.initial(source_);
    }
    int height(Sheet& sheet, int) override {
        return static_cast<int>(facts_.size()) * sheet.d(26) + sheet.d(14) + sheet.d(22) + sheet.d(36) + sheet.d(26);
    }
    void layout(Sheet& sheet, const RECT& body) override {
        int y = body.top;
        const int labelWidth = sheet.d(92);
        for (std::size_t i = 0; i < labels_.size(); ++i) {
            MoveWindow(labels_[i], body.left, y + sheet.d(3), labelWidth, sheet.d(18), TRUE);
            MoveWindow(values_[i], body.left + labelWidth, y + sheet.d(3), body.right - body.left - labelWidth, sheet.d(18), TRUE);
            y += sheet.d(26);
        }
        y += sheet.d(14);
        rule_ = y - sheet.d(8);
        MoveWindow(sourceLabel_, body.left, y, body.right - body.left, sheet.d(18), TRUE);
        y += sheet.d(22);
        sheet.place(source_, {body.left, y, body.right, y + sheet.d(36)});
        y += sheet.d(36) + sheet.d(6);
        MoveWindow(hint_, body.left, y, body.right - body.left, sheet.d(18), TRUE);
        left_ = body.left;
        right_ = body.right;
    }
    void paint(Sheet& sheet, Canvas& c, const RECT&) override {
        if (sheet.theme().rules) c.fillRound({left_, rule_, right_, rule_ + 1}, 0.f, sheet.theme()[Token::rule]);
    }
    bool closing(Sheet&, int id) override {
        if (id == IDOK) result = fieldText(source_);
        return true;
    }

private:
    const NoteInfo& info_;
    std::vector<std::pair<std::wstring, std::wstring>> facts_;
    std::vector<HWND> labels_, values_;
    HWND sourceLabel_{}, source_{}, hint_{};
    int rule_{}, left_{}, right_{};
};
}

std::wstring describeLook(const Appearance& look) {
    std::wstring text = look.face == Face::personal ? fromUtf8(look.family) :
                        look.face == Face::handwriting ? L"Segoe Print" : look.face == Face::mono ? L"Consolas" : L"Segoe UI";
    constexpr const wchar_t* inks[]{L"", L" \u00B7 blue ink", L" \u00B7 green ink", L" \u00B7 plum ink"};
    text += inks[std::clamp(static_cast<int>(look.ink), 0, 3)];
    text += look.ruled ? L" \u00B7 ruled" : L" \u00B7 plain";
    if (look.cursive) text += L" \u00B7 cursive titles";
    return text;
}

int countWords(std::u16string_view text) {
    int words = 0;
    bool inside = false;
    for (const auto unit : text) {
        const auto c = static_cast<wchar_t>(unit);
        const bool part = IsCharAlphaNumericW(c) || (c >= 0x0300 && c <= 0x036F) || (c >= 0x0900 && c <= 0x0DFF) ||
                          (c >= 0xD800 && c <= 0xDFFF) || c == L'\'' || c == 0x2019;
        if (part && !inside) ++words;
        inside = part;
    }
    return words;
}

NoteId moveSheet(const SheetEnv& env, const std::vector<Notebook>& books, NoteId current, bool keepsLook,
                 std::optional<RECT> anchor) {
    MoveContent content(books, current, keepsLook);
    Sheet sheet(env, content, L"Move note", anchor ? SheetKind::popover : SheetKind::modal);
    sheet.width(anchor ? 340 : 420);
    if (anchor) {
        sheet.anchor(*anchor);
        sheet.footerHeight(52);
    }
    sheet.buttons({{IDCANCEL, L"Cancel", ButtonLook::secondary}, {IDOK, L"Move", ButtonLook::primary}}, IDOK);
    return sheet.run() == IDOK ? content.result : 0;
}

std::optional<Hit> linkSheet(const SheetEnv& env, const std::function<std::vector<Hit>(const std::wstring&)>& search,
                             const std::wstring& seed, std::optional<RECT> anchor) {
    LinkContent content(search, seed);
    Sheet sheet(env, content, L"Link to note", anchor ? SheetKind::popover : SheetKind::modal);
    sheet.width(anchor ? 360 : 420);
    if (anchor) {
        sheet.anchor(*anchor);
        sheet.footerHeight(52);
    }
    sheet.buttons({{IDCANCEL, L"Cancel", ButtonLook::secondary}, {IDOK, L"Link", ButtonLook::primary}}, IDOK);
    if (sheet.run() != IDOK) return std::nullopt;
    return content.result;
}

std::optional<std::wstring> fontSheet(const SheetEnv& env, const std::wstring& current, std::optional<RECT> anchor) {
    FontContent content(current);
    Sheet sheet(env, content, L"Writing font", anchor ? SheetKind::popover : SheetKind::modal);
    sheet.width(400);
    if (anchor) {
        sheet.anchor(*anchor);
        sheet.footerHeight(52);
    }
    sheet.buttons({{IDCANCEL, L"Cancel", ButtonLook::secondary}, {IDOK, L"Use font", ButtonLook::primary}}, IDOK);
    if (sheet.run() != IDOK) return std::nullopt;
    return content.result;
}

std::optional<std::wstring> infoSheet(const SheetEnv& env, const NoteInfo& info, std::optional<RECT> anchor) {
    InfoContent content(info);
    Sheet sheet(env, content, L"Note info", anchor ? SheetKind::popover : SheetKind::modal);
    sheet.width(anchor ? 400 : 440);
    if (anchor) {
        sheet.anchor(*anchor);
        sheet.footerHeight(52);
    }
    sheet.buttons({{IDCANCEL, L"Cancel", ButtonLook::secondary}, {IDOK, L"Save", ButtonLook::primary}}, IDOK);
    if (sheet.run() != IDOK || content.result == info.source) return std::nullopt;
    return content.result;
}
}
