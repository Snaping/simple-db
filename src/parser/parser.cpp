#include "parser/parser.hpp"

#include <stdexcept>
#include <string>
#include <utility>

#include "common/schema.hpp"
#include "parser/lexer.hpp"

namespace simpledb {
namespace {

// One-statement recursive-descent parser over a pre-lexed token stream.
//
// Expression precedence, lowest to highest:
//   OR  <  AND  <  NOT  <  comparison  <  +/-  <  * /  <  unary -  <  primary
class Parser {
public:
    explicit Parser(std::vector<Token> toks) : t_(std::move(toks)) {}

    Statement parse() {
        Statement s = parseStatement();
        accept(Tok::Semi); // tolerate a single trailing semicolon
        expect(Tok::End, "end of input");
        return s;
    }

private:
    std::vector<Token> t_;
    size_t p_ = 0;

    const Token& cur() const { return t_[p_]; }
    bool check(Tok k) const { return cur().type == k; }
    bool accept(Tok k) {
        if (check(k)) { ++p_; return true; }
        return false;
    }
    const Token& expect(Tok k, const char* what) {
        if (!check(k)) err(std::string("expected ") + what);
        const Token& t = t_[p_];
        ++p_;
        return t;
    }
    [[noreturn]] void err(const std::string& msg) const {
        std::string where =
            (cur().type == Tok::End) ? "end of input" : ("'" + cur().text + "'");
        throw DBError("syntax error at position " + std::to_string(cur().pos) +
                      " near " + where + ": " + msg);
    }

    // ---- statement dispatch -------------------------------------------------

    Statement parseStatement() {
        switch (cur().type) {
            case Tok::Kw_Create: return parseCreate();
            case Tok::Kw_Insert: return parseInsert();
            case Tok::Kw_Select: return parseSelect();
            case Tok::Kw_Update: return parseUpdate();
            case Tok::Kw_Delete: return parseDelete();
            case Tok::Kw_Drop: return parseDrop();
            default: err("expected a SQL statement");
        }
    }

    std::string parseName(const char* what) {
        return expect(Tok::Ident, what).text;
    }

    // A literal value for INSERT VALUES / UPDATE SET: NULL, string, or a number
    // with an optional leading sign.
    Value parseLiteralValue() {
        if (accept(Tok::Kw_Null)) return Value();

        bool neg = false;
        if (accept(Tok::Minus)) neg = true;
        else accept(Tok::Plus);

        if (check(Tok::Int)) {
            int64_t v = cur().literal.asInt();
            ++p_;
            return Value(neg ? -v : v);
        }
        if (check(Tok::Float)) {
            double v = cur().literal.asFloat();
            ++p_;
            return Value(neg ? -v : v);
        }
        if (neg) err("expected a number after sign");
        if (check(Tok::Str)) {
            Value v = cur().literal;
            ++p_;
            return v;
        }
        err("expected a literal value");
    }

    // ---- CREATE TABLE / CREATE INDEX / DROP INDEX ---------------------------

    Statement parseCreate() {
        expect(Tok::Kw_Create, "CREATE");
        if (accept(Tok::Kw_Table)) return parseCreateTableBody();
        expect(Tok::Kw_Index, "TABLE or INDEX");
        return parseCreateIndexBody();
    }

    CreateTableStmt parseCreateTableBody() {
        CreateTableStmt s;
        s.table = parseName("table name");
        expect(Tok::LParen, "(");
        do {
            Column col;
            col.name = parseName("column name");
            std::string typeName = expect(Tok::Ident, "column type").text;
            col.type = parseColumnType(typeName); // throws DBError on unknown type
            if (accept(Tok::LParen)) {
                col.size = static_cast<uint32_t>(expect(Tok::Int, "size").literal.asInt());
                expect(Tok::RParen, ")");
            }
            s.columns.push_back(std::move(col));
        } while (accept(Tok::Comma));
        expect(Tok::RParen, ")");
        return s;
    }

