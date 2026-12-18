#pragma once

#include "note.h"

struct sqlite3;

namespace paperly {
std::string encodeAppearance(const std::optional<Appearance>& value);
std::optional<Appearance> decodeAppearance(const std::string& token);
void validateSource(const std::string& source);
void loadDocument(sqlite3* db, Note& note);
// Validate a staged library, including notes that can be recovered from Trash.
void verifyDocuments(sqlite3* db);
// A view-only update must never consume a content revision or batch receipt.
void saveView(sqlite3* db, const Note& view);
// The caller owns the transaction that writes note metadata and the document together.
void saveDocument(sqlite3* db, Note& note);
}
