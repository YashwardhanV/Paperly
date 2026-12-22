#include "slips.h"
#include "uia.h"

#include <oleacc.h>

#include <algorithm>
#include <stdexcept>

namespace paperly {
bool Slips::sync(HWND editor, const std::vector<Slip>& slips, int zoom, int dpi) {
    RECT view{};
    GetClientRect(editor, &view);
    POINT origin{};
    MapWindowPoints(editor, parent_, &origin, 1);
    std::size_t used{};
    const auto y = [&](int at) {
        POINTL point{};
        SendMessageW(editor, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&point), at);
        return static_cast<int>(point.y);
    };
    bool covered = true;
    if (GetWindowLongW(editor, GWL_STYLE) & WS_VISIBLE) for (const auto& slip : slips) {
        int top = y(slip.start);
        if (top >= view.bottom) break;  // Slips are in page order.
        // The last paragraph has no next line to measure to. Blank paper follows it, so cover generously.
        int bottom = slip.last ? y(slip.end) + MulDiv(64 * zoom, dpi, 9600) : y(slip.end);
        top = std::max<int>(top, 0);
        bottom = std::min<int>(bottom, view.bottom);
        if (bottom <= top) continue;
        if (used == covers_.size()) {
            const auto button = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_CLIPSIBLINGS | BS_OWNERDRAW, 0, 0, 0, 0, parent_,
                                                reinterpret_cast<HMENU>(static_cast<UINT_PTR>(slipBase + used)),
                                                GetModuleHandleW(nullptr), nullptr);
            if (!button) {
                covered = false;
                break;
            }
            covers_.push_back({button, {}, -1, false, false, {}});
        }
        auto& cover = covers_[used++];
        const RECT area{origin.x, origin.y + top, origin.x + view.right, origin.y + bottom};
        const auto name = L"Answer covered: " + slip.prompt;
        if (cover.name != name) {
            cover.name = name;
            SetWindowTextW(cover.button, name.c_str());
        }
        const bool moved = !cover.shown || !EqualRect(&cover.area, &area);
        const bool changed = cover.current != slip.current || cover.question != slip.question;
        cover.area = area;
        cover.question = slip.question;
        cover.current = slip.current;
        cover.shown = true;
        if (moved) covered = SetWindowPos(cover.button, HWND_TOP, area.left, area.top, area.right - area.left, area.bottom - area.top,
                                          SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOCOPYBITS) && covered;
        if (moved || changed) InvalidateRect(cover.button, nullptr, FALSE);
    }
    for (; used < covers_.size(); ++used) {
        if (!covers_[used].shown) continue;
        covers_[used].shown = false;
        covers_[used].question = -1;
        ShowWindow(covers_[used].button, SW_HIDE);
    }
    return covered;
}

void Slips::hide() {
    for (auto& cover : covers_) DestroyWindow(cover.button);
    covers_.clear();
    canvas_.release();
}

void Slips::restyle() {
    for (const auto& cover : covers_) InvalidateRect(cover.button, nullptr, FALSE);
}

int Slips::question(UINT id) const {
    return id >= slipBase && id - slipBase < covers_.size() ? covers_[id - slipBase].question : -1;
}

