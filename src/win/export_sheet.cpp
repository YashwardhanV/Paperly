#include "export_sheet.h"
#include "text.h"
#include "uia.h"

#include <commctrl.h>
#include <commdlg.h>
#include <oleacc.h>
#include <richedit.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <thread>
#include <tuple>
#include <utility>

namespace paperly::publishing {
namespace {
constexpr UINT_PTR tickTimer = 1, debounceTimer = 2;
constexpr int leftColumn = 420, chapterRow = 32, cardHeight = 76;
// Cards left to right, and the Options::format each one stands for.
constexpr int cardFormat[3]{1, 2, 0};
constexpr const wchar_t* cardTitle[3]{L"PDF", L"EPUB", L"Text"};
constexpr const wchar_t* cardHint[3]{L"Fixed pages, prints exactly", L"Kindle and e-readers", L"Plain .txt to reuse"};
constexpr const wchar_t* scopeNames[3]{L"This note", L"Selected notes", L"Whole notebook"};
constexpr const wchar_t* questionNames[3]{L"Omit", L"Inline", L"At end"};
constexpr const wchar_t* questionMeaning[3]{L"omit", L"after each paragraph", L"at the end of each chapter"};
enum Scope { thisNote, selectedNotes, wholeNotebook };
enum class Stage { idle, copying, rendering, previewing, ready, saving, published, locked, failed };
enum class Work { full, render, page, publish };

std::wstring textOf(HWND control) {
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    text.resize(static_cast<std::size_t>(length));
    return text;
}

std::wstring plural(int n, const wchar_t* one, const wchar_t* many) {
    return std::to_wstring(n) + L" " + (n == 1 ? one : many);
}

class ExportContent : public SheetContent {
public:
    ExportContent(const fs::path& profile, Selection list) : profile_(profile), list_(std::move(list)) {
        ini_ = profile_ / L"export.ini";
        for (std::size_t i = 0; i < list_.entries.size(); ++i) {
            order_.push_back(i);
            included_.push_back(list_.entries[i].id == list_.active);
        }
        scope_ = list_.active ? thisNote : wholeNotebook;
        format_ = pref(L"Format", 2);
        questions_ = pref(L"Questions", 2);
        dark_ = pref(L"Dark");
        ruled_ = pref(L"Ruled");
        hand_ = pref(L"Hand");
        letter_ = pref(L"Letter");
        lf_ = pref(L"LF");
    }
    ~ExportContent() override {
        stop();
        discard();
        if (pane_) DeleteObject(pane_);
    }
    std::optional<fs::path> saved;

