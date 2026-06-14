#include "storage/database.hpp"

#include <filesystem>

#include "concurrency/transaction_manager.hpp"

namespace simpledb {

Database::Database(std::string dataDir)
    : dataDir_(std::move(dataDir)),
      // Ensure the data directory exists before the catalog tries to read/write
      // it (the comma operator runs create_directories first, then yields dir).
      catalog_((std::filesystem::create_directories(dataDir_), dataDir_)),
      indexes_(this, dataDir_) {
    // Create and run the transaction manager (includes crash recovery).
    txn_mgr_ = std::make_unique<TransactionManager>(*this, dataDir_ + "/redo");
    txn_mgr_->recover();
}

Database::~Database() = default;

HeapFile& Database::heap(const std::string& table) {
    auto it = heaps_.find(table);
    if (it != heaps_.end()) return *it->second;

    const TableSchema& ts = catalog_.getTable(table); // throws if absent
    auto hf = std::make_unique<HeapFile>(ts.file_path, ts.schema);
    HeapFile& ref = *hf;
    heaps_.emplace(table, std::move(hf));
    return ref;
}

void Database::createTable(const std::string& name, const Schema& schema) {
    catalog_.createTable(name, schema);
    heap(name); // materialize the data file immediately
}

void Database::dropTable(const std::string& name) {
    heaps_.erase(name);       // close the open file handle first
    catalog_.dropTable(name); // then remove metadata + data file
    indexes_.dropIndexesForTable(name);
}

} // namespace simpledb
