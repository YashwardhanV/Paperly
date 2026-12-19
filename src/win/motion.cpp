#include "motion.h"
#include "theme.h"

#include <richedit.h>
#include <algorithm>
#include <cstdio>
#include <utility>

namespace paperly {
namespace {
using namespace std::chrono;
constexpr wchar_t overlayClass[] = L"Paperly.Motion";
constexpr const char* names[]{"Turn", "Create", "Highlight", "Locate", "Focus", "Sidebar", "Cover"};
constexpr int durations[]{180, 110, 140, 160, 120, 120, 180};

bool shown(HWND window) {
    return (GetWindowLongW(window, GWL_STYLE) & WS_VISIBLE) != 0;
}

RECT client(HWND control, HWND owner) {
    RECT r{};
    GetClientRect(control, &r);
    MapWindowPoints(control, owner, reinterpret_cast<POINT*>(&r), 2);
    return r;
}
}

void Motion::attach(HWND owner, HWND editor, Trace trace) {
    owner_ = owner;
    editor_ = editor;
    trace_ = std::move(trace);
}

void Motion::event(const char* label, long long value) const {
    if (!trace_) return;
    char line[104]{};
    std::snprintf(line, sizeof(line), "FX.%llu.%lld.%s.%s.%lld",
                  static_cast<unsigned long long>(generation_), static_cast<long long>(target_),
                  names[static_cast<int>(effect_)], label, value);
    trace_(line);
}

void Motion::settings(MotionMode mode) {
    stop("settings");
    HIGHCONTRASTW contrast{sizeof(contrast), 0, nullptr};
    BOOL enabled{};
    const bool restricted = GetSystemMetrics(SM_REMOTESESSION) ||
        !SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) ||
        (contrast.dwFlags & HCF_HIGHCONTRASTON);
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
    mode_ = resolve(mode, enabled != FALSE, restricted);
    if (trace_) trace_(restricted ? "MotionRestricted" : mode_ == MotionMode::full ? "MotionFull" : "MotionInstant");
    deviceLost_ = false;
}

void Motion::input(UINT msg) {
    if (!overlay_ && !staticMark_) return;
    switch (msg) {
    case WM_CHAR: case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_IME_STARTCOMPOSITION:
    case WM_PASTE: case WM_CUT: case WM_UNDO: case EM_REDO: case EM_REPLACESEL:
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN:
    case WM_NCLBUTTONDOWN: case WM_POINTERDOWN: case WM_TOUCH: case WM_GESTURE:
    case WM_VSCROLL: case WM_HSCROLL: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
    case WM_POINTERWHEEL: case WM_POINTERHWHEEL: case EM_LINESCROLL: case EM_SETSCROLLPOS:
        stop("input");
    }
}

void Motion::stop(const char* reason) {
    if (std::exchange(staticMark_, false)) InvalidateRect(editor_, nullptr, FALSE);
    if (!snapshot_ && !bitmap_ && !overlay_ && !timer_) return;
    if (timer_) {
        CancelWaitableTimer(timer_);
        CloseHandle(std::exchange(timer_, nullptr));
    }
    if (overlay_) DestroyWindow(std::exchange(overlay_, nullptr));
    if (snapshot_) DeleteDC(std::exchange(snapshot_, nullptr));
    if (bitmap_ && DeleteObject(std::exchange(bitmap_, nullptr))) allocated_ = 0;
    event(reason, duration_cast<microseconds>(Clock::now() - start_).count());
    event("retained", allocated_);
    event("timer", timer_ != nullptr);
}

void Motion::deviceLost() {
    deviceLost_ = true;
    stop("device");
}

void Motion::simulateFailure(bool pressure) {
    if (pressure) {
        pressure_ = true;
        stop("pressure");
    } else if (overlay_) {
        failed_ = true;
        frame();
    }
}

