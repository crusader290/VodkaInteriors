# VI Interiors for VODKA

Makes buildings of Leonida enterable, for GTA VI build 1.0.2.1 (Xbox) under VODKA. The game loads the interiors itself,
with real doors and no loading screen. No stock file is changed.

This is the VODKA port of the PengVIn mod: the interiors are the same, and the loader is a VISE plugin
(`addon-packs.asi`) instead of a PengVIn mod.

## What you need

- VODKA running game build 1.0.2.1.
- [VISE](https://github.com/letilav0/VISE) installed into the VODKA folder, VISE 0.5.2 or later (the first with function
  hooks for plugins).
- A vi-interiors release, unzipped. Its `mods/addon-packs/addon-packs.so` is the PengVIn loader and is not used here.

## Install

1. Close the game.
2. In PowerShell, run
   `.\install.ps1 -Release RELEASE_FOLDER -Game GAME_FOLDER -Runner VODKA_FOLDER`.
   The game folder has `game_scarlett_master.exe` in it; the VODKA folder has `vodka.exe` and VISE's `vise_core.dll`.
   Or copy by hand:
   - what is in the release's `game/` into the game folder,
   - the release's `mods/addon-packs/interiors/` to `VODKA_FOLDER/plugins/addon-packs/interiors/`,
   - `addon-packs.asi` to `VODKA_FOLDER/plugins/`.
3. Start the game through VODKA as usual. VISE loads the plugin by itself.

## Remove one interior

Delete `plugins/addon-packs/interiors/int_NAME.json` in the VODKA folder and `pack/int_NAME` in the game folder. The
building is as it was. To remove them all, also delete `plugins/addon-packs.asi`.

## If something is wrong

The plugin writes what it did to `VODKA_FOLDER/plugins/addon-packs/addon-packs.log`, and the same, marked
`addon-packs:`, to VISE's `vise.log`: each interior it loaded, what is wrong with any it left out, and, once you are in
the world, whether the game registered each interior. Another game build than 1.0.2.1 is refused there.

- **"the game read its pack list before VISE loaded this plugin"**: VISE started the plugin too late on your setup, so
  the packs were never offered to the game. Please report it with your `vise.log`.
- **"cannot hook ...: another plugin already hooks it"**: another mod changes the same game code. Try without it.
- **An interior is "not registered"**: its pack is not where the game looks. Check that `pack/int_NAME` is in the game
  folder, beside `game_scarlett_master.exe`.

Native mods run code with your rights: only install a release from someone you trust.
