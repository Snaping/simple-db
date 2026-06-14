#include "execution/expr_eval.hpp"

#include <optional>

namespace simpledb {

int SchemaResolver::resolve(const std::string& table, const std::string& column) const {
    int found = -1;
    for (size_t i = 0; i < cols_.size(); ++i) {
        if (cols_[i].second != column) continue;
        if (!table.empty() && cols_[i].first != table) continue;
        if (found != -1)
            throw DBError("ambiguous column reference: " +
                          (table.empty() ? column : table + "." + column));
        found = static_cast<int>(i);
    }
    return found;
}

namespace {

// SQL three-valued logic helpers. A boolean Value is NULL (unknown) or Int 0/1.
std::optional<bool> asBool(const Value& v) {
    if (v.isNull()) return std::nullopt;
    if (v.isNumeric()) return v.numeric() != 0.0;
    throw DBError("expected a boolean/numeric value in condition");
}
Value boolValue(bool b) { return Value(static_cast<int64_t>(b ? 1 : 0)); }

Value evalNeg(const Value& v) {
    if (v.isNull()) return Value();
    if (std::holds_alternative<int64_t>(v.data)) return Value(-v.asInt());
    if (std::holds_alternative<double>(v.data)) return Value(-v.asFloat());
    throw DBError("cannot negate a non-numeric value");
}

Value evalArith(BinOp op, const Value& l, const Value& r) {
    if (l.isNull() || r.isNull()) return Value();
    if (!l.isNumeric() || !r.isNumeric())
        throw DBError("arithmetic requires numeric operands");

    bool bothInt = std::holds_alternative<int64_t>(l.data) &&
                   std::holds_alternative<int64_t>(r.data);
    if (bothInt) {
        int64_t a = l.asInt(), b = r.asInt();
        switch (op) {
            case BinOp::Add: return Value(a + b);
            case BinOp::Sub: return Value(a - b);
            case BinOp::Mul: return Value(a * b);
            case BinOp::Div:
                if (b == 0) throw DBError("division by zero");
                return Value(a / b);
            default: break;
        }
    } else {
        double a = l.numeric(), b = r.numeric();
        switch (op) {
            case BinOp::Add: return Value(a + b);
            case BinOp::Sub: return Value(a - b);
            case BinOp::Mul: return Value(a * b);
            case BinOp::Div:
                if (b == 0.0) throw DBError("division by zero");
                return Value(a / b);
            default: break;
        }
    }
    throw DBError("not an arithmetic operator");
}

Value evalCompare(BinOp op, const Value& l, const Value& r) {
    if (l.isNull() || r.isNull()) return Value(); // UNKNOWN
    int c = l.compare(r);                          // throws on incomparable types
    switch (op) {
        case BinOp::Eq: return boolValue(c == 0);
        case BinOp::Ne: return boolValue(c != 0);
        case BinOp::Lt: return boolValue(c < 0);
        case BinOp::Le: return boolValue(c <= 0);
        case BinOp::Gt: return boolValue(c > 0);
        case BinOp::Ge: return boolValue(c >= 0);
        default: break;
    }
    throw DBError("not a comparison operator");
}

} // namespace

Value evalExpr(const Expr& e, const Row& row, const ColumnResolver& cols) {
    switch (e.kind) {
        case ExprKind::Literal:
            return e.literal;

        case ExprKind::Column: {
            int idx = cols.resolve(e.table, e.column);
            if (idx < 0)
                throw DBError("no such column: " +
                              (e.table.empty() ? e.column : e.table + "." + e.column));
            return row[static_cast<size_t>(idx)];
        }

        case ExprKind::Unary: {
            if (e.unop == UnOp::Neg) return evalNeg(evalExpr(*e.operand, row, cols));
            // UnOp::Not -- three-valued.
            std::optional<bool> b = asBool(evalExpr(*e.operand, row, cols));
            if (!b) return Value();
            return boolValue(!*b);
        }

        case ExprKind::Binary: {
            switch (e.binop) {
                case BinOp::And: {
                    std::optional<bool> a = asBool(evalExpr(*e.lhs, row, cols));
                    if (a && !*a) return boolValue(false); // FALSE AND x = FALSE
                    std::optional<bool> b = asBool(evalExpr(*e.rhs, row, cols));
                    if (b && !*b) return boolValue(false);
                    if (!a || !b) return Value();          // UNKNOWN
                    return boolValue(true);
                }
                case BinOp::Or: {
                    std::optional<bool> a = asBool(evalExpr(*e.lhs, row, cols));
                    if (a && *a) return boolValue(true);   // TRUE OR x = TRUE
                    std::optional<bool> b = asBool(evalExpr(*e.rhs, row, cols));
                    if (b && *b) return boolValue(true);
                    if (!a || !b) return Value();          // UNKNOWN
                    return boolValue(false);
                }
                case BinOp::Eq:
                case BinOp::Ne:
                case BinOp::Lt:
                case BinOp::Le:
                case BinOp::Gt:
                case BinOp::Ge:
                    return evalCompare(e.binop, evalExpr(*e.lhs, row, cols),
                                       evalExpr(*e.rhs, row, cols));
                default:
                    return evalArith(e.binop, evalExpr(*e.lhs, row, cols),
                                     evalExpr(*e.rhs, row, cols));
            }
        }

        case ExprKind::Aggregate:
            throw DBError("aggregate function not allowed in this context");
    }
    throw DBError("unhandled expression kind");
}

bool evalPredicate(const Expr& e, const Row& row, const ColumnResolver& cols) {
    std::optional<bool> b = asBool(evalExpr(e, row, cols));
    return b.has_value() && *b;
}

} // namespace simpledb
