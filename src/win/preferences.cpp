#include "preferences.h"
#include "commands.h"

#include <algorithm>
#include <cwchar>
#include <cwctype>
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

// The ini file is read in the PC's code page, which cannot hold every folder name.
std::wstring escaped(const std::wstring& text) {
    std::wstring out;
    for (const auto c : text) {
        wchar_t code[8]{};
        if (c < 0x7f && c >= 0x20 && c != L'%') out += c;
        else if (std::swprintf(code, 8, L"%%%04x", static_cast<unsigned>(c)) > 0) out += code;
    }
    return out;
}

std::wstring unescaped(const std::wstring& text) {
    std::wstring out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto code = text.substr(i + 1, 4);
        if (text[i] == L'%' && code.size() == 4 && std::ranges::all_of(code, [](wchar_t c) { return std::iswxdigit(c) != 0; })) {
            out += static_cast<wchar_t>(std::wcstoul(code.c_str(), nullptr, 16));
            i += 4;
        } else out += text[i];
    }
    return out;
}

std::int64_t readLong(const std::filesystem::path& ini, const wchar_t* key) {
    wchar_t text[24]{};
    GetPrivateProfileStringW(L"Editor", key, L"0", text, static_cast<DWORD>(std::size(text)), ini.c_str());
    return std::max<std::int64_t>(0, std::wcstoll(text, nullptr, 10));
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
    p.welcomed = read(ini, L"welcomed", 0) != 0;
    const int paper = read(ini, L"newPaper", -1);
    p.newPaper = paper >= 0 && paper <= 2 ? paper : -1;
    p.shortcut = std::clamp(read(ini, L"shortcut", 0), 0, 2);
    p.journal = readLong(ini, L"journal");
    p.quickBook = readLong(ini, L"quickBook");
    p.autoBackup = read(ini, L"autoBackup", 1) != 0;
    std::wstring folder(32768, L'\0');
    folder.resize(GetPrivateProfileStringW(L"Editor", L"backupFolder", L"", folder.data(), static_cast<DWORD>(folder.size()), ini.c_str()));
    p.backupFolder = unescaped(folder);
    if (!std::filesystem::path(p.backupFolder).is_absolute()) p.backupFolder.clear();
    p.lastBackup = readLong(ini, L"lastBackup");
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
    write(ini, L"welcomed", welcomed);
    write(ini, L"newPaper", newPaper);
    write(ini, L"shortcut", shortcut);
    WritePrivateProfileStringW(L"Editor", L"quickBook", std::to_wstring(quickBook).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"Editor", L"journal", std::to_wstring(journal).c_str(), ini.c_str());
    write(ini, L"autoBackup", autoBackup);
    WritePrivateProfileStringW(L"Editor", L"backupFolder", escaped(backupFolder).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"Editor", L"lastBackup", std::to_wstring(lastBackup).c_str(), ini.c_str());
}
}
