// Loads addon-packs.asi as VISE would, against a made-up host and game image, and plays the game's part: it calls the
// pack-list detour the way the game calls its reader, then ticks. Checks that the thunk hands the reader every argument
// untouched, that the game's add-pack function gets each pack, and what the plugin logs.
// Built with MinGW and run under Wine (or on Windows) by tests/run_harness.sh. usage: harness.exe PLUGIN.asi
#include <vise.h>
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

int failures = 0;
void check(bool ok, const char* what)
{
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++failures;
}

constexpr uint64_t READ_PACK_LIST = 0x1E1'9350;
constexpr uint8_t READ_PACK_LIST_BYTES[] = {
    0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x98, 0x04, 0, 0,
};
constexpr uint64_t SIGNATURE_CHECK = 0x28C'E530;
constexpr uint8_t SIGNATURE_CHECK_BYTES[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0x83};
constexpr uint64_t ADD_PACK = 0x275'9E60;
constexpr size_t IMAGE_SIZE = 0xB00'0000;

uintptr_t g_base = 0;
struct Hook {
    uint64_t rva;
    void* detour;
    void** original;
};
std::vector<Hook> g_hooks;
vise_tick_fn g_tick = nullptr;
std::vector<std::string> g_host_log;
std::vector<std::string> g_added;
uint64_t g_add_manager = 0;
int g_add_type = -1;

// The game's reader as far as the test needs it: the arguments it got, through the thunk.
uint64_t g_seen_manager, g_seen_three, g_seen_five;
double g_seen_two, g_seen_four;
using Reader = uint64_t (*)(uint64_t, double, uint64_t, double, uint64_t);
uint64_t fake_reader(uint64_t manager, double two, uint64_t three, double four, uint64_t five)
{
    g_seen_manager = manager;
    g_seen_two = two;
    g_seen_three = three;
    g_seen_four = four;
    g_seen_five = five;
    return manager ^ five;
}

uint8_t fake_add_pack(uint64_t manager, const char* path, int32_t type, size_t, size_t, size_t)
{
    g_add_manager = manager;
    g_add_type = type;
    for (const auto& added : g_added) {
        if (added == path)
            return 0;  // the game reads its list twice; a pack goes in once
    }
    g_added.emplace_back(path);
    return 1;
}

void VISE_CALL host_log(void*, vise_log_level_t, vise_str_view_t message)
{
    g_host_log.emplace_back(message.data, message.len);
    std::printf("  [vise.log] %.*s\n", static_cast<int>(message.len), message.data);
}
vise_status_t VISE_CALL host_register_tick(void*, vise_tick_fn fn, void*, vise_handle_t* out)
{
    g_tick = fn;
    *out = {1, 1};
    return VISE_OK;
}
vise_status_t VISE_CALL host_unregister(void*, vise_handle_t)
{
    return VISE_OK;
}
vise_status_t VISE_CALL host_query(void*, vise_str_view_t name, int32_t* present)
{
    *present = std::string(name.data, name.len) == "hooks";
    return VISE_OK;
}
vise_status_t VISE_CALL host_target_image(void*, vise_target_image_info_v1* out)
{
    static const char build[] = "1.0.2.1";
    out->base_address = g_base;
    out->image_size = IMAGE_SIZE;
    out->build = {build, sizeof(build) - 1};
    return VISE_OK;
}
vise_status_t VISE_CALL host_register_hook(void*, const vise_hook_desc_v1* desc, vise_handle_t* out)
{
    if (desc->expected_len &&
        std::memcmp(reinterpret_cast<void*>(g_base + desc->target_rva), desc->expected, desc->expected_len) != 0)
        return VISE_ERR_NOT_FOUND;
    if (desc->original)
        *desc->original = reinterpret_cast<void*>(&fake_reader);
    g_hooks.push_back({desc->target_rva, desc->detour, desc->original});
    *out = {static_cast<uint32_t>(g_hooks.size()) + 10, 1};
    return VISE_OK;
}
vise_status_t VISE_CALL host_invoke_native(void*, uint64_t hash, vise_native_ctx_v1* ctx)
{
    ctx->return_count = 0;
    switch (hash) {
    case 0x6471F11FF69D8A77ull:  // PLAYER_PED_ID
        ctx->returns[0] = 0x1234;
        ctx->returns[1] = 0x5678;
        ctx->return_count = 2;
        break;
    case 0xD1F0E9882BD42914ull:  // DOES_ENTITY_EXIST
        ctx->returns[0] = ctx->arg_count == 2 && ctx->args[0] == 0x1234 && ctx->args[1] == 0x5678;
        ctx->return_count = 1;
        break;
    case 0x6C660BB25792A0F9ull: {  // GET_ENTITY_COORDS: far from every building
        const float x = 5000.0f, y = 5000.0f, z = 0.0f;
        uint32_t bx, by, bz;
        std::memcpy(&bx, &x, 4);
        std::memcpy(&by, &y, 4);
        std::memcpy(&bz, &z, 4);
        ctx->returns[0] = bx | static_cast<uint64_t>(by) << 32;
        ctx->returns[1] = bz;
        ctx->return_count = 2;
        break;
    }
    case 0xA3B96F8F322C9361ull:  // GET_INTERIOR_AT_COORDS
        ctx->returns[0] = 42;
        ctx->return_count = 1;
        break;
    default:
        return VISE_ERR_NOT_FOUND;
    }
    return VISE_OK;
}

} // namespace

