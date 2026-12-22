// The tests of loader-mod/src/interior.rs, for the port's reader, plus a whole file as loader_data.py writes one.
// Built and run natively by tests/run.sh; the reader has no Windows code in it.
#include "../src/interior.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++failures;
    }
}

std::string replace(std::string text, const std::string& from, const std::string& to)
{
    const auto at = text.find(from);
    if (at != std::string::npos)
        text.replace(at, from.size(), to);
    return text;
}

const std::string STANDING_ALONE =
    R"({"pack": "int_asylum", "map_file": "658034550adcb04e", "inside": [1.0, 2.0, 3.0], "building": null})";

// As loader_data.py writes one, with a building.
const std::string WITH_BUILDING =
    R"({"pack":"int_bayou_house","map_file":"0011223344556677","inside":[10.5,-20.25,3],)"
    R"("building":{"position":[1,2,3],"model":"8899aabbccddeeff","cutout":"0102030405060708",)"
    R"("panels":[{"file":"a0a1a2a3a4a5a6a7","part":[0,2],"shift":[-120,0,5],"corners":[[4,100,-200,30],[5,101,-201,31]]}],)"
    R"("occluders":[{"file":"b0b1b2b3b4b5b6b7","block":3,"at":4096,"points":8,"first_point":[1065353216,0,3212836864],"triangles":[0,1,2,2,3,0]}]}})";

} // namespace

int main()
{
    std::string error;

    // a_name_is_the_number_its_bytes_make
    {
        const auto interior = addon::parse(STANDING_ALONE, error);
        check(interior.has_value(), "standing alone parses: " + error);
        if (interior) {
            const uint8_t bytes[8] = {0x65, 0x80, 0x34, 0x55, 0x0A, 0xDC, 0xB0, 0x4E};
            uint64_t le = 0;
            for (int i = 7; i >= 0; --i)
                le = le << 8 | bytes[i];
            check(interior->map_file.value == le, "a name is the number its bytes make");
            check(!interior->building.has_value(), "null building is none");
        }
    }

    // the_path_is_in_the_games_pack_folder
    {
        const auto interior = addon::parse(STANDING_ALONE, error);
        check(interior && interior->path() == "G:/pack/int_asylum", "the path is in the game's pack folder");
    }

    // a_pack_name_cannot_lead_out_of_the_folder
    for (const char* name : {"../other", "a/b", "", "A", "a\\u0000b"}) {
        check(!addon::parse(replace(STANDING_ALONE, "int_asylum", name), error), std::string("pack name refused: ") + name);
    }

    // a_broken_file_is_an_error_not_a_crash
    for (const std::string& text : {std::string(""), std::string("{"), std::string("[]"), std::string(R"({"pack": 1})"),
                                   replace(STANDING_ALONE, "658034550adcb04e", "65"),
                                   replace(STANDING_ALONE, "1.0", "1e99")}) {
        check(!addon::parse(text, error), "broken file refused: " + text);
    }

    // serde's deny_unknown_fields, and a missing Option is none
    check(!addon::parse(replace(STANDING_ALONE, "\"building\"", "\"buildings\""), error), "unknown field refused");
    {
        const auto interior = addon::parse(replace(STANDING_ALONE, R"(, "building": null)", ""), error);
        check(interior && !interior->building, "missing building is none: " + error);
    }
    check(!addon::parse(replace(STANDING_ALONE, "[1.0, 2.0, 3.0]", "[1.0, 2.0]"), error), "short position refused");

    // A whole file with a building.
    {
        const auto interior = addon::parse(WITH_BUILDING, error);
        check(interior.has_value(), "with building parses: " + error);
        if (interior && interior->building) {
            const auto& b = *interior->building;
            check(b.position[2] == 3.0f, "position");
            check(b.panels.size() == 1 && b.panels[0].part.size() == 2 && b.panels[0].part[1] == 2, "panel part");
            check(b.panels[0].shift[0] == -120, "panel shift");
            check(std::get<0>(b.panels[0].corners[1]) == 5 && std::get<2>(b.panels[0].corners[1]) == -201, "corner");
            check(b.occluders.size() == 1 && b.occluders[0].at == 4096 && b.occluders[0].triangles.size() == 6,
                  "occluder");
            check(b.occluders[0].first_point[2] == 3212836864u, "first point bits");
            check(__builtin_bswap64(b.panels[0].file.value) == 0xa0a1a2a3a4a5a6a7ull, "panel file name round trip");
        }
        // Integers out of their range are refused, as serde refuses them.
        check(!addon::parse(replace(WITH_BUILDING, "[-120,0,5]", "[-40000,0,5]"), error), "i16 range");
        check(!addon::parse(replace(WITH_BUILDING, "[0,1,2,2,3,0]", "[0,1,2,2,3,256]"), error), "u8 range");
        check(!addon::parse(replace(WITH_BUILDING, "\"block\":3", "\"block\":3.5"), error), "whole numbers only");
    }

    // read_all: sorted, bad files reported, a pack twice refused.
    {
        const auto dir = std::filesystem::temp_directory_path() / "addon_packs_test";
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir / "interiors");
        std::ofstream(dir / "interiors" / "b.json") << WITH_BUILDING;
        std::ofstream(dir / "interiors" / "a.json") << STANDING_ALONE;
        std::ofstream(dir / "interiors" / "c.json") << STANDING_ALONE;
        std::ofstream(dir / "interiors" / "d.json") << "{";
        std::ofstream(dir / "interiors" / "notes.txt") << "not read";
        const auto [interiors, wrong] = addon::read_all(dir);
        check(interiors.size() == 2 && interiors[0].pack == "int_asylum" && interiors[1].pack == "int_bayou_house",
              "read_all order");
        check(wrong.size() == 2, "read_all reports the twice-named pack and the broken file");
        for (const auto& w : wrong)
            std::printf("  reported: %s\n", w.c_str());
        std::filesystem::remove_all(dir);
    }

    // the_files_of_a_release_are_read: a release's mods/addon-packs folder, when one is given.
    if (const char* folder = std::getenv("VI_RELEASED_MOD")) {
        const auto [interiors, wrong] = addon::read_all(folder);
        check(wrong.empty() && !interiors.empty(), "release folder reads cleanly");
    }

    std::printf(failures == 0 ? "all interior tests pass\n" : "%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
