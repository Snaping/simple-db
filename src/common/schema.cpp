#include "common/schema.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace simpledb {

int Schema::indexOf(const std::string& name) const {
    for (size_t i = 0; i < columns.size(); ++i)
        if (columns[i].name == name) return static_cast<int>(i);
    return -1;
}

static std::string upper(const std::string& s) {
    std::string r = s;
    std::transform(r.begin(), r.end(), r.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return r;
}

ColumnType parseColumnType(const std::string& s) {
    std::string u = upper(s);
    if (u == "INT" || u == "INTEGER" || u == "BIGINT") return ColumnType::Int;
    if (u == "FLOAT" || u == "DOUBLE" || u == "REAL") return ColumnType::Float;
    if (u == "VARCHAR" || u == "TEXT" || u == "STRING" || u == "CHAR") return ColumnType::Varchar;
    if (u == "TIMESTAMP" || u == "DATETIME") return ColumnType::Timestamp;
    throw DBError("Unknown column type: " + s);
}

std::string columnTypeName(ColumnType t) {
    switch (t) {
        case ColumnType::Int:       return "INT";
        case ColumnType::Float:     return "FLOAT";
        case ColumnType::Varchar:   return "VARCHAR";
        case ColumnType::Timestamp: return "TIMESTAMP";
    }
    return "INT";
}

Value coerceValue(const Value& v, ColumnType target) {
    if (v.isNull()) return Value();

    switch (target) {
        case ColumnType::Int:
        case ColumnType::Timestamp: {
            if (v.type() == ValueType::Int) return v;
            if (v.type() == ValueType::Float) {
                double d = v.asFloat();
                if (std::floor(d) == d)
                    return Value(static_cast<int64_t>(d));
            }
            throw DBError("cannot store value '" + v.toString() + "' in an integer column");
        }
        case ColumnType::Float: {
            if (v.isNumeric()) return Value(v.asFloat());
            throw DBError("cannot store value '" + v.toString() + "' in a float column");
        }
        case ColumnType::Varchar: {
            if (v.type() == ValueType::Text) return v;
            throw DBError("cannot store value '" + v.toString() + "' in a varchar column");
        }
    }
    return v;
}

} // namespace simpledb