int main(int argc, char** argv)
{
    // late: the game read its pack list before the plugin loaded. patched: the runner already made the signature
    // check pass every archive.
    const std::string mode = argc == 3 ? argv[2] : "";
    if (argc < 2 || argc > 3 || (argc == 3 && mode != "late" && mode != "patched")) {
        std::printf("usage: harness PLUGIN.asi [late|patched]\n");
        return 2;
    }
    // The made-up game image: reserved, with only the pages the plugin looks at committed.
    void* image = VirtualAlloc(nullptr, IMAGE_SIZE, MEM_RESERVE, PAGE_NOACCESS);
    g_base = reinterpret_cast<uintptr_t>(image);
    auto commit = [](uint64_t rva, size_t size) {
        VirtualAlloc(reinterpret_cast<void*>(g_base + rva), size, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    };
    commit(READ_PACK_LIST, 64);
    std::memcpy(reinterpret_cast<void*>(g_base + READ_PACK_LIST), READ_PACK_LIST_BYTES, sizeof(READ_PACK_LIST_BYTES));
    commit(SIGNATURE_CHECK, 64);
    std::memcpy(reinterpret_cast<void*>(g_base + SIGNATURE_CHECK), SIGNATURE_CHECK_BYTES, sizeof(SIGNATURE_CHECK_BYTES));
    if (mode == "patched") {
        const uint8_t return_one[] = {0xB8, 1, 0, 0, 0, 0xC3};
        std::memcpy(reinterpret_cast<void*>(g_base + SIGNATURE_CHECK), return_one, sizeof(return_one));
    }
    // ADD_PACK: jmp [rip+0] to fake_add_pack.
    commit(ADD_PACK, 64);
    uint8_t jump[14] = {0xFF, 0x25, 0, 0, 0, 0};
    const auto target = reinterpret_cast<uint64_t>(&fake_add_pack);
    std::memcpy(jump + 6, &target, 8);
    std::memcpy(reinterpret_cast<void*>(g_base + ADD_PACK), jump, sizeof(jump));
    // The map store with no names in it, so the report says "not registered" without calling the game.
    commit(0xA02'4230, 0x100);

    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = 1;
    host.abi_minor = 7;
    host.log = host_log;
    host.register_tick = host_register_tick;
    host.unregister_tick = host_unregister;
    host.query_capability = host_query;
    host.invoke_native = host_invoke_native;
    host.target_image = host_target_image;
    host.register_hook = host_register_hook;
    host.unregister_hook = host_unregister;

    HMODULE plugin = LoadLibraryA(argv[1]);
    check(plugin != nullptr, "the plugin loads");
    if (!plugin)
        return 1;
    const auto init = reinterpret_cast<vise_plugin_entry_fn>(GetProcAddress(plugin, "vise_plugin_init"));
    check(init != nullptr && GetProcAddress(plugin, "vise_plugin_shutdown") != nullptr, "both entry points exported");
    vise_plugin_info_v1 info{};
    const auto status = init(&host, &info);
    check(status == VISE_OK, "vise_plugin_init returns ok");
    check(std::string(info.name.data, info.name.len) == "addon-packs" && info.abi_minor == 6, "plugin info");
    if (mode == "patched") {
        check(g_hooks.size() == 1 && g_hooks[0].rva == READ_PACK_LIST && g_tick != nullptr,
              "an already passing signature check is left alone; only the reader is hooked");
        std::printf(failures == 0 ? "harness (patched): all checks pass\n" : "harness: %d failure(s)\n", failures);
        return failures == 0 ? 0 : 1;
    }
    check(g_hooks.size() == 2 && g_tick != nullptr, "two hooks and a tick registered");

    Hook* reader_hook = nullptr;
    Hook* signature_hook = nullptr;
    for (auto& hook : g_hooks) {
        if (hook.rva == READ_PACK_LIST)
            reader_hook = &hook;
        if (hook.rva == SIGNATURE_CHECK)
            signature_hook = &hook;
    }
    check(signature_hook && reinterpret_cast<uint32_t (*)(uint64_t, uint64_t)>(signature_hook->detour)(1, 2) == 1,
          "the signature check now passes every archive");
    check(reader_hook && reader_hook->original != nullptr, "the reader's hook takes the way to the original");
    if (mode == "late") {
        for (int i = 0; i < 4; ++i)
            g_tick(nullptr, 0.5);
        bool said = false;
        for (const auto& line : g_host_log)
            said = said || line.find("before VISE loaded this plugin") != std::string::npos;
        check(said, "a plugin loaded after the pack list was read says so");
        std::printf(failures == 0 ? "harness (late): all checks pass\n" : "harness: %d failure(s)\n", failures);
        return failures == 0 ? 0 : 1;
    }
    if (reader_hook) {
        // The game calls its reader twice; through the thunk, each time with the pack manager and more.
        const auto detour = reinterpret_cast<Reader>(reader_hook->detour);
        const uint64_t manager = 0xFEED'FACE'CAFE'BEEFull;
        const uint64_t result = detour(manager, 2.5, 0x3333, -4.25, 0x5555'5555'5555'5555ull);
        check(result == (manager ^ 0x5555'5555'5555'5555ull), "the reader's return value comes back");
        check(g_seen_manager == manager && g_seen_two == 2.5 && g_seen_three == 0x3333 && g_seen_four == -4.25 &&
                  g_seen_five == 0x5555'5555'5555'5555ull,
              "the reader gets every argument as the game passed it (rcx, xmm1, r8, xmm3, stack)");
        check(g_added.size() == 2 && g_added[0] == "G:/pack/int_alpha" && g_added[1] == "G:/pack/int_beta",
              "each interior's pack went to the game's add-pack function");
        check(g_add_manager == manager && g_add_type == 0, "with the reader's pack manager and the pack folder type");
        detour(manager, 0, 0, 0, 0);
        check(g_added.size() == 2, "the second read adds nothing more");
    }

    // A second and a half of frames, at 0.5 s each: one to settle, then the reports.
    for (int i = 0; i < 4; ++i)
        g_tick(nullptr, 0.5);
    auto logged = [](const char* text) {
        for (const auto& line : g_host_log) {
            if (line.find(text) != std::string::npos)
                return true;
        }
        return false;
    };
    check(logged("pack G:/pack/int_alpha: added"), "the report says the pack was added");
    check(logged("read its pack list 2 time(s)"), "the report counts the reads");
    check(logged("int_alpha: not registered, interior id Some(42)"), "the in-world report runs");
    check(logged("broken.json"), "a broken interior file is reported");

    std::printf(failures == 0 ? "harness: all checks pass\n" : "harness: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
