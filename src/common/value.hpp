#pragma once
// Core value/datum type shared across the engine.
// A Value is a dynamically-typed cell: NULL, 64-bit integer, double, or text.

#include <cstdint>
#include <string>
#include <vector>
#include <variant>
#include <stdexcept>

namespace simpledb {

// All engine-level errors derive from this so the network layer (which already
// catches std::exception) can report them to the client.
struct DBError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

enum class ValueType { Null, Int, Float, Text };

class Value {
public:
    std::variant<std::monostate, int64_t, double, std::string> data;

    Value() : data(std::monostate{}) {}
    Value(int64_t v) : data(v) {}
    Value(int v) : data(static_cast<int64_t>(v)) {}
    Value(double v) : data(v) {}
    Value(const char* v) : data(std::string(v)) {}
    Value(std::string v) : data(std::move(v)) {}

    static Value makeNull() { return Value(); }

    ValueType type() const;
    bool isNull() const { return std::holds_alternative<std::monostate>(data); }
    bool isNumeric() const;

    int64_t asInt() const;            // throws if not Int
    double asFloat() const;           // promotes Int -> double; throws if Text/Null
    const std::string& asText() const; // throws if not Text
    double numeric() const;           // numeric value as double (Int or Float)

    std::string toString() const;     // human-readable; NULL -> "NULL"

    // Three-way compare: returns <0, 0, >0. Int/Float compare numerically.
    // Throws DBError if the two values are not comparable (e.g. Text vs Int)
    // or if either is NULL (callers must handle NULL semantics first).
    int compare(const Value& other) const;

    // Length-prefixed, tag-based serialization into a byte buffer.
    void serialize(std::vector<uint8_t>& out) const;
    // Reads one value starting at `offset`, advancing it past the value.
    static Value deserialize(const uint8_t* buf, size_t len, size_t& offset);
};

// A row is an ordered list of column values (interpreted via a Schema).
using Row = std::vector<Value>;

// Record identifier: which page, which slot within that page.
struct RID {
    uint32_t page_id = 0;
    uint16_t slot = 0;

    bool operator==(const RID& o) const { return page_id == o.page_id && slot == o.slot; }
    bool operator!=(const RID& o) const { return !(*this == o); }
    bool operator<(const RID& o) const {
        return page_id < o.page_id || (page_id == o.page_id && slot < o.slot);
    }
};

} // namespace simpledb
