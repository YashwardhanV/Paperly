#include "session.h"
#include "export.h"
#include "surface.h"
#include "activation.h"
#include "editor_document.h"
#include "resource.h"
#include "text.h"
#include "worker.h"
#include "panels.h"
#include "motion.h"

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <imm.h>
#include <richedit.h>
#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>

namespace paperly {
namespace {
constexpr wchar_t frameClass[] = L"Paperly.Window";
constexpr UINT_PTR saveTimer = 1;
constexpr int hotkeyId = 1;
constexpr int editorId = 101;
constexpr UINT titleId = 102;
constexpr UINT statusId = 103;
constexpr UINT saveCommand = 200;
constexpr UINT quickCommand = 201;
constexpr UINT doneCommand = 202;
constexpr UINT inboxCommand = 203;
constexpr UINT retryCommand = 204;
constexpr UINT copyFileCommand = 205;
constexpr UINT exitCommand = 206;
constexpr UINT copyCommand = 207;
constexpr UINT pasteCommand = 208;
constexpr UINT cutCommand = 209;
constexpr UINT hotkeyDefault = 210;
constexpr UINT hotkeyAlternate = 211;
constexpr UINT hotkeyOff = 212;
constexpr UINT undoCommand = 213;
constexpr UINT redoCommand = 214;
constexpr UINT historyCommand = 215;
constexpr UINT trashCommand = 216;
constexpr UINT trashListCommand = 217;
constexpr UINT emptyTrashCommand = 218;
constexpr UINT backupCommand = 219;
constexpr UINT restoreLibraryCommand = 220;
constexpr UINT recoverCommand = 222;
constexpr UINT findCommand = 223;
constexpr UINT nextCommand = 224;
constexpr UINT previousCommand = 225;
constexpr UINT systemTheme = 226, lightTheme = 227, darkTheme = 228;
constexpr UINT readingFont = 229, writingFont = 230, codeFont = 231;
constexpr UINT ruledPaper = 232, wordWrap = 233;
constexpr UINT personalFont = 234, cursiveTitle = 235, defaultsCommand = 236, inheritCommand = 237;
constexpr UINT zoomIn = 238, zoomOut = 239, zoomReset = 240, focusCommand = 241, leaveCommand = 242;
constexpr UINT pasteCode = 243, sourceCommand = 244, moreCommand = 245;
constexpr UINT roleBase = 250, alignBase = 260, nestCommand = 264, unnestCommand = 265;
constexpr UINT inkBase = 270, italicCommand = 280, boldCommand = 281, highlightCommand = 282;
constexpr std::size_t bulkText = 64 * 1024;
constexpr UINT motionBase = 290;
constexpr UINT motionTest = WM_APP + 15;
constexpr UINT exportCommand = 221;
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
        if (focus_ && bar_) DestroyMenu(bar_);
        if (brush_) DeleteObject(brush_);
        if (richEdit_) FreeLibrary(richEdit_);
    }

