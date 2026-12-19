#include "uia.h"

#include <iterator>
#include <oleacc.h>
#include <oleauto.h>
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
        VARIANT number;
        VariantInit(&number);
        V_VT(&number) = VT_I4;
        V_I4(&number) = value;
        properties.SetHwndProp(control, OBJID_CLIENT, CHILDID_SELF, property, number);
    });
}

template<class T>
T procedure(HMODULE module, const char* name) {
    return reinterpret_cast<T>(reinterpret_cast<void (*)()>(GetProcAddress(module, name)));
}

// UI Automation core loads only when an assistive client may be present, so a
// session without one keeps the Phase 8 module set and footprint.
struct Automation {
    decltype(&UiaClientsAreListening) listening{};
    decltype(&UiaHostProviderFromHwnd) host{};
    decltype(&UiaRaiseNotificationEvent) notify{};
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
    if (!module) return nullptr;
    api.listening = procedure<decltype(api.listening)>(module, "UiaClientsAreListening");
    api.host = procedure<decltype(api.host)>(module, "UiaHostProviderFromHwnd");
    api.notify = procedure<decltype(api.notify)>(module, "UiaRaiseNotificationEvent");
    if (!api.listening || !api.host || !api.notify) {
        api = {};
        FreeLibrary(module);
        return nullptr;
    }
    return &api;
}
}

void nameControl(HWND control, const wchar_t* name) {
    withServices([&](IAccPropServices& properties) {
        properties.SetHwndPropStr(control, OBJID_CLIENT, CHILDID_SELF, PROPID_ACC_NAME, name);
    });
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
            const auto display = SysAllocString(text);
            const auto activity = SysAllocString(L"Paperly.Status");
            const auto result = display && activity ?
                api->notify(provider, NotificationKind_Other,
                            urgency == Urgency::important ? NotificationProcessing_ImportantMostRecent
                                                          : NotificationProcessing_MostRecent,
                            display, activity) : E_OUTOFMEMORY;
            SysFreeString(display);
            SysFreeString(activity);
            provider->Release();
            if (SUCCEEDED(result)) return true;
        }
    }
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, source, OBJID_CLIENT, CHILDID_SELF);
    return false;
}
}
