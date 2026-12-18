#pragma once

#include "editor_document.h"

#include <windows.h>

namespace paperly {
struct Surface {
    Appearance appearance;
    std::wstring body = L"Segoe UI";
    bool dark{}, contrast{}, substituted{};
    int zoom{100};
    COLORREF ink{}, paper{}, rule{};

    void resolve(const Appearance& value, bool night, bool highContrast);
    void prepare(HWND editor) const;
    void project(HWND editor, const EditorDocument& document, std::size_t first, std::size_t last, bool fresh) const;
    void draw(HWND editor, const EditorDocument& document, HDC target = nullptr) const;
};

int topAnchor(HWND editor);
void restoreAnchor(HWND editor, int anchor);
bool pickFont(HWND owner, std::wstring& family);
bool editSource(HWND owner, std::wstring& value);
void nameControl(HWND control, const wchar_t* name);
}
