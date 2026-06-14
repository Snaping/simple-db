#include "storage/pager.hpp"

#include "common/value.hpp" // DBError

namespace simpledb {

DiskManager::DiskManager(const std::string& path) : path_(path) {
    file_.open(path_, std::ios::in | std::ios::out | std::ios::binary);
    if (!file_.is_open()) {
        // File does not exist yet: create it, then reopen for read+write.
        std::ofstream create(path_, std::ios::out | std::ios::binary);
        create.close();
        file_.open(path_, std::ios::in | std::ios::out | std::ios::binary);
        if (!file_.is_open())
            throw DBError("DiskManager: cannot open file " + path_);
    }
}

uint32_t DiskManager::numPages() {
    file_.clear();
    file_.seekg(0, std::ios::end);
    std::streampos end = file_.tellg();
    if (end <= 0) return 0;
    return static_cast<uint32_t>(static_cast<size_t>(end) / PAGE_SIZE);
}

void DiskManager::readPage(uint32_t page_id, Page& page) {
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(page_id) * PAGE_SIZE, std::ios::beg);
    page.data.assign(PAGE_SIZE, 0);
    file_.read(reinterpret_cast<char*>(page.data.data()), PAGE_SIZE);
    if (file_.gcount() != static_cast<std::streamsize>(PAGE_SIZE))
        throw DBError("DiskManager::readPage: short read (invalid page id?)");
    page.page_id = page_id;
}

void DiskManager::writePage(uint32_t page_id, const Page& page) {
    file_.clear();
    file_.seekp(static_cast<std::streamoff>(page_id) * PAGE_SIZE, std::ios::beg);
    file_.write(reinterpret_cast<const char*>(page.data.data()),
                static_cast<std::streamsize>(PAGE_SIZE));
    file_.flush();
    if (!file_) throw DBError("DiskManager::writePage: write failed for " + path_);
}

uint32_t DiskManager::allocatePage() {
    uint32_t id = numPages();
    Page p;
    p.init();
    p.page_id = id;
    writePage(id, p);
    return id;
}

void DiskManager::sync() { file_.flush(); }

} // namespace simpledb