    void create(Sheet& sheet) override {
        sheet_ = &sheet;
        const auto& t = sheet.theme();
        pane_ = CreateSolidBrush(paneColor(t));
        const auto caps = [&](const wchar_t* text) {
            const auto label = sheet.child(L"STATIC", text, SS_NOPREFIX | SS_ENDELLIPSIS, 0);
            SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(sheet.fonts().caps), FALSE);
            return label;
        };
        what_ = caps(L"WHAT");
        for (int i = 0; i < 3; ++i) {
            scope[i].create(sheet.panel(), static_cast<UINT>(exportScopeBase + i), ButtonLook::segment, scopeNames[i], {},
                            scopeNames[i]);
            ShowWindow(scope[i].handle(), SW_SHOWNA);
        }
        if (!list_.active) EnableWindow(scope[0].handle(), FALSE);
        chaptersLabel_ = caps(L"CHAPTERS \u00B7 DRAG OR ALT+\u2191\u2193 TO REORDER");
        chapterCount_ = sheet.child(L"STATIC", L"", SS_NOPREFIX | SS_RIGHT, 0);
        SendMessageW(chapterCount_, WM_SETFONT, reinterpret_cast<WPARAM>(sheet.fonts().meta), FALSE);
        list = sheet.child(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_NOCOLUMNHEADER | LVS_SINGLESEL |
                           LVS_SHOWSELALWAYS, exportChapters);
        ListView_SetExtendedListViewStyle(list, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
        LVCOLUMNW column{};
        column.mask = LVCF_WIDTH;
        column.cx = 100;
        ListView_InsertColumn(list, 0, &column);
        ListView_SetBkColor(list, t.card);
        rows_ = ImageList_Create(1, sheet.d(chapterRow), ILC_COLOR32, 1, 0);
        ListView_SetImageList(list, rows_, LVSIL_SMALL);
        nameControl(list, L"Chapters. Space includes or leaves out a note; Alt+Up and Alt+Down move it.");
        ListView_SetItemCountEx(list, static_cast<int>(order_.size()), 0);
        formatLabel_ = caps(L"FORMAT");
        for (int i = 0; i < 3; ++i) {
            cards[i].create(sheet.panel(), static_cast<UINT>(exportFormatBase + i), ButtonLook::card,
                            (std::wstring(cardTitle[i]) + L", " + cardHint[i]).c_str(), {}, cardTitle[i], cardHint[i]);
            ShowWindow(cards[i].handle(), SW_SHOWNA);
        }
        titleLabel_ = caps(L"BOOK TITLE");
        authorLabel_ = caps(L"AUTHOR");
        std::wstring bookTitle = fromUtf8(list_.name);
        if (scope_ == thisNote)
            for (const auto& entry : list_.entries) if (entry.id == list_.active) bookTitle = fromUtf8(entry.name);
        title_ = sheet.child(L"EDIT", bookTitle.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, exportTitle);
        author_ = sheet.child(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, exportAuthor);
        for (auto* field : {&title_, &author_}) SendMessageW(*field, EM_SETLIMITTEXT, 256, 0);
        SendMessageW(author_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Optional"));
        nameControl(title_, L"Book title");
        nameControl(author_, L"Author, optional");
        paperLabel_ = sheet.child(L"STATIC", L"Paper size", SS_NOPREFIX, 460);
        for (int i = 0; i < 2; ++i) {
            paper[i].create(sheet.panel(), static_cast<UINT>(exportPaperBase + i), ButtonLook::segment, L"", {}, L"");
            ShowWindow(paper[i].handle(), SW_SHOWNA);
        }
        questionLabel_ = sheet.child(L"STATIC", L"Study questions", SS_NOPREFIX, 461);
        for (int i = 0; i < 3; ++i) {
            question[i].create(sheet.panel(), static_cast<UINT>(exportQuestionBase + i), ButtonLook::segment,
                               (std::wstring(L"Study questions: ") + questionMeaning[i]).c_str(), {}, questionNames[i]);
            ShowWindow(question[i].handle(), SW_SHOWNA);
        }
        handLabel_ = sheet.child(L"STATIC", L"Handwriting font (Kalam)", SS_NOPREFIX, 462);
        ruledLabel_ = sheet.child(L"STATIC", L"Ruled lines", SS_NOPREFIX, 463);
        darkLabel_ = sheet.child(L"STATIC", L"Dark paper", SS_NOPREFIX, 464);
        hand.create(sheet.panel(), exportHand, ButtonLook::toggle, L"Handwriting font (Kalam)");
        ruled.create(sheet.panel(), exportRuled, ButtonLook::toggle, L"Ruled lines");
        dark.create(sheet.panel(), exportDark, ButtonLook::toggle, L"Dark paper");
        for (auto* b : {&hand, &ruled, &dark}) ShowWindow(b->handle(), SW_SHOWNA);
        policy_ = sheet.child(L"STATIC", L"", SS_NOPREFIX | SS_EDITCONTROL, 0);
        SendMessageW(policy_, WM_SETFONT, reinterpret_cast<WPARAM>(sheet.fonts().meta), FALSE);

        // The preview pane.
        status_ = sheet.child(L"STATIC", L"Copying saved notes\u2026", SS_NOPREFIX | SS_ENDELLIPSIS, exportStatus);
        previous.create(sheet.panel(), exportPrevious, ButtonLook::icon, L"Previous page", Icon::chevronLeft);
        next.create(sheet.panel(), exportNext, ButtonLook::icon, L"Next page", Icon::chevronRight);
        narrow.create(sheet.panel(), exportNarrow, ButtonLook::check, L"Narrow", {}, L"Narrow");
        large.create(sheet.panel(), exportLarge, ButtonLook::check, L"Larger type", {}, L"Larger type");
        canvas_ = sheet.child(L"STATIC", L"", SS_OWNERDRAW, exportCanvas);
        describeControl(canvas_, L"PDF page preview", ROLE_SYSTEM_GRAPHIC, 0);
        text_ = sheet.child(MSFTEDIT_CLASS, L"", ES_READONLY | ES_MULTILINE | WS_VSCROLL | WS_TABSTOP, exportText);
        nameControl(text_, L"Export preview");

        remember.create(sheet.panel(), exportRemember, ButtonLook::check, L"Remember these settings", {},
                        L"Remember these settings");
        remember.on(true);
        detached.create(sheet.panel(), exportDetached, ButtonLook::quiet, L"Questions that need placement", Icon::question);
        ShowWindow(remember.handle(), SW_SHOWNA);
        applyChoices();
        sheet.initial(scope[scope_].handle());
        dirtyCopy_ = true;
    }

    int height(Sheet& sheet, int) override { return sheet.d(560); }

    void layout(Sheet& sheet, const RECT& body) override {
        tracks_.clear();
        const auto d = [&](int v) { return sheet.d(v); };
        RECT client{};
        GetClientRect(sheet.panel(), &client);
        const int left = body.left, right = body.left + d(leftColumn) - d(40);
        column_ = body.left + d(leftColumn) - d(20);
        paneArea_ = {column_, body.top, client.right, sheet.footer().top};
        int y = body.top + d(14);
        const auto label = [&](HWND control, int x, int w) {
            MoveWindow(control, x, y, w, d(16), TRUE);
        };
        label(what_, left, right - left);
        y += d(20);
        segments(scope.data(), 3, left, y, right - left);
        y += d(34) + d(16);
        label(chaptersLabel_, left, right - left - d(70));
        MoveWindow(chapterCount_, right - d(70), y, d(70), d(16), TRUE);
        y += d(20);
        // The list takes what the rest of the column leaves.
        const int below = d(16) + d(20) + d(cardHeight) + d(16) + d(20) + d(34) + d(14) + rowsShown() * d(36) + d(36);
        const int listHeight = std::max(d(chapterRow) * 2 + d(4), static_cast<int>(body.bottom) - y - below);
        listArea_ = {left, y, right, y + listHeight};
        MoveWindow(list, left + 1, y + 1, right - left - 2, listHeight - 2, TRUE);
        RECT inside{};
        GetClientRect(list, &inside);
        ListView_SetColumnWidth(list, 0, std::max<int>(d(80), inside.right));
        y += listHeight + d(16);
        label(formatLabel_, left, right - left);
        y += d(20);
        const int cardWidth = (right - left - 2 * d(8)) / 3;
        for (int i = 0; i < 3; ++i) MoveWindow(cards[i].handle(), left + i * (cardWidth + d(8)), y, cardWidth, d(cardHeight), TRUE);
        y += d(cardHeight) + d(16);
        const int half = (right - left - d(10)) / 2;
        MoveWindow(titleLabel_, left, y, half, d(16), TRUE);
        MoveWindow(authorLabel_, left + half + d(10), y, half, d(16), TRUE);
        y += d(20);
        sheet.place(title_, {left, y, left + half, y + d(34)});
        sheet.place(author_, {left + half + d(10), y, right, y + d(34)});
        y += d(34) + d(14);
        // Labels end where the control on their right begins.
        const auto row = [&](HWND labelControl, bool shown, int control) {
            ShowWindow(labelControl, shown ? SW_SHOWNA : SW_HIDE);
            if (!shown) return false;
            MoveWindow(labelControl, left, y + d(8), std::max(0, right - left - control - d(8)), d(20), TRUE);
            return true;
        };
        for (auto& b : paper) ShowWindow(b.handle(), format_ != 2 ? SW_SHOWNA : SW_HIDE);
        if (row(paperLabel_, format_ != 2, d(format_ == 1 ? 200 : 250))) {
            segments(paper.data(), 2, right - d(format_ == 1 ? 200 : 250), y, d(format_ == 1 ? 200 : 250));
            y += d(36);
        }
        if (row(questionLabel_, true, d(240))) {
            segments(question.data(), 3, right - d(240), y, d(240));
            y += d(36);
        }
        for (auto [labelControl, toggle, shown] : {std::tuple{handLabel_, &hand, format_ != 0},
                                                   std::tuple{ruledLabel_, &ruled, format_ == 1},
                                                   std::tuple{darkLabel_, &dark, format_ == 1}}) {
            ShowWindow(toggle->handle(), shown ? SW_SHOWNA : SW_HIDE);
            if (!row(labelControl, shown, d(44))) continue;
            MoveWindow(toggle->handle(), right - d(44), y + d(5), d(44), d(26), TRUE);
            y += d(36);
        }
        MoveWindow(policy_, left, y + d(4), right - left, d(32), TRUE);

        // Pane: status and page buttons in a header row, then the page.
        const int paneLeft = paneArea_.left + d(20), paneRight = paneArea_.right - d(20);
        int x = paneRight;
        const bool paged = format_ != 0;
        for (auto* b : {&next, &previous}) {
            ShowWindow(b->handle(), paged ? SW_SHOWNA : SW_HIDE);
            x -= d(30);
            MoveWindow(b->handle(), x, paneArea_.top + d(9), d(30), d(30), TRUE);
        }
        const bool epub = format_ == 2;
        for (auto* b : {&large, &narrow}) {
            ShowWindow(b->handle(), epub ? SW_SHOWNA : SW_HIDE);
            const int w = b->preferredWidth(sheet.fonts());
            x -= w + d(8);
            MoveWindow(b->handle(), x, paneArea_.top + d(9), w, d(30), TRUE);
        }
        MoveWindow(status_, paneLeft, paneArea_.top + d(15), std::max(0, x - paneLeft - d(8)), d(20), TRUE);
        pageArea_ = {paneLeft, paneArea_.top + d(48), paneRight, paneArea_.bottom - d(16)};
        MoveWindow(canvas_, pageArea_.left, pageArea_.top, pageArea_.right - pageArea_.left, pageArea_.bottom - pageArea_.top, TRUE);
        const int textWidth = std::min<int>(pageArea_.right - pageArea_.left, d(640));
        const int textLeft = pageArea_.left + (pageArea_.right - pageArea_.left - textWidth) / 2;
        MoveWindow(text_, textLeft, pageArea_.top, textWidth, pageArea_.bottom - pageArea_.top, TRUE);

        // Footer: Remember these settings and the placement note, left of the buttons.
        const auto footer = sheet.footer();
        const int footerY = footer.top + (footer.bottom - footer.top - d(30)) / 2;
        const int rememberWidth = remember.preferredWidth(sheet.fonts());
        MoveWindow(remember.handle(), footer.left, footerY, rememberWidth, d(30), TRUE);
        const int detachedWidth = std::min<int>(detached.preferredWidth(sheet.fonts()),
                                                std::max<int>(0, footer.right - footer.left - rememberWidth - d(16)));
        MoveWindow(detached.handle(), footer.left + rememberWidth + d(16), footerY, detachedWidth, d(30), TRUE);
        if (!started_) {
            // The first copy starts once the sheet has its size.
            started_ = true;
            refresh(sheet);
        }
    }

    std::wstring saveLabel() const {
        return format_ == 1 ? L"Save PDF\u2026" : format_ == 2 ? L"Save EPUB\u2026" : L"Save text\u2026";
    }

    void paint(Sheet& sheet, Canvas& c, const RECT&) override {
        const auto& t = sheet.theme();
        c.fillRound(paneArea_, 0.f, paneColor(t));
        if (t.rules) c.fillRound({paneArea_.left, paneArea_.top, paneArea_.left + 1, paneArea_.bottom}, 0.f, t[Token::rule]);
        // The chapter list sits in a card.
        const float r = static_cast<float>(sheet.d(8));
        c.fillRound(listArea_, r, t.card);
        RECT ring = listArea_;
        InflateRect(&ring, 0, 0);
        c.strokeRound(ring, r, t.cardRing, 1.f);
        // Segmented tracks.
        for (const auto& track : tracks_) c.fillRound(track, static_cast<float>(sheet.d(8)), segmentTrack(t));
        if (format_ != 1 && !shownStyle(text_)) {
            c.text(L"Preparing the preview\u2026", pageArea_, sheet.fonts().body, t[Token::inkSecondary],
                   DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        }
    }

    bool draw(Sheet& sheet, const DRAWITEMSTRUCT& item) override {
        const auto& t = sheet.theme();
        auto& f = sheet.fonts();
        if (item.hwndItem == canvas_) {
            drawPage(item.hDC, item.rcItem, page_, paneColor(t));
            if (page_.pixels.empty()) {
                SetBkMode(item.hDC, TRANSPARENT);
                SetTextColor(item.hDC, t[Token::inkSecondary]);
                const auto old = SelectObject(item.hDC, f.body);
                RECT area = item.rcItem;
                DrawTextW(item.hDC, L"Preparing the preview\u2026", -1, &area, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
                SelectObject(item.hDC, old);
            }
            return true;
        }
        for (auto* b : buttons()) if (b->draw(item, t, f)) return true;
        return false;
    }

    std::optional<LRESULT> message(Sheet& sheet, UINT message, WPARAM wParam, LPARAM lParam) override {
        const auto control = reinterpret_cast<HWND>(lParam);
        const bool inPane = control == status_ || control == previous.handle() || control == next.handle() ||
                            control == narrow.handle() || control == large.handle() || control == canvas_;
        switch (message) {
        case WM_CTLCOLORSTATIC:
            if (inPane) {
                const auto dc = reinterpret_cast<HDC>(wParam);
                SetBkColor(dc, paneColor(sheet.theme()));
                SetTextColor(dc, sheet.theme()[Token::ink]);
                return reinterpret_cast<LRESULT>(pane_);
            }
            break;
        case WM_CTLCOLORBTN:
            if (inPane) return reinterpret_cast<LRESULT>(pane_);
            break;
        case WM_MOUSEMOVE:
            if (dragging_) {
                dragTo(sheet);
                return 0;
            }
            break;
        case WM_LBUTTONUP:
            if (dragging_) {
                drop(sheet, true);
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
            if (dragging_) drop(sheet, false);
            break;
        }
        return std::nullopt;
    }

    bool command(Sheet& sheet, int id, int code, HWND) override {
        if (code == EN_CHANGE && (id == exportTitle || id == exportAuthor)) {
            if (!applying_) {
                if (id == exportTitle) titleEdited_ = true;
                changed(sheet, false);
            }
            return true;
        }
        if (code != BN_CLICKED) return false;
        if (id >= exportScopeBase && id < exportScopeBase + 3) {
            chooseScope(sheet, id - exportScopeBase);
            return true;
        }
        if (id >= exportFormatBase && id < exportFormatBase + 3) {
            const int format = cardFormat[id - exportFormatBase];
            if (format != format_) {
                format_ = format;
                chapter_ = 0;
                applyChoices();
                sheet.relayout();
                changed(sheet, false);
            }
            return true;
        }
        if (id >= exportPaperBase && id < exportPaperBase + 2) {
            (format_ == 1 ? letter_ : lf_) = id - exportPaperBase;
            applyChoices();
            changed(sheet, false);
            return true;
        }
        if (id >= exportQuestionBase && id < exportQuestionBase + 3) {
            questions_ = id - exportQuestionBase;
            applyChoices();
            changed(sheet, false);
            return true;
        }
        switch (id) {
        case exportHand: hand_ = !hand_; applyChoices(); changed(sheet, false); return true;
        case exportRuled: ruled_ = !ruled_; applyChoices(); changed(sheet, false); return true;
        case exportDark: dark_ = !dark_; applyChoices(); changed(sheet, false); return true;
        case exportRemember: remember.on(!remember.on()); return true;
        case exportNarrow: narrow.on(!narrow.on()); if (ready()) display(sheet); return true;
        case exportLarge: large.on(!large.on()); if (ready()) display(sheet); return true;
        case exportPrevious:
        case exportNext: turn(sheet, id == exportNext ? 1 : -1); return true;
        case exportDetached: showDetached(sheet); return true;
        case IDOK: save(sheet); return true;
        default: return false;
        }
    }

    std::optional<LRESULT> notify(Sheet& sheet, NMHDR& header) override {
        if (header.hwndFrom != list) return std::nullopt;
        switch (header.code) {
        case NM_CUSTOMDRAW: return drawRows(sheet, *reinterpret_cast<NMLVCUSTOMDRAW*>(&header));
        case LVN_GETDISPINFOW: {
            auto& info = *reinterpret_cast<NMLVDISPINFOW*>(&header);
            const int row = info.item.iItem;
            if ((info.item.mask & LVIF_TEXT) && row >= 0 && row < static_cast<int>(order_.size()) && info.item.cchTextMax > 0) {
                const auto text = rowText(row);
                wcsncpy_s(info.item.pszText, static_cast<std::size_t>(info.item.cchTextMax), text.c_str(), _TRUNCATE);
            }
            return 0;
        }
        case NM_CLICK: {
            const auto& click = *reinterpret_cast<NMITEMACTIVATE*>(&header);
            if (click.iItem >= 0 && click.ptAction.x < sheet.d(56)) toggle(sheet, click.iItem);
            return 0;
        }
        case LVN_BEGINDRAG: {
            const auto& drag = *reinterpret_cast<NMLISTVIEW*>(&header);
            if (drag.iItem < 0) return 0;
            dragging_ = true;
            dragRow_ = drag.iItem;
            dropRow_ = -1;
            SetCapture(sheet.panel());
            return 0;
        }
        case NM_SETFOCUS:
        case NM_KILLFOCUS: {
            const int row = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
            if (row >= 0) ListView_RedrawItems(list, row, row);
            return 0;
        }
        }
        return std::nullopt;
    }

    bool key(Sheet& sheet, const MSG& message) override {
        const auto focus = GetFocus();
        if (focus == list && (message.message == WM_SYSKEYDOWN || message.message == WM_KEYDOWN)) {
            const int row = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
            const bool alt = message.message == WM_SYSKEYDOWN || GetKeyState(VK_MENU) < 0;
            if (alt && (message.wParam == VK_UP || message.wParam == VK_DOWN) && row >= 0) {
                move(sheet, row, row + (message.wParam == VK_UP ? -1 : 1));
                return true;
            }
            if (message.message == WM_KEYDOWN && message.wParam == VK_SPACE && row >= 0) {
                toggle(sheet, row);
                return true;
            }
        }
        if (message.message != WM_KEYDOWN || (message.wParam != VK_LEFT && message.wParam != VK_RIGHT)) return false;
        // Left and Right move inside a segmented control and choose.
        for (auto group : std::array<std::pair<ChromeButton*, int>, 3>{{{scope.data(), 3}, {paper.data(), 2}, {question.data(), 3}}}) {
            for (int i = 0; i < group.second; ++i) {
                if (group.first[i].handle() != focus) continue;
                int j = i;
                do j = (j + (message.wParam == VK_RIGHT ? 1 : group.second - 1)) % group.second;
                while (j != i && !IsWindowEnabled(group.first[j].handle()));
                SetFocus(group.first[j].handle());
                SendMessageW(group.first[j].handle(), BM_CLICK, 0, 0);
                return true;
            }
        }
        if (message.wParam == VK_LEFT || message.wParam == VK_RIGHT) {
            for (int i = 0; i < 3; ++i) {
                if (cards[i].handle() != focus) continue;
                const int j = (i + (message.wParam == VK_RIGHT ? 1 : 2)) % 3;
                SetFocus(cards[j].handle());
                SendMessageW(cards[j].handle(), BM_CLICK, 0, 0);
                return true;
            }
        }
        (void)sheet;
        return false;
    }

    void timer(Sheet& sheet, UINT_PTR id) override {
        if (id == debounceTimer) {
            KillTimer(sheet.panel(), debounceTimer);
            refresh(sheet);
        } else if (id == tickTimer) tick(sheet);
    }

    bool closing(Sheet&, int id) override {
        if (id == exportSaved) return true;
        if (id == IDOK) return false;
        stop();
        discard();
        return true;
    }


private:
    std::array<ChromeButton, 3> scope, cards, question;
    std::array<ChromeButton, 2> paper;
    ChromeButton hand, ruled, dark, previous, next, narrow, large, remember, detached;
    HWND list{};

    std::vector<ChromeButton*> buttons() {
        std::vector<ChromeButton*> all{&hand, &ruled, &dark, &previous, &next, &narrow, &large, &remember, &detached};
        for (auto* group : {&scope, &cards, &question}) for (auto& b : *group) all.push_back(&b);
        for (auto& b : paper) all.push_back(&b);
        return all;
    }

    static COLORREF paneColor(const Theme& t) {
        return t.contrast() ? t[Token::surface] : mix(t[Token::surface], t[Token::ink], t.dark() ? 14 : 20);
    }

    int pref(const wchar_t* key, int maximum = 1) const {
        return std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Export", key, 0, ini_.c_str())), 0, maximum);
    }

    int rowsShown() const { return (format_ != 2 ? 1 : 0) + 1 + (format_ != 0 ? 1 : 0) + (format_ == 1 ? 2 : 0); }

    void segments(ChromeButton* group, int count, int x, int y, int width) {
        const int pad = sheet_->d(3);
        tracks_.push_back({x, y, x + width, y + sheet_->d(34)});
        const int each = (width - 2 * pad) / count;
        for (int i = 0; i < count; ++i)
            MoveWindow(group[i].handle(), x + pad + i * each, y + pad, i == count - 1 ? width - 2 * pad - i * each : each,
                       sheet_->d(34) - 2 * pad, TRUE);
    }

    // Reflects the choices on the controls.
    void applyChoices() {
        applying_ = true;
        for (int i = 0; i < 3; ++i) scope[i].on(i == scope_);
        for (int i = 0; i < 3; ++i) cards[i].on(cardFormat[i] == format_);
        const bool pdf = format_ == 1;
        const wchar_t* paperNames[2]{pdf ? L"A4" : L"Windows (CRLF)", pdf ? L"Letter" : L"Portable (LF)"};
        const int chosenPaper = pdf ? letter_ : lf_;
        for (int i = 0; i < 2; ++i) {
            paper[i].label(paperNames[i]);
            SetWindowTextW(paper[i].handle(), (std::wstring(pdf ? L"Paper size: " : L"Line endings: ") + paperNames[i]).c_str());
            paper[i].on(i == chosenPaper);
        }
        SetWindowTextW(paperLabel_, pdf ? L"Paper size" : L"Line endings");
        for (int i = 0; i < 3; ++i) question[i].on(i == questions_);
        hand.on(hand_);
        ruled.on(ruled_);
        dark.on(dark_);
        EnableWindow(title_, format_ != 0);
        EnableWindow(author_, format_ != 0);
        SetWindowTextW(policy_, format_ == 1 ? L"PDF writes with Noto or Kalam and Noto Mono for code, so pages look the same "
                                               L"everywhere." :
                                format_ == 2 ? L"E-readers can change the font and page layout." :
                                               L"UTF-8 without a byte-order mark. Each chapter starts with its title.");
        if (auto* save = sheet_->button(IDOK)) {
            save->label(saveLabel());
            SetWindowTextW(save->handle(), format_ == 1 ? L"Save PDF" : format_ == 2 ? L"Save EPUB" : L"Save text");
        }
        const int count = static_cast<int>(chosen().size());
        SetWindowTextW(chapterCount_, (std::to_wstring(count) + L" of " + std::to_wstring(order_.size())).c_str());
        std::wstring missing;
        int questions = 0;
        for (const auto id : chosen()) {
            for (const auto& entry : list_.entries) {
                if (entry.id != id) continue;
                questions += static_cast<int>(entry.detached.size());
            }
        }
        detachedCount_ = questions;
        ShowWindow(detached.handle(), questions ? SW_SHOWNA : SW_HIDE);
        const auto pill = plural(questions, L"question needs", L"questions need") + L" placement";
        detached.label(pill);
        SetWindowTextW(detached.handle(), (pill + L". They are left out of the export.").c_str());
        if (list) InvalidateRect(list, nullptr, FALSE);
        applying_ = false;
    }

    std::vector<NoteId> chosen() const {
        std::vector<NoteId> ids;
        if (scope_ == thisNote) {
            if (list_.active) ids.push_back(list_.active);
            return ids;
        }
        for (const auto i : order_)
            if (scope_ == wholeNotebook || included_[i]) ids.push_back(list_.entries[i].id);
        return ids;
    }

    bool included(int row) const {
        const auto i = order_[static_cast<std::size_t>(row)];
        return scope_ == wholeNotebook || (scope_ == thisNote ? list_.entries[i].id == list_.active : included_[i]);
    }

    std::wstring rowText(int row) const {
        const auto& entry = list_.entries[order_[static_cast<std::size_t>(row)]];
        const auto name = entry.name.empty() ? std::wstring(L"Untitled") : fromUtf8(entry.name);
        return std::to_wstring(row + 1) + L" \u00B7 " + name + (included(row) ? L", included" : L", left out");
    }

    void chooseScope(Sheet& sheet, int value) {
        if (value == scope_) return;
        if (value == selectedNotes && scope_ != selectedNotes) {
            for (std::size_t i = 0; i < included_.size(); ++i)
                included_[i] = scope_ == wholeNotebook || list_.entries[i].id == list_.active;
        }
        scope_ = value;
        if (!titleEdited_) {
            applying_ = true;
            std::wstring name = fromUtf8(list_.name);
            if (scope_ == thisNote)
                for (const auto& entry : list_.entries) if (entry.id == list_.active) name = fromUtf8(entry.name);
            SetWindowTextW(title_, name.c_str());
            applying_ = false;
        }
        chapter_ = 0;
        applyChoices();
        changed(sheet, true);
    }

    void toggle(Sheet& sheet, int row) {
        if (row < 0 || row >= static_cast<int>(order_.size())) return;
        if (scope_ != selectedNotes) {
            for (std::size_t i = 0; i < included_.size(); ++i)
                included_[i] = scope_ == wholeNotebook || list_.entries[i].id == list_.active;
            scope_ = selectedNotes;
        }
        const auto i = order_[static_cast<std::size_t>(row)];
        included_[i] = !included_[i];
        applyChoices();
        sheet.announce(fromUtf8(list_.entries[i].name) + (included_[i] ? L" included" : L" left out"));
        changed(sheet, true);
    }

    void move(Sheet& sheet, int from, int to) {
        if (from < 0 || to < 0 || from >= static_cast<int>(order_.size()) || to >= static_cast<int>(order_.size()) || from == to)
            return;
        const auto item = order_[static_cast<std::size_t>(from)];
        order_.erase(order_.begin() + from);
        order_.insert(order_.begin() + to, item);
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_SetItemState(list, to, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, to, FALSE);
        InvalidateRect(list, nullptr, FALSE);
        sheet.announce(fromUtf8(list_.entries[item].name) + L", chapter " + std::to_wstring(to + 1));
        if (scope_ != thisNote) {
            chapter_ = 0;
            changed(sheet, true);
        }
    }

    void dragTo(Sheet& sheet) {
        POINT at{};
        GetCursorPos(&at);
        ScreenToClient(list, &at);
        LVHITTESTINFO test{};
        test.pt = at;
        int row = ListView_HitTest(list, &test);
        if (row < 0) row = at.y < 0 ? 0 : static_cast<int>(order_.size()) - 1;
        if (row != dropRow_) {
            dropRow_ = row;
            InvalidateRect(list, nullptr, FALSE);
        }
        (void)sheet;
    }

    void drop(Sheet& sheet, bool apply) {
        dragging_ = false;
        const int from = dragRow_, to = dropRow_;
        dropRow_ = -1;
        if (GetCapture() == sheet.panel()) ReleaseCapture();
        InvalidateRect(list, nullptr, FALSE);
        if (apply && to >= 0) move(sheet, from, to);
    }

    LRESULT drawRows(Sheet& sheet, NMLVCUSTOMDRAW& draw) {
        if (draw.nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
        if (draw.nmcd.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
        const int row = static_cast<int>(draw.nmcd.dwItemSpec);
        if (row < 0 || row >= static_cast<int>(order_.size())) return CDRF_SKIPDEFAULT;
        RECT area{};
        ListView_GetItemRect(list, row, &area, LVIR_BOUNDS);
        RECT client{};
        GetClientRect(list, &client);
        area.left = 0;
        area.right = client.right;
        const auto& t = sheet.theme();
        const auto& f = sheet.fonts();
        const auto d = [&](int v) { return sheet.d(v); };
        if (area.bottom <= area.top || !rowCanvas_.begin({area.right, area.bottom - area.top}, t.card)) return CDRF_SKIPDEFAULT;
        auto& c = rowCanvas_;
        const int h = area.bottom - area.top, w = area.right;
        const auto state = ListView_GetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED);
        const bool selected = (state & LVIS_SELECTED) && GetFocus() == list;
        const RECT face{d(4), d(2), w - d(4), h - d(2)};
        if (selected) c.fillRound(face, static_cast<float>(d(6)), t.selected);
        const bool on = included(row);
        const bool active = scope_ != thisNote;
        const auto ink = selected ? t.selectedInk : on ? t[Token::ink] : t[Token::inkSecondary];
        c.text(L"\u22EE\u22EE", {d(8), 0, d(24), h}, f.meta, t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        const int box = d(16);
        const RECT square{d(28), (h - box) / 2, d(28) + box, (h - box) / 2 + box};
        if (on) {
            c.fillRound(square, static_cast<float>(d(4)), active ? (t.contrast() ? t.selected : t[Token::accent]) : t[Token::inkSecondary]);
            c.icon(Icon::check, square.left + d(1), square.top + d(1), box - d(2), t.contrast() ? t.selectedInk : t[Token::onAccent]);
        } else {
            RECT ring = square;
            InflateRect(&ring, -1, -1);
            c.strokeRound(ring, static_cast<float>(d(4)), t[Token::inkSecondary], 1.5f);
        }
        const auto& entry = list_.entries[order_[static_cast<std::size_t>(row)]];
        const auto name = std::to_wstring(row + 1) + L" \u00B7 " + (entry.name.empty() ? std::wstring(L"Untitled") : fromUtf8(entry.name));
        c.text(name, {d(54), 0, w - d(10), h}, f.body, ink, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (dragging_ && row == dropRow_) {
            const int y = dropRow_ > dragRow_ ? h - d(2) : 0;
            c.fillRound({d(4), y, w - d(4), y + d(2)}, 0.f, t[Token::accent]);
        }
        if ((state & LVIS_FOCUSED) && GetFocus() == list)
            c.focusRing(face, static_cast<float>(d(6)), t.contrast() ? t[Token::ink] : t[Token::accent], f.dpi);
        c.end(draw.nmcd.hdc, {area.left, area.top});
        return CDRF_SKIPDEFAULT;
    }

    void showDetached(Sheet& sheet) {
        std::wstring lines;
        for (const auto id : chosen())
            for (const auto& entry : list_.entries)
                if (entry.id == id)
                    for (const auto& q : entry.detached) lines += L"\n\u2022 " + fromUtf8(entry.name) + L": " + fromUtf8(q);
        ConfirmSpec spec;
        spec.title = L"Questions left out";
        spec.message = L"These questions are not attached to a paragraph, so the export leaves them out. Reattach them "
                       L"from the Study panel, then export again." + lines;
        spec.buttons = {{IDOK, L"OK", ButtonLook::primary}};
        spec.defaultId = IDOK;
        confirmSheet(sheet.env(), spec);
    }

    // ---- Rendering ------------------------------------------------------------------------
    Options options() const {
        Options o;
        o.format = format_;
        o.questions = questions_;
        o.notebook = scope_ != thisNote;
        o.lf = format_ == 0 && lf_;
        o.letter = format_ == 1 && letter_;
        o.dark = dark_;
        o.ruled = ruled_;
        o.handwriting = hand_;
        o.title = toUtf8(textOf(title_));
        o.author = toUtf8(textOf(author_));
        if (o.title.empty()) o.title = "Paperly";
        wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
        o.locale = GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH) ? toUtf8(locale) : "en";
        o.id = jobId_;
        o.order = chosen();
        return o;
    }

    bool ready() const { return rendered_ && !worker_.joinable(); }

    void changed(Sheet& sheet, bool copy) {
        rendered_ = false;
        if (copy) dirtyCopy_ = true;
        else dirtyRender_ = true;
        status(L"Updating the preview\u2026");
        SetTimer(sheet.panel(), debounceTimer, 300, nullptr);
    }

    void refresh(Sheet& sheet) {
        if (!dirtyCopy_ && !dirtyRender_) return;
        if (worker_.joinable()) {
            // A newer choice wins: the running render stops and the tick starts again.
            cancel_ = true;
            return;
        }
        if (chosen().empty()) {
            status(L"Choose at least one note to export.");
            sheet.enable(IDOK, false);
            return;
        }
        sheet.enable(IDOK, true);
        if (dirtyCopy_) start(sheet, Work::full);
        else if (dirtyRender_) start(sheet, Work::render);
    }

    void start(Sheet& sheet, Work work) {
        cancel_ = false;
        KillTimer(sheet.panel(), debounceTimer);
        sql::Connection reader(nullptr, sqlite3_close);
        try {
            if (work == Work::full) {
                discard();
                jobId_ = newToken().substr(1, 36);
                options_ = options();
                root_ = createJob(profile_, jobId_);
                // Pin the saved revisions before the sheet returns to waiting for input.
                reader = pin(profile_);
                page_ = {};
                pageIndex_ = 0;
            } else if (work == Work::render) {
                options_ = options();
            }
        } catch (...) {
            fail(sheet);
            return;
        }
        if (work == Work::full || work == Work::render) dirtyCopy_ = dirtyRender_ = false;
        running_ = work;
        done_ = 0;
        stage_ = work == Work::full ? Stage::copying : work == Work::render ? Stage::rendering :
                 work == Work::page ? Stage::previewing : Stage::saving;
        status(work == Work::full ? L"Copying saved notes\u2026" : work == Work::publish ? L"Saving\u2026" :
               work == Work::page ? L"Rendering page\u2026" : L"Updating the preview\u2026");
        SetTimer(sheet.panel(), tickTimer, 100, nullptr);
        const auto root = root_;
        const auto opts = options_;
        const int page = pageIndex_;
        worker_ = std::thread([this, work, root, opts, page, reader = std::move(reader)]() mutable {
            try {
                if (work == Work::publish) {
                    stage_ = publish(root / "result", target_, replace_, cancel_) ? Stage::published : Stage::locked;
                    return;
                }
                if (work == Work::full) {
                    snapshot(reader.get(), root, opts, cancel_, done_);
                    reader.reset();
                }
                if (work == Work::render) retune(root, opts);
                if (work == Work::full || work == Work::render) {
                    stage_ = Stage::rendering;
                    if (cancel_) throw std::runtime_error("cancelled");
                    runHelper(root, opts.format, -1, cancel_);
                }
                if (opts.format == 1) {
                    stage_ = Stage::previewing;
                    if (cancel_) throw std::runtime_error("cancelled");
                    try {
                        runHelper(root, 1, page, cancel_);
                    } catch (...) {
                        // Fewer pages than before: show the first.
                        if (page == 0 || cancel_) throw;
                        shownPage_ = 0;
                        runHelper(root, 1, 0, cancel_);
                    }
                }
                stage_ = Stage::ready;
            } catch (...) {
                stage_ = work == Work::publish ? Stage::locked : Stage::failed;
            }
        });
    }

    void tick(Sheet& sheet) {
        const auto stage = stage_.load();
        if (stage == Stage::copying || stage == Stage::rendering || stage == Stage::previewing || stage == Stage::saving) {
            if (cancel_) return;
            if (stage == Stage::copying)
                status(L"Copying saved notes \u00B7 " + std::to_wstring(done_.load()) + L" of " + std::to_wstring(options_.order.size()));
            else if (stage == Stage::rendering) {
                int n = 0;
                std::ifstream(root_ / "progress") >> n;
                status(L"Making the " + std::wstring(format_ == 1 ? L"PDF" : format_ == 2 ? L"EPUB" : L"text") + L" \u00B7 " +
                       std::to_wstring(n) + L" of " + std::to_wstring(options_.order.size()));
            }
            return;
        }
        KillTimer(sheet.panel(), tickTimer);
        if (worker_.joinable()) worker_.join();
        if (cancel_) {
            cancel_ = false;
            stage_ = Stage::idle;
            // A copy or render stopped part way leaves nothing to reuse.
            if (running_ == Work::full) dirtyCopy_ = true;
            else if (running_ == Work::render) dirtyRender_ = true;
            if (dirtyCopy_ || dirtyRender_) refresh(sheet);
            return;
        }
        if (const int shown = shownPage_.exchange(-1); shown >= 0) pageIndex_ = shown;
        switch (stage) {
        case Stage::ready:
            // A choice made meanwhile makes this render stale: skip it.
            if (dirtyCopy_ || dirtyRender_) {
                refresh(sheet);
                break;
            }
            rendered_ = true;
            display(sheet);
            if (std::exchange(saveAfter_, false)) choose(sheet);
            break;
        case Stage::failed:
            if (dirtyCopy_ || dirtyRender_) refresh(sheet);
            else fail(sheet);
            break;
        case Stage::published:
            stage_ = Stage::idle;
            rememberChoices();
            saved = target_;
            sheet.end(exportSaved);
            break;
        case Stage::locked: {
            stage_ = Stage::ready;
            ConfirmSpec spec;
            spec.title = L"Export still available";
            spec.message = L"Couldn\u2019t replace the file. Close it in other apps or free disk space, then try again. "
                           L"Cancel goes back to the export.";
            spec.buttons = {{IDCANCEL, L"Cancel", ButtonLook::secondary}, {IDRETRY, L"Try again", ButtonLook::primary}};
            spec.defaultId = IDRETRY;
            status(L"Couldn\u2019t save. The export is kept.");
            if (confirmSheet(sheet.env(), spec) == IDRETRY) start(sheet, Work::publish);
            break;
        }
        default: break;
        }
    }

    void fail(Sheet& sheet) {
        saveAfter_ = false;
        status(L"Couldn\u2019t make the preview. Check free space, or export fewer notes.");
        sheet.announce(L"Couldn\u2019t make the preview.");
    }

    void display(Sheet& sheet) {
        std::wstring message;
        try {
            if (format_ == 1) {
                page_ = readPage(root_);
                pages_ = page_.count;
                pageIndex_ = std::min(pageIndex_, std::max(0, pages_ - 1));
                ShowWindow(text_, SW_HIDE);
                ShowWindow(canvas_, SW_SHOWNA);
                InvalidateRect(canvas_, nullptr, FALSE);
                message = L"PDF preview \u00B7 Page " + std::to_wstring(pageIndex_ + 1) + L" of " + std::to_wstring(pages_);
                if (page_.warningChapter || page_.warningBlock)
                    message += L" \u00B7 Missing glyphs in chapter " + std::to_wstring(page_.warningChapter) +
                               L". Try another font or EPUB.";
                SetWindowTextW(canvas_, message.c_str());
            } else {
                ShowWindow(canvas_, SW_HIDE);
                ShowWindow(text_, SW_SHOWNA);
                int chapters = 0;
                // The page matches the light paper its text is drawn on.
                SendMessageW(text_, EM_SETBKGNDCOLOR, 0,
                             static_cast<LPARAM>(Theme::resolve(Scheme::light, ChromeStyle::classic).paper));
                message = showText(text_, root_, options_, chapter_, large.on(), narrow.on(), chapters);
                pages_ = format_ == 2 ? chapters : 1;
            }
        } catch (...) {
            fail(sheet);
            return;
        }
        const int at = format_ == 1 ? pageIndex_ : chapter_;
        EnableWindow(previous.handle(), at > 0);
        EnableWindow(next.handle(), at + 1 < pages_);
        status(message);
        sheet.invalidate(&paneArea_);
        sheet.announce(message);
    }

    void turn(Sheet& sheet, int step) {
        if (!ready()) return;
        if (format_ == 1) {
            const int page = pageIndex_ + step;
            if (page < 0 || page >= pages_) return;
            pageIndex_ = page;
            start(sheet, Work::page);
        } else if (format_ == 2) {
            const int chapter = chapter_ + step;
            if (chapter < 0 || chapter >= pages_) return;
            chapter_ = chapter;
            display(sheet);
        }
    }

    void save(Sheet& sheet) {
        if (chosen().empty()) return;
        if (ready() && !dirtyCopy_ && !dirtyRender_) {
            choose(sheet);
            return;
        }
        saveAfter_ = true;
        status(L"Finishing the export\u2026");
        if (!worker_.joinable()) {
            KillTimer(sheet.panel(), debounceTimer);
            refresh(sheet);
        }
    }

    void choose(Sheet& sheet) {
        std::array<wchar_t, 32768> file{};
        std::wstring name = textOf(title_);
        for (auto& c : name) if (wcschr(L"<>:\"/\\|?*", c) || c < 32) c = L' ';
        while (!name.empty() && (name.back() == L' ' || name.back() == L'.')) name.pop_back();
        if (name.empty() || format_ == 0) name = name.empty() ? L"Paperly" : name;
        const auto extension = std::wstring(formatExtension(format_));
        name += L"." + extension;
        std::ranges::copy(name.substr(0, file.size() - 1), file.begin());
        constexpr const wchar_t* filters[]{L"UTF-8 text\0*.txt\0", L"PDF document\0*.pdf\0", L"EPUB book\0*.epub\0"};
        OPENFILENAMEW picker{};
        picker.lStructSize = sizeof(picker);
        picker.hwndOwner = sheet.panel();
        picker.lpstrFilter = filters[format_];
        picker.lpstrDefExt = extension.c_str();
        picker.lpstrFile = file.data();
        picker.nMaxFile = static_cast<DWORD>(file.size());
        picker.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
        if (!GetSaveFileNameW(&picker)) return;
        const fs::path path = file.data();
        std::error_code ec;
        if (_wcsicmp(path.extension().c_str(), (L"." + extension).c_str()) != 0 ||
            path.filename().wstring().find(L':') != std::wstring::npos || fs::equivalent(path.parent_path(), root_, ec)) {
            ConfirmSpec spec;
            spec.title = L"Choose another name";
            spec.message = L"Use a name that ends in ." + extension + L", outside Paperly\u2019s own export folder.";
            spec.buttons = {{IDOK, L"OK", ButtonLook::primary}};
            spec.defaultId = IDOK;
            confirmSheet(sheet.env(), spec);
            return;
        }
        replace_ = fs::exists(path, ec);
        if (replace_) {
            ConfirmSpec spec;
            spec.title = L"Replace file";
            spec.message = L"Replace the existing file?\n" + path.wstring();
            spec.buttons = {{IDCANCEL, L"Cancel", ButtonLook::secondary}, {IDYES, L"Replace", ButtonLook::danger}};
            spec.defaultId = IDCANCEL;
            if (confirmSheet(sheet.env(), spec) != IDYES) return;
        }
        target_ = path;
        start(sheet, Work::publish);
    }

    void rememberChoices() {
        if (!remember.on()) return;
        const auto set = [&](const wchar_t* key, int value) {
            WritePrivateProfileStringW(L"Export", key, std::to_wstring(value).c_str(), ini_.c_str());
        };
        set(L"Format", format_);
        set(L"Questions", questions_);
        set(L"Dark", dark_);
        set(L"Ruled", ruled_);
        set(L"Hand", hand_);
        if (format_ == 1) set(L"Letter", letter_);
        if (format_ == 0) set(L"LF", lf_);
    }

    void status(const std::wstring& text) {
        if (status_) SetWindowTextW(status_, text.c_str());
    }

    void stop() {
        cancel_ = true;
        if (worker_.joinable()) worker_.join();
    }

    void discard() {
        if (root_.empty()) return;
        std::error_code ec;
        fs::remove_all(root_, ec);
        root_.clear();
    }

    Sheet* sheet_{};
    fs::path profile_, ini_, root_, target_;
    Selection list_;
    std::vector<std::size_t> order_;
    std::vector<bool> included_;
    int scope_{}, format_{}, questions_{}, dark_{}, ruled_{}, hand_{}, letter_{}, lf_{};
    bool applying_{}, titleEdited_{};
    HWND what_{}, chaptersLabel_{}, chapterCount_{}, formatLabel_{}, titleLabel_{}, authorLabel_{}, title_{}, author_{};
    HWND paperLabel_{}, questionLabel_{}, handLabel_{}, ruledLabel_{}, darkLabel_{}, policy_{};
    HWND status_{}, canvas_{}, text_{};
    HIMAGELIST rows_{};
    HBRUSH pane_{};
    Canvas rowCanvas_;
    RECT paneArea_{}, pageArea_{}, listArea_{};
    std::vector<RECT> tracks_;
    int column_{}, detachedCount_{};
    // Rendering state. The worker writes stage_, done_ and shownPage_; everything else is the UI thread's.
    std::thread worker_;
    std::atomic_bool cancel_{};
    std::atomic<Stage> stage_{Stage::idle};
    std::atomic_int done_{};
    std::atomic_int shownPage_{-1};
    Options options_;
    std::string jobId_;
    PagePixels page_;
    int pageIndex_{}, pages_{}, chapter_{};
    bool dirtyCopy_{}, dirtyRender_{}, rendered_{}, replace_{}, saveAfter_{};
    bool dragging_{}, started_{};
    Work running_{Work::page};
    int dragRow_{-1}, dropRow_{-1};
};

}

std::optional<fs::path> exportSheet(const SheetEnv& env, const fs::path& profile, const Note& note) {
    auto selection = list(profile, note.notebook, note.id);
    if (selection.entries.empty()) {
        ConfirmSpec spec;
        spec.title = L"Nothing to export yet";
        spec.message = L"Write a note before exporting this notebook.";
        spec.buttons = {{IDOK, L"OK", ButtonLook::primary}};
        spec.defaultId = IDOK;
        confirmSheet(env, spec);
        return std::nullopt;
    }
    ExportContent content(profile, std::move(selection));
    Sheet sheet(env, content, L"Export");
    sheet.subtitle(L"Exports the saved text. Your library stays as it is.");
    sheet.fill(1140, 700);
    sheet.buttons({{IDCANCEL, L"Cancel", ButtonLook::secondary}, {IDOK, content.saveLabel(), ButtonLook::primary}}, IDOK);
    if (sheet.run() != exportSaved) return std::nullopt;
    return content.saved;
}
}
