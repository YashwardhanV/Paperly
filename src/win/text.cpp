#include "text.h"
#include "platform.h"

#include <commdlg.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <cwchar>
#include <memory>
#include <richedit.h>

namespace paperly {
namespace {
bool space(wchar_t value) {
    WORD kind{};
    GetStringTypeW(CT_CTYPE1, &value, 1, &kind);
    return (kind & C1_SPACE) != 0;
}

struct BreakIterator;
struct Graphemes {
    using Open = BreakIterator* (*)(int, const char*, const wchar_t*, int, int*);
    using Next = int (*)(BreakIterator*);
    using Close = void (*)(BreakIterator*);

    HMODULE module = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    Open open = get<Open>("ubrk_open");
    Next next = get<Next>("ubrk_next");
    Close close = get<Close>("ubrk_close");
    ~Graphemes() { if (module) FreeLibrary(module); }

private:
    template <class Function> Function get(const char* name) {
        const auto address = module ? GetProcAddress(module, name) : nullptr;
        static_assert(sizeof(address) == sizeof(Function));
        Function function{};
        std::memcpy(&function, &address, sizeof(function));
        return function;
    }
};
}

std::wstring fromUtf8(std::string_view text) {
    if (text.empty()) return {};
    const auto length = static_cast<int>(text.size());
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, nullptr, 0);
    if (!count) throw std::runtime_error("The note contains invalid UTF-8");
    std::wstring result(count, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, result.data(), count);
    return result;
}

std::string toUtf8(std::wstring_view text) {
    if (text.empty()) return {};
    const auto length = static_cast<int>(text.size());
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
    if (!count) throw std::runtime_error("The note contains invalid Unicode");
    std::string result(count, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, result.data(), count, nullptr, nullptr);
    return result;
}

std::wstring logicalLines(std::wstring_view text) {
    std::wstring result;
    result.reserve(text.size());
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text[index] != L'\r') {
            result.push_back(text[index]);
            continue;
        }
        result.push_back(L'\n');
        if (index + 1 < text.size() && text[index + 1] == L'\n') ++index;
    }
    return result;
}

std::wstring editorLines(std::wstring text) {
    std::replace(text.begin(), text.end(), L'\n', L'\r');
    return text;
}

std::wstring windowsLines(std::wstring_view text) {
    std::wstring result;
    result.reserve(text.size());
    for (const wchar_t value : text) {
        if (value == L'\n') result.push_back(L'\r');
        result.push_back(value);
    }
    return result;
}

int editorLength(HWND editor) {
    GETTEXTLENGTHEX length{GTL_PRECISE | GTL_NUMCHARS, 1200};
    const auto count = SendMessageW(editor, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&length), 0);
    if (count < 0 || count > editorLimit) throw std::runtime_error("Could not read the editor");
    return static_cast<int>(count);
}

std::wstring readEditorRange(HWND editor, int start, int end) {
    if (start == end) return {};
    std::wstring text(static_cast<std::size_t>(end - start) + 1, L'\0');
    TEXTRANGEW range{{start, end}, text.data()};
    const auto copied = SendMessageW(editor, EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&range));
    if (copied != end - start) throw std::runtime_error("Could not read the changed text");
    text.resize(static_cast<std::size_t>(copied));
    return logicalLines(text);
}

std::wstring readEditor(HWND editor) {
    const auto count = editorLength(editor);
    std::wstring text(static_cast<std::size_t>(count) + 1, L'\0');
    GETTEXTEX options{static_cast<DWORD>(text.size() * sizeof(wchar_t)), GT_RAWTEXT, 1200, nullptr, nullptr};
    const auto copied = SendMessageW(editor, EM_GETTEXTEX, reinterpret_cast<WPARAM>(&options),
                                    reinterpret_cast<LPARAM>(text.data()));
    if (copied < 0 || copied > count) throw std::runtime_error("Could not read the editor");
    text.resize(static_cast<std::size_t>(copied));
    return logicalLines(text);
}

std::wstring readClipboard(HWND owner) {
    if (!OpenClipboard(owner)) throw std::runtime_error("Could not open the clipboard");
    struct CloseClipboardOnExit { ~CloseClipboardOnExit() { CloseClipboard(); } } close;
    const auto data = GetClipboardData(CF_UNICODETEXT);
    if (!data) throw std::runtime_error("The clipboard has no plain Unicode text");
    const auto size = GlobalSize(data) / sizeof(wchar_t);
    const auto* value = static_cast<const wchar_t*>(GlobalLock(data));
    if (!value) throw std::runtime_error("Could not read the clipboard");
    struct UnlockClipboard { HGLOBAL data; ~UnlockClipboard() { GlobalUnlock(data); } } unlock{data};
    const auto* end = std::wmemchr(value, L'\0', std::min(size, static_cast<std::size_t>(editorLimit) * 2 + 1));
    if (!end) throw std::runtime_error("The clipboard text exceeds the note limit");
    return logicalLines(std::wstring_view(value, static_cast<std::size_t>(end - value)));
}

