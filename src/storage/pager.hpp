#pragma once
// DiskManager: reads and writes fixed-size pages to a single file. One
// DiskManager backs one table's heap file. Write-through (flush on every
// write) keeps Phase 0 simple and correct; a buffer pool can come later.

#include <cstdint>
#include <fstream>
#include <string>

#include "storage/page.hpp"

namespace simpledb {

class DiskManager {
public:
    explicit DiskManager(const std::string& path);

    uint32_t numPages();

    void readPage(uint32_t page_id, Page& page);
    void writePage(uint32_t page_id, const Page& page);

    // Append a freshly-initialized empty page; returns its page id.
    uint32_t allocatePage();

    void sync();

    const std::string& path() const { return path_; }

private:
    std::string path_;
    std::fstream file_;
};

} // namespace simpledb
