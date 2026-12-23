#include "session.h"
#include "canvas.h"
#include "commands.h"
#include "theme.h"
#include "export.h"
#include "surface.h"
#include "activation.h"
#include "editor_document.h"
#include "resource.h"
#include "text.h"
#include "worker.h"
#include "panels.h"
#include "motion.h"
#include "findbar.h"
#include "library_view.h"
#include "palette.h"
#include "reader.h"
#include "toast.h"
#include "banner.h"
#include "keyboard_sheet.h"
#include "welcome.h"
#include "ui.h"
#include "uia.h"
#include "bubble.h"
#include "formatbar.h"
#include "markdown.h"
#include "shortcuts.h"
#include "slash.h"
#include "links_view.h"
#include "sheet.h"
#include "popovers.h"
#include "export_sheet.h"
#include "preferences.h"
#include "review_view.h"
#include "sort_view.h"
#include "versions_view.h"
#include "backup_runner.h"
#include "trail.h"
#include "schedule.h"
#include "settings_view.h"
#include "slips.h"
#include "study_view.h"

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <imm.h>
#include <oleacc.h>
#include <richedit.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>

namespace paperly {
namespace {
constexpr wchar_t frameClass[] = L"Paperly.Window";
constexpr UINT_PTR saveTimer = 1;
constexpr int hotkeyId = 1;
constexpr int editorId = 101;
constexpr UINT titleId = 102;
constexpr UINT statusId = 103;
constexpr std::size_t bulkText = 64 * 1024;
constexpr UINT motionTest = WM_APP + 15;
// Test profiles only: a strip that paints chrome through Canvas, for the U0 renderer measurements.
// probeMessage with wParam 0 creates it; wParam n draws n frames.
constexpr UINT probeMessage = WM_APP + 20;
constexpr UINT probeId = 104;
constexpr wchar_t probeClass[] = L"Paperly.CanvasProbe";
// chrome=new: the ⋯ menu button in the page header, and the title bar height in DIP.
constexpr UINT overflowId = 105;
constexpr int titleBand = 44, captionWidth = 46;
// chrome=new U3: the format toolbar is made after the first paint, and code chips follow the
// visible code blocks. Saving stays quiet for 400 ms; the toolbar hides after 2 s of typing.
constexpr UINT codeMessage = WM_APP + 31;
constexpr UINT welcomeMessage = WM_APP + 33;
// The toolbar is made on a timer started once the editor takes input: WM_TIMER comes after any
// pending WM_PAINT, so the first frame never waits for it, and it still fires where no paint arrives.
constexpr UINT_PTR quietTimer = 2, chromeTimer = 3, backupTimer = 4;
// U6: the daily backup starts a minute after launch, and the day is looked at again every hour.
constexpr UINT backupFirst = 60000, backupLater = 3600000;
constexpr int toolbarBand = 46, quietDelay = 400, concealAfter = 2000, typingPause = 1500;
constexpr UINT codeChipBase = 800, codeChipLimit = 32;
constexpr wchar_t recoveredCopyStatus[] = L"Copy saved. Inbox still needs attention.";

using Clock = std::chrono::steady_clock;

class Trace {
public:
    explicit Trace(Clock::time_point start) : start_(start) {
        const auto path = environment(L"PAPERLY_TRACE_FILE");
        if (!path.empty()) {
            file_.emplace(CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        }
        mark("ProcessStart", start);
    }
    bool enabled() const { return file_ && *file_; }
    void mark(const char* name) { mark(name, Clock::now()); }
    void mark(const char* name, Clock::time_point when) {
        if (!file_ || !*file_) return;
        char line[128]{};
        const int count = std::snprintf(line, sizeof(line), "%lu,%llu,%s\n",
            static_cast<unsigned long>(GetCurrentProcessId()),
            static_cast<unsigned long long>(
                std::chrono::duration_cast<std::chrono::microseconds>(when - start_).count()), name);
        if (count <= 0 || static_cast<std::size_t>(count) >= sizeof(line)) return;
        DWORD written{};
        WriteFile(file_->get(), line, static_cast<DWORD>(count), &written, nullptr);
    }
private:
    Clock::time_point start_;
    std::optional<Handle> file_;
};

const wchar_t* problemText(StoreProblem problem) {
    switch (problem) {
    case StoreProblem::busy: return L"Inbox is busy. Close the other connection and retry.";
    case StoreProblem::full: return L"Disk is full. Free space or save a copy to another drive.";
    case StoreProblem::access: return L"Inbox folder is unavailable. Check access or save a copy elsewhere.";
    case StoreProblem::conflict: return L"This note changed on disk. Save a copy to keep your edits.";
    case StoreProblem::invalid: return L"Inbox data is unreadable or requires a newer version. Use File > Restore Library.";
    default: return L"Inbox operation failed. Retry or save a copy.";
    }
}

INT_PTR CALLBACK revisionPreview(HWND dialog, UINT message, WPARAM command, LPARAM value) {
    if (message == WM_INITDIALOG) {
        const auto& text = *reinterpret_cast<const std::wstring*>(value);
        SendDlgItemMessageW(dialog, IDC_REVISION_TEXT, EM_SETLIMITTEXT, editorLimit, 0);
        SetDlgItemTextW(dialog, IDC_REVISION_TEXT, text.c_str());
        return TRUE;
    }
    if (message == WM_COMMAND && (LOWORD(command) == IDC_RESTORE_REVISION || LOWORD(command) == IDCANCEL)) {
        EndDialog(dialog, LOWORD(command));
        return TRUE;
    }
    return FALSE;
}

class App {
public:
    App(HINSTANCE instance, Activation& activation, Trace& trace, std::wstring profile, Launch launch)
        : instance_(instance), activation_(activation), trace_(trace), profile_(std::move(profile)),
          quick_(launch == Launch::quick) {}

    ~App() {
        activation_.stop();
        worker_.reset();
        if (font_) DeleteObject(font_);
        if (headingFont_) DeleteObject(headingFont_);
        if (!menusAttached_) {
            if (studyMenu_) DestroyMenu(studyMenu_);
            if (organizeMenu_) DestroyMenu(organizeMenu_);
        }
        if ((focus_ || modern()) && bar_) DestroyMenu(bar_);
        if (brush_) DeleteObject(brush_);
        if (paperBrush_) DeleteObject(paperBrush_);
        if (probeCanvas_) probeCanvas_->release();
        shutdownRenderers();
        if (richEdit_) FreeLibrary(richEdit_);
    }

    int run(int show) {
        richEdit_ = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!richEdit_) throw std::runtime_error("Windows Rich Edit is unavailable");
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&controls);
        WNDCLASSEXW frame{};
        frame.cbSize = sizeof(frame);
        frame.lpfnWndProc = windowProc;
        frame.hInstance = instance_;
        frame.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        frame.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        frame.lpszClassName = frameClass;
        if (!RegisterClassExW(&frame)) throw std::runtime_error("Could not register the Paperly window");
        preferences_ = dataDirectory(profile_) / "writing.ini";
        const auto saved = Preferences::load(preferences_);
        themeChoice_ = saved.theme;
        chrome_ = saved.modern ? ChromeStyle::modern : ChromeStyle::classic;
        toolbarOn_ = saved.toolbar;
        hideTyping_ = saved.hideToolbar;
        autoformat_ = saved.autoformat;
        newPaper_ = saved.newPaper;
        quickBook_ = saved.quickBook;
        welcomed_ = saved.welcomed;
        journal_ = saved.journal;
        autoBackup_ = saved.autoBackup;
        backupFolder_ = saved.backupFolder;
        lastBackup_ = saved.lastBackup;
        shortcut_ = saved.shortcut;
        if (!profile_.empty()) {
            Renderer renderer{};
            if (parseRenderer(environment(L"PAPERLY_RENDERER"), renderer)) preferRenderer(renderer);
            probeWanted_ = environment(L"PAPERLY_CANVAS_PROBE") == L"1";
        }
        surface_.zoom = saved.zoom;
        motionMode_ = static_cast<MotionMode>(saved.motion);
        initialQuick_ = quick_;
        const auto dpi = GetDpiForSystem();
        previousForeground_ = GetForegroundWindow();
        window_ = CreateWindowExW(0, frameClass, L"Paperly", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                  CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(quick_ ? 510 : 1050, dpi, 96),
                                  MulDiv(quick_ ? 345 : 565, dpi, 96), nullptr, nullptr, instance_, this);
        if (!window_) throw std::runtime_error("Could not open Paperly");
        restoreWindow(show);
        activation_.listen(window_);
        worker_ = std::make_unique<Worker>(window_, profile_);
        if (profile_.empty() || environment(L"PAPERLY_TEST_HOTKEY") == L"1")
            configureHotkey(modern() ? hotkeyDefault + static_cast<UINT>(shortcut_) : hotkeyDefault);
        ShowWindow(window_, show);
        UpdateWindow(window_);
        SetFocus(editor_);
        if (quick_) {
            ready(true);
            submit(Work{Operation::initialize, {}, {}, 0, 0});
        } else {
            load(0);
        }
        const auto accelerators = createAccelerators(modern());
        MSG message{};
        for (;;) {
            if (!PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                motion_.wait(note_.id);
                continue;
            }
            if (message.message == WM_QUIT) break;
            motion_.input(message.message);
            if (message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST) backup_.typing();
            if (export_.keyboard(message)) continue;
            if (findWindow_ && IsDialogMessageW(findWindow_, &message)) continue;
            if (modern() && message.message == WM_SYSKEYDOWN) {
                if (message.wParam == VK_MENU && formatBar_.concealed()) {
                    revealToolbar();
                    altReveal_ = true;
                } else if (message.wParam != VK_MENU) altReveal_ = false;
            }
            if (modern() && modernKeys(message)) continue;
            if (panels_.keyboard(message)) continue;
            if (panels_.searching() && message.message == WM_KEYDOWN && GetKeyState(VK_CONTROL) < 0 &&
                (message.wParam == 'C' || message.wParam == 'V' || message.wParam == 'X' ||
                 message.wParam == 'A' || message.wParam == 'Z' || message.wParam == 'Y')) {
                if (message.wParam == 'A') SendMessageW(GetFocus(),EM_SETSEL,0,-1);
                else { TranslateMessage(&message); DispatchMessageW(&message); }
                continue;
            }
            if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE && !composing_) {
                if (focus_) toggleFocus();
                else if (panels_.studying || panels_.drawer || panels_.hasFocus() || !panels_.query.text.empty()) {
                    panels_.dismiss();
                    resizePanels();
                    SetFocus(editor_);
                } else SetFocus(editor_);
                continue;
            }
            if (message.message == WM_KEYDOWN && message.wParam == VK_TAB && !composing_) {
                if (GetFocus() == editor_ && editable_ && GetKeyState(VK_CONTROL) >= 0 &&
                    currentStyle().role == Role::code) {
                    indent(GetKeyState(VK_SHIFT) < 0);
                    continue;
                }
                if (focus_) toggleFocus();
                if (const auto next = GetNextDlgTabItem(window_, GetFocus(), GetKeyState(VK_SHIFT) < 0)) SetFocus(next);
                continue;
            }
            if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN && GetFocus() != editor_ &&
                GetKeyState(VK_CONTROL) >= 0 && IsChild(window_, GetFocus())) {
                SendMessageW(GetFocus(), BM_CLICK, 0, 0);
                continue;
            }
            if (!accelerators || altGrLetter(message) || !TranslateAcceleratorW(window_, accelerators, &message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        if (accelerators) DestroyAcceleratorTable(accelerators);
        return static_cast<int>(message.wParam);
    }

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            const auto* data = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            auto* self = static_cast<App*>(data->lpCreateParams);
            self->window_ = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto* self = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self) return DefWindowProcW(window, message, wParam, lParam);
        try {
            return self->onMessage(message, wParam, lParam);
        } catch (...) {
            if (message == WM_CREATE) return -1;
            self->status(L"Paperly could not complete the action. Your editor text is still available.");
            return 0;
        }
    }

