#include "review_view.h"
#include "surface.h"
#include "text.h"
#include "uia.h"

#include <commctrl.h>
#include <oleacc.h>

#include <algorithm>
#include <ctime>
#include <stdexcept>

namespace paperly {
namespace {
constexpr wchar_t frameClass[] = L"Paperly.Review";
constexpr const wchar_t* gradeNames[]{L"Again", L"Hard", L"Good", L"Easy"};

std::wstring inDays(int days) {
    return days <= 1 ? std::wstring(L"tomorrow") : L"in " + std::to_wstring(days) + L" days";
}

HFONT face(const wchar_t* name, int pixels, int weight) {
    return CreateFontW(-pixels, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, name);
}
}

ReviewView::~ReviewView() {
    for (const auto font : {large_, writing_}) if (font) DeleteObject(font);
    for (const auto brush : {surface_, cardBrush_}) if (brush) DeleteObject(brush);
}

void ReviewView::create(HWND parent, const Theme& theme, ChromeFonts& fonts, Host host) {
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
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, frameClass, L"Review", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0,
                              parent, nullptr, instance, nullptr);
    if (!window_) throw std::runtime_error("Could not create Review");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Review", ROLE_SYSTEM_PANE, 0);
    const auto child = [&](const wchar_t* kind, DWORD style, int id) {
        const auto made = CreateWindowExW(0, kind, L"", WS_CHILD | style, 0, 0, 0, 0, window_,
                                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        if (!made) throw std::runtime_error("Could not create Review");
        return made;
    };
    // Tab order follows creation order.
    question_ = child(L"STATIC", SS_NOPREFIX | SS_EDITCONTROL, reviewQuestionId);
    detail_ = child(L"STATIC", SS_NOPREFIX | SS_EDITCONTROL, reviewDetailId);
    reveal_.create(window_, reviewRevealId, ButtonLook::primary, L"Reveal answer", {}, L"Reveal answer", L"Space");
    answer_ = child(L"EDIT", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, reviewAnswerId);
    SendMessageW(answer_, EM_SETLIMITTEXT, editorLimit, 0);
    nameControl(answer_, L"Answer");
    SetWindowSubclass(answer_, answerProc, 1, reinterpret_cast<DWORD_PTR>(this));
    for (int i = 0; i < 4; ++i)
        grades_[static_cast<std::size_t>(i)].create(window_, static_cast<UINT>(reviewGradeBase + i),
                                                    i == 2 ? ButtonLook::suggested : ButtonLook::card, gradeNames[i], {}, gradeNames[i]);
    continue_.create(window_, reviewContinueId, ButtonLook::primary, L"Continue", {}, L"Continue");
    edit_.create(window_, reviewEditId, ButtonLook::quiet, L"Edit question", {}, L"Edit");
    open_.create(window_, reviewOpenId, ButtonLook::quiet, L"Open note", {}, L"Open note");
    end_.create(window_, reviewEndId, ButtonLook::secondary, L"End review, Escape", {}, L"End  Esc");
    restyle();
}

void ReviewView::restyle() {
    if (!window_) return;
    fonts_->create(GetDpiForWindow(GetParent(window_)));
    if (largeDpi_ != fonts_->dpi) {
        if (large_) DeleteObject(large_);
        LOGFONTW base{};
        GetObjectW(fonts_->strong, sizeof(base), &base);
        large_ = face(base.lfFaceName, d(21), FW_SEMIBOLD);
        largeDpi_ = fonts_->dpi;
    }
    for (const auto brush : {surface_, cardBrush_}) if (brush) DeleteObject(brush);
    surface_ = CreateSolidBrush((*theme_)[Token::surface]);
    paper_ = theme_->paper;
    cardBrush_ = CreateSolidBrush(paper_);
    SendMessageW(question_, WM_SETFONT, reinterpret_cast<WPARAM>(large_), FALSE);
    SendMessageW(detail_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_->body), FALSE);
    themeScrollbars(answer_, *theme_);
    layout();
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
}

