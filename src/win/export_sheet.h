#pragma once
// U4: the Export sheet for chrome=new (canvas board 5). One sheet replaces export
// dialogs 400 and 420: what to export, the chapters in order, the format as three
// cards, the options that format has, and a live preview that the existing helpers
// render again 300 ms after the last change. Editing waits while the sheet is open;
// the copy it exports was pinned on the save barrier when it opened. The Save As
// picker stays the real Windows dialog (§14).

#include "export.h"
#include "sheet.h"

#include <optional>

namespace paperly::publishing {
// Control ids, for tests. Ids shared with the classic dialogs keep their meaning there.
constexpr int exportScopeBase = 430;     // This note, Selected notes, Whole notebook
constexpr int exportFormatBase = 440;    // PDF, EPUB, Text
constexpr int exportPaperBase = 450;     // A4 and Letter for PDF; Windows and Portable line endings for text
constexpr int exportQuestionBase = 453;  // Omit, After each paragraph, At chapter end
constexpr int exportChapters = 403, exportTitle = 406, exportAuthor = 407, exportDark = 410, exportRuled = 411,
              exportHand = 412, exportRemember = 413, exportDetached = 416, exportStatus = 421, exportCanvas = 422,
              exportText = 423, exportPrevious = 424, exportNext = 425, exportNarrow = 426, exportLarge = 427;
// run() returns this when a file was written.
constexpr int exportSaved = 100;

// The file written, or nothing when cancelled. Must be called after the save barrier, as
// the classic dialog is.
std::optional<fs::path> exportSheet(const SheetEnv& env, const fs::path& profile, const Note& note);
}
