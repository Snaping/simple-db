#pragma once
// RedoLogManager: write-ahead log for crash recovery. Each transaction gets its
// own redo log file. On commit, the log is flushed and fsynced. Recovery scans
// all log files: committed transactions are replayed forward, uncommitted ones
// are undone in reverse.

#include <cstdint>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "common/value.hpp"

namespace simpledb {

class RedoLogManager {
public:
    explicit RedoLogManager(std::string redoDir);

    // Write a BEGIN record for a transaction.
    void logBegin(uint64_t txnId);

    // Log an INSERT operation.
    void logInsert(uint64_t txnId, const std::string& table, const RID& rid,
                   const Row& row);

    // Log a DELETE operation (includes the deleted row data for undo).
    void logDelete(uint64_t txnId, const std::string& table, const RID& rid,
                   const Row& row);

    // Log an UPDATE operation (includes both old and new data).
    void logUpdate(uint64_t txnId, const std::string& table, const RID& oldRid,
                   const Row& oldRow, const RID& newRid, const Row& newRow);

    // Flush and fsync the log, then write a COMMIT record. Returns true on
    // success.
    bool flushAndCommit(uint64_t txnId);

    // Write an ABORT record and close the log file.
    void logAbort(uint64_t txnId);

    // Crash recovery. Returns the set of transaction IDs that were successfully
    // committed (their changes should be in the data files). Uncommitted
    // transactions are undone.
    struct RecoveryResult {
        std::unordered_set<uint64_t> committed;
        std::unordered_set<uint64_t> aborted;
    };
    RecoveryResult recover();

private:
    std::string redoDir_;

    // Active log file streams, keyed by transaction ID.
    std::unordered_map<uint64_t, std::ofstream> streams_;

    std::string logPath(uint64_t txnId) const;

    // Get or create the log stream for a transaction.
    std::ofstream& getStream(uint64_t txnId);

    // Binary record format helpers.
    static void writeByte(std::ofstream& out, uint8_t b);
    static void writeU64(std::ofstream& out, uint64_t v);
    static void writeU32(std::ofstream& out, uint32_t v);
    static void writeU16(std::ofstream& out, uint16_t v);
    static void writeString(std::ofstream& out, const std::string& s);
    static void writeRow(std::ofstream& out, const Row& row);
    static void writeRID(std::ofstream& out, const RID& rid);

    static uint8_t readByte(const uint8_t* buf, size_t len, size_t& off);
    static uint64_t readU64(const uint8_t* buf, size_t len, size_t& off);
    static uint32_t readU32(const uint8_t* buf, size_t len, size_t& off);
    static uint16_t readU16(const uint8_t* buf, size_t len, size_t& off);
    static std::string readString(const uint8_t* buf, size_t len, size_t& off);
    static Row readRow(const uint8_t* buf, size_t len, size_t& off);
    static RID readRID(const uint8_t* buf, size_t len, size_t& off);

    // Record type tags.
    enum RecordType : uint8_t {
        REC_BEGIN = 1,
        REC_INSERT = 2,
        REC_DELETE = 3,
        REC_UPDATE = 4,
        REC_COMMIT = 5,
        REC_ABORT = 6
    };

    // A parsed log record for recovery.
    struct LogRecord {
        RecordType type;
        uint64_t txnId;
        std::string table;
        RID rid;         // for INSERT/DELETE/UPDATE (old RID)
        Row row;         // for INSERT (new row) / DELETE (deleted row)
        RID newRid;      // for UPDATE
        Row newRow;      // for UPDATE
        Row oldRow;      // for UPDATE
    };

    // Parse all records from a log file.
    std::vector<LogRecord> parseLog(const std::string& path) const;

    // Platform-specific fsync.
    static void fsyncFile(std::ofstream& stream);
};

} // namespace simpledb
