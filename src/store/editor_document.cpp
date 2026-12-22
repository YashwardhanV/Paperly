#include "editor_document.h"
#include "document_store.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace paperly {
namespace {
constexpr std::size_t undoLimit = 4 * 1024 * 1024;
constexpr std::size_t undoGroups = 100;

bool betweenSurrogates(const std::u16string& text, int position) {
    if (position <= 0 || static_cast<std::size_t>(position) >= text.size()) return false;
    const auto value = text[position];
    return value >= 0xdc00 && value <= 0xdfff;
}

std::size_t annotationBytes(const std::vector<Annotation>& annotations) {
    std::size_t bytes = annotations.capacity() * sizeof(Annotation);
    for (const auto& a : annotations) bytes += a.label.capacity() + a.review.due.capacity() + a.context.capacity() * sizeof(char16_t);
    return bytes;
}

std::vector<InlineSpan> rebase(std::vector<InlineSpan> spans, TextRange range, int inserted) {
    std::vector<InlineSpan> result;
    const int delta = inserted - (range.end - range.start);
    for (auto& span : spans) {
        if (span.end <= range.start) {
            result.push_back(std::move(span));
        } else if (span.start >= range.end) {
            span.start += delta;
            span.end += delta;
            result.push_back(std::move(span));
        } else if (span.kind == SpanKind::link && !inserted && span.start < range.start && span.end > range.end) {
            // A link stays one link when text inside it is deleted.
            span.end += delta;
            result.push_back(std::move(span));
        } else {
            if (span.start < range.start) result.push_back({span.start, range.start, span.kind, span.value});
            if (span.end > range.end) {
                span.start = range.start + inserted;
                span.end += delta;
                result.push_back(std::move(span));
            }
        }
    }
    return result;
}
}

std::size_t EditorDocument::Change::bytes() const {
    auto size = annotationBytes(annotations) + sizeof(Change) + text.capacity() * sizeof(char16_t) + blocks.capacity() * sizeof(BlockId) +
                spans.capacity() * sizeof(InlineSpan) + styles.capacity() * sizeof(BlockStyle);
    for (const auto& span : spans) size += span.value.capacity();
    return size;
}

bool EditorDocument::canRetain(TextRange range) const {
    auto bytes = annotationBytes(annotations_) + sizeof(Change) + static_cast<std::size_t>(range.end - range.start) * sizeof(char16_t) +
                 (blockAt(range.end) - blockAt(range.start) + 1) * (sizeof(BlockId) + sizeof(BlockStyle)) + spans_.size() * sizeof(InlineSpan);
    for (const auto& span : spans_) bytes += span.value.size();
    return bytes + 1024 <= undoLimit;
}

void EditorDocument::reset(std::u16string text, std::vector<BlockId> blocks, std::vector<InlineSpan> spans,
                           std::vector<BlockStyle> styles, std::vector<Annotation> annotations) {
    annotations_ = std::move(annotations);
    starts_.assign(1, 0);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == u'\n') starts_.push_back(static_cast<int>(i + 1));
    }
    nextId_ = 0;
    if (blocks.empty()) {
        while (blocks.size() < starts_.size()) blocks.push_back(--nextId_);
    } else if (blocks.size() != starts_.size()) {
        throw std::logic_error("Block identities do not match the editor text");
    }
    if (styles.empty()) styles.resize(starts_.size());
    if (styles.size() != starts_.size()) throw std::logic_error("Invalid paragraph styles");
    styles_ = std::move(styles);
    text_ = std::move(text);
    blocks_ = std::move(blocks);
    spans_ = std::move(spans);
    undo_.clear();
    redo_.clear();
    shiftFrom_ = starts_.size();
    historyBytes_ = 0;
    shift_ = 0;
    typing_ = false;
}