namespace {
// What the private format holds, followed by count note ids.
struct MarkHeader {
    unsigned source{}, count{};
    std::uint64_t library{};
};

UINT sourceFormat() {
    static const UINT format = RegisterClipboardFormatW(L"Paperly.TextSource");
    return format;
}
}

ClipboardMark clipboardMark(HWND owner) {
    const auto format = sourceFormat();
    if (!format || !IsClipboardFormatAvailable(format) || !OpenClipboard(owner)) return {};
    struct CloseClipboardOnExit { ~CloseClipboardOnExit() { CloseClipboard(); } } close;
    const auto data = GetClipboardData(format);
    const auto size = data ? GlobalSize(data) : 0;
    if (size < sizeof(MarkHeader)) return {};
    const auto* bytes = static_cast<const char*>(GlobalLock(data));
    if (!bytes) return {};
    MarkHeader header;
    std::memcpy(&header, bytes, sizeof(header));
    ClipboardMark mark;
    mark.source = header.source == 1 ? ClipboardSource::text : header.source == 2 ? ClipboardSource::markdown : ClipboardSource::other;
    mark.library = header.library;
    if (header.count && header.count <= (size - sizeof(header)) / sizeof(std::int64_t)) {
        mark.links.resize(header.count);
        std::memcpy(mark.links.data(), bytes + sizeof(header), header.count * sizeof(std::int64_t));
    }
    GlobalUnlock(data);
    return mark;
}

bool writeClipboard(HWND owner, std::wstring_view value, const ClipboardMark& mark) {
    if (!OpenClipboard(owner)) return false;
    struct CloseClipboardOnExit { ~CloseClipboardOnExit() { CloseClipboard(); } } close;
    const auto text = windowsLines(value);
    const auto bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!data) return false;
    if (auto* buffer = GlobalLock(data)) {
        std::memcpy(buffer, text.c_str(), bytes);
        GlobalUnlock(data);
        if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data)) {
            // Only a hint: the copy stands without it.
            const auto ids = mark.links.size() * sizeof(std::int64_t);
            if (HGLOBAL hint = GlobalAlloc(GMEM_MOVEABLE, sizeof(MarkHeader) + ids)) {
                auto* origin = static_cast<char*>(GlobalLock(hint));
                if (origin) {
                    const MarkHeader header{static_cast<unsigned>(mark.source), static_cast<unsigned>(mark.links.size()), mark.library};
                    std::memcpy(origin, &header, sizeof(header));
                    if (ids) std::memcpy(origin + sizeof(header), mark.links.data(), ids);
                    GlobalUnlock(hint);
                }
                if (!origin || !sourceFormat() || !SetClipboardData(sourceFormat(), hint)) GlobalFree(hint);
            }
            return true;
        }
    }
    GlobalFree(data);
    return false;
}

bool meaningful(std::wstring_view text) {
    return std::ranges::any_of(text, [](wchar_t value) { return !space(value); });
}

std::string deriveTitle(std::wstring_view text) {
    const auto first = std::ranges::find_if(text, [](wchar_t value) { return !space(value); });
    if (first == text.end()) return "Untitled";
    text.remove_prefix(static_cast<std::size_t>(first - text.begin()));
    text = text.substr(0, text.find(L'\n'));
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    if (text.size() <= 80) return toUtf8(text);

    static const Graphemes graphemes;
    int error{};
    if (graphemes.open && graphemes.next && graphemes.close) {
        const std::unique_ptr<BreakIterator, Graphemes::Close> iterator(
            graphemes.open(0, "root", text.data(), static_cast<int>(text.size()), &error), graphemes.close);
        if (iterator && error <= 0) {
            int boundary{};
            for (int cluster = 0; cluster < 79 && boundary != -1; ++cluster) boundary = graphemes.next(iterator.get());
            const int eightieth = boundary == -1 ? -1 : graphemes.next(iterator.get());
            if (eightieth > 0 && static_cast<std::size_t>(eightieth) < text.size()) {
                return toUtf8(text.substr(0, static_cast<std::size_t>(boundary))) + "\xe2\x80\xa6";
            }
            return toUtf8(text);
        }
    }
    std::size_t boundary = 79;
    if (IS_LOW_SURROGATE(text[boundary])) --boundary;
    return toUtf8(text.substr(0, boundary)) + "\xe2\x80\xa6";
}

bool fitsNote(std::wstring_view text) {
    return text.size() <= editorLimit &&
           std::ranges::count(text, L'\n') < 50'000 &&
           toUtf8(text).size() <= editorLimit;
}

