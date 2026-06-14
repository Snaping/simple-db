#pragma once
// IndexManager: owns the engine's secondary indexes, one B+ tree per indexed
// (table, column). Trees live in memory and are built lazily by scanning the
// table's heap; index *definitions* are persisted to <dataDir>/indexes.meta so
// they survive restarts (the trees are rebuilt on first use after a restart).
//
// The executor drives maintenance: after it mutates a heap it calls the
// onInsert/onUpdate/onDelete hooks. Lookups return candidate RIDs; the executor
// still applies the full WHERE predicate, so an index only needs to yield a
// superset of matching rows.

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "common/value.hpp"
#include "index/bplustree.hpp"

namespace simpledb {

class Database; // broken cycle: defined in storage/database.hpp
class Transaction;
class LockManager;

struct IndexStats {
    size_t builds = 0;
    size_t pointLookups = 0;
    size_t rangeLookups = 0;
};

class IndexManager {
public:
    IndexManager(Database* db, std::string dataDir);

    void createIndex(const std::string& name, const std::string& table,
                     const std::string& column);
    void dropIndex(const std::string& name);
    void dropIndexesForTable(const std::string& table);

    bool hasIndex(const std::string& table, const std::string& column) const;

    // Maintenance hooks. No-ops for indexes that have not been built yet (those
    // pick up current data when they are first built).
    void onInsert(const std::string& table, const Row& row, const RID& rid);
    void onDelete(const std::string& table, const Row& row, const RID& rid);
    void onUpdate(const std::string& table, const Row& oldRow, const RID& oldRid,
                  const Row& newRow, const RID& newRid);

    std::vector<RID> pointLookup(const std::string& table, const std::string& column,
                                 const Value& key);
    std::vector<RID> rangeLookup(const std::string& table, const std::string& column,
                                 const Value* lo, bool loIncl, const Value* hi,
                                 bool hiIncl);

    const IndexStats& stats() const { return stats_; }
    std::vector<std::string> listIndexes() const;

    // Lock-aware lookups: acquire S locks on found RIDs before returning.
    std::vector<RID> pointLookupLocked(const std::string& table,
                                       const std::string& column,
                                       const Value& key,
                                       Transaction* txn, LockManager& lockMgr);
    std::vector<RID> rangeLookupLocked(const std::string& table,
                                       const std::string& column,
                                       const Value* lo, bool loIncl,
                                       const Value* hi, bool hiIncl,
                                       Transaction* txn, LockManager& lockMgr);

    // Rebuild an index from scratch (clear tree, re-scan heap).
    void rebuildIndex(const std::string& name);

private:
    struct Index {
        std::string name;
        std::string table;
        std::string column;
        int colIdx = -1;
        bool built = false;
        BPlusTree tree;
    };

    Database* db_;
    std::string metaPath_;
    std::map<std::string, Index> byName_;
    IndexStats stats_;

    Index* find(const std::string& table, const std::string& column);
    void ensureBuilt(Index& ix);
    int resolveColIdx(const std::string& table, const std::string& column) const;
    void load();
    void save() const;
};

} // namespace simpledb
