// U6 Automatic backups: names, what is kept, a copy taken while notes are saved, stopping and restoring.
#include "autobackup.h"
#include "sqlite.h"
#include "store.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>

using namespace paperly;
namespace fs = std::filesystem;

namespace {
void check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

const std::wstring pc = L"MY-PC";
const Pace go = [] { return true; };

Note note(const std::string& draft, const std::string& body) {
    Note n;
    n.draft = draft;
    n.title = "Note";
    n.body = body;
    n.blocks = {-1};
    n.styles.resize(1);
    return n;
}

void names() {
    const int day = dayNumber(2026, 12, 23);
    check(backupName(day, pc) == L"Paperly backup 2026-12-23 (MY-PC).sqlite3" && backupDay(backupName(day, pc), pc) == day, "name");
    check(backupName(day, L"a/b") == L"Paperly backup 2026-12-23 (a-b).sqlite3", "a name that is safe in a path");
    for (const wchar_t* other : {L"Paperly backup.sqlite3", L"Paperly backup 2026-12-23 (OTHER).sqlite3", L"Paperly backup 2026-02-30 (MY-PC).sqlite3",
                                 L"Paperly backup 2026-12-23 (MY-PC).sqlite3.bak", L"Paperly backup 2026-1-23 (MY-PC).sqlite3",
                                 L"My Paperly backup 2026-12-23 (MY-PC).sqlite3", L"notes.sqlite3", L""})
        check(!backupDay(other, pc), "not one of ours");
}

void keeping() {
    // A copy every day for a year: after each, 7 days and the last copy of 4 earlier weeks stay.
    const int first = dayNumber(2026, 1, 1);
    std::set<int> kept;
    for (int today = first; today < first + 365; ++today) {
        kept.insert(today);
        for (const auto day : expiredBackups({kept.begin(), kept.end()}, today)) check(kept.erase(day) == 1, "expired is one of them");
        for (int back = 0; back < 7 && today - back >= first; ++back) check(kept.contains(today - back), "a week of days");
        check(kept.size() <= 11, "no more than 11");
        if (today >= first + 60) {
            check(kept.size() == 11, "all 11 in use");
            const int oldest = today - *kept.begin();
            check(oldest >= 28 && oldest <= 34, "four weeks back, not " + std::to_string(oldest));
        }
    }
    // Copies on few days are kept by count, so time away never removes them.
    check(expiredBackups({10, 40, 90, 200}, 500).empty(), "a long time away");
    check(expiredBackups({1000, 1001, 5}, 10).empty(), "days ahead are left alone");
    check(expiredBackups({}, 5).empty(), "none");
    std::mt19937 random(1);
    for (int run = 0; run < 5000; ++run) {
        std::vector<int> days;
        for (unsigned i = random() % 40; i; --i) days.push_back(static_cast<int>(random() % 200));
        const int today = static_cast<int>(random() % 200);
        const auto gone = expiredBackups(days, today);
        for (const auto day : gone) check(std::ranges::count_if(std::set(days.begin(), days.end()), [&](int d) { return d > day && d <= today; }) >= 7,
                                          "seven newer ones stay");
    }
}

std::size_t files(const fs::path& folder) {
    return static_cast<std::size_t>(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
}

void copies(const fs::path& root) {
    const auto data = root / "data", folder = root / fs::path(L"Backups \u092e\u0947\u0930\u0947");
    const int today = dayNumber(2026, 12, 23);
    Store store(data);
    check(autoBackup(data, folder, true, pc, today, go).state == BackupState::empty && !files(folder), "no notes, no copy");
    auto saved = store.save(note("one", "First words"), "a");
    check(autoBackup(data, root / "gone", false, pc, today, go).state == BackupState::missing && !fs::exists(root / "gone"), "a chosen folder is not made");

    // Large enough to take a good number of steps.
    std::mt19937 random(2);
    for (int i = 0; i < 8; ++i) {
        std::string text;
        while (text.size() < 120000) text += std::to_string(random()) + ' ';
        store.save(note("large-" + std::to_string(i), text), "large-" + std::to_string(i));
    }

    // Files of others and old ones of ours.
    fs::create_directories(folder);
    const auto touch = [&](const std::wstring& name) { std::ofstream(folder / name) << "x"; };
    const std::wstring others[]{L"holiday.jpg", backupName(today - 300, L"OTHER"), L"Paperly backup.sqlite3"};
    for (const auto& name : others) touch(name);
    for (int back = 1; back <= 60; ++back) touch(backupName(today - back, pc));
    touch(backupName(today - 1, pc) + L".123.pending");
    touch(backupName(today - 1, pc) + L".123.pending-journal");
    touch(backupName(today - 1, L"OTHER") + L".123.pending");

    // Stopped anywhere, it leaves nothing new and removes nothing.
    const auto before = files(folder);
    int steps{};
    check(autoBackup(data, folder, true, pc, today, [&] { ++steps; return true; }).state == BackupState::saved, "count the steps");
    fs::remove(folder / backupName(today, pc));
    for (int back = 1; back <= 60; ++back) touch(backupName(today - back, pc));
    touch(backupName(today - 1, pc) + L".123.pending");
    touch(backupName(today - 1, pc) + L".123.pending-journal");
    check(steps > 5, "several steps: " + std::to_string(steps));
    check(files(folder) == before, "as before");
    for (int stop = 0; stop < steps; ++stop) {
        int left = stop;
        const auto outcome = autoBackup(data, folder, true, pc, today, [&] { return left-- > 0; });
        check(outcome.state == BackupState::stopped, "stopped at step " + std::to_string(stop));
        check(files(folder) == before, "nothing left behind at step " + std::to_string(stop));
    }

    // Saves between the steps neither wait nor get into the copy.
    int saves{};
    const auto outcome = autoBackup(data, folder, true, pc, today, [&] {
        saved.body = "Changed " + std::to_string(++saves);
        saved = store.save(saved, "during-" + std::to_string(saves));
        return true;
    });
    check(outcome.state == BackupState::saved && saves > 5 && std::abs(std::difftime(outcome.when, std::time(nullptr))) < 5, "copied while saving");
    for (const auto& name : others) check(fs::exists(folder / name), "files of others stay");
    check(fs::exists(folder / (backupName(today - 1, L"OTHER") + L".123.pending")), "even unfinished ones");
    check(files(folder) == 4 + 11, "11 of ours, and no leftovers: " + std::to_string(files(folder)));
    const auto again = autoBackup(data, folder, true, pc, today, [] { return false; });
    check(again.state == BackupState::current && std::abs(std::difftime(again.when, std::time(nullptr))) < 60, "once a day");
    check(autoBackup(data, folder, true, pc, today + 1, go).state == BackupState::saved, "the next day");

    // It restores like any backup, with the text of one moment.
    const auto fresh = root / "restored";
    Store::restore(fresh, folder / backupName(today, pc));
    Store restored(fresh);
    const auto text = restored.load(saved.id);
    check(text && (text->body == "First words" || text->body.starts_with("Changed ")) && text->body != saved.body, "restored");
    // After a restore the copy follows the active library.
    restored.save(note("two", "Second"), "z");
    check(autoBackup(fresh, root / "second", true, pc, today, go).state == BackupState::saved, "from the active library");
    Store::restore(root / "third", root / "second" / backupName(today, pc));
    Store third(root / "third");
    check(third.inbox(0).size() == 10, "all ten notes");
}

void broken(const fs::path& root) {
    const auto data = root / "broken";
    fs::create_directories(data);
    std::ofstream(data / "notes.sqlite3") << std::string(8192, 'x');
    const auto outcome = autoBackup(data, root / "none", true, pc, 20000, go);
    check(outcome.state == BackupState::failed && outcome.problem == StoreProblem::invalid && !files(root / "none"), "an unreadable library");
}
}

int wmain(int count, wchar_t** arguments) {
    const auto root = fs::temp_directory_path() / ("paperly-autobackup-" + std::to_string(std::random_device{}()));
    int result{};
    // ui_backup.py: puts a copy the app made through the checks of a restore.
    if (count == 3 && std::wstring(arguments[1]) == L"restore") {
        try {
            Store::restore(root, arguments[2]);
            Store store(root);
            check(!store.inbox(0).empty(), "notes");
            std::cout << "The copy restores\n";
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            result = 1;
        }
        std::error_code ignored;
        fs::remove_all(root, ignored);
        return result;
    }
    try {
        names();
        keeping();
        copies(root);
        broken(root);
        std::cout << "Automatic backups passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::error_code ignored;
    fs::remove_all(root, ignored);
    return result;
}
