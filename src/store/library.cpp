#include "store.h"
#include "document_store.h"
#include "library_file.h"
#include "note_store.h"
#include "sqlite.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <string_view>
#include <tuple>

namespace paperly {
using sql::Statement;
namespace {
void reorder(sqlite3* db, NoteId id, bool notebook, bool up) {
    const std::string table = notebook ? "notebooks" : "notes";
    const std::string condition = notebook ? "a.id<>1 AND b.id<>1" :
        "a.notebook_id=b.notebook_id AND a.deleted_utc IS NULL AND b.deleted_utc IS NULL "
        // Pinned notes are listed first, so each group keeps its own order.
        "AND (a.pinned_utc IS NULL)=(b.pinned_utc IS NULL)";
    const auto sql = "SELECT a.sort_key,b.id,b.sort_key FROM " + table + " a JOIN " + table +
        " b ON " + condition + " WHERE a.id=? AND (b.sort_key,b.id)" +
        (up ? "<" : ">") + "(a.sort_key,a.id) ORDER BY " +
        (up ? "b.sort_key DESC,b.id DESC" : "b.sort_key,b.id") + " LIMIT 1";
    Statement adjacent(db, sql.c_str());
    adjacent.bind(1,id);
    if (!adjacent.next()) return;
    Statement swap(db, ("UPDATE " + table + " SET sort_key=CASE id WHEN ?1 THEN ?2 ELSE ?3 END "
                       "WHERE id IN (?1,?4)").c_str());
    swap.bind(1,id);
    swap.bind(2,adjacent.number(2));
    swap.bind(3,adjacent.number(0));
    swap.bind(4,adjacent.number(1));
    swap.next();
}

void update(sqlite3* db, const char* sql, NoteId id, NoteId other = 0) {
    Statement write(db,sql);
    write.bind(1,id);
    if (other) write.bind(2,other);
    write.next();
    if (!sqlite3_changes(db)) throw StoreError(StoreProblem::conflict);
}

std::string expression(const LibraryQuery& query) {
    std::string result;
    // Each whitespace-delimited term is a quoted FTS phrase, including operators.
    for (auto i = query.text.find_first_not_of(" \t\r\n"); i != std::string::npos;) {
        const auto end = query.text.find_first_of(" \t\r\n",i);
        if (!result.empty()) result += " AND ";
        result += '"';
        for (const auto c : query.text.substr(i,end-i)) {
            if (c == '"') result += '"';
            result += c;
        }
        i = query.text.find_first_not_of(" \t\r\n",end);
        const bool last = i == std::string::npos;
        const bool prefix = query.mode == SearchMode::prefix || (query.mode == SearchMode::typing && last);
        result += prefix ? "\"*" : "\"";
    }
    return result;
}

std::string filter(const LibraryQuery& query) {
    if (query.notebook < 0) return "n.deleted_utc IS NOT NULL";
    if (!query.notebook) return query.ribbons ?
        "n.deleted_utc IS NULL AND n.id IN (SELECT note_id FROM anchors WHERE question=0)" : "n.deleted_utc IS NULL";
    return "n.deleted_utc IS NULL AND n.notebook_id=" + std::to_string(query.notebook);
}

constexpr auto columns = "n.id,n.notebook_id,coalesce(n.manual_title,n.derived_title),k.title,n.rev,";
constexpr auto joinBook = " JOIN notebooks k ON k.id=n.notebook_id ";
constexpr unsigned searchSize = 25;
unsigned pageSize(const LibraryQuery& query) { return query.limit ? std::min(query.limit,1000u) : 50u; }
Hit hit(Statement& row, Cursor cursor) {
    Hit h{row.number(0),row.number(1),cursor.source ? cursor.id : 0,row.string(2),row.string(3),cursor};
    h.revision = row.number(4);
    return h;
}

void excerpt(Hit& h, const std::u16string& value, std::size_t at, std::size_t length) {
    if (at == std::u16string::npos || at > value.size()) return;
    h.offset = static_cast<int>(at);
    // A prefix can match a multi-megabyte unbroken line. Keep results bounded.
    auto marked = std::min<std::size_t>(length,1024);
    if (at + marked < value.size() && value[at+marked] >= 0xdc00 && value[at+marked] <= 0xdfff) --marked;
    h.match = value.substr(at,marked);
    auto begin = at > 24 ? at - 24 : 0;
    auto end = std::min(value.size(),begin+112);
    auto low = [&](std::size_t i) { return i < value.size() && value[i] >= 0xdc00 && value[i] <= 0xdfff; };
    if (low(begin)) --begin;
    if (low(end)) ++end;
    if (begin) h.excerpt = u"…";
    h.excerpt.append(value,begin,end-begin);
    if (end < value.size()) h.excerpt += u"…";
}

void titles(sqlite3* db, const LibraryQuery& query, Page& page) {
    const bool ordered = query.notebook > 0;
    const std::string key = ordered ? "n.sort_key" : "-n.activity";
    const auto list = [&](const char* group, int source, bool after) {
        auto sql = std::string("SELECT ") + columns + key + " FROM notes n" + (source < 0 ? " INDEXED BY notes_pinned" : "") +
            joinBook + "WHERE " + filter(query) + group;
        if (after) sql += " AND (" + key + ",n.id)>(?1,?2)";
        sql += " ORDER BY " + std::string(ordered ? "n.sort_key" : "n.activity DESC") + ",n.id LIMIT " +
            std::to_string(pageSize(query) + 1 - page.hits.size());
        Statement row(db,sql.c_str());
        if (after) {
            row.bind(1,query.after.key);
            row.bind(2,query.after.id);
        }
        while (row.next()) {
            page.hits.push_back(hit(row,{row.number(5),0,row.number(0)}));
            page.hits.back().cursor.source = source;
            page.hits.back().pinned = source < 0;
        }
    };
    const bool after = query.after.id != 0;
    if (!ordered) return list("",0,after);
    // Two indexed walks: one sort over both groups would read the whole notebook for every page.
    // Left to itself SQLite walks the notebook for the few pins too, so their index is named.
    const bool pinnedLeft = !after || query.after.source < 0;
    if (pinnedLeft) list(" AND n.pinned_utc IS NOT NULL",-1,after);
    if (page.hits.size() <= pageSize(query)) list(" AND n.pinned_utc IS NULL",0,after && !pinnedLeft);
}

void search(sqlite3* db, const LibraryQuery& q, Page& page, int source, const Progress& progress) {
    const bool literal = q.mode == SearchMode::literal;
    const std::string fts = source ? "block_fts" : "title_fts";
    const std::string id = source ? "b.id" : "n.id";
    const std::string content = source ? "b.text_utf8" : "coalesce(n.manual_title,n.derived_title)";
    // Force a rowid walk for the slow scan. A temp sort of the matching
    // paragraph text would defeat both early termination and the memory bound.
    const std::string tables = source ? "blocks b NOT INDEXED CROSS JOIN notes n ON n.id=b.note_id" : "notes n NOT INDEXED";
    const auto base = std::string("SELECT ") + columns + id + ",";
    if (literal) {
        if (source < q.after.source || page.hits.size() > searchSize) return;
        // Read at most one paragraph at a time. The cursor continues after the last displayed match.
        const auto sql = base + "instr(" + content + ",?1),CASE WHEN instr(" + content + ",?1) THEN " +
            content + " END FROM " + tables + joinBook + "WHERE " + filter(q) + " AND " + id +
            ">?2 ORDER BY " + id;
        Statement row(db,sql.c_str());
        row.bind(1,q.text);
        row.bind(2,q.after.source == source ? q.after.id : 0);
        Statement needle(db,"SELECT ?");
        needle.bind(1,q.text);
        needle.next();
        const auto value = needle.units(0);
        int scanned{};
        while (row.next()) {
            if (++scanned % 512 == 0 && progress) progress(scanned,static_cast<int>(page.hits.size()));
            if (!row.number(6)) continue;
            auto h = hit(row,{0,source,row.number(5)});
            const auto text = row.units(7);
            excerpt(h,text,text.find(value),value.size());
            page.hits.push_back(std::move(h));
            if (page.hits.size() > searchSize) break;
        }
        return;
    }
    const auto match = expression(q);
    if (match.empty()) return;
    // Quantize once so the keyset cursor has the same ordering as the SQL sort.
    const auto rank = "CAST(" + fts + ".rank*1000000000000 AS INTEGER)";
    const auto limit = " LIMIT " + std::to_string(searchSize + 1);
    const auto bindSearch = [&](Statement& row) {
        row.bind(1,match);
        if (q.after.id) {
            row.bind(2,q.after.key);
            row.bind(3,q.after.source);
            row.bind(4,q.after.id);
        }
    };
    // For all-notes search, rank in the compact FTS index first. Reading the
    // block, note and notebook for every match dominates broad queries. If
    // Trash removes a candidate, redo the filtered query in this same snapshot
    // so neither the page nor its lookahead can be short.
    if (source && !q.notebook) {
        auto top = "WITH top AS MATERIALIZED (SELECT rowid," + rank +
            " AS score FROM block_fts WHERE block_fts MATCH ?1";
        if (q.after.id) top += " AND (" + rank + ",1,rowid)>(?2,?3,?4)";
        top += " ORDER BY score,rowid" + limit + ") " + base +
            "top.score,n.deleted_utc FROM top JOIN blocks b ON b.id=top.rowid "
            "JOIN notes n ON n.id=b.note_id" + joinBook;
        Statement candidates(db,top.c_str());
        bindSearch(candidates);
        const auto start = page.hits.size();
        for (;;) {
            if (!candidates.next()) return;
            if (!candidates.isNull(7)) {
                page.hits.resize(start);
                break;
            }
            page.hits.push_back(hit(candidates,{candidates.number(6),source,candidates.number(5)}));
        }
    }
    auto sql = base + rank + " AS score FROM " + fts + " JOIN " +
        (source ? "blocks b ON b.id=block_fts.rowid JOIN notes n ON n.id=b.note_id" :
                  "notes n ON n.id=title_fts.rowid") + joinBook +
        "WHERE " + fts + " MATCH ?1 AND " + filter(q);
    if (q.after.id) sql += " AND (" + rank + "," + std::to_string(source) + "," + id + ")>(?2,?3,?4)";
    sql += " ORDER BY score," + id + limit;
    Statement row(db,sql.c_str());
    bindSearch(row);
    while (row.next()) page.hits.push_back(hit(row,{row.number(6),source,row.number(5)}));
}

void snippets(sqlite3* db, const LibraryQuery& q, Page& page) {
    const auto match = expression(q);
    // Measure highlighted prefixes in UTF-16, not UTF-8 bytes or SQL characters.
    for (int source : {0,1}) {
        const std::string fts = source ? "block_fts" : "title_fts";
        const auto sql = "SELECT highlight(" + fts + ",0,?1,?2)," + (source ? "text_utf8" : "title") +
            " FROM " + fts + " WHERE " + fts + " MATCH ?3 AND rowid=?4";
        Statement detail(db,sql.c_str());
        detail.bind(1,std::string("\x01\x02\x03"));
        detail.bind(2,std::string("\x03\x02\x01"));
        detail.bind(3,match);
        for (auto& h : page.hits) {
            if (h.cursor.source != source) continue;
            detail.bind(4,h.cursor.id);
            if (detail.next()) {
                const auto marked = detail.units(0);
                const auto at = marked.find(u"\x01\x02\x03");
                if (at != std::u16string::npos) {
                    const auto end = marked.find(u"\x03\x02\x01",at+3);
                    if (end != std::u16string::npos) excerpt(h,detail.units(1),at,end-at-3);
                }
            }
            detail.reset();
        }
    }
}

// Row details for the note list. Each is an indexed lookup per visible row.
void details(sqlite3* db, Page& page) {
    Statement blocks(db,"SELECT text_utf8 FROM blocks WHERE note_id=? ORDER BY sort_key,id LIMIT 6");
    Statement manual(db,"SELECT manual_title IS NOT NULL AND manual_title<>'',pinned_utc IS NOT NULL FROM notes WHERE id=?");
    Statement marks(db,"SELECT coalesce(sum(question=0),0),coalesce(sum(question=1),0) FROM anchors WHERE note_id=?");
    Statement edited(db,"SELECT max(created_utc) FROM revisions WHERE note_id=?");
    constexpr std::size_t snippetSize = 140;
    for (auto& h : page.hits) {
        manual.bind(1,h.note);
        const bool found = manual.next();
        const bool named = found && manual.number(0);
        h.pinned = found && manual.number(1);
        manual.reset();
        blocks.bind(1,h.note);
        // The derived title is the first non-empty line, so the snippet starts after it.
        bool skipped = named;
        while (blocks.next() && h.snippet.size() < snippetSize) {
            auto text = blocks.units(0);
            const auto first = text.find_first_not_of(u" \t");
            if (first == std::u16string::npos) continue;
            if (!skipped) { skipped = true; continue; }
            if (!h.snippet.empty()) h.snippet += u' ';
            // Copy one unit past the limit, so the cut below still sees the overflow. Appending a whole
            // block and then resizing would keep the block's capacity alive for every loaded row.
            h.snippet.append(text,first,snippetSize + 1 - std::min(h.snippet.size(),snippetSize + 1));
        }
        blocks.reset();
        if (h.snippet.size() > snippetSize) {
            auto end = snippetSize;
            if (h.snippet[end] >= 0xdc00 && h.snippet[end] <= 0xdfff) --end;
            h.snippet.resize(end);
            h.snippet += u"…";
        }
        h.detailed = true;
        marks.bind(1,h.note);
        if (marks.next()) {
            h.ribbons = static_cast<int>(marks.number(0));
            h.questions = static_cast<int>(marks.number(1));
        }
        marks.reset();
        edited.bind(1,h.note);
        if (edited.next() && !edited.isNull(0)) h.edited = edited.string(0);
        edited.reset();
    }
}

// A link span's value is the target's id as text.
void links(sqlite3* db, NoteId note, Page& page) {
    constexpr std::size_t most = 50;
    Statement from(db,(std::string("SELECT DISTINCT ") + columns + "n.activity FROM spans s JOIN blocks b ON b.id=s.block_id "
        "JOIN notes n ON n.id=b.note_id" + joinBook + "WHERE s.kind=3 AND s.value=?1 AND n.deleted_utc IS NULL AND n.id<>?2 "
        "ORDER BY n.activity DESC,n.id LIMIT " + std::to_string(most + 1)).c_str());
    from.bind(1,std::to_string(note));
    from.bind(2,note);
    while (from.next()) page.hits.push_back(hit(from,{-from.number(5),0,from.number(0)}));
    page.more = page.hits.size() > most;
    if (page.more) page.hits.resize(most);
    Statement to(db,"SELECT DISTINCT CAST(s.value AS INTEGER),t.id IS NULL,coalesce(t.manual_title,t.derived_title,''),"
                    "t.deleted_utc IS NOT NULL FROM blocks b JOIN spans s ON s.block_id=b.id "
                    "LEFT JOIN notes t ON t.id=CAST(s.value AS INTEGER) WHERE b.note_id=? AND s.kind=3 ORDER BY 1");
    to.bind(1,note);
    while (to.next()) page.targets.push_back({to.number(0),to.string(2),to.number(3) != 0,to.number(1) != 0});
}

// The words of a note that may say where it belongs: distinct, 300 at most, without the commonest
// English ones. The search index folds case and accents when it looks each one up.
std::vector<std::u16string> tellingWords(sqlite3* db, NoteId note) {
    static const std::set<std::u16string_view> common{u"about",u"after",u"all",u"also",u"and",u"any",u"are",u"but",u"can",
        u"did",u"does",u"for",u"from",u"had",u"has",u"have",u"how",u"into",u"its",u"just",u"more",u"not",u"now",u"one",u"our",
        u"out",u"over",u"she",u"some",u"than",u"that",u"the",u"their",u"them",u"then",u"there",u"these",u"they",u"this",u"was",
        u"were",u"what",u"when",u"where",u"which",u"who",u"will",u"with",u"would",u"you",u"your"};
    constexpr std::size_t most = 300;
    std::vector<std::u16string> words;
    std::set<std::u16string> seen;
    const auto split = [&](const std::u16string& text) {
        std::u16string word;
        for (std::size_t i = 0; i <= text.size() && words.size() < most; ++i) {
            const char16_t c = i < text.size() ? text[i] : u' ';
            const bool ascii = c < 0x80;
            const bool part = ascii ? (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') :
                c >= 0xc0 && !(c >= 0x2000 && c <= 0x206f) && !(c >= 0x3000 && c <= 0x303f);
            if (part) {
                word += c >= u'A' && c <= u'Z' ? static_cast<char16_t>(c + 32) : c;
                continue;
            }
            const bool plain = std::ranges::all_of(word,[](char16_t x) { return x < 0x80; });
            if (word.size() >= (plain ? 3u : 2u) && word.size() <= 64 && !common.contains(word) && seen.insert(word).second)
                words.push_back(word);
            word.clear();
        }
    };
    Statement title(db,"SELECT coalesce(manual_title,'') FROM notes WHERE id=?");
    title.bind(1,note);
    if (title.next()) split(title.units(0));
    Statement blocks(db,"SELECT substr(text_utf8,1,4000) FROM blocks WHERE note_id=? ORDER BY sort_key,id LIMIT 200");
    blocks.bind(1,note);
    while (words.size() < most && blocks.next()) split(blocks.units(0));
    return words;
}

// The notebook with the most matches for the note's five rarest words. Only words that some filed
// note holds can tell anything, and one found in 200 paragraphs is not rare.
NoteId suggestion(sqlite3* db, NoteId note, const std::vector<Notebook>& books) {
    struct Word {
        std::size_t total{};
        std::map<NoteId,int> books;
    };
    constexpr std::size_t many = 200, rarest = 5;
    std::vector<Word> words;
    Statement match(db,("SELECT n.notebook_id,n.deleted_utc IS NULL FROM (SELECT rowid AS id FROM block_fts WHERE block_fts MATCH ? "
                        "LIMIT " + std::to_string(many) + ") f JOIN blocks b ON b.id=f.id JOIN notes n ON n.id=b.note_id").c_str());
    for (const auto& text : tellingWords(db,note)) {
        match.bind(1,u'"' + text + u'"');
        Word word;
        std::size_t rows{};
        while (match.next()) {
            ++rows;
            if (match.number(0) == 1 || !match.number(1)) continue;
            ++word.total;
            ++word.books[match.number(0)];
        }
        match.reset();
        if (word.total && rows < many) words.push_back(std::move(word));
    }
    std::ranges::stable_sort(words,{},&Word::total);
    if (words.size() > rarest) words.resize(rarest);
    std::map<NoteId,std::pair<int,int>> score;  // Matches, then how many of the words.
    for (const auto& word : words) for (const auto& [book,found] : word.books) {
        score[book].first += found;
        ++score[book].second;
    }
    NoteId best{};
    std::pair<int,int> top{};
    // An equal score goes to the notebook listed first.
    for (const auto& book : books) if (const auto found = score.find(book.id); found != score.end() && found->second > top) {
        best = book.id;
        top = found->second;
    }
    return best;
}

std::vector<Notebook> notebooks(sqlite3* db) {
    std::vector<Notebook> result;
    Statement books(db,"SELECT id,title,appearance FROM notebooks ORDER BY sort_key,id");
    while (books.next()) result.push_back({books.number(0),books.string(1),decodeAppearance(books.string(2)).value()});
    return result;
}

void counts(sqlite3* db, Page& page) {
    Statement live(db,"SELECT notebook_id,count(*) FROM notes WHERE deleted_utc IS NULL GROUP BY notebook_id");
    while (live.next()) {
        page.counts.push_back({live.number(0),static_cast<int>(live.number(1))});
        page.total += static_cast<int>(live.number(1));
    }
    Statement trashed(db,"SELECT count(*) FROM notes WHERE deleted_utc IS NOT NULL");
    if (trashed.next()) page.trashed = static_cast<int>(trashed.number(0));
    Statement marked(db,"SELECT count(DISTINCT a.note_id) FROM anchors a JOIN notes n ON n.id=a.note_id "
                        "WHERE a.question=0 AND n.deleted_utc IS NULL");
    if (marked.next()) page.marked = static_cast<int>(marked.number(0));
    Statement due(db,"SELECT count(*) FROM anchors a JOIN notes n ON n.id=a.note_id WHERE a.question=1 AND "
                     "a.block_id IS NOT NULL AND a.review_key<>0 AND n.deleted_utc IS NULL AND "
                     "(a.due_utc IS NULL OR a.due_utc<=datetime('now'))");
    if (due.next()) page.due = static_cast<int>(due.number(0));
}
}

std::vector<Notebook> Store::notebooks() { return paperly::notebooks(db_); }

NoteId Store::organize(NoteId note, const LibraryChange& change, std::optional<LibraryChange>* inverse) {
    sql::Transaction transaction(db_);
    std::optional<LibraryChange> back;
    auto id = change.notebook;
    switch (change.kind) {
    case Mutation::create:
    case Mutation::rename: {
        const bool create = change.kind == Mutation::create;
        validateSource(change.name);
        Statement name(db_,"SELECT ?1");
        name.bind(1,change.name);
        name.next();
        if (change.name.empty() || name.units(0).size() > 256) throw StoreError(StoreProblem::invalid);
        Statement write(db_,!create ? "UPDATE notebooks SET title=? WHERE id=? AND id<>1" : change.defaults ?
            "INSERT INTO notebooks(title,sort_key,appearance) SELECT ?, (SELECT max(sort_key)+1024 FROM notebooks),?" :
            "INSERT INTO notebooks(title,sort_key,appearance) SELECT ?, (SELECT max(sort_key)+1024 FROM notebooks),"
            "appearance FROM notebooks WHERE id=1");
        write.bind(1,change.name);
        if (!create) write.bind(2,id);
        else if (change.defaults) write.bind(2,encodeAppearance(change.defaults));
        write.next();
        if (!sqlite3_changes(db_)) throw StoreError(StoreProblem::conflict);
        if (create) id = sqlite3_last_insert_rowid(db_);
        break;
    }
    case Mutation::remove:
    case Mutation::discard: {
        if (id <= 1) throw StoreError(StoreProblem::conflict);
        if (inverse) {
            auto removed = std::make_shared<RemovedBook>();
            removed->id = id;
            removed->discarded = change.kind == Mutation::discard;
            Statement book(db_,"SELECT title,appearance,sort_key FROM notebooks WHERE id=?");
            book.bind(1,id);
            if (!book.next()) throw StoreError(StoreProblem::conflict);
            removed->title = book.string(0);
            removed->look = book.string(1);
            removed->position = book.number(2);
            Statement notes(db_,"SELECT id,sort_key,deleted_utc IS NULL FROM notes WHERE notebook_id=?");
            notes.bind(1,id);
            while (notes.next()) removed->notes.push_back({notes.number(0),notes.number(1),notes.number(2) != 0});
            back.emplace(LibraryChange{Mutation::restoreBook,id});
            back->removed = std::move(removed);
        }
        Statement transfer(db_,R"sql(
            WITH moved AS MATERIALIZED (
                SELECT id,coalesce((SELECT max(sort_key) FROM notes WHERE notebook_id=1),0)
                    + row_number() OVER (ORDER BY sort_key,id)*1024 AS k FROM notes WHERE notebook_id=?1
            ) UPDATE notes SET notebook_id=1,sort_key=(SELECT k FROM moved WHERE moved.id=notes.id),
                deleted_utc=CASE WHEN ?2 THEN coalesce(deleted_utc,datetime('now')) ELSE deleted_utc END
                WHERE notebook_id=?1
        )sql");
        transfer.bind(1,id);
        transfer.bind(2,change.kind == Mutation::discard);
        transfer.next();
        update(db_,"DELETE FROM notebooks WHERE id=?",id);
        id = 1;
        break;
    }
    case Mutation::restoreBook: {
        if (!change.removed) throw StoreError(StoreProblem::conflict);
        const auto& removed = *change.removed;
        // Its id is free unless a notebook was made since; notebook ids can come back.
        Statement taken(db_,"SELECT 1 FROM notebooks WHERE id=?");
        taken.bind(1,removed.id);
        const bool reuse = !taken.next();
        Statement book(db_,"INSERT INTO notebooks(id,title,appearance,sort_key) VALUES(?,?,?,?)");
        if (reuse) book.bind(1,removed.id);
        else book.bindNull(1);
        book.bind(2,removed.title);
        book.bind(3,removed.look);
        book.bind(4,removed.position);
        book.next();
        id = sqlite3_last_insert_rowid(db_);
        // A note moved elsewhere or deleted forever since stays as it is.
        Statement item(db_,"UPDATE notes SET notebook_id=?2,sort_key=?3,deleted_utc=CASE WHEN ?4 THEN NULL ELSE deleted_utc END "
                           "WHERE id=?1 AND notebook_id=1");
        for (const auto& entry : removed.notes) {
            item.bind(1,entry.note);
            item.bind(2,id);
            item.bind(3,entry.position);
            item.bind(4,removed.discarded && entry.live);
            item.next();
            item.reset();
        }
        break;
    }
    case Mutation::move:
        if (id <= 0) throw StoreError(StoreProblem::conflict);
        if (inverse) {
            Statement place(db_,"SELECT notebook_id,sort_key FROM notes WHERE id=? AND deleted_utc IS NULL");
            place.bind(1,note);
            if (place.next()) {
                back.emplace(LibraryChange{Mutation::move,place.number(0)});
                back->position = place.number(1);
            }
        }
        if (change.position) {
            Statement back(db_,"UPDATE notes SET notebook_id=?2,sort_key=?3 WHERE id=?1 AND deleted_utc IS NULL");
            back.bind(1,note);
            back.bind(2,id);
            back.bind(3,*change.position);
            back.next();
            if (!sqlite3_changes(db_)) throw StoreError(StoreProblem::conflict);
            break;
        }
        update(db_,"UPDATE notes SET notebook_id=?2,sort_key=coalesce((SELECT max(sort_key) FROM notes "
                   "WHERE notebook_id=?2),0)+1024 WHERE id=?1 AND deleted_utc IS NULL",note,id);
        break;
    case Mutation::up:
    case Mutation::down: reorder(db_,note,false,change.kind == Mutation::up); break;
    case Mutation::pin:
        update(db_,"UPDATE notes SET pinned_utc=coalesce(pinned_utc,datetime('now')) WHERE id=? AND deleted_utc IS NULL",note);
        break;
    case Mutation::unpin: update(db_,"UPDATE notes SET pinned_utc=NULL WHERE id=? AND deleted_utc IS NULL",note); break;
    case Mutation::bookUp:
    case Mutation::bookDown: reorder(db_,id,true,change.kind == Mutation::bookUp); break;
    case Mutation::renameNote: {
        validateSource(change.name);
        Statement name(db_,"SELECT ?1");
        name.bind(1,change.name);
        name.next();
        if (name.units(0).size() > 256) throw StoreError(StoreProblem::invalid);
        // A new revision number makes any stale editor copy of the note fail its save as a conflict.
        Statement write(db_,"UPDATE notes SET manual_title=NULLIF(?1,''),rev=rev+1 WHERE id=?2 AND deleted_utc IS NULL");
        write.bind(1,change.name);
        write.bind(2,note);
        write.next();
        if (!sqlite3_changes(db_)) throw StoreError(StoreProblem::conflict);
        break;
    }
    }
    transaction.commit();
    if (inverse) *inverse = std::move(back);
    return id;
}

std::optional<Note> readNote(const std::filesystem::path& directory, NoteId note) {
    if (note <= 0) return {};
    const auto path = directory.u8string();
    auto reader = sql::open(activeLibraryFile(reinterpret_cast<const char*>(path.c_str())),SQLITE_OPEN_READONLY);
    sql::check(sqlite3_busy_timeout(reader.get(),200));
    // One snapshot: a save between two of the queries cannot mix two versions.
    sql::execute(reader.get(),"BEGIN");
    Note result;
    if (!loadNote(reader.get(),note,result)) return {};
    return result;
}

bool notePinned(const std::filesystem::path& directory, NoteId note) {
    if (note <= 0) return false;
    const auto path = directory.u8string();
    auto reader = sql::open(activeLibraryFile(reinterpret_cast<const char*>(path.c_str())),SQLITE_OPEN_READONLY);
    sql::check(sqlite3_busy_timeout(reader.get(),200));
    Statement query(reader.get(),"SELECT pinned_utc IS NOT NULL FROM notes WHERE id=?");
    query.bind(1,note);
    return query.next() && query.number(0);
}

std::vector<Hit> liveNotes(const std::filesystem::path& directory, const std::vector<NoteId>& ids, std::size_t limit,
                           bool fill) {
    const auto path = directory.u8string();
    auto reader = sql::open(activeLibraryFile(reinterpret_cast<const char*>(path.c_str())),SQLITE_OPEN_READONLY);
    sql::check(sqlite3_busy_timeout(reader.get(),200));
    sql::execute(reader.get(),"BEGIN");
    std::vector<Hit> notes;
    const auto add = [&](Statement& row) {
        if (std::ranges::find(notes,row.number(0),&Hit::note) != notes.end()) return;
        Hit hit;
        hit.note = row.number(0);
        hit.notebook = row.number(1);
        hit.title = row.string(2);
        hit.book = row.string(3);
        notes.push_back(std::move(hit));
    };
    const std::string columns = "SELECT n.id,n.notebook_id,coalesce(n.manual_title,n.derived_title),k.title FROM notes n "
                                "JOIN notebooks k ON k.id=n.notebook_id WHERE n.deleted_utc IS NULL ";
    Statement one(reader.get(),(columns + "AND n.id=?").c_str());
    for (const auto id : ids) {
        if (notes.size() >= limit) break;
        one.bind(1,id);
        if (one.next()) add(one);
        one.reset();
    }
    if (!fill || notes.size() >= limit) return notes;
    Statement latest(reader.get(),(columns + "ORDER BY n.activity DESC,n.id DESC LIMIT ?").c_str());
    latest.bind(1,static_cast<std::int64_t>(limit + notes.size()));
    while (notes.size() < limit && latest.next()) add(latest);
    return notes;
}

InboxQueue inboxQueue(const std::filesystem::path& directory) {
    const auto path = directory.u8string();
    auto reader = sql::open(activeLibraryFile(reinterpret_cast<const char*>(path.c_str())),SQLITE_OPEN_READONLY);
    sql::check(sqlite3_busy_timeout(reader.get(),200));
    sql::execute(reader.get(),"BEGIN");
    InboxQueue queue;
    queue.books = notebooks(reader.get());
    Statement notes(reader.get(),"SELECT id,sort_key,coalesce(manual_title,derived_title) FROM notes WHERE notebook_id=1 AND "
                                 "deleted_utc IS NULL ORDER BY pinned_utc IS NULL,sort_key,id");
    while (notes.next()) queue.notes.push_back({notes.number(0),notes.number(1),notes.string(2)});
    return queue;
}

InboxCard inboxCard(const std::filesystem::path& directory, NoteId note) {
    const auto path = directory.u8string();
    auto reader = sql::open(activeLibraryFile(reinterpret_cast<const char*>(path.c_str())),SQLITE_OPEN_READONLY);
    sql::check(sqlite3_busy_timeout(reader.get(),200));
    sql::execute(reader.get(),"BEGIN");
    InboxCard card;
    Statement row(reader.get(),"SELECT coalesce(n.manual_title,n.derived_title),coalesce(n.manual_title,'')<>'',n.pinned_utc IS NOT NULL,"
        "coalesce(nullif(n.appearance,''),k.appearance),(SELECT max(created_utc) FROM revisions WHERE note_id=n.id),n.source "
        "FROM notes n JOIN notebooks k ON k.id=n.notebook_id WHERE n.id=? AND n.notebook_id=1 AND n.deleted_utc IS NULL");
    row.bind(1,note);
    if (!row.next()) return card;
    card.found = true;
    card.title = row.string(0);
    bool named = row.number(1) != 0;
    card.pinned = row.number(2) != 0;
    if (const auto look = decodeAppearance(row.string(3))) card.look = *look;
    if (!row.isNull(4)) card.edited = row.string(4);
    if (!row.isNull(5)) card.source = row.string(5);
    constexpr std::size_t most = 20000;
    Statement title(reader.get(),"SELECT ?1");
    title.bind(1,card.title);
    title.next();
    const auto heading = title.units(0);
    Statement blocks(reader.get(),"SELECT substr(text_utf8,1,20001),kind,depth,attr_json FROM blocks WHERE note_id=? ORDER BY sort_key,id");
    blocks.bind(1,note);
    bool first = true;
    while (blocks.next()) {
        const auto text = blocks.units(0);
        const auto start = text.find_first_not_of(u" \t");
        if (!named && start != std::u16string::npos) {
            named = true;
            // Leave out the line the title shows in full; a longer one is worth reading here too.
            if (text.substr(start,text.find_last_not_of(u" \t") - start + 1) == heading) continue;
        }
        if (first && start == std::u16string::npos) continue;
        if (card.text.size() >= most) {
            card.more = true;
            break;
        }
        if (!first) card.text += u'\n';
        first = false;
        const auto kind = blocks.string(1);
        if (kind == "list" || kind == "task") card.text.append(static_cast<std::size_t>(blocks.number(2)) * 4,u' ');
        if (kind == "list") card.text += u"\u2022 ";
        if (kind == "task") card.text += blocks.string(3).find("true") != std::string::npos ? u"\u2611 " : u"\u2610 ";
        card.text += text;
    }
    if (card.text.size() > most) {
        auto end = most;
        if (card.text[end] >= 0xdc00 && card.text[end] <= 0xdfff) --end;
        card.text.resize(end);
        card.more = true;
    }
    while (!card.text.empty() && card.text.back() == u'\n') card.text.pop_back();
    return card;
}

TodayNote findToday(const std::filesystem::path& directory, NoteId preferred, const std::string& name,
                    const std::string& title) {
    TodayNote today;
    const auto path = directory.u8string();
    auto reader = sql::open(activeLibraryFile(reinterpret_cast<const char*>(path.c_str())),SQLITE_OPEN_READONLY);
    sql::check(sqlite3_busy_timeout(reader.get(),200));
    sql::execute(reader.get(),"BEGIN");
    Statement book(reader.get(),"SELECT id,appearance FROM notebooks WHERE id=?1 OR (id<>1 AND title=?2 COLLATE NOCASE) "
                                "ORDER BY id<>?1,sort_key,id LIMIT 1");
    book.bind(1,preferred);
    book.bind(2,name);
    if (!book.next()) return today;
    today.notebook = book.number(0);
    today.defaults = decodeAppearance(book.string(1)).value();
    Statement note(reader.get(),"SELECT id FROM notes WHERE notebook_id=? AND deleted_utc IS NULL AND "
                                "coalesce(manual_title,derived_title)=? ORDER BY activity DESC,id LIMIT 1");
    note.bind(1,today.notebook);
    note.bind(2,title);
    if (note.next()) today.note = note.number(0);
    return today;
}

LinkTarget linkTarget(const std::filesystem::path& directory, NoteId note) {
    LinkTarget target{note,{},false,true};
    if (note <= 0) return target;
    const auto path = directory.u8string();
    auto reader = sql::open(activeLibraryFile(reinterpret_cast<const char*>(path.c_str())),SQLITE_OPEN_READONLY);
    sql::check(sqlite3_busy_timeout(reader.get(),200));
    Statement query(reader.get(),"SELECT coalesce(manual_title,derived_title),deleted_utc IS NOT NULL FROM notes WHERE id=?");
    query.bind(1,note);
    if (query.next()) target = {note,query.string(0),query.number(1) != 0,false};
    return target;
}

NoteFacts noteFacts(const std::filesystem::path& directory, NoteId note) {
    NoteFacts facts;
    if (note <= 0) return facts;
    const auto path = directory.u8string();
    auto reader = sql::open(activeLibraryFile(reinterpret_cast<const char*>(path.c_str())),SQLITE_OPEN_READONLY);
    sql::check(sqlite3_busy_timeout(reader.get(),200));
    Statement query(reader.get(),"SELECT min(created_utc),max(created_utc),count(*) FROM revisions WHERE note_id=?");
    query.bind(1,note);
    if (query.next()) {
        facts.created = query.string(0);
        facts.edited = query.string(1);
        facts.versions = static_cast<int>(query.number(2));
    }
    return facts;
}

Page browse(const std::filesystem::path& directory, const LibraryQuery& query,
            const std::function<bool()>& cancelled, const Progress& progress) {
    const auto path = directory.u8string();
    auto reader = sql::open(activeLibraryFile(reinterpret_cast<const char*>(path.c_str())),SQLITE_OPEN_READONLY);
    auto* db = reader.get();
    sql::check(sqlite3_busy_timeout(db,200));
    auto stop = [&] { return cancelled && cancelled(); };
    sqlite3_progress_handler(db,512,[](void* state) {
        return static_cast<int>((*static_cast<decltype(stop)*>(state))());
    },&stop);
    sql::execute(db,"PRAGMA foreign_keys=ON; PRAGMA cache_size=-2048; BEGIN");
    Page page;
    if (query.linksOf > 0) {
        links(db,query.linksOf,page);
        return page;
    }
    if (query.versionOf > 0) {
        Note then, now;
        if (!loadNote(db,query.versionOf,now) || !loadRevision(db,query.versionOf,query.version,then)) return page;
        Statement look(db,"SELECT appearance FROM notebooks WHERE id=?");
        look.bind(1,then.notebook);
        const auto paper = then.appearance ? then.appearance : look.next() ? decodeAppearance(look.string(0)) : std::nullopt;
        page.version = VersionPage{then.manualTitle.empty() ? then.title : then.manualTitle,paper.value_or(Appearance{}),
                                   compareNotes(then,now)};
        return page;
    }
    page.books = notebooks(db);
    if (query.suggestFor > 0) {
        page.suggested = suggestion(db,query.suggestFor,page.books);
        return page;
    }
    if (query.text.empty()) titles(db,query,page);
    else {
        if (query.scope != Scope::body) search(db,query,page,0,progress);
        if (query.scope != Scope::titles) search(db,query,page,1,progress);
        std::ranges::sort(page.hits,{},&Hit::cursor);
    }
    const unsigned limit = query.text.empty() ? pageSize(query) : searchSize;
    if (page.hits.size() > limit) {
        page.more = true;
        page.hits.resize(limit);
    }
    if (!query.text.empty() && query.mode != SearchMode::literal) snippets(db,query,page);
    if (query.details) details(db,page);
    if (query.counts) counts(db,page);
    return page;
}
}
