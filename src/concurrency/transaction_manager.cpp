#include "concurrency/transaction_manager.hpp"

#include <algorithm>
#include <iostream>

#include "storage/database.hpp"
#include "storage/heap_file.hpp"
#include "index/index_manager.hpp"

namespace simpledb {

thread_local Transaction* TransactionManager::current_txn_ = nullptr;

TransactionManager::TransactionManager(Database& db, const std::string& redoDir)
    : db_(db), redo_mgr_(redoDir) {}

Transaction* TransactionManager::begin() {
    uint64_t id = next_txn_id_.fetch_add(1);
    auto txn = std::make_unique<Transaction>(id);
    Transaction* raw = txn.get();

    redo_mgr_.logBegin(id);

    {
        std::lock_guard<std::mutex> lock(txn_mtx_);
        active_txns_[id] = std::move(txn);
    }

    current_txn_ = raw;
    return raw;
}

void TransactionManager::commit(Transaction* txn) {
    if (txn->state() != TxnState::Active &&
        txn->state() != TxnState::PartiallyCommitted) {
        throw DBError("cannot commit transaction in state " +
                      std::to_string(static_cast<int>(txn->state())));
    }

    txn->setState(TxnState::PartiallyCommitted);

    // Flush and fsync the WAL.
    if (!redo_mgr_.flushAndCommit(txn->id())) {
        txn->setState(TxnState::Failed);
        throw DBError("WAL flush failed for transaction " +
                      std::to_string(txn->id()));
    }

    txn->setState(TxnState::Committed);

    // Release all locks (strict 2PL: hold X locks until commit).
    lock_mgr_.releaseAll(txn->id());

    {
        std::lock_guard<std::mutex> lock(txn_mtx_);
        active_txns_.erase(txn->id());
    }

    if (current_txn_ == txn) current_txn_ = nullptr;
}

void TransactionManager::rollback(Transaction* txn) {
    if (txn->state() == TxnState::Committed ||
        txn->state() == TxnState::Aborted) {
        return; // nothing to do
    }

    txn->setState(TxnState::Failed);

    // Undo mutations in reverse order.
    const auto& undo = txn->undoLog();
    for (auto it = undo.rbegin(); it != undo.rend(); ++it) {
        try {
            undoRecord(*it);
        } catch (const std::exception& e) {
            std::cerr << "[txn] undo failed: " << e.what() << "\n";
        }
    }

    // Write ABORT to WAL.
    redo_mgr_.logAbort(txn->id());

    txn->setState(TxnState::Aborted);

    // Release all locks.
    lock_mgr_.releaseAll(txn->id());

    {
        std::lock_guard<std::mutex> lock(txn_mtx_);
        active_txns_.erase(txn->id());
    }

    if (current_txn_ == txn) current_txn_ = nullptr;
}

void TransactionManager::recover() {
    auto result = redo_mgr_.recover();

    // For committed transactions, their changes should already be in the data
    // files (they were flushed before COMMIT). For aborted transactions, we
    // would need to undo, but since we're recovering from a crash, the aborted
    // transactions' changes may or may not be in the data files.
    //
    // In our current design, the WAL is used for crash recovery. Since we
    // write-through on every page operation, committed data is already on disk.
    // The WAL helps us verify which transactions completed.
    //
    // For a full ARIES-style recovery, we would replay committed and undo
    // uncommitted. Since our storage is write-through, we mainly need to
    // ensure consistency.
    if (!result.committed.empty() || !result.aborted.empty()) {
        std::cout << "[recovery] " << result.committed.size()
                  << " committed, " << result.aborted.size()
                  << " aborted transactions found in WAL\n";
    }
}

Transaction* TransactionManager::current() {
    return current_txn_;
}

void TransactionManager::setCurrent(Transaction* txn) {
    current_txn_ = txn;
}

void TransactionManager::undoRecord(const UndoRecord& rec) {
    HeapFile& heap = db_.heap(rec.table);

    switch (rec.type) {
        case UndoRecord::Insert:
            // Undo an insert: erase the row that was inserted.
            heap.erase(rec.rid);
            db_.indexes().onDelete(rec.table, rec.oldRow, rec.rid);
            break;

        case UndoRecord::Delete:
            // Undo a delete: re-insert the deleted row.
            // Note: the RID may differ after re-insertion.
            heap.insert(rec.oldRow);
            break;

        case UndoRecord::Update:
            // Undo an update: restore the old row at the old RID.
            // If the update relocated the row (newRid != rid), we need to
            // erase the new row and re-insert the old one.
            if (rec.newRid != rec.rid) {
                heap.erase(rec.newRid);
                heap.insert(rec.oldRow);
            } else {
                heap.update(rec.rid, rec.oldRow);
            }
            break;
    }
}

// ---------- AutoTxn ----------

TransactionManager::AutoTxn::AutoTxn(TransactionManager& m) : mgr(m) {
    if (TransactionManager::current()) {
        // An explicit transaction is already active.
        txn = TransactionManager::current();
        owns = false;
    } else {
        // Auto-commit mode: create an implicit transaction.
        txn = mgr.begin();
        owns = true;
    }
}

void TransactionManager::AutoTxn::finishOk() {
    if (owns) {
        mgr.commit(txn);
    }
}

TransactionManager::AutoTxn::~AutoTxn() {
    if (owns && txn->state() == TxnState::Active) {
        // Exception during auto-commit: rollback.
        try {
            mgr.rollback(txn);
        } catch (...) {
            // Swallow — we're in a destructor.
        }
    }
}

} // namespace simpledb
