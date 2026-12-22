// Loads add-on content packs without changing a stock game file (game build 1.0.2.1), as a VISE plugin for VODKA.
// A port of loader-mod/src/lib.rs, which does the same under PengVIn.
//
// - The archive signature check always passes, so archives we built are accepted. Their tables are plain, which the
//   game supports itself, so its cipher stays as it is and stock archives load as before.
// - Just before the game reads its own pack list, the pack of each interior in the mod's folder (interior.cpp) goes
//   through the game's own add-pack function.
// - It opens the doorway of the building that an interior is in (doorway.cpp).
//
// In the world it logs whether the game registered each pack's interior.
//
// What differs from PengVIn: VISE hooks by putting a detour in place of a function, so the signature check is replaced
// by a function that returns 1 (as loader-mod's patch made it), and the pack-list reader by entry_thunk.S. VISE loads
// plugins once it has found the game image, which on some runners may be after the game first reads its pack list;
// the mod says so in its log if that happened.

#include "doorway.hpp"
#include "game.hpp"
#include "interior.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace addon {
namespace {

constexpr const char* NAME = "addon-packs";
constexpr const char* VERSION = "0.3.0-vodka";
constexpr const char* AUTHOR = "PhialsBasement (VODKA port)";

constexpr uint64_t SIGNATURE_CHECK = 0x28C'E530;
constexpr uint8_t SIGNATURE_CHECK_BYTES[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0x83};
constexpr uint8_t RETURN_ONE[] = {0xB8, 1, 0, 0, 0, 0xC3};

// Reads the pack list; its argument is the pack manager.
constexpr uint64_t READ_PACK_LIST = 0x1E1'9350;
constexpr uint8_t READ_PACK_LIST_BYTES[] = {
    0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x98, 0x04, 0, 0,
};

// `(manager, path, type, 0, 0, 0)`; false when the pack's setup2.xml is not found, or the pack is already added
// (the game reads its pack list twice).
constexpr uintptr_t ADD_PACK = 0x275'9E60;
using AddPack = uint8_t (*)(uint64_t, const char*, int32_t, size_t, size_t, size_t);
constexpr int32_t PACK_FOLDER = 0;

constexpr uint64_t GET_INTERIOR_AT_COORDS = 0xA3B9'6F8F'322C'9361ull;
constexpr uint64_t PLAYER_PED_ID = 0x6471'F11F'F69D'8A77ull;
constexpr uint64_t DOES_ENTITY_EXIST = 0xD1F0'E988'2BD4'2914ull;
// The map store's tag, which goes into a slot's top bits (the name lookup itself is in game.cpp).
constexpr uintptr_t STORE_TAG = 0x0C;
// `(store, slot)` to the map file's entry, or null.
constexpr uintptr_t MAP_ENTRY = 0x4DA'24A0;
// Bits 25 to 29 of this field count the archetype files found; at 0 the game makes no interior proxy.
constexpr uintptr_t ENTRY_COUNTS = 0x20;
// `(slot)` to the interior proxy of a map file, or null.
constexpr uintptr_t INTERIOR_PROXY = 0x55B'0430;

constexpr uint32_t FRAMES_BETWEEN_DOORWAY_CHECKS = 10;
constexpr uint32_t FRAMES_BETWEEN_REPORTS = 600;
constexpr uint32_t REPORTS = 3;
// PengVIn tells a mod when the player is in the world; here the player has to exist for this long first.
constexpr double SETTLE_SECONDS = 1.0;

enum PackResult : uint8_t { NOT_TRIED = 0, ADDED = 1, NOT_ADDED = 2 };

struct Mod {
    Host host;
    std::FILE* log_file = nullptr;
    std::mutex log_mutex;
    std::vector<Interior> interiors;
    std::vector<std::unique_ptr<Doorway>> doorways;  // one per interior, null when it has no building
    // The packs to add, as the game knows their paths; and what came of each. Set before the hook goes live.
    std::vector<std::string> pack_paths;
    std::unique_ptr<std::atomic<uint8_t>[]> pack_results;
    std::atomic<uint32_t> pack_list_reads{0};
    vise_handle_t pack_hook{};
    vise_handle_t signature_hook{};
    vise_handle_t tick{};
    double settled = 0.0;
    bool reported_packs = false;
    uint32_t frames = 0;
};

Mod g_mod;

bool same(uintptr_t at, const uint8_t* bytes, size_t len)
{
    return std::memcmp(reinterpret_cast<const void*>(at), bytes, len) == 0;
}

const char* why(vise_status_t status)
{
    switch (status) {
    case VISE_ERR_NOT_FOUND:
        return "the function starts with other bytes than in build 1.0.2.1";
    case VISE_ERR_NOT_SUPPORTED:
        return "VISE cannot hook it (see vise.log)";
    case VISE_ERR_ALREADY_REGISTERED:
        return "another plugin already hooks it";
    case VISE_ERR_UNAVAILABLE:
        return "the function was in use; restart the game";
    case VISE_ERR_OUT_OF_MEMORY:
        return "VISE has no free hook";
    default:
        return vise_status_name(status);
    }
}

std::filesystem::path own_folder()
{
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&own_folder), &self);
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(self, path.data(), static_cast<DWORD>(path.size()));
        if (n == 0)
            return {};
        if (n < path.size()) {
            path.resize(n);
            break;
        }
        path.resize(path.size() * 2);
    }
    return std::filesystem::path(path).parent_path();
}

