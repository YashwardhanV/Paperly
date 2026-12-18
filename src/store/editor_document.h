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

class EditorDocument {
public:
    void reset(std::u16string text = {}, std::vector<BlockId> blocks = {}, std::vector<InlineSpan> spans = {},
               std::vector<BlockStyle> styles = {}, std::vector<Annotation> annotations = {});
    const std::vector<Annotation>& annotations() const { return annotations_; }
    void annotate(TextRange selection, std::size_t index, std::optional<Annotation> value);
    bool replace(TextRange range, const std::u16string& text, TextRange selection, bool typing = false,
                 std::optional<Role> role = {}, unsigned inlineMask = 0);
    bool format(TextRange selection, BlockStyle value, bool setRole, bool setAlignment, int nest = 0);
    bool toggle(TextRange selection, SpanKind kind);
    bool marked(TextRange range, SpanKind kind) const;
    bool indentCode(TextRange selection, bool outdent, TextRange& result);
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

    void formatHistory(TextRange selection);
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