void ReviewView::show(bool shown) {
    if (!window_) return;
    if (shown) {
        SetWindowPos(window_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW | SWP_NOACTIVATE);
        return;
    }
    clearAnswer();
    queue_.clear();
    graded_.clear();
    stage_ = Stage::finished;
    if (hasFocus()) SetFocus(GetParent(window_));
    ShowWindow(window_, SW_HIDE);
    canvas_.release();
}

void ReviewView::place(int x, int y, int width, int height) {
    if (!window_) return;
    SetWindowPos(window_, HWND_TOP, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    layout();
}

bool ReviewView::hasFocus() const {
    const auto focus = GetFocus();
    return window_ && focus && (focus == window_ || IsChild(window_, focus));
}

void ReviewView::focus() {
    if (!window_) return;
    SetFocus(stage_ == Stage::question ? reveal_.handle() : stage_ == Stage::answer ? answer_ :
             shownStyle(continue_.handle()) ? continue_.handle() : end_.handle());
}

void ReviewView::clearAnswer() {
    SetWindowTextW(answer_, L"");
    ShowWindow(answer_, SW_HIDE);
}

void ReviewView::start() {
    graded_.clear();
    done_ = 0;
    load();
}

void ReviewView::load() {
    clearAnswer();
    // Grades given a moment ago may still be on their way to disk: leave those questions out.
    auto list = host_.due(static_cast<unsigned>(reviewRound + graded_.size()));
    const auto now = utcText(std::time(nullptr));
    const auto dropped = std::erase_if(list.questions, [&](const DueQuestion& q) {
        const auto old = graded_.find(q.review.key);
        return old != graded_.end() && old->second.second.reviews > q.review.reviews && old->second.second.due > now;
    });
    if (list.questions.size() > reviewRound) list.questions.resize(reviewRound);
    queue_ = std::move(list.questions);
    at_ = 0;
    due_ = done_ + std::max(0, list.due - static_cast<int>(dropped));
    tomorrow_ = list.tomorrow;
    next_ = list.next;
    ask();
}

void ReviewView::ask() {
    const bool focused = hasFocus();
    clearAnswer();
    if (at_ >= queue_.size()) return finish();
    stage_ = Stage::question;
    const auto prompt = fromUtf8(queue_[at_].prompt);
    SetWindowTextW(question_, prompt.c_str());
    SetWindowTextW(reveal_.handle(), (L"Reveal answer to: " + prompt).c_str());
    layout();
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    if (focused) SetFocus(reveal_.handle());
    host_.trace("ReviewQuestion");
}

void ReviewView::finish() {
    const bool focused = hasFocus();
    stage_ = Stage::finished;
    const int left = std::max(0, due_ - done_);
    std::wstring headline, detail;
    if (left && done_) {
        headline = L"Round finished";
        detail = std::to_wstring(done_) + L" reviewed, " + std::to_wstring(left) + L" still due today.";
    } else {
        headline = done_ ? L"All done for today" : L"Nothing is due";
        const auto date = [](const std::string& utc) {
            return utc <= dayStart(1, std::time(nullptr)) ? std::wstring(L"tomorrow") : L"on " + friendlyDate(utc);
        };
        auto next = next_;
        for (const auto& [key, entry] : graded_) if (next.empty() || entry.second.due < next) next = entry.second.due;
        detail = done_ ? std::to_wstring(done_) + (done_ == 1 ? L" question reviewed. " : L" questions reviewed. ") : L"";
        detail += next.empty() ? L"Add a question to a paragraph with Ctrl+Shift+Q and it appears here." :
                  L"The next question comes back " + date(next) + L".";
    }
    SetWindowTextW(question_, headline.c_str());
    SetWindowTextW(detail_, detail.c_str());
    layout();
    ShowWindow(continue_.handle(), left && done_ ? SW_SHOWNA : SW_HIDE);
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    if (focused) focus();
    announce(window_, (headline + L". " + detail).c_str());
    host_.trace("ReviewFinished");
}

void ReviewView::reveal() {
    if (stage_ != Stage::question) return;
    const auto& q = queue_[at_];
    const auto answer = host_.answer(q.note, q.review.key);
    if (!answer.found) {
        // The note changed or went to Trash after the round began.
        announce(window_, L"That question is no longer in its note.");
        queue_.erase(queue_.begin() + static_cast<std::ptrdiff_t>(at_));
        due_ = std::max(done_, due_ - 1);
        return ask();
    }
    Surface look;
    look.resolve(answer.look, *theme_);
    if (writing_) DeleteObject(writing_);
    const auto kind = look.substituted ? Face::reading : answer.look.face;
    const int size = answer.code || kind == Face::mono ? 15 : kind == Face::reading ? 17 : 20;
    writing_ = face(answer.code ? L"Consolas" : look.body.c_str(), d(size), FW_NORMAL);
    ink_ = look.ink;
    rule_ = look.rule;
    ruled_ = answer.look.ruled && !answer.code && !theme_->contrast();
    SendMessageW(answer_, WM_SETFONT, reinterpret_cast<WPARAM>(writing_), FALSE);
    const auto dc = GetDC(answer_);
    const auto old = SelectObject(dc, writing_);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, old);
    ReleaseDC(answer_, dc);
    line_ = std::max<int>(1, metrics.tmHeight);
    stage_ = Stage::answer;
    for (int i = 0; i < 4; ++i) {
        const auto when = inDays(gradeDays(q.review, static_cast<Grade>(i)));
        const auto key = std::to_wstring(i + 1);
        auto& button = grades_[static_cast<std::size_t>(i)];
        button.hint(when + L" \u00B7 key " + key);
        SetWindowTextW(button.handle(), (std::wstring(gradeNames[i]) + L", " + when + L", key " + key).c_str());
    }
    auto text = windowsLines(std::wstring(answer.text.begin(), answer.text.end()));
    SetWindowTextW(answer_, text.empty() ? L"(The paragraph is empty.)" : text.c_str());
    layout();
    SetFocus(answer_);
    SendMessageW(answer_, EM_SETSEL, 0, 0);
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    host_.trace("ReviewAnswerShown");
}

