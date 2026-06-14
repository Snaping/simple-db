#pragma once
// Expression evaluation over a (possibly joined) row.
//
// A Row is a flat vector of Values; a ColumnResolver maps a (table, column)
// reference to that row's index. For a single table the resolver wraps one
// schema; for an INNER JOIN the executor concatenates the joined tables' rows
// and registers each column qualified by its source table.
//
// Boolean results use SQL three-valued logic: TRUE = Value(int64 1),
// FALSE = Value(int64 0), UNKNOWN = NULL. WHERE treats only TRUE as a match.

#include <string>
#include <utility>
#include <vector>

#include "common/value.hpp"
#include "parser/ast.hpp"

namespace simpledb {

// Maps a column reference to an index into the row being evaluated.
class ColumnResolver {
public:
    virtual ~ColumnResolver() = default;
    // Returns the row index for (table, column), or -1 if no such column.
    // Throws DBError if an unqualified name is ambiguous across tables.
    virtual int resolve(const std::string& table, const std::string& column) const = 0;
};

// Concrete resolver built from a list of qualified (table, column) names in
// row order. Reused for both single-table and joined evaluation.
class SchemaResolver : public ColumnResolver {
public:
    void addColumn(std::string table, std::string column) {
        cols_.emplace_back(std::move(table), std::move(column));
    }
    size_t size() const { return cols_.size(); }
    int resolve(const std::string& table, const std::string& column) const override;

private:
    std::vector<std::pair<std::string, std::string>> cols_; // (table, column)
};

// Evaluate an expression to a Value. Throws DBError on type errors, unknown
// columns, or division by zero. Aggregate nodes are rejected here -- they are
// handled by the executor's Aggregate operator, not per row.
Value evalExpr(const Expr& e, const Row& row, const ColumnResolver& cols);

// True iff a WHERE expression evaluates to TRUE for this row (NULL/UNKNOWN and
// FALSE both mean "no match").
bool evalPredicate(const Expr& e, const Row& row, const ColumnResolver& cols);

} // namespace simpledb
