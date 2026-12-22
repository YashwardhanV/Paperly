#include "sheet.h"
#include "text.h"
#include "uia.h"

#include <dwmapi.h>
#include <oleacc.h>

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <utility>

namespace paperly {
namespace {
constexpr DWORD cornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE, Windows 11.
constexpr UINT_PTR fadeTimer = 0x5E1;
constexpr int fadeMilliseconds = 120, scrimAlpha = 72;
Sheet* active{};

void registerClass(const wchar_t* name, WNDPROC proc, UINT style) {
    WNDCLASSEXW kind{};
    kind.cbSize = sizeof(kind);
    kind.style = style;
    kind.lpfnWndProc = proc;
    kind.hInstance = GetModuleHandleW(nullptr);
    kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    kind.lpszClassName = name;
    RegisterClassExW(&kind);
}

std::wstring className(HWND window) {
    wchar_t name[32]{};
    GetClassNameW(window, name, 32);
    return name;
}

bool ownerDrawnButton(HWND window) {
    return className(window) == L"Button" && (GetWindowLongW(window, GWL_STYLE) & BS_TYPEMASK) == BS_OWNERDRAW;
}

auto now() { return std::chrono::steady_clock::now(); }
std::chrono::steady_clock::time_point fadeStart{};
}

Sheet::Sheet(const SheetEnv& env, SheetContent& content, std::wstring title, SheetKind kind)
    : env_(env), content_(content), title_(std::move(title)), kind_(kind) {}

Sheet::~Sheet() {
    if (panel_ && IsWindow(panel_)) DestroyWindow(panel_);
    if (scrim_ && IsWindow(scrim_)) DestroyWindow(scrim_);
    if (surface_) DeleteObject(surface_);
    if (field_) DeleteObject(field_);
}

Sheet* Sheet::current() { return active; }

int Sheet::d(int dip) const {
    const auto dpi = env_.fonts && env_.fonts->dpi ? env_.fonts->dpi : GetDpiForWindow(env_.owner);
    return scaled(dip, dpi);
}

void Sheet::buttons(std::vector<SheetButton> buttons, int defaultId) {
    buttonSpecs_ = std::move(buttons);
    default_ = defaultId;
}

ChromeButton* Sheet::button(int id) {
    for (std::size_t i = 0; i < buttonSpecs_.size() && i < buttons_.size(); ++i)
        if (buttonSpecs_[i].id == id) return buttons_[i].get();
    return nullptr;
}

void Sheet::enable(int id, bool enabled) {
    if (auto* found = button(id); found && found->handle()) {
        EnableWindow(found->handle(), enabled);
        InvalidateRect(found->handle(), nullptr, FALSE);
    }
}

HWND Sheet::child(const wchar_t* kind, const wchar_t* text, DWORD style, int id, DWORD extended) {
    const auto control = CreateWindowExW(extended, kind, text, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | style, 0, 0, 0, 0,
                                         panel_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                         GetModuleHandleW(nullptr), nullptr);
    if (!control) throw std::runtime_error("Could not create a sheet control");
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(fonts().body), FALSE);
    themeControl(control, theme());
    if (className(control) == L"Edit") fields_.push_back({control, {}});
    return control;
}

void Sheet::place(HWND field, const RECT& area) {
    for (auto& f : fields_) {
        if (f.window != field) continue;
        f.area = area;
        const bool multiline = (GetWindowLongW(field, GWL_STYLE) & ES_MULTILINE) != 0;
        if (multiline) {
            MoveWindow(field, area.left + d(10), area.top + d(7), std::max<int>(0, area.right - area.left - d(14)),
                       std::max<int>(0, area.bottom - area.top - d(14)), TRUE);
        } else {
            // A single line sits centred in the field.
            TEXTMETRICW metrics{};
            const auto dc = GetDC(field);
            const auto old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(field, WM_GETFONT, 0, 0)));
            GetTextMetricsW(dc, &metrics);
            SelectObject(dc, old);
            ReleaseDC(field, dc);
            const int line = metrics.tmHeight + d(2);
            MoveWindow(field, area.left + d(10), area.top + (area.bottom - area.top - line) / 2,
                       std::max<int>(0, area.right - area.left - d(20)), line, TRUE);
        }
        InvalidateRect(panel_, &area, FALSE);
        return;
    }
}

