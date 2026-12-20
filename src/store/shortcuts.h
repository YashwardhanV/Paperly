#pragma once
// Format as you type (U3) and Copy as Markdown. Pure functions over the editor model,
// so they are tested without a window. The caller decides when they may run: never
// inside code, while an input method composes, or with the setting off.

#include "editor_document.h"

#include <optional>
#include <string>

namespace paperly {
// After a character was typed just before caret: "# ", "## ", "### ", "- ", "* " and "> "
// at the start of a paragraph, and a closing **bold**, _italic_ or ==highlight==.
std::optional<Shortcut> typedShortcut(const EditorDocument& doc, int caret);
// Enter at the end of a paragraph that holds only ``` and an optional language name.
std::optional<Shortcut> fenceShortcut(const EditorDocument& doc, int caret);
// The language a code block is probably written in, for its label: "Python", "C++" and so
// on, or empty when there is no clear sign. first and last are paragraph indexes.
std::u16string codeLanguage(const EditorDocument& doc, std::size_t first, std::size_t last);
// The selected paragraphs as Markdown with LF line ends: headings, lists, quotes, fenced
// code, **bold**, _italic_ and ==highlight==. One line per paragraph, so pasting it back
// gives the same paragraphs.
std::u16string markdown(const EditorDocument& doc, TextRange range);
}
