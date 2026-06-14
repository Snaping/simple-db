#pragma once
// Abstract syntax tree produced by the parser and consumed by the executor.
//
// Expressions form a tree (literals, column refs, unary/binary ops, aggregate
// calls). Statements are gathered into a std::variant. Because expressions own
// their children through std::unique_ptr, every AST node is move-only -- which
// is fine for std::variant and std::vector.

#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "common/schema.hpp"
#include "common/value.hpp"

namespace simpledb {

enum class ExprKind { Literal, Column, Unary, Binary, Aggregate };

enum class BinOp {
    Add, Sub, Mul, Div,        // arithmetic
    Eq, Ne, Lt, Le, Gt, Ge,    // comparison
    And, Or                    // logical
};

enum class UnOp { Neg, Not };

enum class AggFunc { Count, Sum, Avg };

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

struct Expr {
    ExprKind kind;

    Value literal;          // kind == Literal
    std::string table;      // kind == Column (qualifier; "" if unqualified)
    std::string column;     // kind == Column
    UnOp unop{};            // kind == Unary
    BinOp binop{};          // kind == Binary
    AggFunc agg{};          // kind == Aggregate
    bool star = false;      // kind == Aggregate, COUNT(*)

    ExprPtr lhs;            // kind == Binary
    ExprPtr rhs;            // kind == Binary
    ExprPtr operand;       // kind == Unary, or Aggregate argument
};

inline ExprPtr mkLiteral(Value v) {
    auto e = std::make_unique<Expr>();
    e->kind = ExprKind::Literal;
    e->literal = std::move(v);
    return e;
}
inline ExprPtr mkColumn(std::string table, std::string column) {
    auto e = std::make_unique<Expr>();
    e->kind = ExprKind::Column;
    e->table = std::move(table);
    e->column = std::move(column);
    return e;
}
inline ExprPtr mkUnary(UnOp op, ExprPtr operand) {
    auto e = std::make_unique<Expr>();
    e->kind = ExprKind::Unary;
    e->unop = op;
    e->operand = std::move(operand);
    return e;
}
inline ExprPtr mkBinary(BinOp op, ExprPtr lhs, ExprPtr rhs) {
    auto e = std::make_unique<Expr>();
    e->kind = ExprKind::Binary;
    e->binop = op;
    e->lhs = std::move(lhs);
    e->rhs = std::move(rhs);
    return e;
}
inline ExprPtr mkAggregate(AggFunc f, ExprPtr arg, bool star) {
    auto e = std::make_unique<Expr>();
    e->kind = ExprKind::Aggregate;
    e->agg = f;
    e->operand = std::move(arg);
    e->star = star;
    return e;
}

// A single column reference, used for GROUP BY lists.
struct ColumnRef {
    std::string table; // "" if unqualified
    std::string column;
};

// One entry in a SELECT list: either "*" (all columns), or an expression with
// an optional alias.
struct SelectItem {
    bool star = false; // SELECT *
    ExprPtr expr;      // valid when !star
    std::string alias; // "" if none
};

// INNER JOIN <table> ON <predicate>.
struct JoinClause {
    std::string table;
    ExprPtr on;
};

struct SelectStmt {
    std::vector<SelectItem> items;
    std::string table;                 // primary FROM table
    std::vector<JoinClause> joins;     // zero or more INNER JOINs
    ExprPtr where;                     // null => no WHERE
    std::vector<ColumnRef> groupBy;    // empty => no GROUP BY
};

struct CreateTableStmt {
    std::string table;
    std::vector<Column> columns;
};

struct InsertStmt {
    std::string table;
    std::vector<std::string> columns; // empty => values cover all columns in order
    std::vector<Value> values;
};

struct UpdateStmt {
    std::string table;
    std::vector<std::pair<std::string, Value>> assignments;
    ExprPtr where; // null => no WHERE
};

struct DeleteStmt {
    std::string table;
    ExprPtr where; // null => no WHERE
};

// CREATE INDEX <name> ON <table> (<column>) -- single-column secondary index.
struct CreateIndexStmt {
    std::string name;
    std::string table;
    std::string column;
};

// DROP INDEX <name>.
struct DropIndexStmt {
    std::string name;
};

// Transaction control statements.
struct BeginStmt {};
struct CommitStmt {};
struct RollbackStmt {};

using Statement =
    std::variant<CreateTableStmt, InsertStmt, SelectStmt, UpdateStmt, DeleteStmt,
                 CreateIndexStmt, DropIndexStmt, BeginStmt, CommitStmt, RollbackStmt>;

} // namespace simpledb