std::size_t EditorDocument::blockAt(int position) const {
    std::size_t first{}, last = starts_.size();
    while (first < last) {
        const auto middle = first + (last - first) / 2;
        const int start = starts_[middle] + (middle >= shiftFrom_ ? shift_ : 0);
        if (start <= position) first = middle + 1;
        else last = middle;
    }
    return first - 1;
}

void EditorDocument::moveShift(std::size_t boundary) {
    // Offsets beyond the edit carry one shared displacement. Nearby keystrokes touch only their own block.
    while (shiftFrom_ < boundary) starts_[shiftFrom_++] += shift_;
    while (shiftFrom_ > boundary) starts_[--shiftFrom_] -= shift_;
}

EditorDocument::Change EditorDocument::apply(TextRange range, const std::u16string& inserted, TextRange selection,
                                             const std::vector<BlockId>* identities,
                                             const std::vector<InlineSpan>* spans) {
    if (range.start < 0 || range.start > range.end || range.end > static_cast<int>(text_.size()) ||
        betweenSurrogates(text_, range.start) || betweenSurrogates(text_, range.end)) {
        throw std::logic_error("Invalid editor range");
    }
    const auto first = blockAt(range.start);
    const auto last = blockAt(range.end);
    const auto end = range.start + static_cast<int>(inserted.size());
    Change inverse{{range.start, end}, selection, text_.substr(range.start, range.end - range.start),
                   {blocks_.begin() + first + 1, blocks_.begin() + last + 1}, spans_,
                   {styles_.begin() + first, styles_.begin() + last + 1}, false, annotations_};

    // Enter at the start of a done task pushes its text down, and the done state goes with it.
    const bool doneMoves = first == last && styles_[first].done && range.start == start(first) &&
                           range.end < start(first + 1) - (first + 1 < blocks_.size() ? 1 : 0);

    std::vector<int> newStarts;
    for (std::size_t i = 0; i < inserted.size(); ++i) {
        if (inserted[i] == u'\n') newStarts.push_back(range.start + static_cast<int>(i + 1));
    }
    std::vector<BlockId> newIds;
    if (identities) newIds = *identities;
    else while (newIds.size() < newStarts.size()) newIds.push_back(--nextId_);
    if (newIds.size() != newStarts.size()) throw std::logic_error("Undo identities do not match the edit");

    auto newSpans = spans ? *spans : rebase(spans_, range, static_cast<int>(inserted.size()));
    // Reserve before changing the document so allocation failure leaves the projection intact.
    starts_.reserve(starts_.size() - (last - first) + newStarts.size());
    blocks_.reserve(blocks_.size() - (last - first) + newIds.size());
    styles_.reserve(starts_.size() - (last - first) + newIds.size());
    auto revised = annotations_;
    if (!identities) for (auto& a : revised) {
        if (a.at < 0) continue;
        const auto i = blockAt(a.at);
        const int begin = start(i);
        const int finish = start(i + 1) - (i + 1 < blocks_.size() ? 1 : 0);
        if (range.start < range.end && range.start <= begin && range.end >= finish) {
            int until = std::min(finish, begin + 96);
            if (betweenSurrogates(text_, until)) --until;
            a.context = text_.substr(begin, until - begin);
            a.at = -1;
        } else if (a.at >= range.end) {
            a.at += end - range.end;
        } else if (a.at >= range.start) {
            a.at = range.end < finish ? end : range.start;
        }
    }
    text_.replace(range.start, range.end - range.start, inserted);
    moveShift(last + 1);
    shift_ += end - range.end;
    shiftFrom_ = first + 1 + newStarts.size();
    starts_.erase(starts_.begin() + first + 1, starts_.begin() + last + 1);
    starts_.insert(starts_.begin() + first + 1, newStarts.begin(), newStarts.end());
    blocks_.erase(blocks_.begin() + first + 1, blocks_.begin() + last + 1);
    blocks_.insert(blocks_.begin() + first + 1, newIds.begin(), newIds.end());
    auto inherited = styles_[first];
    inherited.done = false;     // A new item starts unticked.
    styles_.erase(styles_.begin() + first + 1, styles_.begin() + last + 1);
    styles_.insert(styles_.begin() + first + 1, newIds.size(), inherited);
    if (doneMoves && !newIds.empty()) std::swap(styles_[first].done, styles_[first + newIds.size()].done);
    spans_ = std::move(newSpans);
    annotations_ = std::move(revised);
    return inverse;
}

