// The interiors to load: a JSON file for each in the mod's `interiors` folder, made by loader_data.py.
// The same files and the same checks as loader-mod/src/interior.rs.
//
// The files come from other people, so a bad one is reported and left out. What they say about the game's memory is
// only ever acted on where the game's own bytes are exactly what the file says they should be.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace addon {

// A 64-bit name of the game's, written in the file as the hex of its bytes.
struct Name {
    uint64_t value = 0;
};

// The pieces of the old doorway in one collision file: their corners as stored, 16-bit steps on each axis.
struct Panel {
    Name file;
    // Which child to take at each composite bound on the way to the pieces' own.
    std::vector<uint16_t> part;
    std::array<int16_t, 3> shift{};
    // Number, x, y and z.
    std::vector<std::tuple<uint16_t, int16_t, int16_t, int16_t>> corners;
};

// A shape in a map file that hides what is behind it: its points, x, y and z each, then its triangles.
struct Occluder {
    Name file;
    // Which of the file's data blocks it is in, and where in that.
    uint16_t block = 0;
    uint32_t at = 0;
    uint16_t points = 0;
    // The bits of the first point's x, y and z.
    std::array<uint32_t, 3> first_point{};
    std::vector<uint8_t> triangles;
};

// The stock building an interior is in.
struct Building {
    std::array<float, 3> position{};
    Name model;
    // The pack's copy of it, with the doorway.
    Name cutout;
    std::vector<Panel> panels;
    std::vector<Occluder> occluders;
};

struct Interior {
    // The pack's folder in the game's `pack` folder.
    std::string pack;
    // The table name of its map file.
    Name map_file;
    // A point inside it.
    std::array<float, 3> inside{};
    std::optional<Building> building;

    // The pack's path as the game knows it.
    [[nodiscard]] std::string path() const { return "G:/pack/" + pack; }
};

// An interior from the text of its file, or what is wrong with it (in `error`).
std::optional<Interior> parse(const std::string& text, std::string& error);

// Every interior in the mod's folder, by file name, and what is wrong with the files left out.
std::pair<std::vector<Interior>, std::vector<std::string>> read_all(const std::filesystem::path& mod_dir);

} // namespace addon
