#pragma once

#include "store_error.h"

#include <sqlite3.h>

#include <cstdint>
#include <memory>
#include <string>

namespace paperly {
namespace sql {
inline StoreProblem classify(int code) {
    switch (code & 0xff) {
    case SQLITE_BUSY:
    case SQLITE_LOCKED: return StoreProblem::busy;
    case SQLITE_FULL: return StoreProblem::full;
    case SQLITE_READONLY:
    case SQLITE_CANTOPEN:
    case SQLITE_PERM: return StoreProblem::access;
    case SQLITE_NOTADB:
    case SQLITE_CORRUPT:
    case SQLITE_SCHEMA: return StoreProblem::invalid;
    default: return StoreProblem::other;
    }
}

inline void check(int code) {
    if (code != SQLITE_OK) throw StoreError(classify(code));
}

inline void execute(sqlite3* db, const char* sql) {
    check(sqlite3_exec(db, sql, nullptr, nullptr, nullptr));
}

using Connection = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;

inline Connection open(const std::string& path, int flags) {
    sqlite3* raw{};
    const int result = sqlite3_open_v2(path.c_str(), &raw, flags | SQLITE_OPEN_NOMUTEX, nullptr);
    Connection db(raw, sqlite3_close);
    check(result);
    return db;
}

class Statement {
public:
    Statement(sqlite3* db, const char* sql) {
        check(sqlite3_prepare_v2(db, sql, -1, &statement_, nullptr));
    }
    ~Statement() { sqlite3_finalize(statement_); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    void bind(int index, std::int64_t value) {
        check(sqlite3_bind_int64(statement_, index, value));
    }
    void bind(int index, const std::string& value) {
        check(sqlite3_bind_text64(statement_, index, value.data(), value.size(), SQLITE_TRANSIENT, SQLITE_UTF8));
    }
    void bind(int index, const std::u16string& value) {
        check(sqlite3_bind_text16(statement_, index, value.data(), static_cast<int>(value.size()*2), SQLITE_TRANSIENT));
    }
    std::u16string units(int index) {
        const auto* value = static_cast<const char16_t*>(sqlite3_column_text16(statement_, index));
        if (!value) return {};
        return {value, static_cast<std::size_t>(sqlite3_column_bytes16(statement_, index)/2)};
    }
    void bindNull(int index) { check(sqlite3_bind_null(statement_, index)); }
    bool next() {
        const int result = sqlite3_step(statement_);
        if (result == SQLITE_ROW) return true;
        if (result == SQLITE_DONE) return false;
        throw StoreError(classify(result));
    }
    double real(int index) { return sqlite3_column_double(statement_, index); }
    void bindReal(int index, double value) { check(sqlite3_bind_double(statement_, index, value)); }
    std::int64_t number(int index) { return sqlite3_column_int64(statement_, index); }
    bool isNull(int index) { return sqlite3_column_type(statement_, index) == SQLITE_NULL; }
    std::string string(int index) {
        const auto* value = reinterpret_cast<const char*>(sqlite3_column_text(statement_, index));
        if (!value) return {};
        return {value, static_cast<std::size_t>(sqlite3_column_bytes(statement_, index))};
    }
    void reset() { check(sqlite3_reset(statement_)); }

private:
    sqlite3_stmt* statement_{};
};

class Transaction {
public:
    explicit Transaction(sqlite3* db) : db_(db) { execute(db_, "BEGIN IMMEDIATE"); }
    ~Transaction() {
        if (!committed_) sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
    }
    void commit() {
        execute(db_, "COMMIT");
        committed_ = true;
    }

private:
    sqlite3* db_;
    bool committed_{};
};
}
}