void EditorDocument::retain(std::deque<Change>& history, Change change) {
    const auto bytes = change.bytes();
    if (bytes > undoLimit) {
        if (&history == &undo_) undo_.clear();
        redo_.clear();
        historyBytes_ = 0;
        for (const auto& retained : undo_) historyBytes_ += retained.bytes();
        return;
    }
    while (historyBytes_ + bytes > undoLimit || undo_.size() + redo_.size() >= undoGroups) {
        auto& oldest = undo_.empty() ? redo_ : undo_;
        historyBytes_ -= oldest.front().bytes();
        oldest.pop_front();
    }
    history.push_back(std::move(change));
    historyBytes_ += bytes;
}

void EditorDocument::discardRedo() {
    for (const auto& change : redo_) historyBytes_ -= change.bytes();
    redo_.clear();
}

void EditorDocument::formatHistory(TextRange range, TextRange selection) {
    breakTyping();
    discardRedo();
    retain(undo_, {range, selection, {}, {}, spans_,
                   {styles_.begin() + blockAt(range.start), styles_.begin() + lastSelected(range) + 1}, true, annotations_});
}

void EditorDocument::annotate(TextRange selection, std::size_t index, std::optional<Annotation> value) {
    if (index > annotations_.size() || (!value && index == annotations_.size())) return;
    if (value && value->question && !value->review.key) value->review.key = newReviewKey();
    formatHistory(selection);
    if (!value) annotations_.erase(annotations_.begin() + index);
    else if (index == annotations_.size()) annotations_.push_back(std::move(*value));
    else annotations_[index] = std::move(*value);
}

bool EditorDocument::reviewed(const ReviewState& state) {
    auto update = [&state](std::vector<Annotation>& annotations) {
        for (auto& a : annotations) if (a.question && a.review.key == state.key) {
            if (a.review.reviews < state.reviews) a.review = state;
            return true;
        }
        return false;
    };
    const bool found = update(annotations_);
    for (auto* history : {&undo_, &redo_}) for (auto& change : *history) {
        historyBytes_ -= change.bytes();
        update(change.annotations);
        historyBytes_ += change.bytes();
    }
    return found;
}

bool EditorDocument::format(TextRange selection, BlockStyle value, bool setRole, bool setAlignment, int nest) {
    bool changed = false;
    for (auto i = blockAt(selection.start); i <= lastSelected(selection); ++i) {
        auto style = styles_[i];
        if (setRole) {
            style.role = value.role;
            if (!nests(style.role)) style.depth = 0;
            if (style.role != Role::task) style.done = false;
        }
        if (setAlignment) style.alignment = value.alignment;
        if (nest && nests(style.role)) style.depth = std::clamp(style.depth + nest, 0, 6);
        if (style == styles_[i]) continue;
        if (!changed) formatHistory(selection);
        changed = true;
        styles_[i] = style;
    }
    return changed;
}

bool EditorDocument::marked(TextRange range, SpanKind kind) const {
    // SQLite stores spans per paragraph. A continuous selection can therefore
    // be covered by several segments with unstyled LF separators on reopen.
    std::vector<TextRange> runs;
    for (const auto& span : spans_) {
        if (span.kind != kind || span.end <= range.start || span.start >= range.end) continue;
        if (span.start <= range.start && span.end >= range.end) return true;
        runs.push_back({span.start, span.end});
    }
    if (runs.empty()) return false;
    std::ranges::sort(runs, {}, &TextRange::start);
    auto covered = range.start;
    for (const auto& run : runs) {
        while (covered < run.start && text_[covered] == u'\n') ++covered;
        if (covered < run.start) return false;
        covered = std::max(covered, run.end);
    }
    while (covered < range.end && text_[covered] == u'\n') ++covered;
    return covered >= range.end;
}

