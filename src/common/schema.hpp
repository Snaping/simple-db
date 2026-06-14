#pragma once
// Table schema: column definitions and helpers for coercing literal Values
// to a column's declared type.

#include <string>
#include <vector>
#include <cstdint>

#include "common/value.hpp"

namespace simpledb {

enum class ColumnType { Int, Float, Varchar, Timestamp };

struct Column {
    std::string name;
    ColumnType type = ColumnType::Int;
    uint32_t size = 0; // declared max length for VARCHAR (informational)
};

struct Schema {
    std::vector<Column> columns;

    size_t size() const { return columns.size(); }
    const Column& at(size_t i) const { return columns[i]; }

    // Index of a column by name, or -1 if not present.
    int indexOf(const std::string& name) const;
};

// Parse a type keyword ("INT", "FLOAT", "VARCHAR", "TIMESTAMP"); case-insensitive.
ColumnType parseColumnType(const std::string& s);
std::string columnTypeName(ColumnType t);

// Coerce a literal value to the target column type, or throw DBError if the
// value cannot represent that type. NULL is allowed for any column.
Value coerceValue(const Value& v, ColumnType target);

} // namespace simpledb
