#pragma once

#include <functional>
#include <string>

struct sqlite3;

namespace paperly {
// Runs between the small steps of a copy. It may wait, and returns false to stop.
using Pace = std::function<bool()>;
// Call while holding the live writer lock so no writes can follow the backup snapshot.
void publishMigrationBackup(sqlite3* live, int version);
std::string activeLibraryFile(const std::string& directory);
void backupLibraryFile(sqlite3* live, const std::string& destination);
// The same checked copy, made step by step from a connection of its own: one moment of the library,
// and no writer waits for it. False when there are no notes. Stopping throws and leaves no file.
bool copyLibrary(const std::string& directory, const std::string& destination, const Pace& pace);
void restoreLibraryFile(const std::string& directory, const std::string& source);
}
