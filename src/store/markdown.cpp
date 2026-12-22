#include "markdown.h"

#include "shortcuts.h"

#include <algorithm>
#include <array>
#include <cwctype>
#include <optional>
#include <tuple>
#include <utility>

namespace paperly {
namespace {
constexpr int maxDepth = 6;
// Emphasis pairing looks back through open markers. A line with more markers than this is
// data, not prose: the rest of its markers stay literal.
constexpr std::size_t markerLimit = 2000;

struct Tag {
    std::u16string_view open, close;
    SpanKind kind;
};
constexpr std::array<Tag, 3> tags{{{u"<em>", u"</em>", SpanKind::emphasis},
                                   {u"<strong>", u"</strong>", SpanKind::strong},
                                   {u"<mark>", u"</mark>", SpanKind::highlight}}};

bool blank(char16_t c) { return c == u' ' || c == u'\t' || c == 0xA0 || c == 0x3000 || (c >= 0x2000 && c <= 0x200A); }

bool asciiPunctuation(char16_t c) {
    return (c >= u'!' && c <= u'/') || (c >= u':' && c <= u'@') || (c >= u'[' && c <= u'`') || (c >= u'{' && c <= u'~');
}

// Fixed ranges instead of iswpunct, which counts Hindi vowel signs as punctuation.
bool punctuation(char16_t c) {
    return asciiPunctuation(c) || (c >= 0x2010 && c <= 0x205E) || (c >= 0x3001 && c <= 0x303F) || c == 0xAB || c == 0xBB ||
           c == 0x964 || c == 0x965;
}

std::size_t run(std::u16string_view text, std::size_t at) {
    auto end = at;
    while (end < text.size() && text[end] == text[at]) ++end;
    return end - at;
}

std::size_t indentLength(std::u16string_view line) {
    std::size_t n{};
    while (n < line.size() && (line[n] == u' ' || line[n] == u'\t')) ++n;
    return n;
}

int columns(std::u16string_view indent) {
    int width{};
    for (const auto c : indent) width = c == u'\t' ? (width / 4 + 1) * 4 : width + 1;
    return width;
}

std::vector<InlineSpan> merged(std::vector<InlineSpan> spans) {
    std::ranges::sort(spans, {}, [](const InlineSpan& s) { return std::tuple(s.kind, s.start, s.end); });
    std::vector<InlineSpan> result;
    for (auto& span : spans) {
        if (span.start >= span.end) continue;
        if (!result.empty() && result.back().kind == span.kind && result.back().value == span.value &&
            span.start <= result.back().end)
            result.back().end = std::max(result.back().end, span.end);
        else result.push_back(std::move(span));
    }
    return result;
}

bool same(const std::vector<InlineSpan>& a, const std::vector<InlineSpan>& b) {
    return std::ranges::equal(a, b, [](const InlineSpan& x, const InlineSpan& y) {
        return x.start == y.start && x.end == y.end && x.kind == y.kind && x.value == y.value;
    });
}

struct Rich {
    std::u16string text;
    std::vector<InlineSpan> spans;
};

struct WikiLink {
    std::u16string title, shown;
    std::size_t length{};     // Characters read, brackets included.
};

// [[Title]] or [[Title|text]] at the start of in.
std::optional<WikiLink> wikiLink(std::u16string_view in) {
    if (!in.starts_with(u"[[")) return {};
    WikiLink link;
    bool divided{};
    for (std::size_t i = 2; i < in.size(); ++i) {
        auto c = in[i];
        if (c == u']' && in.substr(i).starts_with(u"]]")) {
            if (!divided) link.shown = link.title;
            if (link.title.empty() || link.shown.empty()) return {};
            link.length = i + 2;
            return link;
        }
        if (c == u'[' || c == u']') return {};
        if (c == u'|' && !divided) {
            divided = true;
            continue;
        }
        if (c == u'\\' && i + 1 < in.size() && asciiPunctuation(in[i + 1])) c = in[++i];
        (divided ? link.shown : link.title) += c;
    }
    return {};
}

// Inline Markdown in one paragraph. Emphasis pairs as CommonMark does, except that a single *
// inside a word stays literal like _ does, so 2*3*4 keeps its characters.
Rich inlineText(std::u16string_view in, const LinkResolver& resolve = {}) {
    struct Marker {
        char16_t character;
        int at, left, taken;     // Position in kept, characters still unpaired, and used from the front.
        int length;
        bool opens, closes;
    };
    std::u16string kept;
    std::vector<char> removed;
    std::vector<Marker> markers;
    std::vector<InlineSpan> spans;
    std::array<int, 3> tagStart{-1, -1, -1};
    std::vector<std::size_t> unclosedTicks;
    const auto keep = [&](std::u16string_view part) {
        kept += part;
        removed.resize(kept.size(), 0);
    };
    const auto drop = [&](int from, int count) { std::fill_n(removed.begin() + from, count, char{1}); };
    // Keeps a tag as text until both of its ends are found. Returns its length, or 0.
    const auto readTag = [&](std::u16string_view rest) -> std::size_t {
        for (std::size_t k = 0; k < tags.size(); ++k) {
            const int at = static_cast<int>(kept.size());
            if (rest.starts_with(tags[k].open)) {
                keep(tags[k].open);
                if (tagStart[k] < 0) tagStart[k] = at;
                return tags[k].open.size();
            }
            if (!rest.starts_with(tags[k].close)) continue;
            keep(tags[k].close);
            if (tagStart[k] >= 0) {
                const int from = std::exchange(tagStart[k], -1), length = static_cast<int>(tags[k].open.size());
                drop(from, length);
                drop(at, static_cast<int>(tags[k].close.size()));
                spans.push_back({from + length, at, tags[k].kind, {}});
            }
            return tags[k].close.size();
        }
        return 0;
    };
    for (std::size_t i = 0; i < in.size();) {
        const auto c = in[i];
        if (c == u'\\' && i + 1 < in.size() && asciiPunctuation(in[i + 1])) {
            keep(in.substr(i + 1, 1));
            i += 2;
            continue;
        }
        if (c == u'[' && resolve) {
            if (const auto link = wikiLink(in.substr(i))) {
                if (auto target = resolve(link->title); !target.empty()) {
                    const int from = static_cast<int>(kept.size());
                    keep(link->shown);
                    spans.push_back({from, static_cast<int>(kept.size()), SpanKind::link, std::move(target)});
                    i += link->length;
                    continue;
                }
            }
        }
        if (c == u'`') {
            // Inline code has no style of its own, so it keeps its ticks and nothing inside is read.
            const auto ticks = run(in, i);
            auto end = i + ticks;
            if (std::ranges::find(unclosedTicks, ticks) == unclosedTicks.end()) {
                auto at = end;
                while (at < in.size() && !(in[at] == u'`' && run(in, at) == ticks)) at += in[at] == u'`' ? run(in, at) : 1;
                if (at < in.size()) end = at + ticks;
                else unclosedTicks.push_back(ticks);
            }
            keep(in.substr(i, end - i));
            i = end;
            continue;
        }
        if (c == u'h' && (in.substr(i).starts_with(u"http://") || in.substr(i).starts_with(u"https://")) &&
            (i == 0 || !std::iswalnum(static_cast<wint_t>(in[i - 1])))) {
            // Underscores in an address are part of it.
            auto end = i;
            while (end < in.size() && !blank(in[end]) && in[end] != u')' && in[end] != u'>' && in[end] != u'<' &&
                   in[end] != u'*' && in[end] != u'`' && !in.substr(end).starts_with(u"==")) ++end;
            keep(in.substr(i, end - i));
            i = end;
            continue;
        }
        if (c == u'<') {
            if (const auto length = readTag(in.substr(i))) {
                i += length;
                continue;
            }
        }
        if (c == u'*' || c == u'_' || c == u'=') {
            const auto length = run(in, i);
            const auto before = i ? in[i - 1] : u' ';
            const auto after = i + length < in.size() ? in[i + length] : u' ';
            const bool left = !blank(after) && (!punctuation(after) || blank(before) || punctuation(before));
            const bool right = !blank(before) && (!punctuation(before) || blank(after) || punctuation(after));
            const bool word = c != u'*' || length == 1;
            const bool opens = left && (!word || !right || punctuation(before));
            const bool closes = right && (!word || !left || punctuation(after));
            if ((opens || closes) && (c != u'=' || length == 2) && markers.size() < markerLimit)
                markers.push_back({c, static_cast<int>(kept.size()), static_cast<int>(length), 0, static_cast<int>(length),
                                   opens, closes});
            keep(in.substr(i, length));
            i += length;
            continue;
        }
        keep(in.substr(i, 1));
        ++i;
    }
    for (std::size_t c = 0; c < markers.size(); ++c) {
        if (!markers[c].closes) continue;
        while (markers[c].left > 0) {
            std::size_t o = c;
            bool found{};
            while (o-- > 0) {
                const auto& m = markers[o];
                if (m.character != markers[c].character || !m.opens || m.left <= 0) continue;
                if ((m.closes || markers[c].opens) && (m.length + markers[c].length) % 3 == 0 &&
                    (m.length % 3 || markers[c].length % 3) && m.character != u'=') continue;
                found = true;
                break;
            }
            if (!found) break;
            auto& open = markers[o];
            auto& close = markers[c];
            const int used = open.left >= 2 && close.left >= 2 ? 2 : 1;
            const int from = open.at + open.left, to = close.at + close.taken;
            drop(from - used, used);
            drop(to, used);
            open.left -= used;
            close.left -= used;
            close.taken += used;
            spans.push_back({from, to, close.character == u'=' ? SpanKind::highlight :
                             used == 2 ? SpanKind::strong : SpanKind::emphasis, {}});
            // Markers between the pair can no longer pair across it.
            for (auto k = o + 1; k < c; ++k) markers[k].left = 0;
        }
        // What is left of a closing marker may still open, from the characters not used yet.
        if (markers[c].taken && markers[c].left) {
            markers[c].at += markers[c].taken;
            markers[c].taken = 0;
        }
    }
    Rich result;
    std::vector<int> place(kept.size() + 1);
    for (std::size_t i = 0; i < kept.size(); ++i) {
        place[i] = static_cast<int>(result.text.size());
        if (!removed[i]) result.text += kept[i];
    }
    place[kept.size()] = static_cast<int>(result.text.size());
    for (auto& span : spans) {
        span.start = place[span.start];
        span.end = place[span.end];
    }
    result.spans = merged(std::move(spans));
    return result;
}

struct Fence {
    std::size_t ticks{}, indent{};
};

std::optional<Fence> fenceStart(std::u16string_view line) {
    const auto indent = indentLength(line);
    line.remove_prefix(indent);
    if (!line.starts_with(u"```")) return {};
    const auto ticks = run(line, 0);
    if (line.find(u'`', ticks) != std::u16string_view::npos) return {};
    return Fence{ticks, indent};
}

bool fenceEnd(std::u16string_view line, const Fence& fence) {
    const auto indent = indentLength(line);
    if (indent > fence.indent + 3) return false;
    line.remove_prefix(indent);
    if (line.empty() || line[0] != u'`') return false;
    const auto ticks = run(line, 0);
    return ticks >= fence.ticks && std::ranges::all_of(line.substr(ticks), blank);
}

// "12. " or "12) ": the length of the number, its mark and one space, or 0.
std::size_t numbered(std::u16string_view line) {
    std::size_t n{};
    while (n < line.size() && n < 9 && line[n] >= u'0' && line[n] <= u'9') ++n;
    if (!n || n + 1 >= line.size() || (line[n] != u'.' && line[n] != u')') || line[n + 1] != u' ') return 0;
    return n + 2;
}

struct Prefix {
    Role role{};
    std::size_t length{};     // Characters that ask for the role, indentation included.
    std::size_t indent{};     // Characters before a list item.
    bool done{};
};

Prefix prefix(std::u16string_view line) {
    if (line.starts_with(u"> ") || line == u">") return {Role::quote, std::min<std::size_t>(2, line.size()), 0};
    if (line.starts_with(u"#")) {
        const auto level = run(line, 0);
        if (level <= 6 && level < line.size() && line[level] == u' ')
            return {level == 1 ? Role::title : level == 2 ? Role::heading2 : Role::heading3, level + 1, 0};
        return {};
    }
    const auto indent = indentLength(line);
    if (indent + 1 < line.size() && (line[indent] == u'-' || line[indent] == u'*') && line[indent + 1] == u' ') {
        const auto item = line.substr(indent + 2);
        const bool done = item.starts_with(u"[x]") || item.starts_with(u"[X]");
        if ((done || item.starts_with(u"[ ]")) && (item.size() == 3 || item[3] == u' '))
            return {Role::task, indent + 2 + std::min<std::size_t>(4, item.size()), indent, done};
        return {Role::list, indent + 2, indent};
    }
    return {};
}

template <class F> void eachLine(std::u16string_view text, F&& f) {
    for (std::size_t at = 0;;) {
        const auto next = text.find(u'\n', at);
        f(text.substr(at, next == std::u16string_view::npos ? next : next - at));
        if (next == std::u16string_view::npos) return;
        at = next + 1;
    }
}

// Escapes what inlineText reads. every also takes characters that only matter in pairs, for
// text that is escaped piece by piece.
std::u16string escaped(std::u16string_view text, bool every = false) {
    std::u16string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = text[i];
        const bool pair = (c == u'=' || c == u'[') && (every || (i && text[i - 1] == c) || (i + 1 < text.size() && text[i + 1] == c));
        if (c == u'\\' || c == u'`' || c == u'*' || c == u'_' || c == u'<' || pair ||
            (c == u':' && (every || text.substr(i).starts_with(u"://")))) out += u'\\';
        out += c;
    }
    return out;
}

// A link as [[Title]]. shown is the text on the page.
std::u16string linkText(const std::string& target, std::u16string_view shown, MarkdownLinks& links) {
    const auto escape = [](std::u16string_view value) {
        std::u16string out;
        for (const auto c : value) {
            if (c == u'\\' || c == u'[' || c == u']' || c == u'|') out += u'\\';
            out += c < u' ' && c != u'\t' ? u' ' : c;
        }
        return out;
    };
    const auto title = links.title ? links.title(target) : std::u16string{};
    links.targets.push_back(target);
    const auto text = escape(shown);
    return u"[[" + (title.empty() || title == shown ? text : escape(title) + u"|" + text) + u"]]";
}

std::u16string_view marker(SpanKind kind) {
    switch (kind) {
    case SpanKind::strong: return u"**";
    case SpanKind::emphasis: return u"_";
    case SpanKind::highlight: return u"==";
    case SpanKind::link: break;
    }
    return {};
}

// Marks with ** _ ==, nested by where they start. Overlaps come out crossed, which the check
// in inlineMarkdown rejects, and so do marks that cover only part of a link.
std::u16string withMarkers(std::u16string_view text, const std::vector<InlineSpan>& marks, bool escape, MarkdownLinks& links) {
    struct Edge {
        int at;
        bool open;
        int order;
        SpanKind kind;
    };
    auto spans = marks;
    std::ranges::stable_sort(spans, [](const InlineSpan& a, const InlineSpan& b) {
        return a.start != b.start ? a.start < b.start : a.end > b.end;
    });
    std::vector<Edge> edges;
    for (int order = 0; order < static_cast<int>(spans.size()); ++order) {
        edges.push_back({spans[order].start, true, order, spans[order].kind});
        edges.push_back({spans[order].end, false, order, spans[order].kind});
    }
    std::ranges::sort(edges, [](const Edge& a, const Edge& b) {
        if (a.at != b.at) return a.at < b.at;
        if (a.open != b.open) return !a.open;              // Close before opening at one position.
        return a.open ? a.order < b.order : a.order > b.order;  // Nest: close the latest first.
    });
    std::u16string out;
    int at{};
    const auto append = [&](int until) {
        if (until <= at) return;
        const auto part = text.substr(at, until - at);
        out += escape ? escaped(part) : std::u16string(part);
        at = until;
    };
    for (const auto& edge : edges) {
        append(edge.at);
        if (edge.kind == SpanKind::link && edge.open) {
            const auto& span = spans[edge.order];
            out += linkText(span.value, text.substr(span.start, span.end - span.start), links);
            at = span.end;
        }
        out += marker(edge.kind);
    }
    append(static_cast<int>(text.size()));
    return out;
}

// Works for any text and marks: everything is escaped, and the marks are tags that close and
// reopen wherever one starts or ends.
std::u16string withTags(std::u16string_view text, const std::vector<InlineSpan>& marks, MarkdownLinks& links) {
    std::vector<int> cuts{0, static_cast<int>(text.size())};
    for (const auto& span : marks) {
        cuts.push_back(span.start);
        cuts.push_back(span.end);
    }
    std::ranges::sort(cuts);
    cuts.erase(std::ranges::unique(cuts).begin(), cuts.end());
    std::u16string out;
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
        std::array<bool, 3> on{};
        const InlineSpan* link{};
        for (const auto& span : marks) {
            if (span.start > cuts[i] || span.end < cuts[i + 1]) continue;
            if (span.kind == SpanKind::link) link = &span;
            else on[static_cast<std::size_t>(span.kind)] = true;
        }
        for (std::size_t k = 0; k < tags.size(); ++k) if (on[k]) out += tags[k].open;
        const auto part = text.substr(cuts[i], cuts[i + 1] - cuts[i]);
        // Pieces of one link read back as one: they touch and lead to the same note.
        out += link ? linkText(link->value, part, links) : escaped(part, true);
        for (std::size_t k = tags.size(); k-- > 0;) if (on[k]) out += tags[k].close;
    }
    return out;
}

