# Tales From Appalachia

The companion for [BACUP](https://github.com/Bryant-21/bacup)'s Fallout 76 conversion. You need your own copy of Fallout 76:
BACUP converts it, and this adds the systems that content expects, rebuilt from scratch as an F4SE plugin. Nukes, C.A.M.P.s,
legendary trading, public events, Daily Ops, Expeditions, raids, fishing, pets and more.

It contains no Fallout 76 assets, and none can be accepted here.

## Requirements

- Fallout 4 Old Gen 1.10.163, Next Gen 1.10.984 or the latest Anniversary Edition (1.11.x).
- F4SE and Address Library, for your version of the game.
- [Fusion Framework](https://github.com/Bryant-21/fusion-framework-fo4) 4.0.0 or later.
- Fusion HUD, which draws the new menus.
- BACUP's Fallout 76 conversion. BACUP installs the other B21 mods it needs with it.

## Settings

In game: pause menu, MOD SETTINGS, BACUP. The file is `Data/F4SE/Plugins/B21_TalesFromAppalachia.toml`, where every setting has a
line saying what it does.

## What is here

The plugin's source, its Papyrus scripts, its catalogs and its translations. The records of `B21_TalesFromAppalachia.esm` and the
scripts that change the game's own are not.

## Building from source

Needs Visual Studio with C++23 and [xmake](https://xmake.io). Clone with submodules, then:

```
xmake f -p windows -a x64 -m releasedbg -y
xmake build B21_TalesFromAppalachia
```

The DLL, its config and the translation tables are staged in `F4SE/Plugins`.

How AI tools were used: [AI_CONTRIBUTIONS.md](AI_CONTRIBUTIONS.md).

## License

Copyright (C) 2026 Bryant21

GPL-3.0, see [LICENSE](LICENSE).