bool Slips::draw(const DRAWITEMSTRUCT& item, const Theme& t, const ChromeFonts& fonts) {
    if (item.CtlID < slipBase || item.CtlID - slipBase >= covers_.size()) return false;
    const auto& cover = covers_[item.CtlID - slipBase];
    const auto d = [&](int v) { return scaled(v, fonts.dpi); };
    const RECT all{0, 0, item.rcItem.right - item.rcItem.left, item.rcItem.bottom - item.rcItem.top};
    if (!canvas_.begin({all.right, all.bottom}, t.paper)) {
        // No buffer: a plain fill still hides the answer.
        SetDCBrushColor(item.hDC, t.paper);
        FillRect(item.hDC, &item.rcItem, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        return true;
    }
    RECT card = all;
    InflateRect(&card, 0, all.bottom > d(24) ? -d(2) : 0);
    const float r = static_cast<float>(d(8));
    const auto fill = t.contrast() ? t.paper : mix(t.paper, t[Token::ribbon], cover.current ? 58 : 34);
    canvas_.fillRound(card, r, fill);
    InflateRect(&card, -1, -1);
    canvas_.strokeRound(card, r, t.contrast() ? t[Token::ink] : mix(fill, t[Token::ribbon], cover.current ? 150 : 70),
                        static_cast<float>(cover.current ? d(2) : 1));
    const RECT label{d(14), 0, all.right - d(12), all.bottom};
    canvas_.text(cover.current ? L"Answer covered \u2014 say it out loud, then press Space to reveal." : L"Answer covered", label,
                 cover.current ? fonts.strong : fonts.body, t[Token::ink], DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    canvas_.end(item.hDC, {item.rcItem.left, item.rcItem.top});
    return true;
}

namespace { constexpr wchar_t barClass[] = L"Paperly.RevisionBar"; }

RevisionBar::~RevisionBar() { if (brush_) DeleteObject(brush_); }

COLORREF RevisionBar::back() const {
    const auto& t = *theme_;
    return t.contrast() ? t[Token::surface] : mix(t[Token::surface], t[Token::accent], t.dark() ? 36 : 18);
}

void RevisionBar::create(HWND parent, const Theme& theme, ChromeFonts& fonts, std::function<void()> end) {
    if (window_) return;
    theme_ = &theme;
    fonts_ = &fonts;
    close_ = std::move(end);
    static bool registered{};
    if (!registered) {
        WNDCLASSEXW kind{};
        kind.cbSize = sizeof(kind);
        kind.lpfnWndProc = proc;
        kind.hInstance = GetModuleHandleW(nullptr);
        kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        kind.lpszClassName = barClass;
        RegisterClassExW(&kind);
        registered = true;
    }
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, barClass, L"Revision mode", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0,
                              parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window_) throw std::runtime_error("Could not create the revision bar");
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    describeControl(window_, L"Revision mode. Answers are covered on the page. Nothing is changed.", ROLE_SYSTEM_PANE, 0);
    end_.create(window_, 1, ButtonLook::secondary, L"End revision, Escape", {}, L"End revision  Esc");
    ShowWindow(end_.handle(), SW_SHOWNA);
    restyle();
}

void RevisionBar::restyle() {
    if (!window_) return;
    if (brush_) DeleteObject(brush_);
    brush_ = CreateSolidBrush(back());
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void RevisionBar::place(int x, int y, int width) {
    if (!window_) return;
    const auto d = [this](int v) { return scaled(v, fonts_->dpi); };
    SetWindowPos(window_, HWND_TOP, x, y, width, d(revisionBarHeight), SWP_NOACTIVATE | SWP_SHOWWINDOW);
    const int w = std::min(end_.preferredWidth(*fonts_), width);
    MoveWindow(end_.handle(), width - w - d(12), d(7), w, d(32), TRUE);
    InvalidateRect(window_, nullptr, FALSE);
}

void RevisionBar::hide() {
    if (!window_) return;
    ShowWindow(window_, SW_HIDE);
    canvas_.release();
}

LRESULT CALLBACK RevisionBar::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<RevisionBar*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    const auto& t = *self->theme_;
    const auto d = [self](int v) { return scaled(v, self->fonts_->dpi); };
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(self->brush_);
    case WM_DRAWITEM: self->end_.draw(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam), t, *self->fonts_); return TRUE;
    case WM_COMMAND: if (HIWORD(wParam) == BN_CLICKED && self->close_) self->close_(); return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        self->canvas_.paint(window, dc, self->back(), [&](Canvas& c) {
            RECT client{}, button{};
            GetClientRect(window, &client);
            GetWindowRect(self->end_.handle(), &button);
            MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&button), 2);
            c.text(L"Revision mode", {d(16), 0, d(120), client.bottom}, self->fonts_->strong, t[Token::ink], DT_SINGLELINE | DT_VCENTER);
            if (button.left > d(330))
                c.text(L"Answers are covered on the page. Nothing is changed.", {d(124), 0, button.left - d(12), client.bottom},
                       self->fonts_->body, t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        });
        EndPaint(window, &paint);
        return 0;
    }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
}
