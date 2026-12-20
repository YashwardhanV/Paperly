#include "uia.h"

#include <iterator>
#include <oleacc.h>
#include <uiautomation.h>

namespace paperly {
namespace {
template<class F>
void withServices(F&& action) {
    IAccPropServices* properties{};
    if (SUCCEEDED(CoCreateInstance(CLSID_AccPropServices, nullptr, CLSCTX_INPROC_SERVER, IID_IAccPropServices,
                                   reinterpret_cast<void**>(&properties)))) {
        action(*properties);
        properties->Release();
    }
}

void setNumber(HWND control, const MSAAPROPID& property, LONG value) {
    withServices([&](IAccPropServices& properties) {
        VARIANT number{};  // Zeroed, as VariantInit does, without importing oleaut32.
        V_VT(&number) = VT_I4;
        V_I4(&number) = value;
        properties.SetHwndProp(control, OBJID_CLIENT, CHILDID_SELF, property, number);
    });
}

template<class T>
T procedure(HMODULE module, const char* name) {
    return reinterpret_cast<T>(reinterpret_cast<void (*)()>(GetProcAddress(module, name)));
}

// UI Automation core, and oleaut32 for its BSTR arguments, load only when an
// assistive client may be present, so a session without one keeps the Phase 8
// module set and footprint.
struct Automation {
    decltype(&UiaClientsAreListening) listening{};
    decltype(&UiaHostProviderFromHwnd) host{};
    decltype(&UiaRaiseNotificationEvent) notify{};
    decltype(&SysAllocString) allocate{};
    decltype(&SysFreeString) free{};
};

const Automation* automation() {
    static Automation api;
    static bool attempted{};
    if (api.notify) return &api;
    if (attempted) return nullptr;
    BOOL reader{};
    SystemParametersInfoW(SPI_GETSCREENREADER, 0, &reader, 0);
    if (!reader && !GetModuleHandleW(L"UIAutomationCore.dll")) return nullptr;
    attempted = true;
    const auto module = LoadLibraryExW(L"UIAutomationCore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto strings = LoadLibraryExW(L"oleaut32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (module && strings) {
        api.listening = procedure<decltype(api.listening)>(module, "UiaClientsAreListening");
        api.host = procedure<decltype(api.host)>(module, "UiaHostProviderFromHwnd");
        api.notify = procedure<decltype(api.notify)>(module, "UiaRaiseNotificationEvent");
        api.allocate = procedure<decltype(api.allocate)>(strings, "SysAllocString");
        api.free = procedure<decltype(api.free)>(strings, "SysFreeString");
        if (api.listening && api.host && api.notify && api.allocate && api.free) return &api;
    }
    api = {};
    if (module) FreeLibrary(module);
    if (strings) FreeLibrary(strings);
    return nullptr;
}
}

void nameControl(HWND control, const wchar_t* name) {
    withServices([&](IAccPropServices& properties) {
        properties.SetHwndPropStr(control, OBJID_CLIENT, CHILDID_SELF, PROPID_ACC_NAME, name);
    });
}

void nameChild(HWND control, LONG child, const wchar_t* name) {
    withServices([&](IAccPropServices& properties) {
        properties.SetHwndPropStr(control, OBJID_CLIENT, static_cast<DWORD>(child), PROPID_ACC_NAME, name);
    });
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, control, OBJID_CLIENT, child);
}

void setRole(HWND control, LONG role) { setNumber(control, PROPID_ACC_ROLE, role); }

void setState(HWND control, DWORD state) { setNumber(control, PROPID_ACC_STATE, static_cast<LONG>(state)); }

void describeControl(HWND control, const wchar_t* name, LONG role, DWORD state) {
    nameControl(control, name);
    setRole(control, role);
    setState(control, state);
}

void clearAnnotations(HWND control) {
    withServices([&](IAccPropServices& properties) {
        MSAAPROPID ids[]{PROPID_ACC_NAME, PROPID_ACC_ROLE, PROPID_ACC_STATE};
        properties.ClearHwndProps(control, OBJID_CLIENT, CHILDID_SELF, ids, static_cast<int>(std::size(ids)));
    });
}

bool announce(HWND source, const wchar_t* text, Urgency urgency) {
    if (!source || !text) return false;
    if (const auto* api = automation(); api && api->listening()) {
        IRawElementProviderSimple* provider{};
        if (SUCCEEDED(api->host(source, &provider)) && provider) {
            const auto display = api->allocate(text);
            const auto activity = api->allocate(L"Paperly.Status");
            const auto result = display && activity ?
                api->notify(provider, NotificationKind_Other,
                            urgency == Urgency::important ? NotificationProcessing_ImportantMostRecent
                                                          : NotificationProcessing_MostRecent,
                            display, activity) : E_OUTOFMEMORY;
            api->free(display);
            api->free(activity);
            provider->Release();
            if (SUCCEEDED(result)) return true;
        }
    }
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, source, OBJID_CLIENT, CHILDID_SELF);
    return false;
}
}
