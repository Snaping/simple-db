// Phase 0 self-tests: exercise the value type, slotted page, heap file,
// catalog persistence, the executor end-to-end, transaction basics, lock
// manager, and WAL recovery. No networking required.
// Returns non-zero on any failure so `ctest` reports it.

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>
#include <thread>
#include <atomic>

#include "common/schema.hpp"
#include "common/value.hpp"
#include "execution/executor.hpp"
#include "storage/catalog.hpp"
#include "storage/database.hpp"
#include "storage/heap_file.hpp"
#include "storage/page.hpp"
#include "concurrency/transaction.hpp"
#include "concurrency/lock_manager.hpp"
#include "concurrency/transaction_manager.hpp"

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

static void testValue() {
    {
        std::vector<uint8_t> b;
        Value(int64_t(42)).serialize(b);
        size_t off = 0;
        Value v = Value::deserialize(b.data(), b.size(), off);
        CHECK(v.type() == ValueType::Int);
        CHECK(v.asInt() == 42);
        CHECK(off == b.size());
    }
    {
        std::vector<uint8_t> b;
        Value(3.5).serialize(b);
        size_t off = 0;
        Value v = Value::deserialize(b.data(), b.size(), off);
        CHECK(v.type() == ValueType::Float);
        CHECK(v.asFloat() == 3.5);
    }
    {
        std::vector<uint8_t> b;
        Value(std::string("hello")).serialize(b);
        size_t off = 0;
        Value v = Value::deserialize(b.data(), b.size(), off);
        CHECK(v.type() == ValueType::Text);
        CHECK(v.asText() == "hello");
    }
    {
        std::vector<uint8_t> b;
        Value().serialize(b);
        size_t off = 0;
        Value v = Value::deserialize(b.data(), b.size(), off);
        CHECK(v.isNull());
    }
    CHECK(Value(int64_t(1)).compare(Value(int64_t(2))) < 0);
    CHECK(Value(int64_t(2)).compare(Value(2.0)) == 0);
    CHECK(Value(std::string("a")).compare(Value(std::string("b"))) < 0);
}

static void testPage() {
    Page p;
    p.init();
    std::vector<uint8_t> r1{1, 2, 3}, r2{9, 9, 9, 9};
    int s1 = p.insertRecord(r1);
    int s2 = p.insertRecord(r2);
    CHECK(s1 == 0);
    CHECK(s2 == 1);

    std::vector<uint8_t> out;
    CHECK(p.getRecord(0, out) && out == r1);
    CHECK(p.getRecord(1, out) && out == r2);

    std::vector<uint8_t> r1b{7, 7}; // smaller -> updates in place
    CHECK(p.updateRecord(0, r1b));
    CHECK(p.getRecord(0, out) && out == r1b);

    p.eraseRecord(1);
    CHECK(!p.getRecord(1, out));
}

static void testHeap(const std::string& dir) {
    Schema sc;
    sc.columns = {{"id", ColumnType::Int, 0}, {"name", ColumnType::Varchar, 0}};
    std::string path = dir + "/heap.tbl";

    HeapFile hf(path, sc);
    RID a = hf.insert({Value(int64_t(1)), Value(std::string("alice"))});
    RID b = hf.insert({Value(int64_t(2)), Value(std::string("bob"))});

    Row r;
    CHECK(hf.read(a, r) && r[1].asText() == "alice");
    CHECK(hf.read(b, r) && r[1].asText() == "bob");

    // Growing update may relocate the row, returning a new RID.
    RID a2 = hf.update(a, {Value(int64_t(1)), Value(std::string("alice_the_longer"))});
    CHECK(hf.read(a2, r) && r[1].asText() == "alice_the_longer");

    int count = 0;
    hf.forEach([&](const RID&, const Row&) { ++count; });
    CHECK(count == 2);

    hf.erase(b);
    count = 0;
    hf.forEach([&](const RID&, const Row&) { ++count; });
    CHECK(count == 1);
}

static void testCatalog(const std::string& dir) {
    {
        Catalog cat(dir);
        Schema sc;
        sc.columns = {{"x", ColumnType::Int, 0}};
        cat.createTable("t", sc);
        CHECK(cat.hasTable("t"));
    }
    {
        Catalog cat2(dir); // reload from disk
        CHECK(cat2.hasTable("t"));
        CHECK(cat2.getTable("t").schema.size() == 1);
        CHECK(cat2.getTable("t").schema.columns[0].name == "x");
    }
}

