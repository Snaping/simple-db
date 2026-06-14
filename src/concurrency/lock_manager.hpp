#pragma once
// LockManager: 2PL-compliant lock manager with table-level and row-level
// locking. Shared (S) locks for reads, Exclusive (X) locks for writes.
// Deadlock detection via wait-for graph cycle detection.

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "common/value.hpp"

namespace simpledb {

enum class LockMode { Shared, Exclusive };

struct ResourceId {
    std::string table;
    bool isRow = false;
    RID rid;

    bool operator==(const ResourceId& o) const {
        return table == o.table && isRow == o.isRow &&
               (!isRow || rid == o.rid);
    }
};

struct ResourceIdHash {
    size_t operator()(const ResourceId& r) const {
        size_t h = std::hash<std::string>{}(r.table);
        h ^= std::hash<bool>{}(r.isRow) << 1;
        if (r.isRow) {
            h ^= std::hash<uint32_t>{}(r.rid.page_id) << 2;
            h ^= std::hash<uint16_t>{}(r.rid.slot) << 18;
        }
        return h;
    }
};

struct LockEntry {
    uint64_t txnId;
    LockMode mode;
};

class LockManager {
public:
    // Default timeout: 5 seconds for deadlock detection.
    explicit LockManager(std::chrono::milliseconds timeout = std::chrono::milliseconds(5000));

    // Acquire a lock on the resource. Blocks if incompatible locks are held.
    // Returns true if acquired, false if timeout/deadlock detected.
    bool acquireLock(uint64_t txnId, const ResourceId& res, LockMode mode);

    // Upgrade a Shared lock to Exclusive for the given transaction.
    // Returns true if upgraded, false on timeout/deadlock.
    bool upgradeLock(uint64_t txnId, const ResourceId& res);

    // Release all locks held by a transaction and wake any waiters.
    void releaseAll(uint64_t txnId);

    // Check if a transaction holds a specific lock.
    bool holdsLock(uint64_t txnId, const ResourceId& res, LockMode mode) const;

private:
    std::chrono::milliseconds timeout_;

    mutable std::mutex mtx_;
    std::condition_variable cv_;

    std::unordered_map<ResourceId, std::vector<LockEntry>, ResourceIdHash> lock_table_;

    // Wait-for graph: txn A -> set of txns that A is waiting for.
    std::unordered_map<uint64_t, std::unordered_set<uint64_t>> wait_for_;

    // Check compatibility: can `mode` be granted given the existing entries?
    bool isCompatible(const std::vector<LockEntry>& entries, LockMode mode,
                      uint64_t requestingTxn) const;

    // DFS cycle detection from `start` in the wait-for graph.
    bool hasCycle(uint64_t start) const;

    // Add an edge to the wait-for graph: `txn` is waiting for all holders.
    void addWaitEdges(uint64_t txn, const std::vector<LockEntry>& entries);
    void removeWaitEdges(uint64_t txn);

    // Remove all entries for a transaction from the lock table.
    void removeFromLockTable(uint64_t txnId);
};

} // namespace simpledb