    static LRESULT CALLBACK editorProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                       UINT_PTR, DWORD_PTR data) {
        auto& self = *reinterpret_cast<App*>(data);
        try {
            if (!self.replacing_) self.motion_.input(message);
            if (message == WM_CHAR || message == WM_IME_COMPOSITION) self.backup_.typing();
            if (self.revision_ && !self.replacing_) if (const auto done = self.revisionInput(message, wParam, lParam)) return *done;
            switch (message) {
            case WM_PAINT: {
                // The covers go up before the control draws a line of text.
                if (self.revision_ && !self.replacing_) self.coverAnswers();
                const auto result = DefSubclassProc(window, message, wParam, lParam);
                if (!self.replacing_) {
                    self.surface_.draw(window, self.document_);
                    self.motion_.paintMarker();
                    self.updateMargin();
                    if (self.modern()) self.queueCode(false);
                }
                if (self.typingPaint_) { self.typingPaint_ = false; self.trace_.mark("TypedPaint"); }
                return result;
            }
            case WM_MOUSEWHEEL:
                if (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL) {
                    self.command(GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? zoomIn : zoomOut);
                    return 0;
                }
                [[fallthrough]];
            case WM_VSCROLL: {
                if (self.modern()) self.closePopups();
                self.trace_.mark("ScrollBegin");
                const auto result = DefSubclassProc(window, message, wParam, lParam);
                InvalidateRect(window, nullptr, FALSE);
                UpdateWindow(window);
                self.trace_.mark("ScrollEnd");
                return result;
            }
            case WM_PASTE: self.paste(); return 0;
            case WM_COPY:
            case WM_CUT: self.copySelection(message == WM_CUT); return 0;
            case WM_UNDO:
            case EM_UNDO: return self.historyStep(false);
            case EM_REDO: return self.historyStep(true);
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
                if (const auto task = self.taskUnder(lParam); task && self.editable_ && !self.composing_) {
                    // The caret stays. The button's release belongs to this click, not to a selection.
                    self.boxPressed_ = true;
                    if (GetFocus() != window) SetFocus(window);
                    self.toggleTask(task);
                    return 0;
                }
                if (message == WM_LBUTTONDBLCLK) break;
                if (self.modern() && (wParam & MK_CONTROL) && !(wParam & MK_SHIFT))
                    if (const auto* link = self.linkUnder({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)})) {
                        self.boxPressed_ = true;
                        self.openLink(link->value);
                        return 0;
                    }
                self.inlineMask_ = 0;
                self.document_.breakTyping();
                break;
            case WM_SETCURSOR:
                if (LOWORD(lParam) == HTCLIENT && self.editable_) {
                    POINT at{};
                    GetCursorPos(&at);
                    ScreenToClient(window, &at);
                    if (self.surface_.taskAt(window, self.document_, at) ||
                        (self.modern() && GetKeyState(VK_CONTROL) < 0 && self.linkUnder(at))) {
                        SetCursor(LoadCursorW(nullptr, IDC_HAND));
                        return TRUE;
                    }
                }
                break;
            case WM_LBUTTONUP:
                if (std::exchange(self.boxPressed_, false)) return 0;
                if (self.modern()) {
                    const auto result = DefSubclassProc(window, message, wParam, lParam);
                    self.mouseSelection();
                    return result;
                }
                break;
            case WM_MOUSEMOVE:
                if (self.modern()) {
                    POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                    ClientToScreen(window, &at);
                    self.pointerMoved(at);
                    self.hovered(lParam);
                }
                break;
            case WM_KILLFOCUS:
                if (self.modern()) self.closePopups();
                break;
            case WM_KEYDOWN:
                self.swallowChar_ = 0;
                if (self.modern() && self.popupKey(wParam)) return 0;
                if (self.modern() && wParam == VK_RETURN && self.fence()) {
                    // The Enter already translated into a WM_CHAR must not add a line.
                    self.swallowChar_ = VK_RETURN;
                    return 0;
                }
                if (wParam == VK_RETURN && self.modern() && self.editable_ && !self.composing_ && GetKeyState(VK_SHIFT) >= 0) {
                    const auto range = self.selection();
                    if (const auto* link = range.start == range.end ? self.document_.linkAt(range) : nullptr) {
                        self.swallowChar_ = VK_RETURN;
                        self.openLink(link->value);
                        return 0;
                    }
                }
                if (wParam >= VK_PRIOR && wParam <= VK_DOWN) {
                    self.inlineMask_ = 0;
                    self.document_.breakTyping();
                }
                if (wParam == VK_RETURN && self.modern() && self.headingEnd()) {
                    const auto result = self.nativeEdit(window, message, wParam, lParam);
                    self.plainAfterHeading();
                    return result;
                }
                if (wParam == VK_DELETE || wParam == VK_BACK || wParam == VK_RETURN) {
                    return self.nativeEdit(window, message, wParam, lParam);
                }
                break;
            case WM_CHAR:
                if (std::exchange(self.swallowChar_, 0) == wParam && wParam == VK_RETURN) return 0;
                if (wParam >= 32 && !self.replacing_) {
                    self.typingPaint_ = true;
                    self.trace_.mark("TypedInput");
                }
                if ((self.switching() || self.storingLook_) && (wParam >= 32 || wParam == VK_RETURN || wParam == VK_BACK)) {
                    if (wParam == VK_BACK) {
                        auto& queued = self.navigationInput_;
                        if (!queued.empty()) {
                            const auto last = queued.back();
                            queued.pop_back();
                            if (!queued.empty() && last >= 0xdc00 && last <= 0xdfff &&
                                queued.back() >= 0xd800 && queued.back() <= 0xdbff) queued.pop_back();
                        }
                    } else if (self.navigationInput_.size() < editorLimit) {
                        self.navigationInput_.push_back(wParam == VK_RETURN ? L'\n' : static_cast<wchar_t>(wParam));
                    }
                    self.trace_.mark("SwitchInputQueued");
                    return 0;
                }
                if (self.session_.pending() == Action::quick && !self.quick_ && (wParam >= 32 || wParam == VK_RETURN)) {
                    if (self.waitingInput_.size() < editorLimit) {
                        self.waitingInput_.push_back(wParam == VK_RETURN ? L'\n' : static_cast<wchar_t>(wParam));
                        self.status(L"Quick Note input queued while the previous note saves.");
                    }
                    return 0;
                }
                {
                    if (self.modern()) self.bubble_.hide();
                    const auto result = self.nativeEdit(window, message, wParam, lParam);
                    if (self.modern()) self.typed(wParam);
                    if (wParam >= 32 && !self.replacing_) self.trace_.mark("TypedDispatchEnd");
                    return result;
                }
            case EM_REPLACESEL:
            case WM_SETTEXT:
                return self.nativeEdit(window, message, wParam, lParam);
            case WM_IME_STARTCOMPOSITION:
                if (self.modern()) self.closePopups();
                self.document_.breakTyping();
                self.compositionSelection_ = self.selection();
                self.composing_ = true;
                break;
            case WM_IME_ENDCOMPOSITION: {
                const auto result = DefSubclassProc(window, message, wParam, lParam);
                self.composing_ = false;
                self.reconcileControl(self.compositionSelection_, self.compositionSelection_);
                if (std::exchange(self.pendingStyle_, false)) self.project();
                if (self.session_.needsFlush()) self.flush();
                return result;
            }
            }
        } catch (...) {
            self.status(L"Could not apply the edit. The editor text is still available.");
            return 0;
        }
        return DefSubclassProc(window, message, wParam, lParam);
    }

    LRESULT onMessage(UINT message, WPARAM wParam, LPARAM lParam) {
        motion_.input(message);
        if (message == findMessage_ && lParam == reinterpret_cast<LPARAM>(&find_)) {
            if (find_.Flags & FR_DIALOGTERM) {
                findWindow_ = nullptr;
                SetFocus(editor_);
            } else if (find_.Flags & FR_FINDNEXT) {
                findMatch((find_.Flags & FR_DOWN) != 0);
            }
            return 0;
        }
        if (modern()) {
            if (const auto handled = modernMessage(message, wParam, lParam)) return *handled;
        }
        switch (message) {
        case WM_CREATE: createControls(); return 0;
        case motionTest:
            if (profile_.empty()) return 0;
            if (wParam == 2) {
                RECT bounds{};
                GetWindowRect(window_, &bounds);
                SendMessageW(window_, WM_DPICHANGED, MAKELONG(144, 144), reinterpret_cast<LPARAM>(&bounds));
            } else motion_.simulateFailure(wParam != 0);
            return 0;
        case WM_MOVE:
            if (focusLayout_) break;
            [[fallthrough]];
        case WM_ENTERSIZEMOVE:
        case WM_ENTERMENULOOP:
        case WM_CANCELMODE:
            motion_.stop("interrupt");
            break;
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) motion_.stop("inactive");
            break;
        case WM_SIZE:
            if (!focusLayout_ || wParam == SIZE_MINIMIZED) motion_.stop(wParam == SIZE_MINIMIZED ? "minimize" : "resize");
            if (editor_ && wParam != SIZE_MINIMIZED) {
                const auto anchor = topAnchor(editor_);
                layout();
                restoreAnchor(editor_, anchor);
            }
            return 0;
        case WM_INITMENUPOPUP: updateMenus(); break;
        case WM_GETMINMAXINFO: {
            auto* dimensions = reinterpret_cast<MINMAXINFO*>(lParam);
            dimensions->ptMinTrackSize = {dip(320), dip(quick_ ? 245 : 300)};
            return 0;
        }
        case WM_DPICHANGED: {
            motion_.stop("dpi");
            const auto anchor = topAnchor(editor_);
            const auto* bounds = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(window_, nullptr, bounds->left, bounds->top, bounds->right - bounds->left,
                         bounds->bottom - bounds->top, SWP_NOZORDER | SWP_NOACTIVATE);
            fonts();
            layout();
            project();
            restoreAnchor(editor_, anchor);
            return 0;
        }
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
            motion_.settings(motionMode_);
            if (editor_) palette();
            return 0;
        case WM_CTLCOLORSTATIC: {
            const auto dc = reinterpret_cast<HDC>(wParam);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, reinterpret_cast<HWND>(lParam) == title_ ? ink_ : secondaryInk_);
            return reinterpret_cast<LRESULT>(brush_);
        }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(window_, &paint);
            if (brush_) FillRect(dc, &paint.rcPaint, brush_);
            EndPaint(window_, &paint);
            if (!painted_) {
                painted_ = true;
                trace_.mark("ShellPainted");
            }
            return 0;
        }
        case WM_SETFOCUS: if (editor_) SetFocus(editor_); return 0;
        case WM_TIMER:
            if (wParam == saveTimer) {
                KillTimer(window_, saveTimer);
                flush();
            }
            return 0;
        case WM_CLOSE: closeWindow(); return 0;
        case WM_DESTROY:
            motion_.stop("shutdown");
            saveWindow();
            KillTimer(window_, saveTimer);
            KillTimer(window_, backupTimer);
            backup_.stop();
            UnregisterHotKey(window_, hotkeyId);
            activation_.stop();
            PostQuitMessage(0);
            return 0;
        case marginMessage:
            marginQueued_ = false;
            panels_.margin(editor_,document_,!focus_ && !quick_ && (GetWindowLongW(editor_,GWL_STYLE) & WS_VISIBLE),font_);
            return 0;
        case pageMessage:
            if (panels_.receive()) trace_.mark("LibraryPageApplied");
            return 0;
        case scanMessage: panels_.progress(wParam,lParam); return 0;
        case WM_COMMAND:
            if (LOWORD(wParam) != editorId && (!HIWORD(wParam) || HIWORD(wParam) == LBN_DBLCLK ||
                HIWORD(wParam) == CBN_SELCHANGE || HIWORD(wParam) == EN_CHANGE)) motion_.stop("command");
            if (panels_.command(LOWORD(wParam),HIWORD(wParam))) {
                if (LOWORD(wParam) == booksBox && HIWORD(wParam) == CBN_SELCHANGE && panels_.left) {
                    const auto now = Clock::now();
                    if (now - lastBook_ > std::chrono::milliseconds(250)) {
                        motion_.chrome(Effect::cover, note_.id, panels_.left, brush_, true);
                        motion_.present(note_.id);
                    }
                    lastBook_ = now;
                }
                return 0;
            }
            if (LOWORD(wParam) == resultsList || LOWORD(wParam) == marksList) {
                if (HIWORD(wParam) == LBN_DBLCLK) command(LOWORD(wParam) == resultsList ? openHit : gotoMark);
                return 0;
            }
            if (LOWORD(wParam) == editorId && HIWORD(wParam) == EN_CHANGE && !replacing_ && !composing_) {
                if (nativeEditing_) nativeChanged_ = true;
                else reconcileControl({-1, -1}, selection());
            }
            if (LOWORD(wParam) == editorId && HIWORD(wParam) == EN_MAXTEXT) {
                status(L"Note size limit reached. Start a Quick Note for more text.");
            }
            command(LOWORD(wParam));
            return 0;
        case WM_HOTKEY:
        case activationMessage:
            // A sheet gives way to Quick Note: cancel it, then come back once its loop has ended.
            if (auto* sheet = Sheet::current(); sheet && sheet->dismiss()) {
                PostMessageW(window_, message, wParam, lParam);
                return 0;
            }
            if (message == WM_HOTKEY || static_cast<Launch>(wParam) == Launch::quick) closePages();
            activate(message == WM_HOTKEY ? Launch::quick : static_cast<Launch>(wParam));
            return 0;
        case storageMessage: complete(worker_->receive()); return 0;
        case reviewMessage: reviewsFailed(worker_->failedReviews()); return 0;
        case probeMessage:
            if (!wParam) createProbe();
            else if (probe_) for (WPARAM i = 0; i < wParam && i < 1000; ++i) repaintProbe();
            return 0;
        }
        return DefWindowProcW(window_, message, wParam, lParam);
    }

    HWND control(const wchar_t* kind, const wchar_t* text, DWORD style, UINT id) const {
        const auto child = CreateWindowExW(0, kind, text, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | style, 0, 0, 0, 0,
                                           window_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance_, nullptr);
        if (!child) throw std::runtime_error("Could not create a window control");
        return child;
    }

    void createControls() {
        const auto menus = buildClassicMenus();
        bar_ = menus.bar;
        hotkeys_ = menus.hotkey;
        libraryMenu_ = menus.library;
        organizeMenu_ = menus.organize;
        studyMenu_ = menus.study;
        viewMenu_ = menus.view;
        motionMenu_ = menus.motion;
        formatMenu_ = menus.format;
        CheckMenuRadioItem(viewMenu_, systemTheme, darkTheme, themeChoice_, MF_BYCOMMAND);
        if (!modern()) SetMenu(window_, bar_);

        title_ = control(L"STATIC", L"Inbox", SS_LEFTNOWORDWRAP | SS_ENDELLIPSIS, titleId);
        status_ = control(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, statusId);
        inbox_ = control(L"BUTTON", L"Library", BS_PUSHBUTTON | WS_TABSTOP, inboxCommand);
        quickButton_ = control(L"BUTTON", L"New", BS_PUSHBUTTON | WS_TABSTOP, quickCommand);
        done_ = control(L"BUTTON", L"Done", BS_PUSHBUTTON | WS_TABSTOP, doneCommand);
        retry_ = control(L"BUTTON", L"Retry", BS_PUSHBUTTON | WS_TABSTOP, retryCommand);
        copyFile_ = control(L"BUTTON", L"Save Copy", BS_PUSHBUTTON | WS_TABSTOP, copyFileCommand);
        findButton_ = control(L"BUTTON", L"Find", BS_PUSHBUTTON | WS_TABSTOP, findCommand);
        moreButton_ = control(L"BUTTON", L"Format", BS_PUSHBUTTON | WS_TABSTOP, moreCommand);
        studyButton_ = control(L"BUTTON", L"Study", BS_PUSHBUTTON | WS_TABSTOP, studyPanel);
        editor_ = control(MSFTEDIT_CLASS, L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL | WS_VSCROLL | WS_TABSTOP, editorId);
        motion_.attach(window_, editor_, trace_.enabled() ? Motion::Trace([this](const char* s) { trace_.mark(s); }) : Motion::Trace{});
        motion_.settings(motionMode_);
        nameControl(editor_, L"Note text");
        // The native status name follows its text so screen readers can announce transitions.
        SendMessageW(editor_, EM_SETTEXTMODE, TM_RICHTEXT | TM_MULTILEVELUNDO | TM_MULTICODEPAGE, 0);
        SendMessageW(editor_, EM_SETUNDOLIMIT, 0, 0);
        SendMessageW(editor_, EM_EXLIMITTEXT, 0, editorLimit);
        SendMessageW(editor_, EM_SETEVENTMASK, 0, modern() ? ENM_CHANGE | ENM_SELCHANGE : ENM_CHANGE);
        SetWindowSubclass(editor_, editorProc, 1, reinterpret_cast<DWORD_PTR>(this));
        if (modern()) createChrome();
        note_.draft = newToken();
        document_.reset();
        setMode();
        SendMessageW(editor_, EM_SETZOOM, surface_.zoom, 100);
        fonts();
        palette();
        enableEditing(quick_);
        errorActions(false);
        status(quick_ ? newStatus().c_str() : L"Opening Inbox…");
    }

    int dip(int value) const {
        const auto dpi = GetDpiForWindow(window_);
        return MulDiv(value, dpi ? static_cast<int>(dpi) : 96, 96);
    }

    int preference(const wchar_t* name, int fallback) const {
        return static_cast<int>(GetPrivateProfileIntW(L"Editor", name, fallback, preferences_.c_str()));
    }

    void restoreWindow(int& show) {
        const auto section = initialQuick_ ? L"Quick" : L"Normal";
        const auto read = [&](const wchar_t* key) {
            return static_cast<int>(GetPrivateProfileIntW(section, key, 0, preferences_.c_str()));
        };
        if (!read(L"width")) return;
        POINT origin{read(L"x"), read(L"y")};
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (!GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        const auto area = monitor.rcWork;
        // Move first to obtain the target monitor's current DPI.
        SetWindowPos(window_, nullptr, std::clamp(origin.x, area.left, area.right - 1),
                     std::clamp(origin.y, area.top, area.bottom - 1), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        const LONG width = std::min<LONG>(area.right - area.left, dip(std::clamp(read(L"width"), 320, 10000)));
        const LONG height = std::min<LONG>(area.bottom - area.top, dip(std::clamp(read(L"height"), 245, 10000)));
        SetWindowPos(window_, nullptr, std::clamp(origin.x, area.left, area.right - width),
                     std::clamp(origin.y, area.top, area.bottom - height), width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        if (read(L"maximized") && (show == SW_SHOWNORMAL || show == SW_SHOW)) show = SW_SHOWMAXIMIZED;
    }

    Preferences currentPreferences() const {
        Preferences p;
        p.theme = themeChoice_;
        p.motion = static_cast<int>(motionMode_);
        p.zoom = surface_.zoom;
        p.modern = modern();
        p.toolbar = toolbarOn_;
        p.hideToolbar = hideTyping_;
        p.autoformat = autoformat_;
        p.newPaper = newPaper_;
        p.quickBook = quickBook_;
        p.welcomed = welcomed_;
        p.journal = journal_;
        p.autoBackup = autoBackup_;
        p.backupFolder = backupFolder_;
        p.lastBackup = lastBackup_;
        p.shortcut = shortcut_;
        return p;
    }

    void savePreferences() const { currentPreferences().save(preferences_); }

    void saveWindow() const {
        const auto section = initialQuick_ ? L"Quick" : L"Normal";
        const auto write = [&](const wchar_t* group, const wchar_t* key, int value) {
            WritePrivateProfileStringW(group, key, std::to_wstring(value).c_str(), preferences_.c_str());
        };
        savePreferences();
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (!GetWindowPlacement(window_, &placement)) return;
        const auto r = placement.rcNormalPosition;
        const auto dpi = GetDpiForWindow(window_);
        write(section, L"x", r.left);
        write(section, L"y", r.top);
        write(section, L"width", MulDiv(r.right - r.left, 96, dpi));
        write(section, L"height", MulDiv(r.bottom - r.top, 96, dpi));
        write(section, L"maximized", placement.showCmd == SW_SHOWMAXIMIZED);
    }

    void project(std::size_t first = 0, std::size_t last = SIZE_MAX) {
        if (composing_) { pendingStyle_ = true; return; }
        const auto previous = std::exchange(replacing_, true);
        surface_.project(editor_, document_, first, last, std::exchange(fresh_, false));
        replacing_ = previous;
    }

    void fonts() {
        const auto old = font_;
        const auto oldHeading = headingFont_;
        font_ = CreateFontW(-dip(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        headingFont_ = CreateFontW(-dip(22), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                   0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        for (const auto child : {status_, inbox_, quickButton_, done_, retry_, copyFile_, findButton_, moreButton_, studyButton_}) {
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        }
        SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(headingFont_), TRUE);
        panels_.font(font_);
        if (modern()) {
            chromeFonts_.create(GetDpiForWindow(window_));
            SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(chromeFonts_.heading), TRUE);
            SendMessageW(status_, WM_SETFONT, reinterpret_cast<WPARAM>(chromeFonts_.meta), TRUE);
            restyleChrome();
        }
        if (old) DeleteObject(old);
        if (oldHeading) DeleteObject(oldHeading);
    }

    void palette(bool apply = true) {
        theme_ = Theme::resolve(detectScheme(static_cast<ThemeChoice>(themeChoice_ - systemTheme)), chrome_);
        surface_.resolve(appearance_.value_or(defaults_), theme_);
        ink_ = surface_.ink;
        secondaryInk_ = theme_.chromeSecondary;
        if (brush_) DeleteObject(brush_);
        brush_ = CreateSolidBrush(theme_.chrome);
        const BOOL dark = theme_.dark();
        DwmSetWindowAttribute(window_, 20, &dark, sizeof(dark));
        SendMessageW(editor_, EM_SETBKGNDCOLOR, 0, surface_.paper);
        if (apply) project();
        updateMenus();
        if (modern()) {
            restyleChrome();
            formatBar_.paper(paperLabel());
            const bool study = paperPreset() == 2;
            if (study != studyLayout_) {
                studyLayout_ = study;
                layout();
            }
        }
        InvalidateRect(window_, nullptr, TRUE);
        if (probe_) InvalidateRect(probe_, nullptr, FALSE);
    }

    CommandState commandState() const {
        CommandState state{quick_, conflict_};
        if (editor_ && !document_.styles().empty()) {
            const auto style = currentStyle();
            state.canNest = nests(style.role) && style.depth < 6;
            state.canUnnest = style.depth != 0;
            state.inCode = style.role == Role::code;
            state.inTask = style.role == Role::task;
            const auto range = selection();
            state.selection = range.start != range.end;
            state.inLink = linked(range);
        }
        return state;
    }

    BlockStyle currentStyle() const {
        return document_.styles()[document_.blockAt(selection().start)];
    }

    void updateMenus() {
        if (!editor_ || document_.styles().empty()) return;
        const auto& value = surface_.appearance;
        const auto check = [](HMENU menu, UINT id, bool checked) {
            CheckMenuItem(menu, id, MF_BYCOMMAND | (checked ? MF_CHECKED : MF_UNCHECKED));
        };
        CheckMenuRadioItem(viewMenu_, systemTheme, darkTheme, themeChoice_, MF_BYCOMMAND);
        CheckMenuRadioItem(motionMenu_, motionBase, motionBase + 3, motionBase + static_cast<UINT>(motionMode_), MF_BYCOMMAND);
        constexpr UINT faceCommands[]{readingFont, writingFont, codeFont, personalFont};
        CheckMenuRadioItem(viewMenu_, readingFont, personalFont, faceCommands[static_cast<UINT>(value.face)], MF_BYCOMMAND);
        check(viewMenu_, ruledPaper, value.ruled);
        check(viewMenu_, wordWrap, wrapped_);
        check(viewMenu_, cursiveTitle, value.cursive);
        check(viewMenu_, inheritCommand, !appearance_);
        check(viewMenu_, focusCommand, focus_);
        const auto label = surface_.substituted ? L"&Personal font... (missing, using Segoe UI)" : L"&Personal font...";
        ModifyMenuW(viewMenu_, personalFont, MF_BYCOMMAND | MF_STRING |
                    (value.face == Face::personal ? MF_CHECKED : 0), personalFont, label);
        const auto zoom = L"Reset &zoom (" + std::to_wstring(surface_.zoom) + L"%)\tCtrl+0";
        ModifyMenuW(viewMenu_, zoomReset, MF_BYCOMMAND | MF_STRING, zoomReset, zoom.c_str());
        const auto style = currentStyle();
        // The classic menu has no Checklist: a task leaves its styles unchecked.
        if (style.role == Role::task) for (UINT i = roleBase; i < checklistCommand; ++i) check(formatMenu_, i, false);
        else CheckMenuRadioItem(formatMenu_, roleBase, roleBase + 6, roleBase + static_cast<UINT>(style.role), MF_BYCOMMAND);
        CheckMenuRadioItem(formatMenu_, alignBase, alignBase + 3, alignBase + static_cast<UINT>(style.alignment), MF_BYCOMMAND);
        const auto inks = GetSubMenu(formatMenu_, GetMenuItemCount(formatMenu_) - 1);
        CheckMenuRadioItem(inks, inkBase, inkBase + 3, inkBase + static_cast<UINT>(value.ink), MF_BYCOMMAND);
        for (UINT i = 0; i < 3; ++i) {
            const auto range = selection();
            check(formatMenu_, italicCommand + i, range.start == range.end ? (inlineMask_ & (1u << i)) != 0 :
                  document_.marked(range, static_cast<SpanKind>(i)));
        }
        enableCommands(formatMenu_, commandState());
        if (paperPopup_) {
            const int preset = paperPreset();
            for (UINT i = 0; i < 4; ++i) CheckMenuItem(paperPopup_, paperBase + i, MF_BYCOMMAND | MF_UNCHECKED);
            if (preset >= 0)
                CheckMenuRadioItem(paperPopup_, paperBase, paperBase + 3, paperBase + static_cast<UINT>(preset), MF_BYCOMMAND);
            CheckMenuRadioItem(inkPopup_, inkBase, inkBase + 3, inkBase + static_cast<UINT>(value.ink), MF_BYCOMMAND);
            check(paperPopup_, inheritCommand, !appearance_);
            ModifyMenuW(paperPopup_, personalFont, MF_BYCOMMAND | MF_STRING | (value.face == Face::personal ? MF_CHECKED : 0),
                        personalFont, surface_.substituted ? L"Custom &font... (missing, using Segoe UI)" : L"Custom &font...");
            check(viewMenu_, toolbarCommand, toolbarOn_);
            check(viewMenu_, hideToolbarCommand, hideTyping_);
            check(viewMenu_, autoformatCommand, autoformat_);
        }
    }

    void toggleFocus() {
        if (composing_) return;
        const auto anchor = topAnchor(editor_);
        if (!focus_) motion_.chrome(Effect::focus, note_.id, 0, brush_, false);
        focusLayout_ = true;
        focus_ = !focus_;
        if (!modern()) {
            SetMenu(window_, focus_ ? nullptr : bar_);
            DrawMenuBar(window_);
        }
        layout();
        restoreAnchor(editor_, anchor);
        SetFocus(editor_);
        focusLayout_ = false;
        if (!focus_) motion_.chrome(Effect::focus, note_.id, 0, brush_, true);
        motion_.present(note_.id);
    }

    void updateMargin() {
        if (marginQueued_ || (document_.annotations().empty() && !hadMarks_)) return;
        hadMarks_ = !document_.annotations().empty();
        marginQueued_ = PostMessageW(window_,marginMessage,0,0) != FALSE;
    }

    void resizePanels() {
        const auto anchor = topAnchor(editor_);
        layout();
        restoreAnchor(editor_,anchor);
        InvalidateRect(window_,nullptr,TRUE);
    }

    void layout() {
        if (!editor_) return;
        if (errorButtons_) panels_.studying = panels_.drawer = false;
        if (modern()) {
            layoutModern();
            return;
        }
        RECT area{};
        GetClientRect(window_, &area);
        const int height = area.bottom;
        panels_.layout(area.right,height,!quick_ && !focus_);
        const int width = area.right - panels_.left - panels_.right;
        const bool overlay = (panels_.left || panels_.right) && width < dip(310);
        ShowWindow(editor_,overlay ? SW_HIDE : SW_SHOWNA);
        const bool compact = width < dip(540);
        const int gutter = std::max(dip(compact ? 8 : 24), (width - dip(760)) / 2);
        const int margin = panels_.left + (!quick_ && !focus_ ? std::max(gutter,dip(23)) : gutter);
        updateMargin();
        const int right = panels_.left + width - gutter;
        const int buttonTop = dip(7);
        const int buttonHeight = dip(30);
        const int action = dip(compact ? 75 : 100);
        const int button = dip(compact ? 70 : 80);
        const auto visible = [overlay](HWND child, bool show) { ShowWindow(child, (show && !overlay) ? SW_SHOWNA : SW_HIDE); };
        visible(title_, !focus_ && !compact);
        visible(inbox_, !focus_ && !quick_);
        visible(quickButton_, !focus_ && !quick_);
        visible(done_, !focus_ && quick_);
        visible(findButton_, !focus_);
        visible(moreButton_, !focus_);
        visible(status_, !focus_ || errorButtons_);
        const bool studyVisible = !quick_ && width >= dip(405);
        visible(studyButton_,!focus_ && studyVisible);
        const int left = right - action - (quick_ ? 2 : 3) * button - (studyVisible ? dip(90) : 0);
        MoveWindow(studyButton_,left + button,buttonTop,dip(86),buttonHeight,TRUE);
        MoveWindow(title_, margin, dip(8), std::max(0, left - margin - dip(8)), dip(30), TRUE);
        MoveWindow(inbox_, left, buttonTop, button - dip(4), buttonHeight, TRUE);
        MoveWindow(findButton_, right - action - 2 * button, buttonTop, button - dip(4), buttonHeight, TRUE);
        MoveWindow(moreButton_, right - action - button, buttonTop, button - dip(4), buttonHeight, TRUE);
        for (auto child : {quickButton_, done_})
            MoveWindow(child, right - action, buttonTop, action, buttonHeight, TRUE);
        const int top = dip(focus_ ? 8 : 44);
        const int footer = height - dip(focus_ && !errorButtons_ ? 4 : errorButtons_ && compact ? 84 : 44);
        MoveWindow(editor_, margin, top, std::max(0, right - margin), std::max(0, footer - top - dip(4)), TRUE);
        const int errorSpace = errorButtons_ && !compact ? dip(182) : 0;
        MoveWindow(status_, margin, footer, std::max(0, right - margin - errorSpace), dip(42), TRUE);
        MoveWindow(retry_, right - dip(166), height - dip(40), dip(68), buttonHeight, TRUE);
        MoveWindow(copyFile_, right - dip(90), height - dip(40), dip(90), buttonHeight, TRUE);
        if (probe_) SetWindowPos(probe_, HWND_TOP, 0, std::max(0, height - dip(124)), dip(360), dip(124), SWP_NOACTIVATE);
    }

    // ---- chrome=new (U1, U2) ----------------------------------------------------------------
    bool modern() const { return chrome_ == ChromeStyle::modern; }

    void createChrome() {
        chromeFonts_.create(GetDpiForWindow(window_));
        panels_.navigation = false;
        panels_.query.details = panels_.query.counts = true;
        searchPill_.create(window_, paletteCommand, ButtonLook::pill, L"Search notes, notebooks and commands", Icon::search,
                           L"Search notes, notebooks and commands", L"Ctrl K");
        overflow_.create(window_, overflowId, ButtonLook::icon, L"More commands", Icon::more, {}, L"Alt");
        formatLook_.adopt(moreButton_, ButtonLook::quiet);
        studyLook_.adopt(studyButton_, ButtonLook::quiet);
        doneLook_.adopt(done_, ButtonLook::primary, Icon::check, L"Ctrl+Enter");
        retryLook_.adopt(retry_, ButtonLook::quiet);
        copyLook_.adopt(copyFile_, ButtonLook::quiet);
        findBar_.create(window_, theme_, chromeFonts_, FindBar::Host{
            [this](bool forward, bool typing) { findFromBar(forward, typing); },
            [this] {
                layout();
                if (IsWindowVisible(editor_)) SetFocus(editor_);
            }});
        toast_.create(window_, theme_, chromeFonts_);
        // Here Ctrl+V formats Markdown, so the menu names both ways to paste.
        const auto edit = GetSubMenu(bar_, 1);
        ModifyMenuW(edit, pasteCommand, MF_BYCOMMAND | MF_STRING, pasteCommand, L"&Paste\tCtrl+V");
        InsertMenuW(edit, pasteCode, MF_BYCOMMAND | MF_STRING, pastePlain, menuText(*lookupCommand(pastePlain)).c_str());
        buildPaperMenu();
        // The library and the palette are made when first needed, so Quick Note starts as fast as classic.
        ShowWindow(searchPill_.handle(), SW_SHOWNA);
        ShowWindow(overflow_.handle(), SW_SHOWNA);
    }

    void ensureLibrary() {
        if (library_.handle() || quick_) return;
        library_.create(window_, panels_, theme_, chromeFonts_, LibraryView::Host{
            [this](UINT id) { command(id); },
            [this](const char* mark) { trace_.mark(mark); },
            [this](NoteId note, const std::string& title) { renameFromList(note, title); },
            [this](NoteId book, const std::string& name) { nameBookFromList(book, name); },
            [this](NoteId note, NoteId book) { moveFromList(note, book); },
            [this](bool focus) { openReview(focus); }});
        panels_.above = library_.handle();
        library_.update();
    }

    void ensurePalette() {
        if (palette_.created()) return;
        reader_.start(window_, preferences_.parent_path());
        palette_.create(window_, reader_, theme_, chromeFonts_, Palette::Host{
            [this](const Hit& hit) { openFromPalette(hit); },
            [this](UINT id) { command(id); },
            [this](NoteId id) { openNotebook(id); },
            [this] {
                auto state = commandState();
                state.modern = true;
                return state;
            },
            [this](const char* mark) { trace_.mark(mark); },
            [this] { paletteClosed(); }});
    }

    void restyleChrome() {
        if (paperBrush_) DeleteObject(paperBrush_);
        paperBrush_ = CreateSolidBrush(surface_.paper);
        library_.restyle();
        palette_.restyle();
        settings_.restyle();
        study_.restyle();
        slips_.restyle();
        revisionBar_.restyle();
        review_.restyle();
        sort_.restyle();
        versions_.restyle();
        findBar_.restyle();
        toast_.restyle();
        banner_.restyle();
        formatBar_.restyle();
        bubble_.restyle();
        slash_.restyle();
        linkMenu_.restyle();
        switcher_.restyle();
        backlinks_.restyle(surface_.paper);
        chipCanvas_.release();
        for (const auto& chip : codeChips_) InvalidateRect(chip.button, nullptr, FALSE);
        for (UINT id = firstMarker; id < firstMarker + 128; ++id)
            if (const auto marker = GetDlgItem(window_, static_cast<int>(id))) InvalidateRect(marker, nullptr, FALSE);
        for (auto* button : {&searchPill_, &overflow_, &formatLook_, &studyLook_, &doneLook_, &retryLook_, &copyLook_,
                             &quickBookLook_, &pinLook_, &openLook_})
            if (button->handle()) InvalidateRect(button->handle(), nullptr, FALSE);
    }

    // Quick Note has only Close: it is one sheet of paper, not a window to manage.
    int firstCaption() const { return quick_ ? 2 : 0; }

    RECT captionButton(int index) const {
        RECT client{};
        GetClientRect(window_, &client);
        const int x = client.right - (3 - index) * dip(captionWidth);
        return {x, 0, x + dip(captionWidth), dip(titleBand)};
    }

    int frameThickness() const {
        const auto dpi = GetDpiForWindow(window_);
        return GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    }

    void invalidateTitle() {
        RECT client{};
        GetClientRect(window_, &client);
        client.bottom = dip(titleBand);
        InvalidateRect(window_, &client, FALSE);
    }

    std::optional<LRESULT> modernMessage(UINT message, WPARAM wParam, LPARAM lParam) {
        switch (message) {
        case WM_NCCALCSIZE: {
            if (!wParam) return std::nullopt;
            // Keep the side and bottom borders; the client area takes the caption.
            auto& sizes = *reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
            const auto top = sizes.rgrc[0].top;
            DefWindowProcW(window_, message, wParam, lParam);
            sizes.rgrc[0].top = top + (IsZoomed(window_) ? frameThickness() : 0);
            return 0;
        }
        case WM_NCHITTEST: {
            const auto hit = DefWindowProcW(window_, message, wParam, lParam);
            if (hit != HTCLIENT) return hit;
            POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(window_, &at);
            if (!IsZoomed(window_) && at.y >= 0 && at.y < frameThickness()) return HTTOP;
            if (at.y >= dip(titleBand)) return HTCLIENT;
            constexpr LRESULT codes[]{HTMINBUTTON, HTMAXBUTTON, HTCLOSE};
            for (int i = firstCaption(); i < 3; ++i) {
                const auto box = captionButton(i);
                if (PtInRect(&box, at)) return codes[i];
            }
            return HTCAPTION;
        }
        case WM_NCMOUSEMOVE: {
            pointerMoved({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            const int hot = wParam == HTMINBUTTON || wParam == HTMAXBUTTON || wParam == HTCLOSE ? static_cast<int>(wParam) : 0;
            if (hot != captionHot_) {
                captionHot_ = hot;
                if (!hot) captionDown_ = 0;
                invalidateTitle();
            }
            if (!ncTracking_) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE | TME_NONCLIENT, window_, 0};
                ncTracking_ = TrackMouseEvent(&track) != FALSE;
            }
            if (hot) return 0;
            return std::nullopt;
        }
        case WM_NCMOUSELEAVE:
            ncTracking_ = false;
            if (captionHot_ || captionDown_) {
                captionHot_ = captionDown_ = 0;
                invalidateTitle();
            }
            return 0;
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (wParam == HTMINBUTTON || wParam == HTMAXBUTTON || wParam == HTCLOSE) {
                captionDown_ = static_cast<int>(wParam);
                invalidateTitle();
                return 0;
            }
            return std::nullopt;
        case WM_NCLBUTTONUP:
            if (wParam == HTMINBUTTON || wParam == HTMAXBUTTON || wParam == HTCLOSE) {
                const bool pressed = captionDown_ == static_cast<int>(wParam);
                captionDown_ = 0;
                invalidateTitle();
                if (!pressed) return 0;
                const WPARAM command = wParam == HTCLOSE ? SC_CLOSE : wParam == HTMINBUTTON ? SC_MINIMIZE :
                                       IsZoomed(window_) ? SC_RESTORE : SC_MAXIMIZE;
                PostMessageW(window_, WM_SYSCOMMAND, command, 0);
                return 0;
            }
            return std::nullopt;
        case WM_NCACTIVATE:
            active_ = wParam != FALSE;
            invalidateTitle();
            return DefWindowProcW(window_, message, wParam, -1);
        case WM_SYSCOMMAND:
            // Alt or F10 alone: there is no menu bar, so open the command list. An Alt press that
            // brought back a hidden toolbar does only that.
            if ((wParam & 0xFFF0) == SC_KEYMENU && lParam == 0) {
                if (std::exchange(altReveal_, false)) return 0;
                command(commandPalette);
                return 0;
            }
            return std::nullopt;
        case codeMessage: updateCodeChips(); return 0;
        case backupMessage: backedUp(); return 0;
        case WM_NOTIFY: {
            const auto& header = *reinterpret_cast<const NMHDR*>(lParam);
            if (header.hwndFrom == editor_ && header.code == EN_SELCHANGE) selectionChanged();
            return std::nullopt;
        }
        case WM_TIMER:
            if (wParam == chromeTimer) {
                KillTimer(window_, chromeTimer);
                ensureQuickChrome();
                if (toolbarOn_) ensureFormatBar();
                return 0;
            }
            if (wParam == backupTimer) {
                backUpToday();
                return 0;
            }
            if (wParam != quietTimer) return std::nullopt;
            KillTimer(window_, quietTimer);
            quietArmed_ = false;
            if (!errorButtons_ && (session_.dirty() || failedSave_)) status(L"Saving\u2026", false);
            return 0;
        case WM_MOUSEMOVE: {
            POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ClientToScreen(window_, &at);
            pointerMoved(at);
            if (hoverBlock_ != SIZE_MAX) {
                hoverBlock_ = SIZE_MAX;
                queueCode(true);
            }
            break;
        }
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) closePopups();
            else if (!quick_ && worker_ && library_.handle()) {
                // Questions fall due at midnight.
                auto today = dayStart(0, std::time(nullptr));
                if (!dueDay_.empty() && dueDay_ != today && !panels_.blocked) panels_.refresh();
                dueDay_ = std::move(today);
            }
            return std::nullopt;
        case WM_MOVE:
        case WM_SIZE:
        case WM_ENTERSIZEMOVE:
            closePopups();
            if (auto* sheet = Sheet::current(); sheet && message != WM_ENTERSIZEMOVE) sheet->follow();
            return std::nullopt;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(window_, &paint);
            RECT client{};
            GetClientRect(window_, &client);
            if (brush_) FillRect(dc, &paint.rcPaint, brush_);
            RECT page{pageLeft_, dip(titleBand), client.right, client.bottom};
            RECT dirty{};
            if (paperBrush_ && IntersectRect(&dirty, &page, &paint.rcPaint)) FillRect(dc, &dirty, paperBrush_);
            if (marginRule_.right > marginRule_.left && IntersectRect(&dirty, &marginRule_, &paint.rcPaint)) {
                SetDCBrushColor(dc, mix(theme_[Token::rule], theme_[Token::ink], 40));
                FillRect(dc, &dirty, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            }
            if (paint.rcPaint.top < dip(titleBand)) paintTitle(dc);
            if (savedMark_.right > savedMark_.left && IntersectRect(&dirty, &savedMark_, &paint.rcPaint) &&
                titleCanvas_.begin({savedMark_.right - savedMark_.left, savedMark_.bottom - savedMark_.top}, surface_.paper)) {
                titleCanvas_.icon(Icon::check, 0, 0, savedMark_.right - savedMark_.left,
                                  theme_.contrast() ? theme_[Token::ink] : theme_[Token::success]);
                titleCanvas_.end(dc, {savedMark_.left, savedMark_.top});
            }
            EndPaint(window_, &paint);
            if (!painted_) {
                painted_ = true;
                trace_.mark("ShellPainted");
            }
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            const auto dc = reinterpret_cast<HDC>(wParam);
            SetBkMode(dc, TRANSPARENT);
            SetBkColor(dc, surface_.paper);
            SetTextColor(dc, reinterpret_cast<HWND>(lParam) == title_ ? ink_ : theme_[Token::inkSecondary]);
            return reinterpret_cast<LRESULT>(paperBrush_ ? paperBrush_ : brush_);
        }
        case WM_CTLCOLORBTN:
            return reinterpret_cast<LRESULT>(reinterpret_cast<HWND>(lParam) == searchPill_.handle() || !paperBrush_ ||
                                             (lParam && (reinterpret_cast<HWND>(lParam) == quickBookLook_.handle() ||
                                                         reinterpret_cast<HWND>(lParam) == pinLook_.handle())) ?
                                             brush_ : paperBrush_);
        case WM_DRAWITEM: {
            const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            for (auto* button : {&searchPill_, &overflow_, &formatLook_, &studyLook_, &doneLook_, &retryLook_, &copyLook_,
                                 &quickBookLook_, &pinLook_, &openLook_})
                if (button->draw(item, theme_, chromeFonts_)) return TRUE;
            if (slips_.draw(item, theme_, chromeFonts_)) return TRUE;
            if (item.CtlID >= firstMarker && item.CtlID < firstMarker + 128) {
                drawMarginChip(item, theme_, chromeFonts_, panels_.markerQuestion(item.CtlID), chipCanvas_);
                return TRUE;
            }
            if (item.CtlID >= codeChipBase && item.CtlID - codeChipBase < codeChips_.size()) {
                drawCodeChip(item, theme_, chromeFonts_, codeChips_[item.CtlID - codeChipBase].language, chipCanvas_);
                return TRUE;
            }
            return std::nullopt;
        }
        case readerMessage:
            if (wParam == static_cast<WPARAM>(Channel::palette)) palette_.receive(static_cast<std::uint64_t>(lParam));
            else if (wParam == static_cast<WPARAM>(Channel::links)) linkRowsReady(static_cast<std::uint64_t>(lParam));
            else if (wParam == static_cast<WPARAM>(Channel::backlinks)) linksReady(static_cast<std::uint64_t>(lParam));
            else if (wParam == static_cast<WPARAM>(Channel::sort)) sortSuggested(static_cast<std::uint64_t>(lParam));
            else if (wParam == static_cast<WPARAM>(Channel::versions)) versionRead(static_cast<std::uint64_t>(lParam));
            return 0;
        case pageMessage:
            if (panels_.receive()) {
                trace_.mark("LibraryPageApplied");
                library_.update();
                palette_.notebooks(panels_.page.books);
                if (!welcomed_ && !quick_) PostMessageW(window_, welcomeMessage, 0, 0);
            }
            return 0;
        case welcomeMessage: welcome(); return 0;
        case WM_DPICHANGED:
            if (palette_.isOpen()) palette_.close();
            closePopups();
            return std::nullopt;
        case WM_COMMAND:
            if (LOWORD(wParam) >= slipBase && lParam && HIWORD(wParam) != BN_CLICKED) return 0;
            // Notifications from the page or the title are not commands: they must not end revision.
            if (revision_ && lParam && HIWORD(wParam)) return 0;
            // Clicking into the page closes the library drawer.
            if (reinterpret_cast<HWND>(lParam) == editor_ && HIWORD(wParam) == EN_SETFOCUS && library_.drawerOpen) {
                library_.drawerOpen = false;
                layout();
            }
            return std::nullopt;
        }
        return std::nullopt;
    }

    void paintTitle(HDC dc) {
        RECT client{};
        GetClientRect(window_, &client);
        const int band = dip(titleBand);
        const auto& t = theme_;
        if (!titleCanvas_.begin({client.right, band}, t[Token::mica])) return;
        auto& c = titleCanvas_;
        const auto ink = active_ ? t[Token::ink] : t[Token::inkSecondary];
        c.icon(Icon::note, dip(16), (band - dip(16)) / 2, dip(16), active_ && !t.contrast() ? t[Token::accent] : ink);
        c.text(quick_ ? L"Quick Note" : L"Paperly", {dip(40), 0, dip(200), band}, chromeFonts_.strong, ink,
               DT_SINGLELINE | DT_VCENTER);
        if (quick_ && quickBookLook_.handle() && !focus_)
            c.text(L"\u2192", {dip(40) + quickTitleWidth(), 0, dip(200), band}, chromeFonts_.body, t[Token::inkSecondary],
                   DT_SINGLELINE | DT_VCENTER);
        constexpr int codes[]{HTMINBUTTON, HTMAXBUTTON, HTCLOSE};
        for (int i = firstCaption(); i < 3; ++i) {
            const auto box = captionButton(i);
            const bool hot = captionHot_ == codes[i], down = captionDown_ == codes[i];
            const bool close = codes[i] == HTCLOSE;
            COLORREF glyph = ink;
            if (hot || down) {
                if (t.contrast()) {
                    c.fillRound(box, 0.f, t.selected);
                    glyph = t.selectedInk;
                } else if (close) {
                    c.fillRound(box, 0.f, down ? mix(t[Token::danger], t[Token::ink], 50) : t[Token::danger]);
                    glyph = t[Token::onAccent];
                } else c.fillRound(box, 0.f, down ? mix(t.hover, t[Token::ink], 24) : t.hover);
            }
            const int cx = (box.left + box.right) / 2, cy = band / 2;
            const int half = dip(5), line = std::max(1, dip(1));
            if (codes[i] == HTMINBUTTON) c.fillRound({cx - half, cy, cx + half, cy + line}, 0.f, glyph);
            else if (codes[i] == HTMAXBUTTON) {
                if (IsZoomed(window_)) {
                    c.strokeRound({cx - half, cy - half + dip(2), cx + half - dip(2), cy + half}, 1.f, glyph, 1.f);
                    c.fillRound({cx - half + dip(2), cy - half, cx + half, cy - half + line}, 0.f, glyph);
                    c.fillRound({cx + half - line, cy - half, cx + half, cy + half - dip(2)}, 0.f, glyph);
                } else c.strokeRound({cx - half, cy - half, cx + half, cy + half}, 1.f, glyph, 1.f);
            } else c.icon(Icon::close, cx - dip(8), cy - dip(8), dip(16), glyph);
        }
        titleCanvas_.end(dc, {0, 0});
    }

    // Quick Note (U7): where the note goes and Keep on top in the title bar; Open in Paperly and Done below.
    // They are made once the editor takes input, so they never delay the first key.
    void ensureQuickChrome() {
        if (quickBookLook_.handle() || !modern()) return;
        quickBookLook_.create(window_, quickBookCommand, ButtonLook::quiet, L"Notebook");
        pinLook_.create(window_, keepOnTopCommand, ButtonLook::icon, L"Keep on top", Icon::pin);
        openLook_.create(window_, openInPaperly, ButtonLook::quiet, L"Open in Paperly", {}, L"Open in Paperly");
        nameQuickBook();
        if (quick_) layout();
    }

    int quickTitleWidth() const {
        const auto dc = GetDC(window_);
        const auto old = SelectObject(dc, chromeFonts_.strong);
        SIZE size{};
        GetTextExtentPoint32W(dc, L"Quick Note", 10, &size);
        SelectObject(dc, old);
        ReleaseDC(window_, dc);
        return size.cx + dip(8);
    }

    void layoutQuick(int width, bool plain) {
        const bool shown = quick_ && !focus_ && plain;
        const auto show = [](const ChromeButton& button, bool value) {
            if (button.handle()) ShowWindow(button.handle(), value ? SW_SHOWNA : SW_HIDE);
        };
        show(quickBookLook_, quick_ && !focus_);
        show(pinLook_, quick_ && !focus_);
        if (!shown) {
            show(openLook_, false);
            return;
        }
        const int top = statusArea_.top + dip(6), height = dip(30);
        const int w = doneLook_.preferredWidth(chromeFonts_);
        int x = std::max<int>(statusArea_.right, width - dip(16)) - w;
        MoveWindow(done_, x, top, w, height, TRUE);
        if (quickBookLook_.handle()) {
            const int pin = width - dip(captionWidth) - dip(36);
            MoveWindow(pinLook_.handle(), pin, dip(7), dip(30), dip(30), TRUE);
            const int left = dip(40) + quickTitleWidth() + dip(18);
            MoveWindow(quickBookLook_.handle(), left, dip(7), std::clamp(pin - dip(8) - left, 0, quickBookLook_.preferredWidth(chromeFonts_)),
                       height, TRUE);
            // A narrow window keeps what was saved in sight; the command is in the menu too.
            const int open = openLook_.preferredWidth(chromeFonts_);
            const bool room = x - dip(6) - open >= statusArea_.left + dip(150);
            show(openLook_, room);
            if (room) MoveWindow(openLook_.handle(), x -= dip(6) + open, top, open, height, TRUE);
        }
        statusArea_.right = std::max<int>(statusArea_.left, x - dip(8));
    }

    void placeStatus() const {
        wchar_t current[16]{};
        GetWindowTextW(status_, current, 16);
        const auto before = savedMark_;
        const bool saved = quick_ && modern() && std::wstring_view(current).starts_with(L"Saved");
        // The line of text sits at the top of its control, level with the buttons' own.
        const int down = quick_ ? dip(12) : 0, mark = saved ? dip(22) : 0;
        MoveWindow(status_, statusArea_.left + mark, statusArea_.top + down,
                   std::max(0, static_cast<int>(statusArea_.right - statusArea_.left) - mark),
                   std::max(0, static_cast<int>(statusArea_.bottom - statusArea_.top) - down), TRUE);
        savedMark_ = saved ? RECT{statusArea_.left, statusArea_.top + dip(13), statusArea_.left + dip(16), statusArea_.top + dip(29)} : RECT{};
        if (!EqualRect(&before, &savedMark_)) {
            InvalidateRect(window_, &before, TRUE);
            InvalidateRect(window_, &savedMark_, TRUE);
        }
    }

    const std::vector<Notebook>& quickBooks() const { return panels_.page.books.empty() ? quickBooks_ : panels_.page.books; }
    const Notebook* quickBook(NoteId id) const {
        const auto& books = quickBooks();
        const auto found = std::ranges::find(books, id, &Notebook::id);
        return found == books.end() ? nullptr : &*found;
    }
    std::wstring bookName(NoteId id) const {
        const auto* book = quickBook(id);
        return id == 1 || !book ? std::wstring(L"Inbox") : fromUtf8(book->title);
    }
    std::wstring newStatus() const { return L"New note \u00B7 " + (quick_ ? bookName(note_.notebook) : std::wstring(L"Inbox")); }

    void nameQuickBook() {
        if (!quickBookLook_.handle()) return;
        const auto name = bookName(note_.notebook);
        quickBookLook_.label(name + L"  \u25BE");
        nameControl(quickBookLook_.handle(), (L"Notebook: " + name).c_str());
    }

    // A blank Quick Note starts in the notebook Settings chose, while that exists.
    void startQuickBook() {
        const auto* book = quickBook(quickBook_);
        if (book && !note_.id) {
            note_.notebook = book->id;
            defaults_ = book->defaults;
        }
    }

    void placedQuick() {
        nameQuickBook();
        layout();
        if (note_.id && !session_.dirty()) status(savedStatus().c_str());
        else if (!session_.dirty()) status(newStatus().c_str());
    }

    // The notebook chosen from a menu below button, or 0.
    NoteId pickBook(HWND button, NoteId current) {
        const auto menu = CreatePopupMenu();
        std::vector<NoteId> ids;
        for (const auto& book : quickBooks()) {
            ids.push_back(book.id);
            std::wstring label;
            for (const auto c : bookName(book.id)) label.append(c == L'&' ? 2 : 1, c);
            AppendMenuW(menu, MF_STRING | (book.id == current ? MF_CHECKED : 0u), ids.size(), label.c_str());
        }
        RECT bounds{};
        GetWindowRect(button, &bounds);
        const auto chosen = static_cast<std::size_t>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, bounds.left, bounds.bottom,
                                                                    0, window_, nullptr));
        DestroyMenu(menu);
        return chosen && chosen <= ids.size() ? ids[chosen - 1] : 0;
    }

    void chooseQuickBook() {
        ensureQuickChrome();
        const auto chosen = pickBook(quickBookLook_.handle(), note_.notebook);
        SetFocus(editor_);
        const auto* book = chosen ? quickBook(chosen) : nullptr;
        if (!book || chosen == note_.notebook) return;
        if (lastError_) return status(L"Save this note first, then choose its notebook.");
        if (!note_.id && !failedSave_) {
            // Nothing is stored yet: the first save goes to the new place.
            note_.notebook = chosen;
            defaults_ = book->defaults;
            if (!appearance_) palette();
            placedQuick();
            return;
        }
        if (!organizeReady()) return;
        change_ = {Mutation::move, chosen};
        storingLook_ = true;  // Typing waits for the move.
        request(Action::organize);
    }

    void keepOnTop(bool on) {
        if (onTop_ == on) return;
        onTop_ = on;
        // The normal place first: Windows can ignore HWND_TOPMOST for a window that never had one.
        constexpr UINT still = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
        SetWindowPos(window_, HWND_NOTOPMOST, 0, 0, 0, 0, still);
        if (on) SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, still);
        if (!pinLook_.handle()) return;
        pinLook_.on(on);
        announce(pinLook_.handle(), on ? L"Kept on top" : L"No longer kept on top");
    }

    void openLibraryHere() {
        if (!quick_ || session_.pending() != Action::none) return;
        if (lastError_) return status(L"Save this note first, then open it in Paperly.");
        openAfter_ = normalRequested_ = true;
        request(Action::finish);
    }

    // Quick Note opened on its own becomes the library window: it takes that window's size and place.
    void normalWindow() {
        if (!modern() || !initialQuick_) return;
        saveWindow();
        initialQuick_ = false;
        int show = SW_SHOWNORMAL;
        RECT now{};
        GetWindowRect(window_, &now);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &monitor);
        const auto& area = monitor.rcWork;
        const int width = std::min<int>(dip(1050), area.right - area.left), height = std::min<int>(dip(565), area.bottom - area.top);
        SetWindowPos(window_, nullptr, std::clamp<int>(now.left, area.left, area.right - width),
                     std::clamp<int>(now.top, area.top, area.bottom - height), width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        restoreWindow(show);
        if (show == SW_SHOWMAXIMIZED) ShowWindow(window_, show);
    }

    void layoutModern() {
        RECT area{};
        GetClientRect(window_, &area);
        const int width = area.right, height = area.bottom, band = dip(titleBand);
        const bool normal = !quick_ && !focus_;
        ensureLibrary();
        const auto mode = library_.mode(width);
        if (!normal || mode != LibraryMode::drawer) library_.drawerOpen = false;
        const bool docked = normal && !libraryHidden_ && mode != LibraryMode::drawer;
        // Settings, Review, Version history and revision mode take the note list's place beside the sidebar.
        const int left = docked ? (settingsOpen_ || reviewOpen_ || sortOpen_ || versionsOpen_ || revision_ ? library_.sidebarWidth(width) : library_.width(width)) : 0;
        if (docked) library_.place(0, band, left, height - band, mode);
        else if (normal && library_.drawerOpen) library_.place(0, band, std::min(dip(356), width - dip(40)), height - band, mode);
        else library_.place(0, 0, 0, 0, mode);
        pageLeft_ = left;
        // The search pill sits centred in the title bar.
        const int pill = std::min(dip(480), width - 2 * dip(200));
        const bool pillShown = normal && pill >= dip(200);
        ShowWindow(searchPill_.handle(), pillShown ? SW_SHOWNA : SW_HIDE);
        if (pillShown) MoveWindow(searchPill_.handle(), (width - pill) / 2, dip(6), pill, dip(32), TRUE);
        panels_.top = band;
        if (revision_) panels_.studying = true;
        panels_.layout(width, height, normal);
        // Revision needs the page and the question together: in a narrow window the panel docks below.
        const bool dock = revision_ && panels_.right && width - panels_.right - left < dip(310);
        const int dockHeight = dock ? std::min(dip(studyDock), (height - band) * 3 / 5) : 0;
        if (dock) panels_.right = 0;
        const int columnRight = width - panels_.right;
        const int column = std::max(0, columnRight - left);
        const bool overlay = (panels_.right && column < dip(310)) || settingsOpen_ || reviewOpen_ || sortOpen_ || versionsOpen_;
        ShowWindow(editor_, overlay ? SW_HIDE : SW_SHOWNA);
        const bool compact = column < dip(540);
        // Margin chips need 36 DIP to the left of the text; Study paper keeps a wide margin.
        int gutter = std::max(dip(quick_ ? (compact ? 8 : 24) : 36), (column - dip(760)) / 2);
        const bool study = paperPreset() == 2 && !focus_;
        if (study) gutter = std::max(gutter, dip(compact ? 44 : 96));
        const int margin = left + gutter;
        const int right = left + column - gutter;
        marginRule_ = study && !theme_.contrast() ? RECT{margin - dip(3), band, margin - dip(2), height} : RECT{};
        const bool toolbar = toolbarOn_ && !focus_ && !overlay && !revision_;
        const bool plain = !overlay && !revision_;
        const auto visible = [plain](HWND child, bool show) { ShowWindow(child, (show && plain) ? SW_SHOWNA : SW_HIDE); };
        for (auto child : {inbox_, quickButton_, findButton_}) ShowWindow(child, SW_HIDE);
        const int headTop = band + dip(7), buttonHeight = dip(30);
        int x = columnRight - dip(12);
        visible(overflow_.handle(), !focus_);
        x -= dip(30);
        MoveWindow(overflow_.handle(), x, headTop, dip(30), buttonHeight, TRUE);
        x -= dip(6);
        visible(done_, !focus_ && quick_);
        const bool studyVisible = !quick_ && column >= dip(405);
        visible(studyButton_, !focus_ && studyVisible);
        if (studyVisible) {
            const int w = studyLook_.preferredWidth(chromeFonts_);
            x -= w;
            MoveWindow(studyButton_, x, headTop, w, buttonHeight, TRUE);
            x -= dip(4);
        }
        // The toolbar's paragraph style and paper menus replace the Format button.
        visible(moreButton_, !focus_ && !toolbar);
        if (!toolbar) {
            const int w = formatLook_.preferredWidth(chromeFonts_);
            x -= w;
            MoveWindow(moreButton_, x, headTop, w, buttonHeight, TRUE);
        }
        visible(title_, !focus_ && !compact && !(toolbar && quick_));
        MoveWindow(title_, margin, band + dip(6), std::max(0, x - margin - dip(8)), dip(32), TRUE);
        ShowWindow(status_, !overlay && !focus_ ? SW_SHOWNA : SW_HIDE);
        int headerBottom = band + dip(focus_ ? 4 : 44);
        if (formatBar_.created()) {
            if (!toolbar) formatBar_.place(0, 0, 0, 0, false);
            // Quick Note keeps its toolbar in the header row; the note window gets a row of its own.
            else if (quick_) formatBar_.place(margin, band + dip(4), std::max(0, x - margin - dip(8)), dip(36), false);
            else formatBar_.place(margin, headerBottom, std::max(0, right - margin), dip(toolbarBand), true);
        }
        if (toolbar && !quick_) headerBottom += dip(toolbarBand);
        if (revision_) {
            headerBottom = band + dip(revisionBarHeight);
            revisionBar_.place(left, band, column);
        }
        if (findBar_.visible()) findBar_.place(left, headerBottom, column);
        // A problem is said above the paper, or above the page that covers it (U7).
        const int bannerWidth = (overlay ? width - left : column) - 2 * dip(12);
        const int bannerSpace = banner_.visible() ? banner_.height(bannerWidth) + dip(8) : 0;
        const int coverTop = band + (overlay && bannerSpace ? bannerSpace + dip(8) : 0);
        const int top = headerBottom + findBar_.height() + (overlay ? 0 : bannerSpace);
        const int footer = height - dockHeight - dip(focus_ ? 4 : 44);
        // Rich Edit has no room after its last line, so what links here sits right under the page.
        const bool backlinks = backlinks_.any() && normal && plain && footer - top > dip(200);
        const int strip = backlinks ? dip(backlinksHeight) : 0;
        MoveWindow(editor_, margin, top, std::max(0, right - margin), std::max(0, footer - top - dip(4) - strip), TRUE);
        if (backlinks) backlinks_.place(margin, footer - strip, std::max(0, right - margin));
        else backlinks_.hide();
        statusArea_ = {margin, footer, std::max(margin, right), footer + dip(42)};
        layoutQuick(width, plain);
        placeStatus();
        toast_.place({left, band, columnRight, footer});
        if (settingsOpen_) settings_.place(left, coverTop, width - left, height - coverTop);
        if (reviewOpen_) review_.place(left, coverTop, width - left, height - coverTop);
        if (sortOpen_ && !sortWaiting_) sort_.place(left, coverTop, width - left, height - coverTop);
        if (versionsOpen_) versions_.place(left, coverTop, width - left, height - coverTop);
        if (dock) study_.place(left, height - dockHeight, width - left, dockHeight, true);
        else if (panels_.right) study_.place(columnRight, coverTop, width - columnRight, height - coverTop, false);
        else study_.hide();
        if (bannerSpace) banner_.place(left + dip(12), overlay ? band + dip(8) : top - bannerSpace, bannerWidth);
        if (revision_) coverAnswers();
        updateMargin();
        queueCode(true);
        if (probe_) SetWindowPos(probe_, HWND_TOP, 0, std::max(0, height - dip(124)), dip(360), dip(124), SWP_NOACTIVATE);
        InvalidateRect(window_, nullptr, FALSE);
    }

    bool modernKeys(MSG& message) {
        if (palette_.owns(message)) {
            if (!palette_.keyboard(message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            return true;
        }
        if (library_.ownsEdit(message.hwnd)) return library_.editKey(message);
        if (switcherKey(message)) return true;
        if (settingsOpen_ && settings_.keyboard(message)) return true;
        if (reviewOpen_ && review_.keyboard(message)) return true;
        if (sortOpen_ && sort_.keyboard(message)) return true;
        if (versionsOpen_ && versions_.keyboard(message)) return true;
        if (revision_ && revisionKey(message)) return true;
        if (study_.keyboard(message)) return true;
        if (message.message != WM_KEYDOWN) return false;
        if (banner_.hasFocus() && message.wParam == VK_ESCAPE) {
            SetFocus(window_);
            return true;
        }
        if (backlinks_.hasFocus()) {
            if (message.wParam == VK_ESCAPE) {
                SetFocus(editor_);
                return true;
            }
            if (backlinks_.keyboard(message)) return true;
        }
        const bool control = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
        if (message.hwnd == editor_ && popupKey(message.wParam)) return true;
        if (formatBar_.owns(message.hwnd)) return formatBar_.keyboard(message);
        if (findBar_.owns(message.hwnd)) {
            if (findBar_.keyboard(message)) return true;
            const auto key = message.wParam;
            if (control && !shift && (key == 'C' || key == 'V' || key == 'X' || key == 'A' || key == 'Z' || key == 'Y')) {
                if (key == 'A') SendMessageW(GetFocus(), EM_SETSEL, 0, -1);
                else {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
                return true;
            }
            return false;
        }
        if (control && !shift && message.wParam == 'Z' && toast_.undo() && library_.hasFocus()) {
            command(toast_.undo());
            return true;
        }
        if (library_.keyboard(message)) return true;
        if (message.wParam == VK_ESCAPE && !composing_) {
            if (library_.drawerOpen) {
                library_.drawerOpen = false;
                layout();
                SetFocus(editor_);
                return true;
            }
            if (findBar_.visible() && GetFocus() == editor_) {
                findBar_.close();
                return true;
            }
        }
        return false;
    }

    bool modernCommand(UINT id) {
        if (revision_ && revisionCommand(id)) return true;
        // On the Sort Inbox page these mean the note it shows, not the one behind it.
        if (sortOpen_ && (id == pinCommand || id == trashCommand)) {
            sort_.run(id == pinCommand ? sortPinId : sortTrashId);
            return true;
        }
        if (versionsOpen_) {
            if (id == historyCommand) {
                closeVersions();
                return true;
            }
            if (id == copyCommand) {
                versions_.copy();
                return true;
            }
            // The page is for reading: a key that edits must not reach the note behind it.
            if (id == undoCommand || id == redoCommand || id == cutCommand || id == pasteCommand || id == pasteCode ||
                (id >= roleBase && id <= checklistCommand) || (id >= alignBase && id <= unnestCommand) ||
                (id >= italicCommand && id <= highlightCommand)) return true;
        }
        if (settingsOpen_ || reviewOpen_ || sortOpen_ || versionsOpen_) {
            switch (id) {
            case newPage: case rowNewNote: case openHit: case rowOpen: case rowRestore: case inboxCommand:
            case listDrawer: case findCommand: case focusCommand: case quickCommand: case exportCommand:
            case historyCommand: case studyPanel: case outline: case revisionMode:
                closePages();
                break;
            default: break;
            }
        }
        if (id == settingsCommand) {
            if (settingsOpen_) closeSettings();
            else openSettings();
            return true;
        }
        if (id == keyboardCommand) {
            if (!Sheet::current()) keyboardSheet(sheetEnv(), quick_, quickKeys());
            return true;
        }
        if (id == quickBookCommand || id == keepOnTopCommand || id == openInPaperly || (id == inboxCommand && quick_)) {
            if (!quick_) return true;
            if (id == quickBookCommand) chooseQuickBook();
            else if (id == keepOnTopCommand) keepOnTop(!onTop_);
            else openLibraryHere();
            return true;
        }
        if (id == reviewCommand) {
            if (reviewOpen_) closeReview();
            else openReview(true);
            return true;
        }
        if (id == sortCommand) {
            if (sortOpen_) closeSort();
            else openSort();
            return true;
        }
        if (id >= studyTabBase && id < studyTabBase + 3) {
            study_.open(static_cast<StudyTab>(id - studyTabBase), document_);
            return true;
        }
        if (id >= firstMarker && id < firstMarker + 128) {
            const auto index = panels_.marker(id);
            if (index >= 0 && !quick_) {
                panels_.studying = true;
                study_.select(index, document_);
                resizePanels();
                SetFocus(study_.list());
            }
            return true;
        }
        if (id >= paperBase && id <= paperBase + 3) {
            choosePaper(static_cast<int>(id - paperBase));
            return true;
        }
        if (id >= codeChipBase && id < codeChipBase + codeChipLimit) {
            if (id - codeChipBase < codeChips_.size()) {
                const auto chip = codeChips_[id - codeChipBase];
                copyCode(chip.first, chip.last);
            }
            SetFocus(editor_);
            return true;
        }
        switch (id) {
        case paletteCommand:
        case searchLibrary:
            openPalette(quick_ ? L">" : L"");
            return true;
        case commandPalette: openPalette(L">"); return true;
        case closeFind: findBar_.close(); return true;
        case nextCommand:
        case previousCommand:
            if (!findBar_.visible() && !query_[0]) openFindBar();
            else findMatch(id == nextCommand);
            return true;
        case inboxCommand:
            if (quick_) return false;
            showLibraryView(true);
            return true;
        case toggleSidebar:
        case hideLibrary:
            if (quick_) return true;
            showLibraryView(false);
            return true;
        case trashCommand: {
            if (!note_.id || !editable_ || composing_ || session_.pending() != Action::none) return true;
            trashed_ = Trashed{note_.id, openName(), true};
            request(Action::trash);
            return true;
        }
        case overflowId: overflowMenu(); return true;
        case rowRename:
        case rowMove:
        case rowTrash:
        case rowPurge:
        case rowUp:
        case rowDown:
        case rowCopyTitle:
        case rowCopyMarkdown:
        case rowCopyForAi:
        case rowPin:
            rowCommand(id);
            return true;
        case pinCommand: pinNote(); return true;
        case todayCommand: openToday(); return true;
        case backCommand:
        case forwardCommand: stepNote(id == backCommand); return true;
        case switchCommand: openSwitcher(false); return true;
        case undoTrash: undoTrashCommand(); return true;
        case undoOrganize: undoOrganizeCommand(); return true;
        case toolbarCommand:
            toolbarOn_ = !toolbarOn_;
            if (toolbarOn_) ensureFormatBar();
            layout();
            updateMenus();
            return true;
        case hideToolbarCommand:
            hideTyping_ = !hideTyping_;
            if (!hideTyping_) revealToolbar();
            updateMenus();
            return true;
        case autoformatCommand:
            autoformat_ = !autoformat_;
            if (!autoformat_) closePopups();
            updateMenus();
            status(autoformat_ ? L"Format as you type is on" : L"Format as you type is off");
            return true;
        case paperMenu:
        case styleMenu:
        case alignMenu:
        case toolbarOverflow: {
            RECT anchor{};
            GetWindowRect(formatBar_.created() && shownStyle(formatBar_.handle()) ? formatBar_.toolbar() : editor_, &anchor);
            toolbarMenu(id, anchor);
            return true;
        }
        case bubbleCommand: showBubble(true); return true;
        case copyMarkdown: copyAsMarkdown(false); return true;
        case copyForAi: copyAsMarkdown(true); return true;
        case pastePlain: paste(PasteAs::plain); return true;
        case copyCodeCommand: copyCodeAtCaret(); return true;
        case toggleTaskCommand: toggleTask(); return true;
        case linkCommand: linkSelection(); return true;
        case unlinkCommand: unlink(); return true;
        case openLinkCommand:
            for (const auto& span : document_.spans())
                if (touches(span, selection())) {
                    openLink(std::string(span.value));
                    break;
                }
            return true;
        case dateCommand: insertDate(); return true;
        case noteInfoCommand: command(sourceCommand); return true;
        case backupSettingsCommand: openBackupSettings(); return true;
        case exportShowCommand:
            toast_.hide();
            if (!exported_.empty()) {
                const auto select = L"/select,\"" + exported_.wstring() + L"\"";
                ShellExecuteW(window_, nullptr, L"explorer.exe", select.c_str(), nullptr, SW_SHOWNORMAL);
            }
            return true;
        case rowOpen:
        case rowRestore: command(openHit); return true;
        case rowNewNote: command(newPage); return true;
        case rowNewBook: command(createBook); return true;
        case listDrawer: command(inboxCommand); return true;
        case rowBookMenu: return true;
        default: return false;
        }
    }

    void openPalette(std::wstring_view text) {
        ensurePalette();
        if (!palette_.isOpen()) paletteReturn_ = GetFocus();
        palette_.notebooks(panels_.page.books);
        palette_.open(text);
    }

    void paletteClosed() {
        DWORD process{};
        const auto foreground = GetForegroundWindow();
        if (foreground) GetWindowThreadProcessId(foreground, &process);
        if (!foreground || process == GetCurrentProcessId()) {
            SetActiveWindow(window_);
            const auto back = paletteReturn_ && IsWindow(paletteReturn_) && IsWindowVisible(paletteReturn_) ? paletteReturn_ : editor_;
            SetFocus(back);
        }
        paletteReturn_ = nullptr;
    }

    void openFromPalette(const Hit& hit) {
        if (quick_) return;
        closePages();
        if (switching() && !lastError_) {
            if (!navigationInput_.empty()) return;
            loadId_ = hit.note;
            destination_ = hit;
            trace_.mark("SwitchRetarget");
            return;
        }
        if (!editable_ || composing_ || session_.pending() != Action::none) {
            status(L"Wait for the current note to finish, then open it again.");
            return;
        }
        library_.drawerOpen = false;
        layout();
        SetFocus(editor_);
        if (hit.note == note_.id) {
            destination_ = hit;
            locateHit();
            return;
        }
        loadId_ = hit.note;
        destination_ = hit;
        request(Action::openNote);
    }

    void openNotebook(NoteId id) {
        if (quick_) return;
        closePages();
        panels_.selectBook(id);
        libraryHidden_ = false;
        RECT area{};
        GetClientRect(window_, &area);
        if (library_.mode(area.right) == LibraryMode::drawer) library_.drawerOpen = true;
        layout();
        library_.focusList();
    }

    void showLibraryView(bool focusList) {
        if (focus_) toggleFocus();
        RECT area{};
        GetClientRect(window_, &area);
        const bool drawer = library_.mode(area.right) == LibraryMode::drawer;
        const bool inside = library_.hasFocus();
        if (drawer) library_.drawerOpen = !(library_.drawerOpen && (inside || !focusList));
        else if (focusList) libraryHidden_ = false;
        else libraryHidden_ = !libraryHidden_;
        layout();
        if (IsWindowVisible(library_.handle()) && (focusList ? !library_.listHasFocus() : !inside)) library_.focusList();
        else SetFocus(editor_);
    }

    void cycleRegions(bool backward) {
        std::vector<HWND> areas;
        if (IsWindowVisible(library_.handle())) {
            areas.push_back(library_.sidebar());
            areas.push_back(library_.list());
        }
        if (formatBar_.created() && shownStyle(formatBar_.handle()) && shownStyle(editor_)) areas.push_back(formatBar_.toolbar());
        if (banner_.visible()) areas.push_back(banner_.target());
        if (shownStyle(editor_) && !revision_) areas.push_back(editor_);
        if (backlinks_.handle() && shownStyle(backlinks_.handle())) areas.push_back(backlinks_.target());
        if (reviewOpen_) areas.push_back(review_.handle());
        if (sortOpen_) areas.push_back(sort_.handle());
        if (versionsOpen_) areas.push_back(versions_.handle());
        if (study_.created() && shownStyle(study_.handle())) areas.push_back(study_.target());
        if (areas.empty()) return;
        const auto focus = study_.hasFocus() ? study_.target() : reviewOpen_ && review_.hasFocus() ? review_.handle() :
                           sortOpen_ && sort_.hasFocus() ? sort_.handle() :
                           versionsOpen_ && versions_.hasFocus() ? versions_.handle() :
                           banner_.hasFocus() ? banner_.target() :
                           backlinks_.hasFocus() ? backlinks_.target() : GetFocus();
        auto i = static_cast<std::size_t>(std::ranges::find(areas, focus) - areas.begin());
        if (i == areas.size()) {
            const auto editor = std::ranges::find(areas, editor_);
            i = editor == areas.end() ? 0 : static_cast<std::size_t>(editor - areas.begin());
        }
        const auto next = areas[(i + (backward ? areas.size() - 1 : 1)) % areas.size()];
        if (next == library_.list()) library_.focusList();
        else if (next == formatBar_.toolbar()) formatBar_.focus();
        else if (reviewOpen_ && next == review_.handle()) review_.focus();
        else if (sortOpen_ && next == sort_.handle()) sort_.focus();
        else if (versionsOpen_ && next == versions_.handle()) versions_.focus();
        else SetFocus(next);
    }

    void overflowMenu() {
        updateMenus();
        const auto popup = CreatePopupMenu();
        if (!quick_) {
            AppendMenuW(popup, MF_STRING, settingsCommand, L"&Settings...\tCtrl+,");
            AppendMenuW(popup, MF_STRING, keyboardCommand, L"&Keyboard shortcuts...\tCtrl+/");
            AppendMenuW(popup, MF_STRING, noteInfoCommand, L"Note &info...");
            AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        }
        const int count = GetMenuItemCount(bar_);
        for (int i = 0; i < count; ++i) {
            wchar_t name[64]{};
            GetMenuStringW(bar_, static_cast<UINT>(i), name, 64, MF_BYPOSITION);
            AppendMenuW(popup, MF_POPUP, reinterpret_cast<UINT_PTR>(GetSubMenu(bar_, i)), name);
        }
        RECT bounds{};
        GetWindowRect(overflow_.handle(), &bounds);
        const auto chosen = static_cast<UINT>(TrackPopupMenu(popup, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTALIGN,
                                                             bounds.right, bounds.bottom, 0, window_, nullptr));
        // The submenus belong to the bar: detach them before destroying the popup.
        while (GetMenuItemCount(popup) > 0) RemoveMenu(popup, 0, MF_BYPOSITION);
        DestroyMenu(popup);
        if (chosen) command(chosen);
    }

    void openFindBar() {
        std::wstring seed;
        const auto range = selection();
        const auto& text = document_.text();
        if (range.end > range.start && range.end - range.start <= 64 && static_cast<std::size_t>(range.end) <= text.size()) {
            seed.assign(text.begin() + range.start, text.begin() + range.end);
            if (seed.find_first_of(L"\r\n") != std::wstring::npos) seed.clear();
        }
        findBar_.open(seed);
        layout();
        if (!seed.empty()) findFromBar(true, true);
    }

    void findFromBar(bool forward, bool typing) {
        const auto text = findBar_.query();
        wcsncpy_s(query_, text.c_str(), _TRUNCATE);
        find_.Flags = (find_.Flags & ~static_cast<DWORD>(FR_MATCHCASE)) | (findBar_.matchCase() ? FR_MATCHCASE : 0);
        if (!query_[0]) {
            findBar_.count(0, -1, false);
            return;
        }
        findMatch(forward, typing);
        trace_.mark("FindBarMatch");
    }

    void countMatches(LONG at) {
        FINDTEXTEXW match{};
        match.lpstrText = query_;
        const auto length = editorLength(editor_);
        const auto flags = FR_DOWN | (find_.Flags & FR_MATCHCASE);
        int total{}, index{};
        LONG start{};
        constexpr int cap = 999;
        while (total <= cap && start < length) {
            match.chrg = {start, length};
            if (SendMessageW(editor_, EM_FINDTEXTEXW, flags, reinterpret_cast<LPARAM>(&match)) < 0) break;
            ++total;
            if (match.chrgText.cpMin == at) index = total;
            start = std::max(match.chrgText.cpMax, match.chrgText.cpMin + 1);
        }
        findBar_.count(index, std::min(total, cap), total > cap);
    }

    void aim(Action action, NoteId note) {
        target_ = Target{action, note};
        request(action);
        if (target_.note && session_.pending() != action) target_ = {};
    }

    // ---- chrome=new U4: sheets instead of dialogs -------------------------------------------
    SheetEnv sheetEnv() {
        chromeFonts_.create(GetDpiForWindow(window_));
        SheetEnv env{window_, &theme_, &chromeFonts_, motion_.animated(), {}};
        if (trace_.enabled()) env.trace = [this](const char* mark) { trace_.mark(mark); };
        return env;
    }

    // Classic keeps its Phase 8 message box text; chrome=new asks in a sheet.
    bool confirmed(const wchar_t* title, const std::wstring& message, const wchar_t* yes, bool danger,
                   const std::wstring& classic, UINT flags) {
        if (!modern()) return MessageBoxW(window_, classic.c_str(), title, flags) == IDYES;
        ConfirmSpec spec;
        spec.title = title;
        spec.message = message;
        spec.buttons = {{IDCANCEL, L"Cancel", ButtonLook::secondary},
                        {IDYES, yes, danger ? ButtonLook::danger : ButtonLook::primary}};
        spec.defaultId = danger ? IDCANCEL : IDYES;
        return confirmSheet(sheetEnv(), spec) == IDYES;
    }

    std::optional<std::string> askText(const wchar_t* caption, const wchar_t* label, const std::string& initial,
                                       bool optional = false, int limit = 256, std::optional<RECT> anchor = {},
                                       const wchar_t* accept = L"Save") {
        if (!modern()) return ask(window_, caption, label, initial, optional, limit);
        PromptSpec spec;
        spec.title = caption;
        spec.label = label;
        spec.initial = fromUtf8(initial);
        spec.optional = optional;
        spec.limit = limit;
        spec.anchor = anchor;
        spec.accept = accept;
        const auto value = promptSheet(sheetEnv(), spec);
        if (!value) return std::nullopt;
        return toUtf8(*value);
    }

    // Below the page title, where a popover about the open note opens.
    RECT titleAnchor() const {
        RECT area{};
        GetWindowRect(shownStyle(title_) ? title_ : editor_, &area);
        if (!shownStyle(title_)) area.bottom = area.top;
        return area;
    }

    RECT caretAnchor() const {
        const auto box = lineBox(selection().start);
        return {box.first.x, box.first.y, box.first.x + 1, box.second.y};
    }

    // Note info (U4): the source field with the note's dates and counts. The new source, if changed.
    std::optional<std::wstring> noteInfo() {
        NoteInfo info;
        info.title = !manualTitle_.empty() ? fromUtf8(manualTitle_) : note_.title.empty() ? L"Untitled" : fromUtf8(note_.title);
        const auto* book = panels_.book(note_.notebook);
        info.notebook = note_.notebook == 1 || !book ? std::wstring(L"Inbox") : fromUtf8(book->title);
        info.source = fromUtf8(source_);
        info.saved = note_.id > 0;
        if (info.saved) {
            try {
                info.facts = noteFacts(preferences_.parent_path(), note_.id);
            } catch (...) {
                info.saved = false;
            }
        }
        const auto& text = document_.text();
        info.words = countWords(text);
        info.paragraphs = static_cast<int>(document_.styles().size());
        info.characters = static_cast<int>(text.size()) - static_cast<int>(std::ranges::count(text, u'\n'));
        return infoSheet(sheetEnv(), info, quick_ ? std::nullopt : std::optional(titleAnchor()));
    }

    void rowCommand(UINT id) {
        if (quick_) return;
        if (!editable_ || composing_ || session_.pending() != Action::none) {
            status(L"Wait for the current note to finish, then try again.");
            return;
        }
        const auto hit = panels_.selected();
        if (!hit) return;
        const auto name = hit->title.empty() ? std::wstring(L"Untitled") : fromUtf8(hit->title);
        const bool trash = panels_.query.notebook < 0;
        switch (id) {
        case rowRename: {
            if (trash) return;
            if (library_.renameSelected()) return;
            if (hit->note == note_.id) return panelCommand(renamePage);
            const auto value = askText(L"Rename note", L"Title (clear to use the first line)", hit->title, true);
            if (!value || *value == hit->title || !editable_ || session_.pending() != Action::none) return;
            change_ = {Mutation::renameNote, 0, *value};
            aim(Action::organize, hit->note);
            return;
        }
        case rowMove: {
            if (trash) return;
            const auto focus = GetFocus();
            const auto target = moveSheet(sheetEnv(), panels_.page.books, hit->notebook, false, library_.selectedRow());
            if (focus && IsWindowVisible(focus)) SetFocus(focus);
            if (!target || target == hit->notebook || !editable_ || session_.pending() != Action::none) return;
            change_ = {Mutation::move, target};
            if (hit->note == note_.id) request(Action::organize);
            else aim(Action::organize, hit->note);
            return;
        }
        case rowUp:
        case rowDown:
            if (panels_.query.notebook <= 0) return;
            change_ = {id == rowUp ? Mutation::up : Mutation::down, hit->notebook};
            aim(Action::organize, hit->note);
            return;
        case rowPin:
            if (trash) return;
            change_ = {hit->pinned ? Mutation::unpin : Mutation::pin, hit->notebook};
            library_.followRow();
            aim(Action::organize, hit->note);
            return;
        case rowCopyTitle:
            if (writeClipboard(window_, name)) status(L"Title copied");
            return;
        case rowCopyMarkdown:
        case rowCopyForAi:
            if (!trash) copyRow(hit->note, id == rowCopyForAi);
            return;
        case rowTrash:
            if (trash) return;
            trashed_ = Trashed{hit->note, name, hit->note == note_.id};
            if (hit->note == note_.id) request(Action::trash);
            else aim(Action::trash, hit->note);
            return;
        case rowPurge: {
            if (!trash) return;
            const auto text = L"Delete \u201C" + name + L"\u201D forever?\n\nThis cannot be undone.";
            if (!confirmed(L"Delete forever", L"Delete \u201C" + name + L"\u201D forever? This cannot be undone.",
                           L"Delete forever", true, text, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2)) return;
            if (!editable_ || session_.pending() != Action::none) return;
            aim(Action::purge, hit->note);
            return;
        }
        default: return;
        }
    }

    // Ctrl+Alt+P: the row the keyboard is on in the note list, or the open note.
    void pinNote() {
        if (quick_) return;
        if (library_.listHasFocus() && panels_.selected()) return rowCommand(rowPin);
        if (!organizeReady()) return;
        if (!note_.id && manualTitle_.empty() && !meaningful(readEditor(editor_))) {
            status(L"Write or name this note first.");
            return;
        }
        bool pinned = false;
        try {
            pinned = notePinned(preferences_.parent_path(), note_.id);
        } catch (...) {
            status(L"The library is busy. Try again.");
            return;
        }
        change_ = {pinned ? Mutation::unpin : Mutation::pin, note_.notebook};
        request(Action::organize);
    }

    // ---- chrome=new U6: Today --------------------------------------------------------------------
    static constexpr char journalName[] = "Journal";

    void openToday() {
        if (quick_) return;
        closePages();
        if (!organizeReady()) return;
        library_.drawerOpen = false;
        layout();
        SetFocus(editor_);
        request(Action::today);
    }

    // The open note is saved by now, so a note it just became is found too.
    void startToday() {
        const auto date = todayText();
        const auto title = toUtf8(date);
        TodayNote today;
        try {
            today = findToday(preferences_.parent_path(), journal_, journalName, title);
        } catch (...) {
            enableEditing(true);
            status(L"Could not open today\u2019s note. Try again.");
            return;
        }
        if (!today.notebook) {
            journalWaiting_ = true;
            Work work;
            work.operation = Operation::organize;
            change_ = {Mutation::create, 0, journalName, newBookLook()};
            work.change = change_;
            submit(std::move(work));
            return;
        }
        keepJournal(today.notebook);
        if (panels_.place() != today.notebook) panels_.selectBook(today.notebook);
        if (today.note && today.note == note_.id) {
            ready(false);
            caretToEnd();
        } else if (today.note) {
            caretEnd_ = today.note;
            Hit hit;
            hit.note = today.note;
            hit.notebook = today.notebook;
            destination_ = hit;
            load(today.note);
        } else {
            defaults_ = today.defaults;
            replace(std::nullopt);
            note_.notebook = today.notebook;
            manualTitle_ = title;
            refreshTitle();
            ready(false);
            motion_.capture(Effect::create, note_.id, surface_, document_);
            motion_.present(note_.id);
            changed();
            flush();
        }
        trace_.mark("TodayOpened");
    }

    void caretToEnd() {
        const auto end = GetWindowTextLengthW(editor_);
        SendMessageW(editor_, EM_SETSEL, end, end);
        SendMessageW(editor_, EM_SCROLLCARET, 0, 0);
    }

    void keepQuickBook(NoteId book) {
        if (book == 1) book = 0;
        if (quickBook_ == book) return;
        quickBook_ = book;
        savePreferences();
    }

    void keepJournal(NoteId book) {
        if (journal_ == book) return;
        journal_ = book;
        savePreferences();
    }

    // The notebook Today uses now, as findToday chooses it; nothing until Journal exists.
    const Notebook* journalBook() const {
        if (const auto* chosen = panels_.book(journal_)) return chosen;
        for (const auto& book : panels_.page.books)
            if (book.id != 1 && _stricmp(book.title.c_str(), journalName) == 0) return &book;
        return nullptr;
    }

    // Settings: a menu of the notebooks under the button.
    void chooseJournal(HWND button) {
        const auto menu = CreatePopupMenu();
        const auto* current = journalBook();
        std::vector<NoteId> ids;
        const auto add = [&](NoteId id, const std::wstring& name, bool checked) {
            ids.push_back(id);
            std::wstring label;
            for (const auto c : name) label.append(c == L'&' ? 2 : 1, c);
            AppendMenuW(menu, MF_STRING | (checked ? MF_CHECKED : 0u), ids.size(), label.c_str());
        };
        if (!current) add(0, L"Journal (created on first use)", true);
        for (const auto& book : panels_.page.books)
            add(book.id, book.id == 1 ? std::wstring(L"Inbox") : fromUtf8(book.title), &book == current);
        RECT bounds{};
        GetWindowRect(button, &bounds);
        const auto chosen = static_cast<std::size_t>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, bounds.left, bounds.bottom,
                                                                    0, window_, nullptr));
        DestroyMenu(menu);
        if (chosen && chosen <= ids.size()) keepJournal(ids[chosen - 1]);
    }

    bool organizeReady() {
        if (editable_ && !composing_ && session_.pending() == Action::none) return true;
        status(L"Wait for the current note to finish, then try again.");
        return false;
    }

    // Inline rename in the note list: the open note keeps its title in the editor's save.
    void renameFromList(NoteId note, const std::string& title) {
        if (quick_ || !organizeReady()) return;
        if (note == note_.id) {
            if (manualTitle_ == title) return;
            manualTitle_ = title;
            refreshTitle();
            changed();
            flush();
            return;
        }
        change_ = {Mutation::renameNote, 0, title};
        aim(Action::organize, note);
    }

    // book 0: the new notebook row; otherwise a rename.
    void nameBookFromList(NoteId book, const std::string& name) {
        if (quick_ || !organizeReady()) return;
        change_ = book ? LibraryChange{Mutation::rename, book, name} : LibraryChange{Mutation::create, 0, name, newBookLook()};
        request(Action::organize);
    }

    void moveFromList(NoteId note, NoteId book) {
        if (quick_ || !organizeReady()) return;
        change_ = {Mutation::move, book};
        if (note == note_.id) request(Action::organize);
        else aim(Action::organize, note);
    }

    // The paper Settings chose for new notebooks; nothing copies Inbox's look, as before U4.
    std::optional<Appearance> newBookLook() const {
        const int paper = newPaper_;
        if (paper < 0 || paper > 2) return std::nullopt;
        Appearance look;
        look.face = paper == 1 ? Face::reading : Face::handwriting;
        look.ruled = paper != 1;
        look.cursive = paper == 0;
        return look;
    }

    // ---- chrome=new U4: the Settings page ------------------------------------------------------
    void ensureSettings() {
        if (settings_.created()) return;
        settings_.create(window_, theme_, chromeFonts_, SettingsView::Host{
            [this](UINT id) {
                command(id);
                savePreferences();
            },
            [this] {
                SettingsState state;
                state.theme = themeChoice_;
                state.zoom = surface_.zoom;
                state.autoformat = autoformat_;
                state.hideToolbar = hideTyping_;
                state.toolbar = toolbarOn_;
                state.wrap = wrapped_;
                state.hotkey = hotkey_;
                state.motion = static_cast<int>(motionMode_);
                state.newPaper = newPaper_;
                const auto* journal = journalBook();
                state.journal = !journal ? L"Journal" : journal->id == 1 ? L"Inbox" : fromUtf8(journal->title);
                state.quickBook = bookName(quickBook_ ? quickBook_ : 1);
                state.library = preferences_.parent_path().wstring();
                state.autoBackup = autoBackup_;
                state.usualFolder = backupFolder_.empty();
                state.backups = backupFolder().wstring();
                state.backupStatus = backupStatus();
                state.version = versionText();
                return state;
            },
            [this](int paper) {
                newPaper_ = paper;
                savePreferences();
            },
            [this] { ShellExecuteW(window_, L"explore", preferences_.parent_path().c_str(), nullptr, nullptr, SW_SHOWNORMAL); },
            [this] { closeSettings(); },
            [this](HWND button) { chooseJournal(button); },
            [this](HWND button) {
                if (const auto book = pickBook(button, quickBook(quickBook_) ? quickBook_ : 1)) keepQuickBook(book);
            },
            [this](int id) { backupSetting(id); }});
    }

    // ---- chrome=new U6: the daily backup -------------------------------------------------------
    std::filesystem::path backupFolder() const {
        return backupFolder_.empty() ? preferences_.parent_path() / L"Backups" : std::filesystem::path(backupFolder_);
    }

    UINT backupDelay() const {
        const auto test = profile_.empty() ? std::wstring{} : environment(L"PAPERLY_TEST_BACKUP_DELAY");
        return test.empty() ? backupFirst : static_cast<UINT>(std::wcstoul(test.c_str(), nullptr, 10));
    }

    void backUpToday() {
        KillTimer(window_, backupTimer);
        if (!modern() || !autoBackup_) return;
        // Not beside Quick Note, nor before the library has opened.
        if (quick_ || loading_ || lastError_ == Operation::initialize || lastError_ == Operation::restoreLibrary) {
            SetTimer(window_, backupTimer, backupDelay(), nullptr);
            return;
        }
        if (backup_.running()) return;  // Its answer sets the timer.
        backupCopying_ = backupFolder_;
        if (backup_.start(window_, preferences_.parent_path(), backupFolder_)) trace_.mark("BackupStarted");
        else SetTimer(window_, backupTimer, backupLater, nullptr);
    }

    void backedUp() {
        const auto outcome = backup_.take();
        if (!outcome) return;
        // One that ended as the folder was changed says nothing about the new folder.
        if (outcome->state == BackupState::stopped || backupCopying_ != backupFolder_) {
            trace_.mark("BackupStopped");
            if (autoBackup_) SetTimer(window_, backupTimer, quick_ ? backupDelay() : 1000, nullptr);
            return;
        }
        if (autoBackup_) SetTimer(window_, backupTimer, backupLater, nullptr);
        const bool failed = outcome->state == BackupState::failed || outcome->state == BackupState::missing;
        if (failed) {
            backupProblem_ = outcome->state == BackupState::missing ? L"The folder is not there. Connect its drive, or choose another folder." :
                outcome->problem == StoreProblem::full ? L"The drive is full." :
                outcome->problem == StoreProblem::access ? L"Paperly cannot write to the folder." :
                outcome->problem == StoreProblem::invalid ? L"The library did not pass its checks. Use Back up now to try it yourself." :
                L"The copy could not be finished.";
            // Said once a session; Settings keeps saying it.
            if (!std::exchange(backupTold_, true) && !quick_) {
                toast_.show(L"Today\u2019s backup was not made", L"Settings", backupSettingsCommand);
                announce(window_, (std::wstring(L"Today\u2019s backup was not made. ") + backupProblem_).c_str(), Urgency::important);
            }
        } else {
            backupProblem_.clear();
            if (outcome->when && outcome->when != lastBackup_) {
                lastBackup_ = outcome->when;
                savePreferences();
            }
        }
        if (settingsOpen_) settings_.refresh();
        trace_.mark(failed ? "BackupFailed" : outcome->state == BackupState::saved ? "BackupSaved" : "BackupNotNeeded");
    }

    std::wstring backupStatus() const {
        std::wstring text = L"No daily copy yet.";
        if (lastBackup_) {
            const auto time = static_cast<std::time_t>(lastBackup_);
            SYSTEMTIME now{};
            GetLocalTime(&now);
            std::tm local{};
            if (localtime_s(&local, &time) == 0) {
                SYSTEMTIME then{};
                then.wYear = static_cast<WORD>(local.tm_year + 1900);
                then.wMonth = static_cast<WORD>(local.tm_mon + 1);
                then.wDay = static_cast<WORD>(local.tm_mday);
                then.wHour = static_cast<WORD>(local.tm_hour);
                then.wMinute = static_cast<WORD>(local.tm_min);
                text = L"Last daily copy: " + friendlyDate(then, now) + L".";
            }
        }
        if (autoBackup_ && !backupProblem_.empty()) text = L"Today\u2019s backup was not made. " + backupProblem_ + L" Paperly tries again every hour. " + text;
        return text;
    }

    void backupSetting(int id) {
        if (id == settingsOpenBackups) {
            // Before the first copy there is no folder yet, so the data folder opens.
            std::error_code error;
            const auto folder = std::filesystem::is_directory(backupFolder(), error) ? backupFolder() : preferences_.parent_path();
            ShellExecuteW(window_, L"explore", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
        if (id == settingsAutoBackup) autoBackup_ = !autoBackup_;
        else {
            std::wstring folder;
            if (id == settingsChangeFolder) {
                folder = chooseBackupFolder(window_, backupFolder()).wstring();
                if (folder.empty()) return;
                if (folder == (preferences_.parent_path() / L"Backups").wstring()) folder.clear();
            }
            if (folder == backupFolder_) return;
            backupFolder_ = std::move(folder);
            lastBackup_ = 0;  // Nothing is known about this folder yet.
        }
        backupProblem_.clear();
        backupTold_ = false;
        savePreferences();
        // A copy under way was for the old choice. The new one is made right away.
        backup_.stop();
        backupArmed_ = true;
        if (autoBackup_ && !backup_.running()) SetTimer(window_, backupTimer, 1000, nullptr);
    }

    static std::wstring versionText() {
        std::wstring exe(32768, L'\0');
        exe.resize(GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size())));
        DWORD ignored{};
        const auto size = GetFileVersionInfoSizeW(exe.c_str(), &ignored);
        std::vector<unsigned char> data(size);
        VS_FIXEDFILEINFO* info{};
        UINT length{};
        if (!size || !GetFileVersionInfoW(exe.c_str(), 0, size, data.data()) ||
            !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) || !info) return L"";
        return std::to_wstring(HIWORD(info->dwFileVersionMS)) + L"." + std::to_wstring(LOWORD(info->dwFileVersionMS)) + L"." +
               std::to_wstring(HIWORD(info->dwFileVersionLS));
    }

    void openSettings() {
        if (quick_ || composing_) return;
        closePages();
        ensureSettings();
        if (palette_.isOpen()) palette_.close();
        closePopups();
        if (findBar_.visible()) findBar_.close();
        settingsOpen_ = true;
        library_.drawerOpen = false;
        panels_.studying = false;
        settings_.show(true);
        library_.settingsShown(true);
        layout();
        settings_.focus();
        trace_.mark("SettingsOpen");
    }

    void openBackupSettings() {
        toast_.hide();
        if (!settingsOpen_) openSettings();
        if (settingsOpen_) settings_.focusBackups();
    }

    void closeSettings() {
        if (!settingsOpen_) return;
        settingsOpen_ = false;
        settings_.show(false);
        library_.settingsShown(false);
        layout();
        if (shownStyle(editor_)) SetFocus(editor_);
        trace_.mark("SettingsClosed");
    }

    // ---- chrome=new U5: the Study panel, revision in place and Review ---------------------------
    struct Revision {
        struct Item {
            std::wstring prompt;
            int start{}, end{};  // The answer: a paragraph, or a whole block of code.
            bool last{}, revealed{};
        };
        std::vector<Item> items;
        std::size_t current{};
        bool panel{};  // The Study panel was already open.
    };

    void closePages() {
        endRevision();
        closeSettings();
        closeReview();
        closeSort();
        closeVersions();
    }

    void indicateMarks() {
        panels_.indicate(document_);
        if (modern() && panels_.studying && study_.created()) study_.refresh(document_);
    }

    void ensureStudy() {
        if (study_.created()) return;
        study_.create(window_, theme_, chromeFonts_, StudyView::Host{
            [this](UINT id) { command(id); },
            [this](UINT id, int value, bool outline) { studyMark(id, value, outline); },
            [this](int index) { showQuestion(static_cast<std::size_t>(index)); }});
    }

    void studyMark(UINT id, int value, bool outline) {
        if (!editable_ || composing_ || revision_ || session_.pending() != Action::none) return;
        if (outline) return jump(value);
        if (value < 0 || static_cast<std::size_t>(value) >= document_.annotations().size()) return;
        const auto index = static_cast<std::size_t>(value);
        auto mark = document_.annotations()[index];
        if (id == gotoMark) {
            if (mark.at >= 0) jump(mark.at);
            else status(L"Place the caret in the answer paragraph and choose Reattach to caret.");
            return;
        }
        const auto range = selection();
        if (id == StudyView::renameMark) {
            const auto draft = note_.draft;
            const auto label = askText(mark.question ? L"Edit question" : L"Rename ribbon", mark.question ? L"Question" : L"Ribbon name (optional)",
                                       mark.label, !mark.question, 512);
            if (!label || *label == mark.label || draft != note_.draft || !editable_ || index >= document_.annotations().size()) return;
            mark.label = *label;
        } else if (id == reattach) {
            mark.at = range.start;
            mark.context.clear();
        }
        document_.annotate(range, index, id == removeMark ? std::nullopt : std::optional(mark));
        changed();
        status(id == removeMark ? (mark.question ? L"Question removed. Ctrl+Z in the note brings it back." : L"Ribbon removed. Ctrl+Z in the note brings it back.") :
               id == reattach ? L"Reattached to the paragraph at the caret" : L"Saved the new wording");
        SetFocus(study_.list());
    }

    void beginRevision() {
        if (quick_ || revision_) return;
        Revision next;
        const auto& styles = document_.styles();
        for (const auto& a : document_.annotations()) {
            if (!a.question || a.at < 0) continue;
            auto first = document_.blockAt(a.at), last = first;
            if (styles[first].role == Role::code) {
                while (first > 0 && styles[first - 1].role == Role::code) --first;
                while (last + 1 < styles.size() && styles[last + 1].role == Role::code) ++last;
            }
            next.items.push_back({fromUtf8(a.label), document_.start(first), document_.start(last + 1), last + 1 == styles.size(), false});
        }
        if (focus_) toggleFocus();
        ensureStudy();
        if (next.items.empty()) {
            panels_.studying = true;
            study_.open(StudyTab::questions, document_);
            resizePanels();
            SetFocus(study_.list());
            status(L"Add or reattach a question to begin.");
            return;
        }
        std::ranges::stable_sort(next.items, {}, &Revision::Item::start);
        next.panel = panels_.studying;
        if (findBar_.visible()) findBar_.close();
        closePopups();
        motion_.stop("revision");
        library_.drawerOpen = false;
        library_.aside(revisionMode);
        slips_.create(window_);
        revisionBar_.create(window_, theme_, chromeFonts_, [this] { endRevision(); });
        revision_ = std::move(next);
        enableEditing(editable_);
        showCard();
        const auto anchor = topAnchor(editor_);
        layout();
        restoreAnchor(editor_, anchor);
        queueCode(true);
        SetFocus(study_.revealButton());
        showQuestion(0);
        trace_.mark("RevisionBegin");
    }

    void endRevision() {
        if (!revision_) return;
        const bool panel = revision_->panel;
        const bool focused = study_.hasFocus() || GetFocus() == revisionBar_.endButton() || GetFocus() == editor_;
        revision_.reset();
        slips_.hide();
        revisionBar_.hide();
        library_.aside(0);
        panels_.studying = panel;
        study_.endRevision(document_);
        enableEditing(editable_);
        const auto anchor = topAnchor(editor_);
        layout();
        restoreAnchor(editor_, anchor);
        InvalidateRect(editor_, nullptr, TRUE);
        queueCode(true);
        if (focused) SetFocus(editor_);
        trace_.mark("RevisionEnd");
    }

    void showCard() {
        RevisionCard card;
        for (const auto& item : revision_->items) card.rows.push_back({item.prompt, item.revealed});
        card.current = revision_->current;
        card.shown = revision_->items[revision_->current].revealed;
        study_.revise(card);
    }

    // Puts the slips over every answer that is not on show. Two questions can share a paragraph:
    // it is open while one of them is revealed and current, or once all of them are.
    void coverAnswers() {
        if (!revision_) return;
        const auto& items = revision_->items;
        const auto& now = items[revision_->current];
        std::vector<Slip> covers;
        for (std::size_t i = 0; i < items.size();) {
            const auto first = i;
            bool all = true;
            for (; i < items.size() && items[i].start == items[first].start; ++i) all = all && items[i].revealed;
            const bool current = revision_->current >= first && revision_->current < i;
            if (all || (current && now.revealed)) continue;
            const auto& item = items[current ? revision_->current : first];
            covers.push_back({item.start, item.end, item.last, static_cast<int>(current ? revision_->current : first), current, item.prompt});
        }
        if (slips_.sync(editor_, covers, surface_.zoom, static_cast<int>(GetDpiForWindow(window_)))) return;
        ShowWindow(editor_, SW_HIDE);
        endRevision();
        status(L"Revision stopped because an answer could not be covered.");
    }

    // Moves the page without drawing between the scroll and the new place of the slips.
    template<class Move>
    LRESULT quietly(Move&& move) {
        SendMessageW(editor_, WM_SETREDRAW, FALSE, 0);
        const LRESULT result = move();
        SendMessageW(editor_, WM_SETREDRAW, TRUE, 0);
        coverAnswers();
        InvalidateRect(editor_, nullptr, TRUE);
        return result;
    }

    void showQuestion(std::size_t index) {
        if (!revision_ || index >= revision_->items.size()) return;
        revision_->current = index;
        showCard();
        const auto& item = revision_->items[index];
        quietly([&] {
            RECT view{};
            GetClientRect(editor_, &view);
            POINTL at{};
            SendMessageW(editor_, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&at), item.start);
            if (at.y < 0 || at.y > view.bottom * 2 / 3) {
                const auto line = SendMessageW(editor_, EM_EXLINEFROMCHAR, 0, item.start);
                const auto top = SendMessageW(editor_, EM_GETFIRSTVISIBLELINE, 0, 0);
                SendMessageW(editor_, EM_LINESCROLL, 0, std::max<LRESULT>(0, line - 2) - top);
            }
            return LRESULT{};
        });
        trace_.mark("RevisionQuestion");
    }

    void revealQuestion() {
        auto& item = revision_->items[revision_->current];
        if (!item.revealed) {
            item.revealed = true;
            showCard();
            coverAnswers();
            InvalidateRect(editor_, nullptr, TRUE);
            const auto text = document_.text().substr(static_cast<std::size_t>(item.start),
                std::min<std::size_t>(1000, static_cast<std::size_t>(item.end - item.start)));
            announce(study_.revealButton(), (L"Answer: " + std::wstring(text.begin(), text.end())).c_str());
            trace_.mark("RevisionReveal");
        } else if (revision_->current + 1 < revision_->items.size()) showQuestion(revision_->current + 1);
        else endRevision();
    }

    bool revisionKey(const MSG& message) {
        if (message.message != WM_KEYDOWN || GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0) return false;
        if (message.wParam == VK_ESCAPE) {
            endRevision();
            return true;
        }
        const auto focus = GetFocus();
        const bool here = focus == editor_ || focus == window_ || focus == study_.revealButton() || focus == study_.list() || !focus;
        if (!here && !(study_.hasFocus() && message.wParam != VK_SPACE)) return false;
        const auto count = revision_->items.size(), at = revision_->current;
        switch (message.wParam) {
        case VK_SPACE:
            if (!(message.lParam & (1 << 30))) revealQuestion();
            return true;
        case VK_LEFT: showQuestion((at + count - 1) % count); return true;
        case VK_RIGHT: showQuestion((at + 1) % count); return true;
        default: return false;
        }
    }

    // True when revision mode handled the command. Anything that needs the page back ends it first.
    bool revisionCommand(UINT id) {
        const auto count = revision_->items.size(), at = revision_->current;
        if (id >= slipBase) {
            const auto question = slips_.question(id);
            if (question < 0) return true;
            if (static_cast<std::size_t>(question) == at) revealQuestion();
            else showQuestion(static_cast<std::size_t>(question));
            SetFocus(study_.revealButton());
            return true;
        }
        if (id >= firstMarker && id < firstMarker + 128) return true;
        if ((id >= roleBase && id <= checklistCommand) || (id >= alignBase && id <= unnestCommand) ||
            (id >= italicCommand && id <= highlightCommand)) id = undoCommand;
        switch (id) {
        case studyReveal: revealQuestion(); return true;
        case studyBack: showQuestion((at + count - 1) % count); return true;
        case studyForward: showQuestion((at + 1) % count); return true;
        case revisionMode:
        case panelClose: endRevision(); return true;
        case undoCommand: case redoCommand: case cutCommand: case copyCommand: case pasteCommand: case pasteCode:
        case pastePlain: case ribbon: case question: case dateCommand: case copyMarkdown: case copyForAi:
        case copyCodeCommand: case toggleTaskCommand: case linkCommand: case unlinkCommand: case openLinkCommand:
            status(L"End revision to work on the page.");
            return true;
        case saveCommand: case retryCommand: case copyFileCommand: case exitCommand: case zoomIn: case zoomOut: case zoomReset:
        case systemTheme: case lightTheme: case darkTheme: case paletteCommand: case commandPalette: case searchLibrary:
        case leaveCommand: case toggleSidebar: case keyboardCommand: case hotkeyDefault: case hotkeyAlternate: case hotkeyOff:
            return false;
        default:
            if (id >= motionBase && id <= motionBase + 3) return false;
            endRevision();
            return false;
        }
    }

    // The editor during revision: it scrolls, and nothing else.
    std::optional<LRESULT> revisionInput(UINT message, WPARAM wParam, LPARAM lParam) {
        switch (message) {
        case WM_SETFOCUS:
            // Keep the caret, and a screen reader following it, out of the covered text.
            DefSubclassProc(editor_, message, wParam, lParam);
            if (const auto button = study_.revealButton(); shownStyle(button)) SetFocus(button);
            return 0;
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN:
            SetFocus(study_.revealButton());
            return 0;
        case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: case WM_CONTEXTMENU: case WM_MOUSEMOVE:
            return 0;
        case WM_MOUSEWHEEL: {
            if (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL) return std::nullopt;
            UINT lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
            wheel_ += GET_WHEEL_DELTA_WPARAM(wParam) * static_cast<int>(std::min(lines, 20u));
            const int step = wheel_ / WHEEL_DELTA;
            wheel_ -= step * WHEEL_DELTA;
            if (step) quietly([&] { return SendMessageW(editor_, EM_LINESCROLL, 0, -step); });
            return 0;
        }
        case WM_VSCROLL:
            return quietly([&] { return DefSubclassProc(editor_, message, wParam, lParam); });
        default: return std::nullopt;
        }
    }

    // Review: every due question, one at a time, across notebooks.
    void openReview(bool focus) {
        if (quick_) return;
        if (reviewOpen_) {
            if (focus) review_.focus();
            return;
        }
        if (!editable_ || composing_ || loading_ || session_.pending() != Action::none) {
            status(L"Wait for the current note to finish, then open Review again.");
            return;
        }
        if (focus_) toggleFocus();
        if (library_.drawerOpen) focus = true;
        closePages();
        if (!review_.created()) review_.create(window_, theme_, chromeFonts_, ReviewView::Host{
            [this](unsigned limit) { return dueQuestions(preferences_.parent_path(), limit, std::time(nullptr)); },
            [this](NoteId note, std::int64_t key) { return reviewAnswer(preferences_.parent_path(), note, key); },
            [this](const DueQuestion& q, const ReviewState& state) { gradeQuestion(q, state); },
            [this](const DueQuestion& q) { return rewordQuestion(q); },
            [this](const DueQuestion& q) { openQuestion(q); },
            [this] { closeReview(); },
            [this](const char* mark) { trace_.mark(mark); }});
        if (palette_.isOpen()) palette_.close();
        closePopups();
        if (findBar_.visible()) findBar_.close();
        reviewOpen_ = true;
        reviewFocus_ = focus;
        library_.drawerOpen = false;
        panels_.studying = false;
        library_.aside(reviewCommand);
        // Questions added a moment ago count too: save first when the note has changes.
        if (session_.dirty() || working_) {
            reviewWaiting_ = true;
            if (!working_) flush();
            if (errorButtons_ || !working_) startReview();
        } else startReview();
    }

    void startReview() {
        reviewWaiting_ = false;
        if (!reviewOpen_) return;
        try {
            review_.start();
        } catch (...) {
            closeReview();
            status(L"Review could not read the library. Try again.");
            return;
        }
        review_.show(true);
        layout();
        if (reviewFocus_) review_.focus();
        trace_.mark("ReviewOpen");
    }

    void closeReview() {
        if (!reviewOpen_) return;
        reviewOpen_ = reviewWaiting_ = false;
        const bool focused = review_.hasFocus();
        review_.show(false);
        library_.aside(0);
        layout();
        if (focused && shownStyle(editor_)) SetFocus(editor_);
        if (!panels_.blocked) panels_.refresh();
        trace_.mark("ReviewClosed");
    }

    // ---- chrome=new U6: Ctrl+Tab, back and forward ------------------------------------------
    std::vector<Hit> sessionNotes(const std::vector<NoteId>& ids, std::size_t limit, bool fill) {
        try {
            return liveNotes(preferences_.parent_path(), ids, limit, fill);
        } catch (...) {
            status(L"The library could not be read. Try again.");
            return {};
        }
    }

    // The nearest note in that direction that is not in Trash.
    void stepNote(bool back) {
        if (quick_) return;
        if (!switching()) trail_.settle();
        const auto ids = trail_.toward(back, note_.id);
        const auto notes = ids.empty() ? std::vector<Hit>{} : sessionNotes(ids, 1, false);
        if (notes.empty()) {
            if (!switching()) status(back ? L"No earlier note in this session" : L"No later note in this session");
            return;
        }
        trail_.step(back, notes.front().note);
        openFromPalette(notes.front());
    }

    // held: Ctrl+Tab opened it, and letting go of Ctrl opens the chosen note.
    void openSwitcher(bool held, bool backward = false) {
        if (quick_) return;
        closePopups();
        // The open note comes first, so that one press leads to the one before it.
        const auto notes = sessionNotes(trail_.recent(), linkRows, true);
        const bool open = !notes.empty() && notes.front().note == note_.id;
        if (notes.size() < (open ? 2u : 1u)) {
            status(L"There is no other note to switch to");
            return;
        }
        if (!switcher_.created()) switcher_.create(window_, theme_, chromeFonts_, [this] { switchNote(); }, LinkMenu::switcher);
        switcherHeld_ = held;
        const auto last = notes.size() - 1;
        switcher_.openCentred(notes, backward ? last : open ? 1 : 0);
        trace_.mark("SwitcherOpen");
    }

    void switchNote() {
        const auto* chosen = switcher_.chosen();
        if (!chosen) return switcher_.close();
        const auto hit = *chosen;
        switcher_.close();
        openFromPalette(hit);
    }

    bool switcherKey(const MSG& message) {
        const bool down = message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN;
        if (!switcher_.visible()) {
            if (message.message != WM_KEYDOWN || message.wParam != VK_TAB || quick_ || GetKeyState(VK_CONTROL) >= 0 ||
                GetKeyState(VK_MENU) < 0) return false;
            openSwitcher(true, GetKeyState(VK_SHIFT) < 0);
            return true;
        }
        if (message.message == WM_KEYUP && message.wParam == VK_CONTROL && switcherHeld_) {
            switchNote();
            return false;
        }
        const bool press = message.message == WM_LBUTTONDOWN || message.message == WM_RBUTTONDOWN || message.message == WM_MBUTTONDOWN ||
                           message.message == WM_NCLBUTTONDOWN || message.message == WM_NCRBUTTONDOWN;
        if (press && message.hwnd != switcher_.handle()) switcher_.close();
        if (!down) return false;
        switch (message.wParam) {
        case VK_TAB: switcher_.move(GetKeyState(VK_SHIFT) < 0 ? -1 : 1); return true;
        case VK_UP: switcher_.move(-1); return true;
        case VK_DOWN: switcher_.move(1); return true;
        case VK_RETURN: switchNote(); return true;
        case VK_ESCAPE: switcher_.close(); return true;
        case VK_CONTROL: case VK_SHIFT: return true;
        default: switcher_.close(); return false;
        }
    }

    // ---- chrome=new U6: Sort Inbox ----------------------------------------------------------
    void openSort() {
        if (quick_ || !organizeReady()) return;
        if (focus_) toggleFocus();
        closePages();
        ensurePalette();  // It gives the reader its folder.
        if (!sort_.created()) sort_.create(window_, theme_, chromeFonts_, SortView::Host{
            [this] { return inboxQueue(preferences_.parent_path()); },
            [this](NoteId note) { return inboxCard(preferences_.parent_path(), note); },
            [this](NoteId note) {
                LibraryQuery query;
                query.suggestFor = sortAsked_ = note;
                reader_.request(Channel::sort, query);
            },
            [this](NoteId note, const LibraryChange& change) { return sortWrite(Action::organize, note, change); },
            [this](NoteId note, bool trashed) { return sortWrite(trashed ? Action::trash : Action::reinstate, note, {}); },
            [this](NoteId note) { return sortNewBook(note); },
            [this](const std::vector<Notebook>& books) { return moveSheet(sheetEnv(), books, 1, false, std::nullopt); },
            [this] {
                closeSort();
                // The open note went to Trash from here: show the latest one, as Trash does elsewhere.
                if (std::exchange(sortEmptied_, false) && !note_.id && !session_.dirty() && organizeReady()) load(0);
                else if (shownStyle(editor_)) SetFocus(editor_);
            },
            [this] {
                closeSort();
                status(L"Sort Inbox could not read the library. Try again.");
            },
            [this](const char* mark) { trace_.mark(mark); }});
        if (palette_.isOpen()) palette_.close();
        closePopups();
        if (findBar_.visible()) findBar_.close();
        sortOpen_ = true;
        sortEmptied_ = false;
        library_.drawerOpen = false;
        panels_.studying = false;
        if (panels_.place() != 1) panels_.selectBook(1);
        library_.aside(sortCommand);
        // The open note may be in Inbox: what was just typed is saved before it is shown.
        if (session_.dirty() || working_) {
            sortWaiting_ = true;
            if (!working_) flush();
            if (errorButtons_ || !working_) startSort();
        } else startSort();
    }

    void startSort() {
        sortWaiting_ = false;
        if (!sortOpen_) return;
        sort_.show(true);
        layout();
        try {
            sort_.start();
        } catch (...) {
            closeSort();
            status(L"Sort Inbox could not read the library. Try again.");
            return;
        }
        if (!sortOpen_) return;
        sort_.focus();
        trace_.mark("SortOpen");
    }

    void closeSort() {
        if (!sortOpen_) return;
        sortOpen_ = sortWaiting_ = false;
        reader_.cancel(Channel::sort);
        const bool focused = sort_.hasFocus();
        sort_.show(false);
        library_.aside(0);
        layout();
        if (focused && shownStyle(editor_)) SetFocus(editor_);
        if (!panels_.blocked) panels_.refresh();
        trace_.mark("SortClosed");
    }

    bool sortWrite(Action action, NoteId note, const LibraryChange& change) {
        if (!organizeReady() || working_) return false;
        change_ = change;
        sorting_ = note;
        aim(action, note);
        if (working_ || session_.pending() == action) return true;
        sorting_ = 0;
        return false;
    }

    // The notebook is made first; its completion moves the note.
    bool sortNewBook(NoteId note) {
        const auto name = askText(L"New notebook", L"Name", "", false, 256, std::nullopt, L"Create and move");
        if (!name || !sortOpen_) return false;
        return sortWrite(Action::organize, note, {Mutation::create, 0, *name, newBookLook()});
    }

    void sortSuggested(std::uint64_t serial) {
        const auto result = reader_.take(Channel::sort, serial);
        if (result && result->page && sortOpen_) sort_.suggested(sortAsked_, result->page->suggested);
    }

    // A write from Sort Inbox is done. The page may be closed by now; the open note still has to follow.
    void sorted(const Completion& result, NoteId note) {
        enableEditing(true);
        const auto kind = result.change.kind;
        if (result.operation == Operation::organize && kind == Mutation::create) {
            if (!sortWrite(Action::organize, note, {Mutation::move, result.change.notebook})) sort_.failed(L"The note was not moved. Try again.");
            return;
        }
        if (note == note_.id && result.operation == Operation::organize && kind == Mutation::move) {
            note_.notebook = result.change.notebook;
            defaults_ = result.defaults;
            if (!appearance_) palette();
        } else if (note == note_.id && result.operation == Operation::trash) {
            defaults_ = inboxDefaults_;
            const bool focused = sort_.hasFocus();
            replace(std::nullopt);
            enableEditing(true);
            sortEmptied_ = true;
            // An empty page takes the focus; hidden behind this one it would swallow the next key.
            if (sortOpen_ && focused) sort_.focus();
        }
        panels_.refresh();
        sort_.done();
    }

    // ---- chrome=new U6: Version history -----------------------------------------------------
    // The open note was saved before its versions were listed, so the library holds what is on the page.
    void openVersions(const std::vector<RevisionInfo>& revisions) {
        closePages();
        if (focus_) toggleFocus();
        ensurePalette();  // It gives the reader its folder.
        if (!versions_.created()) versions_.create(window_, theme_, chromeFonts_, VersionsView::Host{
            [this](std::int64_t version) {
                LibraryQuery query;
                query.versionOf = note_.id;
                query.version = version;
                reader_.request(Channel::versions, query);
            },
            [this](std::int64_t version) {
                if (working_ || !organizeReady()) return false;
                enableEditing(false);
                Work work;
                work.operation = Operation::restoreNote;
                work.note.id = note_.id;
                work.revisionId = version;
                work.batch = newToken();
                submit(std::move(work));
                return true;
            },
            [this] {
                closeVersions();
                SetFocus(editor_);
            },
            [this](const char* mark) { trace_.mark(mark); }});
        if (palette_.isOpen()) palette_.close();
        closePopups();
        if (findBar_.visible()) findBar_.close();
        library_.drawerOpen = false;
        panels_.studying = false;
        versionsOpen_ = true;
        library_.aside(historyCommand);
        const auto& text = document_.text();
        versions_.open(revisions, std::ranges::count_if(text, [](char16_t c) { return (c & 0xfc00) != 0xdc00; }));
        layout();
        versions_.focus();
        trace_.mark("VersionsOpen");
    }

    void closeVersions() {
        if (!versionsOpen_) return;
        versionsOpen_ = false;
        reader_.cancel(Channel::versions);
        const bool focused = versions_.hasFocus();
        versions_.hide();
        library_.aside(0);
        layout();
        if (focused && shownStyle(editor_)) SetFocus(editor_);
        trace_.mark("VersionsClosed");
    }

    void versionRead(std::uint64_t serial) {
        auto result = reader_.take(Channel::versions, serial);
        if (result && versionsOpen_) versions_.show(result->page ? std::move(result->page->version) : std::nullopt);
    }

    void gradeQuestion(const DueQuestion& q, const ReviewState& state) {
        if (q.note == note_.id) {
            document_.reviewed(state);
            for (auto& a : note_.annotations) if (a.review.key == state.key) a.review = state;
        }
        panels_.page.due = std::max(0, panels_.page.due - 1);
        library_.dueChanged();
        worker_->review({q.note, state, {}});
    }

    std::optional<std::string> rewordQuestion(const DueQuestion& q) {
        const auto wording = askText(L"Edit question", L"Question", q.prompt, false, 512);
        if (!wording || *wording == q.prompt || !reviewOpen_) return std::nullopt;
        if (q.note != note_.id) {
            worker_->review({q.note, q.review, *wording});
            return wording;
        }
        const auto& marks = document_.annotations();
        const auto found = std::ranges::find_if(marks, [&](const Annotation& a) { return a.review.key == q.review.key; });
        if (found == marks.end() || !editable_) return std::nullopt;
        auto mark = *found;
        mark.label = *wording;
        document_.annotate(selection(), static_cast<std::size_t>(found - marks.begin()), mark);
        changed();
        return wording;
    }

    void openQuestion(const DueQuestion& q) {
        closeReview();
        openKey_ = q.review.key;
        Hit hit;
        hit.note = q.note;
        const bool here = q.note == note_.id;
        openFromPalette(hit);
        if (here || !destination_) locateQuestion();
    }

    // After Open note in Review: the question's paragraph.
    void locateQuestion() {
        const auto key = std::exchange(openKey_, 0);
        if (!key) return;
        for (const auto& a : document_.annotations()) if (a.review.key == key && a.at >= 0) return jump(a.at);
    }

    void reviewsFailed(const std::vector<ReviewJob>& jobs) {
        if (jobs.empty()) return;
        bool grades{};
        for (const auto& job : jobs) {
            if (job.prompt) continue;
            grades = true;
            ++panels_.page.due;
            if (reviewOpen_) review_.failed(job.review.key);
        }
        library_.dueChanged();
        const auto text = grades ? L"The last grade was not saved. The question will come again." : L"The question's new wording was not saved.";
        toast_.show(text, L"Close", 0);
        announce(window_, text, Urgency::important);
    }


    // chrome=new: the Export sheet, after the save barrier as the classic dialog.
    void exportFromSheet() {
        const auto file = publishing::exportSheet(sheetEnv(), preferences_.parent_path(), note_);
        if (!file) return;
        exported_ = *file;
        toast_.show(L"Exported \u201C" + file->filename().wstring() + L"\u201D", L"Show in folder", exportShowCommand);
        trace_.mark("ExportSaved");
    }

    void trashToast() {
        if (!trashed_) return;
        toast_.show(L"Moved \u201C" + trashed_->title + L"\u201D to Trash", L"Undo", undoTrash);
    }

    void undoTrashCommand() {
        toast_.hide();
        if (!trashed_ || quick_) return;
        if (!editable_ || composing_ || session_.pending() != Action::none) {
            status(L"Wait for the current note to finish, then undo from Trash.");
            return;
        }
        const auto trashed = *std::exchange(trashed_, std::nullopt);
        if (trashed.active) {
            loadId_ = trashed.note;
            request(Action::reinstate);
        } else aim(Action::reinstate, trashed.note);
    }

    std::wstring openName() const {
        return !manualTitle_.empty() ? fromUtf8(manualTitle_) : note_.title.empty() ? std::wstring(L"Untitled") : fromUtf8(note_.title);
    }

    // A move or a removed notebook, with Undo (U7). Called before the list is read again: the
    // name of a moved row is still in it. A change that was itself an undo offers nothing.
    void organizeToast(const Completion& result) {
        if (!modern() || quick_ || !result.inverse) return;
        const auto& change = result.change;
        std::wstring text;
        if (change.kind == Mutation::move) {
            if (change.position || result.inverse->notebook == change.notebook) return;
            std::wstring name = L"Untitled";
            if (result.noteId == note_.id) name = openName();
            else for (const auto& hit : panels_.page.hits)
                if (hit.note == result.noteId && !hit.title.empty()) name = fromUtf8(hit.title);
            const auto* book = panels_.book(change.notebook);
            text = L"Moved \u201C" + name + L"\u201D to " + (change.notebook == 1 || !book ? std::wstring(L"Inbox") : fromUtf8(book->title));
        } else {
            text = L"Removed \u201C" + fromUtf8(result.inverse->removed->title) + L"\u201D";
        }
        organized_ = Organized{result.noteId, *result.inverse};
        toast_.show(text, L"Undo", undoOrganize);
    }

    void undoOrganizeCommand() {
        toast_.hide();
        if (!organized_ || quick_) return;
        if (!organizeReady()) return;
        undoing_ = *std::exchange(organized_, std::nullopt);
        change_ = undoing_.change;
        if (change_.kind == Mutation::move && undoing_.note != note_.id) aim(Action::organize, undoing_.note);
        else request(Action::organize);
    }

    // The notebook is back. Its note that was open is opened again.
    bool notebookRestored(const Completion& result) {
        const auto book = result.change.notebook;
        const auto undone = std::exchange(undoing_, Organized{});
        if (undone.journal) keepJournal(book);
        if (undone.quickBook) keepQuickBook(book);
        trace_.mark("NotebookRestored");
        if (undone.reopen) {
            panels_.selectBook(book);
            load(undone.reopen);
            return true;
        }
        const bool held = result.change.removed && std::ranges::any_of(result.change.removed->notes,
            [this](const RemovedBook::Item& item) { return item.note == note_.id; });
        if (held && note_.id && note_.notebook == 1) {
            note_.notebook = book;
            defaults_ = result.defaults;
            if (!appearance_) palette();
        }
        return false;
    }

    void status(const wchar_t* value, bool spoken = true) const {
        if (!status_) return;
        wchar_t current[256]{};
        GetWindowTextW(status_, current, 256);
        if (wcscmp(current, value) == 0) return;
        SetWindowTextW(status_, value);
        if (quick_ && modern()) placeStatus();
        if (chrome_ != ChromeStyle::modern) NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, status_, OBJID_CLIENT, CHILDID_SELF);
        else if (spoken) announce(status_, value, errorButtons_ ? Urgency::important : Urgency::polite);
    }

    // Quiet saving (U3): chrome=new keeps "Saved" in the footer and shows "Saving…" only when
    // changes have waited 400 ms. Neither is announced. Classic keeps its Phase 8 messages.
    enum class Saving { unsaved, saving, saved };
    void saveState(Saving state) {
        if (!modern()) {
            status(state == Saving::unsaved ? L"Unsaved changes" : state == Saving::saving ? L"Saving\u2026" : savedStatus().c_str());
            return;
        }
        if (state == Saving::saved) {
            KillTimer(window_, quietTimer);
            quietArmed_ = false;
            status(savedStatus().c_str(), false);
            return;
        }
        if (!quietArmed_) quietArmed_ = SetTimer(window_, quietTimer, quietDelay, nullptr) != 0;
    }

    // chrome=new says what failed and why in a banner above the paper (U7); the footer keeps to a word.
    void problem(Operation operation, std::optional<StoreProblem> reason) {
        const bool save = operation == Operation::save || operation == Operation::saveView;
        const bool unsaved = save || session_.dirty() || failedSave_;
        Banner::Content content;
        content.action = L"Retry";
        content.command = retryCommand;
        if (unsaved) content.copy = copyFileCommand;
        const bool copied = copySavedGeneration_ && copySavedGeneration_ == session_.generation();
        if (!reason) {
            content.title = L"This note is too long to save.";
            content.detail = L"Your text is safe in this window. Shorten it, or save a copy somewhere else.";
        } else if (conflict_) {
            content.title = L"This note changed on disk.";
            content.detail = L"Your text is safe in this window. Keep both saves it as a new note.";
            content.action = L"Keep both";
            content.command = recoverCommand;
        } else {
            switch (operation) {
            case Operation::save: case Operation::saveView: content.title = L"Couldn\u2019t save."; break;
            case Operation::load: content.title = L"Couldn\u2019t open the note."; break;
            case Operation::initialize: content.title = L"Couldn\u2019t open your library."; break;
            case Operation::backup: content.title = L"Couldn\u2019t make the backup."; break;
            case Operation::restoreLibrary: content.title = L"Couldn\u2019t restore the library."; break;
            case Operation::inbox: case Operation::trashList: case Operation::history: case Operation::preview:
                content.title = L"Couldn\u2019t read your library."; break;
            default: content.title = L"Couldn\u2019t make that change."; break;
            }
            const std::wstring safe = unsaved ? L"Your text is safe in this window. " : L"";
            const std::wstring copy = unsaved ? L", or save a copy somewhere else." : L".";
            switch (*reason) {
            case StoreProblem::busy:
                content.title += L" The library is busy.";
                content.detail = safe + L"Close the other program that uses it and retry" + copy;
                break;
            case StoreProblem::full:
                content.title += L" The disk is full.";
                content.detail = safe + L"Free some space and retry" + copy;
                break;
            case StoreProblem::access:
                content.title += L" The library folder can\u2019t be reached.";
                content.detail = safe + L"Check the folder and retry" + copy;
                break;
            case StoreProblem::invalid:
                content.detail = safe + L"The library is damaged or needs a newer Paperly. Use File > Restore Library.";
                break;
            case StoreProblem::conflict:
                content.detail = safe + L"It changed since it was read. Retry" + copy;
                break;
            default: content.detail = safe + L"Retry" + copy; break;
            }
        }
        if (copied) content.detail = L"A copy is saved. The note in your library still needs attention.";
        chromeFonts_.create(GetDpiForWindow(window_));
        banner_.create(window_, theme_, chromeFonts_);
        banner_.show(std::move(content));
        bannerFor_ = operation;
        bannerReason_ = reason;
        status(unsaved ? L"Not saved" : L"Needs attention", false);
    }

    // hold keeps the banner while a retry is on its way: it goes when the problem has.
    void errorActions(bool show, bool hold = false) {
        errorButtons_ = show;
        if (!show) conflict_ = false;
        EnableMenuItem(bar_, recoverCommand, MF_BYCOMMAND |
                       (lookupCommand(recoverCommand)->enabled(commandState()) ? MF_ENABLED : MF_GRAYED));
        if (!show && !hold) banner_.hide();
        for (const auto button : {retry_, copyFile_}) ShowWindow(button, show && !modern() ? SW_SHOW : SW_HIDE);
        layout();
    }

    void enableEditing(bool allowed) {
        editable_ = allowed;
        SendMessageW(editor_, EM_SETREADONLY, !allowed || revision_, 0);
    }

    void ready(bool capture) {
        enableEditing(true);
        SetFocus(editor_);
        trace_.mark(capture ? "EditorCanAcceptInput" : "RestoredNoteEditable");
        if (modern() && !formatBar_.created() && !std::exchange(chromeQueued_, true)) SetTimer(window_, chromeTimer, 1, nullptr);
        if (modern() && autoBackup_ && !std::exchange(backupArmed_, true)) SetTimer(window_, backupTimer, backupDelay(), nullptr);
        // Chrome drawn through Canvas starts only after the editor takes input.
        if (probeWanted_ && !std::exchange(probePosted_, true)) PostMessageW(window_, probeMessage, 0, 0);
    }

    static LRESULT CALLBACK probeProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        auto* self = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_ERASEBKGND) return 1;
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        if (message == WM_PAINT && self) {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(window, &paint);
            self->paintProbe(dc);
            EndPaint(window, &paint);
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    void createProbe() {
        if (probe_) return;
        WNDCLASSEXW kind{};
        kind.cbSize = sizeof(kind);
        kind.lpfnWndProc = probeProc;
        kind.hInstance = instance_;
        kind.lpszClassName = probeClass;
        RegisterClassExW(&kind);
        probe_ = CreateWindowExW(0, probeClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0, window_,
                                 reinterpret_cast<HMENU>(static_cast<UINT_PTR>(probeId)), instance_, nullptr);
        if (!probe_) return;
        SetWindowLongPtrW(probe_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        describeControl(probe_, L"Canvas probe", ROLE_SYSTEM_GRAPHIC, STATE_SYSTEM_READONLY);
        probeCanvas_ = std::make_unique<Canvas>();
        probeCanvas_->attach(probe_);
        trace_.mark("ProbeCreated");
        layout();
        ShowWindow(probe_, SW_SHOWNA);
        repaintProbe();
    }

    // Draws a full frame now. WM_PAINT never arrives on a desktop with no visible region,
    // so forced frames paint through GetDC: every renderer still does all of its drawing.
    void repaintProbe() {
        if (const auto dc = GetDC(probe_)) {
            paintProbe(dc);
            ReleaseDC(probe_, dc);
        }
    }

    void paintProbe(HDC dc) {
        const auto started = Clock::now();
        const auto dpi = GetDpiForWindow(probe_);
        const auto d = [dpi](int value) { return MulDiv(value, static_cast<int>(dpi), 96); };
        const auto& t = theme_;
        probeCanvas_->paint(probe_, dc, t[Token::mica], [&](Canvas& c) {
            const RECT search{d(8), d(8), d(232), d(42)};
            c.fillRound(search, static_cast<float>(d(8)), t[Token::surface]);
            c.icon(Icon::search, d(18), d(17), d(16), t[Token::inkSecondary]);
            c.text(L"Search notes and commands", {d(42), d(8), d(224), d(42)}, font_, t[Token::inkSecondary],
                   DT_SINGLELINE | DT_VCENTER);
            c.focusRing(search, static_cast<float>(d(8)), t[Token::accent], dpi);
            const RECT button{d(240), d(7), d(352), d(43)};
            c.fillRound(button, static_cast<float>(d(6)), t[Token::accent]);
            c.icon(Icon::plus, d(252), d(17), d(16), t[Token::onAccent]);
            c.text(L"New note", {d(274), d(7), d(348), d(43)}, font_, t[Token::onAccent], DT_SINGLELINE | DT_VCENTER);
            int x = d(10), y = d(52);
            for (std::size_t i = 0; i < iconCount; ++i) {
                c.icon(static_cast<Icon>(i), x, y, d(i % 2 ? 16 : 20), t[Token::ink]);
                x += d(22);
                if (x + d(20) > d(352)) {
                    x = d(10);
                    y += d(22);
                }
            }
            c.strokeRound({d(2), d(48), d(358), d(122)}, static_cast<float>(d(12)), t[Token::rule], 1.f);
        });
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started).count();
        char name[64]{};
        std::snprintf(name, sizeof(name), "CanvasFrame.%ls.%lld", rendererName(probeCanvas_->renderer()),
                      static_cast<long long>(elapsed));
        trace_.mark(name);
        if (!std::exchange(probePainted_, true)) trace_.mark("ProbePainted");
    }

    void setMode() {
        if (!quick_) {
            panels_.create(window_,preferences_.parent_path());
            if (font_) panels_.font(font_);
            if (!menusAttached_) {
                InsertMenuW(libraryMenu_,0,MF_BYPOSITION|MF_POPUP,reinterpret_cast<UINT_PTR>(organizeMenu_),L"&Organize");
                AppendMenuW(bar_,MF_POPUP,reinterpret_cast<UINT_PTR>(studyMenu_),L"&Study");
                menusAttached_ = true;
            }
        } else {
            panels_.cancel();
            if (menusAttached_) {
                RemoveMenu(libraryMenu_,0,MF_BYPOSITION);
                RemoveMenu(bar_,GetMenuItemCount(bar_)-1,MF_BYPOSITION);
                menusAttached_ = false;
            }
        }
        DrawMenuBar(window_);
        if (modern()) {
            formatBar_.quick(quick_);
            closePopups();
        }
        SetWindowTextW(window_, quick_ ? L"Quick Note - Paperly" : L"Paperly");
        ShowWindow(quickButton_, quick_ ? SW_HIDE : SW_SHOW);
        ShowWindow(done_, quick_ ? SW_SHOW : SW_HIDE);
        ShowWindow(inbox_, quick_ ? SW_HIDE : SW_SHOW);
        layout();
        refreshTitle();
    }

    void refreshTitle() const {
        const auto title = !manualTitle_.empty() ? fromUtf8(manualTitle_) :
            note_.title.empty() ? (quick_ ? L"Quick Note" : L"New note") : fromUtf8(note_.title);
        SetWindowTextW(title_, title.c_str());
    }

    void configureHotkey(UINT selection) {
        UnregisterHotKey(window_, hotkeyId);
        UINT chosen = selection;
        if (chosen == hotkeyDefault && !RegisterHotKey(window_, hotkeyId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'N')) {
            chosen = hotkeyAlternate;
        }
        if (chosen == hotkeyAlternate &&
            !RegisterHotKey(window_, hotkeyId, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'N')) {
            chosen = hotkeyOff;
        }
        CheckMenuRadioItem(hotkeys_, hotkeyDefault, hotkeyOff, chosen, MF_BYCOMMAND);
        hotkey_ = chosen;
        // chrome=new remembers the choice; it applies again at the next start.
        shortcut_ = static_cast<int>(selection - hotkeyDefault);
        if (modern() && settingsOpen_) savePreferences();
        if (chosen != selection) {
            status(chosen == hotkeyAlternate ? L"Quick Note shortcut changed to Ctrl+Alt+Shift+N."
                                             : L"Shortcut unavailable. Use Start menu Quick Note.");
        }
    }

    void indent(bool outdent) {
        const auto range = selection();
        if (!outdent && range.start == range.end) {
            SendMessageW(editor_, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"\t"));
            return;
        }
        const auto first = document_.blockAt(range.start);
        const auto last = document_.lastSelected(range);
        if (!outdent && toUtf8(std::wstring(document_.text().begin(), document_.text().end())).size() + last - first + 1 > editorLimit) {
            status(L"Indentation would exceed the note limit.");
            return;
        }
        if (!checkpointApplying_ && !document_.canRetain({document_.start(first), range.end})) {
            requestCheckpoint(range, [this, outdent] { indent(outdent); });
            return;
        }
        TextRange result;
        if (!document_.indentCode(range, outdent, result)) return;
        replacing_ = true;
        const auto& text = document_.text();
        loadEditorText(editorLines({text.begin(), text.end()}));
        project();
        SendMessageW(editor_, EM_SETSEL, result.start, result.end);
        SendMessageW(editor_, EM_SCROLLCARET, 0, 0);
        replacing_ = false;
        changed();
    }

    void format(UINT id) {
        if (!editable_ || composing_) return;
        const auto range = selection();
        bool applied{};
        if (id >= italicCommand && id <= highlightCommand) {
            const auto bit = id - italicCommand;
            if (range.start == range.end) {
                document_.breakTyping();
                inlineMask_ ^= 1u << bit;
                updateMenus();
                refreshFormat();
                SetFocus(editor_);
                return;
            }
            applied = document_.toggle(range, static_cast<SpanKind>(bit));
        } else {
            const bool role = id >= roleBase && id <= checklistCommand;
            const bool align = id >= alignBase && id <= alignBase + 3;
            BlockStyle value{};
            if (role) value.role = static_cast<Role>(id - roleBase);
            if (align) value.alignment = static_cast<Alignment>(id - alignBase);
            applied = document_.format(range, value, role, align, (id == nestCommand) - (id == unnestCommand));
        }
        if (applied) {
            project(document_.blockAt(range.start), document_.lastSelected(range));
            changed();
        }
        updateMenus();
        refreshFormat();
        SetFocus(editor_);
        if (applied && id == highlightCommand && document_.marked(range, SpanKind::highlight))
            motion_.mark(note_.id, surface_, document_, range, true);
    }

    void appearance(UINT id) {
        if (!editable_ || composing_) return;
        auto value = surface_.appearance;
        if (id == personalFont) {
            auto family = value.family.empty() ? surface_.body : fromUtf8(value.family);
            const auto draft = note_.draft;
            if (modern()) {
                const auto chosen = fontSheet(sheetEnv(), family, std::nullopt);
                if (!chosen || draft != note_.draft || !editable_) return;
                family = *chosen;
            } else if (!pickFont(window_, family) || draft != note_.draft || !editable_) return;
            value.face = Face::personal;
            value.family = toUtf8(family);
        } else if (id == ruledPaper) value.ruled = !value.ruled;
        else if (id == cursiveTitle) value.cursive = !value.cursive;
        else if (id >= inkBase && id <= inkBase + 3) value.ink = static_cast<Ink>(id - inkBase);
        else if (id >= readingFont && id <= codeFont) value.face = static_cast<Face>(id - readingFont);
        const auto next = id == inheritCommand ? std::optional<Appearance>{} : std::optional{value};
        if (next == appearance_) return;
        appearance_ = next;
        palette();
        changed();
        SetFocus(editor_);
    }

    void command(UINT id) {
        if (modern() && modernCommand(id)) return;
        if (id >= motionBase && id <= motionBase + 3) {
            motionMode_ = static_cast<MotionMode>(id - motionBase);
            motion_.settings(motionMode_);
            updateMenus();
            return;
        }
        if (id >= firstMarker && id < firstMarker+128 && !quick_) {
            const auto index = panels_.marker(id);
            if (index >= 0) {
                panelCommand(studyPanel);
                SendMessageW(panels_.item(marksList),LB_SETCURSEL,index,0);
            }
            return;
        }
        if (id >= searchLibrary && id <= hideLibrary) {
            if (!quick_) panelCommand(id);
            return;
        }
        if ((id >= roleBase && id <= checklistCommand) || (id >= alignBase && id <= unnestCommand) ||
            (id >= italicCommand && id <= highlightCommand)) return format(id);
        if ((id >= inkBase && id <= inkBase + 3) || (id >= readingFont && id <= ruledPaper) ||
            id == personalFont || id == cursiveTitle || id == inheritCommand) return appearance(id);
        switch (id) {
        case moreCommand: {
            RECT bounds{};
            GetWindowRect(moreButton_, &bounds);
            updateMenus();
            const auto chosen = TrackPopupMenu(formatMenu_, TPM_RETURNCMD | TPM_NONOTIFY, bounds.left, bounds.bottom,
                                               0, window_, nullptr);
            SetFocus(editor_);
            if (chosen) command(chosen);
            break;
        }
        case focusCommand: toggleFocus(); break;
        case leaveCommand:
            if (focus_) toggleFocus();
            if (modern() && !quick_) {
                cycleRegions(GetKeyState(VK_SHIFT) < 0);
                break;
            }
            if (!quick_ && (panels_.left || panels_.right)) {
                std::vector<HWND> areas;
                if (panels_.left) areas.push_back(panels_.item(searchBox));
                if ((GetWindowLongW(editor_,GWL_STYLE) & WS_VISIBLE)) areas.push_back(editor_);
                if (panels_.right) areas.push_back(panels_.item(marksList));
                const auto current = panels_.hasFocus() ? panels_.item(searchBox) :
                    panels_.inStudy() ? panels_.item(marksList) : editor_;
                const auto i = std::ranges::find(areas,current) - areas.begin();
                SetFocus(areas[(i + (GetKeyState(VK_SHIFT) < 0 ? areas.size()-1 : 1)) % areas.size()]);
                break;
            }
            if (const auto next = GetNextDlgTabItem(window_, GetFocus(), GetKeyState(VK_SHIFT) < 0)) SetFocus(next);
            break;
        case defaultsCommand:
            if (editable_ && !composing_) request(Action::defaults);
            break;
        case pasteCode: paste(PasteAs::code); break;
        case sourceCommand: {
            if (!editable_ || composing_) return;
            auto value = fromUtf8(source_);
            const auto draft = note_.draft;
            if (modern()) {
                const auto edited = noteInfo();
                if (!edited) break;
                value = *edited;
            } else if (!editSource(window_, value)) break;
            if (draft == note_.draft && editable_ && source_ != toUtf8(value)) {
                source_ = toUtf8(value);
                changed();
            }
            break;
        }
        case zoomReset:
        case zoomIn:
        case zoomOut: {
            if (composing_) return;
            const auto anchor = topAnchor(editor_);
            const auto zoom = id == zoomReset ? 100 : std::clamp(surface_.zoom + (id == zoomIn ? 10 : -10), 50, 300);
            if (SendMessageW(editor_, EM_SETZOOM, zoom, 100)) surface_.zoom = zoom;
            restoreAnchor(editor_, anchor);
            updateMenus();
            InvalidateRect(editor_, nullptr, TRUE);
            break;
        }
        case systemTheme:
        case lightTheme:
        case darkTheme:
            themeChoice_ = id;
            palette();
            break;
        case wordWrap: {
            const auto first = SendMessageW(editor_, EM_GETFIRSTVISIBLELINE, 0, 0);
            const auto anchor = SendMessageW(editor_, EM_LINEINDEX, first, 0);
            wrapOverride_ = !wrapped_;
            setWrap(*wrapOverride_);
            const auto line = SendMessageW(editor_, EM_EXLINEFROMCHAR, 0, anchor);
            SendMessageW(editor_, EM_LINESCROLL, 0, line - SendMessageW(editor_, EM_GETFIRSTVISIBLELINE, 0, 0));
            break;
        }
        case recoverCommand: recoverDraft(); break;
        case findCommand: openFind(); break;
        case nextCommand: findMatch(true); break;
        case previousCommand: findMatch(false); break;
        case saveCommand: flush(true); break;
        case quickCommand: activate(Launch::quick); break;
        case doneCommand: if (quick_) closeWindow(); break;
        case inboxCommand: if (quick_) request(Action::inbox); else panelCommand(searchLibrary); break;
        case retryCommand: retry(); break;
        case copyFileCommand: saveRecoveryCopy(); break;
        case exitCommand: closeWindow(true); break;
        case pasteCommand: paste(); break;
        case copyCommand: copySelection(false); break;
        case cutCommand: copySelection(true); break;
        case undoCommand: historyStep(false); break;
        case redoCommand: historyStep(true); break;
        case historyCommand: request(Action::history); break;
        case trashListCommand:
            if (quick_) request(Action::trashList);
            else showLibrary(-1);
            break;
        case exportCommand:
            if (export_.active()) export_.open(window_, preferences_.parent_path(), note_);
            else if (editable_ && !errorButtons_) request(Action::exportText);
            else if (errorButtons_) status(L"Retry the save before exporting. Save Copy can keep the current text.");
            break;
        case trashCommand: {
            const auto focus = GetFocus();
            if (note_.id && MessageBoxW(window_, L"Move the current note to Trash?", L"Paperly",
                                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
                restoreSearch_ = focus == panels_.item(searchBox);
                request(Action::trash);
            }
            if (focus && (GetWindowLongW(focus,GWL_STYLE) & WS_VISIBLE)) SetFocus(focus);
            break;
        }
        case emptyTrashCommand:
            if (confirmed(L"Empty Trash", L"Permanently delete every note in Trash? This cannot be undone.", L"Empty Trash",
                          true, L"Permanently remove the notes in Trash?", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2))
                request(Action::emptyTrash);
            break;
        case backupCommand: chooseLibraryFile(false); break;
        case restoreLibraryCommand: chooseLibraryFile(true); break;
        case hotkeyDefault:
        case hotkeyAlternate:
        case hotkeyOff: configureHotkey(id); break;
        }
    }

    void showLibrary(NoteId notebook) {
        if (focus_) toggleFocus();
        panels_.studying = false;
        const bool opening = !panels_.left;
        panels_.drawer = panels_.sidebar = true;
        resizePanels();
        panels_.focusSearch(notebook);
        if (opening && panels_.left) {
            motion_.chrome(Effect::sidebar, note_.id, panels_.left, brush_, true);
            motion_.present(note_.id);
        }
    }

    void jump(int start, int length = 0) {
        document_.breakTyping();
        if (panels_.drawer || !(GetWindowLongW(editor_,GWL_STYLE) & WS_VISIBLE)) {
            panels_.drawer = false;
            panels_.studying = false;
            resizePanels();
        }
        SetFocus(editor_);
        SendMessageW(editor_,EM_SETSEL,start,start+length);
        SendMessageW(editor_,EM_SCROLLCARET,0,0);
        motion_.mark(note_.id, surface_, document_, {start, start + length}, false);
    }

    void locateHit() {
        const auto h = std::move(*destination_);
        destination_.reset();
        if (!h.block || note_.id != h.note) return;
        const auto& ids = document_.blocks();
        const auto found = std::ranges::find(ids,h.block);
        if (found == ids.end()) {
            status(L"The paragraph has changed. Search again.");
            return;
        }
        const auto i = static_cast<std::size_t>(found-ids.begin());
        const auto begin = document_.start(i);
        const auto end = document_.start(i+1) - (i+1 < ids.size() ? 1 : 0);
        auto at = static_cast<std::size_t>(begin + h.offset);
        if (at + h.match.size() > static_cast<std::size_t>(end) || document_.text().compare(at,h.match.size(),h.match))
            at = document_.text().find(h.match,begin);
        if (at == std::u16string::npos || at + h.match.size() > static_cast<std::size_t>(end)) {
            jump(begin);
            status(L"The match changed. Search again.");
        } else jump(static_cast<int>(at),static_cast<int>(h.match.size()));
    }

    void panelCommand(UINT id) {
        if (id == searchLibrary) return showLibrary(0);
        if (id == hideLibrary || id == toggleSidebar) {
            if (id == toggleSidebar && !panels_.left) return showLibrary(panels_.query.notebook);
            if (panels_.left) motion_.chrome(Effect::sidebar, note_.id, panels_.left, brush_, false);
            panels_.drawer = panels_.sidebar = false;
            resizePanels();
            SetFocus(editor_);
            motion_.present(note_.id);
            return;
        }
        if (id == bookMenu) {
            RECT bounds{};
            GetWindowRect(panels_.item(bookMenu),&bounds);
            const auto choice = TrackPopupMenu(organizeMenu_,TPM_RETURNCMD|TPM_NONOTIFY,
                                                bounds.left,bounds.bottom,0,window_,nullptr);
            if (choice) command(choice);
            return;
        }
        if (id == panelClose) {
            panels_.studying = false;
            resizePanels();
            SetFocus(editor_);
            return;
        }
        if (id == openHit && switching() && !lastError_ && panels_.query.notebook >= 0) {
            // A save barrier or a reader can still be in flight. Only bind the final selection.
            if (const auto h = panels_.selected()) {
                if (!navigationInput_.empty()) return;
                loadId_ = h->note;
                destination_ = h;
                trace_.mark("SwitchRetarget");
            }
            return;
        }
        if (!editable_ || composing_ || session_.pending() != Action::none) return;
        if (id == openHit) {
            const auto h = panels_.selected();
            if (!h) return;
            const bool trash = panels_.query.notebook < 0;
            if (trash && !modern() && MessageBoxW(window_,L"Restore this note to its notebook?",L"Paperly Trash",
                                                  MB_YESNO|MB_ICONQUESTION) != IDYES) return;
            panels_.drawer = false;
            library_.drawerOpen = false;
            resizePanels();
            if (!trash && h->note == note_.id) {
                destination_ = h;
                locateHit();
                SetFocus(editor_);
                return;
            }
            loadId_ = h->note;
            destination_ = h;
            if (!trash) SetFocus(editor_);
            request(trash ? Action::reinstate : Action::openNote);
            return;
        }
        if (id == studyPanel || id == outline) {
            if (focus_) toggleFocus();
            panels_.drawer = false;
            if (modern()) {
                panels_.studying = true;
                ensureStudy();
                study_.open(id == outline ? StudyTab::outline : study_.tab() == StudyTab::outline ? StudyTab::questions : study_.tab(), document_);
                resizePanels();
                SetFocus(study_.list());
                return;
            }
            panels_.study(document_,id == outline);
            resizePanels();
            SetFocus(panels_.item(marksList));
            return;
        }
        const auto range = selection();
        const auto draft = note_.draft;
        if (id == ribbon || id == question) {
            const bool q = id == question;
            auto label = askText(q ? L"Margin question" : L"Bookmark ribbon",
                                 q ? L"Question about the current paragraph" : L"Ribbon name (optional)",{},!q,512,
                                 modern() ? std::optional(caretAnchor()) : std::nullopt, q ? L"Add question" : L"Add ribbon");
            if (!label || draft != note_.draft || !editable_) return;
            document_.annotate(range,document_.annotations().size(),Annotation{range.start,q,*label});
            changed();
            SetFocus(editor_);
            status(q ? L"Question added" : L"Ribbon added");
            return;
        }
        if (id == gotoMark || id == removeMark || id == reattach) {
            const auto index = panels_.mark();
            if (index < 0) return;
            if (panels_.showingOutline) return jump(index);
            auto mark = document_.annotations().at(index);
            if (id == gotoMark) {
                if (mark.at >= 0) jump(mark.at);
                else status(L"Place the caret in the answer paragraph and choose Reattach.");
                return;
            }
            mark.at = range.start;
            mark.context.clear();
            document_.annotate(range,index,id == removeMark ? std::nullopt : std::optional(mark));
            changed();
            return;
        }
        if (id == revisionMode && modern()) return beginRevision();
        if (id == revisionMode) {
            ShowWindow(editor_,SW_HIDE);
            review(window_,document_);
            layout();
            SetFocus(editor_);
            return;
        }
        if (id == renamePage) {
            if (modern() && !quick_ && note_.id && library_.renameNote(note_.id)) return;
            const auto value = askText(L"Rename note",L"Title (clear to use the first line)",manualTitle_,true,256,
                                       modern() ? std::optional(titleAnchor()) : std::nullopt);
            if (value && draft == note_.draft && editable_ && manualTitle_ != *value) {
                manualTitle_ = *value;
                refreshTitle();
                changed();
                flush();
            }
            return;
        }
        if (id == newPage) {
            newBook_ = panels_.query.notebook > 0 ? panels_.query.notebook : 1;
            const auto book = panels_.book(newBook_);
            newDefaults_ = book ? book->defaults : inboxDefaults_;
            panels_.dismiss();
            library_.drawerOpen = false;
            resizePanels();
            request(Action::newNote);
            return;
        }
        LibraryChange change;
        if (id == createBook) {
            if (modern() && library_.newBook()) return;
            const auto name = askText(L"New notebook",L"Notebook name",{},false,256,{},L"Create");
            if (!name) return;
            change = {Mutation::create,0,*name,modern() ? newBookLook() : std::nullopt};
        } else if (id == movePage || id == pageUp || id == pageDown) {
            if (!note_.id && !session_.dirty()) {
                status(L"Write or name this note first.");
                return;
            }
            change = {id == pageUp ? Mutation::up : Mutation::down,note_.notebook};
            if (id == movePage) {
                auto current = Note{};
                current.notebook = note_.notebook;
                current.appearance = appearance_;
                const auto focus = GetFocus();
                const auto target = modern() ?
                    moveSheet(sheetEnv(), panels_.page.books, note_.notebook, appearance_.has_value(), titleAnchor()) :
                    chooseDestination(window_,panels_.page.books,current);
                if (focus && (GetWindowLongW(focus,GWL_STYLE) & WS_VISIBLE)) SetFocus(focus);
                if (!target) return;
                restoreSearch_ = focus == panels_.item(searchBox);
                change = {Mutation::move,target};
            }
        } else if (id == renameBook || id == removeBook || id == bookUp || id == bookDown) {
            const auto book = panels_.book(panels_.query.notebook);
            if (!book || book->id <= 1) {
                status(L"Select a notebook other than Inbox first.");
                return;
            }
            change = {id == bookUp ? Mutation::bookUp : Mutation::bookDown,book->id};
            if (id == renameBook) {
                if (modern() && library_.renameNotebook()) return;
                const auto name = askText(L"Rename notebook",L"Notebook name",book->title);
                if (!name) return;
                change = {Mutation::rename,change.notebook,*name};
            } else if (id == removeBook) {
                const auto message = L"Remove “" + fromUtf8(book->title) +
                    L"”?\n\nYes moves its notes to Inbox.\nNo sends them to Trash.\nCancel keeps the notebook.";
                int result = IDCANCEL;
                if (modern()) {
                    ConfirmSpec spec;
                    spec.title = L"Remove notebook";
                    spec.message = L"Remove \u201C" + fromUtf8(book->title) + L"\u201D? Its notes can move to Inbox or go to Trash.";
                    spec.buttons = {{IDCANCEL, L"Cancel", ButtonLook::secondary},
                                    {IDNO, L"Send notes to Trash", ButtonLook::secondary},
                                    {IDYES, L"Move notes to Inbox", ButtonLook::primary}};
                    result = confirmSheet(sheetEnv(), spec);
                } else {
                    result = MessageBoxW(window_,message.c_str(),L"Remove notebook",MB_YESNOCANCEL|MB_DEFBUTTON3|MB_ICONWARNING);
                }
                if (result != IDYES && result != IDNO) return;
                change.kind = result == IDYES ? Mutation::remove : Mutation::discard;
            }
        } else return;
        if (draft != note_.draft || !editable_) return;
        change_ = std::move(change);
        request(Action::organize);
    }

    void openFind() {
        if (modern()) return openFindBar();
        if (findWindow_) { SetForegroundWindow(findWindow_); return; }
        find_.lStructSize = sizeof(find_);
        find_.hwndOwner = window_;
        find_.lpstrFindWhat = query_;
        find_.wFindWhatLen = static_cast<WORD>(std::size(query_));
        find_.Flags = FR_DOWN | (find_.Flags & (FR_MATCHCASE | FR_WHOLEWORD));
        findWindow_ = FindTextW(&find_);
        if (!findWindow_) status(L"Could not open Find.");
    }

    void findMatch(bool forward, bool typing = false) {
        if (!query_[0]) { openFind(); return; }
        if (!editable_ || composing_) return;
        document_.breakTyping();
        const auto range = selection();
        const auto length = editorLength(editor_);
        const auto flags = (find_.Flags & (FR_MATCHCASE | FR_WHOLEWORD)) | (forward ? FR_DOWN : 0);
        FINDTEXTEXW match{};
        match.lpstrText = query_;
        auto search = [&](int start, int end) {
            match.chrg = {start, end};
            return SendMessageW(editor_, EM_FINDTEXTEXW, flags, reinterpret_cast<LPARAM>(&match)) >= 0;
        };
        if (!search(typing || !forward ? range.start : range.end, forward ? length : 0) &&
            !search(forward ? 0 : length, forward ? length : 0)) {
            if (modern()) findBar_.count(0, 0, false);
            else status(L"No match in this note.");
            return;
        }
        SendMessageW(editor_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&match.chrgText));
        if (modern()) countMatches(match.chrgText.cpMin);
        SendMessageW(editor_, EM_SCROLLCARET, 0, 0);
        motion_.mark(note_.id, surface_, document_, {match.chrgText.cpMin, match.chrgText.cpMax}, false);
        if (!errorButtons_) {
            if (modern()) saveState(session_.dirty() ? Saving::unsaved : Saving::saved);
            else status(session_.dirty() ? L"Unsaved changes" : L"Saved to Inbox");
        }
    }

    void recoverDraft() {
        if (!conflict_ || working_ || composing_ || !failedSave_) return;
        const auto body = codeUnits(readEditor(editor_));
        if (!completeUnicode(body)) return;
        Note draft;
        draft.draft = newToken();
        EditorDocument recovered;
        recovered.reset(body, {}, document_.spans(), document_.styles(), document_.annotations());
        document_ = std::move(recovered);
        note_ = std::move(draft);
        failedSave_.reset();
        errorActions(false);
        if (session_.pending() != Action::quick && session_.pending() != Action::openNote) session_.take();
        checkpointEdit_ = {};
        changed();
        flush(true);
    }

    void saveRecoveryCopy() {
        const auto draft = note_.draft;
        const auto generation = session_.generation();
        if (saveCopy(window_, readEditor(editor_)) && draft == note_.draft && generation == session_.generation()) {
            copySavedGeneration_ = generation;
            if (errorButtons_ && modern()) {
                problem(bannerFor_, bannerReason_);
                layout();
            } else {
                status(errorButtons_ ? recoveredCopyStatus : L"Copy saved.");
            }
        }
    }

    TextRange selection() const {
        CHARRANGE range{};
        SendMessageW(editor_, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&range));
        // Rich Edit includes its implicit final paragraph mark in Select All.
        const int limit = static_cast<int>(document_.text().size());
        return {std::clamp(static_cast<int>(range.cpMin), 0, limit), std::clamp(static_cast<int>(range.cpMax), 0, limit)};
    }

    static std::u16string codeUnits(std::wstring_view text) {
        return {text.begin(), text.end()};
    }

    static bool completeUnicode(const std::u16string& text) {
        for (std::size_t index = 0; index < text.size(); ++index) {
            const auto value = text[index];
            if (value < 0xd800 || value > 0xdfff) continue;
            if (value >= 0xdc00 || ++index == text.size() || text[index] < 0xdc00 || text[index] > 0xdfff) return false;
        }
        return true;
    }

    void reconcileControl(TextRange hint, TextRange before) {
        const auto actual = codeUnits(readEditor(editor_));
        if (completeUnicode(actual) && document_.reconcile(actual, hint, before)) {
            project();
            changed();
        }
    }

    LRESULT nativeEdit(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        if (replacing_ || composing_ || nativeEditing_) return DefSubclassProc(window, message, wParam, lParam);
        const auto before = selection();
        if (!checkpointApplying_ && editable_ && before.start != before.end &&
            (message == WM_CHAR || (message == WM_KEYDOWN && (wParam == VK_DELETE || wParam == VK_RETURN))) &&
            !document_.canRetain(before)) {
            requestCheckpoint(before, [this, message, wParam, lParam] { SendMessageW(editor_, message, wParam, lParam); });
            return 0;
        }
        nativeChanged_ = false;
        nativeEditing_ = true;
        const auto result = DefSubclassProc(window, message, wParam, lParam);
        nativeEditing_ = false;
        if (!nativeChanged_) return result;
        if (message == WM_SETTEXT) {
            reconcileControl({-1, -1}, before);
            return result;
        }

        const int length = editorLength(editor_);
        const int prior = static_cast<int>(document_.text().size());
        auto range = before;
        if (range.start == range.end && length < prior) {
            range.start = selection().start;
            range.end = range.start + prior - length;
        }
        const int inserted = length - prior + range.end - range.start;
        if (range.start >= 0 && range.end <= prior && inserted >= 0) {
            const int beforeGuard = std::max(0, range.start - 12);
            const int afterGuard = std::min(12, prior - range.end);
            try {
                const auto first = codeUnits(readEditorRange(editor_, beforeGuard, range.start));
                const auto last = codeUnits(readEditorRange(editor_, range.start + inserted,
                                                             range.start + inserted + afterGuard));
                if (document_.text().compare(beforeGuard, first.size(), first) == 0 &&
                    document_.text().compare(range.end, last.size(), last) == 0) {
                    const auto text = codeUnits(readEditorRange(editor_, range.start, range.start + inserted));
                    if (completeUnicode(text)) {
                        const bool typing = message == WM_CHAR && wParam >= 32 && range.start == range.end;
                        const auto time = GetTickCount64();
                        if (time - lastTyping_ >= 750) document_.breakTyping();
                        const auto marks = typing || message == EM_REPLACESEL ? inlineMask_ : 0;
                        if (document_.replace(range, text, before, typing, {}, marks)) {
                            if (!typing || inlineMask_ || !document_.spans().empty()) {
                                project(document_.blockAt(range.start), document_.blockAt(range.start + inserted));
                            }
                            changed();
                        }
                        if (typing) lastTyping_ = time;
                        return result;
                    }
                }
            } catch (const std::logic_error&) {
                // A native change may expand the range around a composed character.
            } catch (const std::runtime_error&) {
                // A range read can include half of a character while Rich Edit is composing it.
            }
        }
        reconcileControl(range, before);
        return result;
    }

    void setWrap(bool wrap) {
        if (wrap == wrapped_) return;
        SendMessageW(editor_, EM_SETTARGETDEVICE, 0, wrap ? 0 : 1);
        SendMessageW(editor_, EM_SHOWSCROLLBAR, SB_HORZ, !wrap);
        CheckMenuItem(viewMenu_, wordWrap, MF_BYCOMMAND | (wrap ? MF_CHECKED : MF_UNCHECKED));
        wrapped_ = wrap;
    }

    static bool defaultWrap(std::wstring_view value) {
        // Moving to the last character forces synchronous layout of every visual
        // line. Prefer one line per paragraph for dense notes, except long runs.
        if (value.size() < 256 * 1024) return true;
        std::size_t lines = 1, start = 0;
        for (std::size_t i = 0; i < value.size(); ++i) {
            if (i - start > 32768) return true;
            if (value[i] == L'\r') {
                ++lines;
                start = i + 1;
            }
        }
        return lines < 2000;
    }

    bool loadEditorText(const std::wstring& value) {
        const bool wrap = wrapOverride_ ? *wrapOverride_ : defaultWrap(value);
        if (!wrap) setWrap(false);
        // Automatic font assignment scans the entire mixed-script buffer. Keep
        // normal font fallback and restore the user's input options before typing.
        const bool bulk = value.size() >= bulkText && !composing_;
        const auto lang = SendMessageW(editor_, EM_GETLANGOPTIONS, 0, 0);
        if (bulk) SendMessageW(editor_, EM_SETLANGOPTIONS, 0, lang & ~IMF_AUTOFONT);
        surface_.prepare(editor_);
        fresh_ = true;
        const auto ok = SendMessageW(editor_, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(value.c_str()));
        if (bulk) SendMessageW(editor_, EM_SETLANGOPTIONS, 0, lang);
        if (wrap) setWrap(true);
        return ok != 0;
    }

    bool historyStep(bool redo) {
        if (!editable_ || composing_) return false;
        auto range = selection();
        HistoryEdit edit;
        if (!(redo ? document_.redo(range, &edit) : document_.undo(range, &edit))) return false;
        const bool full = static_cast<std::size_t>(edit.inserted) >= bulkText ||
                          static_cast<std::size_t>(edit.replaced.end - edit.replaced.start) >= bulkText ||
                          (edit.replaced.start == 0 && edit.replaced.end == editorLength(editor_));
        const auto first = document_.text().begin() + (full ? 0 : edit.replaced.start);
        auto text = editorLines({first, full ? document_.text().end() : first + edit.inserted});
        replacing_ = true;
        trace_.mark("HistoryApplyStart");
        inlineMask_ = 0;
        if (edit.replaced.end == edit.replaced.start && !edit.inserted) {
            // Formatting history has no text delta.
        } else if (full) {
            loadEditorText(text);
        } else {
            SendMessageW(editor_, EM_SETSEL, edit.replaced.start, edit.replaced.end);
            SendMessageW(editor_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(text.c_str()));
        }
        if (full || (edit.replaced.start == edit.replaced.end && !edit.inserted)) project();
        else project(document_.blockAt(edit.replaced.start), document_.blockAt(edit.replaced.start + edit.inserted));
        trace_.mark("HistoryApplyEnd");
        SendMessageW(editor_, EM_SETSEL, range.start, range.end);
        SendMessageW(editor_, EM_SCROLLCARET, 0, 0);
        trace_.mark("HistoryCaretVisible");
        replacing_ = false;
        changed();
        refreshFormat();
        return true;
    }

    void changed() {
        closeVersions();  // It compares with the saved text.
        dropPasteToast();
        if (!quick_) indicateMarks();
        updateMargin();
        // A code block's label follows its text.
        if (modern()) queueCode(false);
        // A failed checkpoint re-enables editing. Its selection belongs to the
        // previous text, so a subsequent retry must never replay that edit.
        if (checkpointEdit_) {
            checkpointEdit_ = {};
            if (session_.pending() == Action::checkpoint) session_.take();
            if (failedWork_ && failedWork_->operation == Operation::checkpoint) failedWork_.reset();
        }
        if (!session_.dirty()) firstDirty_ = GetTickCount64();
        session_.edit();
        if (!errorButtons_) saveState(Saving::unsaved);
        else if (copySavedGeneration_) status(L"New edits are unsaved. Retry Inbox or save a copy.");
        copySavedGeneration_.reset();
        const auto age = GetTickCount64() - firstDirty_;
        SetTimer(window_, saveTimer, static_cast<UINT>(age >= 3000 ? 1 : std::min<ULONGLONG>(600, 3000 - age)), nullptr);
    }

    enum class PasteAs { smart, plain, code };

    // The formatted form of a paste, when it has one. chrome=new only, never in code, and never
    // with Format as you type off.
    std::optional<Formatted> smartPaste(const std::wstring& text, const ClipboardMark& mark) const {
        if (!modern() || !autoformat_ || mark.source == ClipboardSource::text || document_.styles().empty()) return {};
        const auto range = selection();
        if (document_.styles()[document_.blockAt(range.start)].role == Role::code) return {};
        const auto value = codeUnits(text);
        const bool own = mark.source == ClipboardSource::markdown;
        if (!own && !markdownStructure(value)) return {};
        // Links come back only from Paperly's own copy, and only in the library it was made in.
        std::size_t next{};
        LinkResolver resolve;
        if (own && !mark.links.empty() && mark.library == libraryMark())
            resolve = [&](std::u16string_view) { return next < mark.links.size() ? std::to_string(mark.links[next++]) : std::string(); };
        auto formatted = fromMarkdown(value, own, resolve);
        const bool plain = formatted.text == value && formatted.spans.empty() &&
                           std::ranges::all_of(formatted.styles, [](const BlockStyle& s) { return s == BlockStyle{}; });
        // An empty code fence would paste nothing at all.
        if (plain || formatted.text.empty()) return {};
        return formatted;
    }

    void paste(PasteAs as = PasteAs::smart) {
        const bool code = as == PasteAs::code;
        if (composing_) return;
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) {
            status(L"Paste requires Unicode text.");
            return;
        }
        const auto text = readClipboard(window_);
        if (text.empty()) return;
        const auto mark = as == PasteAs::smart ? clipboardMark(window_) : ClipboardMark{ClipboardSource::text};
        if (session_.pending() == Action::quick && !quick_) {
            auto combined = waitingInput_ + text;
            if (fitsNote(combined)) {
                // Only a paste that is the whole queue can be formatted later.
                waitingMark_ = waitingInput_.empty() ? mark : ClipboardMark{ClipboardSource::text};
                waitingSize_ = combined.size();
                waitingInput_ = std::move(combined);
                waitingPaste_ = true;
                waitingCode_ = waitingCode_ || code;
                status(L"Quick Note paste queued while the previous note saves.");
            } else {
                status(L"Paste exceeds the note limit. Paste a smaller section.");
            }
            return;
        }
        if (!editable_) return;
        std::wstring after(document_.text().begin(), document_.text().end());
        const auto range = selection();
        after.replace(static_cast<std::size_t>(range.start), static_cast<std::size_t>(range.end - range.start), text);
        if (!fitsNote(after)) {
            const auto warning = L"This paste would make the note " + std::to_wstring(toUtf8(after).size()) +
                L" UTF-8 bytes and " + std::to_wstring(std::ranges::count(after, L'\n') + 1) +
                L" paragraphs. Limits are 4 MiB and 50,000 paragraphs. Save the full text as a copy instead?";
            if (confirmed(L"Paste too large", warning, L"Save as a copy\u2026", false, warning, MB_YESNO | MB_ICONINFORMATION))
                saveCopy(window_, after);
            return;
        }
        if (!document_.canRetain(range)) {
            requestCheckpoint(range, [this, text, code, mark, after = std::move(after)] {
                pasteText(text, after, code, mark);
                recordPaste();
            });
            return;
        }
        pasteText(text, after, code, mark);
        recordPaste();
    }

    void pasteText(const std::wstring& text, const std::wstring& next, bool code, const ClipboardMark& mark) {
        if (!code) if (const auto formatted = smartPaste(text, mark)) if (insertFormatted(text, *formatted)) return;
        insert(text, next, code);
    }

    // Two undo steps, the plain paste and its formatting, but one change on the page and one save.
    bool insertFormatted(const std::wstring& text, const Formatted& formatted) {
        const auto range = selection();
        const auto value = codeUnits(text);
        // The plain text must fit in the undo history, or one Ctrl+Z could not bring it back.
        const auto bytes = value.size() * sizeof(char16_t) + formatted.styles.size() * sizeof(BlockStyle);
        if (bytes > 1024 * 1024) return false;
        std::wstring whole(document_.text().begin(), document_.text().end());
        whole.replace(static_cast<std::size_t>(range.start), static_cast<std::size_t>(range.end - range.start),
                      L"\n" + std::wstring(formatted.text.begin(), formatted.text.end()) + L"\n");
        if (!fitsNote(whole)) return false;
        closePopups();
        document_.replace(range, value, range, false, std::nullopt, inlineMask_);
        const TextRange pasted{range.start, range.start + static_cast<int>(value.size())};
        const auto placed = document_.reformat(pasted, formatted);
        // Without the formatting the plain paste stands; the page shows whichever the model holds.
        const int end = placed ? placed->end : pasted.end, caret = placed ? placed->start : pasted.end;
        const auto& all = document_.text();
        const bool full = static_cast<std::size_t>(end - range.start) >= bulkText ||
                          static_cast<std::size_t>(range.end - range.start) >= bulkText;
        const auto shown = full ? editorLines({all.begin(), all.end()})
                                : editorLines({all.begin() + range.start, all.begin() + end});
        replacing_ = true;
        if (full) loadEditorText(shown);
        else {
            SendMessageW(editor_, EM_SETSEL, range.start, range.end);
            SendMessageW(editor_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(shown.c_str()));
        }
        if (full) project();
        else project(document_.blockAt(range.start), document_.blockAt(end));
        SendMessageW(editor_, EM_SETSEL, caret, caret);
        SendMessageW(editor_, EM_SCROLLCARET, 0, 0);
        replacing_ = false;
        inlineMask_ = 0;
        changed();
        refreshFormat(true);
        if (placed) {
            toast_.show(L"Formatted from Markdown", L"Undo", undoCommand);
            trace_.mark("SmartPaste");
        }
        return true;
    }

    // Its Undo means the paste, so the toast goes with the next edit or note.
    void dropPasteToast() {
        if (toast_.command() == undoCommand) toast_.hide();
    }

    void insert(const std::wstring& text, const std::wstring& next, bool code) {
        const auto range = selection();
        if (!code && text.size() < bulkText && static_cast<std::size_t>(range.end - range.start) < bulkText) {
            const auto value = editorLines(text);
            SendMessageW(editor_, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(value.c_str()));
            return;
        }

        const auto value = editorLines(next);
        // WM_SETTEXT does not reliably send EN_CHANGE. Apply only the selected
        // semantic edit so surrounding block identities and undo stay intact.
        replacing_ = true;
        trace_.mark("LargePasteLoadStart");
        const bool loaded = loadEditorText(value);
        trace_.mark("LargePasteLoadEnd");
        replacing_ = false;
        if (!loaded || readEditor(editor_) != next) {
            const auto& prior = document_.text();
            const auto oldValue = editorLines({prior.begin(), prior.end()});
            replacing_ = true;
            loadEditorText(oldValue);
            project();
            SendMessageW(editor_, EM_SETSEL, range.start, range.end);
            replacing_ = false;
            throw std::runtime_error("Could not load the pasted text");
        }
        if (document_.replace(range, codeUnits(text), range, false,
                              code ? std::optional{Role::code} : std::nullopt, code ? 0 : inlineMask_))
            changed();
        project();
        const auto end = range.start + static_cast<int>(text.size());
        trace_.mark("LargePasteSelectionStart");
        SendMessageW(editor_, EM_SETSEL, end, end);
        trace_.mark("LargePasteSelectionEnd");
        SendMessageW(editor_, EM_SCROLLCARET, 0, 0);
        trace_.mark("LargePasteCaretVisible");
    }

    void recordPaste() {
        if (pasted_) return;
        pasted_ = true;
        trace_.mark("FirstPasteApplied");
    }

    void copySelection(bool cut) {
        CHARRANGE range{};
        SendMessageW(editor_, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&range));
        if (range.cpMax <= range.cpMin) return;
        const std::wstring text(document_.text().begin(), document_.text().end());
        if (!writeClipboard(window_, std::wstring_view(text).substr(range.cpMin, range.cpMax - range.cpMin))) {
            status(L"Clipboard is busy. Try copying again.");
        } else if (cut && editable_) {
            const auto erase = [this] {
                SendMessageW(editor_, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L""));
            };
            const auto selected = selection();
            if (document_.canRetain(selected)) erase();
            else requestCheckpoint(selected, erase);
        }
    }

    void addView(Note& note) const {
        CHARRANGE range{};
        SendMessageW(editor_, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&range));
        note.caret = std::min(static_cast<int>(range.cpMax), static_cast<int>(document_.text().size()));
        note.firstLine = static_cast<int>(SendMessageW(editor_, EM_GETFIRSTVISIBLELINE, 0, 0));
        note.firstVisible = static_cast<int>(SendMessageW(editor_, EM_LINEINDEX, note.firstLine, 0));
    }

    void chooseLibraryFile(bool restore) {
        const bool recovery = restore && !working_ &&
            (loading_ || failedSave_ || lastError_ == Operation::initialize || lastError_ == Operation::restoreLibrary);
        if (session_.pending() != Action::none && !recovery) return;
        auto path = chooseBackupFile(window_, restore, restore && modern() && lastBackup_ ? backupFolder() : std::filesystem::path{});
        if (path.empty()) return;
        if (restore && !confirmed(L"Restore Paperly Library",
                                  L"Open this backup as the active library? The current library will be kept.",
                                  L"Open backup", false,
                                  L"Open this backup as the active library? The current library will be kept.",
                                  MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2)) return;
        if (recovery) {
            if (session_.dirty() && !saveCopy(window_, readEditor(editor_))) return;
            Work work;
            work.operation = Operation::restoreLibrary;
            work.path = std::move(path);
            session_.take();
            enableEditing(false);
            status(L"Checking backup…");
            submit(std::move(work));
            return;
        }
        pendingFile_ = std::move(path);
        request(restore ? Action::restoreLibrary : Action::backup);
    }

    void requestCheckpoint(TextRange range, std::function<void()> edit) {
        if (session_.pending() != Action::none || checkpointEdit_) return;
        checkpointRange_ = range;
        checkpointEdit_ = std::move(edit);
        request(Action::checkpoint);
    }

    void submit(Work work) {
        if (work.operation == Operation::organize || work.operation == Operation::trash ||
            work.operation == Operation::reinstate || work.operation == Operation::emptyTrash ||
            work.operation == Operation::restoreLibrary || work.operation == Operation::restoreNote ||
            work.operation == Operation::purge) {
            panels_.blocked = true;
            panels_.cancel();
        }
        worker_->submit(std::move(work));
        working_ = true;
    }

    // Typing that came while the page could not take it.
    void replayTyping() {
        for (const auto c : std::exchange(navigationInput_, {})) SendMessageW(editor_, WM_CHAR, c == L'\n' ? VK_RETURN : c, 1);
    }

    bool switching() const {
        return !editable_ && destination_ && (loading_ || session_.pending() == Action::openNote);
    }

    bool backward(NoteId target) const {
        for (const auto& row : panels_.page.hits) {
            if (row.note == note_.id) return false;
            if (row.note == target) return true;
        }
        return false;
    }

    void load(NoteId id) {
        loadId_ = id;
        loading_ = true;
        enableEditing(false);
        status(L"Opening Inbox…");
        Work work;
        work.operation = Operation::load;
        work.note.id = id;
        submit(std::move(work));
    }

    void flush(bool explicitSave = false) {
        KillTimer(window_, saveTimer);
        if (working_ || composing_ || failedSave_ || loading_) {
            session_.plan(explicitSave, true, false, false);
            return;
        }
        Note snapshot;
        snapshot.id = note_.id;
        snapshot.notebook = note_.notebook;
        snapshot.draft = note_.draft;
        snapshot.revision = note_.revision;
        addView(snapshot);
        const bool sameView = !resumePending_ && snapshot.caret == note_.caret && snapshot.firstVisible == note_.firstVisible &&
                              (snapshot.firstVisible >= 0 || snapshot.firstLine == note_.firstLine);
        const auto plan = session_.plan(explicitSave, false, note_.id != 0, sameView);
        if (plan == SavePlan::proceed) {
            perform();
            return;
        }
        if (plan == SavePlan::position) {
            failedSave_ = Work{Operation::saveView, std::move(snapshot), {}, session_.generation(), 0};
            submit(*failedSave_);
            if (modern()) saveState(Saving::saving);
            else status(L"Saving position…");
            return;
        }
        const auto text = readEditor(editor_);
        const auto actual = codeUnits(text);
        if (!completeUnicode(actual)) {
            status(L"Waiting for the current character to finish.");
            return;
        }
        if (document_.reconcile(actual, {-1, -1}, selection())) changed();
        if (note_.id == 0 && manualTitle_.empty() && document_.annotations().empty() && !meaningful(text) && (!session_.explicitSave() || text.empty())) {
            session_.consumeExplicitSave();
            session_.acknowledge(session_.generation());
            status(L"New note · Inbox");
            perform();
            return;
        }
        if (!fitsNote(text)) {
            if (modern()) problem(Operation::save, std::nullopt);
            errorActions(true);
            if (!modern()) status(L"Note exceeds the size limit. Shorten it or save a copy.");
            enableEditing(true);
            return;
        }
        session_.consumeExplicitSave();
        snapshot.body = toUtf8(text);
        snapshot.title = deriveTitle(text);
        snapshot.manualTitle = manualTitle_;
        snapshot.annotations = document_.annotations();
        snapshot.blocks = document_.blocks();
        snapshot.spans = document_.spans();
        snapshot.styles = document_.styles();
        snapshot.appearance = appearance_;
        snapshot.source = source_;
        failedSave_ = Work{Operation::save, std::move(snapshot), newToken(), session_.generation(), 0};
        trace_.mark("SaveDispatch");
        submit(*failedSave_);
        saveState(Saving::saving);
    }

    void retry() {
        if (working_) return;
        copySavedGeneration_.reset();
        if (!modern()) return retryWork();
        if (banner_.visible()) banner_.retrying();
        retryWork();
        // Nothing was sent: the problem is gone, or it was said again.
        if (!working_ && !errorButtons_) errorActions(false);
    }

    void retryWork() {
        errorActions(false, true);
        if (failedWork_ && failedWork_->operation == Operation::restoreLibrary && (loading_ || failedSave_ || !note_.id)) {
            if (session_.dirty() && !saveCopy(window_, readEditor(editor_))) return;
            enableEditing(false);
            submit(*failedWork_);
        } else if (failedSave_) {
            if (session_.pending() != Action::none) enableEditing(false);
            submit(*failedSave_);
            status(L"Saving…");
        } else if (loading_) {
            load(loadId_);
        } else if (lastError_ == Operation::inbox) {
            fetchInbox();
        } else if (lastError_ == Operation::initialize) {
            failedWork_.reset();
            if (!session_.dirty()) submit(Work{Operation::initialize, {}, {}, 0, 0});
            else flush();
        } else if (failedWork_) {
            request(Action::retryOperation);
        } else {
            flush();
        }
    }

    void complete(Completion result) {
        working_ = false;
        panels_.blocked = false;
        lastError_.reset();
        const bool aimedOperation = result.operation == Operation::organize || result.operation == Operation::trash ||
            result.operation == Operation::reinstate || result.operation == Operation::purge;
        const bool targeted = aimedOperation && std::exchange(targeted_, false);
        const bool saving = result.operation == Operation::save || result.operation == Operation::saveView;
        // A save of the open note can come before the write that Sort Inbox asked for.
        const NoteId sorting = aimedOperation || (result.error && result.operation != Operation::saveView) ? std::exchange(sorting_, 0) : 0;
        if (sorting && aimedOperation && result.error) {
            enableEditing(true);
            panels_.refresh();
            sort_.failed(problemText(*result.error));
            if (session_.needsFlush()) flush();
            return;
        }
        if (result.operation == Operation::load && destination_ && result.noteId != loadId_) {
            load(loadId_);
            return;
        }
        if (result.operation == Operation::load && destination_ && !result.note && !result.error)
            result.error = StoreProblem::conflict;
        if (result.error) {
            if (!quick_ && !loading_) panels_.refresh();
            restoreSearch_ = journalWaiting_ = false;
            caretEnd_ = 0;
            if (result.operation == Operation::saveView) {
                // New content already includes a fresher view. Never block its autosave on an old position.
                failedSave_.reset();
                if (session_.dirty()) {
                    flush();
                    return;
                }
            }
            conflict_ = result.operation == Operation::save && *result.error == StoreProblem::conflict;
            lastError_ = result.operation;
            failedWork_ = std::move(result.retry);
            failedTargeted_ = targeted;
            if (modern()) problem(result.operation, result.error);
            else status(copySavedGeneration_ == session_.generation() ? recoveredCopyStatus : problemText(*result.error));
            // Review was waiting for this save: the page, with Retry, matters more.
            if (reviewWaiting_) closeReview();
            if (sortWaiting_ || sorting) closeSort();
            closeVersions();
            errorActions(true);
            if (conflict_ && !modern()) status(L"Note changed on disk. Use File > Recover as New Note to keep both.");
            if (result.operation != Operation::load) enableEditing(true);
            if (std::exchange(storingLook_, false)) replayTyping();
            if (result.operation == Operation::initialize && session_.pending() != Action::none) flush();
            return;
        }
        if (saving) resumePending_ = false;
        if (!saving) failedWork_.reset();
        errorActions(false);
        switch (result.operation) {
        case Operation::save: case Operation::organize: case Operation::trash: case Operation::reinstate:
        case Operation::purge: case Operation::emptyTrash: linksStale_ = true; break;
        case Operation::restoreLibrary: surface_.lost.clear(); break;
        default: break;
        }
        if (sorting) sorted(result, sorting);
        else switch (result.operation) {
        case Operation::organize: {
            const auto done = result.change.kind;
            if (std::exchange(journalWaiting_, false) && done == Mutation::create) {
                keepJournal(result.change.notebook);
                startToday();
                return;
            }
            if (quick_) {
                // The title bar's picker moved the open note.
                note_.notebook = result.change.notebook;
                defaults_ = result.defaults;
                if (!appearance_) palette();
                ready(false);
                placedQuick();
                storingLook_ = false;
                replayTyping();
                break;
            }
            organizeToast(result);
            // Ids can come back for a new notebook, so a removed one is forgotten.
            if ((done == Mutation::remove || done == Mutation::discard) && change_.notebook == journal_) {
                keepJournal(0);
                if (organized_) organized_->journal = true;
            }
            if ((done == Mutation::remove || done == Mutation::discard) && change_.notebook == quickBook_) {
                keepQuickBook(0);
                if (organized_) organized_->quickBook = true;
            }
            if (done == Mutation::restoreBook && notebookRestored(result)) return;
            if (targeted || done == Mutation::pin || done == Mutation::unpin) {
                // A row action on a note other than the open one: the editor keeps its note.
                enableEditing(true);
                panels_.refresh();
                status(done == Mutation::renameNote ? L"Note renamed" : done == Mutation::move ? L"Note moved" :
                       done == Mutation::pin ? L"Note pinned" : done == Mutation::unpin ? L"Note unpinned" :
                       L"Library updated", !(modern() && done == Mutation::move));  // The toast is spoken.
                break;
            }
            const auto kind = done;
            const auto book = result.change.notebook;
            const bool removed = kind == Mutation::remove || kind == Mutation::discard;
            if (removed && note_.notebook == change_.notebook && kind == Mutation::discard && note_.id) {
                if (organized_) organized_->reopen = note_.id;
                panels_.selectBook(1);
                replace(std::nullopt);
                load(0);
                return;
            }
            if (kind == Mutation::move || (removed && note_.notebook == change_.notebook)) {
                note_.notebook = book;
                defaults_ = result.defaults;
                if (!appearance_) palette();
            }
            const bool allResults = panels_.query.notebook == 0 && !panels_.query.text.empty();
            panels_.selectBook(allResults && kind == Mutation::move ? 0 : book);
            enableEditing(true);
            if (std::exchange(restoreSearch_,false) && panels_.left) SetFocus(panels_.item(searchBox));
            else if (!panels_.hasFocus() && !library_.hasFocus()) SetFocus(editor_);
            status(L"Library updated", !(modern() && (kind == Mutation::move || removed)));
            break;
        }
        case Operation::defaults:
            defaults_ = result.defaults;
            ready(quick_);
            storingLook_ = false;
            replayTyping();
            if (note_.notebook == 1) inboxDefaults_ = defaults_;
            if (!quick_) panels_.refresh();
            status(note_.notebook == 1 ? L"Inbox writing defaults saved." : L"Notebook writing defaults saved.");
            break;
        case Operation::initialize:
            inboxDefaults_ = defaults_ = result.inboxDefaults;
            quickBooks_ = std::move(result.books);
            if (modern() && quick_) startQuickBook();
            if (!appearance_ && surface_.appearance != defaults_) palette();
            if (!session_.dirty()) status(newStatus().c_str());
            if (quick_) nameQuickBook(), layout();
            break;
        case Operation::load:
            if (destination_ && !destination_->block && result.note && result.note->id != note_.id && !quick_)
                motion_.capture(Effect::turn, result.note->id, surface_, document_, backward(result.note->id));
            inboxDefaults_ = result.inboxDefaults;
            defaults_ = result.defaults;
            loading_ = false;
            replace(result.note);
            resumePending_ = loadId_ != 0 && note_.id != 0;
            if (!quick_) trail_.visit(note_.id);
            ready(false);
            if (destination_) locateHit();
            locateQuestion();
            if (std::exchange(caretEnd_, 0) == note_.id && note_.id) caretToEnd();
            motion_.present(note_.id);
            replayTyping();
            if (!quick_) {
                panels_.active = note_.id;
                if (!panels_.selectActive()) panels_.refresh(!panels_.query.after.id);
                else if (modern()) library_.update();
                if (std::exchange(restoreSearch_,false) && panels_.left) SetFocus(panels_.item(searchBox));
            }
            break;
        case Operation::saveView:
            note_.caret = failedSave_->note.caret;
            note_.firstLine = failedSave_->note.firstLine;
            note_.firstVisible = failedSave_->note.firstVisible;
            failedSave_.reset();
            saveState(session_.dirty() ? Saving::unsaved : Saving::saved);
            break;
        case Operation::save:
            if (result.commit.end != Clock::time_point{}) {
                trace_.mark("SQLiteCommitBegin", result.commit.begin);
                trace_.mark("SQLiteCommitEnd", result.commit.end);
            }
            trace_.mark("SaveAcknowledged");
            document_.acknowledge(failedSave_->note.blocks, result.note->blocks);
            failedSave_.reset();
            note_ = std::move(result.note.value());
            session_.acknowledge(result.generation);
            if (!quick_) {
                panels_.active = note_.id;
                panels_.refresh();
            }
            refreshTitle();
            if (!quick_) trail_.visit(note_.id, true);  // A new note has its id now.
            saveState(session_.dirty() ? Saving::unsaved : Saving::saved);
            if (!committed_) {
                committed_ = true;
                trace_.mark("FirstCommit");
            }
            break;
        case Operation::inbox:
        case Operation::trashList:
            showInbox(result.inbox, result.operation == Operation::trashList);
            break;
        case Operation::checkpoint: applyCheckpointEdit(); break;
        case Operation::history: showHistory(result.history); break;
        case Operation::preview: showPreview(result); break;
        case Operation::restoreNote:
            replace(result.note);
            if (!quick_) panels_.refresh();
            ready(false);
            status(L"Version restored as a new revision");
            break;
        case Operation::trash:
            if (targeted) {
                panels_.refresh();
                enableEditing(true);
                trashToast();
                break;
            }
            panels_.query.after = {};
            replace(std::nullopt);
            load(0);
            if (modern()) trashToast();
            return;
        case Operation::reinstate:
            if (targeted) {
                panels_.refresh();
                enableEditing(true);
                status(L"Note restored");
                break;
            }
            panels_.query.after = {};
            load(result.noteId);
            return;
        case Operation::purge:
            panels_.refresh();
            enableEditing(true);
            status(L"Deleted forever");
            break;
        case Operation::emptyTrash:
            if (!quick_) panels_.refresh();
            ready(false);
            status(L"Trash is empty");
            break;
        case Operation::backup:
            ready(false);
            status(L"Library backup saved");
            break;
        case Operation::restoreLibrary:
            failedSave_.reset();
            previousNote_.reset();
            panels_.query.notebook = 0;
            panels_.query.ribbons = false;
            panels_.query.after = {};
            keepJournal(0);  // Another library's ids mean other notebooks.
            trail_.clear();
            trashed_.reset();
            organized_.reset();
            toast_.hide();
            checkpointEdit_ = {};
            replace(std::nullopt);
            load(0);
            return;
        }
        if (std::exchange(linksStale_, false)) refreshLinks();
        if (working_) return;
        if (reviewWaiting_ && !session_.dirty()) startReview();
        if (sortWaiting_ && !session_.dirty()) startSort();
        if (session_.needsFlush()) flush();
        else if (saving && session_.dirty()) {
            SetTimer(window_, saveTimer, 1, nullptr);
        }
    }

    std::wstring savedStatus() const {
        if (modern()) return quick_ ? L"Saved to " + bookName(note_.notebook) : std::wstring(L"Saved");
        return note_.notebook == 1 ? L"Saved to Inbox" : L"Saved to notebook";
    }

    void replace(const std::optional<Note>& note) {
        endRevision();
        closeVersions();
        dropPasteToast();
        note_ = note.value_or(Note{});
        resumePending_ = false;
        checkpointEdit_ = {};
        copySavedGeneration_.reset();
        if (!note) note_.draft = newToken();
        const auto logical = fromUtf8(note_.body);
        document_.reset(codeUnits(logical), note_.blocks, note_.spans, note_.styles, note_.annotations);
        manualTitle_ = note_.manualTitle;
        if (!quick_) indicateMarks();
        updateMargin();
        inlineMask_ = 0;
        appearance_ = note_.appearance;
        source_ = note_.source;
        const auto text = editorLines(logical);
        replacing_ = true;
        wrapOverride_.reset();
        palette(false);
        loadEditorText(text);
        project();
        SendMessageW(editor_, EM_EMPTYUNDOBUFFER, 0, 0);
        SetFocus(editor_);
        const auto caret = std::clamp(note_.caret, 0, static_cast<int>(text.size()));
        SendMessageW(editor_, EM_SETSEL, caret, caret);
        auto line = note_.firstLine;
        if (note_.firstVisible >= 0) {
            const auto position = std::min(note_.firstVisible, static_cast<int>(text.size()));
            line = static_cast<int>(SendMessageW(editor_, EM_EXLINEFROMCHAR, 0, position));
        }
        const auto now = SendMessageW(editor_, EM_GETFIRSTVISIBLELINE, 0, 0);
        SendMessageW(editor_, EM_LINESCROLL, 0, line - now);
        replacing_ = false;
        session_.resetDocument();
        refreshTitle();
        if (modern()) {
            KillTimer(window_, quietTimer);
            quietArmed_ = false;
            closePopups();
            hoverBlock_ = SIZE_MAX;
            refreshFormat(true);
            queueCode(true);
            refreshLinks();
        }
        status((note ? savedStatus() : newStatus()).c_str());
        if (quick_) nameQuickBook();
    }

    void activate(Launch launch) {
        motion_.stop("activate");
        if (GetForegroundWindow() != window_ && launch == Launch::quick && !quick_) {
            previousForeground_ = GetForegroundWindow();
        }
        if (IsIconic(window_)) ShowWindow(window_, SW_RESTORE);
        SetForegroundWindow(window_);
        if (launch == Launch::quick && !quick_) {
            if (!working_ && loading_ && lastError_ == Operation::load) {
                if (!navigationInput_.empty()) {
                    status(L"Retry opening the note to apply your queued typing.");
                    return;
                }
                destination_.reset();
                loading_ = false;
                lastError_.reset();
                errorActions(false);
            }
            request(Action::quick);
        } else if (launch == Launch::normal && quick_) {
            normalRequested_ = true;
            request(Action::finish);
        } else {
            SetFocus(editor_);
        }
    }

    void request(Action action) {
        if (!session_.request(action)) return;
        if (composing_) {
            if (const auto context = ImmGetContext(editor_)) {
                ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0);
                ImmReleaseContext(editor_, context);
            }
            if (composing_ || session_.pending() != action) return;
        }
        enableEditing(false);
        flush(action == Action::checkpoint || action == Action::exportText);
    }

    void closeWindow(bool quit = false) {
        if ((!quick_ || quit || !returnToNormal_) && !export_.closing(window_)) return;
        const bool queued = !waitingInput_.empty() || !navigationInput_.empty();
        if (!working_ && lastError_ == Operation::saveView && !session_.dirty() && !queued) {
            // Closing can abandon a failed position update once the text is durable.
            lastError_.reset();
            errorActions(false);
            session_.take();
            session_.request(quick_ && !quit ? Action::finish : Action::close);
            perform();
            return;
        }
        if ((errorButtons_ && (session_.dirty() || queued)) &&
            confirmed(L"Unsaved Paperly note", L"Close and discard the unsaved text? Cancel keeps editing, so you can save a copy.",
                      L"Discard and close", true,
                      L"Close and discard the unsaved text? Choose No to keep editing or save a copy.",
                      MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2)) {
            if (!working_) DestroyWindow(window_);
            return;
        }
        if (errorButtons_ && (session_.dirty() || queued)) return;
        if (loading_ && !working_) {
            DestroyWindow(window_);
            return;
        }
        request(quick_ && !quit ? Action::finish : Action::close);
    }

    void perform() {
        const auto action = session_.take();
        if (action == Action::none) return;
        // chrome=new row actions name their note; anything else acts on the open one.
        const auto target = std::exchange(target_, Target{});
        const NoteId aimed = target.action == action ? target.note : 0;
        if (action == Action::close || (action == Action::finish && !returnToNormal_ && !normalRequested_)) {
            const auto foreground = quick_ ? previousForeground_ : nullptr;
            DestroyWindow(window_);
            if (foreground && IsWindow(foreground)) SetForegroundWindow(foreground);
            return;
        }
        if (action == Action::quick) {
            returnToNormal_ = true;
            previousDefaults_ = defaults_;
            previousNote_ = note_;
            defaults_ = inboxDefaults_;
            closePages();
            panels_.studying = panels_.drawer = false;
            quick_ = true;
            backup_.stop();  // It starts over once Quick Note is done.
            const auto* place = modern() ? quickBook(quickBook_) : nullptr;
            if (place) defaults_ = place->defaults;
            replace(std::nullopt);
            if (place) {
                note_.notebook = place->id;
                nameQuickBook();
                status(newStatus().c_str());
            }
            setMode();
            ready(true);
            if (!waitingInput_.empty()) {
                const bool alone = waitingInput_.size() == waitingSize_;
                pasteText(waitingInput_, waitingInput_, std::exchange(waitingCode_, false),
                          alone ? waitingMark_ : ClipboardMark{ClipboardSource::text});
                waitingSize_ = 0;
                waitingInput_.clear();
                if (std::exchange(waitingPaste_, false)) recordPaste();
            }
            return;
        }
        if (action == Action::finish) {
            const NoteId stay = std::exchange(openAfter_, false) ? note_.id : 0;
            keepOnTop(false);
            quick_ = false;
            normalRequested_ = false;
            if (!returnToNormal_) normalWindow();
            setMode();
            if (returnToNormal_) {
                defaults_ = previousDefaults_;
                replace(previousNote_);
                if (stay) load(stay);
                else ready(false);
                panels_.refresh();
                if (!stay && previousForeground_ && previousForeground_ != window_ && IsWindow(previousForeground_)) {
                    SetForegroundWindow(previousForeground_);
                }
            } else {
                load(stay);
            }
            returnToNormal_ = false;
            previousNote_.reset();
            return;
        }
        if (action == Action::openNote) {
            load(loadId_);
            return;
        }
        if (action == Action::today) {
            startToday();
            return;
        }
        Work work;
        work.note.id = note_.id;
        switch (action) {
        case Action::inbox:
        case Action::trashList:
            inboxOffset_ = 0;
            fetchInbox(action == Action::trashList);
            return;
        case Action::newNote:
            defaults_ = newDefaults_;
            replace(std::nullopt);
            note_.notebook = newBook_;
            status(newBook_ == 1 ? L"New note · Inbox" : L"New note · Notebook");
            ready(false);
            motion_.capture(Effect::create, note_.id, surface_, document_);
            motion_.present(note_.id);
            return;
        case Action::reinstate:
            work.operation = Operation::reinstate;
            work.note.id = aimed ? aimed : loadId_;
            break;
        case Action::organize:
            work.operation = Operation::organize;
            work.change = change_;
            if (quick_) storingLook_ = true;  // Typing waits while the note moves.
            if (aimed) work.note.id = aimed;
            break;
        case Action::defaults:
            work.note.notebook = note_.notebook;
            work.operation = Operation::defaults;
            storingLook_ = true;
            work.note.appearance = surface_.appearance;
            break;
        case Action::history:
            if (!note_.id) {
                ready(false);
                status(L"Save a note to start version history.");
                return;
            }
            work.operation = Operation::history;
            break;
        case Action::checkpoint:
            if (!note_.id) {
                applyCheckpointEdit();
                return;
            }
            work.operation = Operation::checkpoint;
            break;
        case Action::trash:
            work.operation = Operation::trash;
            if (aimed) work.note.id = aimed;
            break;
        case Action::purge:
            if (!aimed) {
                enableEditing(true);
                return;
            }
            work.operation = Operation::purge;
            work.note.id = aimed;
            break;
        case Action::emptyTrash: work.operation = Operation::emptyTrash; break;
        case Action::backup:
        case Action::restoreLibrary:
            work.operation = action == Action::backup ? Operation::backup : Operation::restoreLibrary;
            work.path = std::move(pendingFile_);
            status(action == Action::backup ? L"Backing up library…" : L"Checking backup…");
            break;
        case Action::exportText:
            if (modern()) {
                enableEditing(true);
                exportFromSheet();
                return;
            }
            export_.open(window_, preferences_.parent_path(), note_);
            enableEditing(true);
            return;
        case Action::retryOperation:
            if (!failedWork_) {
                ready(false);
                return;
            }
            work = *failedWork_;
            targeted_ = failedTargeted_;
            submit(std::move(work));
            return;
        default: return;
        }
        targeted_ = aimed != 0;
        submit(std::move(work));
    }

    void applyCheckpointEdit() {
        ready(false);
        auto edit = std::exchange(checkpointEdit_, std::function<void()>{});
        if (!edit) return;
        SendMessageW(editor_, EM_SETSEL, checkpointRange_.start, checkpointRange_.end);
        checkpointApplying_ = true;
        try {
            edit();
        } catch (...) {
            checkpointApplying_ = false;
            throw;
        }
        checkpointApplying_ = false;
        status(L"The pre-edit version is in Version History.");
    }

    void fetchInbox(bool trashed = false) {
        enableEditing(false);
        Work work;
        work.operation = trashed ? Operation::trashList : Operation::inbox;
        work.offset = inboxOffset_;
        submit(std::move(work));
    }

    void showInbox(const std::vector<NoteLink>& notes, bool trashed) {
        ready(false);
        if (notes.empty()) {
            status(trashed ? L"Trash is empty" : L"Inbox is empty");
            return;
        }
        const auto menu = CreatePopupMenu();
        constexpr UINT pageSize = 20;
        constexpr UINT previousPage = 101;
        constexpr UINT nextPage = 102;
        const auto count = std::min<UINT>(pageSize, static_cast<UINT>(notes.size()));
        for (UINT index = 0; index < count; ++index) {
            auto title = fromUtf8(notes[index].title);
            for (std::size_t offset = 0; (offset = title.find(L'&', offset)) != title.npos; offset += 2) title.insert(offset, 1, L'&');
            std::replace(title.begin(), title.end(), L'\t', L' ');
            AppendMenuW(menu, MF_STRING, index + 1, title.c_str());
        }
        if (inboxOffset_ || notes.size() > pageSize) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (inboxOffset_) AppendMenuW(menu, MF_STRING, previousPage, L"Newer notes");
        if (notes.size() > pageSize) AppendMenuW(menu, MF_STRING, nextPage, L"Older notes");
        RECT anchor{};
        GetWindowRect(inbox_, &anchor);
        const auto chosen = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY,
                                                            anchor.left, anchor.bottom, 0, window_, nullptr));
        DestroyMenu(menu);
        if (chosen == previousPage || chosen == nextPage) {
            inboxOffset_ = chosen == nextPage ? inboxOffset_ + pageSize : inboxOffset_ - pageSize;
            fetchInbox(trashed);
        } else if (chosen > 0 && chosen <= count) {
            const auto id = notes[chosen - 1].id;
            if (trashed) {
                if (confirmed(L"Paperly Trash", L"Restore this note to its notebook?", L"Restore", false,
                              L"Restore this note to its notebook?", MB_YESNO | MB_ICONQUESTION)) {
                    enableEditing(false);
                    Work work;
                    work.operation = Operation::reinstate;
                    work.note.id = id;
                    submit(std::move(work));
                }
            } else {
                loadId_ = id;
                request(Action::openNote);
            }
        }
    }

    void showHistory(const std::vector<RevisionInfo>& revisions) {
        ready(false);
        if (revisions.empty()) {
            status(L"No earlier versions have been saved.");
            return;
        }
        if (modern()) return openVersions(revisions);
        const auto menu = CreatePopupMenu();
        for (std::size_t i = 0; i < revisions.size(); ++i) {
            const auto& revision = revisions[i];
            const auto label = L"Version " + std::to_wstring(revision.number) + L" · " + fromUtf8(revision.created) + L" UTC";
            AppendMenuW(menu, MF_STRING, i + 1, label.c_str());
        }
        RECT anchor{};
        GetWindowRect(editor_, &anchor);
        const auto chosen = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY,
                                                            anchor.left, anchor.top, 0, window_, nullptr));
        DestroyMenu(menu);
        if (chosen == 0 || chosen > revisions.size()) return;
        enableEditing(false);
        Work work;
        work.operation = Operation::preview;
        work.note.id = note_.id;
        work.revisionId = revisions[chosen - 1].id;
        submit(std::move(work));
    }

    void showPreview(const Completion& result) {
        ready(false);
        if (!result.note) {
            status(L"This version is no longer available.");
            return;
        }
        const auto text = windowsLines(fromUtf8(result.note->body));
        if (DialogBoxParamW(instance_, MAKEINTRESOURCEW(IDD_REVISION), window_, revisionPreview,
                            reinterpret_cast<LPARAM>(&text)) != IDC_RESTORE_REVISION) return;
        enableEditing(false);
        Work work;
        work.operation = Operation::restoreNote;
        work.note.id = result.noteId;
        work.revisionId = result.revisionId;
        work.batch = newToken();
        submit(std::move(work));
    }

    // ---- chrome=new U3: the format toolbar, typed shortcuts, the slash menu and the bubble ----

    void ensureFormatBar() {
        if (formatBar_.created() || !modern()) return;
        formatBar_.create(window_, theme_, chromeFonts_, FormatBar::Host{
            [this](UINT id) { formatPressed(id); },
            [this](UINT id, RECT anchor) { toolbarMenu(id, anchor); },
            [this] { SetFocus(editor_); }});
        // Below the library drawer and the toast.
        SetWindowPos(formatBar_.handle(), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        formatBar_.quick(quick_);
        formatBar_.paper(paperLabel());
        refreshFormat(true);
        trace_.mark("ToolbarCreated");
        layout();
    }

    void ensureBubble() {
        if (bubble_.created()) return;
        bubble_.create(window_, theme_, chromeFonts_, Bubble::Host{[this](UINT id) {
            if (id == ribbon || id == question || id == copyMarkdown || id == copyForAi || id == linkCommand) bubble_.hide();
            command(id);
            if (bubble_.visible()) {
                bubble_.state(formatState_);
                bubbleRange_ = selection();
            }
        }});
    }

    void ensureSlash() {
        if (!slash_.created()) slash_.create(window_, theme_, chromeFonts_, SlashMenu::Host{[this](UINT id) { applySlash(id); }});
    }

    void buildPaperMenu() {
        paperPopup_ = CreatePopupMenu();
        inkPopup_ = CreatePopupMenu();
        if (!paperPopup_ || !inkPopup_) throw std::runtime_error("Could not create the paper menu");
        AppendMenuW(paperPopup_, MF_STRING, paperBase, L"&Notebook\tSegoe Print, ruled");
        AppendMenuW(paperPopup_, MF_STRING, paperBase + 1, L"&Clean\tSegoe UI, plain");
        AppendMenuW(paperPopup_, MF_STRING, paperBase + 2, L"&Study\tWide margin");
        AppendMenuW(paperPopup_, MF_STRING, paperBase + 3, L"N&ight\tDark paper");
        AppendMenuW(paperPopup_, MF_SEPARATOR, 0, nullptr);
        for (UINT i = 0; i < 4; ++i) AppendMenuW(inkPopup_, MF_STRING, inkBase + i, lookupCommand(inkBase + i)->label);
        AppendMenuW(paperPopup_, MF_POPUP, reinterpret_cast<UINT_PTR>(inkPopup_), L"&Ink");
        AppendMenuW(paperPopup_, MF_STRING, personalFont, L"Custom &font...");
        AppendMenuW(paperPopup_, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(paperPopup_, MF_STRING, inheritCommand, L"Use notebook &defaults");
        AppendMenuW(paperPopup_, MF_STRING, defaultsCommand, L"&Make default for this notebook");
        // The ⋯ menu shows View: the paper menu replaces its typeface, title and ruling toggles. Since
        // U4 the theme, motion and writing switches live in Settings, which ⋯ opens; the palette keeps them all.
        for (const UINT id : {readingFont, writingFont, codeFont, personalFont, cursiveTitle, ruledPaper, inheritCommand,
                              defaultsCommand, systemTheme, lightTheme, darkTheme})
            RemoveMenu(viewMenu_, id, MF_BYCOMMAND);
        const auto detach = [](HMENU menu, HMENU child) {
            for (int i = GetMenuItemCount(menu) - 1; i >= 0; --i)
                if (GetSubMenu(menu, i) == child) RemoveMenu(menu, static_cast<UINT>(i), MF_BYPOSITION);
        };
        detach(viewMenu_, motionMenu_);
        // File keeps capture and export; Back Up, Restore and the Quick Note shortcut are in Settings.
        const auto file = GetSubMenu(bar_, 0);
        RemoveMenu(file, backupCommand, MF_BYCOMMAND);
        RemoveMenu(file, restoreLibraryCommand, MF_BYCOMMAND);
        detach(file, hotkeys_);
        ModifyMenuW(GetSubMenu(bar_, 1), sourceCommand, MF_BYCOMMAND | MF_STRING, sourceCommand, L"Note &info...");
        const auto tidy = [](HMENU menu) {
            const auto separator = [menu](int at) {
                MENUITEMINFOW info{};
                info.cbSize = sizeof(info);
                info.fMask = MIIM_FTYPE;
                return GetMenuItemInfoW(menu, static_cast<UINT>(at), TRUE, &info) && (info.fType & MFT_SEPARATOR);
            };
            for (int i = GetMenuItemCount(menu) - 1; i > 0; --i)
                if (separator(i) && separator(i - 1)) RemoveMenu(menu, static_cast<UINT>(i), MF_BYPOSITION);
            while (GetMenuItemCount(menu) > 0 && separator(0)) RemoveMenu(menu, 0, MF_BYPOSITION);
            while (GetMenuItemCount(menu) > 0 && separator(GetMenuItemCount(menu) - 1))
                RemoveMenu(menu, static_cast<UINT>(GetMenuItemCount(menu) - 1), MF_BYPOSITION);
        };
        tidy(viewMenu_);
        tidy(file);
        InsertMenuW(viewMenu_, 0, MF_BYPOSITION | MF_POPUP, reinterpret_cast<UINT_PTR>(paperPopup_), L"&Paper style");
    }

    // Paper presets in the existing appearance token: Notebook is Segoe Print, ruled, with a
    // cursive title; Clean is Segoe UI with no rules; Study is Segoe Print, ruled, with print
    // titles and a wide margin; Night is ruled Segoe UI on dark paper. -1 is anything else.
    int paperPreset() const {
        const auto& a = surface_.appearance;
        if (a.face == Face::handwriting && a.ruled) return a.cursive ? 0 : 2;
        if (a.face == Face::reading && !a.ruled && !a.cursive) return 1;
        if (a.face == Face::reading && a.ruled && !a.cursive && theme_.dark()) return 3;
        return -1;
    }

    std::wstring paperLabel() const {
        constexpr const wchar_t* names[]{L"Aa Notebook", L"Aa Clean", L"Aa Study", L"Aa Night"};
        const int preset = paperPreset();
        return preset < 0 ? L"Aa Paper" : names[preset];
    }

    static void applyPaper(Appearance& value, int preset) {
        value.family.clear();
        value.face = preset == 1 || preset == 3 ? Face::reading : Face::handwriting;
        value.ruled = preset != 1;
        value.cursive = preset == 0;
    }

    // What opens Quick Note from any program, or empty.
    std::wstring quickKeys() const {
        return hotkey_ == hotkeyDefault ? L"Ctrl+Alt+N" : hotkey_ == hotkeyAlternate ? L"Ctrl+Alt+Shift+N" : L"";
    }

    // First run (U7): once, over an empty library and an empty page, and never in Quick Note.
    void welcome() {
        if (welcomed_ || quick_ || !panels_.valid()) return;
        const auto& page = panels_.page;
        const bool used = page.total > 0 || page.trashed > 0 || page.books.size() > 1;
        if (!used && (working_ || loading_ || !editable_ || note_.id || session_.dirty() || GetWindowTextLengthW(editor_) > 0 ||
                      Sheet::current() || palette_.isOpen() || settingsOpen_)) return;
        welcomed_ = true;
        WritePrivateProfileStringW(L"Editor", L"welcomed", L"1", preferences_.c_str());
        if (used) return;
        WelcomeSpec spec;
        spec.quickKeys = quickKeys();
        spec.paper = paperPreset();
        const auto paper = welcomeSheet(sheetEnv(), spec);
        if (!IsWindow(window_)) return;
        trace_.mark(paper ? "WelcomeStarted" : "WelcomeSkipped");
        if (!paper || *paper < 0 || *paper == spec.paper || quick_ || note_.id) return;
        // The Inbox's paper: this page, and every new note and notebook, start with it.
        applyPaper(inboxDefaults_, *paper);
        defaults_ = inboxDefaults_;
        if (*paper == 3) themeChoice_ = darkTheme;
        else if (spec.paper == 3) themeChoice_ = systemTheme;
        savePreferences();
        palette();
        request(Action::defaults);
    }

    void choosePaper(int preset) {
        if (!editable_ || composing_ || preset < 0 || preset > 3) return;
        auto value = surface_.appearance;
        applyPaper(value, preset);
        // Night turns the theme dark; leaving Night returns it to the system theme.
        const UINT theme = preset == 3 ? darkTheme : paperPreset() == 3 ? systemTheme : themeChoice_;
        if (appearance_ == value && theme == themeChoice_) return;
        themeChoice_ = theme;
        appearance_ = value;
        palette();
        changed();
        SetFocus(editor_);
        constexpr const wchar_t* names[]{L"Paper: Notebook", L"Paper: Clean", L"Paper: Study", L"Paper: Night"};
        status(names[preset]);
    }

    static void appendAlignment(HMENU menu, const BlockStyle& style) {
        constexpr const wchar_t* names[]{L"Align &left", L"&Center", L"Align &right", L"&Justify"};
        for (UINT i = 0; i < 4; ++i) AppendMenuW(menu, MF_STRING, alignBase + i, names[i]);
        CheckMenuRadioItem(menu, alignBase, alignBase + 3, alignBase + static_cast<UINT>(style.alignment), MF_BYCOMMAND);
    }

    void toolbarMenu(UINT id, RECT anchor) {
        if (document_.styles().empty()) return;
        updateMenus();
        const auto track = [&](HMENU menu) {
            return static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, anchor.left, anchor.bottom, 0,
                                                    window_, nullptr));
        };
        UINT chosen{};
        if (id == paperMenu) chosen = track(paperPopup_);
        else {
            const auto menu = CreatePopupMenu();
            if (!menu) return;
            const auto style = currentStyle();
            if (id == styleMenu) {
                for (UINT i = 0; i < 8; ++i) AppendMenuW(menu, MF_STRING, roleBase + i, roleName(static_cast<Role>(i)));
                CheckMenuRadioItem(menu, roleBase, checklistCommand, roleBase + static_cast<UINT>(style.role), MF_BYCOMMAND);
            } else if (id == alignMenu) {
                appendAlignment(menu, style);
            } else {
                const auto state = commandState();
                for (const auto hidden : formatBar_.overflow()) {
                    if (hidden == alignMenu) {
                        const auto align = CreatePopupMenu();
                        appendAlignment(align, style);
                        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(align), L"&Alignment");
                        continue;
                    }
                    const auto* info = lookupCommand(hidden);
                    if (!info) continue;
                    const bool on = (hidden == boldCommand && formatState_.strong) ||
                                    (hidden == italicCommand && formatState_.emphasis) ||
                                    (hidden == highlightCommand && formatState_.highlight) ||
                                    (hidden >= roleBase + 4 && hidden <= roleBase + 6 &&
                                     style.role == static_cast<Role>(hidden - roleBase));
                    AppendMenuW(menu, MF_STRING | (on ? MF_CHECKED : 0) | (commandAvailable(*info, state) ? 0 : MF_GRAYED),
                                hidden, menuText(*info).c_str());
                }
            }
            chosen = track(menu);
            DestroyMenu(menu);
        }
        if (!chosen) {
            if (GetFocus() != formatBar_.toolbar()) SetFocus(editor_);
            return;
        }
        if (id == toolbarOverflow) formatPressed(chosen);
        else command(chosen);
    }

    void formatPressed(UINT id) {
        // List, Quote and Code toggle: pressing one that is on returns the paragraph to plain text.
        if (id >= roleBase + 4 && id <= checklistCommand && !document_.styles().empty() &&
            currentStyle().role == static_cast<Role>(id - roleBase)) id = roleBase;
        command(id);
    }

    FormatState formatState() const {
        FormatState value;
        if (!editor_ || document_.styles().empty()) return value;
        const auto range = selection();
        const auto style = document_.styles()[document_.blockAt(range.start)];
        value.role = style.role;
        value.alignment = style.alignment;
        value.canNest = nests(style.role) && style.depth < 6;
        value.canUnnest = style.depth != 0;
        bool* marks[]{&value.emphasis, &value.strong, &value.highlight};
        for (unsigned k = 0; k < 3; ++k) {
            const auto kind = static_cast<SpanKind>(k);
            if (range.start != range.end) {
                *marks[k] = document_.marked(range, kind);
                continue;
            }
            // At a caret: what typing here would get.
            bool on = (inlineMask_ & (1u << k)) != 0;
            for (const auto& span : document_.spans()) {
                if (on) break;
                on = span.kind == kind && span.start < range.start && span.end > range.start;
            }
            *marks[k] = on;
        }
        value.link = linked(range);
        return value;
    }

    void refreshFormat(bool force = false) {
        if (!modern()) return;
        const auto next = formatState();
        if (!force && next == formatState_) return;
        if ((next.role == Role::code) != (formatState_.role == Role::code)) queueCode(true);
        formatState_ = next;
        formatBar_.state(next);
        bubble_.state(next);
    }

    void selectionChanged() {
        if (replacing_ || !editor_ || document_.styles().empty()) return;
        refreshFormat();
        if (slash_.visible()) slashRefresh();
        if (linkMenu_.visible()) linkRefresh();
        const auto range = selection();
        if (bubble_.visible() && !bubble_.keyboardMode() &&
            (range.start != bubbleRange_.start || range.end != bubbleRange_.end)) bubble_.hide();
        const auto block = document_.blockAt(range.start);
        if (block != caretBlock_) {
            const auto& styles = document_.styles();
            const bool was = caretBlock_ < styles.size() && styles[caretBlock_].role == Role::code;
            caretBlock_ = block;
            if (was || styles[block].role == Role::code) queueCode(true);
        }
    }

    // After a typed character reached the model: shortcuts, the slash menu and the toolbar timer.
    void typed(WPARAM character) {
        if (replacing_ || composing_ || !editable_) return;
        noteTyping();
        if (character >= 32 && autoformat_) {
            const auto range = selection();
            const int caret = range.start;
            if (range.start == range.end && caret > 0 && document_.text()[caret - 1] == static_cast<char16_t>(character)) {
                if (const auto shortcut = typedShortcut(document_, caret)) {
                    closeSlash();
                    applyShortcut(*shortcut, range);
                } else if (character == L'/' && !slash_.visible() && slashAllowed(caret - 1)) {
                    openSlash(caret - 1);
                } else if (character == L'[' && caret > 1 && document_.text()[caret - 2] == u'[' && !linkMenu_.visible() &&
                           linkAllowed({caret, caret})) {
                    openLinkMenu(caret - 2);
                }
            }
        }
        if (slash_.visible()) slashRefresh();
        if (linkMenu_.visible()) linkRefresh();
        refreshFormat();
    }

    // One semantic edit: Rich Edit gets the same change the model made, then the new style.
    bool applyShortcut(const Shortcut& shortcut, TextRange before) {
        const TextRange range{shortcut.cuts.front().start, shortcut.cuts.back().end};
        int removed{};
        for (const auto& cut : shortcut.cuts) removed += cut.end - cut.start;
        const int caret = document_.convert(shortcut, before);
        if (caret < 0) return false;
        const int length = range.end - range.start - removed + static_cast<int>(shortcut.insert.size());
        const auto& text = document_.text();
        const std::wstring value(text.begin() + range.start, text.begin() + range.start + length);
        replacing_ = true;
        SendMessageW(editor_, EM_SETSEL, range.start, range.end);
        SendMessageW(editor_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(value.c_str()));
        const auto block = document_.blockAt(range.start);
        project(block, block);
        SendMessageW(editor_, EM_SETSEL, caret, caret);
        replacing_ = false;
        inlineMask_ = 0;
        changed();
        refreshFormat(true);
        trace_.mark("Autoformat");
        return true;
    }

    // chrome=new: Enter at the end of a heading starts a plain paragraph, as most editors do.
    bool headingEnd() const {
        if (!editable_ || composing_ || replacing_ || document_.styles().empty()) return false;
        const auto range = selection();
        if (range.start != range.end) return false;
        const auto block = document_.blockAt(range.start);
        const auto role = document_.styles()[block].role;
        const int end = document_.start(block + 1) - (block + 1 < document_.blocks().size() ? 1 : 0);
        return range.start == end && (role == Role::title || role == Role::heading2 || role == Role::heading3);
    }

    void plainAfterHeading() {
        const auto range = selection();
        const auto block = document_.blockAt(range.start);
        const auto role = document_.styles()[block].role;
        if (block == 0 || range.start != document_.start(block) ||
            (role != Role::title && role != Role::heading2 && role != Role::heading3)) return;
        document_.settle(block, {});
        project(block, block);
        refreshFormat(true);
    }

    std::optional<std::size_t> taskUnder(LPARAM position) const {
        return surface_.taskAt(editor_, document_, {GET_X_LPARAM(position), GET_Y_LPARAM(position)});
    }

    // One undo step for the clicked box, or for every task in the selection. Works in classic
    // too, so a note with tasks is usable there.
    void toggleTask(std::optional<std::size_t> clicked = {}) {
        if (!editable_ || composing_ || replacing_ || document_.styles().empty()) return;
        const auto caret = selection();
        const TextRange range = clicked ? TextRange{document_.start(*clicked), document_.start(*clicked)} : caret;
        if (!document_.toggleDone(range, caret)) return;
        const auto first = document_.blockAt(range.start), last = document_.lastSelected(range);
        project(first, last);
        changed();
        refreshFormat();
        const auto task = std::ranges::find(document_.styles().begin() + static_cast<std::ptrdiff_t>(first),
                                            document_.styles().end(), Role::task, &BlockStyle::role);
        announce(window_, task->done ? L"Done" : L"Not done");
        trace_.mark("TaskToggled");
    }

    // Enter after ``` (and a language name) makes a code paragraph instead of a new line.
    bool fence() {
        if (!autoformat_ || composing_ || replacing_ || !editable_ || GetKeyState(VK_SHIFT) < 0) return false;
        const auto range = selection();
        if (range.start != range.end) return false;
        const auto shortcut = fenceShortcut(document_, range.start);
        return shortcut && applyShortcut(*shortcut, range);
    }

    bool slashAllowed(int at) const {
        if (at < 0 || document_.styles().empty()) return false;
        const auto block = document_.blockAt(at);
        if (document_.styles()[block].role == Role::code) return false;
        if (at == document_.start(block)) return true;
        const auto before = document_.text()[at - 1];
        return before == u' ' || before == u'\t' || before == 0xA0;
    }

    // The top-left of position's line and the bottom of that line, on screen.
    std::pair<POINT, POINT> lineBox(int position) const {
        POINTL top{};
        SendMessageW(editor_, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&top), position);
        const auto line = SendMessageW(editor_, EM_EXLINEFROMCHAR, 0, position);
        const auto next = SendMessageW(editor_, EM_LINEINDEX, line + 1, 0);
        LONG bottom = top.y + MulDiv(dip(30), surface_.zoom, 100);
        if (next >= 0) {
            POINTL below{};
            SendMessageW(editor_, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&below), next);
            if (below.y > top.y) bottom = below.y;
        }
        POINT first{top.x, top.y}, last{top.x, bottom};
        ClientToScreen(editor_, &first);
        ClientToScreen(editor_, &last);
        return {first, last};
    }

    void openSlash(int at) {
        ensureSlash();
        bubble_.hide();
        const auto box = lineBox(at);
        slashAt_ = at;
        slash_.open(box.first, box.second.y, quick_);
        trace_.mark("SlashOpened");
    }

    void closeSlash() {
        slash_.close();
        slashAt_ = -1;
    }

    // Filters by the characters after the slash, read from Rich Edit: the model may be one
    // keystroke behind while a selection change is reported.
    void slashRefresh() {
        if (!slash_.visible() || slashAt_ < 0) return closeSlash();
        CHARRANGE range{};
        SendMessageW(editor_, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&range));
        if (range.cpMin != range.cpMax || range.cpMin <= slashAt_ || range.cpMin - slashAt_ > 32) return closeSlash();
        std::wstring typedText;
        try {
            typedText = readEditorRange(editor_, slashAt_, range.cpMin);
        } catch (...) {
            return closeSlash();
        }
        if (typedText.empty() || typedText.front() != L'/' || typedText.find_first_of(L"\r\n") != std::wstring::npos ||
            (typedText.size() > 1 && typedText[1] == L' ')) return closeSlash();
        if (!slash_.filter(std::wstring_view(typedText).substr(1))) closeSlash();
    }

    void applySlash(UINT id) {
        const int at = slashAt_;
        const auto range = selection();
        closeSlash();
        if (!id || at < 0 || range.start != range.end || range.start <= at || !editable_ || composing_) return;
        Shortcut shortcut{{{at, range.start}}};
        if (id >= roleBase && id <= checklistCommand) shortcut.role = static_cast<Role>(id - roleBase);
        else if (id == dateCommand) {
            const auto date = todayText();
            shortcut.insert.assign(date.begin(), date.end());
        } else if (id == linkCommand) shortcut.insert = u"[[";
        if (!applyShortcut(shortcut, range)) return;
        trace_.mark("SlashApplied");
        if (id == ribbon || id == question) command(id);
        if (id == linkCommand) openLinkMenu(at);
    }

    // Keys for the slash menu and the bubble while Rich Edit has focus. True when consumed.
    bool popupKey(WPARAM key) {
        if (slash_.visible()) {
            switch (key) {
            case VK_UP: slash_.move(-1); return true;
            case VK_DOWN: slash_.move(1); return true;
            case VK_RETURN:
            case VK_TAB: applySlash(slash_.chosen()); return true;
            case VK_ESCAPE: closeSlash(); return true;
            case VK_LEFT: case VK_RIGHT: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
                closeSlash();
                return false;
            default: return false;
            }
        }
        if (linkMenu_.visible()) {
            switch (key) {
            case VK_UP: linkMenu_.move(-1); return true;
            case VK_DOWN: linkMenu_.move(1); return true;
            case VK_RETURN:
            case VK_TAB:
                settleLinkRows();
                if (linkMenu_.chosen()) {
                    insertLink();
                    if (key == VK_RETURN) swallowChar_ = VK_RETURN;
                    return true;
                }
                closeLinkMenu();
                return false;
            case VK_ESCAPE: closeLinkMenu(); return true;
            case VK_LEFT: case VK_RIGHT: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
                closeLinkMenu();
                return false;
            default: return false;
            }
        }
        if (bubble_.keyboardMode()) return bubble_.keyboard(key);
        if (bubble_.visible() && key == VK_ESCAPE) {
            bubble_.hide();
            return true;
        }
        return false;
    }

    // ---- Note links (U6) --------------------------------------------------------------------
    static NoteId linkId(const std::string& value) {
        NoteId id{};
        const auto end = value.data() + value.size();
        const auto read = std::from_chars(value.data(), end, id);
        return read.ec == std::errc{} && read.ptr == end && id > 0 ? id : 0;
    }

    std::uint64_t libraryMark() const { return std::hash<std::wstring>{}(preferences_.parent_path().wstring()); }

    // Where a link leads now, or nothing when the library could not be read.
    std::optional<LinkTarget> lookUp(const std::string& value) const {
        try {
            return linkTarget(preferences_.parent_path(), linkId(value));
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    static bool touches(const InlineSpan& span, TextRange range) {
        return span.kind == SpanKind::link && (range.start == range.end ? span.start < range.start && span.end > range.start :
                                                                         span.start < range.end && span.end > range.start);
    }

    bool linked(TextRange range) const {
        return std::ranges::any_of(document_.spans(), [&](const InlineSpan& span) { return touches(span, range); });
    }

    // Links are for plain text in the library: not for code, and not inside another link.
    bool linkAllowed(TextRange range) const {
        return !quick_ && !document_.styles().empty() && !selectionInCode(range) && !linked(range);
    }

    // The link whose characters are under a point of the page.
    const InlineSpan* linkUnder(POINT at) const {
        if (document_.spans().empty()) return nullptr;
        POINTL point{at.x, at.y};
        const int nearest = static_cast<int>(SendMessageW(editor_, EM_CHARFROMPOS, 0, reinterpret_cast<LPARAM>(&point)));
        const int size = static_cast<int>(document_.text().size());
        // Rich Edit answers with the nearest gap, so the character may be on either side of it.
        for (const int i : {nearest, nearest - 1}) {
            if (i < 0 || i >= size) continue;
            const auto* link = document_.linkAt({i, i + 1});
            if (!link) continue;
            const auto line = lineBox(i);
            POINT screen = at;
            ClientToScreen(editor_, &screen);
            if (screen.y < line.first.y || screen.y >= line.second.y) continue;
            POINTL from{}, to{};
            SendMessageW(editor_, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&from), i);
            SendMessageW(editor_, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&to), i + 1);
            // The last character of a wrapped line has its end on the next line.
            if (from.y != to.y) to.x = from.x + dip(12);
            if (at.x >= std::min(from.x, to.x) && at.x < std::max(from.x, to.x)) return link;
        }
        return nullptr;
    }

    void openLink(const std::string& value) {
        closePopups();
        if (quick_) return status(L"Links open in the library window, not in Quick Note.");
        const auto target = lookUp(value);
        if (!target) return status(L"Could not read the linked note. Try again.");
        if (target->gone) return status(L"The linked note was deleted forever.");
        if (target->trashed) {
            const auto text = L"\u201C" + shownTitle(target->title) + L"\u201D is in Trash. Restore it to open it.";
            return status(text.c_str());
        }
        trace_.mark("LinkOpened");
        Hit hit{};
        hit.note = target->id;
        openFromPalette(hit);
    }

    LibraryQuery titleQuery(const std::wstring& text) const {
        LibraryQuery query;
        query.text = toUtf8(text);
        query.mode = SearchMode::typing;
        query.scope = Scope::titles;
        query.limit = 50;
        return query;
    }

    // Everything but the open note, which has no use for a link to itself.
    std::vector<Hit> linkable(std::vector<Hit> hits) const {
        std::erase_if(hits, [this](const Hit& hit) { return hit.note == note_.id; });
        return hits;
    }

    std::vector<Hit> findTitles(const std::wstring& text) const {
        try {
            return linkable(browse(preferences_.parent_path(), titleQuery(text)).hits);
        } catch (const std::exception&) {
            return {};
        }
    }

    void openLinkMenu(int at) {
        ensurePalette();
        if (!linkMenu_.created()) linkMenu_.create(window_, theme_, chromeFonts_, [this] { insertLink(); });
        closeSlash();
        bubble_.hide();
        const auto box = lineBox(at);
        linkAt_ = at;
        linkMenu_.open(box.first, box.second.y);
        linkText_.clear();
        linkSerial_ = reader_.request(Channel::links, titleQuery(linkText_));
        trace_.mark("LinkMenuOpened");
    }

    void closeLinkMenu() {
        if (linkMenu_.visible()) reader_.cancel(Channel::links);
        linkMenu_.close();
        linkAt_ = -1;
        linkSerial_ = 0;
    }

    void linkRowsReady(std::uint64_t serial) {
        auto result = reader_.take(Channel::links, serial);
        if (!result || !linkMenu_.visible() || serial != linkSerial_) return;
        linkSerial_ = 0;
        linkMenu_.rows(result->page ? linkable(std::move(result->page->hits)) : std::vector<Hit>{});
        trace_.mark("LinkMenuRows");
    }

    // A key that chooses a row must act on the rows for the text as it is now.
    void settleLinkRows() {
        if (!linkSerial_) return;
        reader_.cancel(Channel::links);
        linkSerial_ = 0;
        linkMenu_.rows(findTitles(linkText_));
    }

    // The text between [[ and the caret filters the list; ]] after a title chooses that note.
    void linkRefresh() {
        if (!linkMenu_.visible() || linkAt_ < 0) return closeLinkMenu();
        CHARRANGE range{};
        SendMessageW(editor_, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&range));
        if (range.cpMin != range.cpMax || range.cpMin < linkAt_ + 2 || range.cpMin - linkAt_ > 100) return closeLinkMenu();
        std::wstring text;
        try {
            text = readEditorRange(editor_, linkAt_, range.cpMin);
        } catch (...) {
            return closeLinkMenu();
        }
        if (!text.starts_with(L"[[") || text.find_first_of(L"\r\n") != std::wstring::npos ||
            (text.size() > 2 && text[2] == L' ')) return closeLinkMenu();
        text.erase(0, 2);
        const bool closed = text.ends_with(L"]]");
        while (text.ends_with(L']')) text.pop_back();
        if (text != linkText_) {
            linkText_ = text;
            linkSerial_ = reader_.request(Channel::links, titleQuery(linkText_));
        }
        // The model may be one keystroke behind: typed() comes back here once it is not.
        if (!closed || static_cast<int>(document_.text().size()) != editorLength(editor_)) return;
        settleLinkRows();
        const auto& rows = linkMenu_.rows();
        const auto same = std::ranges::find_if(rows, [&](const Hit& hit) {
            const auto title = shownTitle(hit.title);
            return CompareStringOrdinal(title.c_str(), -1, text.c_str(), -1, TRUE) == CSTR_EQUAL;
        });
        if (text.empty() || same == rows.end()) return closeLinkMenu();
        linkMenu_.select(static_cast<std::size_t>(same - rows.begin()));
        insertLink();
    }

    static Shortcut linkTo(TextRange replaced, const Hit& hit) {
        Shortcut shortcut{{replaced}};
        shortcut.insert = codeUnits(shownTitle(hit.title));
        shortcut.link = std::to_string(hit.note);
        return shortcut;
    }

    void insertLink() {
        const auto* chosen = linkMenu_.chosen();
        const int at = linkAt_;
        const auto range = selection();
        if (!chosen || at < 0 || range.start != range.end || range.start <= at || !editable_ || composing_) return closeLinkMenu();
        const auto shortcut = linkTo({at, range.start}, *chosen);
        closeLinkMenu();
        if (applyShortcut(shortcut, range)) trace_.mark("LinkInserted");
    }

    // Links the selected text, or puts a linked title at the caret. Pressed again, it removes the link.
    void linkSelection() {
        if (!editable_ || composing_ || replacing_ || document_.styles().empty()) return;
        if (quick_) return status(L"Links are made in the library window, not in Quick Note.");
        const auto range = selection();
        if (range.start != range.end && linked(range)) return unlink();
        if (selectionInCode(range)) return status(L"Links are not available in code.");
        if (linked(range)) return status(L"This text is already a link.");
        if (document_.blockAt(range.start) != document_.lastSelected(range))
            return status(L"Select text in one paragraph to link it.");
        const auto& all = document_.text();
        const std::wstring seed(all.begin() + range.start, all.begin() + std::min(range.end, range.start + 80));
        const auto first = lineBox(range.start), last = lineBox(range.end);
        const RECT anchor{first.first.x, first.first.y, first.first.x + dip(20), last.second.y};
        const auto draft = note_.draft;
        const auto generation = session_.generation();
        const auto chosen = linkSheet(sheetEnv(), [this](const std::wstring& text) { return findTitles(text); }, seed, anchor);
        SetFocus(editor_);
        if (!chosen || draft != note_.draft || generation != session_.generation() || !editable_) return;
        if (range.start == range.end) {
            // An empty cut marks the place.
            if (!applyShortcut(linkTo(range, *chosen), range)) return;
            const auto end = range.start + static_cast<int>(shownTitle(chosen->title).size());
            SendMessageW(editor_, EM_SETSEL, end, end);
            trace_.mark("LinkInserted");
            return;
        }
        if (!document_.link(range, std::to_string(chosen->note))) return;
        linksChanged(range);
    }

    void unlink() {
        const auto range = selection();
        if (!editable_ || composing_ || !document_.link(range, {})) return;
        linksChanged(range);
    }

    void linksChanged(TextRange range) {
        project(document_.blockAt(range.start), document_.lastSelected(range));
        changed();
        refreshFormat(true);
        trace_.mark("LinksChanged");
    }

    // Asks what links to the open note and whether its own links still lead somewhere. The answer
    // comes from the saved library, so it is asked again after everything that changes it.
    void refreshLinks() {
        if (!modern()) return;
        if (quick_ || !note_.id) {
            reader_.cancel(Channel::backlinks);
            if (backlinks_.show({}, false)) layout();
            return;
        }
        ensurePalette();
        LibraryQuery query;
        query.linksOf = note_.id;
        linksFor_ = note_.id;
        reader_.request(Channel::backlinks, query);
    }

    void linksReady(std::uint64_t serial) {
        auto result = reader_.take(Channel::backlinks, serial);
        if (!result || linksFor_ != note_.id || quick_) return;
        auto page = result->page ? std::move(*result->page) : Page{};
        std::vector<std::string> changedLinks;
        for (const auto& target : page.targets) {
            auto value = std::to_string(target.id);
            const auto at = std::ranges::find(surface_.lost, value);
            const bool dead = target.trashed || target.gone;
            if (dead == (at != surface_.lost.end())) continue;
            if (dead) surface_.lost.push_back(value);
            else surface_.lost.erase(at);
            changedLinks.push_back(std::move(value));
        }
        if (!changedLinks.empty())
            for (const auto& span : document_.spans())
                if (span.kind == SpanKind::link && std::ranges::find(changedLinks, span.value) != changedLinks.end())
                    project(document_.blockAt(span.start), document_.blockAt(span.start));
        if (!backlinks_.handle()) {
            if (page.hits.empty()) return;
            backlinks_.create(window_, theme_, chromeFonts_, [this](NoteId id) { openLink(std::to_string(id)); });
            backlinks_.restyle(surface_.paper);
        }
        const bool focused = backlinks_.hasFocus();
        const bool toggled = backlinks_.show(std::move(page.hits), page.more);
        if (focused && !backlinks_.any()) SetFocus(editor_);
        if (toggled) {
            const auto anchor = topAnchor(editor_);
            layout();
            restoreAnchor(editor_, anchor);
        } else if (backlinks_.any() && shownStyle(backlinks_.handle())) {
            RECT area{};
            GetWindowRect(backlinks_.handle(), &area);
            MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&area), 2);
            backlinks_.place(area.left, area.top, area.right - area.left);
        }
        trace_.mark("LinksRefreshed");
    }

    void closePopups() {
        switcher_.close();
        closeLinkMenu();
        closeSlash();
        bubble_.hide();
    }

    bool selectionInCode(TextRange range) const {
        const auto& styles = document_.styles();
        if (styles.empty()) return false;
        for (auto i = document_.blockAt(range.start); i <= document_.lastSelected(range); ++i)
            if (styles[i].role == Role::code) return true;
        return false;
    }

    void mouseSelection() {
        const auto range = selection();
        if (range.start != range.end) showBubble(false);
        else bubble_.hide();
    }

    void showBubble(bool keyboard) {
        if (!modern() || !editable_ || composing_ || !shownStyle(editor_)) return;
        const auto range = selection();
        if (!keyboard && range.start == range.end) return bubble_.hide();
        if (selectionInCode(range)) {
            bubble_.hide();
            if (keyboard) status(L"Selection actions are not available in code.");
            return;
        }
        closeSlash();
        ensureBubble();
        bubble_.quick(quick_);
        refreshFormat(true);
        const auto first = lineBox(range.start);
        const auto last = lineBox(range.end > range.start ? range.end - 1 : range.end);
        RECT bounds{};
        GetWindowRect(editor_, &bounds);
        bubble_.show(first.first, last.second, bounds, keyboard);
        bubbleRange_ = range;
        trace_.mark("BubbleShown");
    }

    void noteTyping() {
        if (!hideTyping_ || !formatBar_.created() || !formatBar_.shown()) {
            typingSince_ = 0;
            return;
        }
        const auto now = GetTickCount64();
        if (!typingSince_ || now - typedLast_ > typingPause) typingSince_ = now;
        typedLast_ = now;
        if (now - typingSince_ < concealAfter) return;
        if (!GetCursorPos(&concealedAt_)) concealedAt_ = {};
        formatBar_.conceal(motion_.animated());
        typingSince_ = 0;
        trace_.mark("ToolbarConcealed");
    }

    void revealToolbar() {
        if (!formatBar_.created() || !formatBar_.concealed()) return;
        formatBar_.reveal();
        typingSince_ = 0;
        trace_.mark("ToolbarRevealed");
    }

    // A pointer move, on screen, from the message itself: a move Windows synthesises while the
    // page scrolls under a still pointer has the same position and never reveals the toolbar.
    void pointerMoved(POINT at) {
        if (formatBar_.created() && formatBar_.concealed() &&
            std::abs(at.x - concealedAt_.x) + std::abs(at.y - concealedAt_.y) > dip(4)) revealToolbar();
    }

    // The code block under the pointer gets a Copy chip. position is the editor's client point.
    void hovered(LPARAM position) {
        if (document_.styles().empty()) return;
        POINTL at{GET_X_LPARAM(position), GET_Y_LPARAM(position)};
        const auto offset = static_cast<int>(SendMessageW(editor_, EM_CHARFROMPOS, 0, reinterpret_cast<LPARAM>(&at)));
        if (offset < 0) return;
        const auto& styles = document_.styles();
        const auto block = document_.blockAt(std::min(offset, static_cast<int>(document_.text().size())));
        if (block == hoverBlock_) return;
        const bool was = hoverBlock_ < styles.size() && styles[hoverBlock_].role == Role::code;
        hoverBlock_ = block;
        if (was || styles[block].role == Role::code) queueCode(true);
    }

    void queueCode(bool force) {
        if (!modern() || codeQueued_ || !editor_) return;
        if (!force && !codeShown_) {
            const auto& styles = document_.styles();
            const bool caret = !styles.empty() && currentStyle().role == Role::code;
            const bool hover = hoverBlock_ < styles.size() && styles[hoverBlock_].role == Role::code;
            if (!caret && !hover) return;
        }
        codeQueued_ = PostMessageW(window_, codeMessage, 0, 0) != FALSE;
    }

    // A language label and a Copy button at the top right of the code block holding the
    // caret and of the one under the pointer.
    void updateCodeChips() {
        codeQueued_ = false;
        const auto& styles = document_.styles();
        std::vector<std::pair<std::size_t, std::size_t>> runs;
        if (!focus_ && !revision_ && !replacing_ && shownStyle(editor_) && !styles.empty()) {
            const auto add = [&](std::size_t block) {
                if (block >= styles.size() || styles[block].role != Role::code) return;
                auto first = block, last = block;
                while (first > 0 && styles[first - 1].role == Role::code) --first;
                while (last + 1 < styles.size() && styles[last + 1].role == Role::code) ++last;
                if (std::ranges::find(runs, std::pair{first, last}) == runs.end()) runs.push_back({first, last});
            };
            add(document_.blockAt(selection().start));
            add(hoverBlock_);
        }
        RECT client{};
        GetClientRect(editor_, &client);
        POINT origin{};
        MapWindowPoints(editor_, window_, &origin, 1);
        std::size_t used{};
        for (const auto& [first, last] : runs) {
            if (used >= codeChipLimit) break;
            POINTL top{}, bottom{};
            SendMessageW(editor_, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&top), document_.start(first));
            const int end = document_.start(last + 1) - (last + 1 < styles.size() ? 1 : 0);
            SendMessageW(editor_, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&bottom), end);
            const int height = dip(24), y = std::max<int>(top.y, 0) + dip(3);
            if (bottom.y < 0 || top.y > client.bottom || y + height > client.bottom) continue;
            if (used == codeChips_.size()) {
                const auto button = CreateWindowExW(0, L"BUTTON", L"Copy code", WS_CHILD | WS_CLIPSIBLINGS | BS_OWNERDRAW,
                                                    0, 0, 0, 0, window_,
                                                    reinterpret_cast<HMENU>(static_cast<UINT_PTR>(codeChipBase + used)),
                                                    instance_, nullptr);
                if (!button) break;
                codeChips_.push_back({button});
            }
            auto& chip = codeChips_[used++];
            const auto language = codeLanguage(document_, first, last);
            chip.first = first;
            chip.last = last;
            chip.language.assign(language.begin(), language.end());
            const auto name = chip.language.empty() ? std::wstring(L"Copy code") : L"Copy " + chip.language + L" code";
            SetWindowTextW(chip.button, name.c_str());
            const int width = codeChipWidth(chip.button, chromeFonts_, chip.language);
            auto above = GetWindow(editor_, GW_HWNDPREV);
            if (above == chip.button) above = GetWindow(chip.button, GW_HWNDPREV);
            SetWindowPos(chip.button, above ? above : HWND_TOP, origin.x + client.right - width - dip(8), origin.y + y, width,
                         height, SWP_SHOWWINDOW | SWP_NOACTIVATE);
            InvalidateRect(chip.button, nullptr, FALSE);
        }
        for (auto i = used; i < codeChips_.size(); ++i) ShowWindow(codeChips_[i].button, SW_HIDE);
        codeShown_ = used;
    }

    void copyCode(std::size_t first, std::size_t last) {
        const auto& styles = document_.styles();
        if (first > last || last >= styles.size()) return;
        const int begin = document_.start(first);
        const int end = document_.start(last + 1) - (last + 1 < styles.size() ? 1 : 0);
        const auto& text = document_.text();
        const std::wstring code(text.begin() + begin, text.begin() + end);
        status(writeClipboard(window_, code) ? L"Code copied" : L"Clipboard is busy. Try copying again.");
    }

    void copyCodeAtCaret() {
        const auto& styles = document_.styles();
        if (styles.empty() || currentStyle().role != Role::code) {
            status(L"Place the caret in a code block to copy it.");
            return;
        }
        auto first = document_.blockAt(selection().start), last = first;
        while (first > 0 && styles[first - 1].role == Role::code) --first;
        while (last + 1 < styles.size() && styles[last + 1].role == Role::code) ++last;
        copyCode(first, last);
    }

    // The selection, or the whole note when nothing is selected.
    void copyAsMarkdown(bool forAi) {
        auto range = selection();
        if (range.start == range.end) range = {0, static_cast<int>(document_.text().size())};
        copyMarkdownOf(document_, range, forAi, manualTitle_, note_.notebook, source_);
    }

    // The open note is copied as it is on the page, any other as last saved. Neither opens it.
    void copyRow(NoteId id, bool forAi) {
        if (id == note_.id) {
            copyMarkdownOf(document_, {0, static_cast<int>(document_.text().size())}, forAi, manualTitle_, note_.notebook, source_);
            return;
        }
        std::optional<Note> note;
        try {
            note = readNote(preferences_.parent_path(), id);
        } catch (const StoreError&) {
            status(L"Could not read the note. Try copying again.");
            return;
        }
        if (!note) {
            status(L"This note is no longer available.");
            return;
        }
        EditorDocument document;
        document.reset(codeUnits(fromUtf8(note->body)), note->blocks, note->spans, note->styles, note->annotations);
        copyMarkdownOf(document, {0, static_cast<int>(document.text().size())}, forAi, note->manualTitle, note->notebook,
                       note->source);
    }

    void copyMarkdownOf(const EditorDocument& document, TextRange range, bool forAi, const std::string& ownTitle,
                        NoteId notebook, const std::string& source) {
        MarkdownLinks links;
        std::map<std::string, std::u16string> titles;
        links.title = [&](const std::string& target) {
            const auto [at, fresh] = titles.try_emplace(target);
            if (fresh) if (const auto found = lookUp(target); found && !found->gone)
                at->second = codeUnits(shownTitle(found->title));
            return at->second;
        };
        std::u16string text;
        if (forAi) {
            const auto& all = document.text();
            NoteOrigin origin;
            origin.ownTitle = !ownTitle.empty();
            origin.title = codeUnits(fromUtf8(origin.ownTitle ? ownTitle : deriveTitle(std::wstring(all.begin(), all.end()))));
            const auto* book = panels_.book(notebook);
            if (notebook == 1) origin.notebook = u"Inbox";
            else if (book) origin.notebook = codeUnits(fromUtf8(book->title));
            origin.source = codeUnits(fromUtf8(source));
            text = markdownForAi(document, range, origin, &links);
        } else {
            text = markdown(document, range, &links);
        }
        if (text.empty()) {
            status(L"Nothing to copy.");
            return;
        }
        ClipboardMark mark{ClipboardSource::markdown, libraryMark()};
        for (const auto& target : links.targets) mark.links.push_back(linkId(target));
        const bool copied = writeClipboard(window_, std::wstring(text.begin(), text.end()), mark);
        status(!copied ? L"Clipboard is busy. Try copying again." : forAi ? L"Copied for AI" : L"Copied as Markdown");
    }

    // Ctrl+Alt+P is also AltGr+P. Where that types a letter, such as US International, the right
    // Alt key keeps typing it.
    static bool altGrLetter(const MSG& message) {
        if (message.message != WM_KEYDOWN || message.wParam != 'P' || GetKeyState(VK_RMENU) >= 0 ||
            GetKeyState(VK_CONTROL) >= 0) return false;
        BYTE keys[256]{};
        keys[VK_CONTROL] = keys[VK_MENU] = 0x80;
        wchar_t text[8]{};
        // Flag 4 leaves the keyboard's dead-key state alone.
        return ToUnicodeEx('P', MapVirtualKeyW('P', MAPVK_VK_TO_VSC), keys, text, 8, 4, GetKeyboardLayout(0)) != 0;
    }

    static std::wstring todayText() {
        wchar_t text[64]{};
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, nullptr, L"ddd d MMM yyyy", text, 64, nullptr);
        return text;
    }

    void insertDate() {
        if (!editable_ || composing_) return;
        const auto date = todayText();
        SendMessageW(editor_, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(date.c_str()));
    }

    Motion motion_;
    MotionMode motionMode_{};
    HMENU motionMenu_{};
    Clock::time_point lastBook_{};
    bool focusLayout_{};
    std::wstring navigationInput_;
    bool storingLook_{};  // A paper default is being written; typing waits in navigationInput_.
    Panels panels_;
    HWND studyButton_{};
    HMENU libraryMenu_{}, organizeMenu_{}, studyMenu_{};
    bool resumePending_{}, menusAttached_{}, restoreSearch_{}, marginQueued_{}, hadMarks_{};
    std::string manualTitle_;
    LibraryChange change_;
    NoteId newBook_{1};
    Appearance newDefaults_, inboxDefaults_, previousDefaults_;
    std::optional<Hit> destination_;
    HMENU bar_{}, viewMenu_{}, formatMenu_{};
    HWND findButton_{}, moreButton_{};
    Surface surface_;
    Appearance defaults_;
    std::optional<Appearance> appearance_;
    std::string source_;
    std::filesystem::path preferences_;
    UINT themeChoice_{systemTheme}, inlineMask_{};
    Theme theme_;
    ChromeStyle chrome_{ChromeStyle::classic};
    HWND probe_{};
    std::unique_ptr<Canvas> probeCanvas_;
    bool probeWanted_{}, probePosted_{}, probePainted_{};
    bool pendingStyle_{}, fresh_{}, wrapped_{true}, focus_{}, initialQuick_{}, typingPaint_{};
    std::optional<bool> wrapOverride_;
    bool conflict_{};
    UINT findMessage_ = RegisterWindowMessageW(FINDMSGSTRINGW);
    FINDREPLACEW find_{};
    wchar_t query_[513]{};
    // chrome=new (U1, U2).
    struct Target {
        Action action{Action::none};
        NoteId note{};
    };
    struct Trashed {
        NoteId note{};
        std::wstring title;
        bool active{};
    };
    // U7: a move or a removed notebook that the toast can undo.
    struct Organized {
        NoteId note{};
        LibraryChange change{};
        NoteId reopen{};  // The open note that went to Trash with its notebook.
        bool journal{};   // The notebook was Today's.
        bool quickBook{};  // Quick Note opened in it.
    };
    ChromeFonts chromeFonts_;
    Banner banner_;
    Operation bannerFor_{};
    std::optional<StoreProblem> bannerReason_;
    Reader reader_;
    Palette palette_;
    FindBar findBar_;
    Toast toast_;
    LibraryView library_;
    ChromeButton searchPill_, overflow_, formatLook_, studyLook_, doneLook_, retryLook_, copyLook_;
    // chrome=new U3.
    struct CodeChip {
        HWND button{};
        std::size_t first{}, last{};
        std::wstring language{};
    };
    FormatBar formatBar_;
    Bubble bubble_;
    SlashMenu slash_;
    LinkMenu linkMenu_, switcher_;
    bool switcherHeld_{};  // Letting go of Ctrl opens the chosen note.
    Trail trail_;
    Backlinks backlinks_;
    std::wstring linkText_;          // What the link menu's rows were asked for.
    std::uint64_t linkSerial_{};     // The request still out for them, or 0.
    NoteId linksFor_{};
    int linkAt_{-1};                 // Where [[ starts.
    bool linksStale_{};
    FormatState formatState_{};
    std::vector<CodeChip> codeChips_;
    Canvas chipCanvas_;
    HMENU paperPopup_{}, inkPopup_{};
    RECT marginRule_{};
    TextRange bubbleRange_{};
    POINT concealedAt_{};
    ULONGLONG typingSince_{}, typedLast_{};
    std::size_t hoverBlock_{SIZE_MAX}, caretBlock_{SIZE_MAX}, codeShown_{};
    int slashAt_{-1};
    WPARAM swallowChar_{};
    bool boxPressed_{};     // The mouse went down on a task's box.
    bool chromeQueued_{};
    bool toolbarOn_{true}, hideTyping_{true}, autoformat_{true}, altReveal_{}, quietArmed_{}, codeQueued_{}, studyLayout_{};
    Canvas titleCanvas_;
    HBRUSH paperBrush_{};
    HWND paletteReturn_{};
    Target target_{};
    std::optional<Trashed> trashed_;
    std::optional<Organized> organized_;
    Organized undoing_{};
    int captionHot_{}, captionDown_{}, pageLeft_{};
    bool active_{true}, ncTracking_{}, libraryHidden_{}, targeted_{}, failedTargeted_{};
    HWND findWindow_{};
    HINSTANCE instance_;
    Activation& activation_;
    Trace& trace_;
    std::wstring profile_;
    HWND window_{}, editor_{}, title_{}, status_{}, inbox_{}, quickButton_{}, done_{}, retry_{}, copyFile_{};
    HWND previousForeground_{};
    HMENU hotkeys_{};
    HFONT font_{}, headingFont_{};
    HBRUSH brush_{};
    HMODULE richEdit_{};
    COLORREF ink_{}, secondaryInk_{};
    std::unique_ptr<Worker> worker_;
    Note note_;
    EditorDocument document_;
    TextRange compositionSelection_{};
    std::optional<Note> previousNote_;
    std::optional<Work> failedSave_;
    std::optional<Operation> lastError_;
    std::optional<Work> failedWork_;
    std::optional<std::uint64_t> copySavedGeneration_;
    std::wstring waitingInput_;
    // Where the queue came from, while it is one paste of waitingSize_ characters.
    ClipboardMark waitingMark_{ClipboardSource::text};
    std::size_t waitingSize_{};
    std::function<void()> checkpointEdit_;
    TextRange checkpointRange_{};
    bool welcomed_{};
    NoteId quickBook_{};                  // Where Quick Note opens; 0 is Inbox.
    std::vector<Notebook> quickBooks_;    // The notebooks, while the library has not been opened.
    ChromeButton quickBookLook_, pinLook_, openLook_;
    RECT statusArea_{};
    bool onTop_{};
    bool openAfter_{};                    // Open in Paperly: the library shows this note next.
    mutable RECT savedMark_{};                    // The green check left of "Saved to ...".
    int newPaper_{-1}, shortcut_{};
    // U6 Today: its notebook (0: one named Journal), whether that notebook is being created, and
    // the note to open with the caret at the end.
    NoteId journal_{}, caretEnd_{};
    bool journalWaiting_{};
    UINT hotkey_{hotkeyOff};
    SettingsView settings_;
    bool settingsOpen_{};
    StudyView study_;
    Slips slips_;
    RevisionBar revisionBar_;
    std::optional<Revision> revision_;
    ReviewView review_;
    bool reviewOpen_{}, reviewWaiting_{};
    SortView sort_;
    bool sortOpen_{}, sortWaiting_{}, sortEmptied_{};
    VersionsView versions_;
    bool versionsOpen_{};
    BackupRunner backup_;
    bool autoBackup_{true}, backupArmed_{}, backupTold_{};
    std::wstring backupFolder_, backupCopying_, backupProblem_;  // An empty folder is the usual one.
    std::int64_t lastBackup_{};
    NoteId sorting_{}, sortAsked_{};  // The note a write from Sort Inbox is about, and the one a suggestion is for.
    std::int64_t openKey_{};
    std::string dueDay_;
    int wheel_{};
    bool reviewFocus_{};
    publishing::Export export_;
    std::filesystem::path exported_;
    std::filesystem::path pendingFile_;
    Session session_;
    NoteId loadId_{};
    unsigned inboxOffset_{};
    ULONGLONG firstDirty_{}, lastTyping_{};
    bool quick_, editable_{}, working_{}, loading_{};
    bool replacing_{}, composing_{}, painted_{}, pasted_{}, committed_{}, errorButtons_{};
    bool nativeEditing_{}, nativeChanged_{}, checkpointApplying_{};
    bool returnToNormal_{}, normalRequested_{}, waitingPaste_{}, waitingCode_{};
};
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    using namespace paperly;
    const auto start = Clock::now();
    try {
        const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        struct Apartment {
            HRESULT result;
            ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
        } apartment{com};
        Trace trace(start);
        int count{};
        const auto arguments = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!arguments) throw std::runtime_error("Could not read launch options");
        const bool quick = count == 2 && std::wstring_view(arguments[1]) == L"--quick";
        LocalFree(arguments);
        if (count != 1 && !quick) {
            MessageBoxW(nullptr, L"Launch Paperly normally or use --quick.", L"Paperly", MB_ICONINFORMATION);
            return 2;
        }
        auto profile = environment(L"PAPERLY_TEST_PROFILE");
        if (profile.empty()) profile = environment(L"PAGEWREN_TEST_PROFILE");
        if (profile.empty()) profile = environment(L"MARGINLEAF_TEST_PROFILE");
        if (!profile.empty()) {
            if (profile.size() > 64 || !std::ranges::all_of(profile, [](wchar_t ch) {
                return (ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9') || ch == L'-';
            })) throw std::runtime_error("Invalid test profile");
            profile.insert(profile.begin(), L'-');
        }
        const auto mode = quick ? Launch::quick : Launch::normal;
        Activation activation(profile);
        if (!activation.primary()) {
            if (activation.forward(mode)) {
                trace.mark("ActivationForwarded");
                return 0;
            }
            MessageBoxW(nullptr, L"Paperly is starting or closing. Try launching again in a moment.",
                        L"Paperly", MB_ICONINFORMATION);
            return 1;
        }
        App app(instance, activation, trace, std::move(profile), mode);
        return app.run(show);
    } catch (...) {
        MessageBoxW(nullptr, L"Paperly could not start. Try reopening it.", L"Paperly", MB_ICONERROR);
        return 1;
    }
}
