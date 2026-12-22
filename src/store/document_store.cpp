#include "document_store.h"
#include "sqlite.h"

#include <algorithm>
#include <array>
#include <climits>
#include <string_view>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace paperly {
namespace {
using sql::Statement;

constexpr std::int64_t blockSpacing = 1024;

constexpr std::array<std::string_view, 8> roles{"paragraph","heading1","heading2","heading3","list","quote","code","task"};
constexpr std::array<std::string_view, 4> alignments{"start","center","end","justify"};

const std::string doneAttribute = R"({"done":true})";

void checkStyle(BlockStyle style) {
    if (static_cast<std::size_t>(style.role) >= roles.size() ||
        static_cast<std::size_t>(style.alignment) >= alignments.size() ||
        style.depth < 0 || style.depth > 6 || (style.depth && !nests(style.role)) ||
        (style.done && style.role != Role::task))
        throw StoreError(StoreProblem::invalid);
}

struct Paragraph {
    std::int64_t id{};
    std::int64_t key{};
    std::string text;
    int length{};
    BlockStyle style{};
};

struct Anchor {
    std::int64_t block{};
    int offset{};
};

int utf16Offset(const std::string& text, int limit = std::numeric_limits<int>::max()) {
    int offset{};
    std::size_t index{};
    while (index < text.size()) {
        const auto lead = static_cast<unsigned char>(text[index++]);
        unsigned continuation{};
        unsigned scalar = lead;
        unsigned minimum{};
        if (lead >= 0xc2 && lead <= 0xdf) {
            continuation = 1;
            scalar = lead & 0x1f;
            minimum = 0x80;
        } else if (lead >= 0xe0 && lead <= 0xef) {
            continuation = 2;
            scalar = lead & 0x0f;
            minimum = 0x800;
        } else if (lead >= 0xf0 && lead <= 0xf4) {
            continuation = 3;
            scalar = lead & 0x07;
            minimum = 0x10000;
        } else if (lead >= 0x80) {
            throw StoreError(StoreProblem::invalid);
        }
        if (continuation > text.size() - index) throw StoreError(StoreProblem::invalid);
        for (unsigned byteIndex = 0; byteIndex < continuation; ++byteIndex) {
            const auto byte = static_cast<unsigned char>(text[index++]);
            if ((byte & 0xc0) != 0x80) throw StoreError(StoreProblem::invalid);
            scalar = (scalar << 6) | (byte & 0x3f);
        }
        if (scalar < minimum || scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff)) {
            throw StoreError(StoreProblem::invalid);
        }
        const int width = scalar >= 0x10000 ? 2 : 1;
        if (width > limit - offset) break;
        offset += width;
    }
    return offset;
}

int paragraphLength(const std::string& text) {
    // One stored row must project to exactly one Rich Edit paragraph.
    if (text.find_first_of("\r\n\0", 0, 3) != std::string::npos) throw StoreError(StoreProblem::invalid);
    return utf16Offset(text);
}

std::vector<Paragraph> splitBody(const std::string& body) {
    if (body.size() >= static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw StoreError(StoreProblem::invalid);
    }
    std::vector<Paragraph> blocks;
    std::size_t start{};
    for (;;) {
        const auto newline = body.find('\n', start);
        const auto end = newline == std::string::npos ? body.size() : newline;
        auto text = body.substr(start, end - start);
        const int length = paragraphLength(text);
        blocks.push_back({0, 0, std::move(text), length});
        if (newline == std::string::npos) return blocks;
        start = newline + 1;
    }
}

std::vector<Paragraph> readBlocks(sqlite3* db, NoteId id) {
    Statement read(db, "SELECT id,sort_key,text_utf8,kind,align,depth,kind='task' AND attr_json=? "
                       "FROM blocks WHERE note_id=? ORDER BY sort_key,id");
    read.bind(1, doneAttribute);
    read.bind(2, id);
    std::vector<Paragraph> blocks;
    while (read.next()) {
        const auto role = std::ranges::find(roles, read.string(3)) - roles.begin();
        const auto align = std::ranges::find(alignments, read.string(4)) - alignments.begin();
        BlockStyle style{static_cast<Role>(role), static_cast<Alignment>(align), static_cast<int>(read.number(5)),
                         read.number(6) != 0};
        checkStyle(style);
        blocks.push_back({read.number(0), read.number(1), read.string(2), 0, style});
    }
    return blocks;
}