bool EditorDocument::toggle(TextRange selection, SpanKind kind) {
    if (selection.start >= selection.end || betweenSurrogates(text_, selection.start) ||
        betweenSurrogates(text_, selection.end)) return false;
    const bool remove = marked(selection, kind);
    std::vector<InlineSpan> next;
    for (const auto& span : spans_) {
        if (span.kind != kind || span.start >= selection.end || span.end <= selection.start) next.push_back(span);
        else {
            if (span.start < selection.start) next.push_back({span.start, selection.start, kind, span.value});
            if (span.end > selection.end) next.push_back({selection.end, span.end, kind, span.value});
        }
    }
    if (!remove) next.push_back({selection.start, selection.end, kind, {}});
    formatHistory(selection);
    spans_ = std::move(next);
    return true;
}

bool EditorDocument::link(TextRange selection, const std::string& value) {
    if (selection.start < 0 || selection.start > selection.end || selection.end > static_cast<int>(text_.size()) ||
        betweenSurrogates(text_, selection.start) || betweenSurrogates(text_, selection.end)) return false;
    if (!value.empty() && selection.start == selection.end) return false;
    std::vector<InlineSpan> next;
    bool touched = false;
    for (const auto& span : spans_) {
        const bool overlaps = selection.start == selection.end ? span.start < selection.start && span.end > selection.start :
                              span.start < selection.end && span.end > selection.start;
        if (span.kind != SpanKind::link || !overlaps) {
            next.push_back(span);
            continue;
        }
        touched = true;
        if (value.empty()) continue;
        if (span.start < selection.start) next.push_back({span.start, selection.start, span.kind, span.value});
        if (span.end > selection.end) next.push_back({selection.end, span.end, span.kind, span.value});
    }
    if (value.empty() && !touched) return false;
    if (!value.empty()) next.push_back({selection.start, selection.end, SpanKind::link, value});
    formatHistory(selection);
    spans_ = std::move(next);
    return true;
}

const InlineSpan* EditorDocument::linkAt(TextRange range) const {
    const bool caret = range.start == range.end;
    for (const auto& span : spans_)
        if (span.kind == SpanKind::link && (caret ? span.start < range.start && span.end > range.start :
                                                    span.start <= range.start && span.end >= range.end)) return &span;
    return nullptr;
}

bool EditorDocument::toggleDone(TextRange range, TextRange selection) {
    if (styles_.empty()) return false;
    const auto first = blockAt(range.start), last = lastSelected(range);
    bool any = false, all = true;
    for (auto i = first; i <= last; ++i) {
        if (styles_[i].role != Role::task) continue;
        any = true;
        all = all && styles_[i].done;
    }
    if (!any) return false;
    formatHistory(range, selection);
    for (auto i = first; i <= last; ++i) if (styles_[i].role == Role::task) styles_[i].done = !all;
    return true;
}

