#pragma once
// Catalog: persistent table metadata. Stored as a small text file
// (<dataDir>/catalog.meta) so the set of tables and their schemas survive
// restarts. Data-file paths are derived from the data directory + table name.

#include <map>
#include <string>
#include <vector>

#include "storage/table.hpp"

namespace simpledb {

class Catalog {
public:
    explicit Catalog(std::string dataDir);

    bool hasTable(const std::string& name) const;
    const TableSchema& getTable(const std::string& name) const; // throws if absent

    void createTable(const std::string& name, const Schema& schema); // throws if exists
    void dropTable(const std::string& name);                         // removes data file too

    std::vector<std::string> listTables() const;

private:
    std::string dataDir_;
    std::string catalogPath_;
    std::map<std::string, TableSchema> tables_;

    std::string dataFilePath(const std::string& table) const;
    void load();
    void save() const;
};

} // namespace simpledb