std::u16string rolePrefix(BlockStyle style) {
    switch (style.role) {
    case Role::title: return u"# ";
    case Role::heading2: return u"## ";
    case Role::heading3: return u"### ";
    case Role::list: return std::u16string(2 * static_cast<std::size_t>(style.depth), u' ') + u"- ";
    case Role::task: return std::u16string(2 * static_cast<std::size_t>(style.depth), u' ') + (style.done ? u"- [x] " : u"- [ ] ");
    case Role::quote: return u"> ";
    default: return {};
    }
}

// The plainest form that reads back as exactly this paragraph.
std::u16string inlineMarkdown(std::u16string_view text, const std::vector<InlineSpan>& marks, BlockStyle style, MarkdownLinks& links) {
    const auto written = links.targets.size();
    const auto restart = [&] { links.targets.resize(written); };
    const auto before = rolePrefix(style);
    const auto exact = [&](const std::u16string& line) {
        if (style.role == Role::paragraph && (prefix(line).role != Role::paragraph || fenceStart(line))) return false;
        if (style.role == Role::list && prefix(line).role != Role::list) return false;
        // Anything that reads as a link must be one, and lead to the same note.
        auto next = written;
        const auto rich = inlineText(std::u16string_view(line).substr(before.size()), [&](std::u16string_view) {
            return next < links.targets.size() ? links.targets[next++] : std::string("?");
        });
        return rich.text == text && same(rich.spans, marks);
    };
    auto line = before + withMarkers(text, marks, false, links);
    if (exact(line)) return line;
    const auto protect = [&](std::u16string value) {
        // A plain paragraph that starts like a heading, a list item or a quote.
        if (style.role == Role::paragraph && prefix(value).role != Role::paragraph) value.insert(indentLength(value), 1, u'\\');
        // A list item whose text starts like a task's box.
        if (style.role == Role::list && prefix(before + value).role != Role::list) value.insert(0, 1, u'\\');
        return before + value;
    };
    restart();
    line = protect(withMarkers(text, marks, true, links));
    if (exact(line)) return line;
    restart();
    return protect(withTags(text, marks, links));
}
}

