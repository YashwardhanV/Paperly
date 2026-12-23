#include "compare.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace paperly {
namespace {
constexpr std::size_t longest = 65536;   // Longer paragraphs are not compared by word.
constexpr int mostEdits = 1000;          // Edits one comparison looks for before it gives up.
constexpr long long mostWork = 40'000'000;
constexpr std::size_t mostMarks = 4000;  // Past this many, paragraphs are marked whole.

struct Block {
    BlockId id{};
    std::u16string_view text;
    BlockStyle style;
    std::vector<InlineSpan> spans;  // Offsets inside the paragraph.
};

std::u16string units(std::string_view text) {
    std::u16string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        const std::size_t length = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        char32_t c = length == 1 ? lead : lead & (0x7fu >> length);
        for (std::size_t j = 1; j < length && i + j < text.size(); ++j) c = (c << 6) | (static_cast<unsigned char>(text[i + j]) & 0x3fu);
        i += length;
        if (c >= 0x10000) {
            out += static_cast<char16_t>(0xd800 + ((c - 0x10000) >> 10));
            out += static_cast<char16_t>(0xdc00 + ((c - 0x10000) & 0x3ff));
        } else out += static_cast<char16_t>(c);
    }
    return out;
}

std::vector<Block> split(const Note& note, const std::u16string& text) {
    std::vector<Block> blocks;
    std::vector<int> starts;
    for (std::size_t at = 0;;) {
        const auto end = std::min(text.find(u'\n', at), text.size());
        starts.push_back(static_cast<int>(at));
        blocks.push_back({0, std::u16string_view(text).substr(at, end - at), {}, {}});
        if (end == text.size()) break;
        at = end + 1;
    }
    // A version from an old library can come without ids or styles.
    if (note.blocks.size() == blocks.size())
        for (std::size_t i = 0; i < blocks.size(); ++i) blocks[i].id = note.blocks[i];
    if (note.styles.size() == blocks.size())
        for (std::size_t i = 0; i < blocks.size(); ++i) blocks[i].style = note.styles[i];
    for (const auto& span : note.spans) {
        auto i = static_cast<std::size_t>(std::ranges::upper_bound(starts, span.start) - starts.begin());
        for (i = i ? i - 1 : 0; i < blocks.size() && starts[i] < span.end; ++i) {
            const int from = std::max(span.start - starts[i], 0);
            const int to = std::min(span.end - starts[i], static_cast<int>(blocks[i].text.size()));
            if (from < to) blocks[i].spans.push_back({from, to, span.kind, span.value});
        }
    }
    for (auto& block : blocks) std::ranges::sort(block.spans, [](const InlineSpan& a, const InlineSpan& b) {
        return std::tie(a.start, a.end, a.kind, a.value) < std::tie(b.start, b.end, b.kind, b.value);
    });
    return blocks;
}

bool alike(const Block& a, const Block& b) {
    return a.style == b.style && std::ranges::equal(a.spans, b.spans, [](const InlineSpan& x, const InlineSpan& y) {
        return x.start == y.start && x.end == y.end && x.kind == y.kind && x.value == y.value;
    });
}

using Pairs = std::vector<std::pair<int, int>>;

