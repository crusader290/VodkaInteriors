#include "doorway.hpp"

#include <bit>
#include <cmath>
#include <cstring>

namespace addon {
namespace {

constexpr uint64_t CREATE_MODEL_SWAP = 0xDF49'0A53'EF4D'DE7Cull;
constexpr uint64_t REMOVE_MODEL_SWAP = 0x5EB3'47E8'7DB1'E3D9ull;
constexpr uint64_t PLAYER_PED_ID = 0x6471'F11F'F69D'8A77ull;
constexpr uint64_t GET_ENTITY_COORDS = 0x6C66'0BB2'5792'A0F9ull;

// `(name, index out, flag)`: the loaded definition of a model, or null.
constexpr uintptr_t FIND_MODEL = 0xB'F810;

// The store of map collision files, laid out as the map store. Its files are pointers, null when not loaded.
constexpr uintptr_t COLLISION_STORE = 0xAAD'3DA0;
constexpr uintptr_t STORE_FILES = 0x38;

// A loaded map file: its entry's first pointer leads to a header with the file's address here.
constexpr uintptr_t MAP_FILE_SIZE = 0x30;
constexpr uintptr_t HEADER_FILE = 0x38;

// Metres from the building. The pack stays loaded to 120 m round it, so the swap is always gone before its model is.
constexpr float SHOW_WITHIN = 95.0f;
constexpr float HIDE_BEYOND = 105.0f;
// Metres round the building's origin in which the swap looks for it.
constexpr float SWAP_RADIUS = 3.0f;
// A loaded collision file is a bound: a composite of others, or a geometry. The game does not keep a file in one
// piece, so everything in it is found by the pointers it holds, never by where it was in the file.
constexpr uintptr_t BOUND_KIND = 0x10;
constexpr uint8_t COMPOSITE = 6;
constexpr uint8_t GEOMETRY = 5;
constexpr uintptr_t CHILDREN = 0x70;
constexpr uintptr_t CHILD_COUNT = 0x98;
constexpr uintptr_t CORNER_COUNT = 0xD0;
constexpr uintptr_t CORNERS = 0xB0;
// A parsed file: its blocks, 16 bytes each, with a block's size and its address in memory.
constexpr uintptr_t BLOCKS = 0x38;
constexpr uintptr_t BLOCK_COUNT = 0x4C;
constexpr uintptr_t BLOCK_ENTRY = 16;

// Bytes of a corner in a collision file.
constexpr uintptr_t CORNER_SIZE = 6;
// Metres an occluder goes down: far below any floor, out of every line of sight.
constexpr float SINK = 60.0f;

uint64_t bits(float v)
{
    return std::bit_cast<uint32_t>(v);
}

std::optional<float> player_distance(const Host& host, const std::array<float, 3>& place)
{
    // The first takes nothing and returns the player's 16-byte handle; the other takes it and a flag.
    const auto ped = host.call<2>(PLAYER_PED_ID, {});
    if (!ped)
        return std::nullopt;
    const auto at = host.call<2>(GET_ENTITY_COORDS, {(*ped)[0], (*ped)[1], 1});
    if (!at)
        return std::nullopt;
    const uint64_t xy = (*at)[0], z = (*at)[1];
    const float p[3] = {std::bit_cast<float>(static_cast<uint32_t>(xy)),
                        std::bit_cast<float>(static_cast<uint32_t>(xy >> 32)),
                        std::bit_cast<float>(static_cast<uint32_t>(z))};
    float sum = 0.0f;
    for (int i = 0; i < 3; ++i)
        sum += (p[i] - place[i]) * (p[i] - place[i]);
    return std::sqrt(sum);
}

// Creates or removes the swap; both take the same values: a 16-byte position, a radius, two model names and a flag.
void swap_model(const Host& host, uint64_t native, const Building& building)
{
    const auto& at = building.position;
    host.call_void(native, {bits(at[0]) | bits(at[1]) << 32, bits(at[2]), bits(SWAP_RADIUS), building.model.value,
                            building.cutout.value, 1});
}

bool model_is_loaded(uintptr_t base, uint64_t model)
{
    uint32_t index = 0;
    // The signature of the title function at this address in 1.0.2.1.
    const auto find = reinterpret_cast<uintptr_t (*)(uint64_t, uint32_t*, uint8_t)>(base + FIND_MODEL);
    return find(model, &index, 0) != 0;
}

// The corner list of a part of a loaded collision file, and how many it has.
bool corners_of(uintptr_t file, const std::vector<uint16_t>& part, uintptr_t& corners, uint32_t& count)
{
    // A loaded bound's kind says which fields follow; a composite's children are pointers to bounds, or null.
    uintptr_t bound = file;
    for (uint16_t child : part) {
        if (read<uint8_t>(bound + BOUND_KIND) != COMPOSITE || child >= read<uint16_t>(bound + CHILD_COUNT))
            return false;
        bound = read<uintptr_t>(read<uintptr_t>(bound + CHILDREN) + 8 * uintptr_t{child});
        if (bound == 0)
            return false;
    }
    if (read<uint8_t>(bound + BOUND_KIND) != GEOMETRY)
        return false;
    corners = read<uintptr_t>(bound + CORNERS);
    if (corners == 0)
        return false;
    count = read<uint32_t>(bound + CORNER_COUNT);
    return true;
}

// Moves a panel's pieces aside if its file is loaded and still as stored. Whether it did.
bool open_panel(uintptr_t base, const Panel& panel)
{
    // The store exists once the player is in the world, and a slot holds null or a loaded file. Every corner is
    // compared with its stored place before any is written, so another file's memory is never changed.
    const uintptr_t store = base + COLLISION_STORE;
    const auto slot = slot_of(store, panel.file.value);
    if (!slot)
        return false;
    const uintptr_t file = read<uintptr_t>(read<uintptr_t>(store + STORE_FILES) + 8 * uintptr_t{*slot});
    if (file == 0)
        return false;
    uintptr_t corners = 0;
    uint32_t count = 0;
    if (!corners_of(file, panel.part, corners, count))
        return false;
    auto corner = [&](uint16_t index) { return corners + CORNER_SIZE * uintptr_t{index}; };
    if (panel.corners.empty())
        return false;
    for (const auto& [index, x, y, z] : panel.corners) {
        if (uint32_t{index} >= count)
            return false;
    }
    for (const auto& [index, x, y, z] : panel.corners) {
        const auto now = read<std::array<int16_t, 3>>(corner(index));
        if (now != std::array<int16_t, 3>{x, y, z})
            return false;
    }
    for (const auto& [index, x, y, z] : panel.corners) {
        // Wrapping, as the original's wrapping_add.
        const std::array<int16_t, 3> moved = {
            static_cast<int16_t>(static_cast<uint16_t>(x) + static_cast<uint16_t>(panel.shift[0])),
            static_cast<int16_t>(static_cast<uint16_t>(y) + static_cast<uint16_t>(panel.shift[1])),
            static_cast<int16_t>(static_cast<uint16_t>(z) + static_cast<uint16_t>(panel.shift[2])),
        };
        std::memcpy(reinterpret_cast<void*>(corner(index)), moved.data(), sizeof(moved));
    }
    return true;
}

// Sinks the occluder if its map file is loaded and still as stored. Whether it did.
bool sink_occluder(uintptr_t base, const Occluder& occluder)
{
    // As in `open_panel`: a slot of the map store starts with null or a pointer to its loaded file's header.
    const uintptr_t store = base + MAP_STORE;
    const auto slot = slot_of(store, occluder.file.value);
    if (!slot)
        return false;
    const uintptr_t header = read<uintptr_t>(read<uintptr_t>(store + STORE_FILES) + MAP_FILE_SIZE * uintptr_t{*slot});
    if (header == 0)
        return false;
    const uintptr_t file = read<uintptr_t>(header + HEADER_FILE);
    if (file == 0)
        return false;
    if (occluder.block >= read<uint16_t>(file + BLOCK_COUNT))
        return false;
    const uintptr_t block = read<uintptr_t>(file + BLOCKS) + BLOCK_ENTRY * uintptr_t{occluder.block};
    const auto size = static_cast<uintptr_t>(read<uint32_t>(block + 4));
    const uintptr_t start = read<uintptr_t>(block + 8);
    const uintptr_t count = occluder.points;
    if (start == 0 || uintptr_t{occluder.at} + 3 * sizeof(float) * count + occluder.triangles.size() > size)
        return false;
    const uintptr_t points = start + occluder.at;
    if (count == 0)
        return false;
    const auto first = read<std::array<uint32_t, 3>>(points);
    if (first != occluder.first_point)
        return false;
    if (std::memcmp(reinterpret_cast<const void*>(points + 3 * sizeof(float) * count), occluder.triangles.data(),
                    occluder.triangles.size()) != 0)
        return false;
    for (uintptr_t index = 0; index < count; ++index) {
        const uintptr_t z = points + 3 * sizeof(float) * index + 2 * sizeof(float);
        const float sunk = read<float>(z) - SINK;
        std::memcpy(reinterpret_cast<void*>(z), &sunk, sizeof(sunk));
    }
    return true;
}

} // namespace

void Doorway::update(const Host& host, const std::string& name)
{
    for (const auto& panel : building_.panels) {
        if (open_panel(host.title_base(), panel))
            host.log(Level::Info,
                     name + ": opened the collision file " + hex16(__builtin_bswap64(panel.file.value)));
    }
    for (const auto& occluder : building_.occluders) {
        if (sink_occluder(host.title_base(), occluder))
            host.log(Level::Info, name + ": the building no longer hides its inside");
    }
    update_swap(host, name);
}

void Doorway::update_swap(const Host& host, const std::string& name)
{
    const auto distance = player_distance(host, building_.position);
    if (!distance)
        return;
    if (swapped_ && *distance > HIDE_BEYOND) {
        swap_model(host, REMOVE_MODEL_SWAP, building_);
        swapped_ = false;
        host.log(Level::Info, name + ": the stock building is back");
        return;
    }
    if (swapped_ || *distance > SHOW_WITHIN || !model_is_loaded(host.title_base(), building_.cutout.value))
        return;
    swap_model(host, CREATE_MODEL_SWAP, building_);
    swapped_ = true;
    host.log(Level::Info, name + ": the building is shown with its doorway");
}

} // namespace addon
