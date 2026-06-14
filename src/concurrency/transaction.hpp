#pragma once
// Transaction: per-connection transaction state. Tracks the transaction ID,
// its state in the 2PL lifecycle, and an undo log for rollback.

#include <cstdint>
#include <string>
#include <vector>

#include "common/value.hpp"

namespace simpledb {

enum class TxnState {
    Active,             // acquiring locks, performing operations
    PartiallyCommitted, // all operations done, waiting for WAL flush
    Committed,          // WAL flushed, locks can be released
    Failed,             // an error occurred, must rollback
    Aborted             // rollback complete
};

struct UndoRecord {
    enum Type { Insert, Delete, Update };
    Type type;
    std::string table;
    RID rid;          // original RID (for Insert/Delete/Update)
    Row oldRow;       // for Delete and Update undo
    RID newRid;       // for Update: the (possibly relocated) new RID
    Row newRow;       // for Update undo: restore to oldRow at original RID
};

class Transaction {
public:
    explicit Transaction(uint64_t id) : id_(id), state_(TxnState::Active) {}

    uint64_t id() const { return id_; }
    TxnState state() const { return state_; }
    void setState(TxnState s) { state_ = s; }

    void addUndo(UndoRecord rec) {
        undo_log_.push_back(std::move(rec));
    }
    const std::vector<UndoRecord>& undoLog() const { return undo_log_; }

    void setDirty() { dirty_ = true; }
    bool isDirty() const { return dirty_; }

private:
    uint64_t id_;
    TxnState state_;
    bool dirty_ = false;
    std::vector<UndoRecord> undo_log_;
};

} // namespace simpledb
