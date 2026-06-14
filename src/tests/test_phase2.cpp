// Phase 2 self-tests. Starts with the B+ tree in isolation (the riskiest
// component); IndexManager and end-to-end optimizer tests are added as those
// pieces land. Returns non-zero on any failure.

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "execution/executor.hpp"
#include "index/bplustree.hpp"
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

static RID rid(uint32_t p) { return RID{p, 0}; }

static bool hasRID(const std::vector<RID>& v, const RID& r) {
    for (const auto& x : v)
        if (x == r) return true;
    return false;
}

static void testBPlusTree() {
    // Small order forces frequent splits and a multi-level tree.
    BPlusTree tree(4);
    const int N = 300;
    for (int i = 1; i <= N; ++i) tree.insert(Value(static_cast<int64_t>(i)), rid(i));

    CHECK(tree.keyCount() == static_cast<size_t>(N));

    bool allFound = true;
    for (int i = 1; i <= N; ++i) {
        auto r = tree.find(Value(static_cast<int64_t>(i)));
        if (r.size() != 1 || !hasRID(r, rid(i))) allFound = false;
    }
    CHECK(allFound);
    CHECK(tree.find(Value(static_cast<int64_t>(0))).empty());
    CHECK(tree.find(Value(static_cast<int64_t>(N + 1))).empty());

    // Inclusive range [100, 110] -> 11 keys.
    {
        Value lo(static_cast<int64_t>(100)), hi(static_cast<int64_t>(110));
        auto r = tree.range(&lo, true, &hi, true);
        CHECK(r.size() == 11);
        CHECK(hasRID(r, rid(100)) && hasRID(r, rid(110)));
        CHECK(!hasRID(r, rid(99)) && !hasRID(r, rid(111)));
    }
    // Exclusive range (100, 110) -> 9 keys.
    {
        Value lo(static_cast<int64_t>(100)), hi(static_cast<int64_t>(110));
        auto r = tree.range(&lo, false, &hi, false);
        CHECK(r.size() == 9);
        CHECK(!hasRID(r, rid(100)) && !hasRID(r, rid(110)));
        CHECK(hasRID(r, rid(101)) && hasRID(r, rid(109)));
    }
    // Half-open ranges via null bounds.
    {
        Value hi(static_cast<int64_t>(5));
        auto r = tree.range(nullptr, true, &hi, true); // keys 1..5
        CHECK(r.size() == 5 && hasRID(r, rid(1)) && hasRID(r, rid(5)));
    }
    {
        Value lo(static_cast<int64_t>(296));
        auto r = tree.range(&lo, true, nullptr, true); // keys 296..300
        CHECK(r.size() == 5 && hasRID(r, rid(296)) && hasRID(r, rid(300)));
    }

    // Lazy erase: removing a unique key drops it; keyCount falls by one.
    tree.erase(Value(static_cast<int64_t>(50)), rid(50));
    CHECK(tree.find(Value(static_cast<int64_t>(50))).empty());
    CHECK(tree.keyCount() == static_cast<size_t>(N - 1));

    // Descending insertion order should yield the same logical contents.
    {
        BPlusTree desc(4);
        for (int i = N; i >= 1; --i) desc.insert(Value(static_cast<int64_t>(i)), rid(i));
        CHECK(desc.keyCount() == static_cast<size_t>(N));
        CHECK(hasRID(desc.find(Value(static_cast<int64_t>(123))), rid(123)));
    }

    // Duplicate keys accumulate RID buckets; erasing one keeps the key alive.
    {
        BPlusTree dup(4);
        Value k(static_cast<int64_t>(7));
        dup.insert(k, rid(1));
        dup.insert(k, rid(2));
        dup.insert(k, rid(3));
        auto r = dup.find(k);
        CHECK(r.size() == 3 && hasRID(r, rid(1)) && hasRID(r, rid(2)) && hasRID(r, rid(3)));
        dup.erase(k, rid(2));
        auto r2 = dup.find(k);
        CHECK(r2.size() == 2 && !hasRID(r2, rid(2)));
        CHECK(dup.keyCount() == 1);
    }

    // Text keys (exercises Value's string ordering).
    {
        BPlusTree st(4);
        st.insert(Value("alice"), rid(1));
        st.insert(Value("bob"), rid(2));
        st.insert(Value("carol"), rid(3));
        CHECK(hasRID(st.find(Value("bob")), rid(2)));
        Value lo("aa"), hi("c");
        auto r = st.range(&lo, true, &hi, true); // "alice","bob" (< "c")
        CHECK(r.size() == 2 && hasRID(r, rid(1)) && hasRID(r, rid(2)));
    }
}