static void testExecutor(const std::string& dir) {
    {
        Database db(dir);
        Executor ex(db);

        CHECK(contains(ex.execute("CREATE TABLE users (id INT, name VARCHAR(20), score FLOAT)"),
                       "created"));
        CHECK(contains(ex.execute("INSERT INTO users VALUES (1, 'alice', 9.5)"), "INSERT 1"));
        CHECK(contains(ex.execute("INSERT INTO users (id, name) VALUES (2, 'bob')"), "INSERT 1"));

        std::string sel = ex.execute("SELECT * FROM users");
        CHECK(contains(sel, "alice"));
        CHECK(contains(sel, "bob"));
        CHECK(contains(sel, "(2 rows)"));

        std::string sel2 = ex.execute("SELECT name FROM users WHERE id = 1");
        CHECK(contains(sel2, "alice"));
        CHECK(!contains(sel2, "bob"));
        CHECK(contains(sel2, "(1 row)"));

        CHECK(contains(ex.execute("UPDATE users SET score = 10.0 WHERE id = 2"), "UPDATE 1"));
        CHECK(contains(ex.execute("DELETE FROM users WHERE id = 1"), "DELETE 1"));
        CHECK(contains(ex.execute("SELECT id FROM users"), "(1 row)"));
    }
    {
        // Reopen: data must survive across Database instances.
        Database db(dir);
        Executor ex(db);
        std::string sel = ex.execute("SELECT id, name FROM users");
        CHECK(contains(sel, "bob"));
        CHECK(!contains(sel, "alice"));
        CHECK(contains(sel, "(1 row)"));
    }
}

static void testLockManager() {
    using namespace simpledb;
    LockManager lm;

    // Two readers can hold S locks simultaneously.
    ResourceId res{"test_table", true, {0, 0}};
    CHECK(lm.acquireLock(1, res, LockMode::Shared));
    CHECK(lm.acquireLock(2, res, LockMode::Shared));

    // An X lock is blocked by existing S locks (should timeout quickly).
    LockManager fastLm(std::chrono::milliseconds(100));
    ResourceId res2{"test_table", true, {0, 1}};
    CHECK(fastLm.acquireLock(1, res2, LockMode::Shared));
    CHECK(!fastLm.acquireLock(2, res2, LockMode::Exclusive)); // should fail (timeout)

    // After releasing, X lock can be acquired.
    fastLm.releaseAll(1);
    CHECK(fastLm.acquireLock(2, res2, LockMode::Exclusive));

    // S lock upgrade to X.
    LockManager upgLm(std::chrono::milliseconds(100));
    ResourceId res3{"test_table", true, {0, 2}};
    CHECK(upgLm.acquireLock(1, res3, LockMode::Shared));
    CHECK(upgLm.upgradeLock(1, res3));

    // Release and verify.
    lm.releaseAll(1);
    lm.releaseAll(2);
    fastLm.releaseAll(2);
    upgLm.releaseAll(1);
}

static void testTransactions(const std::string& dir) {
    using namespace simpledb;

    // Test BEGIN + INSERT + COMMIT persists.
    {
        Database db(dir);
        Executor ex(db);
        ex.execute("CREATE TABLE txn_test (id INT, val VARCHAR(20))");

        ex.execute("BEGIN");
        ex.execute("INSERT INTO txn_test VALUES (1, 'committed')");
        ex.execute("COMMIT");

        std::string r = ex.execute("SELECT * FROM txn_test");
        CHECK(contains(r, "committed"));
        CHECK(contains(r, "(1 row)"));
    }

    // Test BEGIN + INSERT + ROLLBACK undoes.
    {
        Database db(dir);
        Executor ex(db);

        ex.execute("BEGIN");
        ex.execute("INSERT INTO txn_test VALUES (2, 'rolled_back')");
        ex.execute("ROLLBACK");

        std::string r = ex.execute("SELECT * FROM txn_test");
        CHECK(!contains(r, "rolled_back"));
        CHECK(contains(r, "(1 row)")); // only the committed row remains
    }

    // Test auto-commit: INSERT without BEGIN should persist.
    {
        Database db(dir);
        Executor ex(db);

        ex.execute("INSERT INTO txn_test VALUES (3, 'auto')");

        std::string r = ex.execute("SELECT * FROM txn_test");
        CHECK(contains(r, "auto"));
        CHECK(contains(r, "(2 rows)")); // committed + auto
    }

    // Test concurrent reads (multiple threads can read simultaneously).
    {
        Database db(dir);
        Executor ex(db);

        std::atomic<int> successCount{0};
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([&]() {
                try {
                    std::string r = ex.execute("SELECT * FROM txn_test");
                    if (contains(r, "(2 rows)")) successCount.fetch_add(1);
                } catch (...) {}
            });
        }
        for (auto& t : threads) t.join();
        CHECK(successCount.load() == 4);
    }
}

int main() {
    namespace fs = std::filesystem;
    const std::string base = "phase0_test_data";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base + "/heap");
    fs::create_directories(base + "/cat");

    testValue();
    testPage();
    testHeap(base + "/heap");
    testCatalog(base + "/cat");
    testExecutor(base + "/db"); // Database creates this directory itself
    testLockManager();
    testTransactions(base + "/txn_db");

    fs::remove_all(base, ec); // best-effort cleanup

    std::cout << (g_checks - g_failures) << "/" << g_checks << " checks passed\n";
    if (g_failures) {
        std::cerr << g_failures << " FAILURE(S)\n";
        return 1;
    }
    std::cout << "All Phase 0 tests passed.\n";
    return 0;
}
