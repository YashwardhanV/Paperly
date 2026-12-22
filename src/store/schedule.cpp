#include "schedule.h"
#include "document_store.h"
#include "library_file.h"
#include "sqlite.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace paperly {
namespace {
using sql::Statement;
constexpr double lowestEase = 1.3, highestEase = 3.0, longest = 3650;

std::string timeText(const std::tm& t) {
    char text[32]{};
    std::snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d:%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                  t.tm_hour, t.tm_min, t.tm_sec);
    return text;
}

double rawInterval(const ReviewState& s, Grade grade) {
    const auto step = static_cast<std::size_t>(grade);
    // A multiple of nothing is nothing, so the first review uses fixed steps.
    constexpr double first[]{1, 2, 3, 6};
    if (grade == Grade::again) return 1;
    if (s.interval <= 0) return first[step];
    const double factor = grade == Grade::hard ? 1.2 : grade == Grade::good ? s.ease : s.ease * 1.3;
    return s.interval * factor;
}

double nextInterval(const ReviewState& s, Grade grade) {
    double floor = 1, value = 1;
    for (int g = grade == Grade::again ? 0 : 1; g <= static_cast<int>(grade); ++g) {
        value = std::max(rawInterval(s, static_cast<Grade>(g)), floor);
        floor = std::round(value) + 1;
    }
    return std::round(std::min(value, longest) * 1000) / 1000;
}

sql::Connection reader(const std::filesystem::path& directory) {
    const auto path = directory.u8string();
    auto db = sql::open(activeLibraryFile(reinterpret_cast<const char*>(path.c_str())), SQLITE_OPEN_READONLY);
    sql::check(sqlite3_busy_timeout(db.get(), 200));
    return db;
}
}

int gradeDays(const ReviewState& state, Grade grade) { return static_cast<int>(std::lround(nextInterval(state, grade))); }

ReviewState graded(const ReviewState& state, Grade grade, std::time_t now) {
    auto next = state;
    next.interval = nextInterval(state, grade);
    if (grade == Grade::again) next.ease -= 0.2;
    if (grade == Grade::easy) next.ease += 0.1;
    next.ease = std::clamp(std::round(next.ease * 1000) / 1000, lowestEase, highestEase);
    next.due = dayStart(gradeDays(state, grade), now);
    ++next.reviews;
    if (grade == Grade::again) ++next.lapses;
    return next;
}

std::string utcText(std::time_t time) {
    std::tm t{};
    gmtime_s(&t, &time);
    return timeText(t);
}

std::string dayStart(int days, std::time_t now) {
    std::tm t{};
    localtime_s(&t, &now);
    t.tm_mday += days;
    t.tm_hour = t.tm_min = t.tm_sec = 0;
    t.tm_isdst = -1;
    return utcText(std::mktime(&t));
}

DueList dueQuestions(const std::filesystem::path& directory, unsigned limit, std::time_t now) {
    const auto db = reader(directory);
    sql::execute(db.get(), "BEGIN");
    const auto time = utcText(now);
    DueList list;
    const auto collect = [&](const char* text, bool bound) {
        if (list.questions.size() >= limit) return;
        Statement query(db.get(), text);
        query.bind(1, static_cast<std::int64_t>(limit - list.questions.size()));
        if (bound) query.bind(2, time);
        while (query.next()) {
            DueQuestion q{query.number(0), query.string(1), query.string(2), query.string(3), {}, readReview(query, 5)};
            if (const auto look = decodeAppearance(query.string(4))) q.ink = look->ink;
            list.questions.push_back(std::move(q));
        }
    };
#define PAPERLY_DUE "SELECT a.note_id,a.label,coalesce(n.manual_title,n.derived_title),b.title,b.appearance," \
    "a.review_key,a.due_utc,a.interval_days,a.ease,a.reviews,a.lapses FROM anchors a JOIN notes n ON n.id=a.note_id " \
    "JOIN notebooks b ON b.id=n.notebook_id WHERE a.question=1 AND a.block_id IS NOT NULL AND a.review_key<>0 " \
    "AND n.deleted_utc IS NULL "
    collect(PAPERLY_DUE "AND a.due_utc<=?2 ORDER BY a.due_utc,a.note_id,a.ordinal LIMIT ?1", true);
    collect(PAPERLY_DUE "AND a.due_utc IS NULL ORDER BY a.note_id,a.ordinal LIMIT ?1", false);
#undef PAPERLY_DUE
    Statement totals(db.get(), R"sql(
        SELECT coalesce(sum(a.due_utc IS NULL OR a.due_utc<=?1),0),coalesce(sum(a.due_utc>?1 AND a.due_utc<=?2),0),
               min(CASE WHEN a.due_utc>?1 THEN a.due_utc END)
        FROM anchors a JOIN notes n ON n.id=a.note_id
        WHERE a.question=1 AND a.block_id IS NOT NULL AND a.review_key<>0 AND n.deleted_utc IS NULL
    )sql");
    totals.bind(1, time);
    totals.bind(2, dayStart(1, now));
    if (totals.next()) {
        list.due = static_cast<int>(totals.number(0));
        list.tomorrow = static_cast<int>(totals.number(1));
        list.next = totals.string(2);
    }
    return list;
}

Answer reviewAnswer(const std::filesystem::path& directory, NoteId note, std::int64_t key) {
    const auto db = reader(directory);
    sql::execute(db.get(), "BEGIN");
    Answer answer;
    Statement place(db.get(), "SELECT a.block_id,coalesce(nullif(n.appearance,''),b.appearance) FROM anchors a "
                              "JOIN notes n ON n.id=a.note_id JOIN notebooks b ON b.id=n.notebook_id "
                              "WHERE a.note_id=? AND a.review_key=? AND a.question=1 AND a.block_id IS NOT NULL");
    place.bind(1, note);
    place.bind(2, key);
    if (!place.next()) return answer;
    const auto block = place.number(0);
    if (const auto look = decodeAppearance(place.string(1))) answer.look = *look;
    Statement blocks(db.get(), "SELECT id,kind='code',text_utf8 FROM blocks WHERE note_id=? ORDER BY sort_key,id");
    blocks.bind(1, note);
    std::u16string code;  // The code block being read, until a paragraph ends it.
    bool inside{};
    while (blocks.next()) {
        const bool here = blocks.number(0) == block;
        if (!blocks.number(1)) {
            if (inside) break;
            code.clear();
            if (!here) continue;
            answer.text = blocks.units(2);
            answer.found = true;
            return answer;
        }
        if (!code.empty()) code += u'\n';
        code += blocks.units(2);
        inside = inside || here;
    }
    if (inside) {
        answer.text = std::move(code);
        answer.found = answer.code = true;
    }
    return answer;
}
}
