// Checks the port's memory work on a made-up game image: the store lookup, moving a panel's corners and sinking an
// occluder, laid out as doorway.rs and lib.rs read the game's. Built and run natively by tests/run.sh.
#include "../src/doorway.cpp"

#include <sys/mman.h>

#include <cstdio>
#include <vector>

void addon::Host::log(Level, std::string_view, bool) const noexcept {}

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

template <typename T>
void put(uintptr_t at, T value)
{
    std::memcpy(reinterpret_cast<void*>(at), &value, sizeof(T));
}

// A store's name lookup with one name in one bucket, at slot `slot`.
struct Lookup {
    std::vector<uint32_t> buckets;
    std::vector<uint8_t> entries;
};

void make_lookup(uintptr_t store, Lookup& lookup, uint64_t name, uint32_t slot, uint32_t bucket_count)
{
    lookup.buckets.assign(bucket_count, UINT32_MAX);
    // Entry 0 is another name chained in front, so the walk along `next` is tested too.
    lookup.entries.assign(32, 0);
    const uint32_t bucket = static_cast<uint32_t>(name % bucket_count);
    lookup.buckets[bucket] = 0;
    put<uint64_t>(reinterpret_cast<uintptr_t>(lookup.entries.data()), name ^ 1);
    put<uint32_t>(reinterpret_cast<uintptr_t>(lookup.entries.data()) + 8, 77);
    put<uint32_t>(reinterpret_cast<uintptr_t>(lookup.entries.data()) + 12, 1);
    put<uint64_t>(reinterpret_cast<uintptr_t>(lookup.entries.data()) + 16, name);
    put<uint32_t>(reinterpret_cast<uintptr_t>(lookup.entries.data()) + 24, slot | 0x0BC0'0000);  // top bits masked off
    put<uint32_t>(reinterpret_cast<uintptr_t>(lookup.entries.data()) + 28, UINT32_MAX);
    put<uintptr_t>(store + 0x80, reinterpret_cast<uintptr_t>(lookup.entries.data()));
    put<uintptr_t>(store + 0x90, reinterpret_cast<uintptr_t>(lookup.buckets.data()));
    put<uint32_t>(store + 0x98, bucket_count);
}

} // namespace

