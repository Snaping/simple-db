#pragma once
// HeapFile: an unordered collection of rows for one table, stored across
// slotted pages in a single data file. Rows are addressed by RID. Row bytes
// are produced by serializing each Value according to the table's Schema.

#include <functional>
#include <vector>

#include "common/schema.hpp"
#include "common/value.hpp"
#include "storage/pager.hpp"

namespace simpledb {

class HeapFile {
public:
    HeapFile(const std::string& path, Schema schema);

    const Schema& schema() const { return schema_; }

    // Insert a row; returns its RID. Throws if the row is wider than a page.
    RID insert(const Row& row);

    // Read the row at `rid` into `out`; false if the slot is empty/deleted.
    bool read(const RID& rid, Row& out);

    // Update the row at `rid`. Returns the (possibly new) RID — an in-place
    // update keeps the RID; a grown row is moved and gets a new RID.
    RID update(const RID& rid, const Row& row);

    // Delete the row at `rid`.
    void erase(const RID& rid);

    // Visit every live row in the file.
    void forEach(const std::function<void(const RID&, const Row&)>& cb);

    // Serialize / deserialize a row using this table's schema.
    std::vector<uint8_t> serializeRow(const Row& row) const;
    Row deserializeRow(const std::vector<uint8_t>& bytes) const;

private:
    DiskManager disk_;
    Schema schema_;
};

} // namespace simpledb
