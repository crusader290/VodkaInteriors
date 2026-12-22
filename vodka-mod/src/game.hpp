// What the mod knows of game build 1.0.2.1, and its way to the host: a port of loader-mod's use of PengVIn's Host.
//
// Every address here is an offset from the game image, the same as in loader-mod/src/lib.rs; VISE's own notes name the
// same offsets for the same build on VODKA.
#pragma once

#include <vise.hpp>

#include <array>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

namespace addon {

inline constexpr uintptr_t MAP_STORE = 0xA02'4230;

enum class Level { Info, Warn, Error };

// The mod's way to the host: the game image, the log, natives. Natives work only on the script thread (in a tick).
class Host {
public:
    void bind(const vise_host_api_v1* api, uintptr_t title_base) noexcept
    {
        api_ = vise::Host(api);
        base_ = title_base;
    }

    [[nodiscard]] uintptr_t title_base() const noexcept { return base_; }

    // Writes to the mod's own log, and to vise.log when `to_host`. Only init and ticks pass `to_host`: whether VISE's log
    // may be written from any game thread is not said, so a detour writes the mod's file alone.
    void log(Level level, std::string_view message, bool to_host = true) const noexcept;

    // The values a native returns, N 8-byte cells, or none when the call failed or returned fewer.
    template <size_t N>
    std::optional<std::array<uint64_t, N>> call(uint64_t hash, std::initializer_list<uint64_t> args) const noexcept
    {
        vise::NativeCall native;
        for (uint64_t value : args) {
            if (!native.push_u64(value))
                return std::nullopt;
        }
        if (api_.invoke_native(hash, native) != VISE_OK || native.ctx.return_count < N)
            return std::nullopt;
        std::array<uint64_t, N> out{};
        for (size_t i = 0; i < N; ++i)
            out[i] = native.ctx.returns[i];
        return out;
    }

    void call_void(uint64_t hash, std::initializer_list<uint64_t> args) const noexcept
    {
        vise::NativeCall native;
        for (uint64_t value : args) {
            if (!native.push_u64(value))
                return;
        }
        (void)api_.invoke_native(hash, native);
    }

private:
    vise::Host api_{};
    uintptr_t base_ = 0;
};

// Reads the game's memory; callers have checked that what they read is there.
template <typename T>
inline T read(uintptr_t at) noexcept
{
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(at), sizeof(T));
    return value;
}

// The slot that a store of the game has for a name.
std::optional<uint32_t> slot_of(uintptr_t store, uint64_t name) noexcept;

std::string hex16(uint64_t value);

} // namespace addon
