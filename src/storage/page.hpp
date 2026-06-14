#pragma once
// Slotted page: the on-disk unit of storage (4 KB). Records are packed from the
// end of the page downward; a slot directory grows from the front. A slot's
// length of 0 marks a deleted (tombstoned) record, keeping slot indices — and
// therefore RIDs — stable.
//
//   +-----------------------------------------------------------+
//   | num_slots | free_ptr | slot0 | slot1 | ... ->   free   <- | recN..rec0 |
//   +-----------------------------------------------------------+
//   slot = { uint16 offset, uint16 length }

#include <cstddef>
#include <cstdint>
#include <vector>

namespace simpledb {

constexpr size_t PAGE_SIZE = 4096; // standard 4 KB page

class Page {
public:
    uint32_t page_id = 0;
    uint32_t table_id = 0;
    std::vector<uint8_t> data;

    Page() : data(PAGE_SIZE, 0) {}

    // Reset to an empty slotted page (no slots, all space free).
    void init();

    uint16_t numSlots() const;

    // Largest record that can still be inserted (excludes the new slot entry).
    size_t freeSpace() const;

    // Insert a record; returns its slot index, or -1 if it does not fit.
    int insertRecord(const std::vector<uint8_t>& rec);

    // Read the record in `slot` into `out`; false if out of range or deleted.
    bool getRecord(uint16_t slot, std::vector<uint8_t>& out) const;

    // Overwrite the record in `slot` if the new bytes fit in place; otherwise
    // returns false (caller should erase + insert elsewhere).
    bool updateRecord(uint16_t slot, const std::vector<uint8_t>& rec);

    // Tombstone the record in `slot` (space is not reclaimed in Phase 0).
    void eraseRecord(uint16_t slot);

private:
    static constexpr size_t HEADER_SIZE = 4; // num_slots(2) + free_ptr(2)
    static constexpr size_t SLOT_SIZE = 4;   // offset(2) + length(2)

    uint16_t readU16(size_t off) const;
    void writeU16(size_t off, uint16_t v);

    uint16_t freePtr() const;
    void setNumSlots(uint16_t n);
    void setFreePtr(uint16_t p);
    void slotEntry(uint16_t i, uint16_t& offset, uint16_t& length) const;
    void setSlotEntry(uint16_t i, uint16_t offset, uint16_t length);
};

} // namespace simpledb