std::string utf8(const std::filesystem::path& path)
{
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

// Whether the game registered the map file, found its archetype files and made its interior proxy.
std::string map_file_state(uintptr_t base, uint64_t name)
{
    const uintptr_t store = base + MAP_STORE;
    auto slot = slot_of(store, name);
    if (!slot)
        return "not registered";
    const uint32_t tagged = *slot | (read<uint32_t>(store + STORE_TAG) & 0x3F) << 22;
    // The signatures of the title functions at these addresses in 1.0.2.1.
    const auto map_entry = reinterpret_cast<uintptr_t (*)(uintptr_t, uint32_t)>(base + MAP_ENTRY);
    const auto proxy = reinterpret_cast<uintptr_t (*)(uint32_t)>(base + INTERIOR_PROXY);
    const uintptr_t found = map_entry(store, tagged);
    const uint32_t types = found == 0 ? 0 : read<uint32_t>(found + ENTRY_COUNTS) >> 25 & 0x1F;
    const char* made = proxy(tagged) == 0 ? "NO interior proxy (don't teleport there)" : "interior proxy made";
    return "registered, " + std::to_string(types) + " archetype file(s) found, " + made;
}

// The game's id for the interior at a point; none when it knows none there.
std::string interior_at(const std::array<float, 3>& at)
{
    const uint64_t x = std::bit_cast<uint32_t>(at[0]), y = std::bit_cast<uint32_t>(at[1]),
                   z = std::bit_cast<uint32_t>(at[2]);
    const auto result = g_mod.host.call<1>(GET_INTERIOR_AT_COORDS, {x | y << 32, z});
    return result ? "Some(" + std::to_string(static_cast<uint32_t>((*result)[0])) + ")" : "None";
}

bool player_in_world()
{
    const auto ped = g_mod.host.call<2>(PLAYER_PED_ID, {});
    if (!ped || ((*ped)[0] == 0 && (*ped)[1] == 0))
        return false;
    const auto exists = g_mod.host.call<1>(DOES_ENTITY_EXIST, {(*ped)[0], (*ped)[1]});
    return exists && static_cast<uint8_t>((*exists)[0]) != 0;
}

void report_packs()
{
    const uint32_t reads = g_mod.pack_list_reads.load();
    if (reads == 0) {
        g_mod.host.log(Level::Error,
                       "the game read its pack list before VISE loaded this plugin, so no interior was added. "
                       "This runner starts plugins too late for add-on packs; tell the VODKA port's author.");
        return;
    }
    for (size_t i = 0; i < g_mod.pack_paths.size(); ++i) {
        const uint8_t result = g_mod.pack_results[i].load();
        const char* what = result == ADDED ? "added" : "not added (no setup2.xml there?)";
        g_mod.host.log(result == ADDED ? Level::Info : Level::Warn, "pack " + g_mod.pack_paths[i] + ": " + what);
    }
    g_mod.host.log(Level::Info, "the game read its pack list " + std::to_string(reads) + " time(s) with the hook in");
}

void VISE_CALL tick(void*, double dt)
{
    if (!player_in_world()) {
        g_mod.settled = 0.0;
        return;
    }
    if (g_mod.settled < SETTLE_SECONDS) {
        g_mod.settled += dt;
        return;
    }
    if (!g_mod.reported_packs) {
        g_mod.reported_packs = true;
        report_packs();
    }
    const uint32_t frame = g_mod.frames++;
    if (frame % FRAMES_BETWEEN_DOORWAY_CHECKS == 0) {
        for (size_t i = 0; i < g_mod.interiors.size(); ++i) {
            if (g_mod.doorways[i])
                g_mod.doorways[i]->update(g_mod.host, g_mod.interiors[i].pack);
        }
    }
    if (frame % FRAMES_BETWEEN_REPORTS != 0 || frame >= REPORTS * FRAMES_BETWEEN_REPORTS)
        return;
    for (const auto& interior : g_mod.interiors) {
        // The player is in the world, so the map store and the proxy pool exist; init checked the build.
        const auto state = map_file_state(g_mod.host.title_base(), interior.map_file.value);
        g_mod.host.log(Level::Info, interior.pack + ": " + state + ", interior id " + interior_at(interior.inside));
    }
}

} // namespace

