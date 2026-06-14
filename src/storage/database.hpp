#pragma once
// Database: the storage facade the executor talks to. Owns the catalog and a
// cache of open HeapFiles (one per table, opened on first use).

#include <map>
#include <memory>
#include <string>

#include "storage/catalog.hpp"
#include "storage/heap_file.hpp"
#include "index/index_manager.hpp"

namespace simpledb {

class Database {
public:
    explicit Database(std::string dataDir = "data");

    Catalog& catalog() { return catalog_; }
    IndexManager& indexes() { return indexes_; }

    // Returns the heap file for a table, opening it if needed. Throws if the
    // table does not exist in the catalog.
    HeapFile& heap(const std::string& table);

    void createTable(const std::string& name, const Schema& schema);
    void dropTable(const std::string& name);

private:
    std::string dataDir_;
    Catalog catalog_;
    IndexManager indexes_;
    std::map<std::string, std::unique_ptr<HeapFile>> heaps_;
};

} // namespace simpledb
