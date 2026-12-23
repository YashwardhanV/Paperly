#include "keyboard_sheet.h"
#include "filter_list.h"

#include <utility>

namespace paperly {
namespace {
class KeysContent : public FilteredList {
public:
    KeysContent(bool quick, std::wstring quickKeys) : quick_(quick), quickKeys_(std::move(quickKeys)) {}

    void create(Sheet& sheet) override {
        makeControls(sheet, keysFilterId, keysListId, L"Search shortcuts", L"Keyboard shortcuts");
        ready_ = true;
    }
    int height(Sheet& sheet, int) override { return sheet.d(36 + 8 + 12 * 36); }
    void layout(Sheet& sheet, const RECT& body) override {
        sheet.place(filter_, {body.left, body.top, body.right, body.top + sheet.d(36)});
        placeList(sheet, {body.left - sheet.d(2), body.top + sheet.d(44), body.right + sheet.d(2), body.bottom});
    }
    void paint(Sheet& sheet, Canvas& c, const RECT& body) override {
        if (rows_.empty()) c.text(none, {body.left, body.top + sheet.d(60), body.right, body.top + sheet.d(90)}, sheet.fonts().body,
                                  sheet.theme()[Token::inkSecondary], DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    }
    std::optional<LRESULT> notify(Sheet& sheet, NMHDR& header) override {
        // There is nothing to choose, so a double-click does not close the sheet.
        if (header.hwndFrom == list_ && header.code == NM_DBLCLK) return 0;
        return FilteredList::notify(sheet, header);
    }

protected:
    struct Row {
        std::wstring title, keys;  // Without keys: a heading.
    };
    static constexpr const wchar_t* none = L"No shortcut matches.";

    bool search(const std::wstring& text) override {
        rows_.clear();
        const wchar_t* group = nullptr;
        for (auto& item : matchShortcuts(text, quick_, quickKeys_)) {
            if (item.group != group) rows_.push_back({group = item.group, {}});
            rows_.push_back({std::move(item.title), std::move(item.keys)});
        }
        ShowWindow(list_, rows_.empty() ? SW_HIDE : SW_SHOWNA);
        InvalidateRect(GetParent(list_), nullptr, FALSE);
        return true;
    }
    int total() const override { return static_cast<int>(rows_.size()); }
    bool heading(int index) const override { return rows_[static_cast<std::size_t>(index)].keys.empty(); }
    std::wstring name(int index) const override {
        const auto& row = rows_[static_cast<std::size_t>(index)];
        return row.keys.empty() ? row.title : row.title + L", " + row.keys;
    }
    // Focus stays in the box, so Narrator is told what the arrows reached.
    void selected(Sheet& sheet) override {
        if (!ready_ || GetFocus() != filter_) return;
        const int index = chosen();
        const auto words = index < 0 ? std::wstring(none) : name(index);
        if (std::exchange(said_, words) != words) sheet.announce(words);
    }
    void drawRow(Sheet& sheet, Canvas& c, int index, const RECT& area, bool selected, bool focused) override {
        const auto& t = sheet.theme();
        const auto& f = sheet.fonts();
        const auto& row = rows_[static_cast<std::size_t>(index)];
        const int d = sheet.d(1);
        constexpr UINT line = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
        if (row.keys.empty()) {
            c.text(row.title, {area.left + 12 * d, area.top + 8 * d, area.right, area.bottom}, f.caps, t[Token::inkSecondary], line);
            return;
        }
        rowBack(sheet, c, area, selected, focused);
        const auto ink = selected ? t.selectedInk : t[Token::ink];
        const int split = area.right - (area.right - area.left) * 42 / 100;
        c.text(row.title, {area.left + 12 * d, area.top, split - 8 * d, area.bottom}, f.body, ink, line);
        c.text(row.keys, {split, area.top, area.right - 12 * d, area.bottom}, f.strong, ink, line | DT_RIGHT);
    }

private:
    bool quick_{}, ready_{};
    std::wstring quickKeys_, said_;
    std::vector<Row> rows_;
};
}

void keyboardSheet(const SheetEnv& env, bool quick, const std::wstring& quickKeys) {
    KeysContent content(quick, quickKeys);
    Sheet sheet(env, content, L"Keyboard shortcuts");
    sheet.width(560);
    sheet.buttons({{IDCANCEL, L"Close", ButtonLook::secondary}}, IDCANCEL);
    sheet.run();
}
}
