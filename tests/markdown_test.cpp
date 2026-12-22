// U6 smart paste, model half: Copy as Markdown and paste back gives identical paragraphs, roles,
// list depth, marks and code; answers from AI chats become blocks; undo gives the plain text
// back in one step.
#include "markdown.h"
#include "shortcuts.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>
#include <string>
#include <tuple>

using namespace paperly;

namespace {
int failures{};

std::string narrow(std::u16string_view text) {
    std::string out;
    for (const auto c : text) out += c == u'\n' ? '|' : c < 128 ? static_cast<char>(c) : '?';
    return out;
}

void require(bool value, const std::string& message) {
    if (!value && ++failures <= 20) std::printf("FAIL %s\n", message.c_str());
}

using Mark = std::tuple<int, int, int, std::string>;

// Marks per paragraph, joined where they touch, as SQLite stores and Rich Edit shows them. Marks
// inside code have no Markdown form.
std::vector<Mark> marks(const std::u16string& text, const std::vector<BlockStyle>& styles, const std::vector<InlineSpan>& spans) {
    std::vector<Mark> result;
    for (int kind = 0; kind < 4; ++kind) {
        std::vector<std::string> on(text.size());
        for (const auto& span : spans) if (static_cast<int>(span.kind) == kind)
            for (int i = span.start; i < span.end; ++i) on[i] = kind == 3 ? span.value : "x";
        std::size_t block{};
        for (int i = 0, from = -1; i <= static_cast<int>(text.size()); ++i) {
            const bool end = i == static_cast<int>(text.size()) || text[i] == u'\n';
            const bool marked = !end && !on[i].empty() && styles[block].role != Role::code;
            if (from >= 0 && (!marked || on[i] != on[from])) {
                result.push_back({kind, from, i, on[from]});
                from = -1;
            }
            if (marked && from < 0) from = i;
            if (end) ++block;
        }
    }
    return result;
}

std::vector<Mark> marks(const EditorDocument& doc) { return marks(doc.text(), doc.styles(), doc.spans()); }

int length(const EditorDocument& doc) { return static_cast<int>(doc.text().size()); }

// Pastes text the way the window does: the plain text, then its formatted form.
std::optional<TextRange> paste(EditorDocument& doc, TextRange at, const std::u16string& text, bool own = false,
                               const std::vector<std::string>* targets = nullptr) {
    std::size_t next{};
    LinkResolver resolve;
    if (targets) resolve = [&](std::u16string_view) { return next < targets->size() ? (*targets)[next++] : std::string("extra"); };
    const auto formatted = fromMarkdown(text, own, resolve);
    if (targets) require(next == targets->size(), "every link written is read: " + narrow(text));
    doc.replace(at, text, at);
    return doc.reformat({at.start, at.start + static_cast<int>(text.size())}, formatted);
}

void checkRoundTrip(const EditorDocument& doc, const std::string& name) {
    MarkdownLinks links;
    links.title = [](const std::string& target) {
        // 1 is shown by its own text, 2 was renamed and 3 is gone.
        return target == "2" ? std::u16string(u"New [name] | \\ *x*") : std::u16string{};
    };
    const auto copied = markdown(doc, {0, length(doc)}, &links);
    if (copied.empty()) return;
    EditorDocument back;
    back.reset();
    paste(back, {0, 0}, copied, true, &links.targets);
    require(back.text() == doc.text(), name + " text: " + narrow(copied) + " -> " + narrow(back.text()) + " for " + narrow(doc.text()));
    // One plain line joins the paragraph it is pasted into, so its role is the paragraph's.
    require(back.styles() == doc.styles(), name + " styles: " + narrow(copied));
    if (back.text() == doc.text()) require(marks(back) == marks(doc), name + " marks: " + narrow(copied));
}

void checkLinks() {
    EditorDocument doc;
    doc.reset(u"See Trees and Old name now", {}, {{4, 9, SpanKind::link, "7"}, {14, 22, SpanKind::link, "8"},
                                                  {0, 9, SpanKind::strong, {}}});
    MarkdownLinks links;
    links.title = [](const std::string& target) { return std::u16string(target == "8" ? u"New name" : u"Trees"); };
    const auto text = markdown(doc, {0, length(doc)}, &links);
    require(text == u"**See [[Trees]]** and [[New name|Old name]] now", "links as Markdown: " + narrow(text));
    require(links.targets == std::vector<std::string>{"7", "8"}, "targets in order");
    require(markdown(doc, {6, 9}) == u"**[[ees]]**", "part of a link: " + narrow(markdown(doc, {6, 9})));
    // Without targets, and from elsewhere, brackets are text.
    require(fromMarkdown(text, true).text == u"See [[Trees]] and [[New name|Old name]] now", "brackets stay text without targets");
    doc.reset(u"a [[b]] c");
    require(markdown(doc, {0, 9}) == u"a \\[\\[b]] c", "typed brackets are not a link: " + narrow(markdown(doc, {0, 9})));
    // Bold over half a link.
    doc.reset(u"abcd", {}, {{0, 4, SpanKind::link, "7"}, {2, 4, SpanKind::strong, {}}});
    checkRoundTrip(doc, "half bold link");
    // For AI: the title line holds a link too, and the targets keep their order.
    doc.reset(u"Trees\nsee Old name", {}, {{0, 5, SpanKind::link, "7"}, {10, 18, SpanKind::link, "8"}});
    links.targets.clear();
    NoteOrigin origin;
    origin.title = u"Trees";
    origin.notebook = u"[[Java]]";
    const auto ai = markdownForAi(doc, {0, length(doc)}, origin, &links);
    require(ai == u"# [[Trees]]\n\nNotebook: \\[\\[Java]]\n\nsee [[New name|Old name]]", "links for AI: " + narrow(ai));
    require(links.targets == std::vector<std::string>{"7", "8"}, "targets for AI");
}

void checkRandom() {
    // Built from pieces that Markdown reads, so nearly every paragraph needs care.
    const std::u16string_view pieces[]{u"a", u"b c", u" ", u"  ", u"*", u"**", u"***", u"_", u"__", u"=", u"==", u"`", u"``", u"```",
        u"\\", u"#", u"# ", u"## ", u"- ", u"* ", u"> ", u">", u"1. ", u"[ ] ", u"[x]", u"- [ ] ", u"\t", u"<em>", u"</em>", u"<strong>", u"</mark>", u"<", u":",
        u"https://x.y/_a_", u"http://", u"://", u"snake_case", u"x==y", u".", u"(", u")", u"\u0939\u093F\u0902\u0926\u0940", u"\u4F60\u597D",
        u"\U0001F600", u"\u201Cq\u201D", u"int x = 1;", u"def f():", u"\u00A0", u"[", u"[[", u"]]", u"]", u"|", u"[[b]]"};
    std::mt19937 random(20261222);
    const auto pick = [&](int n) { return static_cast<int>(random() % static_cast<unsigned>(n)); };
    for (int round = 0; round < 40000; ++round) {
        std::u16string text;
        std::vector<BlockStyle> styles;
        const int count = 1 + pick(6);
        for (int i = 0; i < count; ++i) {
            if (i) text += u'\n';
            for (int n = pick(6); n > 0; --n) text += pieces[pick(static_cast<int>(std::size(pieces)))];
            BlockStyle style{static_cast<Role>(pick(8))};
            if (nests(style.role)) style.depth = pick(7);
            style.done = style.role == Role::task && pick(2);
            styles.push_back(style);
        }
        std::vector<InlineSpan> spans;
        for (int n = text.empty() ? 0 : pick(5); n > 0; --n) {
            const int from = pick(static_cast<int>(text.size())), to = from + 1 + pick(8);
            // Whole characters only, as the editor marks them.
            const int end = std::min(to, static_cast<int>(text.size()));
            const auto low = [&](int at) { return at < static_cast<int>(text.size()) && text[at] >= 0xDC00 && text[at] <= 0xDFFF; };
            if (low(from) || low(end)) continue;
            const auto kind = static_cast<SpanKind>(pick(4));
            const bool taken = kind == SpanKind::link && std::ranges::any_of(spans, [&](const InlineSpan& s) {
                return s.kind == kind && s.start < end && s.end > from;
            });
            if (!taken) spans.push_back({from, end, kind, kind == SpanKind::link ? std::to_string(1 + pick(3)) : ""});
        }
        EditorDocument doc;
        doc.reset(text, {}, spans, styles);
        checkRoundTrip(doc, "random " + std::to_string(round));
        // Text from anywhere must never fail, and its undo must be exact.
        EditorDocument foreign;
        foreign.reset(u"left right", {}, {{1, 8, SpanKind::strong, {}}}, {{Role::quote}}, {Annotation{6, true, "Why?"}});
        const auto before = foreign.annotations();
        const TextRange at{pick(6), 5 + pick(5)};
        const auto placed = paste(foreign, at, text);
        require(placed && placed->start <= placed->end && placed->end <= length(foreign), "foreign paste " + narrow(text));
        TextRange selection{};
        require(foreign.undo(selection) && foreign.text() == std::u16string(u"left right").replace(at.start, at.end - at.start, text),
                "undo to the plain text " + narrow(text));
        if (text != std::u16string(u"left right").substr(at.start, at.end - at.start))
            require(foreign.undo(selection) && foreign.text() == u"left right" && foreign.annotations() == before &&
                    foreign.styles()[0].role == Role::quote, "undo the paste " + narrow(text));
    }
    std::printf("Round trip: 40000 random notes copy as Markdown and paste back identical; 40000 foreign pastes undo exactly\n");
}

void checkForm() {
    // Ordinary writing stays ordinary Markdown, without escapes or tags.
    struct Case {
        const char16_t* text;
        std::vector<BlockStyle> styles;
        std::vector<InlineSpan> spans;
        const char16_t* expected;
    };
    const Case cases[]{
        {u"Use snake_case and x == y, 2*3*4, C:\\new", {{}}, {}, u"Use snake_case and x == y, 2*3*4, C:\\new"},
        {u"See https://a.b/_c_ now", {{}}, {{4, 19, SpanKind::strong, {}}}, u"See **https://a.b/_c_** now"},
        {u"both here", {{}}, {{0, 4, SpanKind::strong, {}}, {0, 4, SpanKind::emphasis, {}}}, u"_**both**_ here"},
        {u"# not a heading", {{}}, {}, u"\\# not a heading"},
        {u"  - not a list", {{}}, {}, u"  \\- not a list"},
        {u"- in a list", {{Role::list}}, {}, u"- - in a list"},
        {u"milk\neggs\n", {{Role::task}, {Role::task, Alignment::start, 1, true}, {Role::task}}, {}, u"- [ ] milk\n  - [x] eggs\n- [ ] "},
        {u"[ ] in a list", {{Role::list}}, {}, u"- \\[ ] in a list"},
        {u"[link](x)", {{Role::list}}, {}, u"- [link](x)"},
        {u"- [x] typed", {{}}, {}, u"\\- [x] typed"},
        {u"[x] in a task", {{Role::task}}, {}, u"- [ ] [x] in a task"},
        {u"a **b** c", {{}}, {}, u"a \\*\\*b\\*\\* c"},
        {u"half", {{}}, {{1, 3, SpanKind::emphasis, {}}}, u"h<em>al</em>f"},
        {u"H\n\nbody\n", {{Role::title}, {}, {}, {}}, {}, u"# H\n\nbody\n"},
        {u"a\n```\nb", {{Role::code}, {Role::code}, {Role::code}}, {}, u"````\na\n```\nb\n````"},
    };
    for (const auto& c : cases) {
        EditorDocument doc;
        doc.reset(c.text, {}, c.spans, c.styles);
        const auto copied = markdown(doc, {0, length(doc)});
        require(copied == c.expected, "form of " + narrow(c.text) + ": " + narrow(copied));
        checkRoundTrip(doc, narrow(c.text));
    }
    EditorDocument doc;
    doc.reset(u"Title\nbody", {}, {}, {{Role::title}, {}});
    require(markdown(doc, {0, 6}) == u"# Title\n", "a selection keeps its last line break");
    std::printf("Form: ordinary text needs no escapes; literal markers, half words and nested fences survive\n");
}

// An answer in the shape chats copy: blank lines, "**" headings, numbered steps with bullets
// and an indented fence, tables, links and inline code.
const std::u16string answer =
    u"## HashMap vs TreeMap\n\nUse **HashMap** for *speed* and `TreeMap` for order.\n\n1. Pick a key\n   - It must be immutable\n"
    u"   - Override `__hash__`\n2. Build it:\n   ```java\n   Map<String, Integer> m = new HashMap<>();\n   \tm.put(\"a_b_c\", 2 * 3 * 4);\n\n"
    u"   // # not a heading **or bold**\n   ```\n\n* Fast\n    * Nested\n\n> Note: see [docs](https://x.y/_z_)\n\n#### Table\n"
    u"| a | b |\n|---|---|\n\n---\n***Done***";

void checkAnswer() {
    require(markdownStructure(answer), "an answer has structure");
    const auto f = fromMarkdown(answer);
    const std::u16string expected =
        u"HashMap vs TreeMap\n\nUse HashMap for speed and `TreeMap` for order.\n\n1. Pick a key\nIt must be immutable\n"
        u"Override `__hash__`\n2. Build it:\nMap<String, Integer> m = new HashMap<>();\n\tm.put(\"a_b_c\", 2 * 3 * 4);\n\n"
        u"// # not a heading **or bold**\n\nFast\nNested\n\nNote: see [docs](https://x.y/_z_)\n\nTable\n"
        u"| a | b |\n|---|---|\n\n---\nDone";
    require(f.text == expected, "answer text: " + narrow(f.text));
    std::string roles;
    for (const auto& style : f.styles) roles += "p123lqc"[static_cast<int>(style.role)];
    // One letter a paragraph: p plain, 1 title, 2 and 3 headings, l list, q quote, c code.
    require(roles == "2ppppllpccccpllpqp3ppppp", "answer roles: " + roles);
    require(f.styles[5].depth == 1 && f.styles[13].depth == 0 && f.styles[14].depth == 1, "answer list depth");
    const auto at = [&](std::u16string_view word) { return static_cast<int>(f.text.find(word)); };
    const auto has = [&](std::u16string_view word, SpanKind kind) {
        const int from = at(word), to = from + static_cast<int>(word.size());
        return std::ranges::any_of(f.spans, [&](const InlineSpan& s) { return s.start == from && s.end == to && s.kind == kind; });
    };
    require(std::ranges::any_of(f.spans, [&](const InlineSpan& s) {
        return s.kind == SpanKind::strong && f.text.substr(s.start, s.end - s.start) == u"HashMap"; }), "bold");
    require(has(u"speed", SpanKind::emphasis) && has(u"Done", SpanKind::strong) && has(u"Done", SpanKind::emphasis), "italic, and both");
    require(f.spans.size() == 4, "only four marks: " + std::to_string(f.spans.size()));
    std::printf("Answer: headings, nested bullets, numbers, an indented fence and marks convert; the rest keeps its characters\n");
}

void checkTasks() {
    // As chats and GitHub write them: capitals, "*", nesting, and a box with nothing after it.
    const auto f = fromMarkdown(u"- [ ] one\n* [X] two\n    - [x] three **b**\n- [ ]\n- [y] no\n- [x]no\n1. [ ] step");
    require(f.text == u"one\ntwo\nthree b\n\n[y] no\n[x]no\n1. [ ] step", "task text: " + narrow(f.text));
    const BlockStyle open{Role::task}, done{Role::task, Alignment::start, 0, true}, item{Role::list};
    require(f.styles == std::vector<BlockStyle>{open, done, {Role::task, Alignment::start, 1, true}, open, item, item, {}}, "task styles");
    require(f.spans.size() == 1, "marks inside a task");
    require(markdownStructure(u"- [ ] a\n- [x] b"), "tasks are structure");
    std::printf("Tasks: open, done, nested and empty boxes convert; other brackets stay text\n");
}

void checkStructure() {
    const char16_t* yes[]{u"```\nx\n```", u"# A\ntext\n# B", u"- a\n- b", u"1. a\n2. b", u"> a\n- b", u"intro\n```python\nprint(1)\n```\n"};
    const char16_t* no[]{u"plain text", u"# one heading", u"- one item\ntext", u"```\nnever closed", u"a - b\nc > d", u"#tag\n#other",
                         u"-5\n-6", u"3.14\n2.71", u"import os\n# read\nx = 1\n# write\ny = 2", u""};
    for (const auto* text : yes) require(markdownStructure(text), "structure in " + narrow(text));
    for (const auto* text : no) require(!markdownStructure(text), "no structure in " + narrow(text));
    std::printf("Structure: a closed fence or two marked lines; single markers and commented code stay plain\n");
}

void checkPlaces() {
    // In the middle of a paragraph, a block of its own does not merge with the text around it.
    EditorDocument doc;
    doc.reset(u"before after\nnext", {}, {{7, 12, SpanKind::highlight, {}}}, {{Role::quote}, {Role::list}},
              {Annotation{9, true, "Why?"}, Annotation{14, false, "Mark"}});
    const auto annotations = doc.annotations();
    const auto blocks = doc.blocks();
    const std::u16string text = u"```\nx = 1\n\ty\n```";
    const auto placed = paste(doc, {7, 7}, text);
    require(doc.text() == u"before \nx = 1\n\ty\nafter\nnext", "code splits the paragraph: " + narrow(doc.text()));
    require(placed && placed->start == 16 && placed->end == 17, "caret after the code");
    require(doc.styles()[0].role == Role::quote && doc.styles()[1].role == Role::code && doc.styles()[2].role == Role::code &&
            doc.styles()[3].role == Role::quote && doc.styles()[4].role == Role::list, "roles around the code");
    require(doc.annotations()[0].at == 19 && doc.annotations()[1].at == 24, "questions move with their text");
    require(doc.blocks().front() == blocks.front() && doc.blocks().back() == blocks.back(), "neighbours keep their identity");
    TextRange selection{};
    require(doc.undo(selection) && doc.text() == u"before " + text + u"after\nnext" && selection.start == 7 + static_cast<int>(text.size()) &&
            doc.styles()[0].role == Role::quote && doc.styles()[1].role == Role::quote, "one undo gives the plain text");
    require(doc.redo(selection) && doc.text() == u"before \nx = 1\n\ty\nafter\nnext" && doc.styles()[2].role == Role::code,
            "redo formats it again");
    require(doc.undo(selection) && doc.undo(selection) && doc.text() == u"before after\nnext" && doc.annotations() == annotations &&
            doc.blocks() == blocks, "a second undo removes the paste");
    // A question on an empty line stays when the line is filled.
    doc.reset(u"a\n\nb", {}, {}, {}, {Annotation{2, true, "Here?"}});
    paste(doc, {2, 2}, u"- x\n- y");
    require(doc.text() == u"a\nx\ny\nb" && doc.annotations()[0].at >= 2 && doc.annotations()[0].at <= 5, "a question on an empty line stays");
    // One marked line keeps the paragraph it lands in.
    doc.reset(u"Item ", {}, {}, {{Role::list, Alignment::start, 2}});
    paste(doc, {5, 5}, u"**bold**", true);
    require(doc.text() == u"Item bold" && doc.styles()[0] == BlockStyle{Role::list, Alignment::start, 2} && doc.spans().size() == 1,
            "a marked phrase joins the list item");
    Formatted wrong{u"a\nb", {{}}, {}};
    require(!doc.reformat({0, 4}, wrong) && doc.text() == u"Item bold", "mismatched styles change nothing");
    std::printf("Places: blocks keep apart from the text around them; questions, identities and undo hold\n");
}

void checkForAi() {
    EditorDocument doc;
    const auto copy = [&](const NoteOrigin& origin, std::optional<TextRange> range = {}) {
        return markdownForAi(doc, range.value_or(TextRange{0, static_cast<int>(doc.text().size())}), origin);
    };
    const auto is = [](const std::u16string& value, std::u16string_view expected, const char* what) {
        require(value == expected, std::string(what) + ": " + narrow(value));
    };
    // The first line is the title: it becomes the heading, once, and code stays byte for byte.
    doc.reset(u"HashMap\n\nFast *lookups\nint a_b = 2 * 3;\n\tx();", {}, {{0, 4, SpanKind::strong, {}}},
              {{}, {}, {}, {Role::code}, {Role::code}});
    const auto body = markdown(doc, {9, static_cast<int>(doc.text().size())});
    require(body.find(u"int a_b = 2 * 3;\n\tx();\n```") != std::u16string::npos, "code kept");
    is(copy({u"HashMap", false, u"Java", u"https://example.com/a_b_c?x=*1*"}),
       u"# **Hash**Map\n\nNotebook: Java \u00B7 Source: https://example.com/a_b_c?x=*1*\n\n" + body, "title, context, text");
    is(copy({u"HashMap", false, u"", u""}), u"# **Hash**Map\n\n" + body, "no notebook or source, no line");
    // A typed title is added above the text, unless the text already starts with it.
    is(copy({u"My *maps*", true, u"Inbox", u""}),
       u"# My \\*maps\\*\n\nNotebook: Inbox\n\n" + markdown(doc, {0, static_cast<int>(doc.text().size())}), "typed title");
    doc.reset(u"\nMaps\ntext", {}, {}, {{}, {Role::heading2}, {}});
    is(copy({u"Maps", true, u"Inbox", u""}), u"# Maps\n\nNotebook: Inbox\n\ntext", "heading 2 as the title");
    // A selection names its note in the added line and keeps every line it holds.
    is(copy({u"Maps", false, u"Java", u"p. 4\r\nline 2"}, TextRange{6, 10}),
       u"From: Maps \u00B7 Notebook: Java \u00B7 Source: p. 4 line 2\n\ntext", "selection");
    // A list, a quote or code that comes first is text, not a title.
    doc.reset(u"milk\neggs", {}, {}, {{Role::list}, {Role::list}});
    is(copy({u"milk", false, u"Home", u""}), u"Notebook: Home\n\n- milk\n- eggs", "a list has no title line");
    // Only a title, a shortened title, and nothing at all.
    doc.reset(u"Just this\n\n");
    is(copy({u"Just this", false, u"Inbox", u""}), u"# Just this\n\nNotebook: Inbox", "only a title");
    doc.reset(u"A long first line");
    is(copy({u"A long\u2026", false, u"Inbox", u""}), u"Notebook: Inbox\n\nA long first line", "a shortened title is not a heading");
    doc.reset(u" \n\n");
    is(copy({u"Untitled", false, u"Inbox", u"x"}), u"", "a blank note");
    doc.reset();
    is(copy({u"Untitled", true, u"Inbox", u"x"}), u"", "an empty note");
    std::printf("Copy for AI: title, notebook, source, selection and blank notes\n");
}

void checkLarge() {
    // Hostile lines must not take quadratic time, and a long answer converts quickly.
    std::u16string text;
    for (int i = 0; i < 60000; ++i) text += u"*a _b `c` <em> ==";
    std::u16string page;
    while (page.size() < 512 * 1024) page += answer + u"\n\n";
    const auto start = std::chrono::steady_clock::now();
    const auto hostile = fromMarkdown(text);
    const auto middle = std::chrono::steady_clock::now();
    const auto formatted = fromMarkdown(page);
    const auto end = std::chrono::steady_clock::now();
    const auto ms = [](auto d) { return std::chrono::duration<double, std::milli>(d).count(); };
    require(!hostile.text.empty() && !formatted.text.empty(), "large texts convert");
    require(ms(end - start) < 5000, "large texts take too long: " + std::to_string(ms(end - start)));
    std::printf("Large: hostile line %.1f ms, 512 Ki characters of answers %.1f ms\n", ms(middle - start), ms(end - middle));
}
}

int main() {
    checkForm();
    checkAnswer();
    checkStructure();
    checkTasks();
    checkPlaces();
    checkForAi();
    checkLinks();
    checkRandom();
    checkLarge();
    std::printf(failures ? "%d Markdown checks failed\n" : "Markdown checks passed\n", failures);
    return failures ? 1 : 0;
}