bool EditorDocument::indentCode(TextRange selection, bool outdent, TextRange& result) {
    const auto first = blockAt(selection.start), last = lastSelected(selection);
    const TextRange range{start(first), start(last)};
    auto replacement = text_.substr(range.start, range.end - range.start);
    auto spans = spans_;
    auto adjusted = annotations_;
    result = selection;
    // Include the indentation on the last selected line, preserving every block ID.
    auto end = range.end;
    for (auto i = last + 1; i-- > first;) {
        const int at = start(i);
        if (styles_[i].role != Role::code) continue;
        int count = 0;
        if (outdent) {
            if (text_[at] == u'\t') count = 1;
            else while (count < 4 && text_[at + count] == u' ') ++count;
            if (!count) continue;
            if (i == last) {
                replacement.append(text_, at, count);
                end += count;
            }
        }
        const int delta = outdent ? -count : 1;
        replacement.replace(at - range.start, count, outdent ? u"" : u"\t");
        spans = rebase(std::move(spans), {at, at + count}, outdent ? 0 : 1);
        for (auto& a : adjusted) if (a.at >= at) a.at = std::max(at, a.at + delta);
        for (auto* pos : {&result.start, &result.end}) {
            if (*pos >= at) *pos = std::max(at, *pos + delta);
        }
    }
    if (text_.compare(range.start, end - range.start, replacement) == 0) return false;
    const std::vector<BlockId> ids(blocks_.begin() + first + 1, blocks_.begin() + last + 1);
    auto inverse = apply({range.start, end}, replacement, selection, &ids, &spans);
    annotations_ = std::move(adjusted);
    std::copy(inverse.styles.begin(), inverse.styles.end(), styles_.begin() + first);
    breakTyping();
    discardRedo();
    retain(undo_, std::move(inverse));
    return true;
}

int EditorDocument::convert(const Shortcut& shortcut, TextRange selection) {
    const auto& cuts = shortcut.cuts;
    if (cuts.empty() || shortcut.insert.find(u'\n') != std::u16string::npos) return -1;
    const int size = static_cast<int>(text_.size());
    int previous = 0;
    for (const auto& cut : cuts) {
        if (cut.start < previous || cut.start > cut.end || cut.end > size || betweenSurrogates(text_, cut.start) ||
            betweenSurrogates(text_, cut.end)) return -1;
        if (std::find(text_.begin() + cut.start, text_.begin() + cut.end, u'\n') != text_.begin() + cut.end) return -1;
        previous = cut.end;
    }
    const TextRange range{cuts.front().start, cuts.back().end};
    const auto block = blockAt(range.start);
    if (blockAt(range.end) != block || betweenSurrogates(text_, selection.start) || betweenSurrogates(text_, selection.end))
        return -1;
    const int inserted = static_cast<int>(shortcut.insert.size());
    // Where an old position lands: removed characters collapse onto their cut, and the
    // inserted text sits at the first cut.
    const auto map = [&](int x) {
        int delta = 0;
        for (std::size_t i = 0; i < cuts.size(); ++i) {
            const int added = i == 0 ? inserted : 0;
            if (x <= cuts[i].start) return x + delta;
            if (x < cuts[i].end) return cuts[i].start + delta + added;
            delta += added - (cuts[i].end - cuts[i].start);
        }
        return x + delta;
    };
    auto replacement = shortcut.insert;
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i)
        replacement.append(text_, cuts[i].end, cuts[i + 1].start - cuts[i].end);
    std::vector<InlineSpan> spans;
    spans.reserve(spans_.size() + 1);
    for (const auto& span : spans_) {
        InlineSpan moved = span;
        moved.start = map(span.start);
        moved.end = map(span.end);
        if (moved.start < moved.end) spans.push_back(std::move(moved));
    }
    if (shortcut.kind) {
        const int from = map(cuts.front().end), to = map(cuts.back().start);
        if (cuts.size() < 2 || from >= to) return -1;
        spans.push_back({from, to, *shortcut.kind, {}});
    }
    if (!shortcut.link.empty()) {
        if (!inserted) return -1;
        spans.push_back({range.start, range.start + inserted, SpanKind::link, shortcut.link});
    }
    auto annotations = annotations_;
    for (auto& a : annotations) if (a.at >= 0) a.at = map(a.at);
    const std::vector<BlockId> none;
    auto inverse = apply(range, replacement, selection, &none, &spans);
    annotations_ = std::move(annotations);
    if (shortcut.role) {
        auto& style = styles_[block];
        style.role = *shortcut.role;
        if (!nests(style.role)) style.depth = 0;
        style.done = style.role == Role::task && shortcut.done;
    }
    breakTyping();
    discardRedo();
    retain(undo_, std::move(inverse));
    return map(selection.end);
}