Anchor anchorAt(const std::vector<Paragraph>& blocks, int offset) {
    offset = std::max(0, offset);
    for (const auto& block : blocks) {
        if (offset <= block.length || &block == &blocks.back()) {
            return {block.id, utf16Offset(block.text, std::min(offset, block.length))};
        }
        offset -= block.length + 1;
    }
    throw StoreError(StoreProblem::invalid);
}

void assignSortKeys(std::vector<Paragraph>& blocks) {
    std::int64_t previous{};
    std::size_t index{};
    while (index < blocks.size()) {
        if (blocks[index].key) {
            previous = blocks[index++].key;
            continue;
        }
        const auto start = index;
        while (index < blocks.size() && !blocks[index].key) ++index;
        const auto next = index < blocks.size() ? blocks[index].key : std::numeric_limits<std::int64_t>::max();
        const auto gap = (next - previous) / static_cast<std::int64_t>(index - start + 1);
        if (gap <= 0) {
            std::int64_t key{};
            for (auto& block : blocks) {
                key += blockSpacing;
                block.key = key;
            }
            return;
        }
        const auto step = std::min(gap, blockSpacing);
        for (auto current = start; current < index; ++current) {
            previous += step;
            blocks[current].key = previous;
        }
    }
}

std::vector<std::size_t> matchBlocks(const Note& note, const std::vector<Paragraph>& previous,
                                     const std::vector<Paragraph>& blocks) {
    std::vector<std::size_t> inherited(blocks.size(), previous.size());
    if (!note.blocks.empty()) {
        if (note.blocks.size() != blocks.size()) throw StoreError(StoreProblem::invalid);
        std::unordered_map<BlockId, std::size_t> existing;
        for (std::size_t i = 0; i < previous.size(); ++i) existing.emplace(previous[i].id, i);
        std::unordered_set<BlockId> seen;
        for (std::size_t i = 0; i < blocks.size(); ++i) {
            if (!note.blocks[i] || !seen.insert(note.blocks[i]).second) throw StoreError(StoreProblem::invalid);
            const auto found = existing.find(note.blocks[i]);
            if (found != existing.end()) inherited[i] = found->second;
        }
    } else {
        const auto common = std::min(previous.size(), blocks.size());
        std::size_t prefix{}, suffix{};
        while (prefix < common && previous[prefix].text == blocks[prefix].text) ++prefix;
        while (prefix + suffix < common &&
               previous[previous.size() - suffix - 1].text == blocks[blocks.size() - suffix - 1].text) ++suffix;
        for (std::size_t i = 0; i < common - suffix; ++i) inherited[i] = i;
        for (std::size_t i = 1; i <= suffix; ++i) inherited[blocks.size() - i] = previous.size() - i;
    }
    return inherited;
}

void saveSpans(sqlite3* db, const Note& note, const std::vector<Paragraph>& blocks) {
    Statement remove(db, "DELETE FROM spans WHERE block_id IN (SELECT id FROM blocks WHERE note_id=?)");
    remove.bind(1, note.id);
    remove.next();
    if (note.spans.empty()) return;
    std::vector<int> starts;
    int end{};
    for (const auto& block : blocks) {
        starts.push_back(end);
        end += block.length + 1;
    }
    Statement insert(db, "INSERT INTO spans(block_id,from_u16,to_u16,kind,value) VALUES(?,?,?,?,?)");
    for (const auto& span : note.spans) {
        if (span.start < 0 || span.end <= span.start || span.end >= end) throw StoreError(StoreProblem::invalid);
        auto index = static_cast<std::size_t>(std::upper_bound(starts.begin(), starts.end(), span.start) - starts.begin() - 1);
        for (; index < blocks.size() && starts[index] < span.end; ++index) {
            const auto& block = blocks[index];
            const int start = std::max(0, span.start - starts[index]);
            const int finish = std::min(block.length, span.end - starts[index]);
            if (start >= finish) continue;
            if (utf16Offset(block.text, start) != start || utf16Offset(block.text, finish) != finish) {
                throw StoreError(StoreProblem::invalid);
            }
            insert.bind(1, block.id);
            insert.bind(2, start);
            insert.bind(3, finish);
            insert.bind(4, static_cast<int>(span.kind));
            insert.bind(5, span.value);
            insert.next();
            insert.reset();
        }
    }
}
}

