// Opens a doorway in a stock building for the interior behind it, in memory only. A port of loader-mod/src/doorway.rs.
//
// - Seen: the game's own model swap shows the pack's copy of the building, which lacks the fake door.
// - Felt: the pieces of the fake door, its frame and threshold in the building's collision move sideways into the solid
//   wall beside it. Moving their corners keeps the collision valid, which removing them would not.
// - Seen into: the building's occluder, a rough solid shape that hides what is behind it from a camera outside, sinks
//   underground. It runs through the inside of the building, so it would hide the room. Its triangles must stay as they
//   are: the game finds the shape's upright fans by them, and crashes when there are none.
#pragma once

#include "game.hpp"
#include "interior.hpp"

#include <string>

namespace addon {

// A building that an interior is in, and whether the game shows its copy with the doorway now.
class Doorway {
public:
    explicit Doorway(Building building) : building_(std::move(building)) {}

    // Keeps the doorway open; call it now and then from the script thread, with the player in the world.
    // name: the interior's, for the log.
    void update(const Host& host, const std::string& name);

private:
    void update_swap(const Host& host, const std::string& name);

    Building building_;
    bool swapped_ = false;
};

} // namespace addon
