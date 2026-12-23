// U6 Version history: an earlier version against the note as it is now.
#include "compare.h"
#include "library.h"
#include "store.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <random>
#include <stdexcept>

using namespace paperly;

namespace {
void check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

Note note(const std::vector<std::pair<BlockId, std::string>>& lines) {
    Note n;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i) n.body += '\n';
        n.body += lines[i].second;
        n.blocks.push_back(lines[i].first);
    }
    n.styles.resize(lines.size());
    return n;
}

// The page with its marks spelled out: [-removed-], {+added+} and <other>.
std::u16string shown(const Comparison& c) {
    std::u16string out;
    std::size_t at{};
    for (const auto& m : c.marks) {
        out += c.page.text.substr(at, static_cast<std::size_t>(m.start) - at);
        const auto text = c.page.text.substr(static_cast<std::size_t>(m.start), static_cast<std::size_t>(m.end - m.start));
        out += m.kind == Mark::added ? u"{+" + text + u"+}" : m.kind == Mark::removed ? u"[-" + text + u"-]" : u"<" + text + u">";
        at = static_cast<std::size_t>(m.end);
    }
    return out + c.page.text.substr(at);
}

void reads(const Comparison& c, const std::u16string& expected, const std::string& label) {
    if (shown(c) == expected) return;
    std::string have;
    for (const auto unit : shown(c)) have += unit < 0x80 ? static_cast<char>(unit) : '?';
    throw std::runtime_error(label + ": " + have);
}

void paragraphs() {
    const auto base = note({{1, "Title"}, {2, "one two three"}, {3, "last"}});
    auto c = compareNotes(base, base);
    check(c.same() && c.marks.empty() && c.page.styles.size() == 3, "same");
    c = compareNotes(base, note({{1, "Title"}, {2, "one 2 three four"}, {3, "last"}}));
    reads(c, u"Title\none [-two-]{+2+} three{+ four+}\nlast", "words");
    check(c.edited == 1 && !c.added && !c.removed, "one edited");
    c = compareNotes(base, note({{1, "Title"}, {9, "new"}, {2, "one two three"}, {3, "last"}, {10, ""}}));
    reads(c, u"Title\n{+new+}\none two three\nlast\n{+\u00b6+}", "added");
    check(c.added == 2 && !c.edited, "two added");
    c = compareNotes(base, note({{3, "last"}}));
    reads(c, u"[-Title\none two three-]\nlast", "removed paragraphs are one mark");
    check(c.removed == 2, "two removed");
    // The same paragraph with nothing left of it: the old one and the new one, not scattered words.
    c = compareNotes(base, note({{1, "Title"}, {2, "completely different words here"}, {3, "last"}}));
    reads(c, u"Title\n[-one two three-]\n{+completely different words here+}\nlast", "rewritten");
    check(c.edited == 1 && !c.added && !c.removed, "rewritten counts once");
    c = compareNotes(base, note({{1, "Title"}, {2, ""}, {3, "last"}}));
    reads(c, u"Title\n[-one two three-]\nlast", "emptied");
    // A paragraph that moved is removed in one place and added in the other.
    c = compareNotes(note({{1, "a"}, {2, "b"}, {3, "c"}, {4, "d"}}), note({{4, "d"}, {1, "a"}, {2, "b"}, {3, "c"}}));
    reads(c, u"{+d+}\na\nb\nc\n[-d-]", "moved");
    // Text that was pasted again has new ids; versions from before v4 have none.
    c = compareNotes(base, note({{21, "Title"}, {22, "one two three"}, {23, "last"}}));
    check(c.same(), "new ids, same text");
    auto old = base;
    old.blocks.clear();
    old.styles.clear();
    c = compareNotes(old, note({{1, "Title"}, {2, "one two 3"}, {3, "last"}}));
    reads(c, u"Title\none two [-three-]{+3+}\nlast", "no ids");
    c = compareNotes(note({{1, ""}}), base);
    check(c.page.styles.size() == 3 || c.page.styles.size() == 4, "from an empty note");
}

