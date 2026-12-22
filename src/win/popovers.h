#pragma once
// U4 popovers that replace IDD_MOVE, IDD_PERSONAL and IDD_SOURCE in chrome=new:
// Move to… with a filter box and each notebook's style, Custom font… with a live
// preview, and Note info with the source field and the note's dates and counts.
// Each runs as a Sheet and returns once it closes.

#include "library.h"
#include "sheet.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace paperly {
// Control ids inside the popovers, for tests.
constexpr int moveFilterId = 351, moveListId = 352, fontFilterId = 311, fontListId = 312, infoSourceId = 321,
              linkFilterId = 361, linkListId = 362;

// The notebook a note moves to, or 0 when cancelled. books lists every notebook; the current
// one is left out. keepsLook: the note has its own appearance, which moving keeps.
NoteId moveSheet(const SheetEnv& env, const std::vector<Notebook>& books, NoteId current, bool keepsLook,
                 std::optional<RECT> anchor);

// The note to link to, or nothing when cancelled. search returns the notes for the typed words, the
// latest ones for none. seed fills the filter when it finds something.
std::optional<Hit> linkSheet(const SheetEnv& env, const std::function<std::vector<Hit>(const std::wstring&)>& search,
                             const std::wstring& seed, std::optional<RECT> anchor);

// A writing font family, or nothing when cancelled. Fonts are listed only when it opens.
std::optional<std::wstring> fontSheet(const SheetEnv& env, const std::wstring& current, std::optional<RECT> anchor);

struct NoteInfo {
    std::wstring title, notebook, source;
    NoteFacts facts;
    int words{}, characters{}, paragraphs{};
    bool saved{};  // false for a note that was never saved
};
// The new source text, or nothing when cancelled or unchanged.
std::optional<std::wstring> infoSheet(const SheetEnv& env, const NoteInfo& info, std::optional<RECT> anchor);

// "Segoe Print · blue ink · ruled · cursive titles", for a notebook's defaults.
std::wstring describeLook(const Appearance& look);
// Words in text: runs of letters or digits, as Paperly counts them for Note info.
int countWords(std::u16string_view text);
}