std::u16string markdown(const EditorDocument& doc, TextRange range, MarkdownLinks* wanted) {
    MarkdownLinks unused;
    auto& links = wanted ? *wanted : unused;
    const auto& styles = doc.styles();
    const auto& all = doc.text();
    const int size = static_cast<int>(all.size());
    range.start = std::clamp(range.start, 0, size);
    range.end = std::clamp(range.end, range.start, size);
    if (styles.empty() || range.start == range.end) return {};
    const auto first = doc.blockAt(range.start);
    // A selection that ends with a line break includes the empty line after it.
    const auto last = doc.blockAt(range.end);
    const auto blockEnd = [&](std::size_t i) { return doc.start(i + 1) - (i + 1 < styles.size() ? 1 : 0); };
    const auto styleOf = [&](std::size_t i) {
        // Part of a paragraph is plain text. An empty tail belongs to the note only at its end.
        const bool tail = i == last && i > first && range.end == doc.start(i) && range.end < size;
        const bool part = i == first && range.start > doc.start(i);
        return tail || (part && styles[i].role != Role::code) ? BlockStyle{} : styles[i];
    };
    std::vector<std::vector<InlineSpan>> marks(last - first + 1);
    for (const auto& span : doc.spans()) {
        if ((span.kind == SpanKind::link && span.value.empty()) || span.end <= range.start || span.start >= range.end) continue;
        for (auto i = std::max(first, doc.blockAt(span.start)); i <= last && doc.start(i) < span.end; ++i) {
            const int begin = std::max(doc.start(i), range.start), end = std::min(blockEnd(i), range.end);
            const int from = std::max(span.start, begin), to = std::min(span.end, end);
            if (from < to) marks[i - first].push_back({from - begin, to - begin, span.kind, span.value});
        }
    }
    std::u16string out;
    auto line = [&, fresh = true](std::u16string_view value) mutable {
        if (!fresh) out += u'\n';
        fresh = false;
        out += value;
    };
    std::u16string fence;
    for (auto i = first; i <= last; ++i) {
        const auto style = styleOf(i);
        const int begin = std::max(doc.start(i), range.start);
        const int end = std::max(begin, std::min(blockEnd(i), range.end));
        const auto text = std::u16string_view(all).substr(begin, end - begin);
        if (style.role != Role::code) {
            if (!fence.empty()) line(std::exchange(fence, {}));
            line(inlineMarkdown(text, merged(std::move(marks[i - first])), style, links));
            continue;
        }
        if (fence.empty()) {
            // Longer than any run of ticks that starts a line of the code.
            std::size_t ticks = 3;
            auto runEnd = i;
            for (; runEnd <= last && styleOf(runEnd).role == Role::code; ++runEnd) {
                const auto code = std::u16string_view(all).substr(doc.start(runEnd), blockEnd(runEnd) - doc.start(runEnd));
                const auto indent = indentLength(code);
                if (indent < code.size() && code[indent] == u'`') ticks = std::max(ticks, run(code, indent) + 1);
                // A selection can start inside the ticks, or inside the indentation.
            }
            fence.assign(ticks, u'`');
            line(fence + codeFence(doc, i, runEnd - 1));
        }
        line(text);
    }
    if (!fence.empty()) line(fence);
    return out;
}

