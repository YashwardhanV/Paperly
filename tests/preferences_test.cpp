// U4: writing.ini through Preferences, which the window and the Settings page share.
#include "commands.h"
#include "preferences.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

using namespace paperly;
namespace fs = std::filesystem;

namespace {
int failures = 0;
void require(bool ok, const char* label) {
    if (!ok) {
        std::printf("FAIL %s\n", label);
        ++failures;
    }
}

int raw(const fs::path& ini, const wchar_t* key) {
    return static_cast<int>(GetPrivateProfileIntW(L"Editor", key, -99, ini.c_str()));
}

void write(const fs::path& ini, const char* text) {
    std::ofstream(ini, std::ios::binary) << text;
}
}

int main() {
    const auto folder = fs::temp_directory_path() / ("paperly-preferences-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(folder);
    const auto ini = folder / "writing.ini";

    // A missing file gives the defaults: classic, Follow system, motion Follow Windows, 100 %.
    auto p = Preferences::load(ini);
    require(!p.modern && p.theme == systemTheme && p.motion == 0 && p.zoom == 100, "defaults");
    require(p.toolbar && p.hideToolbar && p.autoformat && p.newPaper == -1 && p.shortcut == 0 && p.journal == 0 && !p.welcomed && p.quickBook == 0, "chrome=new defaults");

    // Out-of-range values are clamped or ignored.
    write(ini, "[Editor]\r\nchrome=new\r\ntheme=999\r\nmotion=7\r\nzoom=10\r\nnewPaper=3\r\nshortcut=9\r\njournal=-4\r\nautoformat=0\r\n");
    p = Preferences::load(ini);
    require(p.modern, "chrome=new is read");
    require(p.theme == darkTheme && p.motion == 3 && p.zoom == 50, "clamped");
    require(p.newPaper == -1 && p.shortcut == 2 && !p.autoformat && p.journal == 0, "out-of-range paper is ignored, the shortcut clamped");

    // A round trip keeps every value.
    p.theme = lightTheme;
    p.motion = 2;
    p.zoom = 140;
    p.toolbar = false;
    p.hideToolbar = false;
    p.autoformat = true;
    p.newPaper = 1;
    p.welcomed = true;
    p.shortcut = 1;
    p.journal = 5'000'000'000;
    p.quickBook = 7;
    require(p.autoBackup && p.backupFolder.empty() && !p.lastBackup, "backups are on by default");
    p.autoBackup = false;
    p.backupFolder = L"D:\\100% मेरी\\बैकअप";
    p.lastBackup = 1'800'000'000;
    p.save(ini);
    const auto back = Preferences::load(ini);
    require(back.theme == lightTheme && back.motion == 2 && back.zoom == 140, "round trip: shared values");
    require(!back.toolbar && !back.hideToolbar && back.autoformat && back.newPaper == 1 && back.welcomed && back.quickBook == 7 && back.shortcut == 1 && back.journal == 5'000'000'000,
            "round trip: chrome=new values");

    require(!back.autoBackup && back.backupFolder == p.backupFolder && back.lastBackup == p.lastBackup, "round trip: backups, in any script");
    write(folder / "relative.ini", "[Editor]\r\nbackupFolder=..\\elsewhere\r\n");
    require(Preferences::load(folder / "relative.ini").backupFolder.empty(), "a folder that is not a full path is ignored");

    // Classic writes only what Phase 8 wrote.
    write(ini, "[Editor]\r\n");
    Preferences classic;
    classic.zoom = 120;
    classic.save(ini);
    require(raw(ini, L"zoom") == 120 && raw(ini, L"theme") == static_cast<int>(systemTheme), "classic shared values");
    require(raw(ini, L"toolbar") == -99 && raw(ini, L"newPaper") == -99 && raw(ini, L"shortcut") == -99 &&
            raw(ini, L"journal") == -99,
            "classic writes no chrome=new keys");

    std::error_code ec;
    fs::remove_all(folder, ec);
    if (failures) {
        std::printf("%d preference checks failed\n", failures);
        return 1;
    }
    std::printf("Preferences: defaults, limits, round trip and classic keys passed\n");
    return 0;
}
