#include "storage/catalog.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

#include "common/value.hpp" // DBError

namespace simpledb {

Catalog::Catalog(std::string dataDir)
    : dataDir_(std::move(dataDir)), catalogPath_(dataDir_ + "/catalog.meta") {
    load();
}

std::string Catalog::dataFilePath(const std::string& table) const {
    return dataDir_ + "/" + table + ".tbl";
}

bool Catalog::hasTable(const std::string& name) const {
    return tables_.find(name) != tables_.end();
}

const TableSchema& Catalog::getTable(const std::string& name) const {
    auto it = tables_.find(name);
    if (it == tables_.end()) throw DBError("no such table: " + name);
    return it->second;
}

void Catalog::createTable(const std::string& name, const Schema& schema) {
    if (hasTable(name)) throw DBError("table already exists: " + name);
    TableSchema ts;
    ts.name = name;
    ts.schema = schema;
    ts.file_path = dataFilePath(name);
    tables_.emplace(name, std::move(ts));
    save();
}

void Catalog::dropTable(const std::string& name) {
    auto it = tables_.find(name);
    if (it == tables_.end()) throw DBError("no such table: " + name);
    std::string path = it->second.file_path;
    tables_.erase(it);
    std::error_code ec;
    std::filesystem::remove(path, ec); // best effort
    save();
}

std::vector<std::string> Catalog::listTables() const {
    std::vector<std::string> out;
    out.reserve(tables_.size());
    for (const auto& kv : tables_) out.push_back(kv.first);
    return out;
}

void Catalog::load() {
    tables_.clear();
    std::ifstream in(catalogPath_);
    if (!in) return; // no catalog yet

    std::string line;
    TableSchema* cur = nullptr;
    while (std::getline(in, line)) {
        std::istringstream ss(line);
        std::string kw;
        ss >> kw;
        if (kw == "TABLE") {
            std::string name;
            size_t ncols = 0;
            ss >> name >> ncols;
            TableSchema ts;
            ts.name = name;
            ts.file_path = dataFilePath(name);
            auto res = tables_.emplace(name, std::move(ts));
            cur = &res.first->second;
        } else if (kw == "COL") {
            if (!cur) continue;
            std::string cname, ctype;
            uint32_t csize = 0;
            ss >> cname >> ctype >> csize;
            Column col;
            col.name = cname;
            col.type = parseColumnType(ctype);
            col.size = csize;
            cur->schema.columns.push_back(col);
        }
        // Unknown keywords are ignored for forward compatibility.
    }
}

void Catalog::save() const {
    std::ofstream out(catalogPath_, std::ios::trunc);
    if (!out) throw DBError("Catalog: cannot write " + catalogPath_);
    for (const auto& kv : tables_) {
        const TableSchema& ts = kv.second;
        out << "TABLE " << ts.name << " " << ts.schema.columns.size() << "\n";
        for (const auto& c : ts.schema.columns)
            out << "COL " << c.name << " " << columnTypeName(c.type) << " " << c.size << "\n";
    }
}

} // namespace simpledb
