#pragma once
// Markdown in both directions: Copy as Markdown (U3) and smart paste (U6). Pure functions
// over the editor model, so they are tested without a window.

#include "editor_document.h"

#include <functional>
#include <string>
#include <string_view>

namespace paperly {
// Links to notes (U6) are written as [[Title]], or [[Title|text]] when the page shows other text.
struct MarkdownLinks {
    // The title a link's note has now. Empty, or no function: the link's own text is used.
    std::function<std::u16string(const std::string& target)> title;
    // Filled with the target of every link written, in order, so that a paste can restore them.
    std::vector<std::string> targets;
};
// Called for every [[Title]] read, in order. Returns the link's target, or nothing to keep the text.
using LinkResolver = std::function<std::string(std::u16string_view title)>;

// The selected paragraphs as Markdown with LF line ends: headings, lists, quotes, fenced
// code, **bold**, _italic_ and ==highlight==. One line per paragraph. Characters that would
// read as formatting are escaped, and marks that Markdown cannot delimit, such as half a word
// in italics, use <em>, <strong> and <mark>. fromMarkdown(..., true) gives back the same
// paragraphs, roles, list depth and marks. Alignment, and marks inside code, are left out.
std::u16string markdown(const EditorDocument& doc, TextRange range, MarkdownLinks* links = nullptr);

// Where a note comes from, for markdownForAi. Empty fields are left out.
struct NoteOrigin {
    std::u16string title;     // The title shown for the note, its own or taken from the first line.
    bool ownTitle{};          // The title was typed, so it need not be in the text.
    std::u16string notebook, source;
};

// Copy for AI: markdown() with one line above it that names the notebook and the source. A whole
// note starts with its title as a level 1 heading, taken out of the text when the first line is
// the title. Part of a note names the note in the added line instead. Empty when range is blank.
std::u16string markdownForAi(const EditorDocument& doc, TextRange range, const NoteOrigin& origin, MarkdownLinks* links = nullptr);

// True when text from elsewhere is worth formatting: a closed code fence, or two or more
// lines that start a heading, a list item, a quote or a numbered item.
bool markdownStructure(std::u16string_view text);

// One paragraph per line, blank lines included. Markdown without a counterpart here
// (tables, links, `inline code`, 1. numbers) keeps its characters. own is for text that
// markdown() wrote: list depth is then two spaces a level, instead of being worked out from
// the neighbouring items.
Formatted fromMarkdown(std::u16string_view text, bool own = false, const LinkResolver& resolve = {});
}
