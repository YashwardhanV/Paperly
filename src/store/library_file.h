#pragma once

#include <string>

struct sqlite3;

namespace paperly {
// Call while holding the live writer lock so no writes can follow the backup snapshot.
void publishMigrationBackup(sqlite3* live, int version);
std::string activeLibraryFile(const std::string& directory);
void backupLibraryFile(sqlite3* live, const std::string& destination);
void restoreLibraryFile(const std::string& directory, const std::string& source);
}