// Four ASCII digits (body face, ink, paper, title), then the original UTF-8 family.
std::optional<Appearance> decodeAppearance(const std::string& token) {
    if (token.empty()) return {};
    if (token.size() < 4 || token.size() > 132 || token.find_first_not_of("0123") < 4 ||
        token[2] > '1' || token[3] > '1' || paragraphLength(token.substr(4)) > 31 ||
        (token[0] == '3' && token.size() == 4)) throw StoreError(StoreProblem::invalid);
    return Appearance{static_cast<Face>(token[0]-'0'), static_cast<Ink>(token[1]-'0'),
                      token[2]=='1', token[3]=='1', token.substr(4)};
}

std::string encodeAppearance(const std::optional<Appearance>& value) {
    if (!value) return {};
    const std::string token = std::to_string(static_cast<int>(value->face)) + std::to_string(static_cast<int>(value->ink))
        + (value->ruled ? "1" : "0") + (value->cursive ? "1" : "0") + value->family;
    if (decodeAppearance(token) != value) throw StoreError(StoreProblem::invalid);
    return token;
}

void validateReview(const ReviewState& s) {
    if (s.key < 0 || !(s.interval >= 0 && s.interval <= 36500) || !(s.ease >= 1.3 && s.ease <= 3.0) || s.reviews < 0 ||
        s.lapses < 0 || s.lapses > s.reviews || s.due.empty() != (s.reviews == 0) || (!s.due.empty() && s.due.size() != 19))
        throw StoreError(StoreProblem::invalid);
}

ReviewState readReview(sql::Statement& row, int first) {
    ReviewState s{row.number(first), row.string(first + 1), row.real(first + 2), row.real(first + 3),
                  static_cast<int>(row.number(first + 4)), static_cast<int>(row.number(first + 5))};
    validateReview(s);
    return s;
}

void bindReview(sql::Statement& row, int first, const ReviewState& s) {
    validateReview(s);
    row.bind(first, s.key);
    if (s.due.empty()) row.bindNull(first + 1);
    else row.bind(first + 1, s.due);
    row.bindReal(first + 2, s.interval);
    row.bindReal(first + 3, s.ease);
    row.bind(first + 4, s.reviews);
    row.bind(first + 5, s.lapses);
}

std::int64_t newReviewKey() {
    std::int64_t key{};
    sqlite3_randomness(static_cast<int>(sizeof(key)), &key);
    return (key & 0x3fffffffffffffff) | 1;
}

void validateSource(const std::string& source) {
    if (paragraphLength(source) > 2048) throw StoreError(StoreProblem::invalid);
}

