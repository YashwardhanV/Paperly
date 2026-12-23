#pragma once
// U6 Automatic backups: one checked copy of the library a day, and which older ones to keep.

#include "library_file.h"
#include "store_error.h"

#include <ctime>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace paperly {
constexpr int dailyBackups = 7, weeklyBackups = 4;

// Days since 1970-01-01, for a local date.
int dayNumber(int year, int month, int day);

// "Paperly backup 2026-12-23 (MY-PC).sqlite3". The PC is part of the name, so that two PCs can
// share one folder without replacing or removing each other's copies.
std::wstring backupName(int day, const std::wstring& pc);
// The day in a name made for this PC. Nothing for any other file.
std::optional<int> backupDay(const std::wstring& name, const std::wstring& pc);

// The days whose copies can go: neither one of the newest 7, nor the last copy of one of the 4
// weeks before those. Days after today come from a wrong clock and are left alone.
std::vector<int> expiredBackups(std::vector<int> days, int today);

enum class BackupState { saved, current, empty, missing, stopped, failed };
struct BackupOutcome {
    BackupState state{BackupState::failed};
    StoreProblem problem{StoreProblem::other};  // When it failed.
    std::time_t when{};                         // When today's copy was made: saved and current.
};

// Copies the library in directory into folder unless today's copy is there, and then removes the
// expired ones. The default folder is created; one that was chosen and is gone is missing. A
// library without notes is not copied, so that starting over never pushes good copies out.
// pace runs between small steps: it waits while the PC is needed, and returns false to stop.
BackupOutcome autoBackup(const std::filesystem::path& directory, const std::filesystem::path& folder, bool create,
                         const std::wstring& pc, int today, const Pace& pace);
}