std::string newToken() {
    GUID token{};
    wchar_t value[40]{};
    if (FAILED(CoCreateGuid(&token)) || !StringFromGUID2(token, value, 40)) {
        throw std::runtime_error("Could not generate a note identifier");
    }
    return toUtf8(value);
}

bool saveCopy(HWND owner, std::wstring_view text) {
    std::array<wchar_t, 32768> buffer{};
    constexpr wchar_t defaultName[] = L"Paperly note.txt";
    std::ranges::copy(defaultName, buffer.begin());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"Text files (*.txt)\0*.txt\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.lpstrDefExt = L"txt";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (!GetSaveFileNameW(&dialog)) {
        if (CommDlgExtendedError()) throw std::runtime_error("Could not open the Save Copy dialog");
        return false;
    }
    const std::filesystem::path destination(buffer.data());
    const auto filename = L".paperly-" + fromUtf8(newToken()) + L".tmp";
    const auto temporary = destination.parent_path() / filename;
    const auto bytes = toUtf8(windowsLines(text));
    bool ready{};
    {
        Handle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file) throw std::runtime_error("Could not write to the chosen folder");
        DWORD written{};
        ready = WriteFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
                written == bytes.size() && FlushFileBuffers(file.get());
    }
    if (!ready || !MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temporary.c_str());
        throw std::runtime_error("Could not publish the recovery copy");
    }
    return true;
}

std::filesystem::path chooseBackupFolder(HWND owner, const std::filesystem::path& current) {
    struct Release { void operator()(IUnknown* p) const { p->Release(); } };
    const auto check = [](HRESULT result) { if (FAILED(result)) throw std::runtime_error("Could not open the folder dialog"); };
    IFileOpenDialog* raw{};
    check(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&raw)));
    const std::unique_ptr<IFileOpenDialog, Release> dialog(raw);
    check(dialog->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR));
    dialog->SetTitle(L"Choose a folder for daily backups");
    IShellItem* start{};
    if (SUCCEEDED(SHCreateItemFromParsingName(current.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
        dialog->SetFolder(start);
        start->Release();
    }
    const auto shown = dialog->Show(owner);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    check(shown);
    IShellItem* item{};
    check(dialog->GetResult(&item));
    const std::unique_ptr<IShellItem, Release> chosen(item);
    PWSTR path{};
    check(chosen->GetDisplayName(SIGDN_FILESYSPATH, &path));
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(path, CoTaskMemFree);
    return path;
}

std::filesystem::path chooseBackupFile(HWND owner, bool restore, const std::filesystem::path& folder) {
    std::array<wchar_t, 32768> buffer{};
    if (!restore) std::ranges::copy(L"Paperly backup.sqlite3", buffer.begin());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrTitle = restore ? L"Restore Paperly Backup" : L"Back Up Paperly";
    dialog.lpstrFilter = L"SQLite libraries (*.sqlite3;*.v1-backup;*.v2-backup;*.v3-backup;*.v4-backup;*.v5-backup)\0*.sqlite3;*.v1-backup;*.v2-backup;*.v3-backup;*.v4-backup;*.v5-backup\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.lpstrDefExt = L"sqlite3";
    if (!folder.empty()) dialog.lpstrInitialDir = folder.c_str();
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER |
                   (restore ? OFN_FILEMUSTEXIST : OFN_OVERWRITEPROMPT);
    const bool chosen = restore ? GetOpenFileNameW(&dialog) != 0 : GetSaveFileNameW(&dialog) != 0;
    if (!chosen && CommDlgExtendedError()) throw std::runtime_error("Could not open the backup file dialog");
    return chosen ? std::filesystem::path(buffer.data()) : std::filesystem::path{};
}

std::wstring environment(const wchar_t* name) {
    const auto size = GetEnvironmentVariableW(name, nullptr, 0);
    if (!size) return {};
    std::wstring result(size, L'\0');
    result.resize(GetEnvironmentVariableW(name, result.data(), size));
    return result;
}

std::filesystem::path libraryDirectory(const std::filesystem::path& local) {
    // Keep the original WAL, active-library marker, backups and preferences together.
    // A test-profiles directory alone does not count as a real library.
    const std::filesystem::path roots[] = {local / "Paperly", local / "Pagewren", local / "Marginleaf"};
    for (const auto& root : roots) {
        if (std::filesystem::exists(root / "active-library") ||
            std::filesystem::exists(root / "notes.sqlite3")) return root;
    }
    for (const auto& root : roots) {
        if (std::filesystem::exists(root / "writing.ini")) return root;
    }
    return roots[0];
}

std::filesystem::path dataDirectory(const std::wstring& profile) {
    PWSTR raw{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &raw))) {
        throw std::runtime_error("Could not locate LocalAppData");
    }
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);
    const std::filesystem::path local(raw);
    if (!profile.empty()) return local / "Paperly" / "test-profiles" / profile.substr(1);
    return libraryDirectory(local);
}
}
