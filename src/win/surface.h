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
    COLORREF secondary{}, accent{}, onAccent{};     // Done tasks, the box of a done task, and links.
    // Links whose note is in Trash or gone, as span values: struck through (U6).
    std::vector<std::string> lost{};

    void resolve(const Appearance& value, const Theme& theme);
    // Classic colours for a light, dark or high-contrast page.
    void resolve(const Appearance& value, bool night, bool highContrast);
    void prepare(HWND editor) const;
    void project(HWND editor, const EditorDocument& document, std::size_t first, std::size_t last, bool fresh) const;
    void draw(HWND editor, const EditorDocument& document, HDC target = nullptr) const;
    // The box beside a task's first line in client pixels, or nothing.
    std::optional<RECT> taskBox(HWND editor, const EditorDocument& document, std::size_t block) const;
    // The task whose box is at a client point.
    std::optional<std::size_t> taskAt(HWND editor, const EditorDocument& document, POINT point) const;

private:
    void drawRules(HWND editor, const EditorDocument& document, HDC dc, RECT area) const;
    void drawTasks(HWND editor, const EditorDocument& document, HDC dc, RECT area) const;
};

int topAnchor(HWND editor);
void restoreAnchor(HWND editor, int anchor);
bool pickFont(HWND owner, std::wstring& family);
// Installed font families for the writing font, sorted, without vertical (@) faces. U4's
// Custom font popover calls it only when it opens.
std::vector<std::wstring> writingFaces();
bool editSource(HWND owner, std::wstring& value);
}
