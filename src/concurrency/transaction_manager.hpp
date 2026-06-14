#pragma once
// TransactionManager: coordinates transaction lifecycle — begin, commit,
// rollback, and crash recovery. Owns the LockManager and RedoLogManager.

#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "concurrency/lock_manager.hpp"
#include "concurrency/redo_log.hpp"
#include "concurrency/transaction.hpp"

namespace simpledb {

class Database; // forward declaration

class TransactionManager {
public:
    TransactionManager(Database& db, const std::string& redoDir);

    // Begin a new transaction. Returns a pointer to the transaction (owned by
    // this manager). The pointer is valid until commit/rollback.
    Transaction* begin();

    // Commit the transaction: flush WAL, release locks.
    void commit(Transaction* txn);

    // Rollback the transaction: undo mutations, release locks.
    void rollback(Transaction* txn);

    // Crash recovery: called once during Database construction.
    void recover();

    LockManager& lockManager() { return lock_mgr_; }

    // Get the current thread's active transaction, or nullptr.
    static Transaction* current();

    // Set the current thread's transaction.
    static void setCurrent(Transaction* txn);

    // Auto-commit helper: if no explicit transaction is active, wraps a single
    // statement in an implicit transaction.
    struct AutoTxn {
        TransactionManager& mgr;
        Transaction* txn;
        bool owns; // true if we created this transaction

        AutoTxn(TransactionManager& m);
        void finishOk();
        ~AutoTxn(); // rolls back on exception if owns
    };

private:
    Database& db_;
    LockManager lock_mgr_;
    RedoLogManager redo_mgr_;

    std::mutex txn_mtx_;
    std::atomic<uint64_t> next_txn_id_{1};
    std::unordered_map<uint64_t, std::unique_ptr<Transaction>> active_txns_;

    static thread_local Transaction* current_txn_;

    // Undo a single undo record.
    void undoRecord(const UndoRecord& rec);
};

} // namespace simpledb
