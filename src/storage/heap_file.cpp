#include "storage/heap_file.hpp"

namespace simpledb {

HeapFile::HeapFile(const std::string& path, Schema schema)
    : disk_(path), schema_(std::move(schema)) {}

std::vector<uint8_t> HeapFile::serializeRow(const Row& row) const {
    if (row.size() != schema_.size())
        throw DBError("HeapFile: row has " + std::to_string(row.size()) +
                      " values but table has " + std::to_string(schema_.size()) +
                      " columns");
    std::vector<uint8_t> buf;
    for (const auto& v : row) v.serialize(buf);
    return buf;
}

Row HeapFile::deserializeRow(const std::vector<uint8_t>& bytes) const {
    Row row;
    row.reserve(schema_.size());
    size_t off = 0;
    for (size_t i = 0; i < schema_.size(); ++i)
        row.push_back(Value::deserialize(bytes.data(), bytes.size(), off));
    return row;
}

RID HeapFile::insert(const Row& row) {
    std::vector<uint8_t> rec = serializeRow(row);

    Page page;
    uint32_t n = disk_.numPages();
    if (n > 0) {
        // Try the last page first (cheap; deleted space is not reclaimed in P0).
        disk_.readPage(n - 1, page);
        int slot = page.insertRecord(rec);
        if (slot >= 0) {
            disk_.writePage(n - 1, page);
            return RID{n - 1, static_cast<uint16_t>(slot)};
        }
    }

    uint32_t pid = disk_.allocatePage();
    disk_.readPage(pid, page);
    int slot = page.insertRecord(rec);
    if (slot < 0)
        throw DBError("HeapFile::insert: row too large to fit in a single page");
    disk_.writePage(pid, page);
    return RID{pid, static_cast<uint16_t>(slot)};
}

bool HeapFile::read(const RID& rid, Row& out) {
    if (rid.page_id >= disk_.numPages()) return false;
    Page page;
    disk_.readPage(rid.page_id, page);
    std::vector<uint8_t> rec;
    if (!page.getRecord(rid.slot, rec)) return false;
    out = deserializeRow(rec);
    return true;
}

RID HeapFile::update(const RID& rid, const Row& row) {
    std::vector<uint8_t> rec = serializeRow(row);
    Page page;
    disk_.readPage(rid.page_id, page);
    if (page.updateRecord(rid.slot, rec)) {
        disk_.writePage(rid.page_id, page);
        return rid;
    }
    // Grew too large for its slot: tombstone here and re-insert elsewhere.
    page.eraseRecord(rid.slot);
    disk_.writePage(rid.page_id, page);
    return insert(row);
}

void HeapFile::erase(const RID& rid) {
    if (rid.page_id >= disk_.numPages()) return;
    Page page;
    disk_.readPage(rid.page_id, page);
    page.eraseRecord(rid.slot);
    disk_.writePage(rid.page_id, page);
}

void HeapFile::forEach(const std::function<void(const RID&, const Row&)>& cb) {
    uint32_t n = disk_.numPages();
    for (uint32_t pid = 0; pid < n; ++pid) {
        Page page;
        disk_.readPage(pid, page);
        uint16_t slots = page.numSlots();
        for (uint16_t s = 0; s < slots; ++s) {
            std::vector<uint8_t> rec;
            if (page.getRecord(s, rec)) {
                Row row = deserializeRow(rec);
                cb(RID{pid, s}, row);
            }
        }
    }
}

} // namespace simpledb