void ReviewView::grade(Grade value) {
    if (stage_ != Stage::answer) return;
    const auto q = queue_[at_];
    const auto now = std::time(nullptr);
    const auto state = graded(q.review, value, now);
    graded_.insert_or_assign(q.review.key, std::pair{q, state});
    if (state.due <= dayStart(1, now)) ++tomorrow_;
    ++done_;
    ++at_;
    // The answer leaves the screen before anything else happens.
    ask();
    host_.grade(q, state);
    host_.trace("ReviewGraded");
}

void ReviewView::failed(std::int64_t key) {
    const auto found = graded_.find(key);
    if (found == graded_.end()) return;
    if (found->second.second.due <= dayStart(1, std::time(nullptr))) tomorrow_ = std::max(0, tomorrow_ - 1);
    queue_.push_back(found->second.first);
    graded_.erase(found);
    done_ = std::max(0, done_ - 1);
    if (stage_ == Stage::finished) ask();
    else InvalidateRect(window_, nullptr, FALSE);
}

void ReviewView::edit() {
    if (stage_ == Stage::finished) return;
    const auto wording = host_.reword(queue_[at_]);
    if (!wording || at_ >= queue_.size()) return;
    queue_[at_].prompt = *wording;
    const auto prompt = fromUtf8(*wording);
    SetWindowTextW(question_, prompt.c_str());
    SetWindowTextW(reveal_.handle(), (L"Reveal answer to: " + prompt).c_str());
    layout();
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    focus();
}

void ReviewView::run(int id) {
    if (id == reviewRevealId) reveal();
    else if (id == reviewEndId) host_.close();
    else if (id == reviewContinueId) {
        load();
        focus();
    } else if (id == reviewEditId) edit();
    else if (id == reviewOpenId && stage_ != Stage::finished) {
        const auto q = queue_[at_];
        host_.openNote(q);
    } else if (id >= reviewGradeBase && id < reviewGradeBase + 4) grade(static_cast<Grade>(id - reviewGradeBase));
}