void loadDocument(sqlite3* db, Note& note) {
    Statement metadata(db, "SELECT appearance,source,notebook_id,manual_title FROM notes WHERE id=?");
    metadata.bind(1, note.id);
    if (!metadata.next()) throw StoreError(StoreProblem::invalid);
    note.appearance = decodeAppearance(metadata.string(0));
    note.source = metadata.string(1);
    validateSource(note.source);
    note.notebook = metadata.number(2);
    note.manualTitle = metadata.string(3);
    if (paragraphLength(note.manualTitle) > 256) throw StoreError(StoreProblem::invalid);
    paragraphLength(note.title);
    Statement view(db, "SELECT caret_block,caret_u16,first_visible_block,first_visible_u16,legacy_first_visible_line "
                       "FROM view_state WHERE note_id=?");
    view.bind(1, note.id);
    if (!view.next()) throw StoreError(StoreProblem::invalid);
    note.firstLine = static_cast<int>(view.number(4));
    note.firstVisible = -1;

    const auto blocks = readBlocks(db, note.id);
    if (blocks.empty()) throw StoreError(StoreProblem::invalid);
    Statement spans(db, R"sql(
        SELECT b.id,s.from_u16,s.to_u16,s.kind,s.value FROM blocks b JOIN spans s ON s.block_id=b.id
        WHERE b.note_id=? ORDER BY b.sort_key,b.id,s.from_u16,s.id
    )sql");
    spans.bind(1, note.id);
    bool hasSpan = spans.next();
    note.body.clear();
    note.blocks.clear();
    note.spans.clear();
    note.styles.clear();
    std::int64_t start{};
    bool hasCaret{};
    std::unordered_map<BlockId, int> starts;
    starts.reserve(blocks.size());
    for (const auto& block : blocks) {
        if (block.id <= 0) throw StoreError(StoreProblem::invalid);
        starts.emplace(block.id, static_cast<int>(start));
        const int length = paragraphLength(block.text);
        if (start + length >= std::numeric_limits<int>::max()) throw StoreError(StoreProblem::invalid);
        if (block.id == view.number(0)) {
            const auto offset = view.number(1);
            if (offset < 0 || offset > length) throw StoreError(StoreProblem::invalid);
            note.caret = static_cast<int>(start) + utf16Offset(block.text, static_cast<int>(offset));
            hasCaret = true;
        }
        if (block.id == view.number(2)) {
            const auto offset = view.number(3);
            if (offset < 0 || offset > length) throw StoreError(StoreProblem::invalid);
            note.firstVisible = static_cast<int>(start) + utf16Offset(block.text, static_cast<int>(offset));
        }
        if (&block != &blocks.front()) note.body.push_back('\n');
        note.body.append(block.text);
        note.blocks.push_back(block.id);
        note.styles.push_back(block.style);
        while (hasSpan && spans.number(0) == block.id) {
            const auto from = spans.number(1);
            const auto to = spans.number(2);
            const auto kind = spans.number(3);
            if (from < 0 || to <= from || to > length || kind < 0 || kind > 3 ||
                utf16Offset(block.text, static_cast<int>(from)) != from ||
                utf16Offset(block.text, static_cast<int>(to)) != to) throw StoreError(StoreProblem::invalid);
            note.spans.push_back({static_cast<int>(start + from), static_cast<int>(start + to),
                                  static_cast<SpanKind>(kind), spans.string(4)});
            hasSpan = spans.next();
        }
        start += length + 1;
    }
    note.annotations.clear();
    Statement marks(db, R"sql(
        SELECT a.block_id,a.at_u16,a.question,a.label,a.detached_context,b.text_utf8,
               a.review_key,a.due_utc,a.interval_days,a.ease,a.reviews,a.lapses
        FROM anchors a LEFT JOIN blocks b ON b.id=a.block_id AND b.note_id=a.note_id
        WHERE a.note_id=? ORDER BY a.ordinal
    )sql");
    marks.bind(1, note.id);
    while (marks.next()) {
        Annotation a{-1, marks.number(2) != 0, marks.string(3), marks.units(4)};
        if (paragraphLength(a.label) > 512 || (a.question && a.label.empty()) || a.context.size() > 96)
            throw StoreError(StoreProblem::invalid);
        if (a.question) a.review = readReview(marks, 6);
        if (!marks.isNull(0)) {
            const auto offset = marks.number(1);
            const auto found = starts.find(marks.number(0));
            if (found == starts.end() || offset < 0 || offset > INT_MAX ||
                utf16Offset(marks.string(5), static_cast<int>(offset)) != offset)
                throw StoreError(StoreProblem::invalid);
            a.at = found->second + static_cast<int>(offset);
        }
        note.annotations.push_back(std::move(a));
    }
    if (!hasCaret || (!view.isNull(2) && note.firstVisible < 0)) throw StoreError(StoreProblem::invalid);
}

void verifyDocuments(sqlite3* db) {
    Statement defaults(db, "SELECT appearance,title FROM notebooks");
    while (defaults.next()) {
        if (!decodeAppearance(defaults.string(0)) || paragraphLength(defaults.string(1)) > 256) throw StoreError(StoreProblem::invalid);
    }
    Statement missingIdentity(db, R"sql(
        SELECT 1 FROM blocks b LEFT JOIN block_identities i ON i.id=b.id AND i.note_id=b.note_id
        WHERE i.id IS NULL LIMIT 1
    )sql");
    if (missingIdentity.next()) throw StoreError(StoreProblem::invalid);

    // SQLite checks cannot detect missing child rows or invalid editor offsets.
    // Use the actual decoder and keep only one note in memory at a time.
    Statement notes(db, "SELECT id,derived_title FROM notes");
    while (notes.next()) {
        Note note;
        note.id = notes.number(0);
        if (note.id <= 0) throw StoreError(StoreProblem::invalid);
        note.title = notes.string(1);
        loadDocument(db, note);
    }
}

