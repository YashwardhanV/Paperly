#pragma once

#include "note.h"

#include <cstddef>
#include <deque>

namespace paperly {
struct TextRange {
    int start{};
    int end{};
};

struct HistoryEdit {
    TextRange replaced;
    int inserted{};
};

// A typed shortcut (U3): the characters that asked for formatting, and the formatting.
struct Shortcut {
    // Typed characters to remove: ascending, not overlapping, inside one paragraph.
    std::vector<TextRange> cuts;
    // Text placed where the first cut was, such as today's date from the slash menu.
    std::u16string insert{};
    // The paragraph's new role.
    std::optional<Role> role{};
    // Marks the text between the first and the last cut.
    std::optional<SpanKind> kind{};
    // For a task: already done.
    bool done{};
    // The note that insert links to, as a link span's value (U6).
    std::string link{};
};

// Text with its formatting: one style per line, and spans at offsets in text.
struct Formatted {
    std::u16string text;
    std::vector<BlockStyle> styles;
    std::vector<InlineSpan> spans;
};

class EditorDocument {
public:
    void reset(std::u16string text = {}, std::vector<BlockId> blocks = {}, std::vector<InlineSpan> spans = {},
               std::vector<BlockStyle> styles = {}, std::vector<Annotation> annotations = {});
    const std::vector<Annotation>& annotations() const { return annotations_; }
    void annotate(TextRange selection, std::size_t index, std::optional<Annotation> value);
    // Records a grade. It is not an edit: it also reaches the undo snapshots, so undoing or
    // redoing text never takes a review back. False when the question is not in this note.
    bool reviewed(const ReviewState& state);
    bool replace(TextRange range, const std::u16string& text, TextRange selection, bool typing = false,
                 std::optional<Role> role = {}, unsigned inlineMask = 0);
    bool format(TextRange selection, BlockStyle value, bool setRole, bool setAlignment, int nest = 0);
    bool toggle(TextRange selection, SpanKind kind);
    // Links the selected text to value, a note's id as text (U6). An empty value removes every link
    // the selection touches, whole. False when nothing changes.
    bool link(TextRange selection, const std::string& value);
    // The link that holds all of range, or nullptr. A caret at either end of a link is outside it.
    const InlineSpan* linkAt(TextRange range) const;
    // Marks the tasks in range done, or not done when they all are. selection is what undo
    // brings back: a click on a box leaves the caret where it was. False without a task.
    bool toggleDone(TextRange range, TextRange selection);
    bool marked(TextRange range, SpanKind kind) const;
    bool indentCode(TextRange selection, bool outdent, TextRange& result);
    // Applies a typed shortcut as one undo step: undo restores the typed characters with the
    // paragraph's style and spans, and redo applies it again. selection is the selection the
    // shortcut was typed with. Returns the caret afterwards, or -1 when the shortcut does not
    // fit the text, which is then unchanged.
    int convert(const Shortcut& shortcut, TextRange selection);
    // Swaps text that was just pasted into range for its formatted form, as an undo step of its
    // own: undo gives the plain text back. A heading, list item, quote or code never merges with
    // the paragraph around it. Returns the caret after the paste and the end of the changed text,
    // or nothing when value does not fit, and then the document is unchanged.
    std::optional<TextRange> reformat(TextRange range, const Formatted& value);
    // Sets the style of the paragraph the last edit created, without an undo step of its own:
    // undoing that edit removes the paragraph, and redoing it restores this style with it.
    void settle(std::size_t block, BlockStyle style) {
        if (block < styles_.size()) styles_[block] = style;
    }
    const std::vector<BlockStyle>& styles() const { return styles_; }
    std::size_t blockAt(int position) const;
    int start(std::size_t i) const {
        if (i >= starts_.size()) return static_cast<int>(text_.size());
        return starts_[i] + (i >= shiftFrom_ ? shift_ : 0);
    }
    std::size_t lastSelected(TextRange range) const {
        return blockAt(range.end > range.start ? range.end - 1 : range.start);
    }
    bool reconcile(const std::u16string& actual, TextRange hint, TextRange selection);
    bool undo(TextRange& selection, HistoryEdit* edit = nullptr);
    bool redo(TextRange& selection, HistoryEdit* edit = nullptr);
    void breakTyping() { typing_ = false; }
    void acknowledge(const std::vector<BlockId>& sent, const std::vector<BlockId>& committed);

    const std::u16string& text() const { return text_; }
    const std::vector<BlockId>& blocks() const { return blocks_; }
    const std::vector<InlineSpan>& spans() const { return spans_; }
    std::size_t undoBytes() const { return historyBytes_; }
    bool canRetain(TextRange range) const;

private:
    struct Change {
        TextRange range;
        TextRange selection;
        std::u16string text;
        std::vector<BlockId> blocks;
        std::vector<InlineSpan> spans;
        std::vector<BlockStyle> styles;
        bool formatting{};
        std::vector<Annotation> annotations{};
        std::size_t bytes() const;
    };

    void formatHistory(TextRange selection) { formatHistory(selection, selection); }
    void formatHistory(TextRange range, TextRange selection);
    void discardRedo();
    void moveShift(std::size_t boundary);
    Change apply(TextRange range, const std::u16string& text, TextRange selection,
                 const std::vector<BlockId>* identities = nullptr, const std::vector<InlineSpan>* spans = nullptr);
    bool step(std::deque<Change>& source, std::deque<Change>& destination, TextRange& selection, HistoryEdit* edit);
    void retain(std::deque<Change>& history, Change change);

    std::u16string text_;
    std::vector<BlockId> blocks_;
    std::vector<int> starts_;
    std::vector<InlineSpan> spans_;
    std::vector<BlockStyle> styles_;
    std::vector<Annotation> annotations_;
    std::deque<Change> undo_, redo_;
    std::size_t shiftFrom_{}, historyBytes_{};
    int shift_{};
    BlockId nextId_{};
    bool typing_{};
};
}
