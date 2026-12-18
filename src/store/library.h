#pragma once

#include "note.h"
#include <filesystem>
#include <functional>

namespace paperly {
struct Notebook {
    NoteId id{};
    std::string title;
    Appearance defaults;
};
enum class Mutation { create, rename, remove, discard, move, up, down, bookUp, bookDown };
struct LibraryChange {
    Mutation kind{};
    NoteId notebook{};
    std::string name{};
};
enum class SearchMode { words, prefix, literal };
enum class Scope { both, titles, body };
struct Cursor {
    std::int64_t key{};
    int source{};
    std::int64_t id{};
    auto operator<=>(const Cursor&) const = default;
};
struct LibraryQuery {
    NoteId notebook{}; // 0 for recent/all notebooks, -1 for Trash
    std::string text{};
    SearchMode mode{};
    Scope scope{};
    Cursor after{};
};
struct Hit {
    NoteId note{}, notebook{};
    BlockId block{};
    std::string title, book;
    Cursor cursor;
    std::u16string excerpt{}, match{};
    int offset{};
    std::int64_t revision{};
};
struct Page {
    std::vector<Notebook> books;
    std::vector<Hit> hits;
    bool more{};
};
using Progress = std::function<void(int scanned, int found)>;
Page browse(const std::filesystem::path& directory, const LibraryQuery& query,
            const std::function<bool()>& cancelled = {}, const Progress& progress = {});
}
