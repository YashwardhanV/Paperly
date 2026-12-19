// U0: Dynamic Annotation gives an owner-drawn control the name, role and state
// a screen reader reads, and announce() always reaches the status control.
#include "uia.h"

#include <oleacc.h>

#include <cstdio>
#include <string>

using namespace paperly;

namespace {
int failures{};

void require(bool value, const std::string& message) {
    if (!value) {
        std::printf("FAIL %s\n", message.c_str());
        ++failures;
    }
}

struct Read {
    std::wstring name;
    LONG role{};
    LONG state{};
};

Read read(HWND control) {
    Read out;
    IAccessible* accessible{};
    if (FAILED(AccessibleObjectFromWindow(control, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
                                          reinterpret_cast<void**>(&accessible)))) return out;
    VARIANT self{};
    self.vt = VT_I4;
    self.lVal = CHILDID_SELF;
    BSTR name{};
    if (SUCCEEDED(accessible->get_accName(self, &name)) && name) {
        out.name = name;
        SysFreeString(name);
    }
    VARIANT value{};
    if (SUCCEEDED(accessible->get_accRole(self, &value)) && value.vt == VT_I4) out.role = value.lVal;
    VariantClear(&value);
    if (SUCCEEDED(accessible->get_accState(self, &value)) && value.vt == VT_I4) out.state = value.lVal;
    VariantClear(&value);
    accessible->Release();
    return out;
}

HWINEVENTHOOK hook{};
int nameChanges{};
HWND watched{};

void CALLBACK changed(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (event == EVENT_OBJECT_NAMECHANGE && window == watched && object == OBJID_CLIENT && child == CHILDID_SELF)
        ++nameChanges;
}

void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
}
}

int main() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const auto instance = GetModuleHandleW(nullptr);
    const auto parent = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 200, 100, nullptr, nullptr, instance, nullptr);
    // A plain custom-drawn control: on its own the proxy reports nothing useful.
    const auto button = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 0, 0, 80, 24, parent,
                                        nullptr, instance, nullptr);
    const auto status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 30, 200, 20, parent, nullptr,
                                        instance, nullptr);
    require(parent && button && status, "windows");

    describeControl(button, L"New note", ROLE_SYSTEM_PUSHBUTTON, STATE_SYSTEM_FOCUSABLE);
    auto seen = read(button);
    require(seen.name == L"New note", "name read back");
    require(seen.role == ROLE_SYSTEM_PUSHBUTTON, "role read back: " + std::to_string(seen.role));
    require((seen.state & STATE_SYSTEM_FOCUSABLE) != 0, "state read back");

    setState(button, STATE_SYSTEM_FOCUSABLE | STATE_SYSTEM_PRESSED);
    require((read(button).state & STATE_SYSTEM_PRESSED) != 0, "state updates");
    setRole(button, ROLE_SYSTEM_CHECKBUTTON);
    require(read(button).role == ROLE_SYSTEM_CHECKBUTTON, "role updates");
    nameControl(button, L"Bold");
    require(read(button).name == L"Bold", "name updates");

    clearAnnotations(button);
    seen = read(button);
    require(seen.name != L"Bold" && seen.role != ROLE_SYSTEM_CHECKBUTTON, "annotations cleared");

    // Without a listening UI Automation client, announce() keeps the Phase 8 behaviour.
    watched = status;
    hook = SetWinEventHook(EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE, nullptr, changed, GetCurrentProcessId(), 0,
                           WINEVENT_OUTOFCONTEXT);
    SetWindowTextW(status, L"Saved");
    const bool viaUia = announce(status, L"Saved", Urgency::polite);
    announce(status, L"Could not save", Urgency::important);
    pump();
    if (!viaUia) require(nameChanges >= 2, "name change events fired: " + std::to_string(nameChanges));
    std::printf("Announce: %s, %d name change events\n", viaUia ? "UIA notification" : "name change fallback",
                nameChanges);
    require(!announce(nullptr, L"x") && !announce(status, nullptr), "invalid announcements are ignored");
    UnhookWinEvent(hook);

    DestroyWindow(parent);
    CoUninitialize();
    std::printf(failures ? "%d accessibility checks failed\n" : "Accessibility checks passed\n", failures);
    return failures ? 1 : 0;
}
