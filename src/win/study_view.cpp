#include "study_view.h"
#include "schedule.h"
#include "text.h"
#include "uia.h"

#include <commctrl.h>
#include <oleacc.h>
#include <windowsx.h>

#include <algorithm>
#include <ctime>
#include <stdexcept>

namespace paperly {
namespace {
constexpr wchar_t frameClass[] = L"Paperly.Study";
constexpr const wchar_t* tabNames[]{L"Outline", L"Ribbons", L"Questions"};

std::wstring wide(const std::u16string& s) { return {s.begin(), s.end()}; }

std::wstring excerpt(const EditorDocument& doc, int at, int limit) {
    const auto block = doc.blockAt(at);
    const int start = doc.start(block);
    const int end = doc.start(block + 1) - (block + 1 < doc.blocks().size() ? 1 : 0);
    auto text = wide(doc.text().substr(static_cast<std::size_t>(start), static_cast<std::size_t>(std::min(end - start, limit))));
    std::ranges::replace(text, L'\t', L' ');
    return text;
}

std::wstring dueText(const ReviewState& state) {
    if (!state.reviews) return L"Not reviewed yet";
    const auto now = std::time(nullptr);
    if (state.due <= utcText(now)) return L"Due now";
    if (state.due <= dayStart(1, now)) return L"Due tomorrow";
    return L"Due " + friendlyDate(state.due);
}
}

StudyView::~StudyView() {
    for (const auto brush : {surface_, cardBrush_, amberBrush_}) if (brush) DeleteObject(brush);
}

COLORREF StudyView::amber() const {
    const auto& t = *theme_;
    return t.contrast() ? t[Token::surface] : mix(t[Token::surface], t[Token::ribbon], t.dark() ? 44 : 34);
}

HWND StudyView::revealButton() const { return reveal_.handle(); }

void StudyView::create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host) {
    if (window_) return;
    theme_ = &theme;
    fonts_ = &fonts;
    host_ = std::move(host);
    const auto instance = GetModuleHandleW(nullptr);
    static bool registered{};
    if (!registered) {
        WNDCLASSEXW kind{};
        kind.cbSize = sizeof(kind);
        kind.lpfnWndProc = proc;
        kind.hInstance = instance;
        kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        kind.lpszClassName = frameClass;
        RegisterClassExW(&kind);
        registered = true;
    }
    fonts_->create(GetDpiForWindow(parent));
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, frameClass, L"Study", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0,
                              parent, nullptr, instance, nullptr);
    if (!window_) throw std::runtime_error("Could not create the Study panel");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Study", ROLE_SYSTEM_PANE, 0);
    close_.create(window_, panelClose, ButtonLook::icon, L"Close study panel", Icon::close);
    for (int i = 0; i < 3; ++i)
        tabs_[static_cast<std::size_t>(i)].create(window_, studyTabBase + static_cast<UINT>(i), ButtonLook::segment, tabNames[i], {}, tabNames[i]);
    back_.create(window_, studyBack, ButtonLook::icon, L"Previous question", Icon::chevronLeft);
    reveal_.create(window_, studyReveal, ButtonLook::primary, L"Reveal answer", {}, L"Reveal answer", L"Space");
    forward_.create(window_, studyForward, ButtonLook::icon, L"Next question", Icon::chevronRight);
    reattach_.create(window_, reattach, ButtonLook::secondary, L"Reattach to caret", {}, L"Reattach to caret");
    detach_.create(window_, removeMark, ButtonLook::quiet, L"Remove the mark that needs placement", {}, L"Remove");
    list_ = CreateWindowExW(0, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT |
                            LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, 0, 0, 0, 0, window_,
                            reinterpret_cast<HMENU>(static_cast<UINT_PTR>(marksList)), instance, nullptr);
    if (!list_) throw std::runtime_error("Could not create the Study list");
    SetWindowSubclass(list_, listProc, 1, reinterpret_cast<DWORD_PTR>(this));
    start_.create(window_, revisionMode, ButtonLook::primary, L"Revise this note", {}, L"Revise this note");
    remove_.create(window_, studyRemove, ButtonLook::quiet, L"Remove the selected mark", {}, L"Remove");
    restyle();
}

