#include "welcome.h"
#include "uia.h"

#include <oleacc.h>

#include <algorithm>
#include <array>
#include <vector>

namespace paperly {
namespace {
constexpr UINT wrapped = DT_WORDBREAK | DT_NOPREFIX;
constexpr const wchar_t* paperNames[]{L"Notebook", L"Clean", L"Study", L"Night"};
constexpr const wchar_t* intro = L"A notebook that opens instantly and saves as you type. Three things make it fast.";
constexpr const wchar_t* note = L"Everything stays on this PC. Change any of this later in Settings.";

struct Card {
    Icon icon;
    const wchar_t *title, *text;
};
constexpr const wchar_t* shortcutOff = L"Give it a shortcut in Settings, then press that in any app. The note is saved in your Inbox as you type.";
constexpr std::array<Card, 3> cards{{
    {Icon::inbox, L"Quick Note from anywhere", L"Press it in any app, type or paste, and close. The note is already saved in your Inbox."},
    {Icon::note, L"Pick your paper", L"Handwriting on ruled paper, a clean page, or dark paper at night. Change it for any note or notebook."},
    {Icon::search, L"Find anything", L"Notes, words inside them, notebooks and every command, from one box."},
}};

class WelcomeContent : public SheetContent {
public:
    explicit WelcomeContent(const WelcomeSpec& spec) : spec_(spec), paper_(spec.paper) {}

    void create(Sheet& sheet) override {
        // What the painted cards say, for Narrator.
        std::wstring all = std::wstring(intro);
        for (std::size_t i = 0; i < cards.size(); ++i) {
            all += std::wstring(L" ") + cards[i].title;
            const auto keys = shortcut(i);
            if (!keys.empty()) all += L", " + keys;
            all += std::wstring(L". ") + words(i);
        }
        text_ = sheet.child(L"STATIC", (all + L" " + note).c_str(), SS_NOPREFIX, 10);
        for (int i = 0; i < 4; ++i) {
            papers_[i] = sheet.child(L"BUTTON", paperNames[i], BS_OWNERDRAW | WS_TABSTOP, welcomePaperBase + i);
        }
        describe();
    }

    int height(Sheet& sheet, int width) override {
        arrange(sheet, {0, 0, width, 0});
        return bottom_;
    }

