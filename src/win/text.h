#pragma once

#include <windows.h>

#include <filesystem>
#include <string>
#include <string_view>

namespace paperly {
constexpr int editorLimit = 4 * 1024 * 1024;
std::wstring fromUtf8(std::string_view text);
std::string toUtf8(std::wstring_view text);
std::wstring logicalLines(std::wstring_view text);
std::wstring editorLines(std::wstring text);
std::wstring windowsLines(std::wstring_view text);
std::wstring readEditor(HWND editor);
int editorLength(HWND editor);
std::wstring readEditorRange(HWND editor, int start, int end);
std::wstring readClipboard(HWND owner);
// Where clipboard text came from. Paperly marks its own copies with a private format beside the
// text: its Markdown always formats again when pasted, and its plain text and code never do.
enum class ClipboardSource : unsigned { other, text, markdown };
ClipboardSource clipboardSource(HWND owner);
bool writeClipboard(HWND owner, std::wstring_view value, ClipboardSource source = ClipboardSource::text);
bool meaningful(std::wstring_view text);
std::string deriveTitle(std::wstring_view text);
bool fitsNote(std::wstring_view text);
std::string newToken();
bool saveCopy(HWND owner, std::wstring_view text);
std::filesystem::path chooseBackupFile(HWND owner, bool restore);
std::wstring environment(const wchar_t* name);
std::filesystem::path libraryDirectory(const std::filesystem::path& local);
std::filesystem::path dataDirectory(const std::wstring& profile);
}
