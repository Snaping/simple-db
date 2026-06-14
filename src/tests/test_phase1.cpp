// Phase 1 self-tests: exercise the real lexer/parser (AST shape, error
// handling) and the executor's new capabilities -- complex WHERE (AND/OR/NOT,
// parentheses, arithmetic), INNER JOIN, and aggregates (COUNT/SUM/AVG,
// GROUP BY). Returns non-zero on any failure so `ctest` reports it.

#include <filesystem>
#include <iostream>
#include <string>
#include <variant>

#include "execution/executor.hpp"
#include "parser/parser.hpp"
#include "storage/database.hpp"

using namespace simpledb;

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                            \
    do {                                                                      \
        ++g_checks;                                                            \
        if (!(cond)) {                                                         \
            ++g_failures;                                                      \
            std::cerr << "FAIL: " << #cond << "  (line " << __LINE__ << ")\n"; \
        }                                                                     \
    } while (0)

static bool contains(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

// Returns true iff parsing `sql` throws a DBError (used for negative tests).
static bool parseThrows(const std::string& sql) {
    try {
        parseSQL(sql);
        return false;
    } catch (const DBError&) {
        return true;
    }
}

static void testParserAst() {
    {
        Statement st = parseSQL("SELECT * FROM t");
        CHECK(std::holds_alternative<SelectStmt>(st));
        const auto& s = std::get<SelectStmt>(st);
        CHECK(s.items.size() == 1 && s.items[0].star);
        CHECK(s.table == "t");
        CHECK(!s.where);
    }
    {
        Statement st = parseSQL("SELECT a, b FROM t WHERE a = 1 AND b < 2");
        const auto& s = std::get<SelectStmt>(st);
        CHECK(s.items.size() == 2);
        CHECK(s.where && s.where->kind == ExprKind::Binary);
        CHECK(s.where->binop == BinOp::And);
        // Left side of AND is "a = 1".
        CHECK(s.where->lhs->kind == ExprKind::Binary && s.where->lhs->binop == BinOp::Eq);
    }
    {
        Statement st = parseSQL("CREATE TABLE t (a INT, b VARCHAR(10))");
        const auto& s = std::get<CreateTableStmt>(st);
        CHECK(s.columns.size() == 2);
        CHECK(s.columns[0].type == ColumnType::Int);
        CHECK(s.columns[1].type == ColumnType::Varchar);
        CHECK(s.columns[1].size == 10);
    }
    {
        Statement st = parseSQL("SELECT COUNT(*) FROM t");
        const auto& s = std::get<SelectStmt>(st);
        CHECK(s.items.size() == 1 && !s.items[0].star);
        CHECK(s.items[0].expr->kind == ExprKind::Aggregate);
        CHECK(s.items[0].expr->agg == AggFunc::Count && s.items[0].expr->star);
    }
    {
        Statement st =
            parseSQL("SELECT emp.name FROM emp INNER JOIN dept ON emp.dept = dept.did");
        const auto& s = std::get<SelectStmt>(st);
        CHECK(s.joins.size() == 1);
        CHECK(s.joins[0].table == "dept");
        CHECK(s.joins[0].on && s.joins[0].on->kind == ExprKind::Binary);
    }
    {
        // Precedence: NOT binds tighter than AND/OR; parentheses override.
        Statement st = parseSQL("SELECT a FROM t WHERE NOT a = 1 OR a = 2");
        const auto& s = std::get<SelectStmt>(st);
        CHECK(s.where->binop == BinOp::Or);
        CHECK(s.where->lhs->kind == ExprKind::Unary && s.where->lhs->unop == UnOp::Not);
    }

    // Negative tests.
    CHECK(parseThrows("SELECT FROM t"));
    CHECK(parseThrows("SELECT * FROM"));
    CHECK(parseThrows("SELECT * t"));
    CHECK(parseThrows("INSERT INTO t VALUES (1,)"));
    CHECK(parseThrows("CREATE TABLE t (a NOTATYPE)"));
    CHECK(parseThrows("SELECT * FROM t WHERE (a = 1"));
    CHECK(parseThrows("SELECT * FROM emp x")); // table aliases are not supported

    // Transaction control statements.
    {
        Statement st = parseSQL("BEGIN");
        CHECK(std::holds_alternative<BeginStmt>(st));
    }
    {
        Statement st = parseSQL("BEGIN TRANSACTION");
        CHECK(std::holds_alternative<BeginStmt>(st));
    }
    {
        Statement st = parseSQL("COMMIT");
        CHECK(std::holds_alternative<CommitStmt>(st));
    }
    {
        Statement st = parseSQL("ROLLBACK");
        CHECK(std::holds_alternative<RollbackStmt>(st));
    }
}

static void seed(Executor& ex) {
    ex.execute("CREATE TABLE emp (id INT, name VARCHAR(20), dept INT, salary FLOAT)");
    ex.execute("INSERT INTO emp VALUES (1, 'alice', 10, 100.0)");
    ex.execute("INSERT INTO emp VALUES (2, 'bob', 10, 200.0)");
    ex.execute("INSERT INTO emp VALUES (3, 'carol', 20, 150.0)");
    ex.execute("INSERT INTO emp (id, name, dept) VALUES (4, 'dave', 20)"); // salary NULL
    ex.execute("CREATE TABLE dept (did INT, dname VARCHAR(20))");
    ex.execute("INSERT INTO dept VALUES (10, 'eng')");
    ex.execute("INSERT INTO dept VALUES (20, 'sales')");
}

static void testComplexWhere(Executor& ex) {
    {
        std::string r = ex.execute("SELECT name FROM emp WHERE dept = 10 AND salary > 150");
        CHECK(contains(r, "bob"));
        CHECK(!contains(r, "alice"));
        CHECK(contains(r, "(1 row)"));
    }
    {
        std::string r = ex.execute("SELECT name FROM emp WHERE dept = 20 OR id = 1");
        CHECK(contains(r, "alice") && contains(r, "carol") && contains(r, "dave"));
        CHECK(!contains(r, "bob"));
        CHECK(contains(r, "(3 rows)"));
    }
    {
        std::string r = ex.execute("SELECT name FROM emp WHERE NOT dept = 10");
        CHECK(contains(r, "carol") && contains(r, "dave"));
        CHECK(!contains(r, "alice") && !contains(r, "bob"));
        CHECK(contains(r, "(2 rows)"));
    }
    {
        // Arithmetic in WHERE: salary/2 > 75 -> only bob (200/2=100); carol 75 not > 75.
        std::string r = ex.execute("SELECT name FROM emp WHERE salary / 2 > 75");
        CHECK(contains(r, "bob"));
        CHECK(!contains(r, "carol") && !contains(r, "dave"));
        CHECK(contains(r, "(1 row)"));
    }
    {
        // NULL comparison yields UNKNOWN -> dave (NULL salary) is filtered out.
        std::string r = ex.execute("SELECT name FROM emp WHERE salary > 0");
        CHECK(contains(r, "alice") && contains(r, "bob") && contains(r, "carol"));
        CHECK(!contains(r, "dave"));
        CHECK(contains(r, "(3 rows)"));
    }
    {
        // Arithmetic in the projection list (integer math is exact).
        std::string r = ex.execute("SELECT id + 100 FROM emp WHERE id = 1");
        CHECK(contains(r, "101"));
        CHECK(contains(r, "(1 row)"));
    }
}

static void testJoin(Executor& ex) {
    {
        std::string r = ex.execute(
            "SELECT emp.name, dept.dname FROM emp INNER JOIN dept ON emp.dept = dept.did "
            "WHERE emp.id = 1");
        CHECK(contains(r, "alice") && contains(r, "eng"));
        CHECK(contains(r, "(1 row)"));
    }
    {
        std::string r = ex.execute(
            "SELECT emp.name, dept.dname FROM emp JOIN dept ON emp.dept = dept.did");
        CHECK(contains(r, "alice") && contains(r, "bob") && contains(r, "carol") &&
              contains(r, "dave"));
        CHECK(contains(r, "eng") && contains(r, "sales"));
        CHECK(contains(r, "(4 rows)"));
    }
}

static void testAggregates(Executor& ex) {
    {
        std::string r = ex.execute("SELECT COUNT(*) FROM emp");
        CHECK(contains(r, "4"));
        CHECK(contains(r, "(1 row)"));
    }
    {
        // COUNT over a column skips NULLs -> dave excluded.
        std::string r = ex.execute("SELECT COUNT(salary) FROM emp");
        CHECK(contains(r, "3"));
    }
    {
        // SUM over an INT column -> exact integer 60 (10+10+20+20).
        std::string r = ex.execute("SELECT SUM(dept) FROM emp");
        CHECK(contains(r, "60"));
    }
    {
        // AVG(dept) = 60/4 = 15.
        std::string r = ex.execute("SELECT AVG(dept) FROM emp");
        CHECK(contains(r, "15"));
    }
    {
        // SUM(salary) skips NULL: 100+200+150 = 450 ("450" is a substring of the float).
        std::string r = ex.execute("SELECT SUM(salary) FROM emp");
        CHECK(contains(r, "450"));
    }
    {
        // GROUP BY dept: two groups; SUM(salary) = 300 (dept 10) and 150 (dept 20).
        std::string r = ex.execute("SELECT dept, SUM(salary) FROM emp GROUP BY dept");
        CHECK(contains(r, "300"));
        CHECK(contains(r, "150"));
        CHECK(contains(r, "(2 rows)"));
    }
    {
        // GROUP BY with COUNT per group: each dept has 2 employees.
        std::string r = ex.execute("SELECT dept, COUNT(*) FROM emp GROUP BY dept");
        CHECK(contains(r, "(2 rows)"));
    }
    // A non-aggregated, non-grouped column alongside an aggregate is an error.
    {
        bool threw = false;
        try {
            ex.execute("SELECT name, COUNT(*) FROM emp");
        } catch (const DBError&) {
            threw = true;
        }
        CHECK(threw);
    }
}

int main() {
    namespace fs = std::filesystem;
    const std::string base = "phase1_test_data";
    std::error_code ec;
    fs::remove_all(base, ec);

    testParserAst();

    {
        Database db(base + "/db");
        Executor ex(db);
        seed(ex);
        testComplexWhere(ex);
        testJoin(ex);
        testAggregates(ex);
    }

    fs::remove_all(base, ec); // best-effort cleanup

    std::cout << (g_checks - g_failures) << "/" << g_checks << " checks passed\n";
    if (g_failures) {
        std::cerr << g_failures << " FAILURE(S)\n";
        return 1;
    }
    std::cout << "All Phase 1 tests passed.\n";
    return 0;
}
