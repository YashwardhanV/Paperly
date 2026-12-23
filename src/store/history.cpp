#include "history.h"
#include "document_store.h"
#include "note_store.h"
#include "sqlite.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <unordered_map>

namespace paperly {
namespace {
using sql::Statement;

void number(std::string& out, std::int64_t value) {
    out += std::to_string(value);
    out.push_back(':');
}

class Payload {
public:
    explicit Payload(std::string data) : data_(std::move(data)) {}
    bool more() const { return offset_ < data_.size(); }

    std::int64_t number() {
        if (!more()) throw StoreError(StoreProblem::invalid);
        const char* start = data_.c_str() + offset_;
        char* end{};
        errno = 0;
        const auto value = std::strtoll(start, &end, 10);
        if (errno || end == start || *end != ':') throw StoreError(StoreProblem::invalid);
        offset_ = static_cast<std::size_t>(end - data_.c_str()) + 1;
        return value;
    }

    int position() {
        const auto value = number();
        if (value < 0 || value > std::numeric_limits<int>::max()) throw StoreError(StoreProblem::invalid);
        return static_cast<int>(value);
    }

    std::string string() {
        const auto size = static_cast<std::size_t>(position());
        if (size > data_.size() - offset_) throw StoreError(StoreProblem::invalid);
        auto result = data_.substr(offset_, size);
        offset_ += size;
        return result;
    }

private:
    std::string data_;
    std::size_t offset_{};
};

std::string encodeBlocks(const Note& note) {
    std::string data;
    for (const auto id : note.blocks) number(data, id);
    return data;
}

std::string encodeSpans(const Note& note) {
    std::string data;
    for (const auto& span : note.spans) {
        number(data, span.start);
        number(data, span.end);
        number(data, static_cast<int>(span.kind));
        number(data, static_cast<std::int64_t>(span.value.size()));
        data += span.value;
    }
    return data;
}
}

std::vector<RevisionInfo> listRevisions(sqlite3* db, NoteId note) {
    Statement query(db, "SELECT id,revision,created_utc,title,length(body_utf8) FROM revisions WHERE note_id=? ORDER BY revision DESC");
    query.bind(1, note);
    std::vector<RevisionInfo> result;
    while (query.next()) result.push_back({query.number(0), query.number(1), query.string(2), query.string(3), query.number(4)});
    return result;
}

bool loadRevision(sqlite3* db, NoteId note, std::int64_t revisionId, Note& result) {
    Statement query(db, R"sql(
        SELECT r.revision,n.client_draft_id,r.title,r.body_utf8,r.caret_u16,r.first_visible_u16,
               r.legacy_first_visible_line,r.block_ids,r.spans,r.appearance,r.source,r.styles,r.manual_title,r.annotations,n.notebook_id,r.review
        FROM revisions r JOIN notes n ON r.note_id=n.id WHERE r.note_id=? AND r.id=? AND n.deleted_utc IS NULL
    )sql");
    query.bind(1, note);
    query.bind(2, revisionId);
    if (!query.next()) return false;
    result = Note{note, query.number(0), query.string(1), query.string(3), query.string(2),
                  static_cast<int>(query.number(4)), static_cast<int>(query.number(6)),
                  static_cast<int>(query.number(5))};
    result.appearance = decodeAppearance(query.string(9));
    result.source = query.string(10);
    validateSource(result.source);
    result.manualTitle = query.string(12);
    result.notebook = query.number(14);
    Payload marks(query.string(13));
    while (marks.more()) {
        Annotation a;
        a.at = marks.position() - 1;
        a.question = marks.position() != 0;
        a.label = marks.string();
        const int count = marks.position();
        if (count > 96) throw StoreError(StoreProblem::invalid);
        for (int i = 0; i < count; ++i) a.context.push_back(static_cast<char16_t>(marks.position()));
        result.annotations.push_back(std::move(a));
    }
    // One record per question, in order. Empty before v6: the save then matches questions by prompt.
    Payload review(query.string(15));
    if (review.more()) for (auto& a : result.annotations) {
        if (!a.question) continue;
        auto& s = a.review;
        s.key = review.number();
        s.reviews = review.position();
        s.lapses = review.position();
        s.interval = review.position() / 1000.0;
        s.ease = review.position() / 1000.0;
        s.due = review.string();
        validateReview(s);
    }
    if (review.more()) throw StoreError(StoreProblem::invalid);
    Payload blocks(query.string(7));
    while (blocks.more()) result.blocks.push_back(blocks.number());
    const auto styles = query.string(11);
    if (!styles.empty() && styles.size() != result.blocks.size() * 3) throw StoreError(StoreProblem::invalid);
    // Pre-v4 revisions contain only plain paragraphs, even if today's blocks are styled.
    if (styles.empty()) result.styles.resize(result.blocks.size());
    for (std::size_t i = 0; i < styles.size(); i += 3) {
        if (styles[i] < '0' || styles[i] > '0' + lastRoleCode || styles[i+1] < '0' || styles[i+1] > '3' ||
            styles[i+2] < '0' || styles[i+2] > '6') throw StoreError(StoreProblem::invalid);
        result.styles.push_back(styleFrom(styles[i]-'0', static_cast<Alignment>(styles[i+1]-'0'), styles[i+2]-'0'));
    }
    Payload spans(query.string(8));
    while (spans.more()) {
        const int from = spans.position();
        const int to = spans.position();
        const int kind = spans.position();
        if (kind > 3 || from >= to) throw StoreError(StoreProblem::invalid);
        result.spans.push_back({from, to, static_cast<SpanKind>(kind), spans.string()});
    }
    return true;
}

void checkpointNote(sqlite3* db, NoteId noteId, bool safety) {
    if (!safety) {
        Statement recent(db, "SELECT 1 FROM revisions WHERE note_id=? AND created_utc >= datetime('now','-5 minutes') LIMIT 1");
        recent.bind(1, noteId);
        if (recent.next()) return;
    }
    Note note;
    if (!loadNote(db, noteId, note)) throw StoreError(StoreProblem::conflict);
    Statement insert(db, R"sql(
        INSERT INTO revisions (note_id,revision,safety,title,body_utf8,caret_u16,first_visible_u16,
                               legacy_first_visible_line,block_ids,spans,appearance,source,styles,manual_title,annotations,review)
        VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)
        ON CONFLICT(note_id,revision) DO UPDATE SET safety=max(revisions.safety,excluded.safety)
    )sql");
    insert.bind(1, note.id);
    insert.bind(2, note.revision);
    insert.bind(3, safety);
    insert.bind(4, note.title);
    insert.bind(5, note.body);
    insert.bind(6, note.caret);
    insert.bind(7, note.firstVisible);
    insert.bind(8, note.firstLine);
    insert.bind(9, encodeBlocks(note));
    insert.bind(10, encodeSpans(note));
    insert.bind(11, encodeAppearance(note.appearance));
    insert.bind(12, note.source);
    std::string styles;
    for (const auto& style : note.styles) {
        styles.push_back(static_cast<char>('0' + roleCode(style)));
        styles.push_back(static_cast<char>('0' + static_cast<int>(style.alignment)));
        styles.push_back(static_cast<char>('0' + style.depth));
    }
    insert.bind(13, styles);
    insert.bind(14, note.manualTitle);
    std::string marks;
    for (const auto& a : note.annotations) {
        number(marks, a.at + 1);
        number(marks, a.question);
        number(marks, static_cast<std::int64_t>(a.label.size()));
        marks += a.label;
        number(marks, static_cast<std::int64_t>(a.context.size()));
        for (const auto c : a.context) number(marks, c);
    }
    insert.bind(15, marks);
    std::string review;
    for (const auto& a : note.annotations) {
        if (!a.question) continue;
        number(review, a.review.key);
        number(review, a.review.reviews);
        number(review, a.review.lapses);
        number(review, std::llround(a.review.interval * 1000));
        number(review, std::llround(a.review.ease * 1000));
        number(review, static_cast<std::int64_t>(a.review.due.size()));
        review += a.review.due;
    }
    insert.bind(16, review);
    insert.next();