// The longest common subsequence as index pairs (Myers), or nothing when there are too many edits.
std::optional<Pairs> common(const std::vector<unsigned>& a, const std::vector<unsigned>& b, long long& work) {
    int head{}, endA = static_cast<int>(a.size()), endB = static_cast<int>(b.size());
    const auto at = [](const std::vector<unsigned>& list, int i) { return list[static_cast<std::size_t>(i)]; };
    Pairs pairs;
    while (head < endA && head < endB && at(a, head) == at(b, head)) {
        pairs.emplace_back(head, head);
        ++head;
    }
    Pairs tail;
    while (endA > head && endB > head && at(a, endA - 1) == at(b, endB - 1)) tail.emplace_back(--endA, --endB);
    const int n = endA - head, m = endB - head;
    if (n && m) {
        const int most = std::min(n + m, mostEdits);
        std::vector<int> far(static_cast<std::size_t>(2 * most + 3));
        const auto reach = [&](int k) -> int& { return far[static_cast<std::size_t>(k + most + 1)]; };
        // Before each round: the furthest x of the diagonals the round can come from.
        std::vector<std::vector<int>> trace;
        int found = -1;
        for (int d = 0; d <= most && found < 0; ++d) {
            trace.emplace_back(far.begin() + (most - d), far.begin() + (most + d + 3));
            for (int k = -d; k <= d; k += 2) {
                int x = k == -d || (k != d && reach(k - 1) < reach(k + 1)) ? reach(k + 1) : reach(k - 1) + 1;
                const int from = x;
                while (x < n && x - k < m && at(a, head + x) == at(b, head + x - k)) ++x;
                reach(k) = x;
                work -= x - from + 1;
                if (x >= n && x - k >= m) {
                    found = d;
                    break;
                }
            }
            if (work < 0) return std::nullopt;
        }
        if (found < 0) return std::nullopt;
        Pairs middle;
        for (int d = found, x = n, y = m; d >= 0; --d) {
            const auto& before = trace[static_cast<std::size_t>(d)];
            const auto old = [&](int k) { return before[static_cast<std::size_t>(k + d + 1)]; };
            const int k = x - y;
            const int previous = k == -d || (k != d && old(k - 1) < old(k + 1)) ? k + 1 : k - 1;
            const int fromX = d ? old(previous) : 0, fromY = d ? fromX - previous : 0;
            while (x > fromX && y > fromY) {
                --x, --y;
                middle.emplace_back(head + x, head + y);
            }
            x = fromX, y = fromY;
        }
        pairs.insert(pairs.end(), middle.rbegin(), middle.rend());
    }
    pairs.insert(pairs.end(), tail.rbegin(), tail.rend());
    return pairs;
}

bool space(char16_t c) { return c == u' ' || c == u'\t' || c == 0xa0 || c == 0x3000; }
// Characters of writing without spaces between words stand alone.
bool single(char16_t c) {
    return (c < 0x80 && !(c >= u'0' && c <= u'9') && !(c >= u'a' && c <= u'z') && !(c >= u'A' && c <= u'Z') && c != u'_') ||
           (c >= 0x2010 && c <= 0x205f) || (c >= 0x3001 && c <= 0x30ff) || (c >= 0x3400 && c <= 0x9fff) || (c >= 0xff01 && c <= 0xff0f);
}
// The end of each word, run of spaces and mark.
std::vector<int> words(std::u16string_view text) {
    std::vector<int> ends;
    for (std::size_t i = 0; i < text.size();) {
        const auto first = text[i++];
        if (space(first)) while (i < text.size() && space(text[i])) ++i;
        else if (!single(first)) while (i < text.size() && !space(text[i]) && !single(text[i])) ++i;
        ends.push_back(static_cast<int>(i));
    }
    return ends;
}

// Numbers for equal pieces of text.
class Names {
public:
    unsigned of(std::u16string_view text) { return known_.try_emplace(text, static_cast<unsigned>(known_.size())).first->second; }
private:
    std::unordered_map<std::u16string_view, unsigned> known_;
};

struct Piece {
    int start{}, end{};
    std::optional<Mark> kind;  // Empty: the same in both, with offsets in the version.
};