namespace {
// A save carries the question list the editor or a revision holds, which can be older than a
// grade written since. The state with more reviews wins, so no save takes a review back.
// Questions without a key (revisions from before v6) take the row with the same prompt.
void keepReviews(sqlite3* db, Note& note) {
    std::vector<std::pair<std::string, ReviewState>> stored;
    Statement read(db, "SELECT label,review_key,due_utc,interval_days,ease,reviews,lapses FROM anchors "
                       "WHERE note_id=? AND question=1 ORDER BY ordinal");
    read.bind(1, note.id);
    while (read.next()) stored.emplace_back(read.string(0), readReview(read, 1));
    std::unordered_set<std::int64_t> used;
    for (auto& a : note.annotations)
        if (a.question && a.review.key && !used.insert(a.review.key).second) a.review = {};
    for (auto& a : note.annotations) {
        if (!a.question) continue;
        const auto found = std::ranges::find_if(stored, [&](const auto& s) {
            return a.review.key ? s.second.key == a.review.key : s.first == a.label && !used.contains(s.second.key);
        });
        if (found != stored.end() && (!a.review.key || found->second.reviews > a.review.reviews)) a.review = found->second;
        if (!a.review.key) a.review.key = newReviewKey();
        used.insert(a.review.key);
    }
}

void writeView(sqlite3* db, const Note& note, const std::vector<Paragraph>& blocks) {
    const auto caret = anchorAt(blocks, note.caret);
    Statement view(db, R"sql(
        INSERT INTO view_state(note_id,caret_block,caret_u16,first_visible_block,first_visible_u16,legacy_first_visible_line)
        VALUES(?,?,?,?,?,?) ON CONFLICT(note_id) DO UPDATE SET
            caret_block=excluded.caret_block, caret_u16=excluded.caret_u16,
            first_visible_block=excluded.first_visible_block, first_visible_u16=excluded.first_visible_u16,
            legacy_first_visible_line=excluded.legacy_first_visible_line
    )sql");
    view.bind(1, note.id);
    view.bind(2, caret.block);
    view.bind(3, caret.offset);
    if (note.firstVisible >= 0) {
        const auto visible = anchorAt(blocks, note.firstVisible);
        view.bind(4, visible.block);
        view.bind(5, visible.offset);
        view.bindNull(6);
    } else {
        view.bindNull(4);
        view.bindNull(5);
        view.bind(6, note.firstLine);
    }
    view.next();
}
}

void saveView(sqlite3* db, const Note& view) {
    sql::Transaction transaction(db);
    // Preserve resume order, but keep content history and replay tokens untouched.
    Statement touch(db, R"sql(
        UPDATE notes SET activity=(SELECT MAX(activity) FROM notes)+1
        WHERE id=? AND client_draft_id=? AND rev=? AND deleted_utc IS NULL
    )sql");
    touch.bind(1, view.id);
    touch.bind(2, view.draft);
    touch.bind(3, view.revision);
    touch.next();
    if (sqlite3_changes(db) != 1) throw StoreError(StoreProblem::conflict);
    auto blocks = readBlocks(db, view.id);
    for (auto& block : blocks) block.length = paragraphLength(block.text);
    writeView(db, view, blocks);
    transaction.commit();
}

