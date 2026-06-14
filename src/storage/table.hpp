#pragma once
// A table's catalog entry: its name, column schema, and on-disk data file.
// (The previous in-memory Page list lived here; real page storage is now
// handled by HeapFile/DiskManager, so this is just metadata.)

#include <string>

#include "common/schema.hpp"

namespace simpledb {

struct TableSchema {
    std::string name;
    Schema schema;
    std::string file_path; // path to the table's heap data file
};

} // namespace simpledb
