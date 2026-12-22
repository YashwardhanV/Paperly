#include "shortcuts.h"

#include <algorithm>
#include <array>
#include <cwctype>
#include <string_view>

namespace paperly {
namespace {
bool space(char16_t c) { return c == u' ' || c == u'\t' || c == 0xA0; }

bool wordCharacter(char16_t c) {
    // Surrogates count as letters, so a marker glued to an emoji or a CJK extension
    // character is treated like one glued to a word.
    if (c >= 0xD800 && c <= 0xDFFF) return true;
    return std::iswalnum(static_cast<wint_t>(c)) != 0;
}

int blockEnd(const EditorDocument& doc, std::size_t i) {
    return doc.start(i + 1) - (i + 1 < doc.blocks().size() ? 1 : 0);
}

// marker is "**", "_" or "==": a closing marker just typed, with its opening marker earlier
// in the paragraph, at a word start, around text that neither starts nor ends with a space.
std::optional<Shortcut> inlineMark(const std::u16string& t, int begin, int caret, std::u16string_view marker, SpanKind kind) {
    const int m = static_cast<int>(marker.size());
    const int close = caret - m;
    if (close < begin + m + 1 || t.compare(close, m, marker) != 0) return {};
    const auto last = t[close - 1];
    if (space(last) || last == marker[0]) return {};
    for (int open = close - m - 1; open >= begin; --open) {
        if (t.compare(open, m, marker) != 0) continue;
        const auto first = t[open + m];
        if (space(first) || first == marker[0]) return {};
        if (open > begin && (wordCharacter(t[open - 1]) || t[open - 1] == marker[0])) return {};
        return Shortcut{{{open, open + m}, {close, caret}}, {}, {}, kind};
    }
    return {};
}

struct Language {
    const char16_t* name;
    const char16_t* fence;
};
constexpr std::array<Language, 12> languages{{
    {u"Python", u"python"}, {u"C++", u"cpp"}, {u"Java", u"java"}, {u"C#", u"csharp"}, {u"JavaScript", u"javascript"},
    {u"Rust", u"rust"}, {u"Go", u"go"}, {u"SQL", u"sql"}, {u"HTML", u"html"}, {u"JSON", u"json"},
    {u"PowerShell", u"powershell"}, {u"Shell", u"bash"},
}};

bool contains(std::u16string_view text, std::u16string_view part) { return text.find(part) != std::u16string_view::npos; }

bool startsLine(std::u16string_view text, std::u16string_view part) {
    for (std::size_t at = 0; at < text.size();) {
        auto line = text.substr(at, text.find(u'\n', at) - at);
        while (!line.empty() && space(line.front())) line.remove_prefix(1);
        if (line.starts_with(part)) return true;
        const auto next = text.find(u'\n', at);
        if (next == std::u16string_view::npos) break;
        at = next + 1;
    }
    return false;
}

// Index into languages, or -1. Only strong signs count: a wrong label is worse than "Code".
int detect(std::u16string_view code) {
    if (contains(code, u"#include") || contains(code, u"std::")) return 1;
    if (contains(code, u"using System") || (contains(code, u"namespace ") && contains(code, u"public "))) return 3;
    if (contains(code, u"System.out.") || contains(code, u"public class ") || contains(code, u"public static void")) return 2;
    if (contains(code, u"fn ") && (contains(code, u"let mut ") || contains(code, u"println!"))) return 5;
    if (startsLine(code, u"package main") || (startsLine(code, u"func ") && contains(code, u":="))) return 6;
    if (startsLine(code, u"SELECT ") || startsLine(code, u"INSERT INTO") || startsLine(code, u"CREATE TABLE") ||
        startsLine(code, u"UPDATE ") || startsLine(code, u"select ")) return 7;
    if (startsLine(code, u"def ") || startsLine(code, u"elif ") || (startsLine(code, u"import ") && !contains(code, u";")) ||
        startsLine(code, u"from ") || startsLine(code, u"print(")) return 0;
    if (contains(code, u"console.log") || contains(code, u"=> ") || startsLine(code, u"function ") ||
        startsLine(code, u"const ") || startsLine(code, u"let ")) return 4;
    if (startsLine(code, u"<!DOCTYPE") || startsLine(code, u"<html") || startsLine(code, u"<div")) return 8;
    if ((code.starts_with(u"{") || code.starts_with(u"[")) && contains(code, u"\":")) return 9;
    if (contains(code, u"$env:") || startsLine(code, u"Get-") || startsLine(code, u"Set-") || startsLine(code, u"Write-Host"))
        return 10;
    if (startsLine(code, u"#!/") || startsLine(code, u"$ ") || startsLine(code, u"sudo ") || startsLine(code, u"git ") ||
        startsLine(code, u"cd ") || startsLine(code, u"npm ") || startsLine(code, u"pip ")) return 11;
    return -1;
}

int detect(const EditorDocument& doc, std::size_t first, std::size_t last) {
    // The first 4 KiB is enough to recognise a language and keeps this cheap on a large block.
    const int begin = doc.start(first);
    const int end = std::min(blockEnd(doc, last), begin + 4096);
    if (end <= begin) return -1;
    return detect(std::u16string_view(doc.text()).substr(begin, end - begin));
}
}

std::optional<Shortcut> typedShortcut(const EditorDocument& doc, int caret) {
    const auto& t = doc.text();
    if (caret <= 0 || caret > static_cast<int>(t.size()) || doc.styles().empty()) return {};
    const auto block = doc.blockAt(caret - 1);
    const auto style = doc.styles()[block];
    if (style.role == Role::code) return {};
    const int begin = doc.start(block);
    if (caret - 1 < begin) return {};
    switch (t[caret - 1]) {
    case u' ': {
        const auto prefix = std::u16string_view(t).substr(begin, caret - 1 - begin);
        // Also in a list, where "- [ ] " has already become an item.
        if (style.role == Role::paragraph || style.role == Role::list) {
            const bool done = prefix == u"[x]" || prefix == u"[X]";
            if (done || prefix == u"[ ]") return Shortcut{{{begin, caret}}, {}, Role::task, {}, done};
        }
        if (style.role != Role::paragraph) return {};
        std::optional<Role> role;
        if (prefix == u"#") role = Role::title;
        else if (prefix == u"##") role = Role::heading2;
        else if (prefix == u"###") role = Role::heading3;
        else if (prefix == u"-" || prefix == u"*") role = Role::list;
        else if (prefix == u">") role = Role::quote;
        if (!role) return {};
        return Shortcut{{{begin, caret}}, {}, role, {}};
    }
    case u'*': return inlineMark(t, begin, caret, u"**", SpanKind::strong);
    case u'_': return inlineMark(t, begin, caret, u"_", SpanKind::emphasis);
    case u'=': return inlineMark(t, begin, caret, u"==", SpanKind::highlight);
    default: return {};
    }
}

std::optional<Shortcut> fenceShortcut(const EditorDocument& doc, int caret) {
    if (doc.styles().empty() || caret < 0 || caret > static_cast<int>(doc.text().size())) return {};
    const auto block = doc.blockAt(caret);
    if (doc.styles()[block].role == Role::code) return {};
    const int begin = doc.start(block), end = blockEnd(doc, block);
    if (caret != end || end - begin < 3) return {};
    auto line = std::u16string_view(doc.text()).substr(begin, end - begin);
    if (!line.starts_with(u"```")) return {};
    line.remove_prefix(3);
    while (!line.empty() && space(line.front())) line.remove_prefix(1);
    while (!line.empty() && space(line.back())) line.remove_suffix(1);
    if (line.size() > 24) return {};
    for (const auto c : line) {
        if (!wordCharacter(c) && c != u'+' && c != u'#' && c != u'-' && c != u'.' && c != u'_') return {};
    }
    return Shortcut{{{begin, end}}, {}, Role::code, {}};
}

std::u16string codeLanguage(const EditorDocument& doc, std::size_t first, std::size_t last) {
    const int found = detect(doc, first, last);
    return found < 0 ? std::u16string{} : std::u16string(languages[found].name);
}

std::u16string codeFence(const EditorDocument& doc, std::size_t first, std::size_t last) {
    const int found = detect(doc, first, last);
    return found < 0 ? std::u16string{} : std::u16string(languages[found].fence);
}

bool looksLikeCode(std::u16string_view text) { return detect(text.substr(0, 4096)) >= 0; }
}