bool ReviewView::keyboard(const MSG& message) {
    if (!hasFocus() || message.message != WM_KEYDOWN || GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0) return false;
    const bool repeated = (message.lParam & (1 << 30)) != 0;
    const auto key = message.wParam;
    const auto focus = GetFocus();
    if (key == VK_ESCAPE) {
        host_.close();
        return true;
    }
    if (key == VK_SPACE && stage_ == Stage::question && (focus == reveal_.handle() || focus == window_)) {
        if (!repeated) reveal();
        return true;
    }
    if (key == 'E' && stage_ != Stage::finished) {
        if (!repeated) edit();
        return true;
    }
    const int digit = key >= '1' && key <= '4' ? static_cast<int>(key - '1') :
                      key >= VK_NUMPAD1 && key <= VK_NUMPAD4 ? static_cast<int>(key - VK_NUMPAD1) : -1;
    if (digit >= 0) {
        if (!repeated && stage_ == Stage::answer) grade(static_cast<Grade>(digit));
        return true;
    }
    // Arrows move between the grades.
    if (key == VK_LEFT || key == VK_RIGHT) for (std::size_t i = 0; i < 4; ++i) {
        if (focus != grades_[i].handle()) continue;
        SetFocus(grades_[(i + (key == VK_RIGHT ? 1 : 3)) % 4].handle());
        return true;
    }
    return false;
}

int ReviewView::height(HWND control, HFONT font, int width, int limit) const {
    std::wstring text(static_cast<std::size_t>(GetWindowTextLengthW(control)) + 1, L'\0');
    text.resize(static_cast<std::size_t>(GetWindowTextW(control, text.data(), static_cast<int>(text.size()))));
    RECT area{0, 0, width, 0};
    const auto dc = GetDC(control);
    const auto old = SelectObject(dc, font);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
    SelectObject(dc, old);
    ReleaseDC(control, dc);
    return std::min<int>(area.bottom, limit);
}