void formatting() {
    auto then = note({{1, "Milk"}, {2, "one two three"}}), now = then;
    then.styles[0].role = now.styles[0].role = Role::task;
    now.styles[0].done = true;
    auto c = compareNotes(then, now);
    reads(c, u"<Milk>\none two three", "a tick is a change");
    check(c.restyled == 1 && !c.edited && !c.page.styles[0].done, "the version's own style is shown");
    now = then;
    now.spans = {{9, 12, SpanKind::strong, ""}};
    c = compareNotes(then, now);
    reads(c, u"Milk\n<one two three>", "bold");
    // Spans follow their words through an edit: the version's for its text, the note's for new text.
    then.spans = {{5, 8, SpanKind::strong, ""}};
    now = note({{1, "Milk"}, {2, "zero one two three"}});
    now.styles = then.styles;
    now.spans = {{5, 9, SpanKind::emphasis, ""}};
    c = compareNotes(then, now);
    reads(c, u"Milk\n{+zero +}one two three", "word in front");
    check(c.page.spans.size() == 2 && c.page.spans[0].kind == SpanKind::emphasis && c.page.spans[0].start == 5 &&
          c.page.spans[1].start == 10 && c.page.spans[1].end == 13, "spans move");
    now = then;
    now.manualTitle = "Name";
    c = compareNotes(then, now);
    check(c.title && !c.details && !c.same() && c.marks.empty(), "title");
    now = then;
    now.annotations = {{0, false, "Mark"}};
    check(compareNotes(then, now).details, "ribbon");
    then.annotations = {{0, true, "Why?", {}, {1}}};
    now.annotations = {{0, true, "Why?", {}, {1, "2026-12-01 00:00:00", 3, 2.5, 1}}};
    check(compareNotes(then, now).same(), "a review is not a difference");
}

void scripts() {
    auto c = compareNotes(note({{1, "आज की डायरी अच्छी है"}}), note({{1, "आज की कहानी अच्छी है"}}));
    reads(c, u"आज की [-डायरी-]{+कहानी+} अच्छी है", "Hindi keeps whole words");
    c = compareNotes(note({{1, "今日は雨です"}}), note({{1, "今日は雪です"}}));
    reads(c, u"今日は[-雨-]{+雪+}です", "Japanese by character");
    c = compareNotes(note({{1, "party at 📝📝 time"}}), note({{1, "party at 📝📞 time"}}));
    for (const auto& m : c.marks) check((c.page.text[static_cast<std::size_t>(m.start)] & 0xfc00) != 0xdc00, "no half characters");
    c = compareNotes(note({{1, "say \"hi\", then go."}}), note({{1, "say \"hello\", then go."}}));
    reads(c, u"say \"[-hi-]{+hello+}\", then go.", "marks around a word");
}

// Taking away what was added gives the version; taking away what was removed gives the note now.
std::vector<std::u16string> side(const Comparison& c, Mark without) {
    std::vector<std::u16string> lines;
    std::u16string line;
    bool any{}, cut{};
    std::size_t mark{};
    for (std::size_t i = 0; i <= c.page.text.size(); ++i) {
        if (i == c.page.text.size() || c.page.text[i] == u'\n') {
            if (any || !cut) lines.push_back(line);
            line.clear();
            any = cut = false;
            continue;
        }
        while (mark < c.marks.size() && c.marks[mark].end <= static_cast<int>(i)) ++mark;
        const bool inside = mark < c.marks.size() && c.marks[mark].start <= static_cast<int>(i);
        if (inside && c.marks[mark].kind == without) cut = true;
        else {
            any = true;
            if (c.page.text[i] != u'\u00b6') line += c.page.text[i];
        }
    }
    return lines;
}

