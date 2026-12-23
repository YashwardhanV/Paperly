#pragma once
// U7: every keyboard shortcut on one searchable sheet (Ctrl+/), read from the command table.

#include "commands.h"
#include "sheet.h"

#include <string>

namespace paperly {
constexpr int keysFilterId = 371, keysListId = 372;

// quickKeys: what opens Quick Note from any program, or empty when that is off.
void keyboardSheet(const SheetEnv& env, bool quick, const std::wstring& quickKeys);
}
