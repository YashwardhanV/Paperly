#pragma once
#include "note.h"
#include "sqlite.h"
#include <filesystem>
#include <fstream>
#include <functional>
#include <vector>

namespace paperly::publishing {
namespace fs = std::filesystem;
using sql::Statement;
constexpr auto quota = 512ull << 20;
struct Options {
    int format{}, questions{}, lf{}, letter{}, dark{}, ruled{}, handwriting{}, notebook{};
    std::string title, author, locale, id;
    std::vector<NoteId> order;
};

struct Chapter {
    int number{};
    NoteId id{};
    std::string title;
};
struct Block {
    int number{};
    BlockStyle style{};
    std::string text;
    std::vector<InlineSpan> spans; // UTF-8 byte ranges in staging. A link's value is its note's title.
    bool question{};
    std::vector<int> chapters{};     // For each span: the chapter a link leads to, or 0.
};

// Preserve authored runs and alignment when the first line also serves as the title.
inline bool isHeadingText(Role role,std::string_view text,std::string_view title) {
    return (role==Role::paragraph || role==Role::title) && !title.empty() && text==title;
}

inline void require(bool valid) {
    if (!valid) throw std::runtime_error("Invalid or incomplete export");
}
inline std::string path8(const fs::path& path) {
    const auto value = path.u8string();
    return {value.begin(),value.end()};
}
inline auto openJob(const fs::path& root) {
    auto db = sql::open(path8(root/"job.db"),SQLITE_OPEN_READONLY);
    sqlite3_limit(db.get(),SQLITE_LIMIT_LENGTH,8<<20);
    sql::execute(db.get(),"PRAGMA trusted_schema=OFF");
    return db;
}

class Book {
    sql::Connection db_;
    std::uint64_t lastCheck_{};
public:
    Options settings;
    std::vector<Chapter> chapters;
    Book();
    void blocks(int chapter,const std::function<void(const Block&)>& emit);
    void chapterBlocks(const Chapter& chapter,const std::string& title,const std::function<void(const Block&)>& emit);
    void check(int chapter=0);
};
void render(Book& book);
void preview(int page);
fs::path resources();
}