    // CREATE INDEX <name> ON <table> ( <column> )
    CreateIndexStmt parseCreateIndexBody() {
        CreateIndexStmt s;
        s.name = parseName("index name");
        expect(Tok::Kw_On, "ON");
        s.table = parseName("table name");
        expect(Tok::LParen, "(");
        s.column = parseName("column name");
        expect(Tok::RParen, ")");
        return s;
    }

    // DROP INDEX <name>
    DropIndexStmt parseDrop() {
        expect(Tok::Kw_Drop, "DROP");
        expect(Tok::Kw_Index, "INDEX");
        DropIndexStmt s;
        s.name = parseName("index name");
        return s;
    }

    // ---- INSERT -------------------------------------------------------------

    InsertStmt parseInsert() {
        expect(Tok::Kw_Insert, "INSERT");
        expect(Tok::Kw_Into, "INTO");
        InsertStmt s;
        s.table = parseName("table name");
        if (accept(Tok::LParen)) {
            do {
                s.columns.push_back(parseName("column name"));
            } while (accept(Tok::Comma));
            expect(Tok::RParen, ")");
        }
        expect(Tok::Kw_Values, "VALUES");
        expect(Tok::LParen, "(");
        do {
            s.values.push_back(parseLiteralValue());
        } while (accept(Tok::Comma));
        expect(Tok::RParen, ")");
        return s;
    }

    // ---- SELECT -------------------------------------------------------------

    SelectStmt parseSelect() {
        expect(Tok::Kw_Select, "SELECT");
        SelectStmt s;

        // A bare leading '*' is SELECT-all; no valid select item starts with '*'.
        if (accept(Tok::Star)) {
            SelectItem item;
            item.star = true;
            s.items.push_back(std::move(item));
        } else {
            do {
                s.items.push_back(parseSelectItem());
            } while (accept(Tok::Comma));
        }

        expect(Tok::Kw_From, "FROM");
        s.table = parseName("table name");

        while (check(Tok::Kw_Inner) || check(Tok::Kw_Join)) {
            accept(Tok::Kw_Inner); // INNER is optional
            expect(Tok::Kw_Join, "JOIN");
            JoinClause j;
            j.table = parseName("table name");
            expect(Tok::Kw_On, "ON");
            j.on = parseExpr();
            s.joins.push_back(std::move(j));
        }

        if (accept(Tok::Kw_Where)) s.where = parseExpr();

        if (accept(Tok::Kw_Group)) {
            expect(Tok::Kw_By, "BY");
            do {
                s.groupBy.push_back(parseColumnRef());
            } while (accept(Tok::Comma));
        }
        return s;
    }

    SelectItem parseSelectItem() {
        SelectItem item;
        item.expr = parseExpr();
        if (accept(Tok::Kw_As)) item.alias = parseName("alias");
        return item;
    }

    ColumnRef parseColumnRef() {
        ColumnRef ref;
        std::string name = parseName("column name");
        if (accept(Tok::Dot)) {
            ref.table = name;
            ref.column = parseName("column name");
        } else {
            ref.column = name;
        }
        return ref;
    }

    // ---- UPDATE / DELETE ----------------------------------------------------

    UpdateStmt parseUpdate() {
        expect(Tok::Kw_Update, "UPDATE");
        UpdateStmt s;
        s.table = parseName("table name");
        expect(Tok::Kw_Set, "SET");
        do {
            std::string col = parseName("column name");
            expect(Tok::Eq, "=");
            s.assignments.emplace_back(col, parseLiteralValue());
        } while (accept(Tok::Comma));
        if (accept(Tok::Kw_Where)) s.where = parseExpr();
        return s;
    }

    DeleteStmt parseDelete() {
        expect(Tok::Kw_Delete, "DELETE");
        expect(Tok::Kw_From, "FROM");
        DeleteStmt s;
        s.table = parseName("table name");
        if (accept(Tok::Kw_Where)) s.where = parseExpr();
        return s;
    }

