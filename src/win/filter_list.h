#pragma once
// A filter box over an owner-data list: the content of the sheets that pick one thing from many
// (Move to, Link to note, Custom font) and of the keyboard shortcuts.

#include "sheet.h"
#include "uia.h"

#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace paperly {
inline std::wstring folded(std::wstring value) {
    if (!value.empty()) CharLowerBuffW(value.data(), static_cast<DWORD>(value.size()));
    return value;
}

inline std::wstring fieldText(HWND control) {
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    text.resize(static_cast<std::size_t>(length));
    return text;
}

inline HWND makeList(Sheet& sheet, int id, const wchar_t* name) {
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
protected:
    virtual int total() const = 0;
    virtual std::wstring name(int index) const = 0;
    virtual void drawRow(Sheet& sheet, Canvas& canvas, int index, const RECT& area, bool selected, bool focused) = 0;
    virtual int rowDip() const { return 36; }
    virtual void selected(Sheet&) {}
    // A row that names the group below it; the arrow keys pass it.
    virtual bool heading(int) const { return false; }
    // True when the content replaced its rows with those for text, instead of having names filtered.
    virtual bool search(const std::wstring&) { return false; }

    void makeControls(Sheet& sheet, int filterId, int listId, const wchar_t* cue, const wchar_t* listName) {
        filter_ = sheet.child(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, filterId);
        SendMessageW(filter_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue));
        nameControl(filter_, cue);
        list_ = makeList(sheet, listId, listName);
        heights_ = ImageList_Create(1, sheet.d(rowDip()), ILC_COLOR32, 1, 0);
        ListView_SetImageList(list_, heights_, LVSIL_SMALL);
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
        choose(sheet, shown_.empty() ? -1 : past(select, 1));
        sheet.enable(IDOK, !shown_.empty());
        InvalidateRect(list_, nullptr, FALSE);
    }

    void choose(Sheet& sheet, int row) {
        ListView_SetItemState(list_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        if (row >= 0) {
            ListView_SetItemState(list_, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            reveal(row);
        }
        selected(sheet);
    }

    // Scrolls to row, and to the group's name with a group's first row.
    void reveal(int row) {
        if (row > 0 && row <= static_cast<int>(shown_.size()) && heading(shown_[static_cast<std::size_t>(row) - 1]))
            ListView_EnsureVisible(list_, row - 1, FALSE);
        ListView_EnsureVisible(list_, row, FALSE);
    }

    // The nearest row that is not a heading, first towards step.
    int past(int row, int step) const {
        const int last = static_cast<int>(shown_.size()) - 1;
        for (const int way : {step, -step})
            for (int i = std::clamp(row, 0, std::max(0, last)); i >= 0 && i <= last; i += way)
                if (!heading(shown_[static_cast<std::size_t>(i)])) return i;
        return row;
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
        case VK_UP: choose(sheet, past(std::max(0, row - 1), -1)); return true;
        case VK_DOWN: choose(sheet, past(std::min(last, row + 1), 1)); return true;
        case VK_PRIOR: choose(sheet, past(std::max(0, row - page), -1)); return true;
        case VK_NEXT: choose(sheet, past(std::min(last, row + page), 1)); return true;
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
        if (row >= 0) reveal(row);
    }

    void rowBack(Sheet& sheet, Canvas& c, const RECT& area, bool selected, bool focused) {
        const auto& t = sheet.theme();
        const RECT row{area.left + sheet.d(2), area.top + sheet.d(1), area.right - sheet.d(2), area.bottom - sheet.d(1)};
        const float r = static_cast<float>(sheet.d(6));
        if (selected) c.fillRound(row, r, t.selected);
        if (focused) c.focusRing(row, r, t.contrast() ? t[Token::ink] : t[Token::accent], sheet.fonts().dpi);
    }

    HWND filter_{}, list_{};
    HIMAGELIST heights_{};  // The list view owns and destroys it.
    Canvas canvas_;
    std::vector<int> shown_;
    int preferred_{-1};
};
}
