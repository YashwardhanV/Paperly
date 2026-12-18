#include "surface.h"
#include "text.h"

#include <richedit.h>
#include <oleacc.h>
#include <gdiplus.h>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace paperly;

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

CHARFORMAT2W at(HWND editor, int offset) {
    SendMessageW(editor, EM_SETSEL, offset, offset + 1);
    CHARFORMAT2W format{};
    format.cbSize = sizeof(format);
    SendMessageW(editor, EM_GETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&format));
    return format;
}

void checkLibraryPaths() {
    const auto root = std::filesystem::temp_directory_path() / fromUtf8(newToken());
    const auto old = root / "Marginleaf";
    const auto prior = root / "Pagewren";
    const auto current = root / "Paperly";
    std::filesystem::create_directories(prior);
    std::filesystem::create_directories(current);
    std::filesystem::create_directories(old / "test-profiles");
    require(libraryDirectory(root) == current, "Legacy test directory hijacked a new profile");
    std::ofstream(prior / "writing.ini") << "prior";
    require(libraryDirectory(root) == prior, "Pagewren preferences lost");
    std::ofstream(current / "writing.ini") << "current";
    require(libraryDirectory(root) == current, "Current preferences lost");
    std::ofstream(old / "active-library") << "restore-187.sqlite3";
    require(libraryDirectory(root) == old, "Prior restore marker lost");
    std::filesystem::remove(old / "active-library");
    std::ofstream(old / "notes.sqlite3") << "legacy";
    require(libraryDirectory(root) == old, "Prior library lost");
    std::ofstream(prior / "active-library") << "restore-2.sqlite3";
    require(libraryDirectory(root) == prior, "Pagewren restore marker lost");
    std::filesystem::remove(prior / "active-library");
    std::ofstream(prior / "notes.sqlite3") << "prior";
    require(libraryDirectory(root) == prior, "Pagewren library lost");
    std::ofstream(current / "notes.sqlite3") << "current";
    require(libraryDirectory(root) == current, "New library did not take precedence");
    std::filesystem::remove(current / "notes.sqlite3");
    std::filesystem::remove(current / "writing.ini");
    std::filesystem::remove(current);
    std::filesystem::remove(prior / "notes.sqlite3");
    std::filesystem::remove(prior / "writing.ini");
    std::filesystem::remove(prior);
    std::filesystem::remove(old / "notes.sqlite3");
    std::filesystem::remove(old / "test-profiles");
    std::filesystem::remove(old);
    std::filesystem::remove(root);
}

void checkName(HWND editor) {
    nameControl(editor, L"Note text");
    IAccessible* accessible{};
    require(SUCCEEDED(AccessibleObjectFromWindow(editor, OBJID_CLIENT, IID_IAccessible,
                      reinterpret_cast<void**>(&accessible))), "No accessible editor object");
    VARIANT child{};
    child.vt = VT_I4;
    child.lVal = CHILDID_SELF;
    BSTR label{};
    const auto hr = accessible->get_accName(child, &label);
    const bool named = SUCCEEDED(hr) && label && wcscmp(label, L"Note text") == 0;
    SysFreeString(label);
    accessible->Release();
    require(named, "Screen reader name missing");
}

void proofs(HWND editor, const std::filesystem::path& directory) {
    if (directory.empty()) return;
    std::filesystem::create_directories(directory);
    Gdiplus::GdiplusStartupInput options;
    ULONG_PTR token{};
    require(Gdiplus::GdiplusStartup(&token, &options, nullptr) == Gdiplus::Ok, "GDI+ not available");
    constexpr CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
    EditorDocument doc;
    doc.reset(u"Morning notes\nआज की डायरी • Café e\u0301 📝 שלום\nThe rain eased by noon. We walked along the path under the trees and saw a pair of wrens.\n\tprint('नमस्ते')\nEnd of the walk.");
    doc.format({0,0}, {Role::title}, true, false);
    doc.format({doc.start(3), doc.start(3)}, {Role::code}, true, false);
    const auto value = editorLines({doc.text().begin(), doc.text().end()});
    const auto screen = GetDC(nullptr);
    const auto dc = CreateCompatibleDC(screen);
    for (int mode : {0,1,2}) {
        Surface surface;
        Appearance style;
        style.face = Face::handwriting;
        surface.resolve(style, mode == 1, mode == 2);
        SendMessageW(editor, EM_SETBKGNDCOLOR, 0, surface.paper);
        surface.prepare(editor);
        SetWindowTextW(editor, value.c_str());
        surface.project(editor, doc, 0, doc.styles().size()-1, false);
        for (int zoom : {100,125,150,200}) {
            const int width = MulDiv(540, zoom, 100), height = MulDiv(360, zoom, 100);
            MoveWindow(editor, 0, 0, width, height, FALSE);
            surface.zoom = zoom;
            SendMessageW(editor, EM_SETZOOM, zoom, 100);
            SendMessageW(editor, EM_SETSEL, doc.start(2) + 4, doc.start(2) + 14);
            SendMessageW(editor, EM_HIDESELECTION, FALSE, TRUE);
            restoreAnchor(editor, 0);
            const auto bitmap = CreateCompatibleBitmap(screen, width, height);
            const auto old = SelectObject(dc, bitmap);
            SendMessageW(editor, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT | PRF_ERASEBKGND);
            surface.draw(editor, doc, dc);
            SelectObject(dc, old);
            {
                Gdiplus::Bitmap page(bitmap, nullptr);
                const auto file = directory / (std::string(mode == 0 ? "light" : mode == 1 ? "dark" : "system") +
                                               "-" + std::to_string(zoom) + ".png");
                require(page.Save(file.c_str(), &png, nullptr) == Gdiplus::Ok, "Cannot save proof");
            }
            DeleteObject(bitmap);
        }
    }
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    Gdiplus::GdiplusShutdown(token);
}

