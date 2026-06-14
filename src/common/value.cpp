#include "common/value.hpp"

#include <cstring>

namespace simpledb {

ValueType Value::type() const {
    switch (data.index()) {
        case 0: return ValueType::Null;
        case 1: return ValueType::Int;
        case 2: return ValueType::Float;
        default: return ValueType::Text;
    }
}

bool Value::isNumeric() const {
    return type() == ValueType::Int || type() == ValueType::Float;
}

int64_t Value::asInt() const {
    if (auto p = std::get_if<int64_t>(&data)) return *p;
    throw DBError("Value::asInt: value is not an integer");
}

double Value::asFloat() const {
    if (auto p = std::get_if<int64_t>(&data)) return static_cast<double>(*p);
    if (auto p = std::get_if<double>(&data)) return *p;
    throw DBError("Value::asFloat: value is not numeric");
}

double Value::numeric() const { return asFloat(); }

const std::string& Value::asText() const {
    if (auto p = std::get_if<std::string>(&data)) return *p;
    throw DBError("Value::asText: value is not text");
}

std::string Value::toString() const {
    switch (type()) {
        case ValueType::Null:  return "NULL";
        case ValueType::Int:   return std::to_string(std::get<int64_t>(data));
        case ValueType::Float: {
            std::string s = std::to_string(std::get<double>(data));
            return s;
        }
        case ValueType::Text:  return std::get<std::string>(data);
    }
    return "NULL";
}

int Value::compare(const Value& other) const {
    if (isNull() || other.isNull())
        throw DBError("Value::compare: cannot compare NULL (handle NULL first)");

    // Both integers: exact 64-bit comparison.
    if (type() == ValueType::Int && other.type() == ValueType::Int) {
        int64_t a = std::get<int64_t>(data), b = std::get<int64_t>(other.data);
        return (a < b) ? -1 : (a > b) ? 1 : 0;
    }
    // Any numeric mix: compare as double.
    if (isNumeric() && other.isNumeric()) {
        double a = asFloat(), b = other.asFloat();
        return (a < b) ? -1 : (a > b) ? 1 : 0;
    }
    // Both text: lexicographic.
    if (type() == ValueType::Text && other.type() == ValueType::Text) {
        const std::string& a = std::get<std::string>(data);
        const std::string& b = std::get<std::string>(other.data);
        return (a < b) ? -1 : (a > b) ? 1 : 0;
    }
    throw DBError("Value::compare: incompatible types");
}

void Value::serialize(std::vector<uint8_t>& out) const {
    auto put = [&](const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    };
    switch (type()) {
        case ValueType::Null:
            out.push_back(0);
            break;
        case ValueType::Int: {
            out.push_back(1);
            int64_t v = std::get<int64_t>(data);
            put(&v, sizeof(v));
            break;
        }
        case ValueType::Float: {
            out.push_back(2);
            double v = std::get<double>(data);
            put(&v, sizeof(v));
            break;
        }
        case ValueType::Text: {
            out.push_back(3);
            const std::string& s = std::get<std::string>(data);
            uint32_t len = static_cast<uint32_t>(s.size());
            put(&len, sizeof(len));
            put(s.data(), s.size());
            break;
        }
    }
}

Value Value::deserialize(const uint8_t* buf, size_t len, size_t& offset) {
    auto need = [&](size_t n) {
        if (offset + n > len) throw DBError("Value::deserialize: buffer underrun");
    };
    need(1);
    uint8_t tag = buf[offset++];
    switch (tag) {
        case 0:
            return Value();
        case 1: {
            need(sizeof(int64_t));
            int64_t v;
            std::memcpy(&v, buf + offset, sizeof(v));
            offset += sizeof(v);
            return Value(v);
        }
        case 2: {
            need(sizeof(double));
            double v;
            std::memcpy(&v, buf + offset, sizeof(v));
            offset += sizeof(v);
            return Value(v);
        }
        case 3: {
            need(sizeof(uint32_t));
            uint32_t slen;
            std::memcpy(&slen, buf + offset, sizeof(slen));
            offset += sizeof(slen);
            need(slen);
            std::string s(reinterpret_cast<const char*>(buf + offset), slen);
            offset += slen;
            return Value(std::move(s));
        }
        default:
            throw DBError("Value::deserialize: unknown type tag");
    }
}

} // namespace simpledb