    Statement prune(db, R"sql(
        DELETE FROM revisions WHERE id IN (
            SELECT id FROM revisions WHERE note_id=? ORDER BY revision DESC LIMIT -1 OFFSET 20
        )
    )sql");
    prune.bind(1, note.id);
    prune.next();
    sql::execute(db, R"sql(
        DELETE FROM revisions WHERE id IN (
            SELECT id FROM (
                SELECT id, SUM(length(CAST(body_utf8 AS BLOB)) + length(CAST(block_ids AS BLOB)) +
                               length(CAST(spans AS BLOB)) + length(CAST(title AS BLOB)) + length(styles) + length(CAST(annotations AS BLOB)) + length(review) +
                               coalesce(length(CAST(manual_title AS BLOB)),0) +
                               length(CAST(source AS BLOB)) + length(CAST(appearance AS BLOB))) OVER (
                    ORDER BY safety DESC,id DESC
                ) AS bytes
                FROM revisions
            ) WHERE bytes > 104857600 AND id <> COALESCE((SELECT max(id) FROM revisions WHERE safety),0)
        )
    )sql");
}

void rememberBatch(sqlite3* db, const std::string& batch, const Note& sent, const Note& saved) {
    std::string data;
    for (std::size_t i = 0; i < sent.blocks.size(); ++i) {
        if (sent.blocks[i] == saved.blocks[i]) continue;
        number(data, sent.blocks[i]);
        number(data, saved.blocks[i]);
    }
    Statement insert(db, "INSERT INTO batch_receipts(note_id,batch_id,revision,mapping) VALUES(?,?,?,?)");
    insert.bind(1, saved.id);
    insert.bind(2, batch);
    insert.bind(3, saved.revision);
    insert.bind(4, data);
    insert.next();
    Statement prune(db, R"sql(
        DELETE FROM batch_receipts WHERE note_id=? AND revision < ?
    )sql");
    prune.bind(1, saved.id);
    prune.bind(2, saved.revision - 31);
    prune.next();
}

bool replayBatch(sqlite3* db, const std::string& batch, Note& saved) {
    Statement receipt(db, "SELECT revision,mapping FROM batch_receipts WHERE note_id=? AND batch_id=?");
    receipt.bind(1, saved.id);
    receipt.bind(2, batch);
    if (!receipt.next()) return false;
    saved.revision = receipt.number(0);
    Payload payload(receipt.string(1));
    std::unordered_map<BlockId, BlockId> mapping;
    while (payload.more()) {
        const auto temporary = payload.number();
        mapping.emplace(temporary, payload.number());
    }
    for (auto& block : saved.blocks) {
        const auto found = mapping.find(block);
        if (found != mapping.end()) block = found->second;
    }
    return true;
}
}