void random() {
    std::mt19937 random(6);
    const auto pick = [&](int n) { return static_cast<int>(random() % static_cast<unsigned>(n)); };
    const char* words[]{"map", "list", "set", "tree", "heap", "a", "the", "of"};
    const auto line = [&] {
        std::string text;
        for (int i = pick(9); i > 0; --i) text += (text.empty() ? "" : " ") + std::string(words[pick(8)]);
        return text;
    };
    for (int run = 0; run < 20000; ++run) {
        std::vector<std::pair<BlockId, std::string>> then, now;
        for (int i = 0, n = 1 + pick(8); i < n; ++i) then.emplace_back(i + 1, line());
        now = then;
        for (int edits = pick(6); edits > 0; --edits) {
            const auto at = static_cast<std::size_t>(pick(static_cast<int>(now.size())));
            const auto entry = now.begin() + static_cast<std::ptrdiff_t>(at);
            switch (pick(4)) {
            case 0: now.insert(entry, {100 + edits, line()}); break;
            case 1: if (now.size() > 1) now.erase(entry); break;
            case 2: entry->second = line(); break;
            default: std::swap(*entry, now[static_cast<std::size_t>(pick(static_cast<int>(now.size())))]); break;
            }
        }
        const auto c = compareNotes(note(then), note(now));
        const auto wide = [](const std::vector<std::pair<BlockId, std::string>>& list) {
            std::vector<std::u16string> lines;
            for (const auto& entry : list) lines.emplace_back(entry.second.begin(), entry.second.end());
            return lines;
        };
        // A paragraph that lost or gained all its text shows one line, so blank lines are left out here.
        const auto full = [](std::vector<std::u16string> lines) {
            std::erase_if(lines, [](const std::u16string& text) { return text.empty(); });
            return lines;
        };
        check(full(side(c, Mark::added)) == full(wide(then)), "the version is whole in run " + std::to_string(run));
        check(full(side(c, Mark::removed)) == full(wide(now)), "the note is whole in run " + std::to_string(run));
        check(c.page.styles.size() == static_cast<std::size_t>(std::ranges::count(c.page.text, u'\n')) + 1, "one style per line");
        for (std::size_t i = 1; i < c.marks.size(); ++i) check(c.marks[i - 1].end <= c.marks[i].start, "marks in order");
    }
}

void large() {
    const auto started = std::chrono::steady_clock::now();
    std::string word = "word ", text;
    while (text.size() < 70000) text += word;
    auto c = compareNotes(note({{1, text}}), note({{1, text + "end"}}));
    check(c.coarse == 1 && !c.edited && c.marks.size() == 1 && c.marks[0].kind == Mark::other, "a long paragraph is only marked");
    std::vector<std::pair<BlockId, std::string>> then, now, other;
    std::mt19937 random(7);
    for (int i = 0; i < 20000; ++i) {
        std::string line;
        for (int j = 0; j < 25; ++j) line += std::to_string(random() % 1000) + ' ';
        then.emplace_back(i + 1, line);
        now.emplace_back(i + 1, i % 3 ? line : line + "more" + std::to_string(i));
        other.emplace_back(i + 100000, std::to_string(random()) + line);
    }
    c = compareNotes(note(then), note(now));
    check(c.edited == 6667 && c.marks.size() < 10000, "many edits");
    c = compareNotes(note(then), note(other));
    check(!c.marks.empty(), "nothing in common");
    const auto spent = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    std::cout << "large notes compared in " << spent << " ms\n";
    check(spent < 15000, "large notes take too long");
}

void library() {
    const auto path = std::filesystem::temp_directory_path() / ("paperly-compare-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(path);
    {
        Store store(path);
        Note n = note({{-1, "Plan"}, {-2, "Buy milk"}});
        n.draft = "plan";
        n.title = "Plan";
        n = store.save(n, "a");
        store.checkpoint(n.id);
        n.body = "Plan\nBuy oat milk";
        n = store.save(n, "b");
        const auto versions = store.revisions(n.id);
        check(versions.size() == 1 && versions[0].characters == 13, "size in the list");
        LibraryQuery query;
        query.versionOf = n.id;
        query.version = versions[0].id;
        auto page = browse(path, query);
        check(page.version && page.version->title == "Plan" && page.books.empty(), "read");
        reads(page.version->comparison, u"Plan\nBuy {+oat +}milk", "from the library");
        query.version = 12345;
        check(!browse(path, query).version, "a version that is gone");
        const auto restored = store.restoreVersion(n.id, versions[0].id, "c");
        check(restored.body == "Plan\nBuy milk" && store.revisions(n.id).size() == 2, "restoring keeps the text it replaced");
        store.trash(n.id, true);
        query.version = versions[0].id;
        check(!browse(path, query).version, "a note in Trash");
    }
    std::filesystem::remove_all(path);
}
}

int main() {
    try {
        paragraphs();
        formatting();
        scripts();
        random();
        large();
        library();
        std::cout << "Version comparison passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