// End-to-end: IndexManager + the executor's index-aware optimizer, including
// maintenance across INSERT/UPDATE/DELETE and index-definition persistence.
static void testIndexAndOptimizer() {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "simpledb_phase2_data";
    std::error_code ec;
    fs::remove_all(dir, ec); // start from a clean data directory

    {
        Database db(dir.string());
        Executor ex(db);
        ex.execute("CREATE TABLE t (id INT, name VARCHAR(32), age INT)");
        for (int i = 1; i <= 50; ++i) {
            ex.execute("INSERT INTO t VALUES (" + std::to_string(i) + ", 'n" +
                       std::to_string(i) + "', " + std::to_string(i % 10) + ")");
        }
        ex.execute("CREATE INDEX idx_id ON t (id)");

        // Equality point lookup served by the index.
        CHECK(ex.execute("SELECT id FROM t WHERE id = 25").find("(1 row)") !=
              std::string::npos);
        // Range scan served by the index: [10, 12] -> 3 rows.
        CHECK(ex.execute("SELECT id FROM t WHERE id >= 10 AND id <= 12")
                  .find("(3 rows)") != std::string::npos);

        // INSERT maintenance: a new key becomes visible through the index.
        ex.execute("INSERT INTO t VALUES (100, 'big', 0)");
        CHECK(ex.execute("SELECT id FROM t WHERE id = 100").find("(1 row)") !=
              std::string::npos);
        // UPDATE maintenance: the indexed key moves 100 -> 101.
        ex.execute("UPDATE t SET id = 101 WHERE id = 100");
        CHECK(ex.execute("SELECT id FROM t WHERE id = 100").find("(0 rows)") !=
              std::string::npos);
        CHECK(ex.execute("SELECT id FROM t WHERE id = 101").find("(1 row)") !=
              std::string::npos);
        // DELETE maintenance: the key disappears from the index.
        ex.execute("DELETE FROM t WHERE id = 101");
        CHECK(ex.execute("SELECT id FROM t WHERE id = 101").find("(0 rows)") !=
              std::string::npos);
    }

    // Reopen the database: the index *definition* persisted and the tree is
    // rebuilt lazily from the heap on first use.
    {
        Database db(dir.string());
        Executor ex(db);
        CHECK(ex.execute("SELECT id FROM t WHERE id = 25").find("(1 row)") !=
              std::string::npos);

        // A fresh index on another column; age = i % 10, so age = 5 -> 5 rows.
        ex.execute("CREATE INDEX idx_age ON t (age)");
        CHECK(ex.execute("SELECT id FROM t WHERE age = 5").find("(5 rows)") !=
              std::string::npos);

        // After dropping the id index the same query still returns correctly,
        // now via a sequential scan.
        ex.execute("DROP INDEX idx_id");
        CHECK(ex.execute("SELECT id FROM t WHERE id = 25").find("(1 row)") !=
              std::string::npos);

        // Rebuild the age index and verify it still works.
        db.indexes().rebuildIndex("idx_age");
        CHECK(ex.execute("SELECT id FROM t WHERE age = 5").find("(5 rows)") !=
              std::string::npos);
    }

    fs::remove_all(dir, ec);
}

int main() {
    testBPlusTree();
    testIndexAndOptimizer();

    std::cout << (g_checks - g_failures) << "/" << g_checks << " checks passed\n";
    if (g_failures) {
        std::cerr << g_failures << " FAILURE(S)\n";
        return 1;
    }
    std::cout << "All Phase 2 tests passed.\n";
    return 0;
}