std::u16string markdownForAi(const EditorDocument& doc, TextRange range, const NoteOrigin& origin, MarkdownLinks* links) {
    const auto& all = doc.text();
    const int size = static_cast<int>(all.size());
    range.start = std::clamp(range.start, 0, size);
    range.end = std::clamp(range.end, range.start, size);
    const auto blank = [](char16_t c) { return c == u' ' || c == u'\t' || c == u'\n' || c == 0xA0; };
    const auto oneLine = [&](std::u16string_view value) {
        std::u16string out;
        for (const auto c : value) {
            if (c < u' ' || blank(c)) {
                if (!out.empty() && out.back() != u' ') out += u' ';
            } else {
                out += c;
            }
        }
        while (!out.empty() && out.back() == u' ') out.pop_back();
        return out;
    };
    const auto escaped = [](const std::u16string& value) {
        EditorDocument line;
        line.reset(value);
        return markdown(line, {0, static_cast<int>(value.size())});
    };
    const auto selected = std::u16string_view(all).substr(range.start, range.end - range.start);
    if (std::ranges::all_of(selected, blank)) return {};

    const bool whole = range.start == 0 && range.end == size;
    const auto title = oneLine(origin.title);
    std::u16string heading, context;
    const auto add = [&](std::u16string_view part) {
        if (!context.empty()) context += u" \u00B7 ";
        context += part;
    };
    if (whole) {
        // The first line with text is often the title already. It keeps its marks as the heading.
        auto first = doc.blockAt(static_cast<int>(std::ranges::find_if_not(all, blank) - all.begin()));
        const int from = doc.start(first);
        const int to = first + 1 < doc.styles().size() ? doc.start(first + 1) - 1 : size;
        const auto role = doc.styles()[first].role;
        const bool plain = role == Role::paragraph || role == Role::title || role == Role::heading2 || role == Role::heading3;
        if (plain && !title.empty() && oneLine(std::u16string_view(all).substr(from, to - from)) == title) {
            heading = markdown(doc, {from, to}, links);
            if (role != Role::paragraph) heading.erase(0, heading.find(u' ') + 1);
            // The blank lines that followed the title are replaced by the ones around the context.
            const auto rest = std::find_if(all.begin() + to, all.end(), [&](char16_t c) { return !blank(c); });
            range.start = rest == all.end() ? size : doc.start(doc.blockAt(static_cast<int>(rest - all.begin())));
        } else if (origin.ownTitle && !title.empty()) {
            heading = escaped(title);
        }
        if (!heading.empty()) heading.insert(0, u"# ");
    } else if (!title.empty()) {
        add(u"From: " + escaped(title));
    }
    if (const auto notebook = oneLine(origin.notebook); !notebook.empty()) add(u"Notebook: " + escaped(notebook));
    // As typed: an escaped address would no longer work.
    if (const auto source = oneLine(origin.source); !source.empty()) add(u"Source: " + source);

    std::u16string out;
    for (const auto& part : {heading, context, markdown(doc, range, links)}) {
        if (part.empty()) continue;
        if (!out.empty()) out += u"\n\n";
        out += part;
    }
    return out;
}