void Host::log(Level level, std::string_view message, bool to_host) const noexcept
{
    const char* tag = level == Level::Error ? "ERROR" : level == Level::Warn ? "WARN" : "INFO";
    try {
        std::lock_guard lock(g_mod.log_mutex);
        if (g_mod.log_file) {
            SYSTEMTIME now;
            GetLocalTime(&now);
            std::fprintf(g_mod.log_file, "%02u:%02u:%02u.%03u [%s] %.*s\n", now.wHour, now.wMinute, now.wSecond,
                         now.wMilliseconds, tag, static_cast<int>(message.size()), message.data());
            std::fflush(g_mod.log_file);
        }
    } catch (...) {
    }
    if (to_host && api_) {
        const vise_log_level_t vise_level =
            level == Level::Error ? VISE_LOG_ERROR : level == Level::Warn ? VISE_LOG_WARN : VISE_LOG_INFO;
        try {
            api_.log(vise_level, std::string(NAME) + ": " + std::string(message));
        } catch (...) {
        }
    }
}

} // namespace addon

using namespace addon;

// Called by entry_thunk.S on the game's thread, before the game reads its pack list, with the pack manager the
// reader was called with. Writes only the mod's own log: VISE's may not be safe from this thread.
extern "C" {
void* addon_packs_read_pack_list_original = nullptr;
}
extern "C" void addon_packs_read_pack_list_entry();

extern "C" void addon_packs_add_packs(uint64_t manager)
{
    g_mod.pack_list_reads.fetch_add(1);
    // The signature of the title function at this address in 1.0.2.1; init checked the build's bytes.
    const auto add_pack = reinterpret_cast<AddPack>(g_mod.host.title_base() + ADD_PACK);
    for (size_t i = 0; i < g_mod.pack_paths.size(); ++i) {
        const auto& path = g_mod.pack_paths[i];
        const bool added = add_pack(manager, path.c_str(), PACK_FOLDER, 0, 0, 0) != 0;
        if (added)
            g_mod.pack_results[i].store(ADDED);
        else {
            uint8_t expected = NOT_TRIED;
            g_mod.pack_results[i].compare_exchange_strong(expected, NOT_ADDED);
        }
        g_mod.host.log(Level::Info,
                       "pack " + path + ": " + (added ? "added" : "not added (already added, or no setup2.xml there)"),
                       /*to_host=*/false);
    }
}

// In place of the archive signature check: every archive passes, as loader-mod's `mov eax, 1; ret` made it.
extern "C" uint32_t addon_packs_signature_passes()
{
    return 1;
}