bool Motion::prepare(Effect effect, NoteId target, RECT bounds, bool reverse) {
    stop("superseded");
    if (mode_ != MotionMode::full || deviceLost_ || !shown(owner_) || IsIconic(owner_)) {
        if (trace_) trace_(deviceLost_ ? "MotionDeviceLost" : mode_ != MotionMode::full ? "MotionDisabled" : "MotionHidden");
        return false;
    }
    if (std::exchange(simplify_, false)) {
        event("simplified");
        return false;
    }
    ++generation_;
    effect_ = effect;
    target_ = target;
    reverse_ = reverse;
    start_ = Clock::now();
    last_ = {};
    failed_ = false;
    bounds_ = bounds;
    width_ = bounds.right - bounds.left;
    height_ = bounds.bottom - bounds.top;
    duration_ = durations[static_cast<int>(effect)];
    dip_ = static_cast<int>(GetDpiForWindow(owner_));
    const auto size = bytes(width_, height_);
    event("estimate", size);
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (!size || std::exchange(pressure_, false) ||
        (GlobalMemoryStatusEx(&status) && (status.dwMemoryLoad >= 95 || status.ullAvailPhys < 2ull * size))) {
        event("skipped");
        return false;
    }
    BITMAPINFO info{};
    auto& header = info.bmiHeader;
    header.biSize = sizeof(header);
    header.biWidth = width_ + 1;
    header.biHeight = -height_;
    header.biPlanes = 1;
    header.biBitCount = 32;
    void* pixels{};
    snapshot_ = CreateCompatibleDC(nullptr);
    bitmap_ = CreateDIBSection(snapshot_, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    BITMAP actual{};
    if (!snapshot_ || !bitmap_ || !GetObjectW(bitmap_, sizeof(actual), &actual) ||
        !SelectObject(snapshot_, bitmap_)) {
        deviceLost();
        return false;
    }
    allocated_ = actual.bmWidthBytes * actual.bmHeight;
    event("allocated", allocated_);
    if (allocated_ != size) {
        stop("cap");
        return false;
    }
    return true;
}

void Motion::capture(Effect effect, NoteId target, const Surface& paper, const EditorDocument& doc, bool reverse) {
    if (!shown(editor_) || !prepare(effect, target, client(editor_, owner_), reverse)) return;
    RECT area{0, 0, width_, height_};
    SetDCBrushColor(snapshot_, paper.paper);
    FillRect(snapshot_, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SendMessageW(editor_, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(snapshot_), PRF_CLIENT | PRF_ERASEBKGND);
    paper.draw(editor_, doc, snapshot_);
    const bool cue = effect == Effect::locate || effect == Effect::highlight;
    SetPixelV(snapshot_, width_, 0, cue ? motionCue : motionShadow);
    event("capture", duration_cast<microseconds>(Clock::now() - start_).count());
}

void Motion::chrome(Effect effect, NoteId target, int width, HBRUSH background, bool entering) {
    RECT area{};
    GetClientRect(owner_, &area);
    if (effect != Effect::focus) area.right = width;
    if (effect != Effect::sidebar) area.bottom = MulDiv(44, GetDpiForWindow(owner_), 96);
    if (!prepare(effect, target, area, entering)) return;
    FillRect(snapshot_, &area, background);
    for (auto child = GetWindow(owner_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        if (child == editor_ || !shown(child)) continue;
        auto r = client(child, owner_);
        RECT overlap{};
        if (!IntersectRect(&overlap, &r, &area)) continue;
        const int saved = SaveDC(snapshot_);
        if (!saved) { deviceLost(); return; }
        IntersectClipRect(snapshot_, r.left, r.top, r.right, r.bottom);
        SetViewportOrgEx(snapshot_, r.left, r.top, nullptr);
        SendMessageW(child, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(snapshot_), PRF_CLIENT | PRF_ERASEBKGND);
        RestoreDC(snapshot_, saved);
    }
    SetPixelV(snapshot_, width_, 0, motionShadow);
}

// Bound work by visible display lines, including wrapped lines and a zero-width bookmark.
void Motion::ranges(TextRange range, int lineHeight) {
    count_ = 0;
    RECT area{};
    GetClientRect(editor_, &area);
    auto line = SendMessageW(editor_, EM_GETFIRSTVISIBLELINE, 0, 0);
    auto point = [&](int at) {
        POINTL p{};
        SendMessageW(editor_, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&p), at);
        return p;
    };
    const int marker = MulDiv(7, GetDpiForWindow(editor_), 96);
    for (int i = 0; i < int(lines_.size()); ++i, ++line) {
        int first = static_cast<int>(SendMessageW(editor_, EM_LINEINDEX, line, 0));
        if (first < 0 || first > range.end || (first == range.end && range.start != range.end)) break;
        int next = static_cast<int>(SendMessageW(editor_, EM_LINEINDEX, line + 1, 0));
        if (next >= 0 && next <= range.start) continue;
        auto a = point(std::max(first, range.start));
        if (a.y >= area.bottom) break;
        auto b = point(next < 0 ? range.end : std::min(next, range.end));
        if (b.y != a.y && next > first) {
            b = point(next - 1);
            b.x += marker;
        }
        const auto bottom = next < 0 ? a.y + lineHeight : point(next).y;
        RECT rect{std::min(a.x, b.x), a.y, std::max(a.x, b.x), bottom};
        rect.right = std::max(rect.right, rect.left + marker);
        if (IntersectRect(&lines_[count_], &rect, &area)) ++count_;
        if (next < 0) break;
    }
}

void Motion::mark(NoteId target, const Surface& paper, const EditorDocument& doc, TextRange range, bool highlight) {
    stop("superseded");
    if (highlight && mode_ != MotionMode::full) return;
    ranges(range, MulDiv(28 * paper.zoom, GetDpiForWindow(editor_), 9600));
    if (!count_) return;
    if (mode_ != MotionMode::full || deviceLost_) {
        staticMark_ = true;
        InvalidateRect(editor_, nullptr, FALSE);
        return;
    }
    capture(highlight ? Effect::highlight : Effect::locate, target, paper, doc);
    present(target);
}

void Motion::paintMarker() const {
    if (!staticMark_) return;
    if (auto dc = GetDC(editor_)) {
        for (int i = 0; i < count_; ++i) FrameRect(dc, &lines_[i], GetSysColorBrush(COLOR_HIGHLIGHT));
        ReleaseDC(editor_, dc);
    }
}

LRESULT CALLBACK Motion::proc(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        auto data = reinterpret_cast<CREATESTRUCTW*>(l);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(data->lpCreateParams));
    }
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        auto self = reinterpret_cast<Motion*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        PAINTSTRUCT ps{};
        auto dc = BeginPaint(window, &ps);
        if (!dc || !self->paint(dc)) self->failed_ = true;
        EndPaint(window, &ps);
        return 0;
    }
    return DefWindowProcW(window, msg, w, l);
}

