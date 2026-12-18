#pragma once
#include "book.h"
#include <atomic>

namespace paperly::publishing {
struct Entry {
    NoteId id;
    std::string name;
    std::vector<std::string> detached;
};
struct Selection {
    NoteId notebook{}, active{};
    std::string name;
    std::vector<Entry> entries;
};
Selection list(const fs::path& profile,NoteId notebook,NoteId active);
sql::Connection pin(const fs::path& profile);
void snapshot(sqlite3* reader,const fs::path& root,const Options& opt,std::atomic_bool& cancel,
              std::atomic_int& done);
bool publish(const fs::path& file,const fs::path& destination,bool replace,std::atomic_bool& cancel,
             std::uint64_t byteLimit=quota);
}