void verify(HWND editor) {
    Surface surface;
    Appearance personal{Face::personal, Ink::green, true, false, "AbsentTestFamily00000"};
    surface.resolve(personal, true, false);
    require(surface.substituted && surface.body == L"Segoe UI" && surface.appearance == personal,
            "Missing font did not retain the original preference");
    EditorDocument doc;
    doc.reset(u"समय\nThe first line wraps across the writing surface. Mixed हिंदी words and accents é. More words to wrap.\n\tprint(42)\nEnd");
    const auto value = editorLines({doc.text().begin(), doc.text().end()});
    surface.prepare(editor);
    SetWindowTextW(editor, value.c_str());
    surface.project(editor, doc, 0, 3, true);
    require(at(editor, 6).crTextColor == surface.ink && at(editor, 6).yHeight == 255, "Initial run ignored body settings");
    PARAFORMAT2 initial{};
    initial.cbSize = sizeof(initial);
    SendMessageW(editor, EM_GETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&initial));
    require(initial.bLineSpacingRule == 3 && initial.dyLineSpacing == 390, "Default paragraph spacing was lost on load");
    doc.format({0,0}, {Role::title, Alignment::center}, true, true);
    const int code = doc.start(2);
    doc.format({code, code}, {Role::code}, true, false);
    doc.toggle({5,8}, SpanKind::strong);
    const auto dc = CreateCompatibleDC(nullptr);
    const auto device = GetDC(nullptr);
    const auto bitmap = CreateCompatibleBitmap(device, 460, 1000);
    ReleaseDC(nullptr, device);
    const auto old = SelectObject(dc, bitmap);
    for (const bool dark : {false, true}) {
        surface.resolve({}, dark, false);
        surface.project(editor, doc, 0, 3, false);
        require(at(editor, 0).yHeight == 450, "Heading size missing");
        PARAFORMAT2 paragraph{};
        paragraph.cbSize = sizeof(paragraph);
        SendMessageW(editor, EM_GETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&paragraph));
        require(paragraph.wAlignment == PFA_CENTER, "Heading alignment missing");
        require((at(editor, 6).dwEffects & CFE_BOLD) && !(at(editor, 9).dwEffects & CFE_BOLD), "Bold range was lost");
        const auto mono = at(editor, code + 1);
        require(wcscmp(mono.szFaceName, L"Consolas") == 0 && mono.crBackColor != surface.paper,
                "Code has no monospace face or neutral background");
        require(readEditor(editor) == std::wstring(doc.text().begin(), doc.text().end()), "Formatting changed real text");
        SendMessageW(editor, EM_SETSEL, 0, 0);
        for (const int zoom : {100, 125, 150, 200}) {
            surface.zoom = zoom;
            SendMessageW(editor, EM_SETZOOM, zoom, 100);
            restoreAnchor(editor, 0);
            PatBlt(dc, 0, 0, 460, 1000, BLACKNESS);
            surface.draw(editor, doc, dc);
            const int lines = static_cast<int>(SendMessageW(editor, EM_GETLINECOUNT, 0, 0));
            require(lines > 4, "Expected wrapped text");
            for (int line = 0; line < lines - 1; ++line) {
                const auto offset = SendMessageW(editor, EM_LINEINDEX, line, 0);
                const auto next = SendMessageW(editor, EM_LINEINDEX, line + 1, 0);
                POINTL begin{}, end{};
                SendMessageW(editor, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&begin), offset);
                SendMessageW(editor, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&end), next);
                if (end.y > 1000) break;
                int count = 0;
                for (int y = begin.y; y < end.y; ++y) {
                    if (GetPixel(dc, 2, y) == surface.rule) {
                        require(GetPixel(dc, 400, y) == surface.rule, "Rule did not span the page");
                        ++count;
                    }
                }
                require(count == (doc.blockAt(static_cast<int>(offset)) == 2 ? 0 : 1), "Wrong rule count on visual line");
            }
        }
    }
    surface.resolve({}, false, true);
    PatBlt(dc, 0, 0, 460, 1000, BLACKNESS);
    surface.draw(editor, doc, dc);
    for (int y = 0; y < 1000; ++y) require(GetPixel(dc, 2, y) != surface.rule, "High contrast painted custom ink");
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}
}

int main() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const auto module = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto parent = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 460, 1000, nullptr, nullptr, nullptr, nullptr);
    const auto editor = CreateWindowW(MSFTEDIT_CLASS, L"", WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL,
                                      0, 0, 460, 1000, parent, nullptr, nullptr, nullptr);
    int result = 0;
    try {
        require(editor != nullptr, "Could not create Rich Edit");
        checkLibraryPaths();
        verify(editor);
        proofs(editor, environment(L"PAPERLY_PROOF_DIRECTORY"));
        checkName(editor);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    DestroyWindow(parent);
    FreeLibrary(module);
    CoUninitialize();
    return result;
}
