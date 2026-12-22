#include "preferences.h"
#include "commands.h"

#include <algorithm>
#include <cwchar>
#include <string>
#include <string_view>

namespace paperly {
namespace {
int read(const std::filesystem::path& ini, const wchar_t* key, int fallback) {
    return static_cast<int>(GetPrivateProfileIntW(L"Editor", key, fallback, ini.c_str()));
}

void write(const std::filesystem::path& ini, const wchar_t* key, int value) {
    WritePrivateProfileStringW(L"Editor", key, std::to_wstring(value).c_str(), ini.c_str());
}
}

Preferences Preferences::load(const std::filesystem::path& ini) {
    Preferences p;
    p.theme = static_cast<UINT>(std::clamp(read(ini, L"theme", static_cast<int>(systemTheme)),
                                           static_cast<int>(systemTheme), static_cast<int>(darkTheme)));
    p.motion = std::clamp(read(ini, L"motion", 0), 0, 3);
    p.zoom = std::clamp(read(ini, L"zoom", 100), 50, 300);
    wchar_t chrome[16]{};
    GetPrivateProfileStringW(L"Editor", L"chrome", L"classic", chrome, static_cast<DWORD>(std::size(chrome)), ini.c_str());
    p.modern = std::wstring_view(chrome) == L"new";
    p.toolbar = read(ini, L"toolbar", 1) != 0;
    p.hideToolbar = read(ini, L"hideToolbar", 1) != 0;
    p.autoformat = read(ini, L"autoformat", 1) != 0;
    const int paper = read(ini, L"newPaper", -1);
    p.newPaper = paper >= 0 && paper <= 2 ? paper : -1;
    p.shortcut = std::clamp(read(ini, L"shortcut", 0), 0, 2);
    wchar_t journal[24]{};
    GetPrivateProfileStringW(L"Editor", L"journal", L"0", journal, static_cast<DWORD>(std::size(journal)), ini.c_str());
    p.journal = std::max<std::int64_t>(0, std::wcstoll(journal, nullptr, 10));
    return p;
}

void Preferences::save(const std::filesystem::path& ini) const {
    write(ini, L"theme", static_cast<int>(theme));
    write(ini, L"motion", motion);
    write(ini, L"zoom", zoom);
    if (!modern) return;
    write(ini, L"toolbar", toolbar);
    write(ini, L"hideToolbar", hideToolbar);
    write(ini, L"autoformat", autoformat);
    write(ini, L"newPaper", newPaper);
    write(ini, L"shortcut", shortcut);
    WritePrivateProfileStringW(L"Editor", L"journal", std::to_wstring(journal).c_str(), ini.c_str());
}
}
