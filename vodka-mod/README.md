# vodka-mod: the loader as a VISE plugin, for VODKA

`loader-mod/` loads the interiors under PengVIn. This folder does the same under VODKA, as a plugin for
[VISE](https://github.com/letilav0/VISE) (`addon-packs.asi`). The interior files, the packs and everything that builds
them are the same; only the loader differs. Players read [PLAYERS.md](PLAYERS.md).

It is C++ rather than Rust because VISE's interface is a C header and its plugins are plain Windows DLLs; the code
follows `loader-mod/src` file for file:

| loader-mod (PengVIn) | vodka-mod (VISE) |
|---|---|
| `lib.rs` | `src/plugin.cpp`, `src/game.cpp` |
| `interior.rs` | `src/interior.cpp` (same checks, same file format) |
| `doorway.rs` | `src/doorway.cpp` |
| `host.title_base()` | VISE's `target_image()` |
| `stage_patch` of the signature check to `mov eax, 1; ret` | a VISE hook whose detour is that same function |
| `stage_entry` on the pack-list reader, reading `rcx` | a VISE hook whose detour is `src/entry_thunk.S`: it keeps every argument, hands `rcx` to the mod, then runs the reader |
| `natives().call` | VISE's `invoke_native`, same cells |
| `tick(.., player_ready)` | VISE's tick; the player ped existing for a second stands for `player_ready` |
| `MODS/.pengvin/logs/addon-packs.log` | `plugins/addon-packs/addon-packs.log`, and `vise.log` |

Every game address is the one loader-mod uses for build 1.0.2.1; VISE's own notes give the same ones (the map store
`0x0A024230`, `0x04DA24A0`, `0x000BF810`), and every native hash is in VISE's 1.0.2.1 catalog with the same cells.

One difference VISE brings: it starts plugins once it has found the game image, not before the game runs. If that is
ever after the game reads its pack list, no pack goes in, and the plugin says so in its log instead of failing quietly.

## Build

```
./build.sh            # build/addon-packs.asi
```

Needs MinGW-w64 (`x86_64-w64-mingw32-g++`), nlohmann/json, and VISE's `sdk/include` (`VISE_SDK=...`, or VISE cloned
beside this repository). On Windows, MSYS2's MinGW shell with `mingw-w64-x86_64-gcc` and
`mingw-w64-x86_64-nlohmann-json` runs the same script.

## Test

```
tests/run.sh           # the interior reader, and the memory work on a made-up game image (native, with sanitizers)
tests/run_harness.sh   # loads build/addon-packs.asi under Wine against a made-up VISE host and game
```

The harness plays the game's part: it calls the hooked reader with arguments in `rcx`, `xmm1`, `r8`, `xmm3` and on the
stack and checks that each reaches the original untouched, that every pack goes to the game's add-pack function with
the reader's pack manager, and what the plugin logs; also when the plugin starts too late, and when the runner has
already made the signature check pass. Neither replaces trying it in the game.