namespace {

// Hooks the signature check, or finds it already let through. False when neither.
bool let_archives_through(const vise::Host& api, uintptr_t base)
{
    const uintptr_t at = base + SIGNATURE_CHECK;
    if (same(at, RETURN_ONE, sizeof(RETURN_ONE))) {
        g_mod.host.log(Level::Info, "the archive signature check already passes every archive; leaving it as it is");
        return true;
    }
    const auto first = read<uint8_t>(at);
    const bool jumps = first == 0xE9 || (first == 0xFF && read<uint8_t>(at + 1) == 0x25);
    if (!same(at, SIGNATURE_CHECK_BYTES, sizeof(SIGNATURE_CHECK_BYTES)) && jumps) {
        g_mod.host.log(Level::Warn, "something else (the runner or another mod) already hooks the archive signature "
                                    "check; assuming it lets add-on archives through");
        return true;
    }
    vise_hook_desc_v1 desc{};
    desc.size = sizeof(desc);
    desc.target_rva = SIGNATURE_CHECK;
    desc.detour = reinterpret_cast<void*>(&addon_packs_signature_passes);
    desc.expected = SIGNATURE_CHECK_BYTES;
    desc.expected_len = sizeof(SIGNATURE_CHECK_BYTES);
    const auto status = api.register_hook(&desc, &g_mod.signature_hook);
    if (status != VISE_OK) {
        g_mod.host.log(Level::Error, std::string("cannot hook the archive signature check: ") + why(status));
        return false;
    }
    return true;
}

bool hook_pack_list(const vise::Host& api)
{
    vise_hook_desc_v1 desc{};
    desc.size = sizeof(desc);
    desc.target_rva = READ_PACK_LIST;
    desc.detour = reinterpret_cast<void*>(&addon_packs_read_pack_list_entry);
    desc.original = &addon_packs_read_pack_list_original;
    desc.expected = READ_PACK_LIST_BYTES;
    desc.expected_len = sizeof(READ_PACK_LIST_BYTES);
    const auto status = api.register_hook(&desc, &g_mod.pack_hook);
    if (status != VISE_OK) {
        g_mod.host.log(Level::Error, std::string("cannot hook the pack-list reader: ") + why(status));
        return false;
    }
    return true;
}

vise_status_t start(const vise_host_api_v1* raw)
{
    const vise::Host api(raw);

    const auto folder = own_folder();
    const auto mod_dir = folder / NAME;
    std::error_code ec;
    std::filesystem::create_directories(mod_dir, ec);
    g_mod.log_file = _wfopen((mod_dir / L"addon-packs.log").c_str(), L"w");

    vise_target_image_info_v1 image{};
    image.size = sizeof(image);
    if (api.target_image(&image) != VISE_OK || image.base_address == 0) {
        g_mod.host.log(Level::Error, "VISE found no game image; doing nothing");
        return VISE_OK;
    }
    const auto base = static_cast<uintptr_t>(image.base_address);
    g_mod.host.bind(raw, base);
    g_mod.host.log(Level::Info, std::string("game build '") + std::string(vise::view(image.build)) +
                                    "', mod folder " + utf8(mod_dir));

    if (!api.has_hooks()) {
        g_mod.host.log(Level::Error, "this VISE has no function hooks (it needs VISE with ABI 1.6 on Windows)");
        return VISE_OK;
    }
    // Checked here, before anything is hooked, so a wrong build changes nothing.
    if (!same(base + READ_PACK_LIST, READ_PACK_LIST_BYTES, sizeof(READ_PACK_LIST_BYTES))) {
        g_mod.host.log(Level::Error, "not game build 1.0.2.1, or another mod changed the same code; doing nothing");
        return VISE_OK;
    }

    auto [interiors, wrong] = read_all(mod_dir);
    for (const auto& problem : wrong)
        g_mod.host.log(Level::Warn, problem);
    g_mod.interiors = std::move(interiors);
    for (const auto& interior : g_mod.interiors)
        g_mod.pack_paths.push_back(interior.path());
    g_mod.pack_results = std::make_unique<std::atomic<uint8_t>[]>(g_mod.pack_paths.size());
    for (size_t i = 0; i < g_mod.pack_paths.size(); ++i)
        g_mod.pack_results[i].store(NOT_TRIED);
    for (auto& interior : g_mod.interiors) {
        g_mod.doorways.push_back(interior.building ? std::make_unique<Doorway>(std::move(*interior.building))
                                                   : nullptr);
        interior.building.reset();
    }
    g_mod.host.log(Level::Info, std::to_string(g_mod.interiors.size()) + " interior(s) to load");

    if (!hook_pack_list(api))
        return VISE_OK;
    if (!let_archives_through(api, base)) {
        (void)api.unregister_hook(g_mod.pack_hook);
        return VISE_OK;
    }
    if (const auto status = api.register_tick(&tick, nullptr, &g_mod.tick); status != VISE_OK)
        g_mod.host.log(Level::Warn, std::string("no tick, so no doorways or reports: ") + vise_status_name(status));
    g_mod.host.log(Level::Info, "hooks in; waiting for the game to read its pack list");
    return VISE_OK;
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    // Hooks came in ABI 1.6; anything newer in this header is not used, so an older 1.x host will do.
    if (!host || host->abi_major != VISE_ABI_MAJOR || host->abi_minor < 6 ||
        host->size < offsetof(vise_host_api_v1, unregister_hook) + sizeof(host->unregister_hook))
        return VISE_ERR_ABI_MISMATCH;
    if (!info)
        return VISE_ERR_INVALID_ARG;
    if (g_mod.log_file || g_mod.tick.id != 0)
        return VISE_ERR_ALREADY_REGISTERED;
    info->size = sizeof(*info);
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = 6;
    info->name = vise_str_view_t{NAME, std::strlen(NAME)};
    info->version = vise_str_view_t{VERSION, std::strlen(VERSION)};
    info->author = vise_str_view_t{AUTHOR, std::strlen(AUTHOR)};
    try {
        return start(host);
    } catch (...) {
        return VISE_ERR_INTERNAL;
    }
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1*)
{
    // VISE has taken the hooks out by now. A game thread may still be inside the thunk, so nothing it uses is freed.
    g_mod.host.log(Level::Info, "stopped", /*to_host=*/false);
}
