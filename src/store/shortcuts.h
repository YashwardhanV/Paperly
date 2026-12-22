#pragma once
// Format as you type (U3) and code language labels. Pure functions over the editor model,
// so they are tested without a window. The caller decides when they may run: never
// inside code, while an input method composes, or with the setting off.

#include "editor_document.h"

#include <optional>
#include <string>
#include <string_view>

namespace paperly {
// After a character was typed just before caret: "# ", "## ", "### ", "- ", "* " and "> "
// at the start of a paragraph, and a closing **bold**, _italic_ or ==highlight==.
std::optional<Shortcut> typedShortcut(const EditorDocument& doc, int caret);
// Enter at the end of a paragraph that holds only ``` and an optional language name.
std::optional<Shortcut> fenceShortcut(const EditorDocument& doc, int caret);
// The language a code block is probably written in, for its label: "Python", "C++" and so
// on, or empty when there is no clear sign. first and last are paragraph indexes.
std::u16string codeLanguage(const EditorDocument& doc, std::size_t first, std::size_t last);
// The same guess as the word after an opening ```, or empty.
std::u16string codeFence(const EditorDocument& doc, std::size_t first, std::size_t last);
// True when text shows strong signs of a programming language.
bool looksLikeCode(std::u16string_view text);
}