std::vector<Piece> compareWords(std::u16string_view then, std::u16string_view now, long long& work) {
    const auto a = words(then), b = words(now);
    Names names;
    const auto number = [&](std::u16string_view text, const std::vector<int>& ends) {
        std::vector<unsigned> list;
        int start{};
        for (const auto end : ends) {
            list.push_back(names.of(text.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start))));
            start = end;
        }
        return list;
    };
    const auto pairs = common(number(then, a), number(now, b), work);
    if (!pairs) return {};
    const auto offset = [](const std::vector<int>& ends, int i) { return i ? ends[static_cast<std::size_t>(i - 1)] : 0; };
    // Same runs as [start,end) offsets in both texts.
    struct Run { int a, endA, b, endB; };
    std::vector<Run> runs;
    for (const auto& [i, j] : *pairs) {
        const Run next{offset(a, i), offset(a, i + 1), offset(b, j), offset(b, j + 1)};
        if (!runs.empty() && runs.back().endA == next.a && runs.back().endB == next.b) {
            runs.back().endA = next.endA;
            runs.back().endB = next.endB;
        } else runs.push_back(next);
    }
    const int sizeA = static_cast<int>(then.size()), sizeB = static_cast<int>(now.size());
    // A lone space between two changes reads better as part of them.
    std::erase_if(runs, [&](const Run& run) {
        return run.a && run.b && run.endA < sizeA && run.endB < sizeB &&
               std::ranges::all_of(then.substr(static_cast<std::size_t>(run.a), static_cast<std::size_t>(run.endA - run.a)), space);
    });
    int kept{};
    for (const auto& run : runs)
        for (int i = run.a; i < run.endA; ++i) kept += !space(then[static_cast<std::size_t>(i)]);
    // Little in common: two whole paragraphs are easier to read than scattered words.
    if (sizeA && sizeB && kept * 4 < std::max(sizeA, sizeB)) return {};
    std::vector<Piece> pieces;
    int atA{}, atB{};
    const auto changes = [&](int toA, int toB) {
        if (atA < toA) pieces.push_back({atA, toA, Mark::removed});
        if (atB < toB) pieces.push_back({atB, toB, Mark::added});
    };
    for (const auto& run : runs) {
        changes(run.a, run.b);
        pieces.push_back({run.a, run.endA, {}});
        atA = run.endA, atB = run.endB;
    }
    changes(sizeA, sizeB);
    return pieces;
}

class Builder {
public:
    explicit Builder(Comparison& out) : out_(out) {}

    void whole(const Block& block, std::optional<Mark> kind) {
        line(block.style);
        const bool blank = block.text.empty() && kind && *kind != Mark::other;
        if (blank) mark(u"\u00b6", *kind);
        else piece(block, 0, static_cast<int>(block.text.size()), kind);
    }

    void matched(const Block& then, const Block& now) {
        if (then.text == now.text) {
            const bool same = alike(then, now);
            out_.restyled += !same;
            return whole(then, same ? std::nullopt : std::optional(Mark::other));
        }
        if (then.text.size() > longest || now.text.size() > longest) {
            ++out_.coarse;
            return whole(then, Mark::other);
        }
        ++out_.edited;
        const auto pieces = out_.marks.size() < mostMarks ? compareWords(then.text, now.text, work_) : std::vector<Piece>{};
        if (pieces.empty()) {
            if (!then.text.empty()) whole(then, Mark::removed);
            if (!now.text.empty()) whole(now, Mark::added);
            return;
        }
        line(then.style);
        for (const auto& p : pieces) piece(p.kind == Mark::added ? now : then, p.start, p.end, p.kind);
    }

    long long& work() { return work_; }

private:
    void line(const BlockStyle& style) {
        if (!out_.page.styles.empty()) out_.page.text += u'\n';
        out_.page.styles.push_back(style);
    }
    void mark(std::u16string_view text, std::optional<Mark> kind) {
        const int start = static_cast<int>(out_.page.text.size());
        out_.page.text += text;
        const int end = static_cast<int>(out_.page.text.size());
        if (!kind || start == end) return;
        auto& marks = out_.marks;
        if (!marks.empty() && marks.back().kind == *kind && (marks.back().end == start ||
            (marks.back().end + 1 == start && out_.page.text[static_cast<std::size_t>(start - 1)] == u'\n'))) marks.back().end = end;
        else marks.push_back({start, end, *kind});
    }
    void piece(const Block& block, int start, int end, std::optional<Mark> kind) {
        const int shift = static_cast<int>(out_.page.text.size()) - start;
        for (const auto& span : block.spans) {
            const int from = std::max(span.start, start), to = std::min(span.end, end);
            if (from < to) out_.page.spans.push_back({from + shift, to + shift, span.kind, span.value});
        }
        mark(block.text.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start)), kind);
    }

    Comparison& out_;
    long long work_ = mostWork;
};

