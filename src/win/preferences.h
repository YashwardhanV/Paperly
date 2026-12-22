#pragma once
// writing.ini [Editor]: what Paperly keeps between runs. The window and U4's Settings
// page share these names, defaults and limits. Window placement ([Normal], [Quick])
// stays with the window.

#include <windows.h>

#include <cstdint>
#include <filesystem>

namespace paperly {
struct Preferences {
    UINT theme{226};       // systemTheme, lightTheme or darkTheme in commands.h
    int motion{};          // MotionMode: Follow Windows, Full, Reduced, Off
    int zoom{100};         // Percent, 50 to 300
    bool modern{};         // chrome=new
    // chrome=new only.
    bool toolbar{true}, hideToolbar{true}, autoformat{true};
    int newPaper{-1};      // New notebooks: -1 copies Inbox; 0 Notebook, 1 Clean, 2 Study
    int shortcut{};        // Quick Note from anywhere: 0 Ctrl+Alt+N, 1 Ctrl+Alt+Shift+N, 2 off

    std::int64_t journal{};  // Today's notebook id; 0 finds or creates one named Journal

    static Preferences load(const std::filesystem::path& ini);
    // Writes every value. The chrome=new keys are written only when modern.
    void save(const std::filesystem::path& ini) const;
};
}