    // ---- expressions (precedence climbing) ----------------------------------

    ExprPtr parseExpr() { return parseOr(); }

    ExprPtr parseOr() {
        ExprPtr e = parseAnd();
        while (accept(Tok::Kw_Or)) e = mkBinary(BinOp::Or, std::move(e), parseAnd());
        return e;
    }
    ExprPtr parseAnd() {
        ExprPtr e = parseNot();
        while (accept(Tok::Kw_And)) e = mkBinary(BinOp::And, std::move(e), parseNot());
        return e;
    }
    ExprPtr parseNot() {
        if (accept(Tok::Kw_Not)) return mkUnary(UnOp::Not, parseNot());
        return parseCmp();
    }
    ExprPtr parseCmp() {
        ExprPtr e = parseAdd();
        BinOp op;
        switch (cur().type) {
            case Tok::Eq: op = BinOp::Eq; break;
            case Tok::Ne: op = BinOp::Ne; break;
            case Tok::Lt: op = BinOp::Lt; break;
            case Tok::Le: op = BinOp::Le; break;
            case Tok::Gt: op = BinOp::Gt; break;
            case Tok::Ge: op = BinOp::Ge; break;
            default: return e; // no comparison
        }
        ++p_;
        return mkBinary(op, std::move(e), parseAdd());
    }
    ExprPtr parseAdd() {
        ExprPtr e = parseMul();
        for (;;) {
            if (accept(Tok::Plus)) e = mkBinary(BinOp::Add, std::move(e), parseMul());
            else if (accept(Tok::Minus)) e = mkBinary(BinOp::Sub, std::move(e), parseMul());
            else return e;
        }
    }
    ExprPtr parseMul() {
        ExprPtr e = parseUnary();
        for (;;) {
            if (accept(Tok::Star)) e = mkBinary(BinOp::Mul, std::move(e), parseUnary());
            else if (accept(Tok::Slash)) e = mkBinary(BinOp::Div, std::move(e), parseUnary());
            else return e;
        }
    }
    ExprPtr parseUnary() {
        if (accept(Tok::Minus)) return mkUnary(UnOp::Neg, parseUnary());
        if (accept(Tok::Plus)) return parseUnary();
        return parsePrimary();
    }
    ExprPtr parsePrimary() {
        if (accept(Tok::LParen)) {
            ExprPtr e = parseExpr();
            expect(Tok::RParen, ")");
            return e;
        }
        if (accept(Tok::Kw_Null)) return mkLiteral(Value());
        if (check(Tok::Int) || check(Tok::Float) || check(Tok::Str)) {
            Value v = cur().literal;
            ++p_;
            return mkLiteral(std::move(v));
        }
        if (check(Tok::Kw_Count) || check(Tok::Kw_Sum) || check(Tok::Kw_Avg)) {
            return parseAggregate();
        }
        if (check(Tok::Ident)) {
            std::string name = cur().text;
            ++p_;
            if (accept(Tok::Dot)) return mkColumn(name, parseName("column name"));
            return mkColumn("", name);
        }
        err("expected an expression");
    }
    ExprPtr parseAggregate() {
        AggFunc f;
        switch (cur().type) {
            case Tok::Kw_Count: f = AggFunc::Count; break;
            case Tok::Kw_Sum: f = AggFunc::Sum; break;
            default: f = AggFunc::Avg; break;
        }
        ++p_;
        expect(Tok::LParen, "(");
        if (f == AggFunc::Count && accept(Tok::Star)) {
            expect(Tok::RParen, ")");
            return mkAggregate(AggFunc::Count, nullptr, true);
        }
        ExprPtr arg = parseExpr();
        expect(Tok::RParen, ")");
        return mkAggregate(f, std::move(arg), false);
    }
};

} // namespace

Statement parseSQL(const std::string& sql) {
    Lexer lexer(sql);
    Parser parser(lexer.tokenize());
    return parser.parse();
}

} // namespace simpledb