// Paragraphs with the same id that also kept their order: the most of them (longest increasing run).
Pairs kept(const std::vector<Block>& then, const std::vector<Block>& now) {
    std::unordered_map<BlockId, int> places;
    for (std::size_t j = 0; j < now.size(); ++j) if (now[j].id > 0) places.emplace(now[j].id, static_cast<int>(j));
    Pairs all;
    for (std::size_t i = 0; i < then.size(); ++i) {
        const auto found = places.find(then[i].id);
        if (found == places.end()) continue;
        all.emplace_back(static_cast<int>(i), found->second);
        places.erase(found);
    }
    std::vector<int> ends, before(all.size(), -1);
    for (int i = 0; i < static_cast<int>(all.size()); ++i) {
        const auto place = [&](int entry) { return all[static_cast<std::size_t>(entry)].second; };
        const auto at = std::ranges::lower_bound(ends, place(i), {}, place);
        if (at != ends.begin()) before[static_cast<std::size_t>(i)] = *(at - 1);
        if (at == ends.end()) ends.push_back(i);
        else *at = i;
    }
    Pairs result;
    for (int i = ends.empty() ? -1 : ends.back(); i >= 0; i = before[static_cast<std::size_t>(i)]) result.push_back(all[static_cast<std::size_t>(i)]);
    std::ranges::reverse(result);
    return result;
}
}

Comparison compareNotes(const Note& then, const Note& now) {
    const auto thenText = units(then.body), nowText = units(now.body);
    const auto a = split(then, thenText), b = split(now, nowText);
    Comparison out;
    out.title = then.manualTitle != now.manualTitle;
    out.details = then.appearance != now.appearance || then.source != now.source ||
        !std::ranges::equal(then.annotations, now.annotations, [](const Annotation& x, const Annotation& y) {
            return x.question == y.question && x.label == y.label && (x.at < 0) == (y.at < 0);
        });
    Builder build(out);
    Names names;
    int atA{}, atB{};
    const auto block = [](const std::vector<Block>& list, int i) -> const Block& { return list[static_cast<std::size_t>(i)]; };
    // Paragraphs between two pairs. As many on both sides are taken as the same ones, rewritten.
    const auto rest = [&](int toA, int toB) {
        if (toA - atA == toB - atB) {
            while (atA < toA) build.matched(block(a, atA++), block(b, atB++));
            return;
        }
        out.removed += toA - atA;
        out.added += toB - atB;
        while (atA < toA) build.whole(block(a, atA++), Mark::removed);
        while (atB < toB) build.whole(block(b, atB++), Mark::added);
    };
    const auto gap = [&](int toA, int toB) {
        if (atA < toA && atB < toB) {
            const auto number = [&](const std::vector<Block>& list, int from, int to) {
                std::vector<unsigned> result;
                for (int i = from; i < to; ++i) result.push_back(names.of(block(list, i).text));
                return result;
            };
            const int fromA = atA, fromB = atB;
            if (const auto pairs = common(number(a, atA, toA), number(b, atB, toB), build.work())) for (const auto& [i, j] : *pairs) {
                rest(fromA + i, fromB + j);
                build.matched(block(a, atA++), block(b, atB++));
            }
        }
        rest(toA, toB);
    };
    for (const auto& [i, j] : kept(a, b)) {
        gap(i, j);
        build.matched(block(a, atA++), block(b, atB++));
    }
    gap(static_cast<int>(a.size()), static_cast<int>(b.size()));
    return out;
}
}
