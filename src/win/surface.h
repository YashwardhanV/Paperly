#pragma once

#include "editor_document.h"
#include "theme.h"
#include "uia.h"

#include <windows.h>

namespace paperly {
struct Surface {
    Appearance appearance;
    std::wstring body = L"Segoe UI";
    bool dark{}, contrast{}, substituted{};
    int zoom{100};
    COLORREF ink{}, paper{}, rule{}, code{}, highlight{};

    void resolve(const Appearance& value, const Theme& theme);
    // Classic colours for a light, dark or high-contrast page.
    void resolve(const Appearance& value, bool night, bool highContrast);
    void prepare(HWND editor) const;
    void project(HWND editor, const EditorDocument& document, std::size_t first, std::size_t last, bool fresh) const;
    void draw(HWND editor, const EditorDocument& document, HDC target = nullptr) const;
};

int topAnchor(HWND editor);
void restoreAnchor(HWND editor, int anchor);
bool pickFont(HWND owner, std::wstring& family);
// Installed font families for the writing font, sorted, without vertical (@) faces. U4's
// Custom font popover calls it only when it opens.
std::vector<std::wstring> writingFaces();
bool editSource(HWND owner, std::wstring& value);
}