bool markdownStructure(std::u16string_view text) {
    std::optional<Fence> fence;
    bool fenced{};
    int starts{}, comments{};
    eachLine(text, [&](std::u16string_view line) {
        if (fenced) return;
        if (fence) {
            fenced = fenceEnd(line, *fence);
            return;
        }
        if ((fence = fenceStart(line))) return;
        const auto found = prefix(line);
        if (found.role != Role::paragraph || numbered(line.substr(indentLength(line)))) ++starts;
        if (found.role == Role::title) ++comments;
    });
    if (fenced) return true;
    if (starts < 2) return false;
    // Code copied on its own, such as Python with # comments, is not a page of headings.
    return starts != comments || !looksLikeCode(text);
}

Formatted fromMarkdown(std::u16string_view text, bool own, const LinkResolver& resolve) {
    Formatted out;
    std::optional<Fence> fence;
    std::vector<int> parents;     // Text columns of the list items this line can be nested in.
    bool first = true;
    eachLine(text, [&](std::u16string_view line) {
        const auto add = [&](std::u16string_view value, BlockStyle style) {
            if (!std::exchange(first, false)) out.text += u'\n';
            out.text += value;
            out.styles.push_back(style);
        };
        if (fence) {
            if (fenceEnd(line, *fence)) {
                fence.reset();
                return;
            }
            // A fence inside a list item is indented with it. That indentation is not code.
            line.remove_prefix(std::min(fence->indent, indentLength(line)));
            add(line, {Role::code});
            return;
        }
        if ((fence = fenceStart(line))) return;
        const auto found = prefix(line);
        BlockStyle style{found.role};
        style.done = found.done;
        const bool item = nests(found.role);
        const auto indent = indentLength(line);
        const int column = columns(line.substr(0, indent));
        const auto number = numbered(line.substr(indent));
        if (item && own) style.depth = std::min(static_cast<int>(found.indent / 2), maxDepth);
        else if (item || number) {
            while (!parents.empty() && column < parents.back()) parents.pop_back();
            style.depth = item ? std::min(static_cast<int>(parents.size()), maxDepth) : 0;
            // Two spaces nest under "- ", and so do two under "1. ", as chat answers often write it.
            parents.push_back(column + 2);
        } else if (indent < line.size() && !indent) parents.clear();
        const auto rich = inlineText(line.substr(found.length), resolve);
        const int at = static_cast<int>(out.text.size()) + (first ? 0 : 1);
        add(rich.text, style);
        for (const auto& span : rich.spans) out.spans.push_back({at + span.start, at + span.end, span.kind, span.value});
    });
    if (out.styles.empty()) out.styles.emplace_back();
    return out;
}
}
