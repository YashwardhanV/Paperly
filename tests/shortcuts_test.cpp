// U3 exit gate, model half: every typed shortcut is one undo step that restores the literal
// characters and redo applies it again; nothing converts inside code; history limits hold.
// Also checks Copy as Markdown and the code language label.
#include "markdown.h"
#include "shortcuts.h"

#include <cstdio>
#include <string>

using namespace paperly;

namespace {
int failures{};

std::string narrow(const std::u16string& text) {
    std::string out;
    for (const auto c : text) out += c == u'\n' ? '|' : c < 128 ? static_cast<char>(c) : '?';
    return out;
}

void require(bool value, const std::string& message) {
    if (!value) {
        std::printf("FAIL %s\n", message.c_str());
        ++failures;
    }
}

// Types text at caret the way the window does: one typing edit per character, then the
// shortcut check, and Enter splits the paragraph (or turns a ``` line into code).
int type(EditorDocument& doc, int caret, std::u16string_view text, int* converted = nullptr) {
    for (const auto c : text) {
        if (c == u'\n') {
            if (const auto fence = fenceShortcut(doc, caret)) {
                caret = doc.convert(*fence, {caret, caret});
                if (converted) ++*converted;
                continue;
            }
            doc.replace({caret, caret}, u"\n", {caret, caret});
            ++caret;
            continue;
        }
        doc.replace({caret, caret}, std::u16string(1, c), {caret, caret}, true);
        ++caret;
        if (const auto shortcut = typedShortcut(doc, caret)) {
            caret = doc.convert(*shortcut, {caret, caret});
            if (converted) ++*converted;
        }
    }
    return caret;
}

Role roleAt(const EditorDocument& doc, int position) { return doc.styles()[doc.blockAt(position)].role; }

bool hasSpan(const EditorDocument& doc, int start, int end, SpanKind kind) {
    for (const auto& span : doc.spans()) if (span.start == start && span.end == end && span.kind == kind) return true;
    return false;
}

void checkBlockShortcuts() {
    struct Case {
        const char16_t* prefix;
        Role role;
    };
    const Case cases[]{{u"# ", Role::title}, {u"## ", Role::heading2}, {u"### ", Role::heading3},
                       {u"- ", Role::list}, {u"* ", Role::list}, {u"> ", Role::quote}};
    for (const auto& c : cases) {
        const std::u16string prefix = c.prefix;
        EditorDocument doc;
        doc.reset(u"Before\n");
        int converted{};
        int caret = type(doc, 7, prefix, &converted);
        const auto name = narrow(prefix);
        require(converted == 1 && doc.text() == u"Before\n" && roleAt(doc, 7) == c.role && caret == 7,
                "'" + name + "' converts: " + narrow(doc.text()));
        caret = type(doc, caret, u"Topic");
        require(doc.text() == u"Before\nTopic" && roleAt(doc, 7) == c.role, "'" + name + "' keeps typing in the role");
        // Undo the typing, then one undo restores exactly the typed characters.
        TextRange selection{caret, caret};
        require(doc.undo(selection) && doc.text() == u"Before\n", "undo typing after '" + name + "'");
        require(doc.undo(selection) && doc.text() == u"Before\n" + prefix && roleAt(doc, 7) == Role::paragraph &&
                selection.start == 7 + static_cast<int>(prefix.size()), "one undo restores '" + name + "'");
        require(doc.redo(selection) && doc.text() == u"Before\n" && roleAt(doc, 7) == c.role && selection.start == 7,
                "redo reapplies '" + name + "'");
        require(doc.undo(selection) && doc.undo(selection) && doc.text() == u"Before\n", "undo the typed prefix itself");
    }
    // Tasks. The box can follow "- ", which has already made a list item by then.
    for (const auto* prefix : {u"[ ] ", u"[x] ", u"[X] ", u"- [ ] ", u"* [x] "}) {
        const std::u16string typed = prefix;
        const bool ticked = typed.find(u'x') != typed.npos || typed.find(u'X') != typed.npos;
        const auto name = narrow(typed);
        EditorDocument tasks;
        tasks.reset(u"Before\n");
        const int at = type(tasks, 7, typed);
        require(tasks.text() == u"Before\n" && at == 7 && tasks.styles()[1] == BlockStyle{Role::task, Alignment::start, 0, ticked},
                "'" + name + "' makes a task");
        TextRange selection{at, at};
        require(tasks.undo(selection) && tasks.text() == u"Before\n" + typed.substr(typed.find(u'[')) &&
                roleAt(tasks, 7) == (typed[0] == u'[' ? Role::paragraph : Role::list), "one undo restores '" + name + "'");
    }
    // Only at the start of a plain paragraph.
    EditorDocument doc;
    doc.reset();
    type(doc, 0, u"a # b - c > d");
    require(doc.text() == u"a # b - c > d" && roleAt(doc, 0) == Role::paragraph, "prefixes mid-paragraph stay literal");
    doc.reset(u"x", {}, {}, {{Role::heading2}});
    type(doc, 0, u"- ");
    require(doc.text() == u"- x" && roleAt(doc, 0) == Role::heading2, "headings do not take list prefixes");
    std::printf("Block shortcuts: 6 prefixes convert, undo restores the characters, redo reapplies\n");
}

void checkTasks() {
    const BlockStyle open{Role::task}, done{Role::task, Alignment::start, 0, true};
    using Styles = std::vector<BlockStyle>;
    EditorDocument doc;
    doc.reset(u"milk\neggs\nnote", {}, {{0, 4, SpanKind::strong, {}}}, {open, done, {}});
    // Clicking a box: only its item changes, and undo leaves the caret where it was.
    TextRange selection{12, 13};
    require(doc.toggleDone({0, 0}, selection) && doc.styles() == Styles{done, done, {}} && doc.spans().size() == 1, "tick one");
    TextRange caret{};
    require(doc.undo(caret) && doc.styles() == Styles{open, done, {}} && caret.start == 12 && caret.end == 13, "undo a tick");
    require(!doc.undo(caret) && doc.redo(caret) && doc.styles() == Styles{done, done, {}} && doc.undo(caret), "one step, and redo");
    // A selection: all done, then all not done.
    require(doc.toggleDone({0, 14}, {0, 14}) && doc.styles() == Styles{done, done, {}}, "tick a mixed selection");
    require(doc.toggleDone({0, 14}, {0, 14}) && doc.styles() == Styles{open, open, {}}, "untick when all are done");
    require(!doc.toggleDone({11, 11}, {11, 11}) && doc.undo(caret) && doc.undo(caret) && !doc.undo(caret), "no task, no undo step");
    // Enter: a new item is open. At the start of a done item its text and tick move down together.
    require(doc.replace({9, 9}, u"\n", {9, 9}) && doc.styles() == Styles{open, done, open, {}}, "Enter after a done item");
    require(doc.undo(caret) && doc.styles() == Styles{open, done, {}}, "undo Enter");
    require(doc.replace({5, 5}, u"\n", {5, 5}) && doc.text() == u"milk\n\neggs\nnote" && doc.styles() == Styles{open, open, done, {}},
            "Enter before a done item");
    require(doc.undo(caret) && doc.styles() == Styles{open, done, {}} && doc.redo(caret) &&
            doc.styles() == Styles{open, open, done, {}} && doc.undo(caret), "undo and redo Enter before a done item");
    require(doc.replace({7, 7}, u"\n", {7, 7}) && doc.styles() == Styles{open, done, open, {}} && doc.undo(caret), "Enter inside");
    // Other roles are never done, and a task keeps its state when it is made a task again.
    require(!doc.format({5, 5}, {Role::task}, true, false), "already a task");
    require(doc.format({5, 5}, {}, false, false, 2) && doc.styles()[1].depth == 2 && doc.styles()[1].done, "tasks nest");
    require(doc.format({5, 5}, {Role::list}, true, false) && doc.styles()[1] == BlockStyle{Role::list, Alignment::start, 2}, "to a list");
    require(doc.format({5, 5}, {Role::task}, true, false) && doc.styles()[1] == BlockStyle{Role::task, Alignment::start, 2}, "and back");
    std::printf("Tasks: one undo step a tick, new items open, nesting kept between lists and tasks\n");
}

void checkInline() {
    struct Case {
        const char16_t* typed;
        const char16_t* text;
        int start, end;
        SpanKind kind;
    };
    const Case cases[]{{u"a **bold** b", u"a bold b", 2, 6, SpanKind::strong},
                       {u"_it_", u"it", 0, 2, SpanKind::emphasis},
                       {u"so ==key== idea", u"so key idea", 3, 6, SpanKind::highlight},
                       {u"(**x*y**)", u"(x*y)", 1, 4, SpanKind::strong},
                       {u"\u0939\u093F **\u0939\u093F\u0902**", u"\u0939\u093F \u0939\u093F\u0902", 3, 6, SpanKind::strong}};
    for (const auto& c : cases) {
        EditorDocument doc;
        doc.reset();
        const std::u16string typed = c.typed;
        int converted{};
        const int caret = type(doc, 0, typed, &converted);
        require(converted == 1 && doc.text() == c.text && hasSpan(doc, c.start, c.end, c.kind),
                "inline '" + narrow(typed) + "' -> " + narrow(doc.text()));
        // Find the conversion in history: undo the trailing typing first, then the shortcut.
        TextRange selection{caret, caret};
        const auto expectedLiteral = typed.substr(0, typed.find_last_of(u"*_=") + 1);
        bool restored = false;
        for (int i = 0; i < 4 && !restored && doc.undo(selection); ++i) {
            restored = doc.text() == expectedLiteral;
        }
        require(restored && doc.spans().empty(), "undo restores '" + narrow(expectedLiteral) + "'");
        require(doc.redo(selection) && hasSpan(doc, c.start, c.end, c.kind), "redo reapplies '" + narrow(typed) + "'");
    }
    const char16_t* literal[]{u"my_var_name", u"__init__", u"a _ b_", u"x == y ==", u"2*3**4", u"** x**", u"**x **",
                              u"****", u"word_", u"a==b=="};
    for (const auto* value : literal) {
        EditorDocument doc;
        doc.reset();
        int converted{};
        type(doc, 0, value, &converted);
        require(converted == 0 && doc.text() == value, std::string("stays literal: ") + narrow(value));
    }
    std::printf("Inline shortcuts: bold, italic and highlight convert; snake_case, dunder and spaced markers stay\n");
}

void checkCodeAndFence() {
    EditorDocument doc;
    doc.reset(u"x\n", {}, {}, {{Role::code}, {Role::code}});
    int converted{};
    type(doc, 2, u"# **a** _b_ ==c== - > ", &converted);
    require(converted == 0 && roleAt(doc, 2) == Role::code, "nothing converts inside code");
    require(!typedShortcut(doc, 4), "no shortcut detected in code");

    doc.reset();
    int caret = type(doc, 0, u"Intro\n```python\n", &converted);
    require(converted == 1 && doc.text() == u"Intro\n" && roleAt(doc, 6) == Role::code && caret == 6,
            "``` then Enter makes a code paragraph: " + narrow(doc.text()));
    caret = type(doc, caret, u"def f():\n\tpass");
    require(roleAt(doc, caret) == Role::code && doc.text() == u"Intro\ndef f():\n\tpass", "code continues on Enter");
    require(codeLanguage(doc, 1, 2) == u"Python", "language label");
    TextRange selection{caret, caret};
    // Undo the code typing (three groups), then one undo restores the fence.
    for (int i = 0; i < 3; ++i) doc.undo(selection);
    require(doc.text() == u"Intro\n" && roleAt(doc, 6) == Role::code, "typing undone: " + narrow(doc.text()));
    require(doc.undo(selection) && doc.text() == u"Intro\n```python" && roleAt(doc, 6) == Role::paragraph,
            "one undo restores the fence: " + narrow(doc.text()));
    require(doc.redo(selection) && doc.text() == u"Intro\n" && roleAt(doc, 6) == Role::code, "redo restores the code role");

    doc.reset(u"``` not a language!");
    require(!fenceShortcut(doc, static_cast<int>(doc.text().size())), "only a language name may follow ```");
    doc.reset(u"```");
    require(!fenceShortcut(doc, 1), "Enter must be at the end of the fence");
    std::printf("Code: no conversion inside code; ``` + Enter converts and undoes in one step\n");
}

void checkPreserved() {
    // Spans and annotations around the edit move with the text and come back on undo.
    EditorDocument doc;
    doc.reset(u"one\n## two\nthree", {}, {{0, 3, SpanKind::emphasis, {}}, {11, 16, SpanKind::highlight, {}}}, {},
              {Annotation{13, true, "Why?"}, Annotation{2, false, "Mark"}});
    const auto before = doc.annotations();
    const Shortcut heading{{{4, 7}}, {}, Role::heading2, {}};
    const int caret = doc.convert(heading, {7, 7});
    require(caret == 4 && doc.text() == u"one\ntwo\nthree" && roleAt(doc, 4) == Role::heading2, "convert with neighbours");
    require(hasSpan(doc, 0, 3, SpanKind::emphasis) && hasSpan(doc, 8, 13, SpanKind::highlight), "spans move with the text");
    require(doc.annotations()[0].at == 10 && doc.annotations()[1].at == 2, "annotations move with the text");
    TextRange selection{caret, caret};
    require(doc.undo(selection) && doc.text() == u"one\n## two\nthree" && doc.annotations() == before &&
            hasSpan(doc, 11, 16, SpanKind::highlight) && selection.start == 7, "undo restores spans and annotations");
    // A shortcut that does not fit leaves the text alone.
    require(doc.convert({{{2, 6}}, {}, Role::list, {}}, {6, 6}) == -1, "cuts across paragraphs are refused");
    require(doc.convert({{{5, 4}}, {}, Role::list, {}}, {6, 6}) == -1, "reversed cuts are refused");
    require(doc.convert({{{0, 1}, {1, 2}}, {}, {}, SpanKind::strong}, {2, 2}) == -1, "empty marked text is refused");
    require(doc.text() == u"one\n## two\nthree", "refused shortcuts change nothing");
    // The slash menu: "/h2" becomes a heading, "/date" becomes today's date.
    doc.reset(u"note /h2");
    require(doc.convert({{{5, 8}}, {}, Role::heading2, {}}, {8, 8}) == 5 && doc.text() == u"note " &&
            roleAt(doc, 0) == Role::heading2, "slash heading");
    doc.reset(u"Due /date then");
    const int after = doc.convert({{{4, 9}}, u"Sun 20 Dec 2026", {}, {}}, {9, 9});
    require(after == 19 && doc.text() == u"Due Sun 20 Dec 2026 then", "slash date: " + narrow(doc.text()));
    selection = {after, after};
    require(doc.undo(selection) && doc.text() == u"Due /date then" && selection.start == 9, "undo the slash date");
    std::printf("Neighbours: spans and annotations move and return; slash cuts and inserts undo in one step\n");
}

void checkHistoryLimits() {
    // 200 conversions with typing in between: history still holds at most 100 groups and 4 MiB.
    EditorDocument doc;
    doc.reset();
    int caret = 0, converted = 0;
    for (int i = 0; i < 200; ++i) caret = type(doc, caret, u"# Heading\n**b** text\n", &converted);
    require(converted == 201, "conversions in the history run: " + std::to_string(converted));
    require(doc.undoBytes() <= 4u * 1024 * 1024, "history bytes stay under 4 MiB");
    TextRange selection{caret, caret};
    int steps = 0;
    while (doc.undo(selection)) ++steps;
    require(steps == 100, "undo history keeps exactly 100 groups, got " + std::to_string(steps));
    // A large paste followed by a shortcut: the shortcut still undoes in one step.
    doc.reset();
    const std::u16string large(3 * 1024 * 1024 / 2, u'x');
    doc.replace({0, 0}, large + u"\n", {0, 0});
    caret = type(doc, static_cast<int>(large.size()) + 1, u"## ");
    selection = {caret, caret};
    require(roleAt(doc, caret) == Role::heading2 && doc.undo(selection) && roleAt(doc, caret) == Role::paragraph &&
            doc.text().ends_with(u"\n## "), "shortcut after a 3 MiB paste");
    require(doc.undoBytes() <= 4u * 1024 * 1024, "history bytes after the large paste");
    std::printf("History: %d groups retained after %d shortcuts, %zu bytes\n", steps, converted, doc.undoBytes());
}

void checkLinks() {
    // [[tre becomes a link in one step, and undo gives the typed text back.
    EditorDocument doc;
    doc.reset(u"see [[tre now", {}, {{0, 13, SpanKind::strong, {}}});
    Shortcut insert{{{4, 9}}, u"Trees"};
    insert.link = "7";
    require(doc.convert(insert, {9, 9}) == 9 && doc.text() == u"see Trees now", "link inserted");
    const auto* link = doc.linkAt({6, 6});
    require(link && link->start == 4 && link->end == 9 && link->value == "7", "link span");
    require(!doc.linkAt({4, 4}) && !doc.linkAt({9, 9}) && doc.linkAt({4, 9}) && !doc.linkAt({3, 6}), "ends are outside");
    require(doc.marked({0, 13}, SpanKind::strong), "bold goes on through the link");
    TextRange selection{};
    require(doc.undo(selection) && doc.text() == u"see [[tre now" && !doc.linkAt({6, 6}) && selection.start == 9, "undo a link");
    require(doc.redo(selection) && doc.linkAt({6, 6}), "redo a link");
    // Typing and deleting inside keep one link; typing at its ends is outside it.
    require(doc.replace({6, 6}, u"x", {6, 6}, true), "type inside");
    link = doc.linkAt({6, 6});
    require(link && link->start == 4 && link->end == 10 && link->value == "7", "a typed letter joins the link");
    doc.replace({6, 7}, u"", {7, 7});
    link = doc.linkAt({6, 6});
    require(link && link->start == 4 && link->end == 9, "a deleted letter leaves one link");
    doc.replace({9, 9}, u"!", {9, 9}, true);
    doc.replace({4, 4}, u"(", {4, 4}, true);
    link = doc.linkAt({7, 7});
    require(link && link->start == 5 && link->end == 10, "text at the ends stays outside");
    // Link a selection, replace part of it, remove it. Each is one undo step.
    doc.reset(u"one two three");
    require(!doc.link({4, 4}, "7") && !doc.link({4, 7}, ""), "nothing to link or remove");
    require(doc.link({4, 13}, "7") && doc.link({8, 13}, "8"), "link a selection");
    require(doc.linkAt({4, 7})->value == "7" && doc.linkAt({8, 13})->value == "8" && !doc.linkAt({4, 13}), "the newer link wins");
    require(doc.link({9, 9}, "") && !doc.linkAt({8, 13}) && doc.linkAt({4, 7}), "remove at the caret");
    require(doc.undo(selection) && doc.linkAt({8, 13}) && doc.undo(selection) && doc.linkAt({4, 13}), "undo link changes");
    require(doc.text() == u"one two three", "links leave the text alone");
}

void checkMarkdown() {
    EditorDocument doc;
    doc.reset(u"Java Notes\nCollections\nList keeps order\nnested\nA quote\nint x = 1;\nreturn x;\nEnd **star**",
              {}, {{28, 32, SpanKind::strong, {}}, {40, 46, SpanKind::emphasis, {}}, {59, 60, SpanKind::highlight, {}},
                   {12, 23, SpanKind::link, {}}},
              {{Role::title}, {Role::heading2}, {Role::list}, {Role::list, Alignment::start, 1}, {Role::quote},
               {Role::code}, {Role::code}, {Role::paragraph}});
    const auto all = markdown(doc, {0, static_cast<int>(doc.text().size())});
    const std::u16string expected = u"# Java Notes\n## Collections\n- List **keep**s order\n  - _nested_\n> A quote\n"
                                    u"```\nint x = 1;\nreturn x;\n```\nEnd \\*\\*star\\*\\*";
    require(all == expected, "whole note markdown:\n" + narrow(all) + "\nexpected\n" + narrow(expected));
    // Highlight markers are left out of code; a partial first line has no prefix.
    const auto part = markdown(doc, {14, 33});
    require(part == u"lections\n- List **keep**s", "partial selection: " + narrow(part));
    require(markdown(doc, {3, 3}).empty(), "empty selection");
    // Overlapping spans nest.
    doc.reset(u"abcdef", {}, {{0, 4, SpanKind::strong, {}}, {2, 6, SpanKind::emphasis, {}}});
    require(markdown(doc, {0, 6}) == u"<strong>ab</strong><em><strong>cd</strong></em><em>ef</em>", "overlapping spans: " + narrow(markdown(doc, {0, 6})));
    doc.reset(u"def main():\n    print('hi')", {}, {}, {{Role::code}, {Role::code}});
    require(markdown(doc, {0, static_cast<int>(doc.text().size())}) == u"```python\ndef main():\n    print('hi')\n```", "fenced language");
    doc.reset(u"just text", {}, {}, {{Role::code}});
    require(codeLanguage(doc, 0, 0).empty(), "no label without a clear sign");
    std::printf("Markdown: headings, nested lists, quotes, fenced code and inline marks\n");
}
}

int main() {
    checkBlockShortcuts();
    checkInline();
    checkTasks();
    checkCodeAndFence();
    checkLinks();
    checkPreserved();
    checkHistoryLimits();
    checkMarkdown();
    std::printf(failures ? "%d shortcut checks failed\n" : "Shortcut checks passed\n", failures);
    return failures ? 1 : 0;
}