void Motion::present(NoteId current) {
    if (!bitmap_ || overlay_) return;
    if (target_ != current || IsIconic(owner_)) { stop("stale"); return; }
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = overlayClass;
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) { deviceLost(); return; }
    overlay_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, overlayClass, nullptr, WS_CHILD,
                               0, 0, 0, 0, owner_, nullptr, instance, this);
    if (!overlay_) { deviceLost(); return; }
    timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                    SYNCHRONIZE | TIMER_MODIFY_STATE);
    if (!timer_) { stop("timerFailure"); return; }
    start_ = Clock::now();
    event(reverse_ ? "reverse" : "begin", duration_);
    frame();
}

// The UI thread owns the handle. Incoming messages wake the same blocking
// wait as the one-shot deadline. No callback or queued frame survives stop().
void Motion::wait(NoteId current) {
    if (!timer_) {
        MsgWaitForMultipleObjectsEx(0, nullptr, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        return;
    }
    if (current != target_ || IsIconic(owner_)) { stop("stale"); return; }
    const auto result = MsgWaitForMultipleObjectsEx(1, &timer_, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (result == WAIT_OBJECT_0) frame();
    else if (result == WAIT_FAILED) stop("timerFailure");
}

void Motion::frame() {
    const auto now = Clock::now();
    if (failed_) { deviceLost(); return; }
    const auto elapsed = duration_cast<microseconds>(now - start_).count();
    if (elapsed >= duration_ * 1000) {
        if (elapsed - duration_ * 1000 >= 16667) event("miss", (elapsed - duration_ * 1000) / 16667);
        stop("done");
        return;
    }
    if (last_ != Clock::time_point{}) {
        const auto gap = duration_cast<microseconds>(now - last_).count();
        if (gap < 16667) {
            LARGE_INTEGER remaining{};
            remaining.QuadPart = -(16667 - gap) * 10;
            if (!SetWaitableTimer(timer_, &remaining, 0, nullptr, nullptr, FALSE)) stop("timerFailure");
            return;
        }
        if (gap >= 33334) event("miss", gap / 16667 - 1);
    }
    last_ = now;
    progress_ = double(elapsed) / (duration_ * 1000);
    int x = bounds_.left, y = bounds_.top, w = width_, h = height_;
    if (effect_ == Effect::turn) {
        w = std::max(1, int(width_ * (1 - progress_)));
        if (reverse_) x += width_ - w;
    } else if (effect_ == Effect::sidebar || effect_ == Effect::focus) {
        const auto amount = reverse_ ? 1.0 : (1 - progress_);
        if (effect_ == Effect::sidebar) w = std::max(1, int(w * amount));
        else h = std::max(1, int(h * amount));
    }
    if (!SetWindowPos(overlay_, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOCOPYBITS) ||
        !RedrawWindow(overlay_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW) || failed_) {
        deviceLost();
        return;
    }
    GdiFlush();
    const auto cost = duration_cast<microseconds>(Clock::now() - now).count();
    event("paint", cost);
    if (cost > 16700 && ++slow_ >= 2) { simplify_ = true; slow_ = 0; }
    const auto next = std::min(last_ + microseconds(16667), start_ + milliseconds(duration_));
    LARGE_INTEGER due{};
    due.QuadPart = -std::max<long long>(1, duration_cast<nanoseconds>(next - Clock::now()).count() / 100);
    if (!SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) stop("timerFailure");
}

bool Motion::paint(HDC dc) const {
    RECT r{};
    GetClientRect(overlay_, &r);
    const int w = r.right, h = r.bottom;
    auto copy = [&](int x, int y, int width, int height, int sx, int sy) {
        return width <= 0 || height <= 0 || BitBlt(dc, x, y, width, height, snapshot_, sx, sy, SRCCOPY);
    };
    auto shade = [&](int x, int y, int width, int height, int alpha) {
        BLENDFUNCTION blend{AC_SRC_OVER, 0, static_cast<BYTE>(alpha), 0};
        return width <= 0 || height <= 0 ||
            GdiAlphaBlend(dc, x, y, width, height, snapshot_, width_, 0, 1, 1, blend);
    };
    const double t = progress_;
    if (effect_ == Effect::turn) {
        const int fold = std::min({w, MulDiv(76, dip_, 96), (width_ - w) / 2});
        const int flat = w - fold;
        if (!copy(reverse_ ? fold : 0, 0, flat, h, reverse_ ? width_ - flat : 0, 0)) return false;
        // Ten strips progressively compress the outgoing edge over its narrow shadow.
        for (int i = 0; i < 10; ++i) {
            const int a = fold * i / 10, b = fold * (i + 1) / 10;
            const int source = a + a * i / 10, end = b + b * (i + 1) / 10;
            const int x = reverse_ ? fold - b : flat + a;
            const int sx = reverse_ ? width_ - flat - end : flat + source;
            if (a == b) continue;
            if (!StretchBlt(dc, x, 0, b - a, h, snapshot_, sx, 0, end - source, h, SRCCOPY) ||
                !shade(x, 0, b - a, h, (i + 1) * 4)) return false;
        }
        return true;
    }
    if (effect_ == Effect::sidebar || effect_ == Effect::focus) {
        const bool side = effect_ == Effect::sidebar;
        const int visibleW = reverse_ && side ? int(t * w) : w;
        const int visibleH = reverse_ && !side ? int(t * h) : h;
        if (reverse_) {
            RECT rest{side ? visibleW : 0, side ? 0 : visibleH, w, h};
            SetDCBrushColor(dc, GetPixel(snapshot_, 0, 0));
            FillRect(dc, &rest, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        }
        return copy(0, 0, visibleW, visibleH, width_ - visibleW, height_ - visibleH);
    }
    if (effect_ == Effect::create) {
        const int offset = std::min(w, int(MulDiv(16, dip_, 96) * (1 - t) * (1 - t)));
        return copy(offset, 0, w - offset, h, 0, 0) && copy(0, 0, offset, h, 0, 0) &&
               shade(0, 0, offset, h, 30);
    }
    if (!copy(0, 0, w, h, 0, 0)) return false;
    if (effect_ == Effect::cover) return shade(int(t * w), 0, MulDiv(8, dip_, 96), h, int(40 * (1 - t)));
    for (int i = 0; i < count_; ++i) {
        const auto line = lines_[i];
        const int length = line.right - line.left;
        const int sweep = effect_ == Effect::highlight ? int(length * t) : length;
        if (!shade(line.left, line.top, sweep, line.bottom - line.top, int(120 * (1 - t)))) return false;
    }
    return true;
}
}
