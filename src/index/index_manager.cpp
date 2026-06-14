#include "index/index_manager.hpp"

#include <fstream>
#include <sstream>

#include "storage/database.hpp"
#include "concurrency/transaction.hpp"
#include "concurrency/lock_manager.hpp"

namespace simpledb {

IndexManager::IndexManager(Database* db, std::string dataDir)
    : db_(db), metaPath_(std::move(dataDir) + "/indexes.meta") {
    load();
}

int IndexManager::resolveColIdx(const std::string& table,
                                const std::string& column) const {
    const Schema& schema = db_->catalog().getTable(table).schema; // throws if absent
    int idx = schema.indexOf(column);
    if (idx < 0) throw DBError("no such column: " + table + "." + column);
    return idx;
}

IndexManager::Index* IndexManager::find(const std::string& table,
                                        const std::string& column) {
    for (auto& kv : byName_)
        if (kv.second.table == table && kv.second.column == column) return &kv.second;
    return nullptr;
}

bool IndexManager::hasIndex(const std::string& table, const std::string& column) const {
    for (const auto& kv : byName_)
        if (kv.second.table == table && kv.second.column == column) return true;
    return false;
}

void IndexManager::ensureBuilt(Index& ix) {
    if (ix.built) return;
    HeapFile& heap = db_->heap(ix.table);
    int col = ix.colIdx;
    heap.forEach([&](const RID& rid, const Row& row) {
        const Value& key = row[static_cast<size_t>(col)];
        if (!key.isNull()) ix.tree.insert(key, rid); // NULLs are not indexed
    });
    ix.built = true;
    ++stats_.builds;
}

void IndexManager::createIndex(const std::string& name, const std::string& table,
                               const std::string& column) {
    if (byName_.count(name)) throw DBError("index already exists: " + name);
    int colIdx = resolveColIdx(table, column); // validates table + column

    auto [it, ok] = byName_.try_emplace(name);
    Index& ix = it->second;
    ix.name = name;
    ix.table = table;
    ix.column = column;
    ix.colIdx = colIdx;
    ix.built = false;
    ensureBuilt(ix); // build now so the index is immediately usable
    save();
}

void IndexManager::dropIndex(const std::string& name) {
    if (byName_.erase(name) == 0) throw DBError("no such index: " + name);
    save();
}

void IndexManager::dropIndexesForTable(const std::string& table) {
    bool changed = false;
    for (auto it = byName_.begin(); it != byName_.end();) {
        if (it->second.table == table) {
            it = byName_.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed) save();
}

void IndexManager::onInsert(const std::string& table, const Row& row, const RID& rid) {
    for (auto& kv : byName_) {
        Index& ix = kv.second;
        if (ix.table != table || !ix.built) continue;
        const Value& key = row[static_cast<size_t>(ix.colIdx)];
        if (!key.isNull()) ix.tree.insert(key, rid);
    }
}

void IndexManager::onDelete(const std::string& table, const Row& row, const RID& rid) {
    for (auto& kv : byName_) {
        Index& ix = kv.second;
        if (ix.table != table || !ix.built) continue;
        const Value& key = row[static_cast<size_t>(ix.colIdx)];
        if (!key.isNull()) ix.tree.erase(key, rid);
    }
}

void IndexManager::onUpdate(const std::string& table, const Row& oldRow,
                            const RID& oldRid, const Row& newRow, const RID& newRid) {
    for (auto& kv : byName_) {
        Index& ix = kv.second;
        if (ix.table != table || !ix.built) continue;
        const Value& oldKey = oldRow[static_cast<size_t>(ix.colIdx)];
        const Value& newKey = newRow[static_cast<size_t>(ix.colIdx)];
        if (!oldKey.isNull()) ix.tree.erase(oldKey, oldRid);
        if (!newKey.isNull()) ix.tree.insert(newKey, newRid);
    }
}

std::vector<RID> IndexManager::pointLookup(const std::string& table,
                                           const std::string& column,
                                           const Value& key) {
    Index* ix = find(table, column);
    if (!ix) throw DBError("no index on " + table + "." + column);
    ensureBuilt(*ix);
    ++stats_.pointLookups;
    return ix->tree.find(key);
}

std::vector<RID> IndexManager::rangeLookup(const std::string& table,
                                           const std::string& column, const Value* lo,
                                           bool loIncl, const Value* hi, bool hiIncl) {
    Index* ix = find(table, column);
    if (!ix) throw DBError("no index on " + table + "." + column);
    ensureBuilt(*ix);
    ++stats_.rangeLookups;
    return ix->tree.range(lo, loIncl, hi, hiIncl);
}

std::vector<std::string> IndexManager::listIndexes() const {
    std::vector<std::string> out;
    for (const auto& kv : byName_) out.push_back(kv.first);
    return out;
}

void IndexManager::load() {
    std::ifstream in(metaPath_);
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        std::istringstream ss(line);
        std::string name, table, column;
        if (!std::getline(ss, name, '\t')) continue;
        if (!std::getline(ss, table, '\t')) continue;
        if (!std::getline(ss, column, '\t')) continue;
        // Skip definitions whose table/column no longer exist (stale meta).
        int colIdx;
        try {
            colIdx = resolveColIdx(table, column);
        } catch (const DBError&) {
            continue;
        }
        auto [it, ok] = byName_.try_emplace(name);
        Index& ix = it->second;
        ix.name = name;
        ix.table = table;
        ix.column = column;
        ix.colIdx = colIdx;
        ix.built = false; // rebuilt lazily on first use
    }
}

void IndexManager::save() const {
    std::ofstream out(metaPath_, std::ios::trunc);
    for (const auto& kv : byName_) {
        const Index& ix = kv.second;
        out << ix.name << '\t' << ix.table << '\t' << ix.column << '\n';
    }
}

std::vector<RID> IndexManager::pointLookupLocked(const std::string& table,
                                                  const std::string& column,
                                                  const Value& key,
                                                  Transaction* txn,
                                                  LockManager& lockMgr) {
    std::vector<RID> rids = pointLookup(table, column, key);
    if (txn) {
        for (const auto& rid : rids) {
            ResourceId res{table, true, rid};
            lockMgr.acquireLock(txn->id(), res, LockMode::Shared);
        }
    }
    return rids;
}

std::vector<RID> IndexManager::rangeLookupLocked(const std::string& table,
                                                  const std::string& column,
                                                  const Value* lo, bool loIncl,
                                                  const Value* hi, bool hiIncl,
                                                  Transaction* txn,
                                                  LockManager& lockMgr) {
    std::vector<RID> rids = rangeLookup(table, column, lo, loIncl, hi, hiIncl);
    if (txn) {
        for (const auto& rid : rids) {
            ResourceId res{table, true, rid};
            lockMgr.acquireLock(txn->id(), res, LockMode::Shared);
        }
    }
    return rids;
}

void IndexManager::rebuildIndex(const std::string& name) {
    auto it = byName_.find(name);
    if (it == byName_.end()) throw DBError("no such index: " + name);
    Index& ix = it->second;
    ix.tree.clear();
    ix.built = false;
    ensureBuilt(ix);
}

} // namespace simpledb