void Sheet::invalidate(const RECT* area) {
    if (panel_) InvalidateRect(panel_, area, FALSE);
}

void Sheet::announce(const std::wstring& text) {
    if (panel_) paperly::announce(panel_, text.c_str());
}

bool Sheet::within(HWND window) const {
    return window && panel_ && (window == panel_ || IsChild(panel_, window));
}

void Sheet::restyle() {
    const auto& t = theme();
    if (surface_) DeleteObject(surface_);
    if (field_) DeleteObject(field_);
    surface_ = CreateSolidBrush(t[Token::surface]);
    field_ = CreateSolidBrush(t.field);
}

void Sheet::create() {
    static bool registered{};
    if (!registered) {
        registerClass(sheetClass, panelProc, CS_DROPSHADOW);
        registerClass(sheetScrimClass, scrimProc, 0);
        registered = true;
    }
    restyle();
    const auto instance = GetModuleHandleW(nullptr);
    scrim_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, sheetScrimClass, L"", WS_POPUP,
                             0, 0, 0, 0, blocked_, nullptr, instance, nullptr);
    panel_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT | (env_.animate ? WS_EX_LAYERED : 0), sheetClass,
                             title_.c_str(), WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0, blocked_, nullptr, instance, nullptr);
    if (!scrim_ || !panel_) throw std::runtime_error("Could not create a sheet");
    SetWindowLongPtrW(scrim_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetWindowLongPtrW(panel_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetLayeredWindowAttributes(scrim_, 0, env_.animate ? 0 : static_cast<BYTE>(kind_ == SheetKind::modal ? scrimAlpha : 1),
                               LWA_ALPHA);
    if (env_.animate) SetLayeredWindowAttributes(panel_, 0, 0, LWA_ALPHA);
    const DWORD round = 2;  // DWMWCP_ROUND
    DwmSetWindowAttribute(panel_, cornerPreference, &round, sizeof(round));
    const BOOL dark = theme().dark();
    DwmSetWindowAttribute(panel_, 20, &dark, sizeof(dark));
    describeControl(panel_, title_.c_str(), ROLE_SYSTEM_DIALOG, STATE_SYSTEM_FOCUSABLE);
    if (kind_ == SheetKind::modal) {
        close_.create(panel_, sheetCloseId, ButtonLook::icon, L"Close", Icon::close);
        ShowWindow(close_.handle(), SW_SHOWNA);
    }
    content_.create(*this);
    for (const auto& spec : buttonSpecs_) {
        auto button = std::make_unique<ChromeButton>();
        button->create(panel_, static_cast<UINT>(spec.id), spec.look, spec.label.c_str(), {}, spec.label);
        ShowWindow(button->handle(), SW_SHOWNA);
        buttons_.push_back(std::move(button));
    }
    // A live region for status text such as "Rendering preview…".
    status_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_NOPREFIX, 0, 0, 0, 0, panel_, nullptr, instance, nullptr);
}