    int run(int show) {
        richEdit_ = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!richEdit_) throw std::runtime_error("Windows Rich Edit is unavailable");
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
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
        theme_ = std::clamp<UINT>(preference(L"theme", systemTheme), systemTheme, darkTheme);
        surface_.zoom = std::clamp(preference(L"zoom", 100), 50, 300);
        motionMode_ = static_cast<MotionMode>(std::clamp(preference(L"motion", 0), 0, 3));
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
        if (profile_.empty() || environment(L"PAPERLY_TEST_HOTKEY") == L"1") configureHotkey(hotkeyDefault);
        ShowWindow(window_, show);
        UpdateWindow(window_);
        SetFocus(editor_);
        if (quick_) {
            ready(true);
            submit(Work{Operation::initialize, {}, {}, 0, 0});
        } else {
            load(0);
        }
        ACCEL keys[]{
            {FVIRTKEY | FCONTROL, 'S', saveCommand}, {FVIRTKEY | FCONTROL, 'N', quickCommand},
            {FVIRTKEY | FCONTROL | FSHIFT, 'F', searchLibrary},
            {FVIRTKEY | FCONTROL | FSHIFT, 'E', exportCommand},
            {FVIRTKEY | FCONTROL | FSHIFT, 'N', newPage},
            {FVIRTKEY | FCONTROL | FSHIFT, 'B', ribbon},
            {FVIRTKEY | FCONTROL | FSHIFT, 'Q', question},
            {FVIRTKEY | FCONTROL, 'O', inboxCommand}, {FVIRTKEY | FCONTROL, VK_RETURN, doneCommand},
            {FVIRTKEY | FCONTROL, 'C', copyCommand}, {FVIRTKEY | FCONTROL, 'X', cutCommand},
            {FVIRTKEY | FCONTROL, 'V', pasteCommand}, {FVIRTKEY | FSHIFT, VK_INSERT, pasteCommand},
            {FVIRTKEY | FCONTROL, VK_INSERT, copyCommand}, {FVIRTKEY | FSHIFT, VK_DELETE, cutCommand},
            {FVIRTKEY | FCONTROL, 'F', findCommand}, {FVIRTKEY, VK_F3, nextCommand},
            {FVIRTKEY | FSHIFT, VK_F3, previousCommand},
            {FVIRTKEY | FCONTROL | FSHIFT, 'V', pasteCode},
            {FVIRTKEY | FCONTROL, 'B', boldCommand}, {FVIRTKEY | FCONTROL, 'I', italicCommand},
            {FVIRTKEY | FCONTROL, VK_OEM_PLUS, zoomIn}, {FVIRTKEY | FCONTROL | FSHIFT, VK_OEM_PLUS, zoomIn},
            {FVIRTKEY | FCONTROL, VK_OEM_MINUS, zoomOut}, {FVIRTKEY | FCONTROL, '0', zoomReset},
            {FVIRTKEY | FCONTROL, VK_ADD, zoomIn}, {FVIRTKEY | FCONTROL, VK_SUBTRACT, zoomOut},
            {FVIRTKEY, VK_F11, focusCommand}, {FVIRTKEY, VK_F6, leaveCommand},
            {FVIRTKEY | FSHIFT, VK_F6, leaveCommand},
            {FVIRTKEY | FCONTROL, 'Z' , undoCommand}, {FVIRTKEY | FCONTROL, 'Y', redoCommand},
        };
        const auto accelerators = CreateAcceleratorTableW(keys, static_cast<int>(std::size(keys)));
        MSG message{};
        for (;;) {
            if (!PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                motion_.wait(note_.id);
                continue;
            }
            if (message.message == WM_QUIT) break;
            motion_.input(message.message);
            if (export_.keyboard(message)) continue;
            if (findWindow_ && IsDialogMessageW(findWindow_, &message)) continue;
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
            if (!accelerators || !TranslateAcceleratorW(window_, accelerators, &message)) {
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
            switch (message) {
            case WM_PAINT: {
                const auto result = DefSubclassProc(window, message, wParam, lParam);
                if (!self.replacing_) {
                    self.surface_.draw(window, self.document_);
                    self.motion_.paintMarker();
                    self.updateMargin();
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
            case WM_LBUTTONDOWN: self.inlineMask_ = 0; self.document_.breakTyping(); break;
            case WM_KEYDOWN:
                if (wParam >= VK_PRIOR && wParam <= VK_DOWN) {
                    self.inlineMask_ = 0;
                    self.document_.breakTyping();
                }
                if (wParam == VK_DELETE || wParam == VK_BACK || wParam == VK_RETURN) {
                    return self.nativeEdit(window, message, wParam, lParam);
                }
                break;
            case WM_CHAR:
                if (wParam >= 32 && !self.replacing_) {
                    self.typingPaint_ = true;
                    self.trace_.mark("TypedInput");
                }
                if (self.switching() && (wParam >= 32 || wParam == VK_RETURN || wParam == VK_BACK)) {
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
                    const auto result = self.nativeEdit(window, message, wParam, lParam);
                    if (wParam >= 32 && !self.replacing_) self.trace_.mark("TypedDispatchEnd");
                    return result;
                }
            case EM_REPLACESEL:
            case WM_SETTEXT:
                return self.nativeEdit(window, message, wParam, lParam);
            case WM_IME_STARTCOMPOSITION:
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
        case WM_HOTKEY: activate(Launch::quick); return 0;
        case activationMessage: activate(static_cast<Launch>(wParam)); return 0;
        case storageMessage: complete(worker_->receive()); return 0;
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
        const auto menu = bar_ = CreateMenu();
        const auto file = CreatePopupMenu();
        hotkeys_ = CreatePopupMenu();
        AppendMenuW(hotkeys_, MF_STRING, hotkeyDefault, L"Ctrl+Alt+N");
        AppendMenuW(hotkeys_, MF_STRING, hotkeyAlternate, L"Ctrl+Alt+Shift+N");
        AppendMenuW(hotkeys_, MF_STRING, hotkeyOff, L"Off");
        AppendMenuW(file, MF_STRING, quickCommand, L"&Quick Note\tCtrl+N");
        AppendMenuW(file, MF_STRING, inboxCommand, L"&Library\tCtrl+O");
        AppendMenuW(file, MF_STRING, saveCommand, L"&Save\tCtrl+S");
        AppendMenuW(file, MF_STRING, copyFileCommand, L"Save &Copy...");
        AppendMenuW(file, MF_STRING | MF_GRAYED, recoverCommand, L"Recover as &New Note");
        AppendMenuW(file, MF_STRING, exportCommand, L"&Export...\tCtrl+Shift+E");
        AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(file, MF_STRING, backupCommand, L"&Back Up Library...");
        AppendMenuW(file, MF_STRING, restoreLibraryCommand, L"&Restore Library...");
        AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(file, MF_POPUP, reinterpret_cast<UINT_PTR>(hotkeys_), L"Quick Note s&hortcut");
        AppendMenuW(file, MF_STRING, exitCommand, L"E&xit");
        const auto edit = CreatePopupMenu();
        AppendMenuW(edit, MF_STRING, undoCommand, L"&Undo\tCtrl+Z");
        AppendMenuW(edit, MF_STRING, redoCommand, L"&Redo\tCtrl+Y");
        AppendMenuW(edit, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(edit, MF_STRING, cutCommand, L"Cu&t\tCtrl+X");
        AppendMenuW(edit, MF_STRING, copyCommand, L"&Copy\tCtrl+C");
        AppendMenuW(edit, MF_STRING, pasteCommand, L"&Paste as text\tCtrl+V");
        AppendMenuW(edit, MF_STRING, pasteCode, L"Paste as &code\tCtrl+Shift+V");
        AppendMenuW(edit, MF_STRING, sourceCommand, L"Note &source...");
        AppendMenuW(edit, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(edit, MF_STRING, findCommand, L"&Find...\tCtrl+F");
        AppendMenuW(edit, MF_STRING, nextCommand, L"Find &Next\tF3");
        AppendMenuW(edit, MF_STRING, previousCommand, L"Find &Previous\tShift+F3");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(file), L"&File");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(edit), L"&Edit");
        const auto library = libraryMenu_ = CreatePopupMenu();
        organizeMenu_ = CreatePopupMenu();
        AppendMenuW(organizeMenu_, MF_STRING, searchLibrary, L"&Search all notebooks\tCtrl+Shift+F");
        AppendMenuW(organizeMenu_, MF_STRING, toggleSidebar, L"Show or hide &sidebar");
        AppendMenuW(organizeMenu_, MF_STRING, newPage, L"&New note in selected notebook\tCtrl+Shift+N");
        AppendMenuW(organizeMenu_, MF_STRING, renamePage, L"Rename current &note...");
        AppendMenuW(organizeMenu_, MF_STRING, movePage, L"&Move current note...");
        AppendMenuW(organizeMenu_, MF_STRING, pageUp, L"Move current note &up");
        AppendMenuW(organizeMenu_, MF_STRING, pageDown, L"Move current note &down");
        AppendMenuW(organizeMenu_, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(organizeMenu_, MF_STRING, createBook, L"&Create notebook...");
        AppendMenuW(organizeMenu_, MF_STRING, renameBook, L"&Rename selected notebook...");
        AppendMenuW(organizeMenu_, MF_STRING, bookUp, L"Move notebook up");
        AppendMenuW(organizeMenu_, MF_STRING, bookDown, L"Move notebook down");
        AppendMenuW(organizeMenu_, MF_STRING, removeBook, L"Remo&ve selected notebook...");
        studyMenu_ = CreatePopupMenu();
        AppendMenuW(studyMenu_, MF_STRING, outline, L"Heading &outline");
        AppendMenuW(studyMenu_, MF_STRING, ribbon, L"Add &ribbon...\tCtrl+Shift+B");
        AppendMenuW(studyMenu_, MF_STRING, question, L"Add &question...\tCtrl+Shift+Q");
        AppendMenuW(studyMenu_, MF_STRING, studyPanel, L"Show &ribbons and questions");
        AppendMenuW(studyMenu_, MF_STRING, revisionMode, L"Re&vision mode...");
        AppendMenuW(library, MF_STRING, historyCommand, L"&Version History...");
        AppendMenuW(library, MF_STRING, trashCommand, L"&Move Note to Trash...");
        AppendMenuW(library, MF_STRING, trashListCommand, L"&Trash...");
        AppendMenuW(library, MF_STRING, emptyTrashCommand, L"&Empty Trash...");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(library), L"&Library");
        viewMenu_ = CreatePopupMenu();
        AppendMenuW(viewMenu_, MF_STRING, systemTheme, L"Follow &system");
        AppendMenuW(viewMenu_, MF_STRING, lightTheme, L"&Light");
        AppendMenuW(viewMenu_, MF_STRING, darkTheme, L"&Dark");
        AppendMenuW(viewMenu_, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(viewMenu_, MF_STRING, readingFont, L"Reading (&Segoe UI)");
        AppendMenuW(viewMenu_, MF_STRING, writingFont, L"&Handwriting (Segoe Print)");
        AppendMenuW(viewMenu_, MF_STRING, codeFont, L"&Monospace (Consolas)");
        AppendMenuW(viewMenu_, MF_STRING, personalFont, L"&Personal font...");
        AppendMenuW(viewMenu_, MF_STRING, cursiveTitle, L"&Cursive titles");
        AppendMenuW(viewMenu_, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(viewMenu_, MF_STRING, ruledPaper, L"&Ruled paper");
        AppendMenuW(viewMenu_, MF_STRING | MF_CHECKED, wordWrap, L"&Word wrap");
        CheckMenuRadioItem(viewMenu_, systemTheme, darkTheme, theme_, MF_BYCOMMAND);
        AppendMenuW(viewMenu_, MF_STRING, inheritCommand, L"Use &notebook defaults");
        AppendMenuW(viewMenu_, MF_STRING, defaultsCommand, L"Make this the notebook de&fault");
        AppendMenuW(viewMenu_, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(viewMenu_, MF_STRING, zoomIn, L"Zoom &in\tCtrl++");
        AppendMenuW(viewMenu_, MF_STRING, zoomOut, L"Zoom &out\tCtrl+-");
        AppendMenuW(viewMenu_, MF_STRING, zoomReset, L"Reset &zoom\tCtrl+0");
        AppendMenuW(viewMenu_, MF_STRING, focusCommand, L"Focus &mode\tF11");
        AppendMenuW(viewMenu_, MF_STRING, leaveCommand, L"Leave &editor\tF6");
        motionMenu_ = CreatePopupMenu();
        AppendMenuW(motionMenu_, MF_STRING, motionBase, L"Follow &Windows");
        AppendMenuW(motionMenu_, MF_STRING, motionBase + 1, L"&Full");
        AppendMenuW(motionMenu_, MF_STRING, motionBase + 2, L"&Reduced");
        AppendMenuW(motionMenu_, MF_STRING, motionBase + 3, L"&Off");
        AppendMenuW(viewMenu_, MF_POPUP, reinterpret_cast<UINT_PTR>(motionMenu_), L"Mo&tion");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(viewMenu_), L"&View");
        formatMenu_ = CreatePopupMenu();
        UINT command = roleBase;
        for (auto role : {L"&Paragraph", L"&Title / Heading 1", L"Heading &2", L"Heading &3", L"&List item", L"&Quote", L"&Code"})
            AppendMenuW(formatMenu_, MF_STRING, command++, role);
        AppendMenuW(formatMenu_, MF_STRING, nestCommand, L"Increase list &depth");
        AppendMenuW(formatMenu_, MF_STRING, unnestCommand, L"Decrease list d&epth");
        AppendMenuW(formatMenu_, MF_SEPARATOR, 0, nullptr);
        command = alignBase;
        for (auto align : {L"Align left", L"Center", L"Align right", L"Justify"})
            AppendMenuW(formatMenu_, MF_STRING, command++, align);
        AppendMenuW(formatMenu_, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(formatMenu_, MF_STRING, boldCommand, L"&Bold\tCtrl+B");
        AppendMenuW(formatMenu_, MF_STRING, italicCommand, L"&Italic\tCtrl+I");
        AppendMenuW(formatMenu_, MF_STRING, highlightCommand, L"&Highlight");
        const auto inks = CreatePopupMenu();
        command = inkBase;
        for (auto ink : {L"&Automatic", L"&Blue", L"&Green", L"&Plum"}) AppendMenuW(inks, MF_STRING, command++, ink);
        AppendMenuW(formatMenu_, MF_POPUP, reinterpret_cast<UINT_PTR>(inks), L"Note i&nk");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(formatMenu_), L"F&ormat");
        SetMenu(window_, menu);

        title_ = control(L"STATIC", L"Inbox", SS_LEFTNOWORDWRAP | SS_ENDELLIPSIS, titleId);
        status_ = control(L"STATIC", L"", SS_LEFT, statusId);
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
        SendMessageW(editor_, EM_SETEVENTMASK, 0, ENM_CHANGE);
        SetWindowSubclass(editor_, editorProc, 1, reinterpret_cast<DWORD_PTR>(this));
        note_.draft = newToken();
        document_.reset();
        setMode();
        SendMessageW(editor_, EM_SETZOOM, surface_.zoom, 100);
        fonts();
        palette();
        enableEditing(quick_);
        errorActions(false);
        status(quick_ ? L"New note · Inbox" : L"Opening Inbox…");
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

    void saveWindow() const {
        const auto section = initialQuick_ ? L"Quick" : L"Normal";
        const auto write = [&](const wchar_t* group, const wchar_t* key, int value) {
            WritePrivateProfileStringW(group, key, std::to_wstring(value).c_str(), preferences_.c_str());
        };
        write(L"Editor", L"theme", theme_);
        write(L"Editor", L"motion", static_cast<int>(motionMode_));
        write(L"Editor", L"zoom", surface_.zoom);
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
        if (old) DeleteObject(old);
        if (oldHeading) DeleteObject(oldHeading);
    }

    void palette(bool apply = true) {
        HIGHCONTRASTW contrast{sizeof(contrast), 0, nullptr};
        SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
        const bool highContrast = (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
        DWORD light = 1;
        DWORD size = sizeof(light);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
        const BOOL dark = !highContrast && (theme_ == darkTheme || (theme_ == systemTheme && light == 0));
        surface_.resolve(appearance_.value_or(defaults_), dark, highContrast);
        const auto chrome = highContrast ? GetSysColor(COLOR_BTNFACE) : dark ? RGB(25, 26, 24) : RGB(240, 238, 231);
        ink_ = surface_.ink;
        secondaryInk_ = highContrast ? GetSysColor(COLOR_BTNTEXT) : dark ? RGB(192, 193, 184) : RGB(80, 84, 75);
        if (brush_) DeleteObject(brush_);
        brush_ = CreateSolidBrush(chrome);
        DwmSetWindowAttribute(window_, 20, &dark, sizeof(dark));
        SendMessageW(editor_, EM_SETBKGNDCOLOR, 0, surface_.paper);
        if (apply) project();
        updateMenus();
        InvalidateRect(window_, nullptr, TRUE);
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
        CheckMenuRadioItem(viewMenu_, systemTheme, darkTheme, theme_, MF_BYCOMMAND);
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
        CheckMenuRadioItem(formatMenu_, roleBase, roleBase + 6, roleBase + static_cast<UINT>(style.role), MF_BYCOMMAND);
        CheckMenuRadioItem(formatMenu_, alignBase, alignBase + 3, alignBase + static_cast<UINT>(style.alignment), MF_BYCOMMAND);
        const auto inks = GetSubMenu(formatMenu_, GetMenuItemCount(formatMenu_) - 1);
        CheckMenuRadioItem(inks, inkBase, inkBase + 3, inkBase + static_cast<UINT>(value.ink), MF_BYCOMMAND);
        for (UINT i = 0; i < 3; ++i) {
            const auto range = selection();
            check(formatMenu_, italicCommand + i, range.start == range.end ? (inlineMask_ & (1u << i)) != 0 :
                  document_.marked(range, static_cast<SpanKind>(i)));
        }
        EnableMenuItem(formatMenu_, nestCommand, MF_BYCOMMAND | (style.role == Role::list && style.depth < 6 ? MF_ENABLED : MF_GRAYED));
        EnableMenuItem(formatMenu_, unnestCommand, MF_BYCOMMAND | (style.depth ? MF_ENABLED : MF_GRAYED));
    }

    void toggleFocus() {
        if (composing_) return;
        const auto anchor = topAnchor(editor_);
        if (!focus_) motion_.chrome(Effect::focus, note_.id, 0, brush_, false);
        focusLayout_ = true;
        focus_ = !focus_;
        SetMenu(window_, focus_ ? nullptr : bar_);
        DrawMenuBar(window_);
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
    }

    void status(const wchar_t* value) const {
        if (!status_) return;
        wchar_t current[256]{};
        GetWindowTextW(status_, current, 256);
        if (wcscmp(current, value) == 0) return;
        SetWindowTextW(status_, value);
        NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, status_, OBJID_CLIENT, CHILDID_SELF);
    }

    void errorActions(bool show) {
        errorButtons_ = show;
        if (!show) conflict_ = false;
        EnableMenuItem(bar_, recoverCommand, MF_BYCOMMAND | (conflict_ ? MF_ENABLED : MF_GRAYED));
        ShowWindow(retry_, show ? SW_SHOW : SW_HIDE);
        ShowWindow(copyFile_, show ? SW_SHOW : SW_HIDE);
        layout();
    }

    void enableEditing(bool allowed) {
        editable_ = allowed;
        SendMessageW(editor_, EM_SETREADONLY, !allowed, 0);
    }

    void ready(bool capture) {
        enableEditing(true);
        SetFocus(editor_);
        trace_.mark(capture ? "EditorCanAcceptInput" : "RestoredNoteEditable");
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
                SetFocus(editor_);
                return;
            }
            applied = document_.toggle(range, static_cast<SpanKind>(bit));
        } else {
            const bool role = id >= roleBase && id <= roleBase + 6;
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
            if (!pickFont(window_, family) || draft != note_.draft || !editable_) return;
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
        if ((id >= roleBase && id <= roleBase + 6) || (id >= alignBase && id <= unnestCommand) ||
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
        case pasteCode: paste(true); break;
        case sourceCommand: {
            if (!editable_ || composing_) return;
            auto value = fromUtf8(source_);
            const auto draft = note_.draft;
            if (editSource(window_, value) && draft == note_.draft && editable_ && source_ != toUtf8(value)) {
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
            theme_ = id;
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
            if (MessageBoxW(window_, L"Permanently remove the notes in Trash?", L"Empty Trash",
                            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES) request(Action::emptyTrash);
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
            if (trash && MessageBoxW(window_,L"Restore this note to its notebook?",L"Paperly Trash",
                                      MB_YESNO|MB_ICONQUESTION) != IDYES) return;
            panels_.drawer = false;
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
            panels_.study(document_,id == outline);
            resizePanels();
            SetFocus(panels_.item(marksList));
            return;
        }
        const auto range = selection();
        const auto draft = note_.draft;
        if (id == ribbon || id == question) {
            const bool q = id == question;
            auto label = ask(window_,q ? L"Margin question" : L"Bookmark ribbon",
                            q ? L"Question about the current paragraph" : L"Ribbon name (optional)",{},!q,512);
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
        if (id == revisionMode) {
            ShowWindow(editor_,SW_HIDE);
            review(window_,document_);
            layout();
            SetFocus(editor_);
            return;
        }
        if (id == renamePage) {
            const auto value = ask(window_,L"Rename note",L"Title (clear to use the first line)",manualTitle_,true);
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
            resizePanels();
            request(Action::newNote);
            return;
        }
        LibraryChange change;
        if (id == createBook) {
            const auto name = ask(window_,L"New notebook",L"Notebook name");
            if (!name) return;
            change = {Mutation::create,0,*name};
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
                const auto target = chooseDestination(window_,panels_.page.books,current);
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
                const auto name = ask(window_,L"Rename notebook",L"Notebook name",book->title);
                if (!name) return;
                change = {Mutation::rename,change.notebook,*name};
            } else if (id == removeBook) {
                const auto message = L"Remove “" + fromUtf8(book->title) +
                    L"”?\n\nYes moves its notes to Inbox.\nNo sends them to Trash.\nCancel keeps the notebook.";
                const auto result = MessageBoxW(window_,message.c_str(),L"Remove notebook",
                                                 MB_YESNOCANCEL|MB_DEFBUTTON3|MB_ICONWARNING);
                if (result != IDYES && result != IDNO) return;
                change.kind = result == IDYES ? Mutation::remove : Mutation::discard;
            }
        } else return;
        if (draft != note_.draft || !editable_) return;
        change_ = std::move(change);
        request(Action::organize);
    }

    void openFind() {
        if (findWindow_) { SetForegroundWindow(findWindow_); return; }
        find_.lStructSize = sizeof(find_);
        find_.hwndOwner = window_;
        find_.lpstrFindWhat = query_;
        find_.wFindWhatLen = static_cast<WORD>(std::size(query_));
        find_.Flags = FR_DOWN | (find_.Flags & (FR_MATCHCASE | FR_WHOLEWORD));
        findWindow_ = FindTextW(&find_);
        if (!findWindow_) status(L"Could not open Find.");
    }

    void findMatch(bool forward) {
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
        if (!search(forward ? range.end : range.start, forward ? length : 0) &&
            !search(forward ? 0 : length, forward ? length : 0)) {
            status(L"No match in this note.");
            return;
        }
        SendMessageW(editor_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&match.chrgText));
        SendMessageW(editor_, EM_SCROLLCARET, 0, 0);
        motion_.mark(note_.id, surface_, document_, {match.chrgText.cpMin, match.chrgText.cpMax}, false);
        if (!errorButtons_) status(session_.dirty() ? L"Unsaved changes" : L"Saved to Inbox");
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
            status(errorButtons_ ? recoveredCopyStatus : L"Copy saved.");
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
        return true;
    }

    void changed() {
        if (!quick_) panels_.indicate(document_);
        updateMargin();
        // A failed checkpoint re-enables editing. Its selection belongs to the
        // previous text, so a subsequent retry must never replay that edit.
        if (checkpointEdit_) {
            checkpointEdit_ = {};
            if (session_.pending() == Action::checkpoint) session_.take();
            if (failedWork_ && failedWork_->operation == Operation::checkpoint) failedWork_.reset();
        }
        if (!session_.dirty()) firstDirty_ = GetTickCount64();
        session_.edit();
        if (!errorButtons_) status(L"Unsaved changes");
        else if (copySavedGeneration_) status(L"New edits are unsaved. Retry Inbox or save a copy.");
        copySavedGeneration_.reset();
        const auto age = GetTickCount64() - firstDirty_;
        SetTimer(window_, saveTimer, static_cast<UINT>(age >= 3000 ? 1 : std::min<ULONGLONG>(600, 3000 - age)), nullptr);
    }

    void paste(bool code = false) {
        if (composing_) return;
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) {
            status(L"Paste requires Unicode text.");
            return;
        }
        const auto text = readClipboard(window_);
        if (text.empty()) return;
        if (session_.pending() == Action::quick && !quick_) {
            auto combined = waitingInput_ + text;
            if (fitsNote(combined)) {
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
            if (MessageBoxW(window_, warning.c_str(), L"Paste too large", MB_YESNO | MB_ICONINFORMATION) == IDYES)
                saveCopy(window_, after);
            return;
        }
        if (!document_.canRetain(range)) {
            requestCheckpoint(range, [this, text, code, after = std::move(after)] {
                insert(text, after, code);
                recordPaste();
            });
            return;
        }
        insert(text, after, code);
        recordPaste();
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
        auto path = chooseBackupFile(window_, restore);
        if (path.empty()) return;
        if (restore && MessageBoxW(window_, L"Open this backup as the active library? The current library will be kept.",
                                   L"Restore Paperly Library", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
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
            work.operation == Operation::restoreLibrary || work.operation == Operation::restoreNote) {
            panels_.blocked = true;
            panels_.cancel();
        }
        worker_->submit(std::move(work));
        working_ = true;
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
            status(L"Saving position…");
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
            errorActions(true);
            status(L"Note exceeds the size limit. Shorten it or save a copy.");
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
        status(L"Saving…");
    }

    void retry() {
        if (working_) return;
        copySavedGeneration_.reset();
        errorActions(false);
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
        const bool saving = result.operation == Operation::save || result.operation == Operation::saveView;
        if (result.operation == Operation::load && destination_ && result.noteId != loadId_) {
            load(loadId_);
            return;
        }
        if (result.operation == Operation::load && destination_ && !result.note && !result.error)
            result.error = StoreProblem::conflict;
        if (result.error) {
            if (!quick_ && !loading_) panels_.refresh();
            restoreSearch_ = false;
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
            status(copySavedGeneration_ == session_.generation() ? recoveredCopyStatus : problemText(*result.error));
            errorActions(true);
            if (conflict_) status(L"Note changed on disk. Use File > Recover as New Note to keep both.");
            if (result.operation != Operation::load) enableEditing(true);
            if (result.operation == Operation::initialize && session_.pending() != Action::none) flush();
            return;
        }
        if (saving) resumePending_ = false;
        if (!saving) failedWork_.reset();
        errorActions(false);
        switch (result.operation) {
        case Operation::organize: {
            const auto kind = result.change.kind;
            const auto book = result.change.notebook;
            const bool removed = kind == Mutation::remove || kind == Mutation::discard;
            if (removed && note_.notebook == change_.notebook && kind == Mutation::discard && note_.id) {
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
            else if (!panels_.hasFocus()) SetFocus(editor_);
            status(L"Library updated");
            break;
        }
        case Operation::defaults:
            defaults_ = result.defaults;
            ready(quick_);
            if (note_.notebook == 1) inboxDefaults_ = defaults_;
            if (!quick_) panels_.refresh();
            status(note_.notebook == 1 ? L"Inbox writing defaults saved." : L"Notebook writing defaults saved.");
            break;
        case Operation::initialize:
            inboxDefaults_ = defaults_ = result.defaults;
            if (!appearance_ && surface_.appearance != defaults_) palette();
            if (!session_.dirty()) status(L"New note · Inbox");
            break;
        case Operation::load:
            if (destination_ && !destination_->block && result.note && result.note->id != note_.id && !quick_)
                motion_.capture(Effect::turn, result.note->id, surface_, document_, backward(result.note->id));
            inboxDefaults_ = result.inboxDefaults;
            defaults_ = result.defaults;
            loading_ = false;
            replace(result.note);
            resumePending_ = loadId_ != 0 && note_.id != 0;
            ready(false);
            if (destination_) locateHit();
            motion_.present(note_.id);
            if (!navigationInput_.empty()) {
                auto input = std::exchange(navigationInput_, {});
                for (auto c : input) SendMessageW(editor_, WM_CHAR, c == L'\n' ? VK_RETURN : c, 1);
            }
            if (!quick_) {
                panels_.active = note_.id;
                if (!panels_.selectActive()) panels_.refresh(!panels_.query.after.id);
                if (std::exchange(restoreSearch_,false) && panels_.left) SetFocus(panels_.item(searchBox));
            }
            break;
        case Operation::saveView:
            note_.caret = failedSave_->note.caret;
            note_.firstLine = failedSave_->note.firstLine;
            note_.firstVisible = failedSave_->note.firstVisible;
            failedSave_.reset();
            status(!session_.dirty() ? savedStatus() : L"Unsaved changes");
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
            status(!session_.dirty() ? savedStatus() : L"Unsaved changes");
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
            panels_.query.after = {};
            replace(std::nullopt);
            load(0);
            return;
        case Operation::reinstate:
            panels_.query.after = {};
            load(result.noteId);
            return;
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
            panels_.query.after = {};
            checkpointEdit_ = {};
            replace(std::nullopt);
            load(0);
            return;
        }
        if (working_) return;
        if (session_.needsFlush()) flush();
        else if (saving && session_.dirty()) {
            SetTimer(window_, saveTimer, 1, nullptr);
        }
    }

    const wchar_t* savedStatus() const { return note_.notebook == 1 ? L"Saved to Inbox" : L"Saved to notebook"; }

    void replace(const std::optional<Note>& note) {
        note_ = note.value_or(Note{});
        resumePending_ = false;
        checkpointEdit_ = {};
        copySavedGeneration_.reset();
        if (!note) note_.draft = newToken();
        const auto logical = fromUtf8(note_.body);
        document_.reset(codeUnits(logical), note_.blocks, note_.spans, note_.styles, note_.annotations);
        manualTitle_ = note_.manualTitle;
        if (!quick_) panels_.indicate(document_);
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
        status(note ? savedStatus() : L"New note · Inbox");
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
            MessageBoxW(window_, L"Close and discard the unsaved text? Choose No to keep editing or save a copy.",
                        L"Unsaved Paperly note", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES) {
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
            panels_.studying = panels_.drawer = false;
            quick_ = true;
            replace(std::nullopt);
            setMode();
            ready(true);
            if (!waitingInput_.empty()) {
                insert(waitingInput_, waitingInput_, std::exchange(waitingCode_, false));
                waitingInput_.clear();
                if (std::exchange(waitingPaste_, false)) recordPaste();
            }
            return;
        }
        if (action == Action::finish) {
            quick_ = false;
            normalRequested_ = false;
            setMode();
            if (returnToNormal_) {
                defaults_ = previousDefaults_;
                replace(previousNote_);
                ready(false);
                panels_.refresh();
                if (previousForeground_ && previousForeground_ != window_ && IsWindow(previousForeground_)) {
                    SetForegroundWindow(previousForeground_);
                }
            } else {
                load(0);
            }
            returnToNormal_ = false;
            previousNote_.reset();
            return;
        }
        if (action == Action::openNote) {
            load(loadId_);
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
            work.note.id = loadId_;
            break;
        case Action::organize:
            work.operation = Operation::organize;
            work.change = change_;
            break;
        case Action::defaults:
            work.note.notebook = note_.notebook;
            work.operation = Operation::defaults;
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
        case Action::trash: work.operation = Operation::trash; break;
        case Action::emptyTrash: work.operation = Operation::emptyTrash; break;
        case Action::backup:
        case Action::restoreLibrary:
            work.operation = action == Action::backup ? Operation::backup : Operation::restoreLibrary;
            work.path = std::move(pendingFile_);
            status(action == Action::backup ? L"Backing up library…" : L"Checking backup…");
            break;
        case Action::exportText:
            export_.open(window_, preferences_.parent_path(), note_);
            enableEditing(true);
            return;
        case Action::retryOperation:
            if (!failedWork_) {
                ready(false);
                return;
            }
            work = *failedWork_;
            break;
        default: return;
        }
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
                if (MessageBoxW(window_, L"Restore this note to its notebook?", L"Paperly Trash",
                                MB_YESNO | MB_ICONQUESTION) == IDYES) {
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

    Motion motion_;
    MotionMode motionMode_{};
    HMENU motionMenu_{};
    Clock::time_point lastBook_{};
    bool focusLayout_{};
    std::wstring navigationInput_;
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
    UINT theme_{systemTheme}, inlineMask_{};
    bool pendingStyle_{}, fresh_{}, wrapped_{true}, focus_{}, initialQuick_{}, typingPaint_{};
    std::optional<bool> wrapOverride_;
    bool conflict_{};
    UINT findMessage_ = RegisterWindowMessageW(FINDMSGSTRINGW);
    FINDREPLACEW find_{};
    wchar_t query_[513]{};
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
    std::function<void()> checkpointEdit_;
    TextRange checkpointRange_{};
    publishing::Export export_;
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