    void layout(Sheet& sheet, const RECT& body) override {
        arrange(sheet, body);
        // One pixel: it is read, not seen.
        MoveWindow(text_, body.left, body.top, 1, 1, FALSE);
        for (int i = 0; i < 4; ++i) {
            const auto& r = swatches_[i];
            MoveWindow(papers_[i], r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
        }
    }

    void paint(Sheet& sheet, Canvas& c, const RECT& body) override {
        const auto& t = sheet.theme();
        const auto& f = sheet.fonts();
        const auto d = [&](int v) { return sheet.d(v); };
        c.text(intro, {body.left, body.top, body.right, areas_[0].box.top}, f.body, t[Token::inkSecondary], wrapped);
        for (std::size_t i = 0; i < cards.size(); ++i) {
            const auto& a = areas_[i];
            c.fillRound(a.box, static_cast<float>(d(8)), t.card);
            c.strokeRound(a.box, static_cast<float>(d(8)), t.cardRing, 1.f);
            c.icon(cards[i].icon, a.box.left + d(16), a.box.top + d(16), d(20), t[Token::accent]);
            c.text(cards[i].title, a.title, f.strong, t[Token::ink], wrapped);
            c.text(words(i), a.text, f.body, t[Token::inkSecondary], wrapped);
            int x = a.keys.left;
            const auto keys = shortcut(i);
            for (std::size_t from = 0; from < keys.size();) {
                const auto plus = std::min(keys.find(L'+', from), keys.size());
                const auto key = keys.substr(from, plus - from);
                const int w = textWidth(sheet, f.strong, key) + d(16);
                const RECT cap{x, a.keys.top, x + w, a.keys.bottom};
                c.fillRound(cap, static_cast<float>(d(5)), t.field);
                c.strokeRound(cap, static_cast<float>(d(5)), t.fieldRing, 1.f);
                c.text(key, cap, f.strong, t[Token::ink], DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
                x += w + d(6);
                from = plus + 1;
            }
        }
        c.text(note, sheet.footer(), f.meta, t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }

    bool command(Sheet&, int id, int code, HWND) override {
        if (id < welcomePaperBase || id >= welcomePaperBase + 4) return false;
        if (code == BN_CLICKED) choose(id - welcomePaperBase);
        return true;
    }

    // Left and Right choose among the papers, as in a group of radio buttons.
    bool key(Sheet&, const MSG& message) override {
        const int at = GetDlgCtrlID(message.hwnd) - welcomePaperBase;
        if (at < 0 || at > 3 || (message.wParam != VK_LEFT && message.wParam != VK_RIGHT)) return false;
        const int next = (at + (message.wParam == VK_RIGHT ? 1 : 3)) % 4;
        choose(next);
        SetFocus(papers_[next]);
        return true;
    }

    bool draw(Sheet& sheet, const DRAWITEMSTRUCT& item) override {
        const int i = static_cast<int>(item.CtlID) - welcomePaperBase;
        if (i < 0 || i > 3) return false;
        const auto& t = sheet.theme();
        const auto d = [&](int v) { return sheet.d(v); };
        const RECT all{0, 0, item.rcItem.right - item.rcItem.left, item.rcItem.bottom - item.rcItem.top};
        if (!canvas_.begin({all.right, all.bottom}, t.card)) return true;
        auto& c = canvas_;
        // The paper's own colours, whatever the theme is; high contrast keeps to the system's.
        const bool dark = i == 3;
        const auto color = [&](Token token) { return t.contrast() ? t[token] : tokenValue(token, dark); };
        const RECT page{d(4), d(3), all.right - d(4), d(44)};
        const float r = static_cast<float>(d(6));
        c.fillRound(page, r, color(Token::paper));
        const auto line = mix(color(Token::rule), color(Token::ink), 40);
        if (i != 1) for (int y = page.top + d(12); y < page.bottom - d(6); y += d(9)) c.fillRound({page.left + d(6), y, page.right - d(6), y + 1}, 0.f, line);
        if (i == 2) c.fillRound({page.left + d(12), page.top + d(4), page.left + d(13), page.bottom - d(4)}, 0.f, color(Token::danger));
        if (i == 1) for (int n = 0; n < 3; ++n)
            c.fillRound({page.left + d(9), page.top + d(12) + n * d(8), page.right - d(n == 2 ? 20 : 9), page.top + d(14) + n * d(8)}, 0.f, line);
        const bool chosen = i == paper_;
        const auto accent = t.contrast() ? t[Token::ink] : t[Token::accent];
        c.strokeRound(page, r, chosen ? accent : t.cardRing, chosen ? static_cast<float>(d(2)) : 1.f);
        c.text(paperNames[i], {0, d(47), all.right, all.bottom}, chosen ? sheet.fonts().caps : sheet.fonts().meta,
               chosen ? t[Token::ink] : t[Token::inkSecondary], DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX | DT_NOCLIP);
        if (item.itemState & ODS_FOCUS) c.focusRing(all, r, accent, sheet.fonts().dpi);
        c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
        return true;
    }

    int paper() const { return paper_; }

private:
    struct Area {
        RECT box{}, title{}, text{}, keys{};
    };

    std::wstring shortcut(std::size_t card) const { return card == 0 ? spec_.quickKeys : card == 2 ? L"Ctrl+K" : std::wstring{}; }

    const wchar_t* words(std::size_t card) const { return card == 0 && spec_.quickKeys.empty() ? shortcutOff : cards[card].text; }

    static int textWidth(Sheet& sheet, HFONT font, const std::wstring& text) {
        const auto dc = GetDC(sheet.panel());
        const auto old = SelectObject(dc, font);
        SIZE size{};
        GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
        SelectObject(dc, old);
        ReleaseDC(sheet.panel(), dc);
        return size.cx;
    }

    static int textHeight(Sheet& sheet, HFONT font, const wchar_t* text, int width) {
        const auto dc = GetDC(sheet.panel());
        const auto old = SelectObject(dc, font);
        RECT area{0, 0, width, 0};
        DrawTextW(dc, text, -1, &area, DT_CALCRECT | wrapped);
        SelectObject(dc, old);
        ReleaseDC(sheet.panel(), dc);
        return area.bottom;
    }

    // Three columns; in a narrow window the cards go below one another.
    void arrange(Sheet& sheet, const RECT& body) {
        const auto d = [&](int v) { return sheet.d(v); };
        const auto& f = sheet.fonts();
        const int width = body.right - body.left, gap = d(12);
        const bool columns = width >= d(620);
        const int box = columns ? (width - 2 * gap) / 3 : width;
        const int top = body.top + textHeight(sheet, f.body, intro, width) + d(16);
        int y = top, tallest = 0;
        for (std::size_t i = 0; i < cards.size(); ++i) {
            auto& a = areas_[i];
            const int x = columns ? body.left + static_cast<int>(i) * (box + gap) : body.left;
            const int left = x + d(columns ? 16 : 48), right = x + box - d(14);
            a.title = {left, y + d(columns ? 46 : 14), right, 0};
            a.title.bottom = a.title.top + textHeight(sheet, f.strong, cards[i].title, right - left);
            a.text = {left, a.title.bottom + d(4), right, 0};
            a.text.bottom = a.text.top + textHeight(sheet, f.body, words(i), right - left);
            const int row = i == 1 ? d(66) : shortcut(i).empty() ? 0 : d(28);
            const int end = a.text.bottom + (row ? d(10) + row : 0) + d(14);
            a.keys = {left, end - d(14) - row, right, end - d(14)};
            a.box = {x, y, x + box, end};
            tallest = std::max(tallest, end - y);
            if (!columns) y = end + d(8);
        }
        if (columns) {
            for (std::size_t i = 0; i < cards.size(); ++i) {
                auto& a = areas_[i];
                const int row = a.keys.bottom - a.keys.top;
                a.box.bottom = y + tallest;
                a.keys.bottom = a.box.bottom - d(14);
                a.keys.top = a.keys.bottom - row;
            }
            y += tallest;
        }
        bottom_ = y - body.top;
        const auto& row = areas_[1].keys;
        // They reach a little past the text, so that every name fits.
        const int first = row.left - d(8);
        const int each = std::min(static_cast<int>(row.right + d(8) - first) / 4, d(68));
        for (int i = 0; i < 4; ++i) {
            const int x = first + i * each;
            swatches_[i] = {x, row.top, x + each, row.bottom};
        }
    }

    void choose(int paper) {
        paper_ = paper;
        describe();
        for (const auto button : papers_) InvalidateRect(button, nullptr, FALSE);
    }

    void describe() {
        for (int i = 0; i < 4; ++i) {
            describeControl(papers_[i], (std::wstring(paperNames[i]) + L" paper").c_str(), ROLE_SYSTEM_RADIOBUTTON,
                            STATE_SYSTEM_FOCUSABLE | (i == paper_ ? STATE_SYSTEM_CHECKED : 0));
            // Tab reaches the group once, at the chosen paper.
            const auto style = GetWindowLongW(papers_[i], GWL_STYLE);
            const bool stop = i == std::max(0, paper_);
            SetWindowLongW(papers_[i], GWL_STYLE, stop ? style | WS_TABSTOP : style & ~WS_TABSTOP);
        }
    }

    const WelcomeSpec& spec_;
    int paper_{-1}, bottom_{};
    HWND text_{};
    std::array<HWND, 4> papers_{};
    std::array<RECT, 4> swatches_{};
    std::array<Area, 3> areas_{};
    Canvas canvas_;
};
}

std::optional<int> welcomeSheet(const SheetEnv& env, const WelcomeSpec& spec) {
    WelcomeContent content(spec);
    Sheet sheet(env, content, L"Welcome to Paperly");
    sheet.width(820);
    sheet.buttons({{IDCANCEL, L"Skip", ButtonLook::secondary}, {IDOK, L"Start writing", ButtonLook::primary}}, IDOK);
    if (sheet.run() != IDOK) return std::nullopt;
    return content.paper();
}
}