void Sheet::layout() {
    if (!panel_) return;
    RECT client{};
    GetClientRect(env_.owner, &client);
    MapWindowPoints(env_.owner, nullptr, reinterpret_cast<POINT*>(&client), 2);
    RECT frame{};
    GetWindowRect(env_.owner, &frame);
    const int clientW = client.right - client.left, clientH = client.bottom - client.top;
    const bool modal = kind_ == SheetKind::modal;
    const int pad = d(modal ? 20 : 14);
    const int header = modal ? d(56) : (title_.empty() ? d(10) : d(38));
    const int footer = buttonSpecs_.empty() ? d(modal ? 20 : 12) : d(footerDip_);
    int width = fillWidth_ ? std::min(d(fillWidth_), clientW - d(48)) : std::min(d(width_), clientW - d(24));
    width = std::max(width, std::min(d(280), clientW));
    int height = 0;
    if (fillHeight_) height = std::min(d(fillHeight_), clientH - d(40));
    else height = header + content_.height(*this, width - 2 * pad) + footer;
    height = std::max(d(120), std::min(height, clientH - d(16)));
    int x = client.left + (clientW - width) / 2;
    int y = client.top + std::max(d(8), (clientH - height) / 2 - (fillHeight_ ? 0 : d(24)));
    if (!modal && anchor_) {
        x = std::clamp<int>(anchor_->left, client.left + d(8), std::max<int>(client.left + d(8), client.right - width - d(8)));
        y = anchor_->bottom + d(4);
        if (y + height > client.bottom - d(8) && anchor_->top - d(4) - height >= client.top) y = anchor_->top - d(4) - height;
        y = std::clamp<int>(y, client.top + d(4), std::max<int>(client.top + d(4), client.bottom - height - d(4)));
    }
    SetWindowPos(scrim_, nullptr, frame.left, frame.top, frame.right - frame.left, frame.bottom - frame.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(panel_, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    if (close_.handle()) MoveWindow(close_.handle(), width - d(12) - d(32), (header - d(32)) / 2, d(32), d(32), TRUE);
    // Buttons right-aligned in the footer.
    int right = width - pad;
    const int buttonHeight = d(34);
    const int buttonTop = height - footer + (footer - buttonHeight) / 2;
    for (std::size_t i = buttons_.size(); i-- > 0;) {
        const int w = std::max(d(84), buttons_[i]->preferredWidth(fonts()));
        right -= w;
        MoveWindow(buttons_[i]->handle(), right, buttonTop, w, buttonHeight, TRUE);
        right -= d(8);
    }
    footer_ = {pad, height - footer, std::max<int>(pad, right - d(8)), height};
    body_ = {pad, header, width - pad, height - footer};
    content_.layout(*this, body_);
    InvalidateRect(panel_, nullptr, FALSE);
}

void Sheet::relayout() { layout(); }

void Sheet::follow() {
    if (running_) layout();
    if (previous_) previous_->follow();
}

void Sheet::paint(HDC dc) {
    const auto& t = theme();
    canvas_.paint(panel_, dc, t[Token::surface], [&](Canvas& c) {
        RECT client{};
        GetClientRect(panel_, &client);
        const bool modal = kind_ == SheetKind::modal;
        if (t.contrast()) c.strokeRound(client, 0.f, t[Token::ink], 1.f);
        if (!title_.empty()) {
            if (modal) {
                const int header = body_.top;
                RECT titleArea{d(20), 0, client.right - d(56), header};
                c.text(title_, titleArea, fonts().heading, t[Token::ink], DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
                if (!subtitle_.empty()) {
                    const auto dc2 = GetDC(panel_);
                    const auto old = SelectObject(dc2, fonts().heading);
                    SIZE size{};
                    GetTextExtentPoint32W(dc2, title_.c_str(), static_cast<int>(title_.size()), &size);
                    SelectObject(dc2, old);
                    ReleaseDC(panel_, dc2);
                    c.text(subtitle_, {d(20) + size.cx + d(12), 0, client.right - d(56), header}, fonts().meta,
                           t[Token::inkSecondary], DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
                }
                if (fillHeight_ && t.rules) {
                    c.fillRound({0, header - 1, client.right, header}, 0.f, t[Token::rule]);
                    c.fillRound({0, footer_.top, client.right, footer_.top + 1}, 0.f, t[Token::rule]);
                }
            } else {
                c.text(title_, {d(14), d(4), client.right - d(14), body_.top}, fonts().strong, t[Token::ink],
                       DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
            }
        }
        const auto focus = GetFocus();
        for (const auto& f : fields_) {
            if (f.area.right <= f.area.left || !(GetWindowLongW(f.window, GWL_STYLE) & WS_VISIBLE)) continue;
            const float r = static_cast<float>(d(6));
            c.fillRound(f.area, r, t.field);
            RECT ring = f.area;
            InflateRect(&ring, -1, -1);
            if (focus == f.window) c.focusRing(f.area, r, t.contrast() ? t[Token::ink] : t[Token::accent], fonts().dpi);
            else c.strokeRound(ring, r, t.fieldRing, 1.f);
        }
        content_.paint(*this, c, body_);
    });
}

void Sheet::end(int id) {
    if (!running_ || done_) return;
    if (id == IDCANCEL || id == sheetCloseId) id = cancel_;
    if (!content_.closing(*this, id)) return;
    result_ = id;
    done_ = true;
    PostMessageW(panel_, WM_NULL, 0, 0);
}

bool Sheet::dismiss() {
    if (!running_ || done_) return false;
    end(cancel_);
    return done_;
}

bool Sheet::keyboard(MSG& message) {
    if (!within(message.hwnd)) return false;
    if (message.message != WM_KEYDOWN && message.message != WM_SYSKEYDOWN) return false;
    if (content_.key(*this, message)) return true;
    const auto focus = GetFocus();
    switch (message.wParam) {
    case VK_ESCAPE:
        if (className(focus) == L"ComboBox" && SendMessageW(focus, CB_GETDROPPEDSTATE, 0, 0)) return false;
        end(cancel_);
        return true;
    case VK_F4:
        if (message.message != WM_SYSKEYDOWN) return false;
        end(cancel_);
        return true;
    case VK_RETURN: {
        if (message.message == WM_SYSKEYDOWN) return false;
        const auto style = GetWindowLongW(focus, GWL_STYLE);
        if (className(focus) == L"Edit" && (style & ES_MULTILINE) && (style & ES_WANTRETURN)) return false;
        if (className(focus) == L"ComboBox" && SendMessageW(focus, CB_GETDROPPEDSTATE, 0, 0)) return false;
        if (ownerDrawnButton(focus) && within(focus) && !ChromeButton::isChoice(focus)) {
            SendMessageW(focus, BM_CLICK, 0, 0);
            return true;
        }
        if (const auto* chosen = button(default_); !chosen || IsWindowEnabled(chosen->handle()))
            SendMessageW(panel_, WM_COMMAND, MAKEWPARAM(default_, BN_CLICKED), 0);
        return true;
    }
    case VK_TAB:
        if (GetKeyState(VK_CONTROL) < 0) return false;
        IsDialogMessageW(panel_, &message);
        InvalidateRect(panel_, nullptr, FALSE);
        return true;
    default: return false;
    }
}

void Sheet::fade() {
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now() - fadeStart).count();
    const double progress = std::clamp(static_cast<double>(elapsed) / fadeMilliseconds, 0.0, 1.0);
    const double eased = 1.0 - (1.0 - progress) * (1.0 - progress);
    const int scrim = kind_ == SheetKind::modal ? scrimAlpha : 1;
    SetLayeredWindowAttributes(scrim_, 0, static_cast<BYTE>(std::max(1, static_cast<int>(scrim * eased))), LWA_ALPHA);
    SetLayeredWindowAttributes(panel_, 0, static_cast<BYTE>(255 * eased), LWA_ALPHA);
    if (progress < 1.0) return;
    KillTimer(panel_, fadeTimer);
    // Once shown, the panel draws directly again.
    SetWindowLongW(panel_, GWL_EXSTYLE, GetWindowLongW(panel_, GWL_EXSTYLE) & ~WS_EX_LAYERED);
    RedrawWindow(panel_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
    if (env_.trace) env_.trace("SheetShown");
}

int Sheet::run() {
    if (running_) return result_;
    restore_ = GetFocus();
    blocked_ = active && active->env_.owner == env_.owner ? active->panel_ : env_.owner;
    create();
    layout();
    previous_ = std::exchange(active, this);
    running_ = true;
    done_ = false;
    if (env_.trace) env_.trace("SheetOpen");
    ShowWindow(scrim_, SW_SHOWNOACTIVATE);
    SetWindowPos(panel_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    EnableWindow(blocked_, FALSE);
    SetForegroundWindow(panel_);
    SetActiveWindow(panel_);
    HWND first = initial_;
    if ((!first || !within(first)) && button(default_)) first = button(default_)->handle();
    if (!first || !within(first)) first = GetNextDlgTabItem(panel_, nullptr, FALSE);
    if (first) SetFocus(first);
    else SetFocus(panel_);
    last_ = GetFocus();
    if (env_.animate) {
        fadeStart = now();
        SetTimer(panel_, fadeTimer, 15, nullptr);
    } else if (env_.trace) env_.trace("SheetShown");
    MSG message{};
    while (!done_) {
        const auto got = GetMessageW(&message, nullptr, 0, 0);
        if (got <= 0) {
            quit_ = true;
            quitCode_ = static_cast<int>(message.wParam);
            result_ = cancel_;
            break;
        }
        if (keyboard(message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
        // Work the owner finishes meanwhile may move focus; keep it inside the sheet.
        const auto focus = GetFocus();
        if (within(focus)) last_ = focus;
        else if (const auto front = GetActiveWindow(); !done_ && (front == panel_ || front == blocked_))
            SetFocus(last_ && IsWindow(last_) ? last_ : panel_);
    }
    KillTimer(panel_, fadeTimer);
    running_ = false;
    active = previous_;
    // Enable the owner before hiding, so activation returns to it and not to another program.
    EnableWindow(blocked_, TRUE);
    SetActiveWindow(blocked_);
    ShowWindow(panel_, SW_HIDE);
    ShowWindow(scrim_, SW_HIDE);
    canvas_.release();
    if (restore_ && IsWindow(restore_) && shownStyle(restore_) && IsWindowEnabled(restore_)) SetFocus(restore_);
    if (env_.trace) env_.trace("SheetClosed");
    if (quit_) PostQuitMessage(quitCode_);
    return result_;
}

LRESULT Sheet::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    if (const auto handled = content_.message(*this, message, wParam, lParam)) return *handled;
    const auto& t = theme();
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(panel_, &paint);
        this->paint(dc);
        EndPaint(panel_, &paint);
        return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wParam);
        const auto control = reinterpret_cast<HWND>(lParam);
        const bool field = message != WM_CTLCOLORSTATIC ||
                           std::ranges::any_of(fields_, [control](const Field& f) { return f.window == control; });
        SetBkColor(dc, field ? t.field : t[Token::surface]);
        const bool quiet = message == WM_CTLCOLORSTATIC && !field &&
                           (GetWindowLongPtrW(control, GWLP_ID) == 0 || !IsWindowEnabled(control));
        SetTextColor(dc, quiet || (field && !IsWindowEnabled(control)) ? t[Token::inkSecondary] : t[Token::ink]);
        return reinterpret_cast<LRESULT>(field ? field_ : surface_);
    }
    case WM_CTLCOLORBTN: return reinterpret_cast<LRESULT>(surface_);
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (close_.draw(item, t, fonts())) return TRUE;
        for (auto& b : buttons_) if (b->draw(item, t, fonts())) return TRUE;
        content_.draw(*this, item);
        return TRUE;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wParam), code = HIWORD(wParam);
        const auto control = reinterpret_cast<HWND>(lParam);
        if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
            for (const auto& f : fields_) if (f.window == control) InvalidateRect(panel_, &f.area, FALSE);
        }
        if (content_.command(*this, id, code, control)) return 0;
        if (code != BN_CLICKED && control) return 0;
        if (id == sheetCloseId || id == IDCANCEL) end(cancel_);
        else if (id == IDOK && !button(IDOK)) end(default_);
        else if (button(id) || id == IDOK || id == default_) end(id);
        return 0;
    }
    case WM_NOTIFY:
        if (const auto handled = content_.notify(*this, *reinterpret_cast<NMHDR*>(lParam))) return *handled;
        break;
    case WM_TIMER:
        if (wParam == fadeTimer) fade();
        else content_.timer(*this, wParam);
        return 0;
    case WM_CLOSE: end(cancel_); return 0;
    case WM_ACTIVATE:
        // Back from another program: focus returns to the control that had it.
        if (LOWORD(wParam) != WA_INACTIVE && last_ && IsWindow(last_)) {
            SetFocus(last_);
            return 0;
        }
        break;
    }
    return DefWindowProcW(panel_, message, wParam, lParam);
}

LRESULT CALLBACK Sheet::panelProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<Sheet*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self || !self->panel_) return DefWindowProcW(window, message, wParam, lParam);
    try {
        return self->handle(message, wParam, lParam);
    } catch (...) {
        self->end(self->cancel_);
        return 0;
    }
}

