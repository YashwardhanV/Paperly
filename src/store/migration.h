#pragma once

#include <functional>

struct sqlite3;

namespace paperly {
constexpr int libraryVersion = 6;
// The destination must be an empty staging database. Keep a verified v1 copy for recovery.
void backupPhaseOne(sqlite3* source, sqlite3* destination);
// pace, when given, runs between small steps of the copy and of its checks; false stops with an error.
void backupDatabase(sqlite3* source, sqlite3* destination, int version, const std::function<bool()>& pace = {});
// Upgrade a staging copy in a transaction.
void migratePhaseOne(sqlite3* staging);
void prepareRestoredLibrary(sqlite3* staging, int version);
// Configure the live library and publish a backup before upgrading an existing library.
void initializeLibrary(sqlite3* db);
}