std::optional<TextRange> EditorDocument::reformat(TextRange range, const Formatted& value) {
    const auto lines = static_cast<std::size_t>(std::ranges::count(value.text, u'\n')) + 1;
    if (value.styles.size() != lines || range.start < 0 || range.start > range.end ||
        range.end > static_cast<int>(text_.size()) || betweenSurrogates(text_, range.start) ||
        betweenSurrogates(text_, range.end)) return {};
    const auto first = blockAt(range.start), last = blockAt(range.end);
    const bool head = range.start > start(first);
    const bool tail = range.end < start(last + 1) - (last + 1 < blocks_.size() ? 1 : 0);
    auto text = value.text;
    auto styles = value.styles;
    const auto lastLine = text.rfind(u'\n');
    const bool openEnd = lastLine == std::u16string::npos ? text.empty() : lastLine + 1 == text.size();
    int shift = range.start;
    if (head && styles.front().role != Role::paragraph) {
        text.insert(text.begin(), u'\n');
        styles.insert(styles.begin(), styles_[first]);
        ++shift;
    } else if (head || (lines == 1 && styles.front().role == Role::paragraph)) {
        // Joins the paragraph it was pasted into.
        styles.front() = styles_[first];
    }
    const int caret = range.start + static_cast<int>(text.size());
    if (tail && value.styles.back().role != Role::paragraph) {
        text += u'\n';
        styles.push_back(styles_[last]);
    } else if (tail && openEnd) {
        styles.back() = styles_[last];
    }
    const int end = range.start + static_cast<int>(text.size());
    auto spans = rebase(spans_, range, static_cast<int>(text.size()));
    for (const auto& span : value.spans) spans.push_back({span.start + shift, span.end + shift, span.kind, span.value});
    auto annotations = annotations_;
    for (auto& a : annotations) {
        if (a.at >= range.end && range.end > range.start) a.at += end - range.end;
        else if (a.at > range.start) a.at = std::min(a.at, end);
    }
    auto inverse = apply(range, text, {range.end, range.end}, nullptr, &spans);
    annotations_ = std::move(annotations);
    std::ranges::copy(styles, styles_.begin() + first);
    breakTyping();
    discardRedo();
    retain(undo_, std::move(inverse));
    return TextRange{caret, end};
}

bool EditorDocument::replace(TextRange range, const std::u16string& text, TextRange selection, bool typing,
                             std::optional<Role> role, unsigned inlineMask) {
    if (range.start >= 0 && range.end >= range.start &&
        text_.compare(range.start, range.end - range.start, text) == 0) {
        if (!role) return false;
        return format(range, {*role}, true, false);
    }
    const bool contiguous = typing_ && typing && range.start == range.end && !undo_.empty() &&
                            undo_.back().text.empty() && undo_.back().range.end == range.start;
    // Typing inside a link changes its text, not where it leads.
    std::optional<InlineSpan> link;
    if (typing && range.start == range.end) {
        if (const auto* inside = linkAt(range)) link = *inside;
        for (const auto& span : spans_) {
            if (span.kind != SpanKind::link && span.start < range.start && span.end > range.start)
                inlineMask |= 1u << static_cast<unsigned>(span.kind);
        }
    }
    auto inverse = apply(range, text, selection);
    discardRedo();
    const auto end = inverse.range.end;
    if (role) {
        for (auto i = blockAt(range.start); i <= lastSelected({range.start, end}); ++i) styles_[i] = {*role};
    }
    if (link) {
        std::erase_if(spans_, [&](const InlineSpan& span) {
            return span.kind == SpanKind::link && span.start >= link->start && span.end <= link->end + end - range.start;
        });
        link->end += end - range.start;
        spans_.push_back(std::move(*link));
    }
    if (end > range.start) {
        for (int k = 0; k < 3; ++k) {
            if (!(inlineMask & (1u << k))) continue;
            const auto kind = static_cast<SpanKind>(k);
            const auto previous = std::ranges::find_if(spans_, [&](const auto& span) {
                return span.kind == kind && span.end == range.start;
            });
            if (previous != spans_.end()) previous->end = end;
            else spans_.push_back({range.start, end, kind, {}});
        }
    }
    if (contiguous) undo_.back().range.end = inverse.range.end;
    else retain(undo_, std::move(inverse));
    typing_ = typing;
    return true;
}

