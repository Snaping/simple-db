#pragma once
// Executor: runs a parsed Statement against the Database and returns a
// human-readable text result for the client.

#include <string>

#include "parser/parser.hpp"
#include "storage/database.hpp"

namespace simpledb {

class Executor {
public:
    explicit Executor(Database& db) : db_(db) {}

    // Parse and execute one SQL statement; throws DBError on any error.
    std::string execute(const std::string& sql);

private:
    Database& db_;

    std::string execCreate(const CreateTableStmt& s);
    std::string execInsert(const InsertStmt& s);
    std::string execSelect(const SelectStmt& s);
    std::string execUpdate(const UpdateStmt& s);
    std::string execDelete(const DeleteStmt& s);
    std::string execCreateIndex(const CreateIndexStmt& s);
    std::string execDropIndex(const DropIndexStmt& s);
    std::string execBegin(const BeginStmt& s);
    std::string execCommit(const CommitStmt& s);
    std::string execRollback(const RollbackStmt& s);
};

} // namespace simpledb
