#include "autobackup.h"
#include "sqlite.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwchar>

namespace paperly {
namespace {
namespace fs = std::filesystem;
constexpr wchar_t prefix[] = L"Paperly backup ";

std::wstring suffix(const std::wstring& pc) {
    std::wstring name;
    for (const auto c : pc) name += (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L'_' ? c : L'-';
    return L" (" + (name.empty() ? L"PC" : name) + L").sqlite3";
}

std::string utf8(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

std::time_t written(const fs::path& path) {
    std::error_code error;
    const auto time = fs::last_write_time(path, error);
    if (error) return 0;
    const auto age = fs::file_time_type::clock::now() - time;
    return std::time(nullptr) - static_cast<std::time_t>(std::chrono::duration_cast<std::chrono::seconds>(age).count());
}

// What a copy leaves behind when the PC loses power: "<name>.<digits>.pending", and its journal.
bool leftover(const std::wstring& name, const std::wstring& pc) {
    const auto end = suffix(pc);
    const auto at = name.find(end + L".");
    if (at == std::wstring::npos || !backupDay(name.substr(0, at + end.size()), pc)) return false;
    auto rest = name.substr(at + end.size() + 1);
    if (rest.ends_with(L"-journal")) rest.resize(rest.size() - 8);
    if (!rest.ends_with(L".pending")) return false;
    rest.resize(rest.size() - 8);
    return !rest.empty() && std::ranges::all_of(rest, [](wchar_t c) { return c >= L'0' && c <= L'9'; });
}
}

int dayNumber(int year, int month, int day) {
    using namespace std::chrono;
    return static_cast<int>(sys_days(std::chrono::year(year) / month / day).time_since_epoch().count());
}

std::wstring backupName(int day, const std::wstring& pc) {
    const std::chrono::year_month_day date{std::chrono::sys_days{std::chrono::days{day}}};
    wchar_t text[16]{};
    std::swprintf(text, 16, L"%04d-%02u-%02u", static_cast<int>(date.year()), static_cast<unsigned>(date.month()),
                  static_cast<unsigned>(date.day()));
    return prefix + std::wstring(text) + suffix(pc);
}

std::optional<int> backupDay(const std::wstring& name, const std::wstring& pc) {
    constexpr std::size_t start = std::size(prefix) - 1;
    if (name.size() < start + 10 || !name.starts_with(prefix)) return std::nullopt;
    int year{}, month{}, day{};
    if (std::swscanf(name.c_str() + start, L"%4d-%2d-%2d", &year, &month, &day) != 3 || month < 1 || day < 1) return std::nullopt;
    const std::chrono::year_month_day date{std::chrono::year(year), std::chrono::month(static_cast<unsigned>(month)),
                                           std::chrono::day(static_cast<unsigned>(day))};
    if (!date.ok()) return std::nullopt;
    const auto number = dayNumber(year, month, day);
    // Only a name this PC would write itself.
    return backupName(number, pc) == name ? std::optional(number) : std::nullopt;
}

std::vector<int> expiredBackups(std::vector<int> days, int today) {
    std::erase_if(days, [&](int day) { return day > today; });
    std::ranges::sort(days, std::greater{});
    days.erase(std::unique(days.begin(), days.end()), days.end());
    std::vector<int> expired;
    int weeks{};
    for (std::size_t i = dailyBackups; i < days.size(); ++i) {
        const auto week = [&](std::size_t at) { return (days[at] + 3) / 7; };  // From Monday; day 0 was a Thursday.
        if (weeks < weeklyBackups && week(i) != week(i - 1)) ++weeks;
        else expired.push_back(days[i]);
    }
    return expired;
}

BackupOutcome autoBackup(const fs::path& directory, const fs::path& folder, bool create, const std::wstring& pc, int today,
                         const Pace& pace) {
    bool stopped{};
    const Pace step = [&] {
        if (!stopped && !pace()) stopped = true;
        return !stopped;
    };
    try {
        std::error_code error;
        if (create) fs::create_directories(folder, error);
        if (!fs::is_directory(folder, error)) return {BackupState::missing};
        const auto target = folder / backupName(today, pc);
        if (fs::is_regular_file(target, error)) return {BackupState::current, {}, written(target)};
        if (!step()) return {BackupState::stopped};
        if (!copyLibrary(utf8(directory), utf8(target), step)) return {BackupState::empty};
        // Only now, with today's copy checked and in place, do older ones go.
        std::vector<int> days;
        std::vector<fs::path> old;
        for (fs::directory_iterator file(folder, error), end; !error && file != end; file.increment(error)) {
            const auto name = file->path().filename().wstring();
            if (const auto day = backupDay(name, pc)) days.push_back(*day);
            else if (leftover(name, pc)) old.push_back(file->path());
        }
        if (!error) for (const auto day : expiredBackups(days, today)) old.push_back(folder / backupName(day, pc));
        for (const auto& path : old) fs::remove(path, error);
        return {BackupState::saved, {}, std::time(nullptr)};
    } catch (const StoreError& failure) {
        return {stopped ? BackupState::stopped : BackupState::failed, failure.problem};
    } catch (...) {
        return {stopped ? BackupState::stopped : BackupState::failed};
    }
}
}