bool EditorDocument::reconcile(const std::u16string& actual, TextRange hint, TextRange selection) {
    if (actual == text_) return false;
    const int oldLength = static_cast<int>(text_.size());
    const int newLength = static_cast<int>(actual.size());
    const int inserted = newLength - oldLength + hint.end - hint.start;
    if (hint.start >= 0 && hint.start <= hint.end && hint.end <= oldLength && inserted >= 0 &&
        !betweenSurrogates(text_, hint.start) && !betweenSurrogates(text_, hint.end) &&
        text_.compare(0, hint.start, actual, 0, hint.start) == 0 &&
        text_.compare(hint.end, std::u16string::npos, actual, hint.start + inserted, std::u16string::npos) == 0) {
        return replace(hint, actual.substr(hint.start, inserted), selection);
    }
    int first{};
    while (first < oldLength && first < newLength && text_[first] == actual[first]) ++first;
    while (betweenSurrogates(text_, first) || betweenSurrogates(actual, first)) --first;
    int oldEnd = oldLength;
    int newEnd = newLength;
    while (oldEnd > first && newEnd > first && text_[oldEnd - 1] == actual[newEnd - 1]) {
        --oldEnd;
        --newEnd;
    }
    if (betweenSurrogates(text_, oldEnd) || betweenSurrogates(actual, newEnd)) {
        ++oldEnd;
        ++newEnd;
    }
    return replace({first, oldEnd}, actual.substr(first, newEnd - first), selection);
}

bool EditorDocument::step(std::deque<Change>& source, std::deque<Change>& destination, TextRange& selection, HistoryEdit* edit) {
    breakTyping();
    if (source.empty()) return false;
    const auto& change = source.back();
    const auto first = blockAt(change.range.start);
    Change inverse;
    if (change.formatting) {
        inverse = {change.range, selection, {}, {}, spans_,
                   {styles_.begin() + first, styles_.begin() + first + change.styles.size()}, true, annotations_};
        spans_ = change.spans;
        if (edit) *edit = {{change.range.start, change.range.start}, 0};
    } else {
        inverse = apply(change.range, change.text, selection, &change.blocks, &change.spans);
        if (edit) *edit = {change.range, static_cast<int>(change.text.size())};
    }
    annotations_ = change.annotations;
    std::copy(change.styles.begin(), change.styles.end(), styles_.begin() + first);
    selection = change.selection;
    historyBytes_ -= change.bytes();
    source.pop_back();
    retain(destination, std::move(inverse));
    return true;
}

bool EditorDocument::undo(TextRange& selection, HistoryEdit* edit) { return step(undo_, redo_, selection, edit); }
bool EditorDocument::redo(TextRange& selection, HistoryEdit* edit) { return step(redo_, undo_, selection, edit); }

void EditorDocument::acknowledge(const std::vector<BlockId>& sent, const std::vector<BlockId>& committed) {
    if (sent.size() != committed.size()) throw std::logic_error("The save returned an incomplete block mapping");
    std::unordered_map<BlockId, BlockId> mapping;
    for (std::size_t i = 0; i < sent.size(); ++i) {
        if (sent[i] != committed[i]) mapping.emplace(sent[i], committed[i]);
    }
    if (mapping.empty()) return;
    auto update = [&mapping](std::vector<BlockId>& ids) {
        for (auto& id : ids) {
            const auto found = mapping.find(id);
            if (found != mapping.end()) id = found->second;
        }
    };
    update(blocks_);
    for (auto& change : undo_) update(change.blocks);
    for (auto& change : redo_) update(change.blocks);
}
}
