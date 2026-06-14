#include "concurrency/lock_manager.hpp"

#include <algorithm>

namespace simpledb {

LockManager::LockManager(std::chrono::milliseconds timeout)
    : timeout_(timeout) {}

bool LockManager::isCompatible(const std::vector<LockEntry>& entries,
                               LockMode mode, uint64_t requestingTxn) const {
    for (const auto& e : entries) {
        if (e.txnId == requestingTxn) continue; // own lock is compatible
        if (e.mode == LockMode::Exclusive || mode == LockMode::Exclusive)
            return false;
    }
    return true;
}

void LockManager::addWaitEdges(uint64_t txn, const std::vector<LockEntry>& entries) {
    auto& waiters = wait_for_[txn];
    for (const auto& e : entries) {
        if (e.txnId != txn) waiters.insert(e.txnId);
    }
}

void LockManager::removeWaitEdges(uint64_t txn) {
    wait_for_.erase(txn);
    // Also remove any edges pointing to this txn.
    for (auto& kv : wait_for_) kv.second.erase(txn);
}

bool LockManager::hasCycle(uint64_t start) const {
    std::unordered_set<uint64_t> visited;
    std::unordered_set<uint64_t> inStack;

    // Iterative DFS.
    std::vector<std::pair<uint64_t, bool>> stack; // (node, isPostVisit)
    stack.push_back({start, false});

    while (!stack.empty()) {
        auto [node, post] = stack.back();
        stack.pop_back();

        if (post) {
            inStack.erase(node);
            continue;
        }
        if (inStack.count(node)) return true; // back edge = cycle
        if (visited.count(node)) continue;

        visited.insert(node);
        inStack.insert(node);
        stack.push_back({node, true}); // post-visit marker

        auto it = wait_for_.find(node);
        if (it != wait_for_.end()) {
            for (uint64_t neighbor : it->second) {
                if (inStack.count(neighbor)) return true;
                if (!visited.count(neighbor))
                    stack.push_back({neighbor, false});
            }
        }
    }
    return false;
}

bool LockManager::acquireLock(uint64_t txnId, const ResourceId& res,
                              LockMode mode) {
    std::unique_lock<std::mutex> lock(mtx_);

    auto& entries = lock_table_[res];

    // Check if this txn already holds a lock on this resource.
    for (const auto& e : entries) {
        if (e.txnId == txnId) {
            // Already holds a lock; if same or weaker mode, it's fine.
            if (e.mode == mode || (e.mode == LockMode::Exclusive && mode == LockMode::Shared))
                return true;
            // Shared -> Exclusive needs upgrade.
            break;
        }
    }

    // Wait loop with deadlock detection.
    while (!isCompatible(entries, mode, txnId)) {
        addWaitEdges(txnId, entries);
        if (hasCycle(txnId)) {
            removeWaitEdges(txnId);
            return false; // deadlock detected
        }

        auto status = cv_.wait_for(lock, timeout_, [&]() {
            return isCompatible(entries, mode, txnId);
        });

        if (!status) {
            // Timeout.
            removeWaitEdges(txnId);
            return false;
        }
    }

    removeWaitEdges(txnId);
    entries.push_back({txnId, mode});
    return true;
}

bool LockManager::upgradeLock(uint64_t txnId, const ResourceId& res) {
    std::unique_lock<std::mutex> lock(mtx_);

    auto& entries = lock_table_[res];

    // Find the existing S lock for this txn.
    bool hasShared = false;
    for (const auto& e : entries) {
        if (e.txnId == txnId && e.mode == LockMode::Shared) {
            hasShared = true;
            break;
        }
    }
    if (!hasShared) return false; // no S lock to upgrade from

    // Temporarily remove the S lock to check compatibility for X.
    entries.erase(
        std::remove_if(entries.begin(), entries.end(),
                       [&](const LockEntry& e) {
                           return e.txnId == txnId && e.mode == LockMode::Shared;
                       }),
        entries.end());

    while (!isCompatible(entries, LockMode::Exclusive, txnId)) {
        addWaitEdges(txnId, entries);
        if (hasCycle(txnId)) {
            removeWaitEdges(txnId);
            // Re-add the S lock before failing.
            entries.push_back({txnId, LockMode::Shared});
            return false;
        }

        auto status = cv_.wait_for(lock, timeout_, [&]() {
            return isCompatible(entries, LockMode::Exclusive, txnId);
        });

        if (!status) {
            removeWaitEdges(txnId);
            entries.push_back({txnId, LockMode::Shared});
            return false;
        }
    }

    removeWaitEdges(txnId);
    entries.push_back({txnId, LockMode::Exclusive});
    return true;
}

void LockManager::releaseAll(uint64_t txnId) {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        removeFromLockTable(txnId);
        removeWaitEdges(txnId);
    }
    cv_.notify_all();
}

void LockManager::removeFromLockTable(uint64_t txnId) {
    for (auto it = lock_table_.begin(); it != lock_table_.end();) {
        auto& entries = it->second;
        entries.erase(
            std::remove_if(entries.begin(), entries.end(),
                           [&](const LockEntry& e) { return e.txnId == txnId; }),
            entries.end());
        if (entries.empty())
            it = lock_table_.erase(it);
        else
            ++it;
    }
}

bool LockManager::holdsLock(uint64_t txnId, const ResourceId& res,
                            LockMode mode) const {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = lock_table_.find(res);
    if (it == lock_table_.end()) return false;
    for (const auto& e : it->second) {
        if (e.txnId == txnId) {
            if (mode == LockMode::Shared) return true; // S or X both satisfy
            return e.mode == LockMode::Exclusive;
        }
    }
    return false;
}

} // namespace simpledb