void ReviewView::layout() {
    if (!window_) return;
    RECT client{};
    GetClientRect(window_, &client);
    if (client.right <= 0 || client.bottom <= 0) return;
    compact_ = client.bottom < d(440);
    const int width = std::min<int>(d(660), client.right - 2 * d(client.right < d(460) ? 12 : 28));
    const int left = (client.right - width) / 2, right = left + width;
    const auto put = [](HWND window, bool show, int x, int y, int w, int h) {
        if (show) SetWindowPos(window, nullptr, x, y, std::max(0, w), std::max(0, h), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        else ShowWindow(window, SW_HIDE);
    };
    int y = d(compact_ ? 8 : 24);
    const int endWidth = end_.preferredWidth(*fonts_);
    put(end_.handle(), true, right - endWidth, y, endWidth, d(32));
    heading_ = {left, y, left + d(84), y + d(32)};
    status_ = {left + d(88), y, right - endWidth - d(8), y + d(32)};
    y += d(compact_ ? 38 : 44);
    progress_ = {left, y, right, y + d(6)};
    y += d(compact_ ? 12 : 24);
    const bool answer = stage_ == Stage::answer, done = stage_ == Stage::finished;
    const int pad = d(compact_ ? 14 : 24), inner = width - 2 * pad;
    const int gradeHeight = d(compact_ ? 34 : 58);
    const int footer = done ? 0 : answer ? gradeHeight + d(compact_ ? 14 : 78) : d(compact_ ? 6 : 36);
    const int room = client.bottom - y - footer - d(compact_ ? 0 : 12);
    const int top = y;
    y += d(compact_ ? 8 : 16);
    const int openWidth = open_.preferredWidth(*fonts_), editWidth = edit_.preferredWidth(*fonts_);
    book_ = done ? RECT{} : RECT{left + pad, y, right - pad - openWidth - editWidth, y + d(28)};
    put(open_.handle(), !done, right - pad - openWidth + d(8), y, openWidth, d(28));
    put(edit_.handle(), !done, right - pad - openWidth - editWidth + d(4), y, editWidth, d(28));
    if (!done) y += d(compact_ ? 32 : 42);
    const int question = height(question_, large_, inner, std::max(d(28), compact_ ? room / 3 : room / 2));
    put(question_, true, left + pad, y, inner, question + d(2));
    y += question + d(compact_ ? 8 : 18);
    split_ = caption_ = prompt_ = hint_ = {};
    int bottom = top + room;
    if (done) {
        const int text = height(detail_, fonts_->body, inner, d(80));
        put(detail_, true, left + pad, y, inner, text + d(2));
        y += text + d(18);
        const int w = continue_.preferredWidth(*fonts_) + d(24);
        const bool more = done_ && due_ > done_;
        put(continue_.handle(), more, left + pad, y, w, d(36));
        bottom = y + (more ? d(36) + d(20) : 0);
    } else {
        ShowWindow(detail_, SW_HIDE);
        ShowWindow(continue_.handle(), SW_HIDE);
    }
    put(reveal_.handle(), stage_ == Stage::question, left + pad, y, std::min(inner, d(230)), d(40));
    if (stage_ == Stage::question) bottom = y + d(40) + d(compact_ ? 10 : 24);
    if (answer) {
        split_ = {left + pad, y, right - pad, y + std::max(1, d(1))};
        y += d(compact_ ? 6 : 14);
        caption_ = {left + pad, y, right - pad, y + d(16)};
        y += d(22);
        // As tall as the answer, up to the room there is; only then does it scroll.
        const int most = std::max(d(28), bottom - y - d(compact_ ? 6 : 16));
        ShowScrollBar(answer_, SB_VERT, FALSE);
        put(answer_, true, left + pad, y, inner, most);
        const int lines = static_cast<int>(SendMessageW(answer_, EM_GETLINECOUNT, 0, 0));
        const int needed = std::max(lines, 3) * line_ + 2;
        if (needed < most) put(answer_, true, left + pad, y, inner, needed);
        else ShowScrollBar(answer_, SB_VERT, lines * line_ > most);
        bottom = y + std::min(needed, most) + d(compact_ ? 6 : 16);
    } else ShowWindow(answer_, SW_HIDE);
    card_ = {left, top, right, bottom};
    y = bottom;
    const int gap = d(8), each = (width - 3 * gap) / 4;
    if (answer && !compact_) {
        prompt_ = {left, y + d(12), right, y + d(34)};
        y += d(40);
    } else y += d(6);
    for (int i = 0; i < 4; ++i)
        put(grades_[static_cast<std::size_t>(i)].handle(), answer, left + i * (each + gap), y, each, gradeHeight);
    if (!done && !compact_) {
        if (answer) y += gradeHeight + d(8);
        hint_ = {left, y, right, y + d(20)};
    }
    InvalidateRect(window_, nullptr, FALSE);
}

void ReviewView::paint(Canvas& c) {
    const auto& t = *theme_;
    const auto& f = *fonts_;
    c.text(L"Review", heading_, f.heading, t[Token::ink], DT_SINGLELINE | DT_VCENTER);
    const int current = stage_ == Stage::finished ? done_ : done_ + 1;
    auto status = std::to_wstring(std::min(current, due_)) + L" of " + std::to_wstring(due_) + L" due today";
    if (tomorrow_) status += L" \u00B7 " + std::to_wstring(tomorrow_) + L" due tomorrow";
    if (due_) c.text(status, status_, f.meta, t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    const float round = static_cast<float>(d(3));
    c.fillRound(progress_, round, segmentTrack(t));
    if (due_ && done_) {
        auto filled = progress_;
        filled.right = filled.left + std::max<LONG>(d(6), MulDiv(progress_.right - progress_.left, std::min(done_, due_), due_));
        c.fillRound(filled, round, t.contrast() ? t.selected : t[Token::accent]);
    }
    const float r = static_cast<float>(d(12));
    c.fillRound(card_, r, paper_);
    c.strokeRound(card_, r, t.cardRing, 1.f);
    if (stage_ == Stage::finished) return;
    const auto& q = queue_[at_];
    const auto ink = static_cast<std::size_t>(q.ink);
    const int middle = (book_.top + book_.bottom) / 2;
    c.fillRound({book_.left, middle - d(7), book_.left + d(12), middle + d(7)}, static_cast<float>(d(2)),
                ink > 0 && ink < t.inks.size() ? t.inks[ink] : t[Token::inkSecondary]);
    const auto title = q.title.empty() ? std::wstring(L"Untitled") : fromUtf8(q.title);
    c.text(fromUtf8(q.book) + L" \u00B7 " + title, {book_.left + d(20), book_.top, book_.right, book_.bottom}, f.meta,
           t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    if (split_.bottom) {
        const auto line = t.contrast() ? t[Token::ink] : t.cardRing;
        for (int x = split_.left; x < split_.right; x += d(8)) c.fillRound({x, split_.top, std::min<int>(x + d(4), split_.right), split_.bottom}, 0.f, line);
        c.text(L"ANSWER \u00B7 FROM YOUR NOTE", caption_, f.caps, t[Token::success], DT_SINGLELINE | DT_VCENTER);
    }
    if (prompt_.bottom) c.text(L"How well did you remember it?", prompt_, f.strong, t[Token::ink], DT_SINGLELINE | DT_VCENTER);
    if (hint_.bottom)
        c.text(stage_ == Stage::question ? L"Space reveals \u00B7 E edits the question \u00B7 Esc ends the session" :
               L"1\u20134 grade \u00B7 E edits the question \u00B7 Esc ends the session", hint_, f.meta, t[Token::inkSecondary],
               DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS);
}

LRESULT ReviewView::handle(UINT message, WPARAM wParam, LPARAM lParam) {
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
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wParam);
        const auto control = reinterpret_cast<HWND>(lParam);
        SetBkColor(dc, paper_);
        SetTextColor(dc, control == answer_ ? ink_ : control == detail_ ? t[Token::inkSecondary] : t[Token::ink]);
        return reinterpret_cast<LRESULT>(cardBrush_);
    }
    case WM_CTLCOLORBTN: {
        const auto control = reinterpret_cast<HWND>(lParam);
        const bool inside = control == reveal_.handle() || control == open_.handle() || control == edit_.handle() || control == continue_.handle();
        return reinterpret_cast<LRESULT>(inside ? cardBrush_ : surface_);
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        for (auto& b : grades_) if (b.draw(item, t, *fonts_)) return TRUE;
        for (auto* b : {&end_, &open_, &edit_, &reveal_, &continue_}) if (b->draw(item, t, *fonts_)) return TRUE;
        return TRUE;
    }
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED && lParam) run(LOWORD(wParam));
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK ReviewView::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<ReviewView*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->window_) return DefWindowProcW(window, message, wParam, lParam);
    try {
        return self->handle(message, wParam, lParam);
    } catch (...) {
        announce(window, L"Review could not read the library. Try again.", Urgency::important);
        return 0;
    }
}

LRESULT CALLBACK ReviewView::answerProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    const auto& self = *reinterpret_cast<const ReviewView*>(data);
    const auto result = DefSubclassProc(window, message, wParam, lParam);
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, answerProc, 1);
    if (message == WM_PAINT && self.ruled_) {
        // Notebook rules under each row; the control scrolls by whole rows, so they stay in step.
        RECT client{};
        GetClientRect(window, &client);
        const auto dc = GetDC(window);
        SetDCBrushColor(dc, self.rule_);
        for (int y = self.line_; y <= client.bottom; y += self.line_) {
            const RECT rule{0, y - 1, client.right, y};
            FillRect(dc, &rule, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        }
        ReleaseDC(window, dc);
    }
    return result;
}
}
