// The parts of game.hpp that have no Windows code in them, so the tests can build them too.
#include "game.hpp"

#include <cstdio>

namespace addon {
namespace {

// The game's map store: its name lookup is a chained hash of 16-byte {name, slot, next} entries.
constexpr uintptr_t NAME_ENTRIES = 0x80;
constexpr uintptr_t NAME_BUCKETS = 0x90;
constexpr uintptr_t NAME_BUCKET_COUNT = 0x98;
constexpr uint32_t NO_ENTRY = UINT32_MAX;
constexpr uint32_t SLOT_MASK = 0x3F'FFFF;

} // namespace

std::optional<uint32_t> slot_of(uintptr_t store, uint64_t name) noexcept
{
    // Fields of the game's own store, laid out as its lookup in sub_141717990 reads them.
    const uint64_t count = read<uint32_t>(store + NAME_BUCKET_COUNT);
    if (count == 0)
        return std::nullopt;
    uint32_t index = read<uint32_t>(read<uintptr_t>(store + NAME_BUCKETS) + 4 * (name % count));
    while (index != NO_ENTRY) {
        const uintptr_t entry = read<uintptr_t>(store + NAME_ENTRIES) + 16 * uintptr_t{index};
        if (read<uint64_t>(entry) == name)
            return read<uint32_t>(entry + 8) & SLOT_MASK;
        index = read<uint32_t>(entry + 12);
    }
    return std::nullopt;
}

std::string hex16(uint64_t value)
{
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

} // namespace addon