void StudyView::restyle() {
    if (!window_) return;
    fonts_->create(GetDpiForWindow(GetParent(window_)));
    for (const auto brush : {surface_, cardBrush_, amberBrush_}) if (brush) DeleteObject(brush);
    surface_ = CreateSolidBrush((*theme_)[Token::surface]);
    cardBrush_ = CreateSolidBrush(theme_->card);
    amberBrush_ = CreateSolidBrush(amber());
    SendMessageW(list_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->body), FALSE);
    SendMessageW(list_, LB_SETITEMHEIGHT, 0, d(48));
    themeScrollbars(list_, *theme_);
    layout();
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
}

void StudyView::place(int x, int y, int width, int height, bool docked) {
    if (!window_) return;
    docked_ = docked;
    SetWindowPos(window_, HWND_TOP, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    layout();
}

void StudyView::hide() {
    if (!window_ || !shownStyle(window_)) return;
    ShowWindow(window_, SW_HIDE);
    canvas_.release();
    rowCanvas_.release();
}

int StudyView::selected() const { return static_cast<int>(SendMessageW(list_, LB_GETCURSEL, 0, 0)); }

bool StudyView::hasFocus() const {
    const auto focus = GetFocus();
    return window_ && focus && IsChild(window_, focus);
}

// The mark the placement card is about: the selected one when it is detached, else the first.
const StudyView::Row* StudyView::placement() const {
    if (revising_ || tab_ == StudyTab::outline) return nullptr;
    const auto at = static_cast<std::size_t>(selected());
    if (at < rows_.size() && rows_[at].detached) return &rows_[at];
    const auto found = std::ranges::find(rows_, true, &Row::detached);
    return found == rows_.end() ? nullptr : &*found;
}

void StudyView::open(StudyTab tab, const EditorDocument& doc) {
    if (tab != tab_) {
        SendMessageW(list_, LB_RESETCONTENT, 0, 0);
        tab_ = tab;
        rows_.clear();
    }
    refresh(doc);
    fill();
}

void StudyView::refresh(const EditorDocument& doc) {
    if (!window_ || revising_) return;
    std::array<int, 3> counts{};
    std::vector<Row> rows;
    for (std::size_t i = 0; i < doc.styles().size(); ++i) {
        const auto role = doc.styles()[i].role;
        if (role < Role::title || role > Role::heading3) continue;
        ++counts[0];
        if (tab_ != StudyTab::outline) continue;
        const int level = static_cast<int>(role);
        const auto text = excerpt(doc, doc.start(i), 128);
        rows.push_back({doc.start(i), false, false, level, text.empty() ? L"Empty heading" : text, L"Heading " + std::to_wstring(level)});
    }
    int index = -1;
    for (const auto& a : doc.annotations()) {
        ++index;
        ++counts[a.question ? 2 : 1];
        if (tab_ != (a.question ? StudyTab::questions : StudyTab::ribbons)) continue;
        Row row{index, a.question, a.at < 0, 0, fromUtf8(a.label), {}};
        if (row.text.empty()) row.text = a.at < 0 ? wide(a.context) : excerpt(doc, a.at, 80);
        if (row.text.empty()) row.text = L"Ribbon";
        // The answer itself is never shown here: only when it comes back.
        row.detail = row.detached ? L"Needs placement" : a.question ? dueText(a.review) : a.label.empty() ? L"" : excerpt(doc, a.at, 80);
        rows.push_back(std::move(row));
    }
    // Typing refreshes an open panel: rows that read the same only take their new positions.
    const bool same = counts == counts_ && std::ranges::equal(rows, rows_, [](const Row& a, const Row& b) {
        return a.question == b.question && a.detached == b.detached && a.level == b.level && a.text == b.text && a.detail == b.detail;
    }) && SendMessageW(list_, LB_GETCOUNT, 0, 0) == static_cast<LRESULT>(rows.size());
    rows_ = std::move(rows);
    counts_ = counts;
    if (!same) fill();
}

void StudyView::fill() {
    const int old = selected();
    const auto top = SendMessageW(list_, LB_GETTOPINDEX, 0, 0);
    filling_ = true;
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    if (revising_) {
        for (const auto& row : card_.rows) {
            const auto text = row.prompt + (row.revealed ? L", revealed" : L", covered");
            SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        }
        SendMessageW(list_, LB_SETCURSEL, card_.current, 0);
    } else {
        for (const auto& row : rows_) {
            const auto text = row.text + (row.detail.empty() ? L"" : L", " + row.detail);
            SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        }
        if (!rows_.empty()) SendMessageW(list_, LB_SETCURSEL, std::clamp(old, 0, static_cast<int>(rows_.size()) - 1), 0);
    }
    if (!revising_) SendMessageW(list_, LB_SETTOPINDEX, top, 0);
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    filling_ = false;
    nameControl(list_, revising_ ? L"Questions in this revision" : tab_ == StudyTab::outline ? L"Headings" :
                tab_ == StudyTab::ribbons ? L"Ribbons" : L"Questions");
    for (std::size_t i = 0; i < 3; ++i) {
        const auto label = std::wstring(tabNames[i]) + (counts_[i] ? L" " + std::to_wstring(counts_[i]) : L"");
        tabs_[i].label(label);
        SetWindowTextW(tabs_[i].handle(), label.c_str());
        tabs_[i].on(static_cast<std::size_t>(tab_) == i);
    }
    layout();
    InvalidateRect(list_, nullptr, TRUE);
}

void StudyView::select(int annotation, const EditorDocument& doc) {
    if (annotation < 0 || static_cast<std::size_t>(annotation) >= doc.annotations().size()) return;
    open(doc.annotations()[static_cast<std::size_t>(annotation)].question ? StudyTab::questions : StudyTab::ribbons, doc);
    const auto found = std::ranges::find(rows_, annotation, &Row::value);
    if (found != rows_.end()) SendMessageW(list_, LB_SETCURSEL, found - rows_.begin(), 0);
    layout();
}

void StudyView::revise(const RevisionCard& card) {
    revising_ = true;
    const bool same = SendMessageW(list_, LB_GETCOUNT, 0, 0) == static_cast<LRESULT>(card.rows.size()) &&
        card_.rows.size() == card.rows.size() && std::ranges::equal(card_.rows, card.rows, {}, &RevisionCard::Row::revealed,
                                                                    &RevisionCard::Row::revealed);
    card_ = card;
    const bool last = card_.current + 1 == card_.rows.size();
    reveal_.label(!card_.shown ? L"Reveal answer" : last ? L"Finish" : L"Next question");
    const auto name = !card_.shown ? L"Reveal answer to: " + card_.rows[card_.current].prompt :
                      last ? std::wstring(L"Finish revision") : std::wstring(L"Next question");
    SetWindowTextW(reveal_.handle(), name.c_str());
    if (same) {
        filling_ = true;
        SendMessageW(list_, LB_SETCURSEL, card_.current, 0);
        filling_ = false;
        layout();
        InvalidateRect(list_, nullptr, FALSE);
    } else fill();
}

void StudyView::endRevision(const EditorDocument& doc) {
    if (!revising_) return;
    revising_ = docked_ = false;
    card_ = {};
    SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    refresh(doc);
}

int StudyView::measure(const std::wstring& text, HFONT font, int width, int limit) const {
    RECT area{0, 0, width, 0};
    const auto dc = GetDC(window_);
    const auto old = SelectObject(dc, font);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
    SelectObject(dc, old);
    ReleaseDC(window_, dc);
    return std::min<int>(area.bottom, limit);
}

void StudyView::layout() {
    if (!window_) return;
    RECT client{};
    GetClientRect(window_, &client);
    const int pad = d(16), width = client.right - 2 * pad;
    if (width <= 0) return;
    const auto put = [&](const ChromeButton& b, bool show, int x, int y, int w, int h) {
        if (show) SetWindowPos(b.handle(), nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        else ShowWindow(b.handle(), SW_HIDE);
    };
    put(close_, true, client.right - pad - d(26), d(10), d(30), d(30));
    int y = d(50);
    const bool list = !docked_;
    const int each = (width - d(6)) / 3;
    for (int i = 0; i < 3; ++i)
        put(tabs_[static_cast<std::size_t>(i)], !revising_, pad + d(3) + i * each, y + d(3), each, d(30));
    question_ = amber_ = {};
    if (revising_) {
        const int limit = docked_ ? d(60) : d(130);
        const int text = measure(card_.rows[card_.current].prompt, fonts_->title, width - 2 * d(14), limit);
        question_ = {pad, y, pad + width, y + d(48) + text + d(12) + d(34) + d(14)};
        const int row = question_.bottom - d(14) - d(34);
        put(back_, true, pad + d(14), row + d(2), d(30), d(30));
        put(reveal_, true, pad + d(50), row, width - 2 * d(50), d(34));
        put(forward_, true, pad + width - d(44), row + d(2), d(30), d(30));
        y = question_.bottom + d(12);
    } else {
        for (const auto* b : {&back_, &reveal_, &forward_}) put(*b, false, 0, 0, 0, 0);
        y += d(48);
    }
    if (const auto* lost = placement()) {
        const int text = measure(L"\u201C" + lost->text + L"\u201D \u2014 its paragraph was deleted.", fonts_->body, width - 2 * d(12), d(76));
        amber_ = {pad, y, pad + width, y + d(32) + text + d(10) + d(32) + d(12)};
        const int row = amber_.bottom - d(12) - d(32), w = reattach_.preferredWidth(*fonts_);
        put(reattach_, true, pad + d(12), row, w, d(32));
        put(detach_, true, pad + d(18) + w, row, d(76), d(32));
        y = amber_.bottom + d(10);
    } else {
        put(reattach_, false, 0, 0, 0, 0);
        put(detach_, false, 0, 0, 0, 0);
    }
    const bool footer = !revising_ && tab_ != StudyTab::outline && !rows_.empty();
    const int bottom = client.bottom - (footer ? d(56) : d(10));
    const bool any = revising_ || !rows_.empty();
    empty_ = any ? RECT{} : RECT{pad, y + d(4), pad + width, bottom};
    if (list && any && bottom - y > d(24))
        SetWindowPos(list_, nullptr, d(8), y, client.right - d(16), bottom - y, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    else if (any) ShowWindow(list_, SW_HIDE);
    else SetWindowPos(list_, nullptr, pad, client.bottom - d(4), d(2), d(2), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    const bool questions = tab_ == StudyTab::questions;
    put(start_, footer && questions, pad, client.bottom - d(46), width - d(86), d(34));
    put(remove_, footer, client.right - pad - d(78), client.bottom - d(46), d(78), d(34));
    InvalidateRect(window_, nullptr, FALSE);
}

void StudyView::paint(Canvas& c) {
    const auto& t = *theme_;
    const auto& f = *fonts_;
    RECT client{};
    GetClientRect(window_, &client);
    const int pad = d(16);
    const COLORREF line = t.contrast() ? t[Token::ink] : t[Token::rule];
    if (docked_) c.fillRound({0, 0, client.right, 1}, 0.f, line);
    else c.fillRound({0, 0, 1, client.bottom}, 0.f, line);
    c.text(L"Study", {pad, d(10), client.right - d(60), d(40)}, f.heading, t[Token::ink], DT_SINGLELINE | DT_VCENTER);
    if (!revising_) c.fillRound({pad, d(50), client.right - pad, d(86)}, static_cast<float>(d(8)), segmentTrack(t));
    if (question_.bottom) {
        const float r = static_cast<float>(d(10));
        c.fillRound(question_, r, t.card);
        c.strokeRound(question_, r, t.cardRing, 1.f);
        const RECT in{question_.left + d(14), question_.top + d(12), question_.right - d(14), question_.bottom};
        const auto total = card_.rows.size();
        const auto done = static_cast<std::size_t>(std::ranges::count(card_.rows, true, &RevisionCard::Row::revealed));
        c.text(L"QUESTION " + std::to_wstring(card_.current + 1) + L" OF " + std::to_wstring(total),
               {in.left, in.top, in.right, in.top + d(16)}, f.caps, t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER);
        c.text(std::to_wstring(done) + L" revealed", {in.left, in.top, in.right, in.top + d(16)}, f.meta, t[Token::inkSecondary],
               DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
        const RECT track{in.left, in.top + d(22), in.right, in.top + d(26)};
        c.fillRound(track, static_cast<float>(d(2)), segmentTrack(t));
        if (done) c.fillRound({track.left, track.top, track.left + MulDiv(track.right - track.left, static_cast<int>(done), static_cast<int>(total)),
                               track.bottom}, static_cast<float>(d(2)), t[Token::accent]);
        c.text(card_.rows[card_.current].prompt, {in.left, question_.top + d(48), in.right, question_.bottom - d(60)}, f.title,
               t[Token::ink], DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_END_ELLIPSIS);
    }
    if (const auto* lost = placement(); lost && amber_.bottom) {
        const float r = static_cast<float>(d(10));
        c.fillRound(amber_, r, amber());
        c.strokeRound(amber_, r, t.contrast() ? t[Token::ink] : mix(amber(), t[Token::ribbon], 90), 1.f);
        const auto count = std::ranges::count(rows_, true, &Row::detached);
        c.text(L"NEEDS PLACEMENT \u00B7 " + std::to_wstring(count), {amber_.left + d(12), amber_.top + d(10), amber_.right - d(12), amber_.top + d(26)},
               f.caps, t[Token::ink], DT_SINGLELINE | DT_VCENTER);
        c.text(L"\u201C" + lost->text + L"\u201D \u2014 its paragraph was deleted.",
               {amber_.left + d(12), amber_.top + d(32), amber_.right - d(12), amber_.bottom - d(52)}, f.body, t[Token::ink],
               DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_END_ELLIPSIS);
    }
    if (empty_.bottom)
        c.text(tab_ == StudyTab::outline ? L"No headings yet. Type # and a space to start one." :
               tab_ == StudyTab::ribbons ? L"No ribbons yet. Press Ctrl+Shift+B to mark a place." :
               L"No questions yet. Press Ctrl+Shift+Q to ask one about the current paragraph.",
               empty_, f.body, t[Token::inkSecondary], DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
}

void StudyView::drawRow(const DRAWITEMSTRUCT& item) {
    const auto& t = *theme_;
    const auto& f = *fonts_;
    const auto i = static_cast<std::size_t>(item.itemID);
    const RECT all{0, 0, item.rcItem.right - item.rcItem.left, item.rcItem.bottom - item.rcItem.top};
    if (item.itemID == static_cast<UINT>(-1) || !rowCanvas_.begin({all.right, all.bottom}, t[Token::surface])) return;
    auto& c = rowCanvas_;
    const bool on = (item.itemState & ODS_SELECTED) != 0;
    const RECT row{d(4), d(1), all.right - d(4), all.bottom - d(1)};
    const float r = static_cast<float>(d(8));
    if (on) c.fillRound(row, r, t.selected);
    const auto ink = on ? t.selectedInk : t[Token::ink];
    const auto secondary = on && t.contrast() ? t.selectedInk : t[Token::inkSecondary];
    const RECT mark{d(12), (all.bottom - d(20)) / 2, d(32), (all.bottom + d(20)) / 2};
    if (revising_ && i < card_.rows.size()) {
        const auto& entry = card_.rows[i];
        if (entry.revealed) c.icon(Icon::check, mark.left + d(2), mark.top + d(2), d(16), on && t.contrast() ? ink : t[Token::success]);
        else c.text(std::to_wstring(i + 1), mark, f.meta, secondary, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        c.text(entry.prompt, {d(40), 0, all.right - d(12), all.bottom}, on ? f.strong : f.body, ink,
               DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    } else if (!revising_ && i < rows_.size()) {
        const auto& entry = rows_[i];
        int left = d(40);
        if (tab_ == StudyTab::outline) left = d(14) + (entry.level - 1) * d(14);
        else c.icon(entry.question ? Icon::question : Icon::ribbon, mark.left + d(2), mark.top + d(2), d(16),
                    on && t.contrast() ? ink : entry.question ? secondary : t[Token::ribbon]);
        const bool two = !entry.detail.empty() && tab_ != StudyTab::outline;
        c.text(entry.text, {left, two ? d(6) : 0, all.right - d(12), two ? d(26) : all.bottom},
               on || (tab_ == StudyTab::outline && entry.level == 1) ? f.strong : f.body, ink,
               DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (two) c.text(entry.detail, {left, d(26), all.right - d(12), d(43)}, f.meta, secondary,
                        DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT))
        c.focusRing(row, r, t.contrast() ? t[Token::ink] : t[Token::accent], fonts_->dpi);
    c.end(item.hDC, {item.rcItem.left, item.rcItem.top});
}

bool StudyView::keyboard(const MSG& message) {
    if (!hasFocus() || message.message != WM_KEYDOWN || revising_) return false;
    const auto focus = GetFocus();
    for (int i = 0; i < 3; ++i) {
        if (focus != tabs_[static_cast<std::size_t>(i)].handle()) continue;
        const int step = message.wParam == VK_RIGHT ? 1 : message.wParam == VK_LEFT ? 2 : 0;
        if (!step) return false;
        const int next = (i + step) % 3;
        SetFocus(tabs_[static_cast<std::size_t>(next)].handle());
        host_.command(studyTabBase + static_cast<UINT>(next));
        return true;
    }
    if (focus != list_) return false;
    const auto at = static_cast<std::size_t>(selected());
    const bool outlineTab = tab_ == StudyTab::outline;
    if (at >= rows_.size()) return message.wParam == VK_RETURN;
    const int value = rows_[at].value;
    switch (message.wParam) {
    case VK_RETURN: host_.mark(gotoMark, value, outlineTab); return true;
    case VK_DELETE: if (!outlineTab) host_.mark(removeMark, value, false); return true;
    case VK_F2: if (!outlineTab) host_.mark(renameMark, value, false); return true;
    default: return false;
    }
}

LRESULT StudyView::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    const auto& t = *theme_;
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT area{};
        const auto dc = BeginPaint(window_, &area);
        canvas_.paint(window_, dc, t[Token::surface], [this](Canvas& c) { paint(c); });
        EndPaint(window_, &area);
        return 0;
    }
    case WM_CTLCOLORLISTBOX: return reinterpret_cast<LRESULT>(surface_);
    case WM_CTLCOLORBTN: {
        const auto control = reinterpret_cast<HWND>(lParam);
        if (control == reattach_.handle() || control == detach_.handle()) return reinterpret_cast<LRESULT>(amberBrush_);
        if (control == back_.handle() || control == reveal_.handle() || control == forward_.handle())
            return reinterpret_cast<LRESULT>(cardBrush_);
        return reinterpret_cast<LRESULT>(surface_);
    }
    case WM_MEASUREITEM: reinterpret_cast<MEASUREITEMSTRUCT*>(lParam)->itemHeight = static_cast<UINT>(d(48)); return TRUE;
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (item.hwndItem == list_) {
            drawRow(item);
            return TRUE;
        }
        for (auto& b : tabs_) if (b.draw(item, t, *fonts_)) return TRUE;
        for (auto* b : {&close_, &back_, &reveal_, &forward_, &reattach_, &detach_, &start_, &remove_}) if (b->draw(item, t, *fonts_)) return TRUE;
        return TRUE;
    }
    case WM_COMMAND: {
        const UINT id = LOWORD(wParam), code = HIWORD(wParam);
        const auto at = static_cast<std::size_t>(selected());
        if (id == marksList) {
            if (code == LBN_SELCHANGE && !filling_) {
                if (revising_) host_.pick(selected());
                else {
                    layout();
                    InvalidateRect(list_, nullptr, FALSE);
                }
            } else if (code == LBN_DBLCLK && !revising_ && at < rows_.size())
                host_.mark(gotoMark, rows_[at].value, tab_ == StudyTab::outline);
            return 0;
        }
        if (code != BN_CLICKED) return 0;
        if (id == reattach || id == removeMark) {
            if (const auto* lost = placement()) host_.mark(id, lost->value, false);
        } else if (id == studyRemove) {
            if (at < rows_.size()) host_.mark(removeMark, rows_[at].value, false);
        } else host_.command(id);
        return 0;
    }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK StudyView::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<StudyView*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    try {
        return self->handle(message, wParam, lParam);
    } catch (...) {
        return 0;
    }
}

LRESULT CALLBACK StudyView::listProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    auto& self = *reinterpret_cast<StudyView*>(data);
    if (message == WM_LBUTTONUP && !self.revising_) {
        // One click goes there, as a link does; arrows only move the selection.
        const auto result = DefSubclassProc(window, message, wParam, lParam);
        const auto hit = SendMessageW(window, LB_ITEMFROMPOINT, 0, lParam);
        const auto at = static_cast<std::size_t>(LOWORD(hit));
        try {
            if (!HIWORD(hit) && at < self.rows_.size() && !self.rows_[at].detached)
                self.host_.mark(gotoMark, self.rows_[at].value, self.tab_ == StudyTab::outline);
        } catch (...) {}
        return result;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, listProc, 1);
    return DefSubclassProc(window, message, wParam, lParam);
}
}