int main()
{
    using namespace addon;
    // Reserved, not committed: only the pages written below are ever backed.
    const size_t image_size = 0xB00'0000;
    void* image = mmap(nullptr, image_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (image == MAP_FAILED) {
        std::printf("no memory for the made-up image\n");
        return 1;
    }
    const auto base = reinterpret_cast<uintptr_t>(image);

    // --- A collision file with a composite whose child 1 is the geometry holding the doorway's corners.
    const uint64_t collision_name = 0x1122'3344'5566'7788ull;
    const uintptr_t collision_store = base + COLLISION_STORE;
    Lookup collision_lookup;
    make_lookup(collision_store, collision_lookup, collision_name, 3, 7);
    check(slot_of(collision_store, collision_name) == 3u, "slot_of finds the name past another in its chain");
    check(!slot_of(collision_store, collision_name + 7).has_value(), "slot_of: an unknown name has no slot");

    alignas(16) uint8_t composite[0x100] = {};
    alignas(16) uint8_t geometry[0x100] = {};
    int16_t corners[6][3] = {{1, 2, 3}, {10, 20, 30}, {11, 21, 31}, {4, 5, 6}, {7, 8, 9}, {12, 13, 14}};
    uintptr_t children[2] = {0, reinterpret_cast<uintptr_t>(geometry)};
    composite[0x10] = 6;
    put<uintptr_t>(reinterpret_cast<uintptr_t>(composite) + 0x70, reinterpret_cast<uintptr_t>(children));
    put<uint16_t>(reinterpret_cast<uintptr_t>(composite) + 0x98, 2);
    geometry[0x10] = 5;
    put<uintptr_t>(reinterpret_cast<uintptr_t>(geometry) + 0xB0, reinterpret_cast<uintptr_t>(corners));
    put<uint32_t>(reinterpret_cast<uintptr_t>(geometry) + 0xD0, 6);
    uintptr_t collision_files[4] = {0, 0, 0, reinterpret_cast<uintptr_t>(composite)};
    put<uintptr_t>(collision_store + STORE_FILES, reinterpret_cast<uintptr_t>(collision_files));

    Panel panel;
    panel.file.value = collision_name;
    panel.part = {1};
    panel.shift = {-100, 0, 32767};
    panel.corners = {{1, 10, 20, 30}, {2, 11, 21, 31}};
    check(open_panel(base, panel), "open_panel moves the corners");
    check(corners[1][0] == -90 && corners[1][1] == 20 && corners[1][2] == static_cast<int16_t>(30 + 32767),
          "corner 1 moved by the shift, wrapping");
    check(corners[2][0] == -89 && corners[0][0] == 1 && corners[3][0] == 4, "only the named corners moved");
    check(!open_panel(base, panel), "a panel already moved is not moved again");

    Panel stale = panel;
    stale.corners = {{3, 4, 5, 6}, {4, 99, 8, 9}};
    check(!open_panel(base, stale) && corners[3][0] == 4, "nothing is written unless every corner is as stored");
    Panel past_end = panel;
    past_end.corners = {{6, 0, 0, 0}};
    check(!open_panel(base, past_end), "a corner past the list is refused");
    Panel wrong_part = panel;
    wrong_part.part = {0};
    check(!open_panel(base, wrong_part), "a null child is refused");
    collision_files[3] = 0;
    check(!open_panel(base, panel), "a file that is not loaded is left alone");

    // --- A map file with an occluder of 3 points and one triangle in block 1.
    const uint64_t map_name = 0x0A0B'0C0D'0E0F'1011ull;
    const uintptr_t map_store = base + MAP_STORE;
    Lookup map_lookup;
    make_lookup(map_store, map_lookup, map_name, 2, 5);
    alignas(16) uint8_t block_data[256] = {};
    const uint32_t at = 64;
    float points[3][3] = {{1.0f, 2.0f, 50.0f}, {3.0f, 4.0f, 51.0f}, {5.0f, 6.0f, 52.0f}};
    const uint8_t triangles[3] = {0, 1, 2};
    std::memcpy(block_data + at, points, sizeof(points));
    std::memcpy(block_data + at + sizeof(points), triangles, sizeof(triangles));
    alignas(16) uint8_t blocks[32] = {};
    put<uint32_t>(reinterpret_cast<uintptr_t>(blocks) + 16 + 4, sizeof(block_data));
    put<uintptr_t>(reinterpret_cast<uintptr_t>(blocks) + 16 + 8, reinterpret_cast<uintptr_t>(block_data));
    alignas(16) uint8_t parsed[0x60] = {};
    put<uintptr_t>(reinterpret_cast<uintptr_t>(parsed) + 0x38, reinterpret_cast<uintptr_t>(blocks));
    put<uint16_t>(reinterpret_cast<uintptr_t>(parsed) + 0x4C, 2);
    alignas(16) uint8_t header[0x40] = {};
    put<uintptr_t>(reinterpret_cast<uintptr_t>(header) + 0x38, reinterpret_cast<uintptr_t>(parsed));
    alignas(16) uint8_t map_entries[0x30 * 3] = {};
    put<uintptr_t>(reinterpret_cast<uintptr_t>(map_entries) + 0x30 * 2, reinterpret_cast<uintptr_t>(header));
    put<uintptr_t>(map_store + STORE_FILES, reinterpret_cast<uintptr_t>(map_entries));

    Occluder occluder;
    occluder.file.value = map_name;
    occluder.block = 1;
    occluder.at = at;
    occluder.points = 3;
    occluder.first_point = {std::bit_cast<uint32_t>(1.0f), std::bit_cast<uint32_t>(2.0f), std::bit_cast<uint32_t>(50.0f)};
    occluder.triangles = {0, 1, 2};
    Occluder wrong_triangles = occluder;
    wrong_triangles.triangles = {0, 2, 1};
    check(!sink_occluder(base, wrong_triangles), "an occluder with other triangles is left alone");
    check(sink_occluder(base, occluder), "sink_occluder sinks it");
    float now[3][3];
    std::memcpy(now, block_data + at, sizeof(now));
    check(now[0][2] == -10.0f && now[1][2] == -9.0f && now[2][2] == -8.0f, "every point went 60 m down");
    check(now[0][0] == 1.0f && now[2][1] == 6.0f, "x and y stay");
    check(std::memcmp(block_data + at + sizeof(points), triangles, 3) == 0, "the triangles stay as they are");
    check(!sink_occluder(base, occluder), "an occluder already sunk is not sunk again");
    Occluder too_long = occluder;
    too_long.at = sizeof(block_data) - 8;
    check(!sink_occluder(base, too_long), "an occluder past its block is refused");

    munmap(image, image_size);
    std::printf(failures == 0 ? "all doorway tests pass\n" : "%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
