#pragma once
// Accessibility for native and owner-drawn controls. Names, roles and states are
// set through Dynamic Annotation (IAccPropServices), so the MSAA proxy and UI
// Automation report them for the real HWND. See §14.

#include <windows.h>

namespace paperly {
void nameControl(HWND control, const wchar_t* name);
// role: ROLE_SYSTEM_* from oleacc.h. state: STATE_SYSTEM_* bits.
void setRole(HWND control, LONG role);
void setState(HWND control, DWORD state);
void describeControl(HWND control, const wchar_t* name, LONG role, DWORD state);
// Names one child of a control's MSAA client object, such as a toolbar button (1-based), and
// tells listeners that the name changed.
void nameChild(HWND control, LONG child, const wchar_t* name);
// Removes the annotations before a control is destroyed or reused.
void clearAnnotations(HWND control);

enum class Urgency { polite, important };
// Announces a status change once. When a UI Automation client is listening
// (Narrator, NVDA), raises a UIA notification from source. Otherwise fires
// EVENT_OBJECT_NAMECHANGE on source, as Phase 8 did. Returns true for UIA.
bool announce(HWND source, const wchar_t* text, Urgency urgency = Urgency::polite);
}
