#pragma once
// The first-run sheet of chrome=new (U7): three cards on one sheet, shown once over an empty
// library. Skipping it changes nothing.

#include "sheet.h"

#include <optional>
#include <string>

namespace paperly {
constexpr int welcomePaperBase = 20;  // Notebook, Clean, Study, Night.

struct WelcomeSpec {
    std::wstring quickKeys;  // "Ctrl+Alt+N", or empty when the shortcut is off.
    int paper{};             // The paper chosen at first, 0 to 3, or -1.
};
// The paper to use, when Start writing was chosen; nothing when it was skipped.
std::optional<int> welcomeSheet(const SheetEnv& env, const WelcomeSpec& spec);
}
