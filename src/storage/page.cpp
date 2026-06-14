#include "storage/page.hpp"

#include <algorithm>
#include <cstring>

namespace simpledb {

uint16_t Page::readU16(size_t off) const {
    uint16_t v;
    std::memcpy(&v, data.data() + off, sizeof(v));
    return v;
}

void Page::writeU16(size_t off, uint16_t v) {
    std::memcpy(data.data() + off, &v, sizeof(v));
}

uint16_t Page::numSlots() const { return readU16(0); }
uint16_t Page::freePtr() const { return readU16(2); }
void Page::setNumSlots(uint16_t n) { writeU16(0, n); }
void Page::setFreePtr(uint16_t p) { writeU16(2, p); }

void Page::slotEntry(uint16_t i, uint16_t& offset, uint16_t& length) const {
    size_t base = HEADER_SIZE + static_cast<size_t>(i) * SLOT_SIZE;
    offset = readU16(base);
    length = readU16(base + 2);
}

void Page::setSlotEntry(uint16_t i, uint16_t offset, uint16_t length) {
    size_t base = HEADER_SIZE + static_cast<size_t>(i) * SLOT_SIZE;
    writeU16(base, offset);
    writeU16(base + 2, length);
}

void Page::init() {
    std::fill(data.begin(), data.end(), static_cast<uint8_t>(0));
    setNumSlots(0);
    setFreePtr(static_cast<uint16_t>(PAGE_SIZE));
}

size_t Page::freeSpace() const {
    size_t dirEnd = HEADER_SIZE + static_cast<size_t>(numSlots()) * SLOT_SIZE;
    size_t fp = freePtr();
    return (fp > dirEnd) ? (fp - dirEnd) : 0;
}

int Page::insertRecord(const std::vector<uint8_t>& rec) {
    size_t recLen = rec.size();
    if (recLen + SLOT_SIZE > freeSpace()) return -1; // need room for record + new slot

    uint16_t newFree = static_cast<uint16_t>(freePtr() - recLen);
    std::memcpy(data.data() + newFree, rec.data(), recLen);

    uint16_t slot = numSlots();
    setSlotEntry(slot, newFree, static_cast<uint16_t>(recLen));
    setNumSlots(slot + 1);
    setFreePtr(newFree);
    return slot;
}

bool Page::getRecord(uint16_t slot, std::vector<uint8_t>& out) const {
    if (slot >= numSlots()) return false;
    uint16_t offset, length;
    slotEntry(slot, offset, length);
    if (length == 0) return false; // deleted
    out.assign(data.begin() + offset, data.begin() + offset + length);
    return true;
}

bool Page::updateRecord(uint16_t slot, const std::vector<uint8_t>& rec) {
    if (slot >= numSlots()) return false;
    uint16_t offset, length;
    slotEntry(slot, offset, length);
    if (length == 0) return false;              // deleted
    if (rec.size() > length) return false;      // does not fit in place
    std::memcpy(data.data() + offset, rec.data(), rec.size());
    setSlotEntry(slot, offset, static_cast<uint16_t>(rec.size()));
    return true;
}

void Page::eraseRecord(uint16_t slot) {
    if (slot >= numSlots()) return;
    uint16_t offset, length;
    slotEntry(slot, offset, length);
    setSlotEntry(slot, offset, 0);
}

} // namespace simpledb