LRESULT CALLBACK Sheet::scrimProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<Sheet*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        // A click outside a popover cancels it; a modal sheet waits for an answer.
        if (self && self->kind_ == SheetKind::popover) self->end(self->cancel_);
        else if (self && self->panel_) SetForegroundWindow(self->panel_);
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        if (self) {
            SetDCBrushColor(dc, self->theme().contrast() ? GetSysColor(COLOR_WINDOWTEXT) : self->theme()[Token::ink]);
            FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        }
        EndPaint(window, &paint);
        return 0;
    }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

// ---- Confirm and prompt ----------------------------------------------------------------------

namespace {
class ConfirmContent : public SheetContent {
public:
    explicit ConfirmContent(const ConfirmSpec& spec) : spec_(spec) {}
    void create(Sheet& sheet) override {
        text_ = sheet.child(L"STATIC", spec_.message.c_str(), SS_NOPREFIX | SS_EDITCONTROL, 10);
    }
    int height(Sheet& sheet, int width) override {
        RECT area{0, 0, width, 0};
        const auto dc = GetDC(sheet.panel());
        const auto old = SelectObject(dc, sheet.fonts().body);
        DrawTextW(dc, spec_.message.c_str(), -1, &area, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
        SelectObject(dc, old);
        ReleaseDC(sheet.panel(), dc);
        height_ = area.bottom;
        return height_ + sheet.d(4);
    }
    void layout(Sheet&, const RECT& body) override {
        MoveWindow(text_, body.left, body.top, body.right - body.left, height_ + 2, TRUE);
    }
private:
    const ConfirmSpec& spec_;
    HWND text_{};
    int height_{};
};

class PromptContent : public SheetContent {
public:
    explicit PromptContent(const PromptSpec& spec) : spec_(spec) {}
    void create(Sheet& sheet) override {
        if (!spec_.label.empty()) label_ = sheet.child(L"STATIC", spec_.label.c_str(), SS_NOPREFIX | SS_ENDELLIPSIS, 0);
        edit_ = sheet.child(L"EDIT", spec_.initial.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, sheetFieldId);
        SendMessageW(edit_, EM_SETLIMITTEXT, static_cast<WPARAM>(spec_.limit), 0);
        if (!spec_.cue.empty()) SendMessageW(edit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(spec_.cue.c_str()));
        nameControl(edit_, (spec_.label.empty() ? spec_.title : spec_.label).c_str());
        SendMessageW(edit_, EM_SETSEL, 0, -1);
        sheet.initial(edit_);
    }
    int height(Sheet& sheet, int) override { return (label_ ? sheet.d(24) : 0) + sheet.d(36) + sheet.d(4); }
    void layout(Sheet& sheet, const RECT& body) override {
        int y = body.top;
        if (label_) {
            MoveWindow(label_, body.left, y, body.right - body.left, sheet.d(18), TRUE);
            y += sheet.d(24);
        }
        sheet.place(edit_, {body.left, y, body.right, y + sheet.d(36)});
    }
    bool closing(Sheet&, int id) override {
        if (id != IDOK) return true;
        wchar_t text[2050]{};
        GetWindowTextW(edit_, text, 2050);
        if (!spec_.optional && !meaningful(text)) {
            SetFocus(edit_);
            MessageBeep(MB_ICONWARNING);
            return false;
        }
        value_ = meaningful(text) ? std::wstring(text) : std::wstring{};
        return true;
    }
    std::wstring value_;
private:
    const PromptSpec& spec_;
    HWND label_{}, edit_{};
};
}

int confirmSheet(const SheetEnv& env, const ConfirmSpec& spec) {
    ConfirmContent content(spec);
    Sheet sheet(env, content, spec.title);
    sheet.width(spec.buttons.size() > 2 ? 500 : 440);
    sheet.buttons(spec.buttons, spec.defaultId);
    sheet.cancelId(spec.cancelId);
    // The default button has focus, so Enter and Space both choose it.
    return sheet.run();
}

std::optional<std::wstring> promptSheet(const SheetEnv& env, const PromptSpec& spec) {
    PromptContent content(spec);
    const bool popover = spec.anchor.has_value();
    Sheet sheet(env, content, spec.title, popover ? SheetKind::popover : SheetKind::modal);
    sheet.width(popover ? 360 : 440);
    if (popover) {
        sheet.anchor(*spec.anchor);
        sheet.footerHeight(52);
    }
    sheet.buttons({{IDCANCEL, L"Cancel", ButtonLook::secondary}, {IDOK, spec.accept, ButtonLook::primary}}, IDOK);
    if (sheet.run() != IDOK) return std::nullopt;
    return content.value_;
}
}