void saveDocument(sqlite3* db, Note& note) {
    paragraphLength(note.title);
    if (paragraphLength(note.manualTitle) > 256) throw StoreError(StoreProblem::invalid);
    const auto previous = readBlocks(db, note.id);
    auto blocks = splitBody(note.body);
    const auto inherited = matchBlocks(note, previous, blocks);
    validateSource(note.source);
    Statement metadata(db, "UPDATE notes SET appearance=?,source=? WHERE id=?");
    metadata.bind(1, encodeAppearance(note.appearance));
    metadata.bind(2, note.source);
    metadata.bind(3, note.id);
    metadata.next();
    if (!note.styles.empty() && note.styles.size() != blocks.size() && !note.blocks.empty())
        throw StoreError(StoreProblem::invalid);
    std::vector<bool> reused(previous.size());
    bool reordered{};
    std::int64_t lastKey{};
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        if (inherited[i] == previous.size()) {
            if (!note.blocks.empty()) blocks[i].id = std::max<BlockId>(0, note.blocks[i]);
            continue;
        }
        const auto& old = previous[inherited[i]];
        blocks[i].id = old.id;
        blocks[i].key = old.key;
        reordered = reordered || old.key <= lastKey;
        lastKey = old.key;
        reused[inherited[i]] = true;
    }
    if (reordered) for (auto& block : blocks) block.key = 0;
    assignSortKeys(blocks);

    Statement insert(db, "INSERT INTO blocks(note_id,sort_key,text_utf8) VALUES(?,?,?)");
    Statement identify(db, "INSERT INTO block_identities(id,note_id) VALUES(?,?)");
    Statement revive(db, "INSERT INTO blocks(id,note_id,sort_key,text_utf8) "
                         "SELECT id,note_id,?,? FROM block_identities WHERE id=? AND note_id=?");
    Statement update(db, "UPDATE blocks SET sort_key=?,text_utf8=? WHERE id=?");
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        auto& block = blocks[i];
        if (!block.id) {
            insert.bind(1, note.id);
            insert.bind(2, block.key);
            insert.bind(3, block.text);
            insert.next();
            block.id = sqlite3_last_insert_rowid(db);
            insert.reset();
            identify.bind(1, block.id);
            identify.bind(2, note.id);
            identify.next();
            identify.reset();
        } else if (inherited[i] == previous.size()) {
            revive.bind(1, block.key);
            revive.bind(2, block.text);
            revive.bind(3, block.id);
            revive.bind(4, note.id);
            revive.next();
            if (sqlite3_changes(db) != 1) throw StoreError(StoreProblem::conflict);
            revive.reset();
        } else {
            const auto& old = previous[inherited[i]];
            if (block.key == old.key && block.text == old.text) continue;
            update.bind(1, block.key);
            update.bind(2, block.text);
            update.bind(3, block.id);
            update.next();
            update.reset();
        }
    }

    Statement style(db, "UPDATE blocks SET kind=?,align=?,depth=?,attr_json=? WHERE id=?");
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        const auto prior = inherited[i] == previous.size() ? BlockStyle{} : previous[inherited[i]].style;
        const auto next = note.styles.size() == blocks.size() ? note.styles[i] : prior;
        if (prior == next) continue;
        checkStyle(next);
        style.bind(1, std::string(roles[static_cast<std::size_t>(next.role)]));
        style.bind(2, std::string(alignments[static_cast<std::size_t>(next.alignment)]));
        style.bind(3, next.depth);
        style.bind(4, next.done ? doneAttribute : std::string("{}"));
        style.bind(5, blocks[i].id);
        style.next();
        style.reset();
    }
    writeView(db, note, blocks);

    Statement remove(db, "DELETE FROM blocks WHERE id=?");
    for (std::size_t i = 0; i < previous.size(); ++i) {
        if (reused[i]) continue;
        remove.bind(1, previous[i].id);
        remove.next();
        remove.reset();
    }
    saveSpans(db, note, blocks);
    keepReviews(db, note);
    Statement clear(db, "DELETE FROM anchors WHERE note_id=?");
    clear.bind(1, note.id);
    clear.next();
    if (!note.annotations.empty()) {
        Statement add(db, "INSERT INTO anchors(note_id,ordinal,block_id,at_u16,question,label,detached_context,"
                          "review_key,due_utc,interval_days,ease,reviews,lapses) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)");
        std::vector<int> starts;
        int end{};
        for (const auto& block : blocks) {
            starts.push_back(end);
            end += block.length + 1;
        }
        int ordinal{};
        for (const auto& a : note.annotations) {
            if (a.at < -1 || a.at >= end || paragraphLength(a.label) > 512 ||
                (a.question && a.label.empty()) || a.context.size() > 96) throw StoreError(StoreProblem::invalid);
            add.bind(1, note.id);
            add.bind(2, ordinal++);
            if (a.at < 0) {
                add.bindNull(3);
                add.bind(4, 0);
            } else {
                const auto i = std::upper_bound(starts.begin(), starts.end(), a.at) - starts.begin() - 1;
                const int offset = a.at - starts[i];
                if (utf16Offset(blocks[i].text, offset) != offset) throw StoreError(StoreProblem::invalid);
                add.bind(3, blocks[i].id);
                add.bind(4, offset);
            }
            add.bind(5, a.question);
            add.bind(6, a.label);
            add.bind(7, a.context);
            bindReview(add, 8, a.question ? a.review : ReviewState{});
            add.next();
            add.reset();
        }
    }
    note.blocks.clear();
    for (const auto& block : blocks) note.blocks.push_back(block.id);
}
}
