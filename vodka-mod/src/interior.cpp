#include "interior.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace addon {
namespace {

using nlohmann::json;

constexpr const char* FOLDER = "interiors";
constexpr uintmax_t MOST_BYTES = 4u << 20;
constexpr size_t MOST_INTERIORS = 4096;

// What is wrong with a file; thrown inside `parse` only, and caught there.
struct Wrong : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The fields of an object, each once, and no other (as serde's deny_unknown_fields).
void only_fields(const json& value, const char* what, std::initializer_list<std::string_view> fields)
{
    if (!value.is_object())
        throw Wrong(std::string(what) + " is not an object");
    for (const auto& [key, _] : value.items()) {
        if (std::find(fields.begin(), fields.end(), key) == fields.end())
            throw Wrong(std::string(what) + " has an unknown field `" + key + "`");
    }
}

const json& field(const json& object, const char* name)
{
    const auto found = object.find(name);
    if (found == object.end())
        throw Wrong(std::string("missing field `") + name + "`");
    return *found;
}

template <typename T>
T integer(const json& value, const char* what)
{
    if (value.is_number_unsigned()) {
        const auto n = value.get<uint64_t>();
        if (n <= static_cast<uint64_t>(std::numeric_limits<T>::max()))
            return static_cast<T>(n);
    } else if (value.is_number_integer()) {
        const auto n = value.get<int64_t>();
        if (n >= static_cast<int64_t>(std::numeric_limits<T>::min()) &&
            n <= static_cast<int64_t>(std::numeric_limits<T>::max()))
            return static_cast<T>(n);
    } else {
        throw Wrong(std::string(what) + " is not a whole number");
    }
    throw Wrong(std::string(what) + " is out of range");
}

// A number as the game's 32-bit float. One too large for that becomes infinite, as serde makes it, and is caught by
// the check that positions are numbers.
float number(const json& value, const char* what)
{
    if (!value.is_number())
        throw Wrong(std::string(what) + " is not a number");
    const double d = value.get<double>();
    if (std::isfinite(d) && std::fabs(d) > static_cast<double>(FLT_MAX))
        return d > 0 ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();
    return static_cast<float>(d);
}

const json& array(const json& value, const char* what, std::optional<size_t> length = std::nullopt)
{
    if (!value.is_array())
        throw Wrong(std::string(what) + " is not a list");
    if (length && value.size() != *length)
        throw Wrong(std::string(what) + " has " + std::to_string(value.size()) + " items, not " +
                    std::to_string(*length));
    return value;
}

Name name(const json& value)
{
    if (!value.is_string())
        throw Wrong("a name is not text");
    const auto& text = value.get_ref<const std::string&>();
    if (text.size() != 16)
        throw Wrong("a name has 16 hex digits");
    uint64_t n = 0;
    for (char c : text) {
        int digit;
        if (c >= '0' && c <= '9')
            digit = c - '0';
        else if (c >= 'a' && c <= 'f')
            digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F')
            digit = c - 'A' + 10;
        else
            throw Wrong("a name has 16 hex digits");
        n = n << 4 | static_cast<uint64_t>(digit);
    }
    // The digits are the name's bytes in order, so the number they make is the other way round.
    return Name{__builtin_bswap64(n)};
}

std::array<float, 3> place(const json& value, const char* what)
{
    const auto& list = array(value, what, 3);
    return {number(list[0], what), number(list[1], what), number(list[2], what)};
}

Panel panel(const json& value)
{
    only_fields(value, "a panel", {"file", "part", "shift", "corners"});
    Panel out;
    out.file = name(field(value, "file"));
    for (const auto& child : array(field(value, "part"), "part"))
        out.part.push_back(integer<uint16_t>(child, "a part"));
    const auto& shift = array(field(value, "shift"), "shift", 3);
    for (size_t i = 0; i < 3; ++i)
        out.shift[i] = integer<int16_t>(shift[i], "a shift");
    for (const auto& corner : array(field(value, "corners"), "corners")) {
        const auto& c = array(corner, "a corner", 4);
        out.corners.emplace_back(integer<uint16_t>(c[0], "a corner's number"), integer<int16_t>(c[1], "a corner"),
                                 integer<int16_t>(c[2], "a corner"), integer<int16_t>(c[3], "a corner"));
    }
    return out;
}

Occluder occluder(const json& value)
{
    only_fields(value, "an occluder", {"file", "block", "at", "points", "first_point", "triangles"});
    Occluder out;
    out.file = name(field(value, "file"));
    out.block = integer<uint16_t>(field(value, "block"), "block");
    out.at = integer<uint32_t>(field(value, "at"), "at");
    out.points = integer<uint16_t>(field(value, "points"), "points");
    const auto& first = array(field(value, "first_point"), "first_point", 3);
    for (size_t i = 0; i < 3; ++i)
        out.first_point[i] = integer<uint32_t>(first[i], "first_point");
    for (const auto& index : array(field(value, "triangles"), "triangles"))
        out.triangles.push_back(integer<uint8_t>(index, "a triangle"));
    return out;
}

Building building(const json& value)
{
    only_fields(value, "the building", {"position", "model", "cutout", "panels", "occluders"});
    Building out;
    out.position = place(field(value, "position"), "position");
    out.model = name(field(value, "model"));
    out.cutout = name(field(value, "cutout"));
    for (const auto& p : array(field(value, "panels"), "panels"))
        out.panels.push_back(panel(p));
    for (const auto& o : array(field(value, "occluders"), "occluders"))
        out.occluders.push_back(occluder(o));
    return out;
}

bool plain(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
}

std::string text_of(const std::error_code& error)
{
    return error.message();
}

std::string utf8(const std::filesystem::path& path)
{
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

} // namespace

std::optional<Interior> parse(const std::string& text, std::string& error)
{
    try {
        const json value = json::parse(text, nullptr, /*allow_exceptions=*/false);
        if (value.is_discarded())
            throw Wrong("not JSON");
        only_fields(value, "the file", {"pack", "map_file", "inside", "building"});
        Interior interior;
        const auto& pack = field(value, "pack");
        if (!pack.is_string())
            throw Wrong("the pack is not text");
        interior.pack = pack.get<std::string>();
        interior.map_file = name(field(value, "map_file"));
        interior.inside = place(field(value, "inside"), "inside");
        // As serde reads an Option: missing or null is none.
        if (const auto found = value.find("building"); found != value.end() && !found->is_null())
            interior.building = building(*found);

        if (interior.pack.empty() || interior.pack.size() > 64 ||
            !std::all_of(interior.pack.begin(), interior.pack.end(), plain))
            throw Wrong("the pack's name can have a to z, 0 to 9 and _");
        auto finite = [](const std::array<float, 3>& at) {
            return std::all_of(at.begin(), at.end(), [](float v) { return std::isfinite(v); });
        };
        if (!finite(interior.inside) || (interior.building && !finite(interior.building->position)))
            throw Wrong("a position is not a number");
        return interior;
    } catch (const std::exception& wrong) {
        error = wrong.what();
        return std::nullopt;
    } catch (...) {
        error = "unreadable";
        return std::nullopt;
    }
}

namespace {

std::optional<Interior> read(const std::filesystem::path& path, std::string& error)
{
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) {
        error = text_of(ec);
        return std::nullopt;
    }
    if (size > MOST_BYTES) {
        error = std::to_string(size) + " bytes is too large";
        return std::nullopt;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot be opened";
        return std::nullopt;
    }
    std::ostringstream text;
    text << file.rdbuf();
    return parse(text.str(), error);
}

} // namespace

std::pair<std::vector<Interior>, std::vector<std::string>> read_all(const std::filesystem::path& mod_dir)
{
    std::vector<Interior> interiors;
    std::vector<std::string> wrong;
    const auto folder = mod_dir / FOLDER;
    std::error_code ec;
    std::filesystem::directory_iterator entries(folder, ec);
    if (ec) {
        wrong.push_back(utf8(folder) + ": " + text_of(ec));
        return {interiors, wrong};
    }
    std::vector<std::filesystem::path> paths;
    for (const auto& entry : entries) {
        if (entry.path().extension() == ".json")
            paths.push_back(entry.path());
    }
    std::sort(paths.begin(), paths.end());
    if (paths.size() > MOST_INTERIORS)
        paths.resize(MOST_INTERIORS);
    for (const auto& path : paths) {
        std::string error;
        auto interior = read(path, error);
        if (!interior) {
            wrong.push_back(utf8(path) + ": " + error);
        } else if (std::any_of(interiors.begin(), interiors.end(),
                               [&](const Interior& other) { return other.pack == interior->pack; })) {
            wrong.push_back(utf8(path) + ": " + interior->pack + " is there already");
        } else {
            interiors.push_back(std::move(*interior));
        }
    }
    return {interiors, wrong};
}

} // namespace addon
